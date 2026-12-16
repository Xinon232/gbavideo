/* halimj, 2026. GPL-3.0-or-later.
 * gbavideo: a video player for the Game Boy Advance that streams .gbvideo
 * files from the SD card (gbaSD: SuperCard SD, EZ-Flash Omega, EverDrive
 * GBA; FAT32 and exFAT). The app around the player (play.c):
 *
 * - File list of /gbavideo and its folders (A: open, B: up a folder,
 *   SELECT: Settings, L+R: sleep); a video with a bookmark shows its time
 *   in grey on the right and asks "Play from save" / "Play from beginning".
 * - The SELECT menu during playback (playback_menu): Continue, Back to list
 *   (save / without saving), Angle, Screen (Original / Zoom / Stretch /
 *   Fill), Subtitles (its own page: on / off, timing, Import Subtitles,
 *   size, position and style), all per video; Seeking (all videos).
 * - Settings (file list, SELECT): Lock, Frame rate, Volume Boost, Change
 *   default settings (angle, screen, subtitles and their look for videos
 *   played for the first time; Reset to default), About.
 * Settings and bookmarks: save.c (/gbavideo/GBAVIDEO.SYS). */
#include <stdint.h>
#include <string.h>
#include "alloc_hint.h"
#include "cartram.h"
#include "audio.h"
#include "browse.h"
#include "cart_io.h"
#include "exfat_repair.h"
#include "speedtest.h"
#include "ezfo_driver.h"
#include "ff.h"
#include "font.h"
#include "hw.h"
#include "input.h"
#include "play.h"
#include "iwov.h"
#include "save.h"
#include "song.h"
#include "songfile.h"
#include "stats.h"
#include "stream.h"
#include "subs.h"
#include "ui.h"

#define ROOT "/gbavideo"
#define VERSION "5.5"

static FATFS fs;
static char cur_dir[512] = ROOT;
static char sel_name[256];
static char path[768];
static char title[256];

static const char *cart_name(unsigned k) {
  switch (k) {
  case CART_SUPERCARD: return "SuperCard";
  case CART_EZFO: return ezfo_probe_info.irq_hook ? "EZ-Flash Omega (IRQ hook)" : "EZ-Flash Omega";
  case CART_EDGBA: return "EverDrive GBA";
  default: return "none found";
  }
}

static void stats_text(const char *t) {
  char *d = (char *)GBV_STATS_TEXT;
  unsigned i = 0;
  for (; t[i] && i < 255; i++) d[i] = t[i];
  d[i] = 0;
}

static void fail(const char *what, unsigned code) {
  static char t[160];
  char *o = fmt_s(t, what);
  o = fmt_s(o, " (");
  o = fmt_u(o, code);
  o = fmt_s(o, ")\nCart: ");
  fmt_s(o, cart_name(cart_kind));
  STATS->state = ST_ERROR;
  STATS->error = code ? code : 1;
  ui_message("gbavideo", t);
  stats_text(t);
  for (;;) halt();
}

static void wait_ab(void) {
  input_reset();
  for (;;) {
    uint32_t v = vblank_count;
    while (vblank_count == v) halt();
    if (input_frame() & (KEY_A | KEY_B)) return;
  }
}

/* The name without ".gbvideo" (5.0: ".mp3", ".gac"). */
static void shown_name(char *o, const char *name, int dir) {
  unsigned n = strlen(name);
  if (!dir) n -= sf_kind_of(name) ? (n > 4 ? 4 : 0) : (n > 8 ? 8 : 0);
  if (n > 255) n = 255;
  memcpy(o, name, n);
  o[n] = 0;
}

/* ---- file list ---- */
static void list_row(const struct list *l, unsigned i, struct row *o) {
  (void)l;
  int d = browse_is_dir(i);
  shown_name(o->text, browse_name(i), d);
  if (d) { o->flags |= RF_FOLDER; return; }
  const struct video_rec *r = save_peek(browse_name(i), browse_size(i));
  if (r && r->frame != NO_BOOKMARK) fmt_ms_time(o->right, r->ms);
}

