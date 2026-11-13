/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * .gbvideo frame decoder, a C port of Ausar's GBA Video Player decoder
 * (video_decoder.cpp, bit_reader.h; GPL-3.0, used with the author's
 * permission). See gbv_decoder.h for what changed. */
#include "gbv_decoder.h"

#ifdef GBV_HOST
#include <string.h>
#define CODE
#define FASTDATA
static inline void mc_row(uint16_t *dst, const uint16_t *src, unsigned halfwords) {
  memcpy(dst, src, halfwords * 2);
}
#else
#define CODE __attribute__((section(".iwram.gbvdec"), target("arm"), noinline))
#define FASTDATA __attribute__((section(".iwram.gbvdata")))
/* DMA3, 16-bit units: same throughput as 32-bit between VRAM and EWRAM (both
 * have 16-bit buses) and correct for odd horizontal vectors. */
static inline void mc_row(uint16_t *dst, const uint16_t *src, unsigned halfwords) {
  *(volatile uint32_t *)0x040000D4 = (uint32_t)src;
  *(volatile uint32_t *)0x040000D8 = (uint32_t)dst;
  *(volatile uint32_t *)0x040000DC = halfwords | 0x80000000u;
}
#endif

#define W GBV_WIDTH
/* RGB555 codebook: word 0 = top row (left | right << 16), word 1 = bottom row. */
static FASTDATA uint32_t cbook[GBV_CODEBOOK_ENTRIES][2];
static FASTDATA uint16_t zone_off[240];   /* 4x4 block in a 16-line zone -> pixel offset */
static FASTDATA uint16_t mzone_off[240];  /* 8x8 block in a 64-line zone -> pixel offset */
static unsigned rows4;                    /* 4x4 block rows */
uint32_t gbv_dirty;

void gbv_dec_init(unsigned height) {
  rows4 = height / 4;
  for (unsigned i = 0; i < 240; i++) {
    zone_off[i] = (uint16_t)((i / 60) * 4 * W + (i % 60) * 4);
    mzone_off[i] = (uint16_t)((i / 30) * 8 * W + (i % 30) * 8);
  }
}

static inline unsigned clip5(int v) { return v <= 0 ? 0 : v >= 255 ? 31 : (unsigned)v >> 3; }

/* YUV420 2x2 entry (y00 y01 y10 y11 cb cr) to RGB555 with Ausar's matrix:
 * R = Y + 2Cr, G = Y - (Cb >> 1) - Cr, B = Y + 2Cb. */
static CODE void load_codebook(const uint8_t *s) {
  for (unsigned i = 0; i < GBV_CODEBOOK_ENTRIES; i++, s += 6) {
    int cb = (int8_t)s[4], cr = (int8_t)s[5];
    int dr = cr * 2, dg = (cb >> 1) + cr, db = cb * 2;
    uint32_t p[4];
    for (unsigned k = 0; k < 4; k++) {
      int y = s[k];
      p[k] = clip5(y + dr) | clip5(y - dg) << 5 | clip5(y + db) << 10;
    }
    cbook[i][0] = p[0] | p[1] << 16;
    cbook[i][1] = p[2] | p[3] << 16;
  }
}

static inline void put2x2(uint16_t *d, const uint32_t *e) {
  *(uint32_t *)d = e[0];
  *(uint32_t *)(d + W) = e[1];
}

/* Colour block: the 2x2 entry upsampled to 4x4. */
static inline void put_color(uint16_t *d, const uint32_t *e) {
  uint32_t c1 = e[0] & 0xFFFF, c2 = e[0] >> 16, c3 = e[1] & 0xFFFF, c4 = e[1] >> 16;
  uint32_t a = c1 | c1 << 16, b = c2 | c2 << 16, c = c3 | c3 << 16, f = c4 | c4 << 16;
  uint32_t *r = (uint32_t *)d;
  r[0] = a; r[1] = b; r += W / 2;
  r[0] = a; r[1] = b; r += W / 2;
  r[0] = c; r[1] = f; r += W / 2;
  r[0] = c; r[1] = f;
}

