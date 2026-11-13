/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * Overlay messages over the video: one line in the 16 px font, white with a
 * dark outline, in a 256 x 32 strip of four 64x32 4-bit sprites (tiles
 * 512.., the part of the sprite memory that bitmap modes leave free), so the
 * picture in VRAM (which the decoder reads for motion compensation) is never
 * touched. The strip turns with the picture's angle: at the picture's top
 * edge, upside down by flipping, sideways by affine sprites (90 degrees,
 * double-size boxes). Palette: 1 white, 2 dark outline. */
#include "overlay.h"
#include "audio.h"
#include "font.h"
#include "hw.h"
#include "save.h"
#include "stats.h"

#define SPRITES 4
#define TILE0 512u
static uint32_t until;
static int shown;
static unsigned angle;
static uint16_t cols[256];

void overlay_init(void) {
  OBJ_PAL[0] = 0;
  OBJ_PAL[1] = 0x7FFF;
  OBJ_PAL[2] = 0x0842;
  for (unsigned i = 0; i < 128; i++) OAM[i * 4] = 0x0200;     /* all sprites off */
  shown = 0;
}

void overlay_angle(unsigned a) { angle = a; }

static void place(void) {
  static const int16_t mat[4][4] = {{256, 0, 0, 256}, {0, 256, -256, 0}, {0, -256, 256, 0}, {-256, 0, 0, -256}};
  for (unsigned s = 0; s < SPRITES; s++) {
    unsigned a0, a1;
    int c = (int)(s * 64 + 32) - 128;          /* the sprite's centre along the strip, from the strip's centre */
    if (angle == ANGLE_RIGHT || angle == ANGLE_LEFT) {
      int cx = angle == ANGLE_RIGHT ? 240 - 4 - 16 : 4 + 16, cy = angle == ANGLE_RIGHT ? 80 + c : 80 - c;
      a0 = (unsigned)((cy - 32) & 0xFF) | 0x300u | 1u << 14;       /* affine, double size, wide */
      a1 = (unsigned)((cx - 64) & 0x1FF) | 3u << 14;               /* affine parameters 0, 64x32 */
    } else if (angle == ANGLE_UPSIDE_DOWN) {
      a0 = (unsigned)(160 - 4 - 32) | 1u << 14;
      a1 = (unsigned)((120 - c - 32) & 0x1FF) | 3u << 12 | 3u << 14; /* flipped both ways */
    } else {
      a0 = 4u | 1u << 14;
      a1 = (unsigned)((120 + c - 32) & 0x1FF) | 3u << 14;
    }
    OAM[s * 4 + 0] = (uint16_t)a0;
    OAM[s * 4 + 1] = (uint16_t)a1;
    OAM[s * 4 + 2] = (uint16_t)(TILE0 + s * 32);
    OAM[s * 4 + 3] = (uint16_t)mat[angle & 3][s];   /* affine parameters 0 (pa, pb, pc, pd) */
  }
}

void overlay_show(const char *text, uint32_t vblanks) {
  unsigned w = txt_width(text);
  if (w > 252) w = 252;
  unsigned x0 = (256 - w) / 2;
  for (unsigned x = 0; x < 256; x++) cols[x] = 0;
  txt_columns(text, 0, w, cols + x0);
  uint32_t *t = OBJ_TILES;
  for (unsigned y = 0; y < 32; y++)
    for (unsigned g = 0; g < 32; g++) {          /* 8 pixels of row y: one word of a tile */
      uint32_t word = 0;
      if (y >= 1 && y < 19)
        for (unsigned i = 0; i < 8; i++) {
          unsigned x = g * 8 + i;
          uint32_t c = (uint32_t)cols[x] << 2;     /* text rows 2..17 */
          uint32_t o = c | (x ? (uint32_t)cols[x - 1] << 2 : 0) | (x < 255 ? (uint32_t)cols[x + 1] << 2 : 0);
          o |= o << 1 | o >> 1;
          unsigned v = (c >> y & 1) ? 1 : (o >> y & 1) ? 2 : 0;
          word |= v << (i * 4);
        }
      unsigned s = g / 8, tile = s * 32 + (y / 8) * 8 + (g & 7);
      t[tile * 8 + (y & 7)] = word;
    }
  place();
  shown = 1;
  until = vblanks ? vblank_count + vblanks : 0;
  STATS->overlay = 1;
  char *d = (char *)GBV_STATS_TEXT;
  unsigned n = 0;
  for (; text[n] && n < 255; n++) d[n] = text[n];
  d[n] = 0;
}

void overlay_hide(void) {
  if (!shown) return;
  for (unsigned s = 0; s < SPRITES; s++) OAM[s * 4] = 0x0200;
  shown = 0;
  STATS->overlay = 0;
}

void overlay_tick(void) {
  if (shown && until && (int32_t)(vblank_count - until) >= 0) overlay_hide();
}