static const char *dir_title(void) {
  if (!strcmp(cur_dir, ROOT)) return "gbavideo";
  const char *t = strrchr(cur_dir, '/');
  return t ? t + 1 : cur_dir;
}

/* ---- the bookmark question ---- */
static const struct video_rec *ask_rec;
static void prompt_row(const struct list *l, unsigned i, struct row *o) {
  (void)l;
  if (i == 0) {
    strcpy(o->text, "Play from save");
    fmt_ms_time(o->right, ask_rec->ms);
  } else {
    strcpy(o->text, "Play from beginning");
  }
}

static void open_video(unsigned i) {
  const char *name = browse_name(i);
  uint64_t size = browse_size(i);
  shown_name(title, name, 0);
  struct video_rec *rec = save_video(name, size, 1);
  uint32_t start = 0;
  if (rec->frame != NO_BOOKMARK) {
    ask_rec = rec;
    struct list q = {.title = title, .count = 2, .exits = KEY_A | KEY_B, .screen = SCR_PROMPT, .row = prompt_row};
    if (list_run(&q) != KEY_A) return;
    if (q.sel == 0) start = rec->frame;
  }
  if (strlen(cur_dir) + strlen(name) + 2 > sizeof path) return;
  char *o = fmt_s(path, cur_dir);
  *o++ = '/';
  fmt_s(o, name);
  strcpy(sel_name, name);
  int r = sf_kind_of(name) ? song_play(path, title, rec, start) : play(path, title, rec, start);
  if (r != PLAY_OK) {
    volatile struct gbv_stats *s = STATS;
    s->state = r == PLAY_CARD_ERROR ? ST_ERROR : ST_FILE_ERROR;
    s->error = (uint32_t)r;
    static char why[160];
    const char *w = r == PLAY_REFUSED ? (const char *)GBV_STATS_TEXT : r == PLAY_CANNOT_OPEN ? "It cannot be opened."
                    : r == PLAY_BAD_FILE ? (sf_kind_of(name) == SONG_GAC ? "It is not a GAC file." : sf_kind_of(name) ? "It is not an MP3 file." : "It is not a .gbvideo file.") : "SD card read error.";
    char *p = fmt_s(why, "Cannot play this file:\n");
    unsigned k = 0;
    for (; w[k] && k < 100; k++) *p++ = w[k];
    fmt_s(p, "\n\nA: Back");
    ui_message(title, why);
    stats_text(why);
    wait_ab();
    s->state = ST_PICKER;
  }
}

/* ---- Settings ---- */
static const char *const lock_names[2] = {"Screen off", "Screen on"};
static const char *const step_names[6] = {"1 s", "10 s", "1 min", "5 min", "10 min", "30 min"};
static const char *const rate_names[3] = {"Full", "Half", "Auto"};
static const char *const screen_names[4] = {"Original", "Zoom", "Stretch", "Fill"};
static const char *const angle_names[4] = {"Normal", "90\xc2\xb0 right", "90\xc2\xb0 left", "Upside down"};
static const char *const picture_names[3] = {"Middle", "Top", "Bottom"};
static const char *const sub_pos_names[2] = {"Top", "Bottom"};
static const char *const sub_style_names[3] = {"Border", "Bars", "Half-transparent bars"};
/* 3.0: the main Settings hold what is for all videos; angle, screen and
 * subtitles are set per video (the menu during playback), their values for
 * videos played for the first time on Change default settings. */
enum { SET_LOCK, SET_RATE, SET_BOOST, SET_DEFAULTS, SET_ABOUT, SET_ROWS };
enum { D_ANGLE, D_SCREEN, D_PICTURE, D_SUBS, D_POS, D_STYLE, D_RESET, D_ROWS };

