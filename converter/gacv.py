# halimj, 2026. GPL-3.0-or-later.
"""GAC sound for .gbvideo (audio format 3): gbamp3's GAC v4 codec (gac4.py:
per-block LPC of order <= 8, Huffman-coded residuals, rate-distortion step
choice) with one block per packet. A packet's sound is

    u8  LPC order (0..8)
    u8  initial step index (1..63)
    order x u8   reflection coefficient codes
    (u8 0 if 2 + order is odd)
    order x s16  history: the source samples before the packet, newest first
    the bitstream: ceil(n / 64) units of two 32-sample subblocks (gac4's
    subblock coding), LSB first, read as little-endian 16-bit words

where n is the packet's sample count; samples past n (the end of the last
unit) are decoded and dropped. Every packet decodes on its own: seeking,
the Volume Boost's rewrite and dropped packets need no decoder state."""
import numpy as np
import gac4 as g

MAX_ORDER, SUB, UNIT = g.MAX_ORDER, g.SUB, g.UNIT


class Params(g.MonoParams):
    """Rate-distortion slope and floor for gbavideo (mono, 32768 Hz, played
    with 9 bits): about 9.3 KiB/s, as clean as 16 KiB/s of ADPCM."""
    lam = 9000.0
    floor = 14
    offsets = (-6, -4, -2, 0, 2, 4, 6)   # (video sound keeps the 5.x step search: the GBA's video decode budget)
    # LPC orders up to 4 (the format allows 8): the GBA's order-4 synthesis
    # takes half the time of order 8; on a film 0.4 dB less codec SNR (far
    # below the 9-bit output's noise) and 2 % fewer bytes
    orders = (1, 2, 4)


def encode_packets(x, starts, counts, params=Params, lookahead=2048):
    """Sound of packets i = samples [starts[i], starts[i] + counts[i]) of x
    (int, mono 16-bit): one payload (bytes) per packet. All packets are coded
    as parallel streams."""
    x = np.asarray(x, np.int64)
    starts = np.asarray(starts, np.int64)
    counts = np.asarray(counts, np.int64)
    S = len(starts)
    if S == 0:
        return []
    nsub = 2 * ((counts + UNIT - 1) // UNIT)
    end = int((starts + nsub * SUB).max()) + lookahead
    pad = np.zeros(MAX_ORDER + end + SUB, np.int64)          # pad[MAX_ORDER + i] = x[i] (0 outside)
    n = min(len(x), end)
    pad[MAX_ORDER:MAX_ORDER + n] = x[:n]
    h = np.zeros((S, MAX_ORDER), np.int64)
    c = np.zeros((S, MAX_ORDER), np.int64)
    heads = []
    for i in range(S):
        a = MAX_ORDER + int(starts[i])
        hist = pad[a - 1 - np.arange(MAX_ORDER)]
        order, refl, coef = g._choose(pad[a:a + lookahead], hist, params.orders)
        h[i] = hist
        c[i, :order] = coef
        heads.append((order, refl, hist[:order]))
    cur = np.zeros(S, np.int64)
    first = np.ones(S, bool)
    init = np.zeros(S, np.int64)
    J = int(nsub.max())
    idx = np.zeros((S, J), np.int64)
    tab = np.zeros((S, J), np.int64)
    q = np.zeros((S, J, SUB), np.int64)
    w = np.ones(S)
    for j in range(J):
        act = np.nonzero(j < nsub)[0]
        p = MAX_ORDER + starts[act] + j * SUB
        t = pad[p[:, None] + np.arange(SUB)[None, :]]
        src = pad[p[:, None] - 1 - np.arange(MAX_ORDER)[None, :]]
        fidx, ftab, fq, _, _, c0, newh = g._subblocks(t, src, h[act], c[act], cur[act], first[act], w[act], params,
                                                       native=False)
        if j == 0:
            init[act] = c0
        idx[act, j], tab[act, j], q[act, j] = fidx, ftab, fq
        h[act] = newh
        cur[act] = np.where(fidx > 0, fidx, c0)
        first[act] = False
    out = []
    for i in range(S):
        if counts[i] <= 0:                 # no sound in this packet: no bytes
            out.append(b'')
            continue
        order, refl, hist = heads[i]
        head = bytearray([order, int(init[i])]) + bytes(refl)
        if len(head) & 1:
            head.append(0)
        head += np.asarray(hist, '<i2').tobytes()
        k = int(nsub[i])

        class St:
            per_unit = UNIT
        st = St()
        st.idx = idx[i, :k].reshape(-1, 2)
        st.tab = tab[i, :k].reshape(-1, 2)
        st.q = q[i, :k].reshape(-1, UNIT)
        vals, lens = g._stream_codes(st, 0, k // 2, int(init[i]))
        body = g._pack_bits(vals.reshape(-1), lens.reshape(-1))
        if len(body) & 1:
            body += b'\0'
        out.append(bytes(head) + body)
    return out


def decode_packet(b, n):
    """Reference decoder: the packet's n samples (int, 16-bit, not quantized)."""
    b = bytes(b)
    if len(b) < 2:                         # (as the C decoder: silence)
        return [0] * n
    order = min(b[0], MAX_ORDER)
    state = [g.step_up(b[2:2 + order]), [], min(max(b[1], 1), 63)]
    pos = 2 + order + ((2 + order) & 1)
    state[1] = [g._s16(b, pos + 2 * k) for k in range(order)]
    pos += 2 * order
    r = g.BitReader(b, pos)
    out = []
    for _ in range((n + UNIT - 1) // UNIT):
        g._decode_sub(r, state, out)
        g._decode_sub(r, state, out)
    return out[:n]
