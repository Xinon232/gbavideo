/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * 5.0: the IWRAM overlay place (gbavideo.ld): the video's decoders and the
 * subtitle parser (IWOV_VIDEO, loaded at start) or gbamp3's MP3 decoder
 * (IWOV_MP3, while an MP3 song plays). */
#ifndef GBV_IWOV_H
#define GBV_IWOV_H
enum { IWOV_NONE, IWOV_VIDEO, IWOV_MP3 };
void iwov_use(unsigned which);
unsigned iwov_now(void);
#endif
