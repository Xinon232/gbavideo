/* Halim Jarrar, 2026. GPL-3.0-or-later. The file list's folder listing (browse.h). */
#include "browse.h"
#include <string.h>
#include "ff.h"
#include "font.h"
#include "stats.h"
#include "stream.h"

struct entry { uint32_t name, size_lo, size_hi, dir; };
/* In the stream ring: entries, the sorted order, a merge buffer, the names. */
#define AREA (RING_SIZE + GBV_MAX_PACKET)
#define ENTRIES ((struct entry *)ring)
#define ORDER ((uint16_t *)(ring + BROWSE_MAX * sizeof(struct entry)))
#define TMP (ORDER + BROWSE_MAX)
#define POOL ((char *)(TMP + BROWSE_MAX))
#define POOL_SIZE (AREA - (unsigned)(POOL - (char *)ring))
static unsigned count;

static int ends_with(const char *s, const char *ext) {
  unsigned n = strlen(s), m = strlen(ext);
  if (n <= m) return 0;
  for (unsigned i = 0; i < m; i++) {
    char c = s[n - m + i];
    if (c >= 'A' && c <= 'Z') c += 32;
    if (c != ext[i]) return 0;
  }
  return 1;
}

static int same_ci(const char *a, const char *b) {
  for (; *a && *b; a++, b++) {
    char x = *a, y = *b;
    if (x >= 'a' && x <= 'z') x -= 32;
    if (y >= 'a' && y <= 'z') y -= 32;
    if (x != y) return 0;
  }
  return !*a && !*b;
}

static int before(uint16_t a, uint16_t b) {
  const struct entry *x = &ENTRIES[a], *y = &ENTRIES[b];
  if (x->dir != y->dir) return x->dir > y->dir;
  return fold_compare(POOL + x->name, POOL + y->name) <= 0;
}

unsigned browse_scan(const char *path, unsigned kind) {
  static DIR dir;
  static FILINFO fno;
  unsigned used = 0;
  count = 0;
  STATS->list_scans++;
  if (f_opendir(&dir, path) != FR_OK) return 0;
  while (count < BROWSE_MAX && f_readdir(&dir, &fno) == FR_OK && fno.fname[0]) {
    if ((fno.fattrib & AM_HID) || fno.fname[0] == '.' || same_ci(fno.fname, "GBAVIDEO.SYS")) continue;
    int d = (fno.fattrib & AM_DIR) != 0;
    if (!d && (kind == BROWSE_SRT ? !ends_with(fno.fname, ".srt")
                : !ends_with(fno.fname, ".gbvideo") && !ends_with(fno.fname, ".mp3") && !ends_with(fno.fname, ".gac"))) continue;   /* 5.0: songs */
    unsigned n = strlen(fno.fname) + 1;
    if (used + n > POOL_SIZE) break;
    memcpy(POOL + used, fno.fname, n);
    struct entry *e = &ENTRIES[count];
    e->name = used;
    e->size_lo = (uint32_t)fno.fsize;
    e->size_hi = (uint32_t)((uint64_t)fno.fsize >> 32);
    e->dir = (uint32_t)d;
    ORDER[count] = (uint16_t)count;
    used += n;
    count++;
  }
  f_closedir(&dir);
  for (unsigned w = 1; w < count; w *= 2) {      /* bottom-up merge sort of the order */
    for (unsigned lo = 0; lo < count; lo += 2 * w) {
      unsigned mid = lo + w < count ? lo + w : count, hi = lo + 2 * w < count ? lo + 2 * w : count;
      unsigned i = lo, j = mid, o = lo;
      while (i < mid && j < hi) TMP[o++] = before(ORDER[i], ORDER[j]) ? ORDER[i++] : ORDER[j++];
      while (i < mid) TMP[o++] = ORDER[i++];
      while (j < hi) TMP[o++] = ORDER[j++];
    }
    memcpy(ORDER, TMP, count * sizeof ORDER[0]);
  }
  return count;
}

const char *browse_name(unsigned i) { return POOL + ENTRIES[ORDER[i]].name; }
int browse_is_dir(unsigned i) { return (int)ENTRIES[ORDER[i]].dir; }
uint64_t browse_size(unsigned i) { return ENTRIES[ORDER[i]].size_lo | (uint64_t)ENTRIES[ORDER[i]].size_hi << 32; }
int browse_find(const char *name) {
  for (unsigned i = 0; i < count; i++)
    if (!strcmp(browse_name(i), name)) return (int)i;
  return -1;
}
