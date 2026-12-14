/* halimj, 2026. GPL-3.0-or-later. Subtitles during playback (subs.h). */
#include "subs.h"
#include <string.h>
#include "audio.h"
#include "ff.h"
#include "font.h"
#include "gbv_format.h"
#include "hw.h"
#include "play.h"
#include "save.h"
#include "srt.h"
#include "stats.h"
#include "stream.h"

#define REG_BLDCNT 0x04000050u
#define REG_BLDALPHA 0x04000052u

/* ---- the index: EWRAM (2.0: its VRAM part went to EWRAM, the second mode
 * 4 screen buffer uses that VRAM; its IWRAM part too, for the GAC decoder) ---- */
static struct srt_cue cue_ew[SUBS_MAX_CUES];

static const struct srt_cue *cue_at(unsigned i) { return &cue_ew[i]; }
static void cue_put(unsigned i, const struct srt_cue *c) {
  volatile uint32_t *d = (volatile uint32_t *)&cue_ew[i];
  d[0] = c->a;
  d[1] = c->b;
}

/* ---- the file ---- */
static FIL sfil;
static DWORD smap[32];
static int sfil_open;
static struct srt_src src;
static unsigned enc, ncues, found, status = SUBS_NO_FILE;   /* found: timing lines in the file */
static uint32_t max_dur;
static char spath[LINK_PATH_MAX];
static int imported, indexed;
static struct video_rec *vrec;
/* 5.0: songs use the copy of srt.c that runs from ROM (srt_rom.o): the MP3
 * decoder holds the IWRAM place of srt.c's own code then (iwov.h). */
int subs_rom;
int srt_build_rom(const struct srt_src *s, void *scratch, unsigned scratch_size, unsigned max_cues, struct srt_info *info);
unsigned srt_text_rom(const struct srt_src *s, unsigned enc, uint32_t off, char *out, unsigned max);
unsigned srt_active_rom(srt_at_fn at, unsigned n, uint32_t max_dur, int32_t t, uint16_t *out, unsigned max, uint32_t *next);
static const struct gbv_header *vh;
static int visible = 1;

static unsigned src_read(void *ctx, uint32_t off, uint8_t *buf, unsigned n) {
  (void)ctx;
  UINT got = 0;
  STATS->sub_reads++;
  if (f_lseek(&sfil, off) != FR_OK || f_read(&sfil, buf, n, &got) != FR_OK) return 0;
  return got;
}

static void file_close(void) {
  if (sfil_open) f_close(&sfil);
  sfil_open = 0;
}

static int file_open(void) {
  file_close();
  if (!spath[0] || f_open(&sfil, spath, FA_READ) != FR_OK) return 0;
  sfil_open = 1;
  smap[0] = sizeof smap / sizeof smap[0];
  sfil.cltbl = smap;
  if (f_lseek(&sfil, CREATE_LINKMAP) != FR_OK) sfil.cltbl = 0;
  src.read = src_read;
  src.ctx = 0;
  src.size = (uint32_t)(f_size(&sfil) > 0xFFFFFFFFu ? 0xFFFFFFFFu : f_size(&sfil));
  return 1;
}

static void hide_all(void);
static void reset_display(void);

/* Builds the index (the stream ring is the scratch space). */
static void build_index(void) {
  volatile struct gbv_stats *s = STATS;
  indexed = 1;
  ncues = found = 0;
  reset_display();
  if (!file_open()) { status = SUBS_ERROR; s->sub_status = status; return; }
  struct srt_info info;
  uint32_t t = cycles();
  if ((subs_rom ? srt_build_rom : srt_build)(&src, ring, RING_SIZE + GBV_MAX_PACKET, SUBS_MAX_CUES, &info)) {
    status = SUBS_ERROR;
  } else {
    const struct srt_cue *c = (const struct srt_cue *)(const void *)ring;
    for (unsigned i = 0; i < info.count; i++) cue_put(i, &c[i]);
    ncues = info.count;
    enc = info.enc;
    max_dur = info.max_dur;
    status = ncues ? SUBS_OK : SUBS_EMPTY;
    s->sub_found = info.found;
    found = info.found;
  }
  s->sub_build_cycles = cycles() - t;
  s->sub_status = status;
  s->sub_cues = ncues;
  s->sub_enc = enc;
  s->sub_builds++;
}

static int ends_with_ci(const char *s, const char *e) {
  unsigned n = strlen(s), m = strlen(e);
  if (n < m) return 0;
  for (unsigned i = 0; i < m; i++) {
    char a = s[n - m + i], b = e[i];
    if (a >= 'A' && a <= 'Z') a += 32;
    if (a != b) return 0;
  }
  return 1;
}

