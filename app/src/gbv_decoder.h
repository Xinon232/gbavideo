/* Halim Jarrar, 2026. GPL-3.0-or-later.
 *
 * .gbvideo frame decoder: a C port of the decoder of Ausar's GBA Video Player
 * (GPL-3.0, used with the author's permission; see NOTICES.md). The same file
 * builds for the GBA (IWRAM, ARM) and for the host (host/gbvdec.c).
 *
 * Bitstream (Ausar's player's, see docs/gbvideo-format.md; video mode 1 since
 * gbavideo 2.0): 2x2-block vector quantisation, 255-entry codebook per I-frame
 * whose entries are 4 indices into the I-frame's 256-colour palette (GBA mode
 * 4: 8-bit pixels, two screen buffers; Ausar's were YUV 4:2:0 RGB555),
 * 4x4 macroblocks with the colour-block marker 0xFF, P-frames with
 * motion-compensation strips, zone bitmaps and 4/6/8-bit codebook segments.
 *
 * Changes from Ausar's decoder: frame height is a run-time value (multiple
 * of 8, up to 160) instead of a compile-time 160; motion-compensation copies
 * are 16-bit (an odd horizontal vector gives a source address that is not
 * word aligned, which a 32-bit DMA would round down); the codebook is
 * converted to RGB555 when the I-frame is decoded (no preload); the bit
 * reader never reads past the segment. */
#ifndef GBV_DECODER_H
#define GBV_DECODER_H
#include <stdint.h>

#define GBV_WIDTH 240
#define GBV_MAX_HEIGHT 160
#define GBV_FRAME_I 0x00
#define GBV_FRAME_P 0x01
#define GBV_COLOR_MARKER 0xFF
#define GBV_CODEBOOK_ENTRIES 256
#define GBV_CODEBOOK_BYTES (256 * 2 + GBV_CODEBOOK_ENTRIES * 4)   /* the palette, then the entries */

/* Sets the frame height (multiple of 8, 8..160) and builds the tables. */
void gbv_dec_init(unsigned height);

/* Decodes one frame into fb (GBV_WIDTH x height palette indices, 4-byte
 * aligned; on the GBA the hidden mode 4 screen buffer, which must hold the
 * previous frame first). prev is the previous frame as displayed (the
 * motion-compensation source; on the GBA the visible buffer). Returns the end
 * of the data that was used. 16-bit and 32-bit writes only. */
const uint8_t *gbv_dec_frame(const uint8_t *src, uint8_t *fb, const uint8_t *prev);

/* The palette of the last I-frame (RGB555); gbv_palette_new is set by an
 * I-frame (the player clears it when it shows that frame's palette). */
extern uint16_t gbv_palette[256];
extern int gbv_palette_new;

/* After gbv_dec_frame: bit z set when lines 16z..16z+15 changed (all set
 * after an I-frame). The player brings only those lines of the other screen
 * buffer up to date before the next frame. */
extern uint32_t gbv_dirty;

#endif