static void name_value(char *o, const char *name, const char *value) {
  o = fmt_s(o, name);
  o = fmt_s(o, ": ");
  fmt_s(o, value);
}

static void settings_row(const struct list *l, unsigned i, struct row *o) {
  (void)l;
  const struct settings *s = &save.set;
  switch (i) {
  case SET_LOCK: name_value(o->text, "Lock", lock_names[s->lock_screen]); break;
  case SET_RATE: name_value(o->text, "Frame rate", rate_names[s->frame_mode]); break;
  case SET_BOOST: name_value(o->text, "Volume Boost", s->boost_on ? "On" : "Off"); break;
  case SET_DEFAULTS: strcpy(o->text, "Change default settings"); o->flags |= RF_SEP; break;
  default: strcpy(o->text, "About"); o->flags |= RF_SEP; break;
  }
}

static void defaults_row(const struct list *l, unsigned i, struct row *o) {
  (void)l;
  const struct settings *s = &save.set;
  switch (i) {
  case D_ANGLE: name_value(o->text, "Angle", angle_names[s->def_angle & 3]); break;
  case D_SCREEN: name_value(o->text, "Screen", screen_names[s->widescreen & 3]); break;
  case D_PICTURE: name_value(o->text, "Picture", picture_names[s->def_picture]); break;
  case D_SUBS: name_value(o->text, "Subtitles", s->def_sub_off ? "Off" : "On"); o->flags |= RF_SEP; break;
  case D_POS: name_value(o->text, "Subtitle position", sub_pos_names[s->sub_pos]); break;
  case D_STYLE: name_value(o->text, "Subtitle style", sub_style_names[s->sub_style]); break;
  default: strcpy(o->text, "Reset to default"); o->flags |= RF_SEP; break;
  }
}

/* Change default settings: for videos played for the first time (videos
 * with saved settings keep theirs). */
static void defaults_screen(void) {
  struct list l = {.title = "Default settings", .count = D_ROWS, .exits = KEY_A | KEY_B | KEY_SELECT, .lock = 1,
                   .screen = SCR_DEFAULTS, .row = defaults_row};
  struct settings *s = &save.set;
  for (;;) {
    unsigned k = list_run(&l);
    if (k == LIST_LOCK) { ui_sleep(); continue; }
    if (k != KEY_A) break;
    int c;
    switch (l.sel) {
    case D_ANGLE: if ((c = ui_pick("Angle (new videos)", angle_names, 4, s->def_angle & 3, SCR_CHOICE)) >= 0) s->def_angle = (uint8_t)c; break;
    case D_SCREEN: if ((c = ui_pick("Screen (new videos)", screen_names, 4, s->widescreen & 3, SCR_CHOICE)) >= 0) s->widescreen = (uint8_t)c; break;
    case D_SUBS: s->def_sub_off ^= 1; break;
    case D_PICTURE: if ((c = ui_pick("Picture (new videos)", picture_names, 3, s->def_picture, SCR_CHOICE)) >= 0) s->def_picture = (uint8_t)c; break;
    case D_POS: if ((c = ui_pick("Subtitle position (new videos)", sub_pos_names, 2, s->sub_pos, SCR_CHOICE)) >= 0) s->sub_pos = (uint8_t)c; break;
    case D_STYLE: if ((c = ui_pick("Subtitle style (new videos)", sub_style_names, 3, s->sub_style, SCR_CHOICE)) >= 0) s->sub_style = (uint8_t)c; break;
    default:
      s->def_angle = ANGLE_NORMAL; s->widescreen = SCREEN_ORIGINAL; s->def_sub_off = 0;
      s->def_picture = PICTURE_MIDDLE; s->sub_pos = SUB_BOTTOM; s->sub_style = SUB_BORDER;
      break;
    }
  }
}

