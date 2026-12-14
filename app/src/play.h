/* halimj, 2026. GPL-3.0-or-later. The playback core (play.c). */
#ifndef GBV_PLAY_H
#define GBV_PLAY_H
#include <stdint.h>
struct video_rec;
enum { FRAME_FULL, FRAME_HALF, FRAME_AUTO };
enum { PLAY_OK, PLAY_CANNOT_OPEN, PLAY_BAD_FILE, PLAY_REFUSED, PLAY_CARD_ERROR };
enum { MENU_CONTINUE, MENU_LIST_SAVE, MENU_LIST_NOSAVE };
extern unsigned frame_mode;      /* Frame rate: Full / Half / Auto (default Auto) */
extern unsigned boost_level;     /* Volume Boost level 0..3 (0 while Volume Boost is off) */
extern unsigned seek_step_s;     /* seek step in seconds (default 10) */
extern unsigned screen_mode;    /* 3.0: the video's screen mode (SCREEN_*, save.h) */
extern unsigned picture_pos;    /* 5.4: PICTURE_* (save.h): the picture between its black bars */
/* 5.4: how far a picture of these lines is moved for picture_pos (texture lines; 0 Middle or no bars) */
int picture_shift(unsigned lines, unsigned mode, unsigned angle);
/* The settings (save.h) into the player's variables. */
void play_settings(void);
/* BG2: the picture lines fill the screen's height (zoom) or 1:1, turned by
 * angle (ANGLE_*; sideways the picture's width fits the screen's height). */
void play_view(unsigned picture_lines, unsigned mode, unsigned angle);
static inline void play_scaling(unsigned picture_lines, unsigned mode) { play_view(picture_lines, mode, 0); }
/* Plays path (title: its name for the menu) from the keyframe at or before
 * start_frame until the user goes back to the list. rec: the video's record
 * (bookmark, angle). */
int play(const char *path, const char *title, struct video_rec *rec, uint32_t start_frame);
/* The SELECT menu during playback (app.c): MENU_*; changes the angle of rec
 * (play_angle) and the seek step. */
int playback_menu(const char *title, struct video_rec *rec);
void play_angle(unsigned angle);
unsigned play_angle_now(void);
/* Set by the menu when it used the stream ring (the import browser's
 * listing, a subtitle index built): playback starts again from the card at
 * the picture on screen. */
extern int play_ring_lost;
/* Saves the bookmark (the picture on screen); 0 on success. */
int play_bookmark(void);
#endif
