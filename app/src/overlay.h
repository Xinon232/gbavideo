/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * Short messages over the video ("+10 s", "Volume Boost +6 dB"): white
 * text with a dark outline, drawn as sprites, so the picture in VRAM (which
 * the decoder reads for motion compensation) is never touched. */
#ifndef GBV_OVERLAY_H
#define GBV_OVERLAY_H
#include <stdint.h>
void overlay_init(void);
/* The picture's angle (ANGLE_*, save.h): the strip turns with it. */
void overlay_angle(unsigned angle);
/* Shows text (one line in the 16 px font, up to 252 px; 160 px sideways) for `vblanks` refreshes (0: until overlay_hide). */
void overlay_show(const char *text, uint32_t vblanks);
void overlay_hide(void);
void overlay_tick(void);   /* hides an expired message */
#endif