static const char *const about_titles[7] = {"About", "Controls", "License", "Video and converter", "SD card and files", "Text and fonts", "Songs"};
static const char *const about_lines[7][9] = {
  {"gbavideo " VERSION, "(c) 2026 halimj", "GPL-3.0-or-later", "No warranty.", "Source:", "github.com/Xinon232/gbavideo",
   "halimj.itch.io", "halimj.itch.io", ""},
  {"#File list", "A: Open   B: Back", "Select: Settings", "#Playing", "A: Pause   Start: Bookmark",
   "Left / Right: Seek (hold)", "Up / Down: Volume Boost", "Select: Menu   L+R: Lock", "Hold Start/Select: day/night"},
  {"gbavideo is free software under", "the GNU GPL 3.0 or later", "(GPL-3.0-or-later).", "It comes with no warranty.",
   "#Source code", "github.com/Xinon232/gbavideo", "Parts made by others and their", "licenses are on the next pages.", "Helix: see Songs and NOTICES."},
  {"#Video codec and format", "Ausar's GBA Video Player", "License: GPL-3.0", "used with Ausar's permission",
   "#PC converter", "GBA Video Studio by CompuMaxx", "License: GPL-3.0", "", ""},
  {"#SD card driver: SuperCard", "SuperFW by David Guillen Fandos", "License: GPL 3.0 or later", "#EverDrive and Omega drivers",
   "EverDrive: code by krikzz, MIT", "Omega: halimj, GPL, after", "the Omega kernel (Apache 2.0)", "gbaSD by halimj (GPL)",
   "Files: FatFs by ChaN (BSD style)"},
  {"#Text renderer", "SuperFW by David Guillen Fandos", "License: GPL 3.0 or later", "#Fonts", "UNSCII by Viznut: GPL",
   "GNU Unifont: GPL 2.0 or later", "with the font exception", "5x7 font: gbamp3 (GPL 3.0+)", "Arabic: Ghoulam (CC BY 4.0)"},
  {"#MP3 decoder", "Helix DNA Client technology", "included. Copyright (c)", "RealNetworks, Inc., 1995-2002.", "All rights reserved.",
   "License: RealNetworks Public", "Source License 1.0", "#MP3 and GAC player", "gbamp3 by halimj (GPL)"},
};

static void settings_screen(void) {
  struct list l = {.title = "Settings", .count = SET_ROWS, .exits = KEY_A | KEY_B | KEY_SELECT, .lock = 1,
                   .screen = SCR_SETTINGS, .row = settings_row};
  struct settings before = save.set;
  struct settings *s = &save.set;
  for (;;) {
    unsigned k = list_run(&l);
    if (k == LIST_LOCK) { ui_sleep(); continue; }
    if (k != KEY_A) break;
    int c;
    switch (l.sel) {
    case SET_LOCK: s->lock_screen ^= 1; break;
    case SET_RATE: if ((c = ui_pick("Frame rate", rate_names, 3, s->frame_mode, SCR_CHOICE)) >= 0) s->frame_mode = (uint8_t)c; break;
    case SET_BOOST: s->boost_on ^= 1; s->boost_level = 0; break;
    case SET_DEFAULTS: defaults_screen(); break;
    case SET_ABOUT: ui_pages(about_titles, about_lines, 7, SCR_ABOUT); break;
    default: break;
    }
  }
  play_settings();
  if (memcmp(&before, s, sizeof before)) {
    volatile struct gbv_stats *st = STATS;
    if (save_write()) st->saves_failed++;
    else { st->saves_ok++; st->settings_saves++; }
  }
}

