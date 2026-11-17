/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * Sound payload decoding shared by the player and host/gbvdec.c. */
#ifndef GBV_AUDIO_H
#define GBV_AUDIO_H
#include <stdint.h>

/* IMA ADPCM decoder state. The sound of a file is one continuous IMA ADPCM
 * stream; the keyframe index holds the state at each keyframe. */
struct gbv_adpcm {
  int32_t pred;
  int32_t index;
  int32_t err;      /* noise shaping: what the last 9-bit sample left out (0 at a start or a seek) */
};

/* Decodes n samples (4-bit codes, low nibble first; a packet holds whole
 * bytes, so after an odd n the last high nibble is skipped) into 9-bit
 * samples a[i] + b[i] (two signed 8-bit halves, noise shaped) with the Volume
 * Boost gain g (Q8, 256 = 0 dB). Returns the bytes used. */
unsigned gbv_adpcm_decode(struct gbv_adpcm *st, const uint8_t *src, unsigned n, int8_t *a, int8_t *b, int g);

/* Signed 8-bit PCM with the Volume Boost gain g: a = b = the sample. */
void gbv_pcm_boost(const int8_t *src, unsigned n, int8_t *a, int8_t *b, int g);
#endif
