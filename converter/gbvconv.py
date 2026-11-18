#!/usr/bin/env python3
# Halim Jarrar, 2026. GPL-3.0-or-later.
"""gbvconv: convert a video (anything ffmpeg reads) to a .gbvideo file.

The video codec is the one of Ausar's GBA Video Player (GPL-3.0, used with
the author's permission): YUV 4:2:0 2x2-block vector quantisation with a
255-entry codebook per GOP, 4x4 colour blocks, P-frames with
motion-compensation strips, zone bitmaps and 4/6/8-bit codebook segments.
The bitstream is unchanged, so Ausar's decoder (ported to C in
app/src/gbv_decoder.c) plays it. The encoder is a numpy re-implementation of
Ausar's encoder; the differences, the peak-rate cap and the container
(format 1.0: header, keyframe index with the sound position and ADPCM state,
per-frame packets with interleaved sound, GOPs on 512-byte sectors) are in
docs/gbvideo-format.md. It needs only numpy and ffmpeg.

Defaults (the recommended settings): 240x160, 19.91 fps, mono IMA ADPCM
at 32768 Hz (the GBA sound output's own rate), a keyframe at most every 4 s, medium quality, a peak rate of 104 KiB/s
over any second, skippable frames on.
"""
import os
for _v in ('OMP_NUM_THREADS', 'OPENBLAS_NUM_THREADS', 'MKL_NUM_THREADS'):   # one thread per worker process
    os.environ.setdefault(_v, '1')
import argparse
import copy
import json
import math
import struct
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ProcessPoolExecutor, TimeoutError as FutureTimeout
from fractions import Fraction

import numpy as np

VERSION = '4.0'
W = 240
GBA_CLOCK = 16777216
CYCLES_PER_REFRESH = 280896
REFRESH = Fraction(GBA_CLOCK, CYCLES_PER_REFRESH)      # 59.7275 Hz
CODEBOOK_ENTRIES = 256
CODEBOOK_BYTES = 256 * 2 + CODEBOOK_ENTRIES * 4   # Mode 4 I-frame: the palette, then 4 palette indices per entry
COLOR_MARKER = 0xFF
from gbvfile import (SECTOR, MAGIC, FORMAT_MAJOR, FORMAT_MINOR, VIDEO_MODE_VQ8, FLAG_SKIPPABLE,  # noqa: E402
                     AUDIO_NONE, AUDIO_PCM8, AUDIO_ADPCM4, AUDIO_GAC, PKT_PAD, PKT_I, PKT_P, MAX_PACKET)
import gbvfile  # noqa: E402
import gacv  # noqa: E402

# Quality presets. threshold: a 2x2 block is updated when that lowers its
# squared error (sum over its 4 pixels, Y plus chroma) by more than this.
PRESETS = {
    'low':    dict(threshold=320.0, codebook=255, seg_slack=0.35, color_slack=24.0, var_thr=24.0),
    'medium': dict(threshold=160.0, codebook=255, seg_slack=0.25, color_slack=12.0, var_thr=12.0),
    'high':   dict(threshold=72.0, codebook=255, seg_slack=0.15, color_slack=6.0, var_thr=8.0),
}


# --------------------------------------------------------------------------
# Colour space (Ausar's matrix; the GBA inverts it with shifts and adds)
# --------------------------------------------------------------------------
def rgb_to_yuv(rgb):
    r = rgb[..., 0].astype(np.float32)
    g = rgb[..., 1].astype(np.float32)
    b = rgb[..., 2].astype(np.float32)
    y = (2 * r + 4 * g + b) / 7
    cb = (-r - 2 * g + 3 * b) / 7
    cr = (2.5 * r - 2 * g - 0.5 * b) / 7
    return y, cb, cr


def yuv_to_rgb555(y, cb, cr):
    """Exactly what the decoder's codebook conversion computes (integers)."""
    y = y.astype(np.int32)
    cb = cb.astype(np.int32)
    cr = cr.astype(np.int32)

    def c5(v):
        return np.where(v <= 0, 0, np.where(v >= 255, 31, v >> 3))
    return (c5(y + 2 * cr) | c5(y - ((cb >> 1) + cr)) << 5 | c5(y + 2 * cb) << 10).astype(np.uint16)


PALETTE_COLORS = 256


def rgb555_yuv(c):
    """RGB555 colours -> (n,3) Y, Cb, Cr as the encoder measures them (each 5-bit
    level at the middle of its 8-bit range)."""
    c = np.asarray(c, np.int64)
    rgb = np.stack([(c & 31) * 8 + 4, ((c >> 5) & 31) * 8 + 4, ((c >> 10) & 31) * 8 + 4], -1).astype(np.float32)
    y, cb, cr = rgb_to_yuv(rgb)
    return np.stack([y, cb, cr], -1)


def model_rgb555(planes, cbk):
    """What the GBA shows of reference planes: every pixel is one of the
    codebook's palette colours (its Y/Cb/Cr exactly), as RGB555."""
    ry, rcb, rcr = planes
    px = np.stack([ry, rcb, rcr], -1).reshape(-1, 3).astype(np.float32)
    pal = cbk.pal_yuv
    out = np.empty(len(px), np.int64)
    for i in range(0, len(px), 8192):
        out[i:i + 8192] = ((px[i:i + 8192, None, :] - pal[None]) ** 2).sum(2).argmin(1)
    return cbk.pal[out].reshape(ry.shape)