static CODE const uint8_t *decode_i(const uint8_t *src, uint16_t *fb) {
  load_codebook(src);
  src += GBV_CODEBOOK_BYTES;
  for (unsigned by = 0; by < rows4; by++) {
    uint16_t *d = fb + by * 4 * W;
    for (unsigned bx = 0; bx < 60; bx++, d += 4) {
      unsigned b = *src++;
      if (b == GBV_COLOR_MARKER) {
        put_color(d, cbook[*src++]);
      } else {
        put2x2(d, cbook[b]);
        put2x2(d + 2, cbook[src[0]]);
        put2x2(d + 2 * W, cbook[src[1]]);
        put2x2(d + 2 * W + 2, cbook[src[2]]);
        src += 3;
      }
    }
  }
  return src;
}

/* One codebook segment of a zone: count, (bitmap, block, block) pairs, then the
 * LSB-first bitstream of `bits`-bit indices into cbook[base..]. */
static CODE const uint8_t *decode_segment(const uint8_t *src, uint16_t *zone, unsigned bits, unsigned base) {
  unsigned n = *src++;
  const uint8_t *hdr = src;
  const uint8_t *p = src + (n >> 1) * 3 + (n & 1) * 2;
  const uint32_t (*cb)[2] = cbook + base;
  uint32_t buf = 0;
  unsigned avail = 0, mask = (1u << bits) - 1;
  unsigned pair = 0;
  for (unsigned k = 0; k < n; k++) {
    unsigned m;
    if (!(k & 1)) { pair = *hdr++; m = pair & 15; }   /* low nibble: first block of the pair */
    else m = pair >> 4;
    uint16_t *d = zone + zone_off[*hdr++];
    for (unsigned s = 0; s < 4; s++, m >>= 1) {
      if (!(m & 1)) continue;
      unsigned idx;
      if (bits == 8) {
        idx = *p++;
      } else {
        if (avail < bits) { buf |= (uint32_t)*p++ << avail; avail += 8; }
        idx = buf & mask; buf >>= bits; avail -= bits;
      }
      put2x2(d + (s & 1) * 2 + (s >> 1) * 2 * W, cb[idx]);
    }
  }
  return p;
}

static CODE const uint8_t *decode_p(const uint8_t *src, uint16_t *fb, const uint16_t *prev) {
  /* Motion compensation: strips of 8x8 blocks copied from the previous frame. */
  unsigned zones = *src++;
  uint32_t dirty = 0;
  for (unsigned z = 0; zones; z++, zones >>= 1) {
    if (!(zones & 1)) continue;
    dirty |= 15u << (4 * z);
    unsigned strips = *src++;
    uint16_t *zd = fb + z * 64 * W;
    const uint16_t *zs = prev + z * 64 * W;
    while (strips--) {
      unsigned idx = src[0], mv = src[1], count = src[2];
      src += 3;
      int off = mzone_off[idx];
      int so = off + ((int)(mv >> 4) - 7) * W + ((int)(mv & 15) - 7);
      unsigned width = 8 * count;
      for (unsigned y = 0; y < 8; y++, off += W, so += W) mc_row(zd + off, zs + so, width);
    }
  }
  unsigned detail = src[0] | src[1] << 8, color = src[2] | src[3] << 8;
  src += 4;
  gbv_dirty = dirty | detail | color;
  for (unsigned z = 0; detail; z++, detail >>= 1) {
    if (!(detail & 1)) continue;
    uint16_t *zone = fb + z * 16 * W;
    unsigned small = src[0] | src[1] << 8;
    src += 2;
    for (unsigned s = 0; small; s++, small >>= 1)
      if (small & 1) src = decode_segment(src, zone, 4, s * 16);
    unsigned medium = *src++;
    for (unsigned s = 0; medium; s++, medium >>= 1)
      if (medium & 1) src = decode_segment(src, zone, 6, s * 64);
    src = decode_segment(src, zone, 8, 0);
  }
  for (unsigned z = 0; color; z++, color >>= 1) {
    if (!(color & 1)) continue;
    uint16_t *zone = fb + z * 16 * W;
    unsigned n = *src++;
    while (n--) {
      put_color(zone + zone_off[src[0]], cbook[src[1]]);
      src += 2;
    }
  }
  return src;
}

CODE const uint8_t *gbv_dec_frame(const uint8_t *src, uint16_t *fb, const uint16_t *prev) {
  unsigned type = *src++;
  if (type == GBV_FRAME_I) { gbv_dirty = ~0u; return decode_i(src, fb); }
  if (type == GBV_FRAME_P) return decode_p(src, fb, prev);
  return 0;
}
