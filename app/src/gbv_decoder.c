/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * .gbvideo frame decoder (mode 4: 8-bit palette pixels), a C port of Ausar's GBA Video Player decoder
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
/* Mode 4: per codebook entry its 2x2 palette indices, low half the top row
 * (left | right << 8), high half the bottom row. */
static FASTDATA uint32_t cbook[GBV_CODEBOOK_ENTRIES];
static FASTDATA uint16_t zone_off[240];   /* 4x4 block in a 16-line zone -> pixel offset */
static FASTDATA uint16_t mzone_off[240];  /* 8x8 block in a 64-line zone -> pixel offset */
static unsigned rows4;                    /* 4x4 block rows */
uint32_t gbv_dirty;
uint16_t gbv_palette[256] __attribute__((aligned(4)));   /* (aligned: copied to the palette by DMA in words) */
int gbv_palette_new;

void gbv_dec_init(unsigned height) {
  rows4 = height / 4;
  for (unsigned i = 0; i < 240; i++) {
    zone_off[i] = (uint16_t)((i / 60) * 4 * W + (i % 60) * 4);
    mzone_off[i] = (uint16_t)((i / 30) * 8 * W + (i % 30) * 8);
  }
}

/* The I-frame's palette (256 RGB555) and its codebook (4 palette indices per entry). */
static CODE const uint8_t *load_codebook(const uint8_t *s) {
  for (unsigned i = 0; i < 256; i++, s += 2) gbv_palette[i] = (uint16_t)(s[0] | s[1] << 8);
  gbv_palette_new = 1;
  for (unsigned i = 0; i < GBV_CODEBOOK_ENTRIES; i++, s += 4)
    cbook[i] = (uint32_t)s[0] | (uint32_t)s[1] << 8 | (uint32_t)s[2] << 16 | (uint32_t)s[3] << 24;
  return s;
}

/* (16-bit writes only: the GBA's VRAM ignores 8-bit ones in bitmap modes) */
static inline void put2x2(uint8_t *d, uint32_t e) {
  *(uint16_t *)d = (uint16_t)e;
  *(uint16_t *)(d + W) = (uint16_t)(e >> 16);
}

/* Colour block: the 2x2 entry upsampled to 4x4 (d is 4-byte aligned). */
static inline void put_color(uint8_t *d, uint32_t e) {
  uint32_t p0 = e & 0xFF, p1 = e >> 8 & 0xFF, p2 = e >> 16 & 0xFF, p3 = e >> 24;
  uint32_t top = (p0 | p1 << 16) * 0x101u, bot = (p2 | p3 << 16) * 0x101u;
  *(uint32_t *)d = top;
  *(uint32_t *)(d + W) = top;
  *(uint32_t *)(d + 2 * W) = bot;
  *(uint32_t *)(d + 3 * W) = bot;
}

static CODE const uint8_t *decode_i(const uint8_t *src, uint8_t *fb) {
  src = load_codebook(src);
  for (unsigned by = 0; by < rows4; by++) {
    uint8_t *d = fb + by * 4 * W;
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
static CODE const uint8_t *decode_segment(const uint8_t *src, uint8_t *zone, unsigned bits, unsigned base) {
  unsigned n = *src++;
  const uint8_t *hdr = src;
  const uint8_t *p = src + (n >> 1) * 3 + (n & 1) * 2;
  const uint32_t *cb = cbook + base;
  uint32_t buf = 0;
  unsigned avail = 0, mask = (1u << bits) - 1;
  unsigned pair = 0;
  for (unsigned k = 0; k < n; k++) {
    unsigned m;
    if (!(k & 1)) { pair = *hdr++; m = pair & 15; }   /* low nibble: first block of the pair */
    else m = pair >> 4;
    uint8_t *d = zone + zone_off[*hdr++];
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

static CODE const uint8_t *decode_p(const uint8_t *src, uint8_t *fb, const uint8_t *prev) {
  /* Motion compensation: strips of 8x8 blocks copied from the previous frame
   * (horizontal vectors are even: 16-bit copies). */
  unsigned zones = *src++;
  uint32_t dirty = 0;
  for (unsigned z = 0; zones; z++, zones >>= 1) {
    if (!(zones & 1)) continue;
    dirty |= 15u << (4 * z);
    unsigned strips = *src++;
    uint8_t *zd = fb + z * 64 * W;
    const uint8_t *zs = prev + z * 64 * W;
    while (strips--) {
      unsigned idx = src[0], mv = src[1], count = src[2];
      src += 3;
      int off = mzone_off[idx];
      int so = off + ((int)(mv >> 4) - 7) * W + ((int)(mv & 15) - 7);
      unsigned width = 8 * count;
      for (unsigned y = 0; y < 8; y++, off += W, so += W)
        mc_row((uint16_t *)(zd + off), (const uint16_t *)(zs + so), width / 2);
    }
  }
  unsigned detail = src[0] | src[1] << 8, color = src[2] | src[3] << 8;
  src += 4;
  gbv_dirty = dirty | detail | color;
  for (unsigned z = 0; detail; z++, detail >>= 1) {
    if (!(detail & 1)) continue;
    uint8_t *zone = fb + z * 16 * W;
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
    uint8_t *zone = fb + z * 16 * W;
    unsigned n = *src++;
    while (n--) {
      put_color(zone + zone_off[src[0]], cbook[src[1]]);
      src += 2;
    }
  }
  return src;
}

CODE const uint8_t *gbv_dec_frame(const uint8_t *src, uint8_t *fb, const uint8_t *prev) {
  unsigned type = *src++;
  if (type == GBV_FRAME_I) { gbv_dirty = ~0u; return decode_i(src, fb); }
  if (type == GBV_FRAME_P) return decode_p(src, fb, prev);
  return 0;
}