void subs_open(const char *video_path, struct video_rec *rec, const struct gbv_header *h) {
  volatile struct gbv_stats *s = STATS;
  vrec = rec;
  vh = h;
  visible = 1;
  indexed = 0;
  ncues = 0;
  status = SUBS_NO_FILE;
  file_close();
  reset_display();
  imported = rec && save_link_get(rec, spath, sizeof spath);
  if (imported && !file_open()) imported = 0;    /* (the imported file is gone: the automatic one) */
  if (!imported) {
    /* the .srt with the video's name beside it */
    unsigned n = strlen(video_path);
    if (ends_with_ci(video_path, ".gbvideo")) n -= 8;
    else if (ends_with_ci(video_path, ".mp3") || ends_with_ci(video_path, ".gac")) n -= 4;   /* 5.0: songs */
    spath[0] = 0;
    if (n + 5 <= sizeof spath) {
      memcpy(spath, video_path, n);
      memcpy(spath + n, ".srt", 5);
      if (!file_open()) spath[0] = 0;
    }
  }
  file_close();
  s->sub_imported = (uint32_t)imported;
  s->sub_timing = (uint32_t)(rec ? rec->sub_timing : 0);
  s->sub_status = spath[0] ? SUBS_OK : SUBS_NO_FILE;
  s->sub_cues = 0;
  if (spath[0]) status = SUBS_OK;
  if (spath[0] && subs_enabled()) build_index();
  s->sub_on = (uint32_t)subs_enabled();
}

void subs_close(void) {
  hide_all();
  file_close();
  vrec = 0;
  status = SUBS_NO_FILE;
  ncues = 0;
}

const char *subs_path(void) { return spath; }
int subs_imported(void) { return imported; }
int subs_status(void) { return spath[0] ? status : SUBS_NO_FILE; }
unsigned subs_cues(void) { return ncues; }
int subs_cut(void) { return status == SUBS_OK && found > ncues; }

int subs_enabled(void) {
  if (!vrec) return 0;
  if (vrec->flags & SUBF_SET) return (vrec->flags & SUBF_ON) != 0;
  return spath[0] != 0;
}

int subs_set_enabled(int on) {
  vrec->flags = (uint8_t)((vrec->flags & ~(SUBF_ON | SUBF_SET)) | SUBF_SET | (on ? SUBF_ON : 0));
  STATS->sub_on = (uint32_t)(on != 0);
  if (!on) { hide_all(); reset_display(); return 0; }
  if (spath[0] && !indexed) { build_index(); return 1; }
  return 0;
}

int subs_import(const char *path) {
  if (!vrec || strlen(path) >= sizeof spath) return -1;
  if (save_link_put(vrec, path)) return -1;
  strcpy(spath, path);
  imported = 1;
  STATS->sub_imported = 1;
  build_index();
  return 1;
}

static int live(void) { return status == SUBS_OK && ncues && indexed && subs_enabled(); }
int subs_live(void) { return live() && visible; }

/* ---- what is on screen, what comes next ---- */
#define POOL 384u            /* tiles 640..1023 (512..639: the overlay) */
#define TILE_BASE 640u
#define OAM_FIRST 4u
#define MAX_SPRITES 124u
#define MAX_LINES 24u
#define TEXT_MAX 1024u
#define BANDS 30u

struct plan {
  uint16_t cues[4];
  uint8_t n, valid, shown, same;
  int32_t from, until;       /* cs: valid in [from, until) */
  int16_t ox, oy;            /* screen position of the sprites' first tile */
  uint8_t nbands, semi;
  uint8_t c0[BANDS], c1[BANDS];
  uint16_t toff[BANDS];
  uint16_t t0, nt;
};
static struct plan cur, nxt;
enum { P_NONE, P_TEXT, P_LAYOUT, P_RENDER, P_READY };
static unsigned phase, progress, inplace;
static unsigned oam_used;

/* the next text: cues' texts, its lines and their place */
struct line { uint16_t start, len; uint8_t font, w; int16_t x, y; };
static char text[TEXT_MAX];
static uint16_t tlen, cue_at_text[5];
static struct line lines[MAX_LINES];
static unsigned nlines, sideways, angle, style, tw8, th8;   /* text tiles wide / high */
static uint32_t occ[BANDS];   /* text tile rows: tiles with text */
static uint32_t est_text = 60000, est_layout = 60000, est_row = 40000;

static void stats_text(const char *t) {
  char *d = (char *)GBV_STATS_SUB;
  unsigned i = 0;
  for (; t && t[i] && i < 0x2FF; i++) d[i] = t[i];
  while (i && d[i - 1] == '\n') i--;
  d[i] = 0;
}

