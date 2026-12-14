/* halimj, 2026. GPL-3.0-or-later. Settings and bookmarks on the card (save.h). */
#include "save.h"
#include <string.h>
#include "ff.h"

struct save_image save;
const uint16_t seek_steps[6] = {1, 10, 60, 300, 600, 1800};
static const char *const slot_names[2] = {SAVE_DIR "/SAVE0.DAT", SAVE_DIR "/SAVE1.DAT"};
static unsigned newest = 1;          /* the next save goes to newest ^ 1 */
static uint32_t stamp;               /* largest use stamp */
static FIL sf;

static uint32_t fnv(const void *p, unsigned n) {
  const uint8_t *b = p;
  uint32_t h = 2166136261u;
  while (n--) h = (h ^ *b++) * 16777619u;
  return h;
}

static void defaults(void) {
  memset(&save, 0, sizeof save);
  memcpy(save.magic, "GBVSAVE1", 8);
  save.records = SAVE_RECORDS;
  save.set.seek_step = 1;
  save.set.frame_mode = 2;          /* Auto */
  save.set.sub_size = SUB_BIG;
  save.set.sub_pos = SUB_BOTTOM;
  save.set.sub_style = SUB_BORDER;
}

/* Reads slot i into img; 1 when it is whole. */
static int read_slot(unsigned i, struct save_image *img) {
  UINT got = 0;
  if (f_open(&sf, slot_names[i], FA_READ) != FR_OK) return 0;
  int ok = f_read(&sf, img, sizeof *img, &got) == FR_OK && got == sizeof *img;
  f_close(&sf);
  return ok && !memcmp(img->magic, "GBVSAVE1", 8) && img->records == SAVE_RECORDS &&
         img->checksum == fnv(img, sizeof *img - 4);
}

/* Values out of range (a newer app's settings) fall back to the defaults. */
static void sanitize(void) {
  struct settings *s = &save.set;
  if (s->lock_screen > 1) s->lock_screen = 0;
  if (s->seek_step > 5) s->seek_step = 1;
  if (s->frame_mode > 2) s->frame_mode = 2;
  if (s->widescreen > 3) s->widescreen = SCREEN_ORIGINAL;
  if (s->def_angle > 3) s->def_angle = ANGLE_NORMAL;
  if (s->def_sub_off > 1) s->def_sub_off = 0;
  if (s->def_picture > 2) s->def_picture = PICTURE_MIDDLE;
  if (s->boost_on > 1 || s->boost_level > 3) s->boost_on = s->boost_level = 0;
  s->sub_size = SUB_BIG;                       /* 5.4: the only size */
  if (s->sub_pos > 1) s->sub_pos = SUB_BOTTOM;
  if (s->sub_style > 2) s->sub_style = SUB_BORDER;
  stamp = 0;
  for (unsigned i = 0; i < SAVE_RECORDS; i++) {
    struct video_rec *r = &save.rec[i];
    if (r->angle > 63) r->angle = 0;
    if (rec_picture(r) > 2) rec_set_picture(r, PICTURE_MIDDLE);
    /* 2.x: the look and the screen mode were for all videos: the record takes them */
    if (!(r->flags & SUBF_LOOK)) {
      rec_set_look(r, s->sub_size, s->sub_pos, s->sub_style);
      rec_set_screen(r, s->widescreen);
    }
    if (rec_sub_style(r) > 2) rec_set_look(r, SUB_BIG, rec_sub_pos(r), SUB_BORDER);
    else if (rec_sub_size(r) != SUB_BIG) rec_set_look(r, SUB_BIG, rec_sub_pos(r), rec_sub_style(r));
    if (save.rec[i].sub_timing > SUB_TIMING_MAX || save.rec[i].sub_timing < -SUB_TIMING_MAX) save.rec[i].sub_timing = 0;
    if (save.rec[i].used > stamp) stamp = save.rec[i].used;
  }
}

