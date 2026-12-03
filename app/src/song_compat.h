/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * gbavideo 5.0: the gbamp3 helpers its metadata reader (song_meta.c) uses. */
#ifndef GBV_SONG_COMPAT_H
#define GBV_SONG_COMPAT_H
#include <stddef.h>
#include <stdint.h>
#include "font.h"
#define text_next utf8_next
#define JPEG_MAX_BYTES (256u * 1024u)   /* (gbamp3 jpeg_dc.h: larger pictures are skipped) */
size_t utf8_put(char *dst, size_t cap, uint32_t code);
#endif