static void hide_all(void) {
  for (unsigned k = 0; k < oam_used; k++) OAM[(OAM_FIRST + k) * 4] = 0x0200;
  oam_used = 0;
  cur.shown = 0;
  STATS->sub_shown = 0;
}

static void reset_display(void) {
  hide_all();
  cur.valid = 0;
  cur.nt = 0;
  cur.n = 0;
  phase = P_NONE;
  stats_text("");
}

static int same_set(const struct plan *a, const struct plan *b) {
  if (a->n != b->n) return 0;
  for (unsigned i = 0; i < a->n; i++) if (a->cues[i] != b->cues[i]) return 0;
  return 1;
}

/* Starts preparing the text at subtitle time t. */
static void prep_start(int32_t t, int ahead) {
  uint32_t until;
  int32_t at = t;
  /* ahead, a gap shorter than 30 ms (two refreshes) is passed over: the
   * 10 ms many files leave between cues would else be a change of its own
   * (the next cue comes that much early) */
  for (unsigned k = 0; k < (ahead ? 4u : 1u); k++) {
    nxt.n = (uint8_t)(subs_rom ? srt_active_rom : srt_active)(cue_at, ncues, max_dur, at, nxt.cues, 4, &until);
    if (nxt.n || until == SRT_NO_CHANGE || (int32_t)until - at >= 3) break;
    at = (int32_t)until;
  }
  nxt.from = t;
  nxt.until = until == SRT_NO_CHANGE ? 0x7FFFFFFF : (int32_t)until;
  nxt.valid = 1;
  nxt.same = cur.valid && same_set(&cur, &nxt);
  progress = 0;
  inplace = 0;
  tlen = 0;
  phase = nxt.same ? P_READY : P_TEXT;
}

static void write_oam(void) {
  unsigned k = 0;
  for (unsigned j = 0; j < cur.nbands; j++) {
    unsigned n = cur.c1[j] - cur.c0[j], x = (unsigned)(cur.ox + 8 * cur.c0[j]), y = (unsigned)(cur.oy + 8 * (int)j);
    unsigned tile = TILE_BASE + cur.t0 + cur.toff[j];
    while (n && k < MAX_SPRITES) {
      unsigned sz = n >= 4 ? 4 : n >= 2 ? 2 : 1;
      volatile uint16_t *o = &OAM[(OAM_FIRST + k) * 4];
      o[0] = (uint16_t)((y & 0xFF) | (sz > 1 ? 1u << 14 : 0) | (cur.semi ? 1u << 10 : 0));
      o[1] = (uint16_t)((x & 0x1FF) | (sz == 4 ? 1u << 14 : 0));
      o[2] = (uint16_t)tile;
      k++;
      x += 8 * sz;
      tile += sz;
      n -= sz;
    }
  }
  for (unsigned i = k; i < oam_used; i++) OAM[(OAM_FIRST + i) * 4] = 0x0200;
  oam_used = k;
  cur.shown = k != 0;
  STATS->sub_shown = cur.shown;
  STATS->sub_sprites = k;
}

static void swap(int32_t t) {
  volatile struct gbv_stats *s = STATS;
  if (nxt.same) {
    cur.until = nxt.until;
  } else {
    int32_t late = t - nxt.from;
    if (cur.valid) {                            /* (not after a jump) */
      if (late > (int32_t)s->sub_late_max) s->sub_late_max = (uint32_t)late;
      if (late > 3) s->sub_late++;               /* (more than two refreshes) */
    }
    cur = nxt;
    if (visible) write_oam();
    s->sub_changes++;
    s->sub_cue = cur.n ? cur.cues[0] : 0xFFFFu;
    s->sub_count = cur.n;
    s->sub_tiles = cur.nt;
    s->sub_lines = cur.n ? nlines : 0;
    stats_text(cur.n ? text : "");
  }
  cur.valid = 1;
  nxt.valid = 0;
  phase = P_NONE;
  if (cur.until != 0x7FFFFFFF) prep_start(cur.until, 1);   /* the next one, ahead */
}

/* ---- layout ---- */

static uint32_t next_cp(const char **p) {
  if (**p == '\n' || !**p) return 0;
  return utf8_next(p);
}

/* Advances of ASCII characters in each font (0: not known yet), the rest from font.c. */
static uint8_t adv_cache[3][96];
static unsigned adv(unsigned f, uint32_t c) {
  if (c >= 32 && c < 128) {
    uint8_t *a = &adv_cache[f][c - 32];
    if (!*a) *a = (uint8_t)(font_advance(f, c) | 0x80);
    return *a & 0x7F;
  }
  return font_advance(f, c);
}
static uint32_t next_fast(const char **p) {
  unsigned char c = (unsigned char)**p;
  if (c && c < 0x80 && c != '\n') { (*p)++; return c; }
  return next_cp(p);
}