def blocks(p):
    """(H, W) plane -> (H/2, W/2, 4) 2x2 blocks in TL, TR, BL, BR order."""
    h, w = p.shape[-2:]
    lead = p.shape[:-2]
    q = p.reshape(*lead, h // 2, 2, w // 2, 2)
    q = np.moveaxis(q, -3, -2)
    return q.reshape(*lead, h // 2, w // 2, 4)


def unblocks(b):
    bh, bw = b.shape[:2]
    return b.reshape(bh, bw, 2, 2).transpose(0, 2, 1, 3).reshape(bh * 2, bw * 2)


def big(a):
    """(bh, bw, ...) per-2x2 array -> (bh/2, bw/2, 4, ...) per 4x4 block (sub order TL, TR, BL, BR)."""
    bh, bw = a.shape[:2]
    rest = a.shape[2:]
    q = a.reshape(bh // 2, 2, bw // 2, 2, *rest)
    q = np.moveaxis(q, 2, 1)
    return q.reshape(bh // 2, bw // 2, 4, *rest)


def unbig(a):
    bh2, bw2 = a.shape[:2]
    rest = a.shape[3:]
    q = a.reshape(bh2, bw2, 2, 2, *rest)
    q = np.moveaxis(q, 2, 1)
    return q.reshape(bh2 * 2, bw2 * 2, *rest)


# --------------------------------------------------------------------------
# Codebook
# --------------------------------------------------------------------------
def sqdist(x, c, x2=None):
    d = x @ (-2.0 * c.T).astype(np.float32)
    d += (c * c).sum(1)[None, :]
    d += ((x * x).sum(1) if x2 is None else x2)[:, None]
    np.maximum(d, 0, out=d)
    return d


def aug_centers(c, valid=None):
    """The matrix for rel_dist: per centre -2c and |c|^2 (1e30 for unused
    entries), padded with unused rows to a multiple of 16 centres."""
    c = c.astype(np.float32)
    k = len(c)
    c2 = (c * c).sum(1)
    if valid is not None:
        c2 = np.where(valid, c2, np.float32(1e30))
    a = np.zeros((-(-k // 16) * 16, c.shape[1] + 1), np.float32)
    a[:, -1] = 1e30
    a[:k, :-1] = -2.0 * c
    a[:k, -1] = c2
    return a


def rel_dist(x, aug):
    """(centres, points): |x - c|^2 - |x|^2 for every point x (rows of x) and
    centre, by one matrix product (x with a column of ones). It orders the
    centres as the full distances do, which are rel_dist + |x|^2 (clipped at 0).
    Centres first: the reductions over them run along the fast axis."""
    xa = np.empty((x.shape[1] + 1, len(x)), np.float32)
    xa[:-1] = x.T
    xa[-1] = 1.0
    return aug @ xa


def nearest(dr):
    """(argmin, min) over the centres (axis 0, a multiple of 16) of rel_dist,
    the first one on a tie: the best 16-entry group, then the best in it."""
    k, n = dr.shape
    g = dr.reshape(k // 16, 16, n).min(1)
    gi = g.argmin(0)
    cols = np.arange(n)
    wi = dr.reshape(k // 16, 16, n)[gi, :, cols].argmin(1)
    return gi * 16 + wi, g[gi, cols]


def _kmeans_seed(x, w, k, rng):
    """k-means++ seeding on up to 4000 points."""
    n = len(x)
    p = w / w.sum()
    seed_n = min(n, 4000)
    si = rng.choice(n, seed_n, replace=seed_n > n, p=p) if n > seed_n else np.arange(n)
    xs, ws = x[si], w[si]
    centers = [xs[rng.choice(len(xs), p=ws / ws.sum())]]
    dmin = sqdist(xs, centers[0][None]).ravel()
    for _ in range(1, k):
        pr = ws * dmin
        s = pr.sum()
        j = rng.choice(len(xs), p=pr / s) if s > 0 else rng.integers(len(xs))
        centers.append(xs[j])
        dmin = np.minimum(dmin, sqdist(xs, xs[j][None]).ravel())
    return np.array(centers, np.float32)


def kmeans(x, w, k, iters, rng, init=None):
    """Weighted k-means (k-means++ seeding, or init: the centres to start from;
    Lloyd iterations), float32."""
    n = len(x)
    if n == 0:
        return np.zeros((k, x.shape[1]), np.float32)
    if init is not None:
        c = np.array(init, np.float32)
    else:
        uniq = np.unique(x, axis=0)
        if len(uniq) <= k:
            c = np.zeros((k, x.shape[1]), np.float32)
            c[:len(uniq)] = uniq
            c[len(uniq):] = uniq[-1]
            return c
        c = _kmeans_seed(x, w, k, rng)
    x2 = (x * x).sum(1)
    for _ in range(iters):
        a, dmin = nearest(rel_dist(x, aug_centers(c)))
        cnt = np.bincount(a, w, k)
        new = np.stack([np.bincount(a, w * x[:, j], k) for j in range(x.shape[1])], 1)
        empty = cnt <= 0
        new[~empty] /= cnt[~empty, None]
        if empty.any():   # re-seed empty clusters with the worst-fitting points
            far = np.argsort(-(dmin + x2))[:empty.sum()]
            new[empty] = x[far]
        shift = np.abs(new - c).max()
        c = new.astype(np.float32)
        if shift < 0.05:
            break
    return c


class Codebook:
    def __init__(self, feat_centers, size):
        k = len(feat_centers)
        y = np.clip(np.round(feat_centers[:, :4]), 0, 255).astype(np.int32)
        cb = np.clip(np.round(feat_centers[:, 4] / 2), -128, 127).astype(np.int32)
        cr = np.clip(np.round(feat_centers[:, 5] / 2), -128, 127).astype(np.int32)
        self.y = np.zeros((CODEBOOK_ENTRIES, 4), np.int32)
        self.cb = np.zeros(CODEBOOK_ENTRIES, np.int32)
        self.cr = np.zeros(CODEBOOK_ENTRIES, np.int32)
        self.y[:k], self.cb[:k], self.cr[:k] = y, cb, cr
        self.y[k:], self.cb[k:], self.cr[k:] = y[-1], cb[-1], cr[-1]   # unused, like Ausar's 0xFF copy
        self.size = size
        # Mode 4: each entry is 4 palette colours (palettize); y and the per-pixel
        # chroma cb4 / cr4 are then those colours, cb / cr their means (the features)
        self.yf = self.y.astype(np.float32)
        self.cb4 = np.repeat(self.cb[:, None], 4, 1).astype(np.float32)
        self.cr4 = np.repeat(self.cr[:, None], 4, 1).astype(np.float32)
        self.pal = None
        self.pix = None
        self.refresh()

    def refresh(self):
        self.feat = np.concatenate([self.yf, 2 * self.cb4.mean(1)[:, None], 2 * self.cr4.mean(1)[:, None]], 1).astype(np.float32)
        self.valid = np.zeros(CODEBOOK_ENTRIES, bool)
        self.valid[:self.size] = True
        self.aug = aug_centers(self.feat, self.valid)

    def rel(self, f):
        """(256, points): distances to every entry minus |f|^2 (unused entries: 1e30)."""
        return rel_dist(f, self.aug)

    def reorder(self, order):
        full = np.concatenate([order, np.arange(len(order), CODEBOOK_ENTRIES)])
        self.y, self.cb, self.cr = self.y[full], self.cb[full], self.cr[full]
        self.yf, self.cb4, self.cr4 = self.yf[full], self.cb4[full], self.cr4[full]
        if self.pix is not None:
            self.pix = self.pix[full]
        self.refresh()

    def dist(self, f):
        d = sqdist(f, self.feat)
        d[:, ~self.valid] = np.inf
        return d

    def bytes(self):
        """Mode 4: the palette (256 RGB555), then 4 palette indices per entry."""
        return self.pal.astype('<u2').tobytes() + self.pix.astype(np.uint8).tobytes()

    def palettize(self, weights, rng):
        """Mode 4: the entries' pixels (as the YCbCr entry gives them) into a
        palette of 255 colours (index 0 is black: the bars and the backdrop),
        weighted by how much each entry is used; every entry pixel then is its
        nearest palette colour (in the encoder's Y/Cb/Cr metric)."""
        n = self.size
        rgb = yuv_to_rgb555(self.y[:n], self.cb[:n, None], self.cr[:n, None]).astype(np.int64).ravel()
        w = np.repeat(np.asarray(weights[:n], np.float64) + 1e-3, 4)
        u, inv = np.unique(rgb, return_inverse=True)
        uw = np.bincount(inv, w, len(u))
        uyuv = rgb555_yuv(u)
        feat = np.stack([uyuv[:, 0], 2 * uyuv[:, 1], 2 * uyuv[:, 2]], 1).astype(np.float32)
        if len(u) <= PALETTE_COLORS - 1:
            cols = u
        else:
            c = kmeans(feat, uw.astype(np.float32), PALETTE_COLORS - 1, 12, rng)
            # each centre as the RGB555 colour of the source colours nearest it (the most used one)
            a = nearest(rel_dist(feat, aug_centers(c)))[0]
            cols = []
            for j in range(len(c)):
                sel = np.flatnonzero(a == j)
                if len(sel):
                    cols.append(u[sel[np.argmax(uw[sel])]])
            cols = np.unique(np.array(cols, np.int64))
        pal = np.zeros(PALETTE_COLORS, np.uint16)
        pal[1:1 + len(cols)] = cols
        pal[1 + len(cols):] = cols[-1] if len(cols) else 0
        self.set_palette(pal, len(cols) + 1)

    def set_palette(self, pal, used=PALETTE_COLORS):
        """Maps every entry pixel to its nearest colour of pal (its first `used`)."""
        self.pal = pal.astype(np.uint16)
        pyuv = rgb555_yuv(self.pal[:used].astype(np.int64))
        pf = np.stack([pyuv[:, 0], 2 * pyuv[:, 1], 2 * pyuv[:, 2]], 1).astype(np.float32)
        ent = np.stack([self.y.astype(np.float32), 2 * np.repeat(self.cb[:, None], 4, 1), 2 * np.repeat(self.cr[:, None], 4, 1)], -1)
        d = ((ent.reshape(-1, 1, 3) - pf[None]) ** 2).sum(-1)
        self.pix = d.argmin(1).reshape(-1, 4).astype(np.uint8)
        allyuv = rgb555_yuv(self.pal.astype(np.int64))
        self.pal_yuv = allyuv.astype(np.float32)
        self.yf = allyuv[self.pix, 0].astype(np.float32)
        self.cb4 = allyuv[self.pix, 1].astype(np.float32)
        self.cr4 = allyuv[self.pix, 2].astype(np.float32)
        self.refresh()


# --------------------------------------------------------------------------
# Per-frame analysis
# --------------------------------------------------------------------------
class Frame:
    """Source frame as 2x2 blocks: Y (bh,bw,4), mean Cb/Cr, features, flatness."""

    def __init__(self, rgb, var_thr):
        y, cb, cr = rgb_to_yuv(rgb)
        self.Yp = y
        self.yb = blocks(y)
        self.cbm = blocks(cb).mean(-1)
        self.crm = blocks(cr).mean(-1)
        self.feat = np.concatenate([self.yb, 2 * self.cbm[..., None], 2 * self.crm[..., None]], -1).astype(np.float32)
        yb = self.yb
        v = sum((yb[..., i] - yb[..., j]) ** 2 for i in range(4) for j in range(i + 1, 4)) / 6.0
        self.flat = big(v <= var_thr).all(2)                           # (BH, BW)
        ybig = big(yb)                                                 # (BH, BW, 4, 4)
        self.s1 = big(yb.sum(-1))                                      # (BH, BW, 4)
        self.s2 = big((yb * yb).sum(-1))
        sub_mean = np.floor(ybig.mean(-1))                             # Ausar: int(mean)
        self.cbig = big(self.cbm)                                      # (BH, BW, 4)
        self.crbig = big(self.crm)
        cf = np.concatenate([sub_mean, 2 * self.cbig.mean(-1, keepdims=True), 2 * self.crbig.mean(-1, keepdims=True)], -1)
        self.color_feat = cf.astype(np.float32)                        # (BH, BW, 6)


def color_error(fr, cbk, idx):
    """Squared error of colour blocks (entry idx upsampled) per 4x4 block."""
    cy = cbk.yf[idx]                                                   # (BH,BW,4): sub-block s shows entry pixel s
    e = (fr.s2 - 2 * cy * fr.s1 + 4 * cy * cy).sum(-1)
    e += 4 * ((fr.cbig - cbk.cb4[idx]) ** 2 + (fr.crbig - cbk.cr4[idx]) ** 2).sum(-1)
    return e


def ref_error(fr, ry, rcb, rcr):
    """Squared error per 2x2 block between the source and reference planes."""
    e = ((fr.yb - blocks(ry)) ** 2).sum(-1)
    e += ((fr.cbm[..., None] - blocks(rcb)) ** 2).sum(-1)
    e += ((fr.crm[..., None] - blocks(rcr)) ** 2).sum(-1)
    return e


class Quant:
    """A frame quantised with the GOP's codebook (shared by its I- or P-frame
    coding and every re-coding of a P-frame under the rate cap): per 2x2 block
    the nearest entry and its error, the 4x4 colour blocks, and (when a P-frame
    needs them) per 2x2 block the least error in each 16-entry segment."""

    def __init__(self, enc, fr, cbk):
        f = fr.feat.reshape(-1, 6)
        self.dr = cbk.rel(f)                                           # (256, bh*bw), minus |f|^2
        self.x2 = (f * f).sum(1)
        qi, qmin = nearest(self.dr)
        self.qi = qi.reshape(enc.bh, enc.bw)
        self.qe = np.maximum(qmin + self.x2, 0).reshape(enc.bh, enc.bw)
        self.cidx = nearest(cbk.rel(fr.color_feat.reshape(-1, 6)))[0].reshape(enc.BH, enc.BW)
        self.cerr = color_error(fr, cbk, self.cidx)
        self.use_color = fr.flat & (self.cerr <= big(self.qe).sum(2) + enc.prm['color_slack'] * 16)
        self.f, self.aug = f, cbk.aug
        self._m16 = self._rows = None

    def rows(self):
        """(bh*bw, 256): rel distances again, a row per 2x2 block (for picking
        the entry within a segment)."""
        if self._rows is None:
            xa = np.empty((len(self.f), 7), np.float32)
            xa[:, :6] = self.f
            xa[:, 6] = 1.0
            self._rows = xa @ self.aug.T
        return self._rows

    def m16(self):
        """(bh*bw, 16): the least error in each 16-entry segment."""
        if self._m16 is None:
            self._m16 = np.ascontiguousarray(np.maximum(self.dr.reshape(16, 16, -1).min(1) + self.x2[None, :], 0).T)
        return self._m16


# --------------------------------------------------------------------------
# Bit packing
# --------------------------------------------------------------------------
def pack_bits(vals, bits):
    vals = np.asarray(vals, np.uint8)
    if bits == 8:
        return vals.tobytes()
    b = ((vals[:, None] >> np.arange(bits, dtype=np.uint8)) & 1).astype(np.uint8).ravel()
    return np.packbits(b, bitorder='little').tobytes()


def segment_bytes(rel, mask, idx, bits, m=None):
    """One codebook segment: count, (bitmap, block, block) pairs, bitstream.
    m: the blocks' 4-bit bitmaps (from mask when not given)."""
    n = len(rel)
    if m is None:
        m = (mask * (1 << np.arange(4))).sum(1)
    m = np.asarray(m, np.uint8)
    rel = np.asarray(rel, np.uint8)
    ne = n & ~1
    pairs = np.empty((ne // 2, 3), np.uint8)
    pairs[:, 0] = m[0:ne:2] | (m[1:ne:2] << 4)
    pairs[:, 1] = rel[0:ne:2]
    pairs[:, 2] = rel[1:ne:2]
    tail = bytes([m[-1], rel[-1]]) if n & 1 else b''
    return bytes([n]) + pairs.tobytes() + tail + pack_bits(idx[mask], bits)


def min4(a):
    """Least of the last axis of length 4 (faster than .min for short axes)."""
    return np.minimum(np.minimum(a[..., 0], a[..., 1]), np.minimum(a[..., 2], a[..., 3]))


def block_search(ys, ry, cand, R):
    """Best motion vector (dy, dx), |dy|, |dx| <= R, for the 8x8 blocks `cand`
    (block rows and columns) of the source plane ys in the reference plane ry:
    least squared error, the shorter vector on a tie, the block inside the
    picture. The error is |ref|^2 (box sums) - 2 ref.src + |src|^2; the cross
    term for all (2R+1)^2 vectors of a block is one small matrix product of
    the block's (8+2R)-wide reference rows with a banded matrix of its rows."""
    h, w = ry.shape
    n, S = len(cand), 2 * R + 1
    y0, x0 = cand[:, 0] * 8, cand[:, 1] * 8
    swv = np.lib.stride_tricks.sliding_window_view
    pad = np.pad(ry.astype(np.float32), R, mode='edge')
    win = swv(pad, (8 + 2 * R, 8 + 2 * R))[y0, x0]                     # (n,22,22)
    src = swv(ys.astype(np.float32), (8, 8))[y0, x0]                   # (n,8,8)
    rows = np.ascontiguousarray(swv(win, 8, axis=1).transpose(0, 1, 3, 2)).reshape(n, S, 8 * (8 + 2 * R))
    band = np.zeros((n, 8, 8 + 2 * R, S), np.float32)                  # band[n,a,b+dx,dx] = src[n,a,b]
    for j in range(S):
        band[:, :, j:j + 8, j] = src
    cross = rows @ band.reshape(n, 8 * (8 + 2 * R), S)                 # (n,dy,dx)
    p2 = pad.astype(np.float64) ** 2
    ii = np.zeros((p2.shape[0] + 1, p2.shape[1] + 1))
    ii[1:, 1:] = p2.cumsum(0).cumsum(1)
    box = ii[8:, 8:] - ii[:-8, 8:] - ii[8:, :-8] + ii[:-8, :-8]       # box[y,x] = sum of p2[y:y+8, x:x+8]
    sse = swv(box, (S, S))[y0, x0] - 2.0 * cross + (src.astype(np.float64) ** 2).sum((1, 2))[:, None, None]
    dyx = np.arange(-R, R + 1)
    vy, vx = y0[:, None] + dyx[None], x0[:, None] + dyx[None]
    ok = ((vy >= 0) & (vy + 8 <= h))[:, :, None] & ((vx >= 0) & (vx + 8 <= w))[:, None, :]
    sse = np.where(ok, sse, np.inf) + 1e-3 * (np.abs(dyx)[None, :, None] + np.abs(dyx)[None, None, :])
    # Mode 4: a block moves sideways by an even number of pixels only (the GBA's
    # VRAM takes 16-bit writes: two 8-bit pixels at a time)
    sse[:, :, (dyx % 2) == 1] = np.inf
    flat = sse.reshape(n, -1).argmin(1)
    return np.stack([flat // S - R, flat % S - R], 1)


# --------------------------------------------------------------------------
# GOP encoder (closed loop: the encoder keeps the decoder's picture)
# --------------------------------------------------------------------------
class GopEncoder:
    def __init__(self, height, prm):
        self.h = height
        self.prm = prm
        self.bh, self.bw = height // 2, W // 2
        self.BH, self.BW = height // 4, W // 4
        by, bx = np.meshgrid(np.arange(self.BH), np.arange(self.BW), indexing='ij')
        self.zone = by // 4
        self.rel = (by % 4) * 60 + bx
        self.zones = (self.BH + 3) // 4
        self.pix_big = big(np.arange(self.bh * self.bw).reshape(self.bh, self.bw))   # (BH,BW,4)
        self.stats = dict(i=0, p=0, forced_i=0, i_bytes=0, p_bytes=0, mc_blocks=0, mc_strips=0,
                          small=0, medium=0, full=0, color=0, upd=0)

    # ---- codebook for one GOP
    def train(self, frames, prev_cbk=None):
        """The GOP's codebook. prev_cbk: the GOP before's; it is kept (in the order this
        GOP uses its entries) when it fits this GOP's blocks within prm['keep_cbk']
        of the error of a new one: a still or slowly changing picture is then
        quantised the same way across the I-frame (a new codebook re-quantises the
        whole picture: it flickers every GOP)."""
        prm = self.prm
        xs, ws = [], []
        prev = None
        for k, fr in enumerate(frames):
            det = ~fr.flat
            if k == 0:
                sel = np.ones_like(fr.flat)
                wt = prm['i_weight']
            else:
                d = ((fr.yb - prev.yb) ** 2).sum(-1)
                sel = big(d > prm['threshold'] * 0.5).any(2)
                wt = 1.0
            prev = fr
            dsel = det & sel
            csel = fr.flat & sel
            if dsel.any():
                xs.append(big(fr.feat)[dsel].reshape(-1, 6))
                ws.append(np.full(dsel.sum() * 4, wt, np.float32))
            if csel.any():
                xs.append(fr.color_feat[csel])
                ws.append(np.full(csel.sum(), 4.0 * wt, np.float32))
        x = np.concatenate(xs).astype(np.float32)
        w = np.concatenate(ws)
        rng = np.random.default_rng(12345)
        if len(x) > prm['train_max']:
            si = rng.choice(len(x), prm['train_max'], replace=False, p=w / w.sum())
            x, w = x[si], np.ones(len(si), np.float32)
        size = min(prm['codebook'], 255)
        cbk = Codebook(kmeans(x, w, size, prm['kmeans_iter'], rng), size)
        a, d = nearest(cbk.rel(x))
        if prev_cbk is not None and prev_cbk.size == size and prm.get('keep_cbk', 0) > 0:
            x2 = (x * x).sum(1)
            pa, pd = nearest(prev_cbk.rel(x))
            e_new, e_old = float((w * (d + x2)).sum()), float((w * (pd + x2)).sum())
            if e_old <= e_new * (1 + prm['keep_cbk']):
                cbk, a = copy.deepcopy(prev_cbk), pa
                self.stats['cbk_kept'] = 1
            elif prm.get('warm_cbk', 0) > 0:
                # a new one started from the old one: the entries move only as far
                # as the new pictures need, so the I-frame changes less
                warm = Codebook(kmeans(x, w, size, prm['kmeans_iter'], rng, init=prev_cbk.feat[:size]), size)
                wa, wd = nearest(warm.rel(x))
                if float((w * (wd + x2)).sum()) <= e_new * (1 + prm['warm_cbk']):
                    cbk, a = warm, wa
                    self.stats['cbk_warm'] = 1
        # most used entries first, so 4- and 6-bit segments can reach them
        cnt = np.bincount(a, w, CODEBOOK_ENTRIES)[:size]
        order = np.argsort(-cnt, kind='stable')
        cbk.reorder(order)
        if cbk.pal is None:                     # (a kept codebook keeps its palette)
            cbk.palettize(cnt[order], rng)
        return cbk

    # ---- quantisation shared by I and P
    def quantise(self, fr, cbk):
        return Quant(self, fr, cbk)

    def apply_detail(self, ry, rcb, rcr, cbk, upd, idx):
        """Write updated 2x2 blocks (upd (bh,bw) bool, idx (bh,bw)) into the planes."""
        yb, cbb, crb = blocks(ry), blocks(rcb), blocks(rcr)
        yb[upd] = cbk.yf[idx[upd]]
        cbb[upd] = cbk.cb4[idx[upd]]
        crb[upd] = cbk.cr4[idx[upd]]
        return unblocks(yb), unblocks(cbb), unblocks(crb)

    def apply_color(self, ry, rcb, rcr, cbk, upd_big, cidx):
        yb, cbb, crb = big(blocks(ry)), big(blocks(rcb)), big(blocks(rcr))   # (BH,BW,4 sub,4 px)
        e = cidx[upd_big]
        yb[upd_big] = cbk.yf[e][:, :, None]
        cbb[upd_big] = cbk.cb4[e][:, :, None]
        crb[upd_big] = cbk.cr4[e][:, :, None]
        return unblocks(unbig(yb)), unblocks(unbig(cbb)), unblocks(unbig(crb))

    def i_size(self, use_color):
        return 1 + CODEBOOK_BYTES + int(np.where(use_color, 2, 4).sum())

    def encode_i(self, fr, cbk, q):
        qi, cidx, use_color = q.qi, q.cidx, q.use_color
        qib = big(qi)                                                  # (BH,BW,4)
        out = np.full((self.BH, self.BW, 4), -1, np.int32)
        out[~use_color] = qib[~use_color]
        out[use_color, 0] = COLOR_MARKER
        out[use_color, 1] = cidx[use_color]
        flat = out.ravel()
        data = bytes([0]) + cbk.bytes() + flat[flat >= 0].astype(np.uint8).tobytes()
        z = np.zeros((self.h, W), np.float32)
        ry, rcb, rcr = self.apply_detail(z, z.copy(), z.copy(), cbk, unbig(np.repeat(~use_color[..., None], 4, 2)), qi)
        ry, rcb, rcr = self.apply_color(ry, rcb, rcr, cbk, use_color, cidx)
        self.stats['i'] += 1
        self.stats['i_bytes'] += len(data)
        return data, (ry, rcb, rcr)

    # ---- motion compensation (Ausar: 8x8 blocks, +-7 pixels, strips)
    def motion(self, fr, ref, need0, qe):
        prm = self.prm
        ry, rcb, rcr = ref
        R = 7
        h8 = self.h // 8
        cnt0 = need0.reshape(h8, 4, 30, 4).sum((1, 3))
        cand = np.argwhere(cnt0 >= 2)
        if len(cand) == 0:
            return [], ref
        mv = block_search(fr.Yp, ry, cand, R)                         # (n,2) dy,dx
        moving = (mv != 0).any(1)
        if self.force is not None:   # the source must not read what a skippable frame changed
            ii = np.pad(self.force.astype(np.int32).cumsum(0).cumsum(1), ((1, 0), (1, 0)))
            sy, sx = cand[:, 0] * 8 + mv[:, 0], cand[:, 1] * 8 + mv[:, 1]
            hit = ii[sy + 8, sx + 8] - ii[sy, sx + 8] - ii[sy + 8, sx] + ii[sy, sx]
            moving &= hit == 0
        cand, mv = cand[moving], mv[moving]
        if len(cand) == 0:
            return [], ref
        y0, x0 = cand[:, 0] * 8, cand[:, 1] * 8
        rows = (y0 + mv[:, 0])[:, None] + np.arange(8)[None]
        cols = (x0 + mv[:, 1])[:, None] + np.arange(8)[None]
        py = ry[rows[:, :, None], cols[:, None, :]]
        pcb = rcb[rows[:, :, None], cols[:, None, :]]
        pcr = rcr[rows[:, :, None], cols[:, None, :]]
        # error of the moved block, per 2x2 block, against the current source
        srows = y0[:, None] + np.arange(8)[None]
        scols = x0[:, None] + np.arange(8)[None]
        by_idx = (srows[:, ::2] // 2)[:, :, None]
        bx_idx = (scols[:, ::2] // 2)[:, None, :]
        e = ((blocks(py) - fr.yb[by_idx, bx_idx]) ** 2).sum(-1)
        e += ((blocks(pcb) - fr.cbm[by_idx, bx_idx][..., None]) ** 2).sum(-1)
        e += ((blocks(pcr) - fr.crm[by_idx, bx_idx][..., None]) ** 2).sum(-1)
        need_mc = (e - qe[by_idx, bx_idx]) > prm['threshold']
        cnt_mc = need_mc.sum((1, 2))
        c0 = cnt0[cand[:, 0], cand[:, 1]]
        ok = (cnt_mc <= prm['mc_max_updates']) & (c0 - cnt_mc >= 2)
        if not ok.any():
            return [], ref
        cand, mv, py, pcb, pcr = cand[ok], mv[ok], py[ok], pcb[ok], pcr[ok]
        ny, ncb, ncr = ry.copy(), rcb.copy(), rcr.copy()
        y0, x0 = cand[:, 0] * 8, cand[:, 1] * 8
        tr = y0[:, None, None] + np.arange(8)[None, :, None]
        tc = x0[:, None, None] + np.arange(8)[None, None, :]
        ny[tr, tc], ncb[tr, tc], ncr[tr, tc] = py, pcb, pcr
        return [(int(r), int(c), int(a), int(b)) for (r, c), (a, b) in zip(cand, mv)], (ny, ncb, ncr)

    def mc_bytes(self, mc):
        out = bytearray()
        zones = {}
        for r, c, dy, dx in sorted(mc):
            zones.setdefault(r // 8, []).append((r, c, dy, dx))
        bm = 0
        for z in zones:
            bm |= 1 << z
        out.append(bm)
        for z in sorted(zones):
            strips = []
            for r, c, dy, dx in zones[z]:
                if strips and strips[-1][0] == r and strips[-1][1] + strips[-1][4] == c and strips[-1][2:4] == (dy, dx):
                    strips[-1][4] += 1
                else:
                    strips.append([r, c, dy, dx, 1])
            out.append(len(strips))
            for r, c, dy, dx, n in strips:
                out += bytes([(r % 8) * 30 + c, ((dy + 7) << 4) | (dx + 7), n])
            self.stats['mc_strips'] += len(strips)
        self.stats['mc_blocks'] += len(mc)
        return bytes(out)

    def prepare_p(self, fr, q, ref, T, motion=True):
        """Motion compensation and the error against the moved reference (the
        same for every re-coding of a frame with the same threshold)."""
        e0 = ref_error(fr, *ref)
        mc = []
        if self.prm['motion'] and motion:
            need0 = (e0 - q.qe) > T
            mc, ref = self.motion(fr, ref, need0, q.qe)
        e = ref_error(fr, *ref) if mc else e0
        return mc, ref, e

    def encode_p(self, fr, cbk, q, ref, T=None, allow_i=True, max_bytes=None, motion=True, pre=None):
        prm = self.prm
        T = prm['threshold'] if T is None else T
        qe, cidx, cerr, use_color = q.qe, q.cidx, q.cerr, q.use_color
        mc, ref, e = pre if pre is not None else self.prepare_p(fr, q, ref, T, motion)
        ebig = big(e)                                                  # (BH,BW,4)
        upd_color = use_color & ((ebig.sum(2) - cerr) > T)
        need = ((e - qe) > T) & ~unbig(np.repeat(use_color[..., None], 4, 2))
        forced_big = None
        if self.force is not None:
            # after a skippable frame: rewrite every 2x2 block it changed (unless
            # a motion strip from unchanged pixels covers it), so this frame
            # decodes the same whether the skippable one was shown or not
            forced = blocks(self.force).any(-1)
            for r, c, _, _ in mc:
                forced[r * 4:r * 4 + 4, c * 4:c * 4 + 4] = False
            forced_big = big(forced).any(2)
            upd_color |= use_color & forced_big
            need |= forced & ~unbig(np.repeat(use_color[..., None], 4, 2))
        conv_big = None
        if getattr(self, 'conv', None) is not None:
            # moved towards the next I-frame (converge): only where the budget allows, after the rest
            convall = blocks(self.conv).any(-1)
            conv = convall & ~need & ~unbig(np.repeat(use_color[..., None], 4, 2))
            conv_big = big(conv)
            conv_color = use_color & big(convall).any(2) & ~upd_color
            n_conv = int(conv.sum()) + 4 * int(conv_color.sum())
            need = need | conv
            upd_color = upd_color | conv_color
        else:
            n_conv = 0
        need_big = big(need)
        if max_bytes is not None:
            # rate control: the 4x4 blocks with the largest error gain that fit
            # the budget (bytes estimated as for 8-bit indices); the others wait
            gain_d = np.where(need_big, big(e - qe), 0).sum(2)
            cost_d = 1.5 + need_big.sum(2)
            gain_c = ebig.sum(2) - cerr
            if conv_big is not None:     # (after every block that needs it)
                gain_d = np.where(conv_big.any(2) & ~(big(need & ~unbig(conv_big)).any(2)), 1e-3, gain_d)
                gain_c = np.where(conv_color, 1e-3, gain_c)
            if forced_big is not None:   # forced rewrites always stay
                gain_d = np.where(forced_big, np.inf, gain_d)
                gain_c = np.where(forced_big, np.inf, gain_c)
            gain = np.concatenate([np.where(need_big.any(2), gain_d, -1).ravel(), np.where(upd_color, gain_c, -1).ravel()])
            cost = np.concatenate([cost_d.ravel(), np.full(upd_color.size, 2.0)])
            order = np.argsort(-gain, kind='stable')
            fits = np.cumsum(cost[order]) <= max_bytes - 64 - 3 * len(mc)
            keep = np.zeros(len(gain), bool)
            keep[order[fits & (gain[order] > 0)]] = True
            keep |= np.isinf(gain)
            kd, kc = keep[:upd_color.size].reshape(upd_color.shape), keep[upd_color.size:].reshape(upd_color.shape)
            need_big = need_big & kd[..., None]
            need = unbig(need_big)
            upd_color = upd_color & kc
        upd_det = need_big.any(2)
        nupd = int(need.sum()) - n_conv + 4 * int(upd_color.sum())
        isz = self.i_size(use_color)
        if allow_i and nupd > prm['force_i'] * self.bh * self.bw:
            self.stats['forced_i'] += 1
            return None
        # codebook segment per updated detail block (4, 6 or 8 bits)
        bi = np.argwhere(upd_det)
        nb = len(bi)
        mask = need_big[bi[:, 0], bi[:, 1]]                            # (nb,4)
        pix = self.pix_big[bi[:, 0], bi[:, 1]]                         # (nb,4) 2x2 block numbers
        m16 = q.m16()[pix]                                             # (nb,4,16) least error per segment
        m64 = min4(m16.reshape(nb, 4, 4, 4))
        full_cost = np.where(mask, min4(m64), 0).sum(1)
        c16 = np.where(mask[:, :, None], m16, 0).sum(1)                # (nb,16)
        s16 = c16.argmin(1)
        c64 = np.where(mask[:, :, None], m64, 0).sum(1)
        s64 = c64.argmin(1)
        slack = prm['seg_slack'] * T * mask.sum(1)
        use16 = c16[np.arange(nb), s16] <= full_cost + slack
        use64 = ~use16 & (c64[np.arange(nb), s64] <= full_cost + slack)
        # the entry within the chosen segment, for the blocks that use it
        seg = np.where(use16, s16, np.where(use64, s64, 0))
        ent = q.qi.ravel()[pix]                                        # full index: the nearest entry
        rows = q.rows()
        for k, size in ((np.flatnonzero(use16), 16), (np.flatnonzero(use64), 64)):
            if len(k):
                ent[k] = rows.reshape(-1, 256 // size, size)[pix[k], seg[k][:, None]].argmin(2)
        final = seg[:, None] * np.where(use16, 16, 64)[:, None] + ent
        zb = self.zone[bi[:, 0], bi[:, 1]]
        rb = self.rel[bi[:, 0], bi[:, 1]]
        detail_bm = 0
        for z in np.unique(zb):
            detail_bm |= 1 << int(z)
        cbi = np.argwhere(upd_color)
        color_bm = 0
        for z in np.unique(self.zone[cbi[:, 0], cbi[:, 1]]) if len(cbi) else []:
            color_bm |= 1 << int(z)
        out = bytearray([1])
        out += self.mc_bytes(mc)
        out += struct.pack('<HH', detail_bm, color_bm)
        # per zone: 16-entry segments (bitmap, segments), 64-entry ones, the
        # full-index segment; blocks in their order within each segment
        kind = np.where(use16, 0, np.where(use64, 1, 2))
        order = np.lexsort((seg, kind, zb))
        mbits = (mask * (1 << np.arange(4))).sum(1)
        ok_, rb_, mk_, en_, mb_ = (kind[order], rb[order], mask[order], ent[order], mbits[order])
        key = (zb[order] * 3 + ok_) * 256 + seg[order]
        cuts = np.flatnonzero(np.diff(key)) + 1
        starts = np.concatenate([[0], cuts]).tolist() if nb else []
        ends = np.concatenate([cuts, [nb]]).tolist()
        groups = {}                                                    # (zone, kind) -> [(segment, start, end)]
        for a, b in zip(starts, ends):
            kk = int(key[a])
            groups.setdefault((kk // 768, kk // 256 % 3), []).append((kk % 256, a, b))
        bits = (4, 6, 8)
        for z in range(self.zones):
            if not detail_bm >> z & 1:
                continue
            for kd in (0, 1, 2):
                gl = groups.get((z, kd), [])
                if kd < 2:
                    bm = 0
                    for sg, _, _ in gl:
                        bm |= 1 << sg
                    out += struct.pack('<H', bm) if kd == 0 else bytes([bm])
                elif not gl:
                    out.append(0)
                for _, a, b in gl:
                    out += segment_bytes(rb_[a:b], mk_[a:b], en_[a:b], bits[kd], mb_[a:b])
        for z in range(self.zones):
            if not color_bm >> z & 1:
                continue
            k = cbi[self.zone[cbi[:, 0], cbi[:, 1]] == z]
            out.append(len(k))
            for r, c in k:
                out += bytes([self.rel[r, c], cidx[r, c]])
        if len(out) >= isz and (allow_i or len(out) > MAX_PACKET - 2048):
            self.stats['forced_i'] += 1
            return None
        # the decoder's picture
        idx_full = np.zeros((self.BH, self.BW, 4), np.int64)
        idx_full[bi[:, 0], bi[:, 1]] = final
        ry, rcb, rcr = self.apply_detail(*ref, cbk, need, unbig(idx_full))
        ry, rcb, rcr = self.apply_color(ry, rcb, rcr, cbk, upd_color, cidx)
        st = self.stats
        st['p'] += 1
        st['p_bytes'] += len(out)
        st['small'] += int(use16.sum())
        st['medium'] += int(use64.sum())
        st['full'] += int((~use16 & ~use64).sum())
        st['color'] += int(upd_color.sum())
        st['upd'] += nupd
        return bytes(out), (ry, rcb, rcr)

    def i_size_max(self):
        return 1 + CODEBOOK_BYTES + 4 * self.BH * self.BW

    def encode_p_capped(self, fr, cbk, q, ref, vroom, empty=False):
        """encode_p within `vroom` video bytes (the peak-rate window's room for
        this frame). A frame that wants to be an I-frame is one only when it
        fits; otherwise it becomes a P-frame that updates only the blocks with
        the largest error gain that fit (the following frames refine the rest).
        The forced rewrites after a skippable frame are always kept; when they
        alone do not fit, the caller re-codes the skippable frame smaller.
        empty: no update and no motion at all (a repeat of the picture)."""
        keep = dict(self.stats)
        if empty:
            return self.encode_p(fr, cbk, q, ref, allow_i=False, max_bytes=0, motion=False)
        pre = self.prepare_p(fr, q, ref, self.prm['threshold'])
        res = self.encode_p(fr, cbk, q, ref, pre=pre)
        if res is None:
            if self.i_size(q.use_color) <= vroom:
                return None
        elif len(res[0]) <= vroom:
            return res
        budget = min(vroom, MAX_PACKET - 4096)
        for _ in range(6):
            self.stats = dict(keep)
            res = self.encode_p(fr, cbk, q, ref, allow_i=False, max_bytes=budget, pre=pre)
            if res is not None and len(res[0]) <= vroom:
                break
            budget *= 0.7
        else:
            self.stats = dict(keep)
            res = self.encode_p(fr, cbk, q, ref, allow_i=False, max_bytes=0, pre=pre)
        self.stats['rate_capped'] = self.stats.get('rate_capped', 0) + 1
        return res

    def encode(self, rgb_frames, want_model=False, overhead=None, cbk=None):
        """Encodes one GOP. overhead[k]: the bytes frame k's packet takes besides
        its video (packet header, audio, padding).

        Peak-rate cap (prm peak_bytes per window of prm win frames, about one
        second): every window of `win` consecutive packets of the file holds at
        most peak_bytes, across GOP boundaries too, although GOPs are coded in
        parallel. The GOPs agree on a fixed contract at their boundaries: each
        GOP assumes that the `win - 1` packets before it took p bytes each,
        where p leaves room for the largest possible I-frame (with up to 511
        bytes of sector padding before it), and keeps each of its own last
        `win - 1` packets (but its I-frame) at most p. Inside the GOP the
        window slides over the real packet sizes."""
        frames = [Frame(f, self.prm['var_thr']) for f in rgb_frames]
        if cbk is None:
            cbk = self.train(frames)
        G = len(frames)
        overhead = list(overhead) if overhead is not None else [8 + 3] * G
        skippable = self.prm.get('skippable', False)
        B = int(self.prm.get('peak_bytes') or 0)
        win = max(1, int(self.prm.get('win', 20)))
        if B:
            imax = self.i_size_max() + overhead[0] + 3 + 511
            p = max(256, (B - imax) // max(1, win - 1))
            hist0 = [p] * (win - 1)
        else:
            p, hist0 = 0, []
        qs = [None] * G
        done = []          # per frame: dict(data, kind, flag, shown, next_ref, next_force, stats, hist)
        shrink = {}        # skippable frame -> fraction of its room (0: empty)
        k = 0
        while k < G:
            fr = frames[k]
            if qs[k] is None:
                qs[k] = self.quantise(fr, cbk)
            q = qs[k]
            hist = done[-1]['hist'] if done else hist0
            stats_before = dict(self.stats)
            if B:
                room = B - sum(hist[len(hist) - (win - 1):]) if win > 1 else B
                if k and k >= G - (win - 1):
                    room = min(room, p)
                vroom = room - overhead[k] - (511 if k == 0 else 0)
            else:
                room = vroom = 1e12
            ref_in = done[-1]['next_ref'] if done else None
            self.force = done[-1]['next_force'] if done else None
            self.conv = None
            conv = int(self.prm.get('converge', 0))
            if conv and k and k >= G - 2 * conv and not (skippable and k % 2 == 1):
                # The next GOP's I-frame (same codebook) draws every block as nearest to
                # the source; the P-frames left blocks that changed a little as they were.
                # Here the last reference frames move a share of those blocks to what an
                # I-frame draws now, so the I-frame changes little (else the whole
                # picture changes a little at once: a flicker).
                left = sum(1 for j in range(k, G) if not (skippable and j % 2 == 1))
                st0 = dict(self.stats)
                target = self.encode_i(fr, cbk, q)[1]
                self.stats = st0
                drift = (target[0] != ref_in[0]) | (target[1] != ref_in[1]) | (target[2] != ref_in[2])
                bl = drift.reshape(drift.shape[0] // 4, 4, drift.shape[1] // 4, 4).any((1, 3))
                pick = (np.add.outer(np.arange(bl.shape[0]) * 7, np.arange(bl.shape[1]) * 3) + k) % left == 0
                self.conv = np.repeat(np.repeat(bl & pick, 4, 0), 4, 1) & drift
            res = None
            if k:
                f = shrink.get(k, 1.0)
                res = self.encode_p_capped(fr, cbk, q, ref_in, vroom * f if f > 0 else 0, empty=(f == 0))
            if res is None:
                data, shown = self.encode_i(fr, cbk, q)
                kind = PKT_I
            else:
                data, shown = res
                kind = PKT_P
            size = overhead[k] + len(data) + (511 if k == 0 else 0)
            if B and size > room and self.force is not None and shrink.get(k - 1, 1.0) > 0:
                # the forced rewrites of the skippable frame before do not fit:
                # code that frame smaller (finally: as a repeat) and this one again
                f = shrink.get(k - 1, 1.0)
                shrink[k - 1] = f * 0.5 if f > 0.2 else 0.0
                self.stats = done[-1]['stats']
                done.pop()
                k -= 1
                self.stats['rewrite_shrinks'] = self.stats.get('rewrite_shrinks', 0) + 1
                continue
            nonref = skippable and k % 2 == 1
            entry = dict(data=data, kind=kind, flag=1 if nonref else 0, shown=shown, stats=stats_before,
                         hist=(hist + [size])[-(win - 1):] if B and win > 1 else hist)
            if nonref:
                # every second frame of a GOP is skippable (not a reference): the
                # next frame is coded against the picture before it and rewrites
                # everything this one changed
                entry['next_ref'] = ref_in
                entry['next_force'] = (shown[0] != ref_in[0]) | (shown[1] != ref_in[1]) | (shown[2] != ref_in[2])
            else:
                entry['next_ref'] = shown
                entry['next_force'] = None
            done.append(entry)
            k += 1
        self.stats['skippable'] = sum(e['flag'] for e in done)
        packets = [e['data'] for e in done]
        kinds = [e['kind'] for e in done]
        flags = [e['flag'] for e in done]
        model = np.stack([model_rgb555(e['shown'], cbk) for e in done]) if want_model else None
        return packets, kinds, flags, model, self.stats


def encode_gop_task(args):
    frames, height, prm, want_model, overhead, cbk = args
    t = time.time()
    enc = GopEncoder(height, prm)
    packets, kinds, flags, model, stats = enc.encode(frames, want_model, overhead, cbk)
    stats['seconds'] = time.time() - t
    return packets, kinds, flags, model, stats


# --------------------------------------------------------------------------
# Audio
# --------------------------------------------------------------------------
IMA_INDEX = [-1, -1, -1, -1, 2, 4, 6, 8]
IMA_STEP = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66,
            73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408,
            449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
            2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630,
            9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767]
assert len(IMA_STEP) == 89


def adpcm_encode(s16, pred, index):
    """IMA ADPCM (4 bits per sample, low nibble first). Returns bytes, pred, index."""
    out = bytearray((len(s16) + 1) // 2)
    for i, x in enumerate(s16.tolist()):
        step = IMA_STEP[index]
        diff = x - pred
        code = 0
        if diff < 0:
            code = 8
            diff = -diff
        delta = step >> 3
        if diff >= step:
            code |= 4; diff -= step; delta += step
        step >>= 1
        if diff >= step:
            code |= 2; diff -= step; delta += step
        step >>= 1
        if diff >= step:
            code |= 1; delta += step
        pred = pred - delta if code & 8 else pred + delta
        pred = -32768 if pred < -32768 else 32767 if pred > 32767 else pred
        index += IMA_INDEX[code & 7]
        index = 0 if index < 0 else 88 if index > 88 else index
        if i & 1:
            out[i >> 1] |= code << 4
        else:
            out[i >> 1] = code
    return bytes(out), pred, index


def adpcm_decode(data, n, pred, index):
    """Reference decoder (the player's audio.c does the same)."""
    res = np.zeros(n, np.int32)
    for i in range(n):
        code = (data[i >> 1] >> (4 * (i & 1))) & 15
        step = IMA_STEP[index]
        delta = step >> 3
        if code & 4: delta += step
        if code & 2: delta += step >> 1
        if code & 1: delta += step >> 2
        pred = pred - delta if code & 8 else pred + delta
        pred = max(-32768, min(32767, pred))
        index = max(0, min(88, index + IMA_INDEX[code & 7]))
        res[i] = pred
    return res


def shape9(values):
    """16-bit samples to the player's 9-bit sound (gbv_audio.c SHAPE, 2.0): steps
    of 128 with gbamp3's first-order noise shaping; returns the 9-bit values
    (-256..254), which the GBA plays as a + b on DirectSound A and B."""
    out = np.zeros(len(values), np.int16)
    e = 0
    for i, v in enumerate(values):
        x = max(-32768, min(32511, int(v) + e))
        q = (x + 64) >> 7
        e = x - (q << 7)
        out[i] = q
    return out


def shape8(values):
    """16-bit samples to 8 bits as the player does (gbv_audio.c shape8, gbamp3's
    GAC output): first-order noise shaping, the error of each sample carried into
    the next (reference for the tests)."""
    out = np.zeros(len(values), np.int8)
    e = 0
    for i, v in enumerate(values):
        x = max(-32768, min(32639, int(v) + e))
        q = (x + 128) >> 8
        e = x - (q << 8)
        out[i] = q
    return out


# --------------------------------------------------------------------------
# Container
# --------------------------------------------------------------------------
FPS_CHOICES = {'15': REFRESH / 4, '20': REFRESH / 3, '24': REFRESH * 2 / 5, '30': REFRESH / 2}
MAX_FPS = REFRESH / 2          # 30 (29.86): back in 4.0 (dropped in 1.3; the 2.0 player plays it, peak rate 104 by default)
SIZES = {'240x160': (160, 160), '240x136': (136, 136), '240x100': (104, 100)}   # name: (coded height, picture height)


def auto_size(width, height, fit):
    """(coded height, picture height) of --size auto (3.0): a source wider
    than 3:2 converted with black bars keeps only its picture lines (16:9:
    136, 2.39:1: 100), the player draws the bars (and its Zoom, Stretch and
    Fill fill the screen with them); 3:2 and narrower, or another fit:
    240x160. The picture height is even, the coded one a multiple of 8."""
    if fit not in ('bars', 'pad') or not width or not height or width * 2 <= height * 3:
        return 160, 160
    ph = int(round(240 * height / width))
    ph = max(48, min(160, ph + (ph & 1)))
    return (ph + 7) // 8 * 8, ph


def size_of(name, fit, width=0, height=0):
    """(coded height, picture height) of a --size choice."""
    return auto_size(width, height, fit) if name == 'auto' else SIZES[name]


def snap_fps(fps, exact):
    if str(fps) in FPS_CHOICES:
        return FPS_CHOICES[str(fps)]
    fps = float(fps)
    f = Fraction(fps).limit_denominator(100000)
    if not exact:
        for k in (Fraction(1), Fraction(3, 2), Fraction(2), Fraction(5, 2), Fraction(3), Fraction(4), Fraction(5), Fraction(6)):
            r = REFRESH / k
            if abs(float(r) - fps) / fps < 0.01:
                return r
    return f




# --------------------------------------------------------------------------
# ffmpeg (input of any format it reads)
# --------------------------------------------------------------------------
class ConvertError(Exception):
    """A problem to tell the user (no ffmpeg, an input it cannot read...)."""


class Cancelled(Exception):
    """The conversion was cancelled (convert's `cancel`)."""


FFMPEG_MISSING = ('ffmpeg was not found. Install ffmpeg (Linux: "sudo apt install ffmpeg"; Windows: use the '
                  'packaged converter, which includes it) or the Python package imageio-ffmpeg '
                  '("pip install imageio-ffmpeg"), or set GBV_FFMPEG to the ffmpeg program.')


def find_ffmpeg():
    """The ffmpeg program: $GBV_FFMPEG when set, else the one bundled with
    the packaged converter (ffmpeg/ in its files), else the one of the
    imageio-ffmpeg package, else ffmpeg on the PATH. ConvertError when there
    is none."""
    import shutil
    env = os.environ.get('GBV_FFMPEG')
    if env:
        exe = shutil.which(env) or (env if os.path.isfile(env) else None)
        if not exe:
            raise ConvertError(f'GBV_FFMPEG is set to "{env}", which is not a program. ' + FFMPEG_MISSING)
        return exe
    if getattr(sys, 'frozen', False):
        exe = os.path.join(getattr(sys, '_MEIPASS', os.path.dirname(sys.executable)), 'ffmpeg',
                           'ffmpeg.exe' if sys.platform == 'win32' else 'ffmpeg')
        if os.path.isfile(exe):
            return exe
    try:
        import imageio_ffmpeg
        exe = imageio_ffmpeg.get_ffmpeg_exe()
        if exe and (os.path.isfile(exe) or shutil.which(exe)):
            return exe
    except Exception:
        pass
    exe = shutil.which('ffmpeg')
    if not exe:
        raise ConvertError(FFMPEG_MISSING)
    return exe


def popen_kw():
    """subprocess keywords: no console window for ffmpeg on Windows."""
    if sys.platform == 'win32':
        return dict(creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0x08000000))
    return {}


def _clock(s):
    h, m, sec = s.split(':')
    return int(h) * 3600 + int(m) * 60 + float(sec)


def probe(path):
    """What ffmpeg says about a file: dict(duration (s or None), width,
    height (as shown: rotation and the display aspect applied), fps,
    has_video, has_audio, audio). ConvertError when ffmpeg cannot read it."""
    import re
    if not os.path.isfile(path):
        raise ConvertError(f'{path}: no such file')
    p = subprocess.run([find_ffmpeg(), '-hide_banner', '-nostdin', '-i', path], capture_output=True, **popen_kw())
    err = p.stderr.decode('utf-8', 'replace')
    info = dict(duration=None, width=0, height=0, fps=0.0, has_video=False, has_audio=False, audio='')
    m = re.search(r'Duration: (\d+:\d+:\d+(?:\.\d+)?)', err)
    if m:
        info['duration'] = _clock(m.group(1))
    for line in err.splitlines():
        if ' Video: ' in line and not info['has_video'] and 'attached pic' not in line:
            info['has_video'] = True
            m = re.search(r', (\d{2,5})x(\d{2,5})', line)
            if m:
                info['width'], info['height'] = int(m.group(1)), int(m.group(2))
            m = re.search(r'DAR (\d+):(\d+)', line)
            if m and info['height'] and int(m.group(2)):
                info['width'] = int(round(info['height'] * int(m.group(1)) / int(m.group(2))))
            m = re.search(r'([\d.]+) fps', line) or re.search(r'([\d.]+) tbr', line)
            if m:
                info['fps'] = float(m.group(1))
        elif ' Audio: ' in line and not info['has_audio']:
            info['has_audio'] = True
            info['audio'] = line.split(' Audio: ', 1)[1].strip()
        elif 'rotation of' in line:
            m = re.search(r'rotation of (-?[\d.]+)', line)
            if m and round(abs(float(m.group(1)))) % 180 == 90:
                info['width'], info['height'] = info['height'], info['width']
    if not info['has_video']:
        last = [ln for ln in err.strip().splitlines() if ln.strip()]
        why = last[-1].strip() if last else 'no output from ffmpeg'
        raise ConvertError(f'{os.path.basename(path)}: not a video ffmpeg can read ({why})')
    return info


def scale_filter(height, fit, picture=None):
    """ffmpeg filter: the picture scaled into 240 x `picture` lines (bars /
    crop / stretch), centred in the coded 240 x `height`."""
    ph = picture or height
    if fit == 'stretch':
        sc = f'scale=240:{ph}:flags=area'
    elif fit in ('bars', 'pad'):
        sc = f'scale=w=240:h={ph}:force_original_aspect_ratio=decrease:flags=area,pad=240:{ph}:(ow-iw)/2:(oh-ih)/2'
    else:
        sc = f'scale=w=240:h={ph}:force_original_aspect_ratio=increase:flags=area,crop=240:{ph}'
    if ph != height:
        sc += f',pad=240:{height}:0:{(height - ph) // 2}'
    return sc + ',setsar=1'


def video_filter(fps, height, fit, extra, picture=None):
    """ffmpeg filter: frame rate, then scale_filter."""
    # start_time=0: the pictures start at the file's time 0 like the sound (a
    # picture that starts later is held from 0), so picture and sound line up
    chain = [f'fps=fps={fps.numerator}/{fps.denominator}:start_time=0', scale_filter(height, fit, picture)]
    if extra:
        chain.append(extra)
    return ','.join(chain) + ',format=rgb24'


def _trim(start, duration):
    return (['-ss', str(start)] if start else []), (['-t', str(duration)] if duration else [])


def _stderr_tail(f, n=4):
    try:
        f.seek(0)
        lines = [ln for ln in f.read().decode('utf-8', 'replace').splitlines() if ln.strip()]
        return ' / '.join(lines[-n:])
    except Exception:
        return ''


class FrameReader:
    """The source's frames at the frame rate, scaled into 240 x height (RGB),
    read from an ffmpeg process; close() stops it."""

    def __init__(self, path, fps, height, fit, start, duration, extra, picture=None, ffmpeg=None):
        ss, t = _trim(start, duration)
        cmd = [ffmpeg or find_ffmpeg(), '-v', 'error', '-nostdin', *ss, '-i', path, *t,
               '-an', '-sn', '-dn', '-vf', video_filter(fps, height, fit, extra, picture), '-f', 'rawvideo', '-']
        self.height = height
        self.err = tempfile.TemporaryFile()
        self.proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=self.err, stdin=subprocess.DEVNULL, **popen_kw())
        self.frames = 0

    def __iter__(self):
        n = W * self.height * 3
        while True:
            buf = self.proc.stdout.read(n)
            if len(buf) < n:
                break
            self.frames += 1
            yield np.frombuffer(buf, np.uint8).reshape(self.height, W, 3)
        self.proc.stdout.close()
        self.proc.wait()

    def error(self):
        """ffmpeg's last messages when it failed, else ''."""
        if self.proc.poll() not in (None, 0):
            return _stderr_tail(self.err)
        return ''

    def close(self):
        if self.proc.poll() is None:
            self.proc.kill()
        try:
            self.proc.stdout.close()
        except Exception:
            pass
        self.proc.wait()
        self.err.close()


def frame_reader(path, fps, height, fit, start, duration, extra, picture=None):
    """Generator of frames (see FrameReader)."""
    r = FrameReader(path, fps, height, fit, start, duration, extra, picture)
    try:
        yield from r
    finally:
        r.close()


class AudioReader:
    """The source's sound, mono 16-bit at `rate`, decoded by ffmpeg into a
    temporary file (a film's sound does not have to fit in memory) while the
    picture is encoded; samples(a, b) waits for it.

    The sound is placed by its timestamps, as the pictures are: from the
    file's time 0 (sound that starts later is preceded by silence) and gaps
    in it filled with silence (aresample async), so a film whose sound has
    holes or starts late stays in step all the way. exact: the rate the GBA
    really plays (16777216 / timer reload); when it is not the whole number
    ffmpeg made, a sample is repeated or left out now and then (every few
    seconds at most) so the sound keeps the GBA's time over hours.

    level (2.0): 'auto' makes the sound as loud as it can be without
    clipping (its loudest 1/10000 reaches 90 % of full scale; at most 20 dB
    louder, at most 6 dB quieter), 'dynamic' first evens out quiet and loud
    passages (ffmpeg dynaudnorm: speech after an explosion), 'off' keeps the
    source's level. gain_db is applied on top; peaks above 85 % of full
    scale are rounded off by a soft limiter instead of clipping. A small
    speaker and 9-bit output need loud sound: films are often mixed 20 or
    30 dB below full scale."""

    LEVEL_TARGET = 0.9 * 32767
    LEVEL_QUANTILE = 0.9999
    KNEE = 0.85 * 32767

    def __init__(self, path, rate, start, duration, gain_db, tmpdir=None, ffmpeg=None, exact=None, level='off'):
        ss, t = _trim(start, duration)
        self.ratio = float(rate) / float(exact) if exact else 1.0
        self.level, self.user_gain = level, 10.0 ** (gain_db / 20.0)
        self.gain = 1.0          # the whole gain (levelling and gain_db), known once decoded
        chain = [f'aresample=async=1000:first_pts=0']
        if level == 'dynamic':
            chain.append('dynaudnorm=f=400:g=15:p=0.9:m=8:r=0.25')
        af = ['-af', ','.join(chain)]
        self.file = tempfile.NamedTemporaryFile(prefix='gbv-', suffix='.pcm', dir=tmpdir, delete=False)
        self.err = tempfile.TemporaryFile()
        cmd = [ffmpeg or find_ffmpeg(), '-v', 'error', '-nostdin', '-y', *ss, '-i', path, *t,
               '-vn', '-sn', '-dn', '-ac', '1', '-ar', str(rate), *af, '-f', 's16le', self.file.name]
        self.file.close()
        self.proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=self.err, stdin=subprocess.DEVNULL, **popen_kw())
        self.data = None
        self.silent = False

    def wait(self, cancel=None):
        if self.data is not None:
            return
        while True:
            try:
                self.proc.wait(timeout=0.2)
                break
            except subprocess.TimeoutExpired:
                if cancel is not None and cancel():
                    raise Cancelled()
        size = os.path.getsize(self.file.name) // 2
        if self.proc.returncode != 0 or size == 0:
            self.silent = True
            self.data = np.zeros(0, np.int16)
        else:
            self.data = np.memmap(self.file.name, np.int16, 'r', shape=(size,))
        g = 1.0
        if self.level != 'off' and len(self.data):
            hist = np.zeros(32769, np.int64)
            for i in range(0, len(self.data), 1 << 22):
                hist += np.bincount(np.abs(np.asarray(self.data[i:i + (1 << 22)], np.int32)), minlength=32769)
            loud = int(np.searchsorted(np.cumsum(hist), self.LEVEL_QUANTILE * len(self.data)))
            if loud > 0:
                g = min(10.0, max(0.5, self.LEVEL_TARGET / loud))
        self.gain = g * self.user_gain

    def _shape(self, chunk):
        """The gain and the soft limiter (int32 in, int32 out)."""
        if self.gain == 1.0:
            return chunk
        x = chunk * self.gain
        k = self.KNEE
        r = 32767 - k
        m = np.abs(x)
        over = m > k
        if over.any():
            x[over] = np.sign(x[over]) * (k + r * np.tanh((m[over] - k) / r))
        return np.round(x).astype(np.int32)

    def samples(self, a, n, cancel=None):
        """Samples a..a+n-1 at the GBA's exact rate (int32), levelled, zeros past the end."""
        return self._shape(self._samples(a, n, cancel))

    def _samples(self, a, n, cancel=None):
        self.wait(cancel)
        if self.ratio != 1.0:
            idx = np.floor((np.arange(a, a + n, dtype=np.float64)) * self.ratio).astype(np.int64)
            idx = idx[idx < len(self.data)]
            chunk = np.asarray(self.data[idx], np.int32) if len(idx) else np.zeros(0, np.int32)
            if len(chunk) < n:
                chunk = np.concatenate([chunk, np.zeros(n - len(chunk), np.int32)])
            return chunk
        chunk = np.asarray(self.data[a:a + n], np.int32)
        if len(chunk) < n:
            chunk = np.concatenate([chunk, np.zeros(n - len(chunk), np.int32)])
        return chunk

    def close(self):
        if self.proc.poll() is None:
            self.proc.kill()
            self.proc.wait()
        self.data = None
        self.err.close()
        try:
            os.unlink(self.file.name)
        except OSError:
            pass


def gop_splitter(frames, max_gop, min_gop, scene_thr, even=False):
    """Groups frames into GOPs: at most max_gop frames, new GOP at a scene cut,
    i.e. a picture change above scene_thr (mean |dY|) that is also 3 times the
    recent average change (a zoom or pan changes every frame a lot, but evenly).
    A GOP that reaches max_gop without a cut ends where the picture changed most
    in its second half. Yields (frames, starts at a cut or the start, the next
    GOP goes on in the same shot).
    even: every GOP but the last has an even number of frames (a cut on an odd
    count waits a frame), so every I-frame and every reference frame has an
    even number: at 23.89 fps (2.5 refreshes a picture) those are the pictures
    the player decodes in 3 refreshes, the skippable ones get the 2-refresh slots."""
    if even:
        max_gop -= max_gop % 2
        min_gop += min_gop % 2
    gop, dys = [], []          # dys[k]: the change into gop[k]
    prev_y = None
    recent = None
    cut_wait = False
    at_cut = True              # (the GOP being gathered starts at a cut, or the start)
    for f in frames:
        y = f[::2, ::2].astype(np.float32).mean(-1)
        cut = False
        dy = 0.0
        if prev_y is not None:
            dy = float(np.abs(y - prev_y).mean())
            cut = dy > scene_thr and (recent is None or dy > 3 * recent) and len(gop) >= min_gop
            recent = dy if recent is None else 0.8 * recent + 0.2 * dy
        prev_y = y
        if even and (cut or cut_wait) and len(gop) % 2:
            cut, cut_wait = False, True       # (the cut's I-frame one picture later)
        elif cut_wait:
            cut, cut_wait = True, False
        if gop and cut:
            yield np.stack(gop), at_cut, False
            at_cut = True
            gop, dys = [], []
        elif len(gop) >= max_gop:
            lo = max(min_gop, max_gop // 2, 1)
            cand = [k for k in range(lo, len(gop)) if not (even and k % 2)]
            k = max(cand, key=lambda c: dys[c]) if cand else len(gop)
            yield np.stack(gop[:k]), at_cut, True
            at_cut = False
            gop, dys = gop[k:], dys[k:]
        gop.append(f)
        dys.append(dy)
    if gop:
        yield np.stack(gop), at_cut, False


def info_main(paths):
    """--info: prints the header and index summary of .gbvideo files; refuses
    files of another major version (exit 1)."""
    bad = 0
    for path in paths:
        try:
            h, idx = gbvfile.read(path)
        except (gbvfile.FormatError, OSError) as e:
            print(f'{path}: {e}', file=sys.stderr)
            bad += 1
            continue
        fps = h['fps_num'] / h['fps_den']
        print(f'{path}: format {h["major"]}.{h["minor"]}, 240x{h["height"]} at line {h["y_offset"]}, '
              f'{h["frames"]} frames at {fps:.3f} fps ({h["frames"] / fps:.1f} s), '
              f'audio {["none", "PCM", "IMA ADPCM", "GAC"][h["audio_format"]]} {h["audio_rate"]} Hz, '
              f'{h["index_count"]} keyframes, skippable frames {"yes" if h["flags"] & FLAG_SKIPPABLE else "no"}, '
              f'peak {h["peak_bytes"] / 1024:.0f} KiB per second, data {h["data_bytes"]} bytes, encoder "{h["encoder"]}"')
    return 1 if bad else 0


# --------------------------------------------------------------------------
# Options and the conversion (shared by this command line and the window)
# --------------------------------------------------------------------------
DEFAULT_PEAK_RATE = 160.0        # KiB/s, the whole stream (docs/gbvideo-format.md; 3.0: was 104)
DEFAULT_PEAK_RATE_30 = 104.0     # at 30 fps (4.0): decoding 30 pictures a second leaves less time to read


def default_peak_rate(fps):
    """The peak rate the converter uses unless one is given (4.0): 104 KiB/s at
    30 fps (measured: 160 makes a fast pan late on a slow card), else 160."""
    try:
        fast = float(fps) > 25.5          # 30, 29.97: snapped to 29.86 (2 refreshes a picture)
    except ValueError:
        fast = False
    return DEFAULT_PEAK_RATE_30 if fast else DEFAULT_PEAK_RATE
AUDIO_RATES = (10512, 13379, 18157, 21024, 26758, 32768)


def build_parser():
    ap = argparse.ArgumentParser(prog='gbvconv', description=__doc__.split('\n\n')[0],
                                 epilog='gbvconv.py --info FILE... prints what a .gbvideo file holds.')
    ap.add_argument('input')
    ap.add_argument('output')
    ap.add_argument('--size', choices=['auto', *SIZES], default='auto',
                    help='picture size: auto (default: a widescreen source with black bars keeps only its picture '
                         'lines, the player draws the bars), 240x160 full screen, 240x136 16:9, 240x100 2.4:1')
    ap.add_argument('--fit', choices=['bars', 'crop', 'stretch', 'pad'], default='bars',
                    help='how the source fills the size: bars (keep the whole picture, black bars; default), '
                         'crop (fill, cut the edges), stretch')
    ap.add_argument('--fps', default='24',
                    help='frame rate: 15, 20, 24 (default) or 30 (59.7275 / 4, / 3, / 2.5, / 2); other values up to 30 are '
                         'snapped to 59.7275/k when within 1%%. 30 fps: peak rate 104 unless given')
    ap.add_argument('--exact-fps', action='store_true', help='do not snap the frame rate to the GBA refresh')
    ap.add_argument('--gba-24', action='store_true',
                    help='at 24 fps, use the GBA\'s 23.89 fps (2.5 refreshes a picture) also for a film made at 23.976 '
                         'or 24 fps (a picture is then left out every 12 / 9 s)')
    # (tests only: files faster than 24 fps, as 1.2 and before made them, which the player still plays)
    ap.add_argument('--test-fast-fps', action='store_true', help=argparse.SUPPRESS)
    ap.add_argument('--height', type=int, help='coded picture height (multiple of 8, <= 160); overrides --size')
    ap.add_argument('--keyint', type=float, default=4.0,
                    help='longest GOP in seconds (keyframe interval, default 4; a GOP that reaches it ends where the picture '
                         'changes most in its second half)')
    ap.add_argument('--warm-codebook', type=float, default=0.05,
                    help='a new codebook in the middle of a shot starts from the old one when that ends within this much '
                         'more error than one started afresh (default 0.05)')
    ap.add_argument('--converge', type=float, default=0.7,
                    help='seconds before an I-frame that keeps the codebook in which the picture is moved, a little at a '
                         'time, to what the I-frame draws (default 0.7; 0: off)')
    ap.add_argument('--keep-codebook', type=float, default=0.5,
                    help='a GOP that does not start at a scene cut keeps the codebook of the one before when that fits its '
                         'pictures within this much more error than a new one (default 0.5: 50%%; 0: always a new one): '
                         'an I-frame with a new codebook draws a quiet picture a little differently, a flicker')
    ap.add_argument('--min-keyint', type=int, default=0,
                    help='shortest GOP in frames at a scene cut (default: one second of frames)')
    ap.add_argument('--scene', type=float, default=28.0, help='scene-cut threshold (mean |dY|); 0 = off')
    ap.add_argument('--even-gops', action=argparse.BooleanOptionalAction, default=False,
                    help='24 fps: keyframes only on even pictures, the 3-refresh ones (a cut on an odd one waits a '
                         'picture, which then draws the new scene as a smeared P-frame). Off by default since 2.0: '
                         'mode 4 decodes a keyframe in a 2-refresh slot in time')
    ap.add_argument('--quality', choices=list(PRESETS), default='medium')
    ap.add_argument('--threshold', type=float, help='update threshold (overrides the preset)')
    ap.add_argument('--codebook', type=int, help='codebook entries, <= 255 (overrides the preset)')
    ap.add_argument('--seg-slack', type=float, help='extra error allowed to use 4/6-bit segments, x threshold')
    ap.add_argument('--color-slack', type=float, help='extra MSE per pixel allowed for 4x4 colour blocks')
    ap.add_argument('--var-thr', type=float, help='flatness threshold of colour blocks')
    ap.add_argument('--no-motion', action='store_true')
    ap.add_argument('--force-i', type=float, default=0.7, help='updated fraction above which a P-frame becomes an I-frame')
    ap.add_argument('--skippable', action=argparse.BooleanOptionalAction, default=True,
                    help='make every second frame of a GOP a non-reference frame the player may skip (default on)')
    ap.add_argument('--peak-rate', type=float, default=None,
                    help='peak rate cap in KiB/s: the most the player reads in any one second (whole stream: '
                         'picture, sound and padding); default 160 (at 30 fps 104); 0 = no cap')
    ap.add_argument('--audio', choices=['none', 'pcm', 'adpcm', 'gac'], default='gac',
                    help='sound format (mono): gac (default; gbamp3\'s GAC codec, about 9.3 KiB/s at 32768 Hz) or none '
                         '(3.0: adpcm and pcm are kept for tests only)')
    ap.add_argument('--rate', type=int, default=32768,
                    help='audio rate in Hz (default 32768, the GBA sound output\'s own rate; e.g. 10512, 13379, '
                         '18157, 21024, 26758)')
    ap.add_argument('--gain', type=float, default=0.0, help='audio gain in dB (on top of --level)')
    ap.add_argument('--level', choices=['auto', 'dynamic', 'off'], default='auto',
                    help='sound level: auto (default; as loud as it goes without clipping), dynamic (also evens out '
                         'quiet and loud passages), off (as in the source)')
    ap.add_argument('--title', default='', help='title stored in the header (default: the input file name)')
    ap.add_argument('--filter', default='', help='extra ffmpeg video filter after scaling')
    ap.add_argument('--start', type=float, default=0.0, help='start at this time of the input (seconds)')
    ap.add_argument('--duration', type=float, default=0.0, help='convert this many seconds (0: to the end)')
    ap.add_argument('--workers', type=int, default=max(1, (os.cpu_count() or 2)),
                    help='encoder processes (default: one per CPU core); the file does not depend on it')
    ap.add_argument('--stats', help='write a JSON summary here')
    ap.add_argument('--model', help='write the decoder picture the encoder expects (raw RGB555, frame after frame)')
    ap.add_argument('--quiet', action='store_true', help='no progress line')
    return ap


def parse_options(argv):
    """Parsed and checked options (ConvertError for bad values)."""
    a = build_parser().parse_args(argv)
    height, picture = SIZES[a.size] if a.size != 'auto' else (None, None)   # (auto: from the source, in convert)
    if a.height is not None:
        height = picture = a.height
    if height is not None and (height % 8 or not 8 <= height <= 160):
        raise ConvertError('height must be a multiple of 8 between 8 and 160')
    if a.audio != 'none' and not 4000 <= a.rate <= 65536:
        raise ConvertError('audio rate must be between 4000 and 65536 Hz')
    if a.peak_rate is None:
        a.peak_rate = default_peak_rate(a.fps)
    if a.peak_rate < 0 or (0 < a.peak_rate < 16):
        raise ConvertError('peak rate must be 0 (no cap) or at least 16 KiB/s')
    if a.start < 0 or a.duration < 0:
        raise ConvertError('start and duration must not be negative')
    a.coded_height, a.picture_height = height, picture
    return a


FILM_FPS = (Fraction(24000, 1001), Fraction(24))


def film_fps(a, fps):
    """The frame rate for --fps 24: a film made at 23.976 or 24 fps keeps its
    own rate (every picture, at its own speed; the player shows each for 2 or
    3 refreshes, a picture a refresh shorter about every 5 s); anything else
    the GBA's 23.89 (2.5 refreshes)."""
    if a.gba_24 or a.exact_fps or fps != FPS_CHOICES['24']:
        return fps
    try:
        src = probe(a.input)['fps']
    except ConvertError:
        return fps
    for f in FILM_FPS:
        if abs(src - float(f)) < 0.01:
            return f
    return fps


def _expected_frames(a, fps):
    """Frames the conversion will have (for progress), or None when unknown;
    ConvertError when ffmpeg cannot read the input."""
    dur = probe(a.input)['duration']
    if dur is None:
        return None
    dur = max(0.0, dur - a.start)
    if a.duration:
        dur = min(dur, a.duration)
    return max(1, int(round(dur * float(fps))))


def _pool(workers):
    """The encoder processes. They are started fresh (spawn) on every system,
    so a conversion from the window's thread is safe (no fork of a process
    with threads) and works the same as on Windows."""
    import multiprocessing
    return ProcessPoolExecutor(workers, mp_context=multiprocessing.get_context('spawn'))


def _stop_pool(ex):
    """Cancel pending work and end every encoder process. The pool's manager
    thread may still start a worker just after shutdown, and shutdown itself
    can clear the pool's own list before the workers have ended, so the
    workers are collected before and after shutdown and waited for until none
    is alive (up to 5 s), then killed."""
    procs = set((getattr(ex, '_processes', None) or {}).values())
    ex.shutdown(wait=False, cancel_futures=True)
    deadline = time.monotonic() + 5
    while True:
        procs |= set((getattr(ex, '_processes', None) or {}).values())
        alive = [pr for pr in procs if pr.is_alive()]
        if not alive:
            return
        for pr in alive:
            try:
                pr.terminate() if time.monotonic() < deadline else pr.kill()
            except Exception:
                pass
        for pr in alive:
            pr.join(0.1)
        if time.monotonic() > deadline + 1:
            return


def convert(a, progress=None, cancel=None):
    """Converts a.input to a.output (options from parse_options). progress:
    called with a dict (frames done, frames expected or None, seconds) after
    every GOP; cancel: called often, returns True to stop (Cancelled is raised,
    nothing is left behind). Returns the summary dict; ConvertError for
    problems to show the user."""
    ffmpeg = find_ffmpeg()
    if not os.path.isfile(a.input):
        raise ConvertError(f'{a.input}: no such file')
    if os.path.abspath(a.input) == os.path.abspath(a.output):
        raise ConvertError('the output must not be the input')
    height, picture = a.coded_height, a.picture_height
    if height is None:                       # --size auto: the source's shape
        info = probe(a.input)
        height, picture = auto_size(info['width'], info['height'], a.fit)
    prm = dict(PRESETS[a.quality])
    for k in ('threshold', 'codebook', 'seg_slack', 'color_slack', 'var_thr'):
        if getattr(a, k) is not None:
            prm[k] = getattr(a, k)
    fps = film_fps(a, snap_fps(a.fps, a.exact_fps))
    if fps > MAX_FPS * Fraction(1001, 1000) and not a.test_fast_fps:
        raise ConvertError('frame rate at most 30')
    win = max(1, int(round(float(fps))))                  # the peak-rate window: one second of frames
    peak_bytes = int(a.peak_rate * 1024) if a.peak_rate > 0 else 0
    prm.update(skippable=a.skippable, peak_bytes=peak_bytes, win=win, fps=float(fps), motion=not a.no_motion,
               force_i=a.force_i, i_weight=3.0, train_max=20000, kmeans_iter=12, mc_max_updates=6,
               keep_cbk=a.keep_codebook, warm_cbk=a.warm_codebook)
    max_gop = max(1, int(round(float(fps) * a.keyint)))
    min_gop = a.min_keyint or win
    if peak_bytes:
        # the cap's GOP contract needs GOPs of at least one window (but the last)
        max_gop, min_gop = max(max_gop, win), max(min_gop, win)
    t0 = time.time()
    expected = _expected_frames(a, fps)
    cancelled = (lambda: False) if cancel is None else cancel
    outdir = os.path.dirname(os.path.abspath(a.output)) or '.'
    if not os.path.isdir(outdir):
        raise ConvertError(f'{outdir}: no such folder')

    afmt = {'none': AUDIO_NONE, 'pcm': AUDIO_PCM8, 'adpcm': AUDIO_ADPCM4, 'gac': AUDIO_GAC}[a.audio]
    reload = int(round(GBA_CLOCK / a.rate)) if afmt else 0
    exact_rate = Fraction(GBA_CLOCK, reload) if afmt else Fraction(0)

    def samples_until(n):
        return int(Fraction(n) * exact_rate / fps) if afmt else 0

    gac_sound = {}       # frame -> its GAC sound (coded with the GOP's task, written with its packet)

    def gac_code(f0, n):
        """GAC sound of frames f0..f0+n-1, all packets in parallel (gacv)."""
        s0, s1 = samples_until(f0), samples_until(f0 + n)
        x = np.asarray(audio.samples(s0, s1 - s0 + 2048 + gacv.UNIT, cancelled), np.int64)
        starts = [samples_until(f) - s0 for f in range(f0, f0 + n)]
        counts = [samples_until(f + 1) - samples_until(f) for f in range(f0, f0 + n)]
        for f, b in zip(range(f0, f0 + n), gacv.encode_packets(x, starts, counts)):
            gac_sound[f] = b

    def overhead(f0, n):
        """Bytes besides the video of the packets of frames f0..f0+n-1 (+3: video padding)."""
        if afmt == AUDIO_GAC:
            gac_code(f0, n)
            return [gbvfile.PKT_HEADER + gbvfile.pad4(len(gac_sound[f])) + 3 for f in range(f0, f0 + n)]
        return [gbvfile.PKT_HEADER + gbvfile.pad4(gbvfile.audio_bytes(afmt, samples_until(f + 1) - samples_until(f))) + 3
                for f in range(f0, f0 + n)]

    st = dict(pos=0, frame_no=0, audio_pos=0, adpcm=(0, 0), max_packet=0)
    index = []          # (frame, data offset, audio sample, adpcm pred, adpcm step)
    totals = {}
    sizes = []
    ends = []           # data offset after each frame's packet
    audio = reader = ex = data = model_f = None
    tmp_name = None
    done = False
    try:
        try:
            tmp = tempfile.NamedTemporaryFile(prefix='gbv-', suffix='.data', delete=False, dir=outdir)
        except OSError as e:
            raise ConvertError(f'cannot write in {outdir}: {e.strerror or e}')
        tmp_name, data = tmp.name, tmp
        if afmt:
            audio = AudioReader(a.input, a.rate, a.start, a.duration, a.gain, outdir, ffmpeg, exact_rate, a.level)
        model_f = open(a.model, 'wb') if a.model else None

        def write(b):
            data.write(b)
            st['pos'] += len(b)

        def put_gop(res):
            packets, kinds, flags, model, stats = res
            for k, v in stats.items():
                totals[k] = totals.get(k, 0) + v
            if st['pos'] % SECTOR:                      # GOPs start on a sector
                write(bytes(SECTOR - st['pos'] % SECTOR))   # kind 0 = padding up to the next sector
            index.append((st['frame_no'], st['pos'], st['audio_pos'], st['adpcm'][0], st['adpcm'][1]))
            for v, kind, flag in zip(packets, kinds, flags):
                n = samples_until(st['frame_no'] + 1) - st['audio_pos']
                abytes = b''
                if afmt:
                    chunk = audio.samples(st['audio_pos'], n, cancelled)
                    if afmt == AUDIO_PCM8:
                        abytes = np.clip(np.round(chunk / 256.0), -128, 127).astype(np.int8).tobytes()
                    elif afmt == AUDIO_GAC:
                        abytes = gac_sound.pop(st['frame_no'])
                    else:   # one continuous IMA ADPCM stream; each packet holds whole bytes
                        abytes, p2, i2 = adpcm_encode(chunk, *st['adpcm'])
                        st['adpcm'] = (p2, i2)
                if afmt == AUDIO_GAC:                   # (u16 video bytes, u16 sound bytes)
                    hdr = struct.pack('<BBHHH', kind, flag, n, len(v), len(abytes))
                else:
                    hdr = struct.pack('<BBHI', kind, flag, n, len(v))
                pkt = hdr + abytes + bytes(-len(abytes) % 4) + v + bytes(-len(v) % 4)
                if len(pkt) > MAX_PACKET:
                    raise ConvertError(f'packet of frame {st["frame_no"]} is {len(pkt)} bytes (> {MAX_PACKET})')
                st['max_packet'] = max(st['max_packet'], len(pkt))
                sizes.append((kind, len(v), len(abytes), len(pkt), flag))
                write(pkt)
                ends.append(st['pos'])
                st['audio_pos'] += n
                st['frame_no'] += 1
            if model_f is not None and model is not None:
                model_f.write(model.astype('<u2').tobytes())
            if progress:
                progress(dict(frames=st['frame_no'], expected=expected, seconds=time.time() - t0))

        reader = FrameReader(a.input, fps, height, a.fit, a.start, a.duration, a.filter, picture, ffmpeg)
        half = Fraction(REFRESH / fps).denominator == 2      # 24 fps: pictures of 2 and 3 refreshes in turn
        gops = gop_splitter(reader, max_gop, min_gop, a.scene if a.scene > 0 else 1e9, even=half and a.even_gops)
        want_model = model_f is not None
        submitted = 0

        prev_cbk = None

        def decide(gc):
            # The codebooks one after the other here, the GOPs in parallel. An I-frame
            # with a new codebook draws the whole picture again a little differently:
            # in the middle of a shot that shows as a flicker. So a GOP that does not
            # start at a cut keeps the codebook of the one before while it still fits
            # (prm keep_cbk); then the GOP before moves its last pictures, a little at
            # a time, to what the I-frame will draw (prm converge).
            nonlocal prev_cbk
            g, at_cut, goes_on = gc
            trainer = GopEncoder(height, prm)
            cbk = trainer.train([Frame(f, prm['var_thr']) for f in g], None if at_cut else prev_cbk)
            kept = bool(trainer.stats.get('cbk_kept', 0))
            totals['cbk_kept'] = totals.get('cbk_kept', 0) + kept
            prev_cbk = cbk
            return g, cbk, kept

        def task(item, next_keeps):
            nonlocal submitted
            g, cbk, _ = item
            gp = prm
            if next_keeps and a.converge > 0:
                gp = dict(prm, converge=int(round(a.converge * float(fps) / 2)))   # (reference frames)
            t = (g, height, gp, want_model, overhead(submitted, len(g)), cbk)
            submitted += len(g)
            return t

        def tasks():
            """The GOPs' tasks in order, each when the next GOP's codebook is known."""
            held = None
            for gc in gops:
                if cancelled():
                    raise Cancelled()
                item = decide(gc)
                if held is not None:
                    yield task(held, item[2])
                held = item
            if held is not None:
                yield task(held, False)

        def wait_result(fut):
            while True:
                try:
                    return fut.result(timeout=0.2)
                except FutureTimeout:
                    if cancelled():
                        raise Cancelled()

        if a.workers <= 1:
            for t in tasks():
                put_gop(encode_gop_task(t))
        else:
            ex = _pool(a.workers)
            pending = []
            for t in tasks():
                pending.append(ex.submit(encode_gop_task, t))
                while len(pending) > 2 * a.workers:
                    put_gop(wait_result(pending.pop(0)))
            for f in pending:
                put_gop(wait_result(f))
        if cancelled():
            raise Cancelled()
        frames = st['frame_no']
        if frames == 0:
            why = reader.error()
            raise ConvertError(f'{os.path.basename(a.input)}: no frames decoded' + (f' (ffmpeg: {why})' if why else '')
                               + (' — the start may be past the end' if a.start and not why else ''))
        warnings = []
        if audio is not None:
            audio.wait(cancelled)
            audio_gain = audio.gain
            if audio.silent:
                warnings.append('no sound in the input: the file has silence')
                print('warning: no audio stream, writing silence', file=sys.stderr)
        data.close()
        if model_f:
            model_f.close()

        pos = st['pos']
        index_offset = SECTOR
        data_offset = index_offset + ((len(index) * gbvfile.INDEX_ENTRY + SECTOR - 1) // SECTOR) * SECTOR
        entries = b''
        for i, (f, p, s, pr, stp) in enumerate(index):
            nxt = index[i + 1][1] if i + 1 < len(index) else pos
            entries += gbvfile.index_entry(f, s, data_offset + p, pr, stp, nxt - p)
        title = a.title or os.path.splitext(os.path.basename(a.input))[0]
        info = dict(width=W, height=height, fps_num=fps.numerator, fps_den=fps.denominator, frames=frames,
                    audio_format=afmt, audio_rate=a.rate if afmt else 0, audio_reload=reload,
                    index_offset=index_offset, index_count=len(index), data_offset=data_offset, data_bytes=pos,
                    codebook=prm['codebook'], max_packet=st['max_packet'], video_mode=VIDEO_MODE_VQ8,
                    flags=FLAG_SKIPPABLE if a.skippable else 0, audio_samples=st['audio_pos'],
                    y_offset=((160 - height) // 2) & ~1, peak_bytes=peak_bytes, picture_height=picture,
                    encoder=f'gbvconv {VERSION} q={a.quality} t={prm["threshold"]:g}', title=title)
        try:
            with open(a.output, 'wb') as out:
                out.write(gbvfile.build_header(info))
                out.write(entries + bytes(data_offset - index_offset - len(entries)))
                with open(tmp_name, 'rb') as src:
                    while True:
                        if cancelled():
                            raise Cancelled()
                        b = src.read(1 << 20)
                        if not b:
                            break
                        out.write(b)
                out.write(bytes(-(data_offset + pos) % SECTOR))
        except BaseException:
            try:
                os.unlink(a.output)
            except OSError:
                pass
            raise
        done = True
    except OSError as e:
        raise ConvertError(f'{e.filename or a.output}: {e.strerror or e}')
    finally:
        if ex is not None:
            if done:
                ex.shutdown()
            else:
                _stop_pool(ex)
        if reader is not None:
            reader.close()
        if audio is not None:
            audio.close()
        if data is not None and not data.closed:
            data.close()
        if model_f is not None and not model_f.closed:
            model_f.close()
        if tmp_name:
            try:
                os.unlink(tmp_name)
            except OSError:
                pass

    total = os.path.getsize(a.output)
    secs = frames / float(fps)
    vbytes = sum(s[1] for s in sizes)
    abytes = sum(s[2] for s in sizes)
    # the largest number of bytes in any `win` consecutive packets (padding included)
    e = np.array([0] + ends, np.int64)
    peak1 = int((e[win:] - e[:-win]).max()) if len(ends) >= win else int(e[-1])
    summary = dict(input=str(a.input), output=str(a.output), frames=frames, seconds=round(secs, 3),
                   fps=f'{fps.numerator}/{fps.denominator}', fps_float=round(float(fps), 4), height=height,
                   picture_height=picture, fit=a.fit, quality=a.quality, params={k: v for k, v in prm.items()},
                   audio=a.audio, audio_rate=a.rate if afmt else 0, audio_level=a.level if afmt else 'off',
                   audio_gain_db=round(20 * math.log10(audio_gain), 2) if afmt else 0.0, gops=len(index), bytes=total,
                   kib_per_s=round(total / 1024 / secs, 2), mib_per_min=round(total / 1048576 / secs * 60, 3),
                   video_kib_per_s=round(vbytes / 1024 / secs, 2), audio_kib_per_s=round(abytes / 1024 / secs, 2),
                   max_packet=st['max_packet'], peak_window_frames=win, peak_window_bytes=peak1,
                   peak_1s_kib_per_s=round(peak1 / 1024, 1), peak_cap_bytes=peak_bytes,
                   i_frames=sum(1 for s in sizes if s[0] == PKT_I), p_frames=sum(1 for s in sizes if s[0] == PKT_P),
                   skippable=a.skippable, skippable_frames=sum(1 for s in sizes if s[4]),
                   skippable_bytes=sum(s[3] for s in sizes if s[4]),
                   max_frame_video_bytes=max(s[1] for s in sizes),
                   encoder_stats={k: (round(v, 2) if isinstance(v, float) else v) for k, v in totals.items()},
                   encode_seconds=round(time.time() - t0, 1), title=title, warnings=warnings,
                   frames_per_second=round(frames / max(1e-6, time.time() - t0), 1))
    if a.stats:
        with open(a.stats, 'w') as f:
            json.dump(summary, f, indent=1)
    return summary


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if argv and argv[0] == '--info':
        sys.exit(info_main(argv[1:]))
    try:
        a = parse_options(argv)
        tty = sys.stderr.isatty() and not a.quiet

        def show(p):
            n, e = p['frames'], p['expected']
            fs = n / max(1e-6, p['seconds'])
            msg = f'\r{n} frames' + (f' of ~{e} ({min(100, 100 * n // max(1, e))} %)' if e else '') + f', {fs:.1f} frames/s '
            sys.stderr.write(msg)
            sys.stderr.flush()
        summary = convert(a, progress=show if tty else None)
        if tty:
            sys.stderr.write('\n')
    except ConvertError as e:
        sys.exit(f'gbvconv: {e}')
    except KeyboardInterrupt:
        sys.exit('gbvconv: interrupted')
    secs = summary['seconds']
    print(f'{summary["output"]}: {summary["frames"]} frames ({secs:.1f} s, {summary["fps_float"]:.3f} fps, '
          f'240x{summary["height"]}), {summary["bytes"] / 1048576:.2f} MiB = {summary["kib_per_s"]} KiB/s = '
          f'{summary["mib_per_min"]} MiB/min, peak {summary["peak_1s_kib_per_s"]} KiB/s, I {summary["i_frames"]} / '
          f'P {summary["p_frames"]}, {summary["gops"]} GOPs, {summary["encode_seconds"]} s to encode '
          f'({summary["frames_per_second"]} frames/s)')
    return summary


if __name__ == '__main__':
    import multiprocessing
    multiprocessing.freeze_support()          # the encoder processes of the packaged command
    main()
