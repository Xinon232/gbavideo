/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * Subtitles during playback: the .srt file of a video (imported, else the
 * .srt with the video's name beside it), its time index (srt.c) in RAM, and
 * the text drawn as sprites.
 *
 * - The index has room for SUBS_MAX_CUES cues (8 bytes each): 16 KiB of
 *   EWRAM, 4 KiB of IWRAM and the 5 KiB of VRAM that mode 3 leaves after
 *   the screen. (A 2-hour film has 1000-1800 cues, a long one with sounds
 *   described up to about 3000; a file with more shows its first 3200.) It is
 *   built when the video opens (or the subtitles are turned on or imported
 *   in the menu), reading the file through the stream ring, which is free
 *   then.
 * - Drawing: white text in the chosen size; a 1-pixel dark outline, or a
 *   black bar behind each line, or a half-transparent one (sprite alpha
 *   blending: the white stays white, the black halves the picture). Lines
 *   are wrapped at the screen's edge (any number of lines). 4-bit sprite
 *   tiles in the 12 KiB of sprite memory the overlay messages leave (384
 *   tiles): only the tiles with text are kept, in 8-pixel bands of 32x8,
 *   16x8 and 8x8 sprites. The text is turned in software with the picture
 *   (no affine sprites).
 * - Prepared ahead: while a cue is on screen the next one is read from the
 *   card, laid out and drawn into the free part of the 384 tiles, a piece
 *   at a time in the time the player leaves before each picture; at its
 *   time only the sprites change (in the VBlank). When the next text does
 *   not fit beside the one on screen, it is drawn in place once the one on
 *   screen has gone.
 * - Too big for the sprite memory, the 124 sprites or the screen: the cue
 *   is drawn one size smaller; in Small the lines that do not fit are left
 *   out (only for cues of several hundred characters). The small font has
 *   Latin letters only: a cue with other letters is drawn in Medium. */
#ifndef GBV_SUBS_H
#define GBV_SUBS_H
#include <stdint.h>

struct video_rec;
struct gbv_header;
#define SUBS_MAX_CUES 3200u   /* (the message "only the first 3200 lines" in play.c) */
enum { SUBS_NO_FILE, SUBS_OK, SUBS_EMPTY, SUBS_ERROR };

/* Opening a video (path from the root; rec: its record): finds its
 * subtitle file and, when they are on, builds the index (uses the stream
 * ring). */
void subs_open(const char *video_path, struct video_rec *rec, const struct gbv_header *h);
void subs_close(void);
extern int subs_rom;   /* 5.0: 1 while a song plays (srt from ROM) */
/* The file in use ("" when none), whether it was imported. */
const char *subs_path(void);
int subs_imported(void);
/* Subtitles on for this video (its choice, else on when a file is linked or found). */
int subs_enabled(void);
/* Turns them on or off for this video. Returns 1 when the stream ring was
 * used (the index was built: playback has to start again from the card). */
int subs_set_enabled(int on);
/* Links path (from the root) to the video and builds its index; returns 1
 * when the stream ring was used. */
int subs_import(const char *path);
/* SUBS_* of the file in use; the cues indexed. */
int subs_status(void);
unsigned subs_cues(void);
/* 1 when the file has more cues than the index holds (the first SUBS_MAX_CUES are used). */
int subs_cut(void);

/* Subtitles to draw now (on, a file with cues, the screen on). */
int subs_live(void);
/* Playback: the video time (ms) now; changes the sprites when the shown
 * text is due to change (only in the VBlank). */
void subs_time(uint32_t video_ms);
/* Prepares the next text when `cycles` are free (a piece); returns 1 when
 * it did something. */
int subs_work(uint32_t cycles);
/* After a jump (start, seek, menu, unlock): the text at video_ms; now
 * (sync: read and drawn before it returns) or prepared like the next. */
void subs_jump(uint32_t video_ms, int sync);
/* Screen off (lock) / on. */
void subs_visible(int on);
/* The picture's angle, size / position / style or timing changed: drawn again (sync). */
void subs_redraw(uint32_t video_ms);
/* The display register's blending for the half-transparent bars. */
void subs_display(void);
#endif