/* Lines of one original line [p, e) wrapped at maxw in font f; 0 when a
 * character is not in the small font. */
static int wrap(const char *p, const char *e, unsigned f, unsigned maxw) {
  const char *start = p;
  while (start < e && *start == ' ') start++;
  while (start < e) {
    const char *q = start, *sp = 0;
    unsigned w = 0, wsp = 0;
    const char *brk = e;
    while (q < e) {
      const char *c0 = q;
      uint32_t c = next_fast(&q);
      if (!c) { q = c0 + 1; continue; }
      unsigned a = adv(f, c);
      if (!a && c != ' ') return 0;
      if (c == ' ' && c0 > start) { sp = c0; wsp = w; }
      if (w && w + a - 1 > maxw) {
        if (sp) { brk = sp; w = wsp; } else { brk = c0; }
        break;
      }
      w += a;
    }
    /* trailing spaces out */
    const char *end = brk;
    while (end > start && end[-1] == ' ') { end--; w -= adv(f, ' '); }
    if (end > start) {
      if (nlines >= MAX_LINES) return 1;        /* (too many lines: the caller shrinks) */
      lines[nlines].start = (uint16_t)(start - text);
      lines[nlines].len = (uint16_t)(end - start);
      lines[nlines].font = (uint8_t)f;
      lines[nlines].w = (uint8_t)(w > 255 ? 255 : w);
      nlines++;
    }
    start = brk;
    while (start < e && *start == ' ') start++;
    if (brk == e) break;
  }
  return 1;
}

/* Lays out the text in size f. 1 when it fits the screen, the tiles and the sprites. */
static unsigned SW, SH, lines_all;
static int lay(unsigned f, unsigned keep_lines) {
  unsigned maxw = SW - 8;
  nlines = 0;
  for (unsigned c = 0; c < nxt.n; c++) {
    unsigned cf = f;
    for (int again = 1; again;) {
      again = 0;
      unsigned before = nlines;
      const char *p = text + cue_at_text[c], *end = text + cue_at_text[c + 1];
      while (p < end) {
        const char *e = p;
        while (e < end && *e != '\n') e++;
        if (!wrap(p, e, cf, maxw)) { nlines = before; cf = FONT_BIG; again = 1; break; }
        p = e + 1;
      }
    }
  }
  lines_all = nlines;
  if (keep_lines && nlines > keep_lines) nlines = keep_lines;
  if (nlines >= MAX_LINES && !keep_lines) return 0;
  /* the block: lines centred, 1 px above and below each line, 2 px at the sides */
  unsigned W = 0, H = 0;
  for (unsigned i = 0; i < nlines; i++) {
    if (lines[i].w > W) W = lines[i].w;
    lines[i].y = (int16_t)(H + 1);
    H += font_rows[lines[i].font] + 2u;
  }
  W += 4;
  if (H > SH - 4) return 0;
  for (unsigned i = 0; i < nlines; i++) lines[i].x = (int16_t)((W - lines[i].w) / 2);
  tw8 = (W + 7) / 8;
  th8 = (H + 7) / 8;
  /* where: centred; at the bottom / top, in the black bar beside the picture when it fits there */
  unsigned pl = vh->picture_height ? vh->picture_height : vh->height, bar;
  if (sideways) bar = 120 - pl / 3;
  else bar = screen_mode != SCREEN_ORIGINAL ? 0 : (160 - pl) / 2;
  /* 5.4: the picture moved up (Top) or down (Bottom): one bar is larger */
  int sh = picture_shift(vh->picture_height, screen_mode, angle), shp = sideways ? sh * 2 / 3 : sh;
  unsigned bar_top = (unsigned)((int)bar - shp), bar_bot = (unsigned)((int)bar + shp);
  if ((int)bar - shp < 0) bar_top = 0;
  if ((int)bar + shp < 0) bar_bot = 0;
  int bx = ((int)SW - (int)W) / 2, by;
  if ((vrec ? rec_sub_pos(vrec) : save.set.sub_pos) == SUB_TOP) by = H <= bar_top ? (int)(bar_top - H) / 2 : 2;
  else by = H <= bar_bot ? (int)SH - (int)bar_bot + (int)(bar_bot - H) / 2 : (int)SH - (int)H - 2;
  /* tiles with text (text orientation): each line's box with its bar / outline */
  for (unsigned j = 0; j < th8; j++) occ[j] = 0;
  for (unsigned i = 0; i < nlines; i++) {
    int x0 = lines[i].x - 2, x1 = lines[i].x + lines[i].w + 2, y0 = lines[i].y - 1, y1 = lines[i].y + font_rows[lines[i].font] + 1;
    if (x0 < 0) x0 = 0;
    if (x1 > (int)tw8 * 8) x1 = (int)tw8 * 8;
    uint32_t bits = ((x1 + 7) / 8 >= 32 ? 0xFFFFFFFFu : (1u << ((x1 + 7) / 8)) - 1) & ~((1u << (x0 / 8)) - 1);
    for (int j = y0 / 8; j <= (y1 - 1) / 8 && j < (int)th8; j++) occ[j] |= bits;
  }
  /* bands of the screen bitmap */
  unsigned W8 = tw8 * 8, H8 = th8 * 8, bw, bh;
  switch (angle) {
  case ANGLE_UPSIDE_DOWN: nxt.ox = (int16_t)(240 - bx - (int)W8); nxt.oy = (int16_t)(160 - by - (int)H8); bw = tw8; bh = th8; break;
  case ANGLE_RIGHT: nxt.ox = (int16_t)(240 - by - (int)H8); nxt.oy = (int16_t)bx; bw = th8; bh = tw8; break;
  case ANGLE_LEFT: nxt.ox = (int16_t)by; nxt.oy = (int16_t)(160 - bx - (int)W8); bw = th8; bh = tw8; break;
  default: nxt.ox = (int16_t)bx; nxt.oy = (int16_t)by; bw = tw8; bh = th8; break;
  }
  (void)bw;
  if (bh > BANDS) return 0;
  nxt.nbands = (uint8_t)bh;
  for (unsigned j = 0; j < bh; j++) { nxt.c0[j] = 255; nxt.c1[j] = 0; }
  for (unsigned tj = 0; tj < th8; tj++)
    for (unsigned ti = 0; ti < tw8; ti++) {
      if (!(occ[tj] >> ti & 1)) continue;
      unsigned i, j;
      switch (angle) {
      case ANGLE_UPSIDE_DOWN: i = tw8 - 1 - ti; j = th8 - 1 - tj; break;
      case ANGLE_RIGHT: i = th8 - 1 - tj; j = ti; break;
      case ANGLE_LEFT: i = tj; j = tw8 - 1 - ti; break;
      default: i = ti; j = tj; break;
      }
      if (i < nxt.c0[j]) nxt.c0[j] = (uint8_t)i;
      if (i + 1 > nxt.c1[j]) nxt.c1[j] = (uint8_t)(i + 1);
    }
  unsigned nt = 0, sprites = 0;
  for (unsigned j = 0; j < bh; j++) {
    if (nxt.c1[j] <= nxt.c0[j]) { nxt.c0[j] = nxt.c1[j] = 0; }
    unsigned n = nxt.c1[j] - nxt.c0[j];
    nxt.toff[j] = (uint16_t)nt;
    nt += n;
    sprites += n / 4 + (n & 2 ? 1 : 0) + (n & 1);
  }
  nxt.nt = (uint16_t)nt;
  return nt <= POOL && sprites <= MAX_SPRITES;
}

