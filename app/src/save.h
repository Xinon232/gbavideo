/* halimj, 2026. GPL-3.0-or-later.
 * Settings and bookmarks on the card: /gbavideo/GBAVIDEO.SYS/SAVE0.DAT and
 * SAVE1.DAT, two copies of one 8260-byte image (gbamp3's STATE0/1.DAT
 * scheme): each save writes the older copy with the next generation number
 * and a checksum over everything, so a power cut during a save leaves the
 * other copy whole; loading takes the newer valid copy. The files keep their
 * size, so a save overwrites their sectors in place (no clusters are
 * allocated after the first save). exfat_repair_dir (gbaSD) repairs an
 * exFAT entry set a cut left half written before anything else (main.c).
 *
 * Image (little endian): "GBVSAVE1", u32 generation, u32 record count (256),
 * 32 bytes of settings, 16 reserved, 256 video records of 32 bytes, u32
 * FNV-1a of all bytes before it. A video record: two 32-bit hashes of the
 * file name (FNV-1a and djb2), the 64-bit file size, the bookmark (frame,
 * 0xFFFFFFFF: none, and its time in ms), a use stamp (0: free; the least
 * recently used record is reused when all are taken), the angle (bits 0-1;
 * 3.0: bits 2-3 the screen mode, SCREEN_*; 5.4: bits 4-5 the picture's
 * place, PICTURE_*), flags (SUBF_*; 3.0: the
 * subtitle size, position and style of the video) and the subtitle timing
 * (10 ms units). 3.0: the settings' widescreen and sub_* hold the defaults
 * for videos played for the first time (with def_angle, def_sub_off); a
 * record without SUBF_LOOK (2.x) takes them over on loading.
 *
 * Subtitle links ("Import Subtitles"): SUBLINKS.DAT in the same folder,
 * keyed like the records: record i has sectors 2i and 2i + 1, two copies of
 * one 512-byte link (magic, generation, the record's key, the path, FNV-1a);
 * a change writes the copy that is not the newer whole one, so a power cut
 * leaves the other. The file grows (zero sectors) as records are used. */
#ifndef GBV_SAVE_H
#define GBV_SAVE_H
#include <stdint.h>

#define SAVE_DIR "/gbavideo/GBAVIDEO.SYS"
#define SAVE_RECORDS 256
#define NO_BOOKMARK 0xFFFFFFFFu

enum { LOCK_SCREEN_OFF, LOCK_SCREEN_ON };
enum { ANGLE_NORMAL, ANGLE_RIGHT, ANGLE_LEFT, ANGLE_UPSIDE_DOWN };
enum { SUB_SMALL, SUB_MEDIUM, SUB_BIG };
enum { SUB_TOP, SUB_BOTTOM };
enum { SUB_BORDER, SUB_BARS, SUB_HALF };
enum { SCREEN_ORIGINAL, SCREEN_ZOOM, SCREEN_STRETCH, SCREEN_FILL };   /* 3.0 */
enum { PICTURE_MIDDLE, PICTURE_TOP, PICTURE_BOTTOM };               /* 5.4: where a picture with black bars sits */

struct settings {
  uint8_t lock_screen;      /* LOCK_SCREEN_OFF (default) / LOCK_SCREEN_ON */
  uint8_t seek_step;        /* index into seek_steps (default 1: 10 s) */
  uint8_t frame_mode;       /* FRAME_FULL / HALF / AUTO (default) */
  uint8_t widescreen;       /* 3.0: default screen mode for new videos (SCREEN_*; 2.x: Original / Zoom for all) */
  uint8_t boost_on;         /* Volume Boost Off (default) / On */
  uint8_t boost_level;      /* 0..3 */
  uint8_t sub_size, sub_pos, sub_style;   /* 3.0: defaults for new videos (Medium, Bottom, Border; 2.x: for all) */
  uint8_t def_angle;        /* 3.0: default angle for new videos */
  uint8_t def_sub_off;      /* 3.0: 1: subtitles Off for new videos (0: on when a subtitle file is there) */
  uint8_t def_picture;      /* 5.4: PICTURE_* for new videos (0 Middle) */
  uint8_t night;            /* 5.5: night mode (unlocked or woken with SELECT held; START: day) */
  uint8_t reserved[19];
};

