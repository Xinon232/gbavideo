/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * The file list's folder listing: the sub-folders and .gbvideo files of a
 * folder (or .srt files: the Import Subtitles browser), folders first, each part sorted by name (case and accents
 * folded, as gbamp3). Hidden entries, names starting with '.' and the save
 * folder GBAVIDEO.SYS are left out. The listing lives in the stream ring
 * (unused while the list is shown), so it costs no RAM; it is read again
 * after playback. */
#ifndef GBV_BROWSE_H
#define GBV_BROWSE_H
#include <stdint.h>
#define BROWSE_MAX 2048u
enum { BROWSE_VIDEOS, BROWSE_SRT };
/* Lists the folder (its sub-folders and the files of that kind); returns
 * the entries (0 when the folder is missing or empty). */
unsigned browse_scan(const char *dir, unsigned kind);
const char *browse_name(unsigned i);
int browse_is_dir(unsigned i);
uint64_t browse_size(unsigned i);
/* The entry with this name, or -1. */
int browse_find(const char *name);
#endif