static void layout(void) {
  volatile struct gbv_stats *s = STATS;
  angle = play_angle_now();
  sideways = angle == ANGLE_RIGHT || angle == ANGLE_LEFT;
  SW = sideways ? 160 : 240;
  SH = sideways ? 240 : 160;
  style = vrec ? rec_sub_style(vrec) : save.set.sub_style;
  nxt.semi = style == SUB_HALF;
  /* 5.4: always the full SuperFW size (Small and Medium could not draw every script);
     too much text: the lines that fit */
  if (!lay(FONT_BIG, 0)) {
    for (unsigned keep = lines_all < MAX_LINES ? lines_all : MAX_LINES - 1; keep >= 1; keep--)
      if (lay(FONT_BIG, keep)) break;
    s->sub_cut++;
  }
  s->sub_size_used = FONT_BIG;
  /* tiles: after the ones on screen, or before them, else in place once they are gone */
  unsigned ct0 = cur.shown ? cur.t0 : 0, cnt = cur.shown ? cur.nt : 0;
  if (!cnt) nxt.t0 = 0;
  else if (ct0 + cnt + nxt.nt <= POOL) nxt.t0 = (uint16_t)(ct0 + cnt);
  else if (nxt.nt <= ct0) nxt.t0 = 0;
  else { nxt.t0 = 0; inplace = 1; s->sub_inplace++; }
}

/* ---- drawing ---- */
#define LCOLS 336u   /* a line (at most 232 px) and one more glyph (at most 96 columns) */
static uint16_t lcols[2][LCOLS] IWRAM_BSS;   /* the columns of two lines (a tile row meets at most two) */
static int lslot[2] = {-1, -1};