/* ---- the SELECT menu during playback ---- */
enum { M_CONTINUE, M_SAVE, M_NOSAVE, M_ANGLE, M_SCREEN, M_PICTURE, M_SUBS, M_SEEK, M_ROWS };
static const struct video_rec *menu_rec;
/* 5.0: a song's menu has no Screen row (5.4: nor Picture) */
static unsigned menu_item(unsigned i) { return song_playing && i >= M_SCREEN ? i + 2 : i; }
static void menu_row(const struct list *l, unsigned i, struct row *o) {
  (void)l;
  i = menu_item(i);
  if (!STATS->menu_drawn_vbl) STATS->menu_drawn_vbl = vblank_count;   /* (tests: when the menu is first drawn) */
  switch (i) {
  case M_CONTINUE: strcpy(o->text, "Continue"); break;
  case M_SAVE: strcpy(o->text, "Back to list (save)"); break;
  case M_NOSAVE: strcpy(o->text, "Back to list (without saving)"); break;
  case M_ANGLE: name_value(o->text, "Angle", angle_names[menu_rec ? rec_angle(menu_rec) : 0]); o->flags |= RF_SEP; break;
  case M_SCREEN: name_value(o->text, "Screen", screen_names[menu_rec ? rec_screen(menu_rec) : 0]); break;
  case M_PICTURE: name_value(o->text, "Picture", picture_names[menu_rec ? rec_picture(menu_rec) : 0]); break;
  case M_SUBS: name_value(o->text, "Subtitles", subs_enabled() ? "On" : "Off"); break;
  default: name_value(o->text, "Seeking", step_names[save.set.seek_step]); strcpy(o->right, "(all files)"); break;
  }
}

/* ---- Import Subtitles: folders and .srt files from the card's root ---- */
static char imp_dir[LINK_PATH_MAX];
static void import_row(const struct list *l, unsigned i, struct row *o) {
  (void)l;
  const char *n = browse_name(i);
  unsigned k = strlen(n);
  if (k > 255) k = 255;
  memcpy(o->text, n, k);
  o->text[k] = 0;
  if (browse_is_dir(i)) o->flags |= RF_FOLDER;
}

/* 1 when a file was linked. The listing is in the stream ring. */
static int import_screen(void) {
  static char child[256];
  struct list l = {.exits = KEY_A | KEY_B, .screen = SCR_IMPORT, .row = import_row, .empty = "No folders or .srt files here."};
  int rescan = 1;
  child[0] = 0;
  imp_dir[0] = 0;                                 /* (from the card's root) */
  for (;;) {
    if (rescan) {
      play_ring_lost = 1;
      l.count = browse_scan(imp_dir[0] ? imp_dir : "/", BROWSE_SRT);
      int f = child[0] ? browse_find(child) : -1;
      l.sel = f >= 0 ? (unsigned)f : 0;
      l.top = 0;
      rescan = 0;
    }
    const char *t = strrchr(imp_dir, '/');
    l.title = imp_dir[0] && t ? t + 1 : "SD card";
    unsigned k = list_run(&l);
    if (k == KEY_B) {
      if (!imp_dir[0]) return 0;
      char *slash = strrchr(imp_dir, '/');
      strcpy(child, slash + 1);
      *slash = 0;
      rescan = 1;
      continue;
    }
    if (!l.count) continue;
    const char *n = browse_name(l.sel);
    if (strlen(imp_dir) + strlen(n) + 2 > LINK_PATH_MAX) continue;    /* (too deep for a link) */
    if (browse_is_dir(l.sel)) {
      char *o = imp_dir + strlen(imp_dir);
      *o++ = '/';
      strcpy(o, n);
      child[0] = 0;
      rescan = 1;
      continue;
    }
    static char p[LINK_PATH_MAX];
    char *o = fmt_s(p, imp_dir);
    *o++ = '/';
    fmt_s(o, n);
    if (subs_import(p) < 0) { STATS->saves_failed++; return 0; }
    STATS->links_saved++;
    return 1;
  }
}

/* ---- the Subtitles page of the menu ---- */
enum { S_ONOFF, S_IMPORT, S_TIMING, S_PLUS1, S_MINUS1, S_PLUS100, S_MINUS100, S_RESET, S_POS, S_STYLE, S_ROWS };
static const struct video_rec *subs_rec;
static char *fmt_timing(char *o, int t) {
  *o++ = t < 0 ? '-' : '+';
  unsigned a = (unsigned)(t < 0 ? -t : t);
  o = fmt_u(o, a / 100);
  *o++ = '.';
  *o++ = (char)('0' + a / 10 % 10);
  if (a % 10) *o++ = (char)('0' + a % 10);     /* (10 ms steps only in saves from before the 100 ms step) */
  return fmt_s(o, " s");
}

