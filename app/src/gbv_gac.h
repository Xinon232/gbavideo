/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * GAC sound (audio format 3, gbavideo 2.0): gbamp3's GAC v4 codec, one
 * block per packet (converter/gacv.py has the layout and the reference
 * decoder). Shared by the player and host/gbvdec.c. */
#ifndef GBV_GAC_H
#define GBV_GAC_H
#include <stdint.h>

/* Decodes a packet's GAC sound (bytes long) into its n samples as the
 * player's 9-bit output: a[i] + b[i] (noise shaped with *err, the Volume
 * Boost gain g in Q8, 256 = 0 dB). Every packet decodes on its own. */
void gbv_gac_decode(const uint8_t *src, unsigned bytes, unsigned n, int8_t *a, int8_t *b, int g, int32_t *err);

/* The same, but the decoded 16-bit samples (tests). */
void gbv_gac_decode16(const uint8_t *src, unsigned bytes, unsigned n, int16_t *out);
#endif