static void line_build(unsigned k, unsigned slot) {
  uint16_t *o = lcols[slot];
  unsigned x = 0, f = lines[k].font;
  const char *p = text + lines[k].start, *e = p + lines[k].len;
  static uint16_t vis[160];                     /* 5.4: a line with Arabic, in screen order */
  unsigned nv = 0, rtl = 0;
  for (const char *q = p; q < e; q++) if ((uint8_t)*q == 0xef || ((uint8_t)*q >= 0xd8 && (uint8_t)*q <= 0xdb)) { rtl = 1; break; }
  if (rtl) {
    while (p < e && nv < 160) { uint32_t c = next_fast(&p); if (!c) break; vis[nv++] = (uint16_t)(c > 0xffff ? 0xfffd : c); }
    visual_order(vis, nv);
    for (unsigned i = 0; i < nv && x + 96 <= LCOLS; i++) x += font_glyph(f, vis[i], o + x);
  }
  while (!rtl && p < e && x + 96 <= LCOLS) {
    uint32_t c = next_fast(&p);
    if (!c) break;
    x += font_glyph(f, c, o + x);               /* (straight into the line: no copy) */
  }
  while (x < LCOLS) o[x++] = 0;
  lslot[slot] = (int)k;
}

/* The text tile row being drawn: its lines (slots of their columns). */
static struct { int x, y, rows, w; const uint16_t *cols; } rl[2] IWRAM_BSS;
static unsigned rn;
static uint16_t win[264] IWRAM_BSS;     /* ink of the row's columns u = -1 .. 256 (win[u + 1]): 10-row windows */

/* 8 bits to 8 nibbles (bit x to bit 4x). */
static inline uint32_t spread(uint32_t b) {
  b = (b | b << 12) & 0x000F000Fu;
  b = (b | b << 6) & 0x03030303u;
  return (b | b << 3) & 0x11111111u;
}
static inline uint32_t rev8(uint32_t b) {
  b = (b & 0xF0) >> 4 | (b & 0x0F) << 4;
  b = (b & 0xCC) >> 2 | (b & 0x33) << 2;
  return (b & 0xAA) >> 1 | (b & 0x55) << 1;
}

/* 8x8 bits: columns (byte x, bit y) to rows (byte y, bit x), as two words of four bytes. */
static inline void transpose(uint32_t *lo, uint32_t *hi) {
  uint32_t x = *lo, y = *hi, t;
  t = (x ^ (x >> 7)) & 0x00AA00AAu; x ^= t ^ (t << 7);
  t = (y ^ (y >> 7)) & 0x00AA00AAu; y ^= t ^ (t << 7);
  t = (x ^ (x >> 14)) & 0x0000CCCCu; x ^= t ^ (t << 14);
  t = (y ^ (y >> 14)) & 0x0000CCCCu; y ^= t ^ (t << 14);
  t = (x ^ (y << 4)) & 0xF0F0F0F0u; x ^= t; y ^= t >> 4;
  *lo = x;
  *hi = y;
}

/* One 8x8 tile from its text columns: ink[0..9] are the columns u-1..u+8
 * as 10-row windows (bit r: row v-1+r), barc[x] the bar rows of column x.
 * Colours: 1 white, 2 outline (border style), 3 bar. Written to dst turned
 * by angle: sideways a screen row is a text column, else the columns are
 * transposed to rows. */
IWRAM_CODE static void tile_out(volatile uint32_t *dst, const uint16_t *ink, const uint8_t *barc, unsigned bars, unsigned a) {
  uint32_t il = 0, ih = 0, ol = 0, oh = 0;
  for (unsigned x = 0; x < 8; x++) {
    uint32_t i = (uint32_t)(ink[x + 1] >> 1) & 0xFF, o;
    if (bars) o = barc[x] & ~i;
    else {
      unsigned d = ink[x] | ink[x + 1] | ink[x + 2];
      o = ((d | d << 1 | d >> 1) >> 1) & ~i & 0xFF;
    }
    if (x < 4) { il |= i << (8 * x); ol |= o << (8 * x); }
    else { ih |= i << (8 * (x - 4)); oh |= o << (8 * (x - 4)); }
  }
  unsigned k = bars ? 3 : 2;
  if (a == ANGLE_RIGHT || a == ANGLE_LEFT) {
    for (unsigned sy = 0; sy < 8; sy++) {
      unsigned c = a == ANGLE_RIGHT ? sy : 7 - sy;
      uint32_t i = (c < 4 ? il >> (8 * c) : ih >> (8 * (c - 4))) & 0xFF, o = (c < 4 ? ol >> (8 * c) : oh >> (8 * (c - 4))) & 0xFF;
      if (a == ANGLE_RIGHT) { i = rev8(i); o = rev8(o); }
      dst[sy] = spread(i) | spread(o) * k;
    }
    return;
  }
  transpose(&il, &ih);
  transpose(&ol, &oh);
  for (unsigned y = 0; y < 8; y++) {
    uint32_t i = (y < 4 ? il >> (8 * y) : ih >> (8 * (y - 4))) & 0xFF, o = (y < 4 ? ol >> (8 * y) : oh >> (8 * (y - 4))) & 0xFF;
    if (a == ANGLE_UPSIDE_DOWN) dst[7 - y] = spread(rev8(i)) | spread(rev8(o)) * k;
    else dst[y] = spread(i) | spread(o) * k;
  }
}