int save_load(void *scratch) {
  struct save_image *b = scratch;
  int va = read_slot(0, &save), vb = read_slot(1, b);
  if (!va && !vb) { defaults(); newest = 1; return -1; }
  newest = vb && (!va || b->generation > save.generation);
  if (newest) memcpy(&save, b, sizeof save);
  sanitize();
  return (int)newest;
}

int save_write(void) {
  unsigned slot = newest ^ 1;
  save.generation++;
  save.checksum = fnv(&save, sizeof save - 4);
  int e = 0;
  FRESULT r = f_mkdir("/gbavideo");
  if (r != FR_OK && r != FR_EXIST) e = 1;
  r = f_mkdir(SAVE_DIR);
  if (r != FR_OK && r != FR_EXIST) e = 1;
  UINT put = 0;
  if (!e && f_open(&sf, slot_names[slot], FA_WRITE | FA_OPEN_ALWAYS) == FR_OK) {
    if (f_write(&sf, &save, sizeof save, &put) != FR_OK || put != sizeof save) e = 1;
    if (!e && f_size(&sf) > sizeof save && f_truncate(&sf) != FR_OK) e = 1;
    if (f_close(&sf) != FR_OK) e = 1;
  } else {
    e = 1;
  }
  if (e) { save.generation--; return -1; }
  newest = slot;
  return 0;
}

static void key(const char *name, uint64_t size, struct video_rec *k) {
  uint32_t d = 5381;
  for (const char *p = name; *p; p++) d = d * 33 ^ (uint8_t)*p;
  k->hash_a = fnv(name, strlen(name));
  k->hash_b = d;
  k->size_lo = (uint32_t)size;
  k->size_hi = (uint32_t)(size >> 32);
}

static int find(const struct video_rec *k) {
  for (unsigned i = 0; i < SAVE_RECORDS; i++) {
    const struct video_rec *r = &save.rec[i];
    if (r->used && r->hash_a == k->hash_a && r->hash_b == k->hash_b && r->size_lo == k->size_lo && r->size_hi == k->size_hi)
      return (int)i;
  }
  return -1;
}

const struct video_rec *save_peek(const char *name, uint64_t size) {
  struct video_rec k;
  key(name, size, &k);
  int i = find(&k);
  return i < 0 ? 0 : &save.rec[i];
}

struct video_rec *save_video(const char *name, uint64_t size, int create) {
  struct video_rec k;
  key(name, size, &k);
  int i = find(&k);
  if (i < 0) {
    if (!create) return 0;
    unsigned best = 0;                       /* a free record, else the least recently used */
    for (unsigned j = 0; j < SAVE_RECORDS; j++)
      if (save.rec[j].used < save.rec[best].used) best = j;
    i = (int)best;
    memset(&save.rec[i], 0, sizeof save.rec[i]);
    save.rec[i].hash_a = k.hash_a;
    save.rec[i].hash_b = k.hash_b;
    save.rec[i].size_lo = k.size_lo;
    save.rec[i].size_hi = k.size_hi;
    save.rec[i].frame = NO_BOOKMARK;
    /* 3.0: a new video starts with the default settings */
    const struct settings *s = &save.set;
    save.rec[i].angle = (uint8_t)(s->def_angle & 3u);
    rec_set_screen(&save.rec[i], s->widescreen);
    rec_set_picture(&save.rec[i], s->def_picture);
    rec_set_look(&save.rec[i], s->sub_size, s->sub_pos, s->sub_style);
    if (s->def_sub_off) save.rec[i].flags |= SUBF_SET;   /* (chosen: Off) */
  }
  save.rec[i].used = ++stamp;
  return &save.rec[i];
}

/* ---- subtitle links (save.h) ---- */
struct link {
  char magic[8];
  uint32_t generation;
  uint32_t hash_a, hash_b, size_lo, size_hi;
  char path[LINK_PATH_MAX];
  uint32_t checksum;
};
_Static_assert(sizeof(struct link) == 512, "link layout");
static struct link lk;

