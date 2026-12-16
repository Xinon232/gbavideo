/* halimj, 2026. GPL-3.0-or-later.
 * 5.5 read-ahead: spare flashcart RAM past the ROM (after gbamp3 28.0).
 * CRAM_SIZE bytes at 0x08800000 (SuperCard SDRAM, Omega PSRAM, EverDrive
 * PSRAM; below every cart's register and SD windows) hold card data read in
 * bursts: the video stream (stream.c) or the song (songfile.c), one at a
 * time. cram_check() after the card is mounted: writes there read back and
 * the ROM start is unchanged (everything restored); otherwise cram_ok stays
 * 0 and the card is read as before. */
#pragma once
#include <stdint.h>
#define CRAM_SIZE (4u << 20)   /* a power of two: ring offsets are masked */
extern unsigned cram_ok;
void cram_check(void);
/* Ring offset `at` (masked), no wrap inside; halfword stores only. */
void cram_put(uint32_t at, const void *src, unsigned n);
void cram_get(void *dst, uint32_t at, unsigned n);   /* wraps */