static void subs_row(const struct list *l, unsigned i, struct row *o) {
  (void)l;
  int on = subs_enabled();
  const struct settings *s = &save.set;
  switch (i) {
  case S_ONOFF: name_value(o->text, "Subtitles", on ? "On" : "Off"); return;
  case S_IMPORT: {
    strcpy(o->text, "Import Subtitles");
    const char *p = subs_path(), *b = strrchr(p, '/');
    b = b ? b + 1 : p;
    unsigned n = strlen(b);
    if (!p[0]) strcpy(o->right, "(none)");
    else if (n <= 16) strcpy(o->right, b);
    else { memcpy(o->right, b, 13); strcpy(o->right + 13, "..."); }
    break;
  }
  case S_TIMING: fmt_timing(fmt_s(o->text, "Timing (this video): "), subs_rec ? subs_rec->sub_timing : 0); o->flags |= RF_SUB; return;
  case S_PLUS1: strcpy(o->text, "Timing +1 s"); break;
  case S_MINUS1: strcpy(o->text, "Timing -1 s"); break;
  case S_PLUS100: strcpy(o->text, "Timing +100 ms"); break;
  case S_MINUS100: strcpy(o->text, "Timing -100 ms"); break;
  case S_RESET: strcpy(o->text, "Reset timing"); break;
  case S_POS: name_value(o->text, "Position", sub_pos_names[subs_rec ? rec_sub_pos(subs_rec) : s->sub_pos]); break;
  default: name_value(o->text, "Style", sub_style_names[subs_rec ? rec_sub_style(subs_rec) : s->sub_style]); break;
  }
  if (!on) o->flags |= RF_GREY;                   /* the rest only when they are on */
}

static void subs_page(struct video_rec *rec) {
  subs_rec = rec;
  struct list l = {.title = "Subtitles", .count = S_ROWS, .exits = KEY_A | KEY_B | KEY_SELECT, .lock = 1, .screen = SCR_SUBS,
                   .row = subs_row};
  struct settings before = save.set;
  uint8_t flags0 = rec->flags;
  int16_t timing0 = rec->sub_timing;
  int imported = 0;                               /* (the record the link is keyed by is saved with it) */
  for (;;) {
    unsigned k = list_run(&l);
    if (k == LIST_LOCK) { ui_sleep(); continue; }
    if (k != KEY_A) break;
    int c;
    static const int16_t steps[4] = {100, -100, 10, -10};   /* 10 ms units: +-1 s, +-100 ms */
    switch (l.sel) {
    case S_ONOFF:
      if (subs_set_enabled(!subs_enabled())) play_ring_lost = 1;
      break;
    case S_IMPORT: if (import_screen()) imported = 1; break;
    case S_PLUS1: case S_MINUS1: case S_PLUS100: case S_MINUS100: {
      int t = rec->sub_timing + steps[l.sel - S_PLUS1];
      if (t > SUB_TIMING_MAX) t = SUB_TIMING_MAX;
      if (t < -SUB_TIMING_MAX) t = -SUB_TIMING_MAX;
      rec->sub_timing = (int16_t)t;
      STATS->sub_timing = (uint32_t)t;
      break;
    }
    /* 3.0: the look of this video's subtitles */
    case S_RESET: rec->sub_timing = 0; STATS->sub_timing = 0; break;   /* 5.4: back to the file's own timing */
    case S_POS: if ((c = ui_pick("Position", sub_pos_names, 2, rec_sub_pos(rec), SCR_CHOICE)) >= 0) rec_set_look(rec, rec_sub_size(rec), (unsigned)c, rec_sub_style(rec)); break;
    case S_STYLE: if ((c = ui_pick("Style", sub_style_names, 3, rec_sub_style(rec), SCR_CHOICE)) >= 0) rec_set_look(rec, rec_sub_size(rec), rec_sub_pos(rec), (unsigned)c); break;
    default: break;
    }
  }
  if (memcmp(&before, &save.set, sizeof before) || flags0 != rec->flags || timing0 != rec->sub_timing || imported) {
    volatile struct gbv_stats *s = STATS;
    if (save_write()) s->saves_failed++; else { s->saves_ok++; s->settings_saves++; }
  }
}

