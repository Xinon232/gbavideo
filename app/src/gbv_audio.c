/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * IMA ADPCM decoder (the standard IMA/DVI algorithm and tables) and the
 * Volume Boost on the way to 8-bit samples. */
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

CODE unsigned gbv_adpcm_decode(struct gbv_adpcm *st, const uint8_t *src, unsigned n, int8_t *out, int g) {
  int pred = st->pred, index = st->index;
  if (index < 0) index = 0; else if (index > 88) index = 88;
  unsigned byte = 0;
  const uint8_t *s0 = src;
  for (unsigned i = 0; i < n; i++) {
    unsigned code;
    if (!(i & 1)) { byte = *src++; code = byte & 15; } else code = byte >> 4;
    int step = ima_step[index];
    int delta = step >> 3;
    if (code & 4) delta += step;
    if (code & 2) delta += step >> 1;
    if (code & 1) delta += step >> 2;
    pred = (code & 8) ? pred - delta : pred + delta;
    if (pred > 32767) pred = 32767; else if (pred < -32768) pred = -32768;
    index += ima_index[code & 7];
    if (index < 0) index = 0; else if (index > 88) index = 88;
    out[i] = (int8_t)to8(g == 256 ? pred : boost_apply(pred, g));
  }
  st->pred = pred;
  st->index = index;
  return (unsigned)(src - s0);
}

CODE void gbv_pcm_boost(const int8_t *src, unsigned n, int8_t *out, int g) {
  if (g == 256) {
    for (unsigned i = 0; i < n; i++) out[i] = src[i];
    return;
  }
  for (unsigned i = 0; i < n; i++) out[i] = (int8_t)to8(boost_apply(src[i] * 256, g));
}