/* Draws text tile row tj (its lines' columns ready in rl). */
IWRAM_CODE static void render_tiles(unsigned tj) {
  int v0 = (int)tj * 8 - 1;                       /* window rows v0 .. v0 + 9 */
  unsigned W = tw8 * 8 + 2;
  for (unsigned u = 0; u < W; u++) win[u] = 0;
  for (unsigned q = 0; q < rn; q++) {
    int sh = rl[q].y - v0, x = rl[q].x;
    for (int i = 0; i < rl[q].w + 1 && x + i + 1 < (int)W; i++) {
      unsigned m = rl[q].cols[i];
      win[x + i + 1] |= (uint16_t)((sh >= 0 ? m << sh : m >> -sh) & 0x3FF);
    }
  }
  unsigned bars = style != SUB_BORDER;
  uint8_t barc[8];
  for (unsigned ti = 0; ti < tw8; ti++) {
    unsigned i, j;
    switch (angle) {
    case ANGLE_UPSIDE_DOWN: i = tw8 - 1 - ti; j = th8 - 1 - tj; break;
    case ANGLE_RIGHT: i = th8 - 1 - tj; j = ti; break;
    case ANGLE_LEFT: i = tj; j = tw8 - 1 - ti; break;
    default: i = ti; j = tj; break;
    }
    if (i < nxt.c0[j] || i >= nxt.c1[j]) continue;
    volatile uint32_t *dst = OBJ_TILES + (TILE_BASE - 512u + nxt.t0 + nxt.toff[j] + (i - nxt.c0[j])) * 8u;
    if (!(occ[tj] >> ti & 1)) { for (unsigned r = 0; r < 8; r++) dst[r] = 0; continue; }
    if (bars) {
      for (unsigned x = 0; x < 8; x++) barc[x] = 0;
      for (unsigned q = 0; q < rn; q++) {
        int r0 = rl[q].y - 1 - (v0 + 1), r1 = rl[q].y + rl[q].rows + 1 - (v0 + 1);   /* bar rows in the tile */
        if (r0 < 0) r0 = 0;
        if (r1 > 8) r1 = 8;
        if (r1 <= r0) continue;
        unsigned rows = ((1u << r1) - 1) & ~((1u << r0) - 1);
        int x0 = rl[q].x - 2 - (int)ti * 8, x1 = rl[q].x + rl[q].w + 2 - (int)ti * 8;
        if (x0 < 0) x0 = 0;
        if (x1 > 8) x1 = 8;
        for (int x = x0; x < x1; x++) barc[x] |= (uint8_t)rows;
      }
    }
    tile_out(dst, win + ti * 8, barc, bars, angle);
  }
}

/* A piece of the drawing: text tile row tj (1), or first the columns of
 * one of its lines (0: the row comes in the next piece). */
static int render_piece(unsigned tj) {
  int v0 = (int)tj * 8 - 1;
  unsigned ln[2], nl = 0;
  for (unsigned k = 0; k < nlines && nl < 2; k++) {
    int y0 = lines[k].y - 1, y1 = lines[k].y + font_rows[lines[k].font] + 1;
    if (y1 > v0 && y0 < v0 + 10) ln[nl++] = k;
  }
  for (unsigned q = 0; q < nl; q++) {
    if (lslot[0] == (int)ln[q] || lslot[1] == (int)ln[q]) continue;
    unsigned s = 0;                               /* a slot no line of this row uses */
    for (unsigned t = 0; t < 2; t++) {
      int used = 0;
      for (unsigned r = 0; r < nl; r++) if (lslot[t] == (int)ln[r]) used = 1;
      if (!used) { s = t; break; }
    }
    line_build(ln[q], s);
    return 0;
  }
  rn = nl;
  for (unsigned q = 0; q < nl; q++) {
    const struct line *L = &lines[ln[q]];
    rl[q].x = L->x;
    rl[q].y = L->y;
    rl[q].w = L->w;
    rl[q].rows = font_rows[L->font];
    rl[q].cols = lcols[lslot[0] == (int)ln[q] ? 0 : 1];
  }
  render_tiles(tj);
  return 1;
}