struct video_rec {
  uint32_t hash_a, hash_b;
  uint32_t size_lo, size_hi;
  uint32_t frame;           /* bookmark: frame on screen when saved, NO_BOOKMARK */
  uint32_t ms;              /* its time */
  uint32_t used;            /* use stamp, 0: free */
  uint8_t angle, flags;     /* SUBF_* */
  int16_t sub_timing;       /* Phase 3: 10 ms units */
};

/* flags: subtitles on / off; SUBF_SET: chosen by the user (else they are on
 * when a subtitle file is linked or found beside the video). */
#define SUBF_ON 1u
#define SUBF_SET 2u
#define SUBF_LOOK 4u        /* 3.0: bits 3-4 size (5.4: unused, always Big), 5 position, 6-7 style are the video's */
#define SUB_TIMING_MAX 30000   /* +-300 s */
static inline unsigned rec_angle(const struct video_rec *r) { return r->angle & 3u; }
static inline unsigned rec_screen(const struct video_rec *r) { return (r->angle >> 2) & 3u; }
static inline unsigned rec_picture(const struct video_rec *r) { return (r->angle >> 4) & 3u; }   /* 5.4: bits 4-5 */
static inline void rec_set_picture(struct video_rec *r, unsigned p) { r->angle = (uint8_t)((r->angle & 15u) | (p & 3u) << 4); }
static inline unsigned rec_sub_size(const struct video_rec *r) { return (r->flags >> 3) & 3u; }
static inline unsigned rec_sub_pos(const struct video_rec *r) { return (r->flags >> 5) & 1u; }
static inline unsigned rec_sub_style(const struct video_rec *r) { return (r->flags >> 6) & 3u; }
static inline void rec_set_angle(struct video_rec *r, unsigned a) { r->angle = (uint8_t)((r->angle & ~3u) | (a & 3u)); }
static inline void rec_set_screen(struct video_rec *r, unsigned m) { r->angle = (uint8_t)((r->angle & 3u) | (m & 3u) << 2); }
static inline void rec_set_look(struct video_rec *r, unsigned size, unsigned pos, unsigned style) {
  r->flags = (uint8_t)((r->flags & (SUBF_ON | SUBF_SET)) | SUBF_LOOK | (size & 3u) << 3 | (pos & 1u) << 5 | (style & 3u) << 6);
}

struct save_image {
  char magic[8];
  uint32_t generation, records;
  struct settings set;
  uint8_t reserved[16];
  struct video_rec rec[SAVE_RECORDS];
  uint32_t checksum;
};
_Static_assert(sizeof(struct settings) == 32, "save layout");
_Static_assert(sizeof(struct video_rec) == 32, "save layout");
_Static_assert(sizeof(struct save_image) == 8260, "save layout");

extern struct save_image save;
extern const uint16_t seek_steps[6];   /* seconds */

/* Loads the newer valid copy (defaults when there is none). scratch: room
 * for one image (the stream ring, unused then). Returns the copy (0, 1) or
 * -1 for defaults. */
int save_load(void *scratch);
/* Writes the image to the older copy. 0 on success. */
int save_write(void);
/* The record of a video (file name without folder, size); with create, a
 * free or the least recently used record is taken for it (no bookmark,
 * angle normal). NULL when there is none (and create is 0). Marks it used. */
struct video_rec *save_video(const char *name, uint64_t size, int create);
/* The record without marking it used (the file list). */
const struct video_rec *save_peek(const char *name, uint64_t size);

#define LINK_FILE SAVE_DIR "/SUBLINKS.DAT"
#define LINK_PATH_MAX 480
/* The imported subtitle file of a record: 1 and its path (UTF-8, from the
 * card's root), 0 when there is none. */
int save_link_get(const struct video_rec *r, char *path, unsigned max);
/* Links path ("" removes the link) to the record; 0 on success. */
int save_link_put(const struct video_rec *r, const char *path);
#endif