int playback_menu(const char *t, struct video_rec *rec) {
  menu_rec = rec;
  STATS->menu_drawn_vbl = 0;
  ui_begin();
  struct list l = {.title = t, .count = song_playing ? M_ROWS - 2 : M_ROWS, .exits = KEY_A | KEY_B | KEY_SELECT, .lock = 1, .screen = SCR_MENU,
                   .row = menu_row};
  for (;;) {
    unsigned k = list_run(&l), sel = menu_item(l.sel);
    if (k == LIST_LOCK) { ui_sleep(); continue; }
    if (k != KEY_A || sel == M_CONTINUE) return MENU_CONTINUE;
    if (sel == M_SAVE) return MENU_LIST_SAVE;
    if (sel == M_NOSAVE) return MENU_LIST_NOSAVE;
    int c;
    if (sel == M_ANGLE && rec && (c = ui_pick("Angle", angle_names, 4, rec_angle(rec), SCR_ANGLE)) >= 0 && (unsigned)c != rec_angle(rec)) {
      rec_set_angle(rec, (unsigned)c);
      play_angle((unsigned)c);
      volatile struct gbv_stats *s = STATS;
      if (save_write()) s->saves_failed++; else s->saves_ok++;
    }
    /* 3.0: the screen mode of this video (shown when the menu closes) */
    if (sel == M_SCREEN && rec && (c = ui_pick("Screen", screen_names, 4, rec_screen(rec), SCR_CHOICE)) >= 0 && (unsigned)c != rec_screen(rec)) {
      rec_set_screen(rec, (unsigned)c);
      screen_mode = (unsigned)c;
      STATS->widescreen = (uint32_t)c;
      volatile struct gbv_stats *s = STATS;
      if (save_write()) s->saves_failed++; else s->saves_ok++;
    }
    /* 5.4: where the picture sits between its black bars (shown when the menu closes) */
    if (sel == M_PICTURE && rec && (c = ui_pick("Picture", picture_names, 3, rec_picture(rec), SCR_CHOICE)) >= 0 && (unsigned)c != rec_picture(rec)) {
      rec_set_picture(rec, (unsigned)c);
      picture_pos = (unsigned)c;
      STATS->picture_pos = (uint32_t)c;
      volatile struct gbv_stats *s = STATS;
      if (save_write()) s->saves_failed++; else s->saves_ok++;
    }
    if (sel == M_SUBS && rec) subs_page(rec);
    if (sel == M_SEEK && (c = ui_pick("Seek step (all files)", step_names, 6, save.set.seek_step, SCR_SEEK)) >= 0) {
      save.set.seek_step = (uint8_t)c;
      play_settings();
    }
  }
}

/* 5.5: night mode switched at a wake-up or an unlock: saved */
void ui_night_changed(unsigned on) {
  save.set.night = (uint8_t)on;
  if (save_write()) STATS->saves_failed++; else STATS->saves_ok++;
}