/* 5.4: a cue with Arabic letters shaped in place (they grow from 2 to 3 bytes). */
static unsigned shape_cue(char *t, unsigned n, unsigned max) {
  unsigned i = 0;
  while (i < n && !((uint8_t)t[i] >= 0xd8 && (uint8_t)t[i] <= 0xdb)) i++;
  if (i == n) return n;
  /* in place: the cue moved to the end of the free room, shaped back to its start */
  unsigned room = max + 1;
  memmove(t + room - n, t, n);
  unsigned m = ar_shape(t + room - n, n, t, room);
  STATS->sub_arabic++;
  return m;
}

/* ---- the work, a piece at a time ---- */
static void note(uint32_t *est, uint32_t c) {
  *est = c > *est ? c : *est - (*est >> 5);
  if (c > STATS->sub_work_max) STATS->sub_work_max = c;
}

/* One piece; force: whatever its cost. 1 when it did something. */
static int step(uint32_t budget, int force) {
  uint32_t t = cycles();
  switch (phase) {
  case P_TEXT: {
    if (!force && budget < est_text) return 0;
    if (progress < nxt.n) {
      cue_at_text[progress] = tlen;
      if ((unsigned)tlen + 2u < TEXT_MAX) {
        unsigned n = (subs_rom ? srt_text_rom : srt_text)(&src, enc, srt_offset(cue_at(nxt.cues[progress])), text + tlen, TEXT_MAX - tlen - 1);
        n = shape_cue(text + tlen, n, TEXT_MAX - tlen - 1);   /* 5.4: Arabic */
        tlen = (uint16_t)(tlen + n);
        text[tlen++] = '\n';
      }
      progress++;
    }
    if (progress >= nxt.n) {
      cue_at_text[nxt.n] = tlen;
      text[tlen] = 0;
      phase = P_LAYOUT;
    }
    note(&est_text, cycles() - t);
    return 1;
  }
  case P_LAYOUT:
    if (!force && budget < est_layout) return 0;
    if (nxt.n) {
      layout();
      lslot[0] = lslot[1] = -1;
      progress = 0;
      phase = P_RENDER;
    } else {
      nxt.nt = 0;
      nxt.nbands = 0;
      nlines = 0;
      phase = P_READY;
    }
    note(&est_layout, cycles() - t);
    return 1;
  case P_RENDER:
    if (inplace && cur.shown) return 0;          /* (drawn in place once the text on screen has gone) */
    if (!force && budget < est_row) return 0;
    {
      int drawn = render_piece(progress);
      if (drawn) progress++;
      if (progress >= th8) phase = P_READY;
      uint32_t c = cycles() - t;
      note(&est_row, c);

    }
    return 1;
  default:
    return 0;
  }
}

int subs_work(uint32_t cycles_free) {
  if (!live() || !visible || phase == P_NONE || phase == P_READY) return 0;
  return step(cycles_free, 0);
}

static int in_vblank(void) {
  unsigned l = R16(REG_VCOUNT);
  return l >= 160 && l < 226;
}

static int32_t sub_t(uint32_t ms) { return srt_time(ms, vrec ? vrec->sub_timing : 0); }

void subs_time(uint32_t video_ms) {
  if (!live() || !visible) return;
  int32_t t = sub_t(video_ms);
  STATS->sub_t = (uint32_t)t;
  if (cur.valid && t >= cur.from && t < cur.until) return;
  if (phase != P_NONE && t >= nxt.from && t < nxt.until) {
    if (!in_vblank() && t - nxt.from < 2) return;   /* (in the VBlank, unless that makes it later still) */
    if (phase == P_READY) { swap(t); return; }
    if (cur.shown && (inplace || !cur.valid || t >= cur.until)) { hide_all(); cur.valid = 0; }
    return;
  }
  /* a jump (or the next one was not ready): start from here */
  if (!in_vblank()) return;
  hide_all();
  cur.valid = 0;
  prep_start(t, 0);
}

void subs_jump(uint32_t video_ms, int sync) {
  if (!live() || !visible) { hide_all(); return; }
  hide_all();
  cur.valid = 0;
  cur.nt = 0;
  int32_t t = sub_t(video_ms);
  prep_start(t, 0);
  if (!sync) return;
  while (phase != P_READY && phase != P_NONE) step(0, 1);
  if (phase == P_READY) swap(t);
}

void subs_visible(int on) {
  visible = on;
  if (!on) { hide_all(); cur.valid = 0; phase = P_NONE; }
}

void subs_redraw(uint32_t video_ms) {
  reset_display();
  subs_jump(video_ms, 1);
}

void subs_display(void) {
  R16(REG_BLDCNT) = 0x2400;                       /* sprites marked half-transparent over BG2 and the backdrop */
  R16(REG_BLDALPHA) = 0x0810;                     /* 16/16 sprite + 8/16 below: white stays white, black halves */
}