/* Copy c (0, 1) of record i into lk: its generation + 1 when whole, else 0. */
static uint32_t link_read(unsigned i, unsigned c) {
  UINT got = 0;
  FSIZE_t at = (FSIZE_t)(2 * i + c) * 512u;
  if (f_size(&sf) < at + 512u || f_lseek(&sf, at) != FR_OK || f_read(&sf, &lk, 512, &got) != FR_OK || got != 512) return 0;
  if (memcmp(lk.magic, "GBVLINK1", 8) || lk.checksum != fnv(&lk, 508)) return 0;
  return lk.generation + 1;
}

static int same_key(const struct video_rec *r) {
  return lk.hash_a == r->hash_a && lk.hash_b == r->hash_b && lk.size_lo == r->size_lo && lk.size_hi == r->size_hi;
}

int save_link_get(const struct video_rec *r, char *path, unsigned max) {
  unsigned i = (unsigned)(r - save.rec);
  path[0] = 0;
  if (i >= SAVE_RECORDS || f_open(&sf, LINK_FILE, FA_READ) != FR_OK) return 0;
  uint32_t best = 0;
  for (unsigned c = 0; c < 2; c++) {
    uint32_t g = link_read(i, c);
    if (g && same_key(r) && g > best) {
      best = g;
      unsigned n = 0;
      for (; n + 1 < max && n < LINK_PATH_MAX - 1 && lk.path[n]; n++) path[n] = lk.path[n];
      path[n] = 0;
    }
  }
  f_close(&sf);
  return best && path[0];
}

int save_link_put(const struct video_rec *r, const char *path) {
  unsigned i = (unsigned)(r - save.rec), n = strlen(path);
  if (i >= SAVE_RECORDS || n >= LINK_PATH_MAX) return -1;
  FRESULT e = f_mkdir(SAVE_DIR);
  if (e != FR_OK && e != FR_EXIST) return -1;
  if (f_open(&sf, LINK_FILE, FA_READ | FA_WRITE | FA_OPEN_ALWAYS) != FR_OK) return -1;
  int err = 0;
  /* the file reaches this record: zero sectors up to it (written before the link) */
  FSIZE_t need = (FSIZE_t)(2 * i + 2) * 512u, size = f_size(&sf) & ~(FSIZE_t)511;
  if (size < need) {
    memset(&lk, 0, sizeof lk);
    UINT put;
    if (f_lseek(&sf, size) != FR_OK) err = 1;
    for (; !err && size < need; size += 512)
      if (f_write(&sf, &lk, 512, &put) != FR_OK || put != 512) err = 1;
    if (!err && f_sync(&sf) != FR_OK) err = 1;
  }
  uint32_t g0 = err ? 0 : link_read(i, 0), g1 = err ? 0 : link_read(i, 1);
  unsigned c = !g0 ? 0 : !g1 ? 1 : g0 <= g1 ? 0 : 1;        /* not the newer whole copy */
  uint32_t gen = (g0 > g1 ? g0 : g1);                      /* (= the newer generation + 1) */
  memset(&lk, 0, sizeof lk);
  memcpy(lk.magic, "GBVLINK1", 8);
  lk.generation = gen;
  lk.hash_a = r->hash_a;
  lk.hash_b = r->hash_b;
  lk.size_lo = r->size_lo;
  lk.size_hi = r->size_hi;
  memcpy(lk.path, path, n);
  lk.checksum = fnv(&lk, 508);
  UINT put = 0;
  if (!err && (f_lseek(&sf, (FSIZE_t)(2 * i + c) * 512u) != FR_OK || f_write(&sf, &lk, 512, &put) != FR_OK || put != 512)) err = 1;
  if (f_close(&sf) != FR_OK) err = 1;
  return err ? -1 : 0;
}
