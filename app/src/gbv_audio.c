/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * IMA ADPCM decoder (the standard IMA/DVI algorithm and tables) and the
 * Volume Boost on the way to 9-bit samples (2.0: a + b, one signed 8-bit
 * half for each of DirectSound A and B). */
#include "gbv_audio.h"
#include "boost.h"

#ifdef GBV_HOST
#define CODE
#define TABLE static const
const int16_t boost_curve[257] = BOOST_CURVE;
#else
#define CODE __attribute__((section(".iwram.gbvaudio"), target("arm"), noinline))
#define TABLE static const __attribute__((section(".iwram.gbvaudio_tab")))
const int16_t boost_curve[257] __attribute__((section(".iwram.gbvaudio_tab"), aligned(4))) = BOOST_CURVE;
#endif

TABLE int8_t ima_index[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
TABLE uint16_t ima_step[89] = {
  7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66,
  73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408,
  449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
  2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630,
  9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};

static inline int to8(int v) {
  int s = (v + 128) >> 8;
  return s > 127 ? 127 : s;
}

/* 16 bits to 8 with noise shaping (gbamp3's GAC output): what rounding left
 * out goes into the next sample, so the rounding noise moves up to where it
 * is heard least instead of a hiss across the band. */
static inline int shape8(int v, int *e) {
  int x = v + *e;
  if (x > 32639) x = 32639; else if (x < -32768) x = -32768;
  int q = (x + 128) >> 8;
  *e = x - (q << 8);
  return q;
}

/* Per (step index, code & 7): the delta and the next step index, worked out
 * once (1.4 + 0.7 KiB in IWRAM): a sample is then two table reads, an add,
 * two clamps and the noise shaping (about a third of the time before). */
#ifdef GBV_HOST
static uint16_t delta_tab[89 * 8];
static uint8_t next_tab[89 * 8];
#else
static uint16_t delta_tab[89 * 8] __attribute__((section(".iwram_bss.gbvaudio")));   /* (up to 61436: unsigned) */
static uint8_t next_tab[89 * 8] __attribute__((section(".iwram_bss.gbvaudio")));
#endif
static int tabs_ready;

/* 5.0: the tables share IWRAM with the MP3 decoder (iwov.c): built again after a song. */
void gbv_audio_tabs_lost(void) { tabs_ready = 0; }

static void make_tabs(void) {
  for (int i = 0; i < 89; i++)
    for (int c = 0; c < 8; c++) {
      int step = ima_step[i], d = step >> 3;
      if (c & 4) d += step;
      if (c & 2) d += step >> 1;
      if (c & 1) d += step >> 2;
      int n = i + ima_index[c];
      delta_tab[i * 8 + c] = (uint16_t)d;
      next_tab[i * 8 + c] = (uint8_t)(n < 0 ? 0 : n > 88 ? 88 : n);
    }
  tabs_ready = 1;
}

/* One nibble: the prediction moves by the table's delta (the standard IMA
 * algorithm, in a table), clamped; the next step index. */
#define NIBBLE(code) do { \
    unsigned k_ = (unsigned)index * 8u + ((code) & 7u); \
    int d_ = delta_tab[k_]; \
    pred = ((code) & 8u) ? pred - d_ : pred + d_; \
    if (pred > 32767) pred = 32767; else if (pred < -32768) pred = -32768; \
    index = next_tab[k_]; \
  } while (0)
/* 16 bits to 9 (steps of 128) with gbamp3's noise shaping, split into the two
 * 8-bit halves (a + b; -256..254). */
#define SHAPE(v, oa, ob) do { \
    int x_ = (v) + err; \
    if (x_ > 32511) x_ = 32511; else if (x_ < -32768) x_ = -32768; \
    int q_ = (x_ + 64) >> 7; \
    err = x_ - (q_ << 7); \
    int h_ = q_ >> 1; \
    (oa) = (int8_t)h_; (ob) = (int8_t)(q_ - h_); \
  } while (0)

CODE unsigned gbv_adpcm_decode(struct gbv_adpcm *st, const uint8_t *src, unsigned n, int8_t *out, int8_t *outb, int g) {
  if (!tabs_ready) make_tabs();
  int pred = st->pred, index = st->index, err = st->err;
  if (index < 0) index = 0; else if (index > 88) index = 88;
  const uint8_t *s0 = src;
  unsigned pairs = n >> 1;
  if (g == 256) {
    while (pairs--) {
      unsigned b = *src++;
      NIBBLE(b & 15u); SHAPE(pred, out[0], outb[0]);
      NIBBLE(b >> 4); SHAPE(pred, out[1], outb[1]);
      out += 2;
      outb += 2;
    }
  } else {
    while (pairs--) {
      unsigned b = *src++;
      NIBBLE(b & 15u); SHAPE(boost_apply(pred, g), out[0], outb[0]);
      NIBBLE(b >> 4); SHAPE(boost_apply(pred, g), out[1], outb[1]);
      out += 2;
      outb += 2;
    }
  }
  if (n & 1) {                                    /* an odd count: the last byte's low nibble */
    unsigned b = *src++;
    NIBBLE(b & 15u);
    SHAPE(g == 256 ? pred : boost_apply(pred, g), out[0], outb[0]);
  }
  st->pred = pred;
  st->index = index;
  st->err = err;
  return (unsigned)(src - s0);
}

CODE void gbv_pcm_boost(const int8_t *src, unsigned n, int8_t *out, int8_t *outb, int g) {
  if (g == 256) {
    for (unsigned i = 0; i < n; i++) out[i] = outb[i] = src[i];   /* (a + b = 2 x the 8-bit sample) */
    return;
  }
  for (unsigned i = 0; i < n; i++) out[i] = outb[i] = (int8_t)to8(boost_apply(src[i] * 256, g));
}