int main(void) {
  volatile struct gbv_stats *s = STATS;
  for (unsigned i = 0; i < 0x1000 / 4; i++) ((volatile uint32_t *)GBV_STATS_ADDR)[i] = 0;
  s->magic = GBV_STATS_MAGIC;
  s->state = ST_BOOT;
  iwov_use(IWOV_VIDEO);                            /* the video decoders' IWRAM code */
  ui_begin();
  R16(REG_TM2CNT + 2) = 0;
  R16(REG_TM3CNT + 2) = 0;
  R16(REG_TM2CNT) = 0;
  R16(REG_TM3CNT) = 0;
  R16(REG_TM3CNT + 2) = 0x0084;                    /* cascade, on: the cycle counter */
  R16(REG_TM2CNT + 2) = 0x0080;
  R32(IRQ_VECTOR) = (uint32_t)irq_handler;
  R16(REG_DISPSTAT) = 1 << 3;                      /* VBlank IRQ */
  R16(REG_IE) = IRQ_VBLANK;
  R16(REG_IME) = 1;
  ui_message("gbavideo", "Reading the SD card...");
  ezfo_irq_live = 1;                               /* our interrupt handler is in RAM */
  FRESULT r = f_mount(&fs, "", 1);
  s->cart = cart_kind;
  if (r != FR_OK) fail("No SD card or no FAT on it", r);
  cram_check();                                    /* 5.5: cart RAM read-ahead (cartram.h) */
  STATS->cram_ok = cram_ok;
#ifdef GBV_SPEEDTEST
  speedtest_run(cart_name(cart_kind));             /* (never returns) */
#endif
  exfat_repair_dir(&fs, SAVE_DIR, 1);              /* an entry set a power cut left half written */
  gbasd_alloc_hint(&fs, ROOT);
  /* The save folder now, not at the first bookmark: a new folder's cluster
   * is cleared sector by sector (128 KiB on a 64 GiB exFAT card), which
   * during playback would outlast the sound buffered. */
  {
    static FILINFO fi;
    if (f_stat(ROOT, &fi) == FR_OK && f_stat(SAVE_DIR, &fi) == FR_NO_FILE) f_mkdir(SAVE_DIR);
  }
  save_load(ring);
  ui_night = save.set.night;                       /* 5.5: night mode comes back */
  STATS->night = ui_night;
  play_settings();
  struct list l = {.exits = KEY_A | KEY_B | KEY_SELECT, .lock = 1, .screen = SCR_LIST, .row = list_row,
                   .empty = "Nothing here.\nPut .gbvideo, .mp3 or\n.gac files into the\nfolder gbavideo\non the SD card."};
  int rescan = 1;
  for (;;) {
    if (rescan) {
      l.count = browse_scan(cur_dir, BROWSE_VIDEOS);
      s->files = l.count;
      int f = sel_name[0] ? browse_find(sel_name) : -1;
      l.sel = f >= 0 ? (unsigned)f : 0;
      l.top = 0;
      rescan = 0;
    }
    l.title = dir_title();
    if (strcmp(cur_dir, ROOT)) l.empty = "Nothing to play in\nthis folder.";
    else l.empty = "Nothing here.\nPut .gbvideo, .mp3 or\n.gac files into the\nfolder gbavideo\non the SD card.";
    ui_begin();
    unsigned k = list_run(&l);                     /* (state ST_PICKER once it is drawn) */
    if (k == LIST_LOCK) { ui_sleep(); continue; }
    if (k == KEY_SELECT) { settings_screen(); continue; }
    if (k == KEY_B) {
      if (!strcmp(cur_dir, ROOT)) continue;
      char *slash = strrchr(cur_dir, '/');
      strcpy(sel_name, slash + 1);
      *slash = 0;
      rescan = 1;
      continue;
    }
    if (!l.count) continue;
    s->file_index = l.sel;
    if (browse_is_dir(l.sel)) {
      const char *n = browse_name(l.sel);
      if (strlen(cur_dir) + strlen(n) + 2 <= sizeof cur_dir) {
        char *o = cur_dir + strlen(cur_dir);
        *o++ = '/';
        strcpy(o, n);
        sel_name[0] = 0;
        rescan = 1;
      }
      continue;
    }
    open_video(l.sel);
    rescan = 1;                                    /* playback used the ring the listing was in */
  }
}
