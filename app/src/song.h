/* Halim Jarrar, 2026. GPL-3.0-or-later with the additional permission described in NOTICES.md (linking with the Helix MP3 decoder).
 * 5.0: playing a song (.mp3, .gac) with gbamp3's decoders, mono. */
#ifndef GBV_SONG_H
#define GBV_SONG_H
#include <stdint.h>
struct video_rec;
/* Plays path from start_ms until the user goes back to the list (PLAY_*,
 * play.h). rec: the song's record (bookmark, angle, subtitles), as a
 * video's. */
int song_play(const char *path, const char *title, struct video_rec *rec, uint32_t start_ms);
/* While a song plays (the menu leaves out what is only for videos). */
extern int song_playing;
#endif
