/* halimj, 2026. GPL-3.0-or-later with the additional permission described in NOTICES.md (linking with the Helix MP3 decoder).
 * 5.0: songs. Plays an .mp3 or .gac file from the card with gbamp3's
 * decoders, always mono, with the video player's keys, menu and settings:
 *
 * - MP3: gbamp3's Helix MP3 decoder in its mono mode (gbamp3's band choice:
 *   8 bands, or 6 for constant bitrates above 256 kbps), its synthesis rate
 *   brought to 32768 Hz by gbamp3's linear interpolation. The decoder's hot
 *   code runs from the IWRAM place the video decoders use otherwise (iwov.h).
 * - GAC (gbamp3's converted songs): its blocks decoded by gbv_gac.c (the
 *   codec gbavideo's own GAC sound uses), the mid channel: mono; 32768 or
 *   44151 Hz as the file is.
 * - The sound out is gbavideo's: 9 bits on DirectSound A + B, noise shaped,
 *   the Volume Boost levels.
 * - The screen: the song's title, artist and album (gbamp3's metadata
 *   reader: ID3 tags, GAC metadata; else the file name), the time and a bar;
 *   white like the app's screens, turned by the angle (sideways the text
 *   fits the screen's height). Subtitles: the .srt beside the song (or an
 *   imported one), as for videos (lyrics).
 * - Keys as in a video: A pause, Left / Right seek by the seek step (held:
 *   repeats; the sound goes on when the key is let go), Up / Down Volume
 *   Boost, START bookmark, SELECT the menu (Continue, Back to list, Angle,
 *   Subtitles, Seeking), L+R lock (Screen off: black, sound only), sleep
 *   when locked while paused or at the end; at the end A goes back.
 * - Memory: the decoder's memory, the file buffer and the Huffman table
 *   copy are in the video's stream ring (unused by a song); a menu that used
 *   the ring (subtitles switched on, Import Subtitles) makes the song start
 *   again at the time it was at. */
#include <string.h>
#include "song.h"
#include "songfile.h"
#include "song_rs.h"
#include "song_meta.h"
#include "audio.h"
#include "boost.h"
#include "font.h"
#include "gbv_format.h"
#include "gbv_gac.h"
#include "hw.h"
#include "input.h"
#include "iwov.h"
#include "mp3dec.h"
#include "overlay.h"
#include "play.h"
#include "save.h"
#include "stats.h"
#include "stream.h"
#include "subs.h"
#include "text.h"
#include "ui.h"

#define REPEAT_FIRST 30u
#define REPEAT_NEXT 15u
#define FILL_TARGET 6144u        /* samples in the ring when filled (0.19 s at 32768 Hz: a Volume Boost change is heard that soon) */
#define START_FILL 4096u         /* before the sound starts */
#define OUT_MAX 4096u            /* samples of one decoded piece at most (an MP3 frame at 8 kHz: 2360) */

int song_playing;

/* ---- memory in the stream ring ---- */
#define ARENA_BYTES 24576u       /* gbamp3's arena */
#define huffTable xmp3_huffTable              /* (Helix statname.h) */
extern const unsigned short huffTable[];
extern const unsigned short *huffTablePtr;
#define HUFF_BYTES 8484u
static uint8_t *arena, *fbuf;
static unsigned arena_used;
static int16_t *pcm;
static int8_t *oa, *ob;

void *helix_malloc(int n) {
  unsigned k = ((unsigned)n + 7) & ~7u;
  if (n <= 0 || k > ARENA_BYTES - arena_used) return 0;
  void *p = arena + arena_used;
  arena_used += k;
  if (arena_used > STATS->song_arena) STATS->song_arena = arena_used;
  return p;
}
void helix_free(void *p) { (void)p; }

static void scratch_setup(void) {
  uint8_t *r = ring;
  arena = r;
  pcm = (int16_t *)(void *)(r + ARENA_BYTES);                  /* 2304 samples */
  uint16_t *h = (uint16_t *)(void *)(r + ARENA_BYTES + 4608);
  memcpy(h, huffTable, HUFF_BYTES);                            /* (EWRAM: a halfword in 3 cycles, ROM 4 or more) */
  huffTablePtr = h;
  fbuf = r + ARENA_BYTES + 4608 + ((HUFF_BYTES + 31) & ~31u);
  oa = (int8_t *)(fbuf + ((SF_BUFFER + 31) & ~31u));
  ob = oa + OUT_MAX;
}

/* ---- state ---- */
static unsigned kind, rate, reload;
static struct video_rec *srec;
static const char *stitle, *spath;
static struct SongMeta meta;
static uint32_t length_ms;
static uint32_t wr_abs;              /* sound position (samples) after the last one pushed */
static int paused, ended, eof, seek_dir, locked, screen_off, settings_dirty;
static uint32_t end_abs;             /* 5.1: the sound position after the last sample (eof) */
static uint32_t repeat_at, view_ms;  /* view_ms: the time shown while not playing (paused, seeking, ended) */
static int gain;
static int32_t err9, err_r;
static unsigned lr;                  /* 5.1: a stereo GAC song, played in stereo */
static HMP3Decoder dec;
static unsigned discard;             /* MP3 frames that may fail unreported (after a seek: their bit reservoir is before it) */
static struct song_rs rs;            /* the MP3 sound's resampling (song_rs.c) */
static struct gbv_gacblk gb;
static unsigned have_block;
static unsigned angle;
enum { LOCK_ON = 1, LOCK_OFF = 2 };
enum { ACT_NONE, ACT_QUIT };

static uint32_t ms_of(uint32_t abs) { return (uint32_t)((uint64_t)abs * 1000u / rate); }
static uint32_t abs_of(uint32_t ms) { return (uint32_t)((uint64_t)ms * rate / 1000u); }
static uint32_t now_ms(void) { return paused || ended || seek_dir || !audio_running() ? view_ms : ms_of(audio_abs_rd()); }

static void decoder_start(void) {
  if (kind != SONG_MP3) return;
  arena_used = 0;
  dec = MP3InitDecoder();
  /* gbamp3's choice (mp3_mono_hq): 8 bands unless constant bitrate above 256 kbps */
  unsigned hq = meta.rate >= 32000 && !(meta.bitrate > 256 && !meta.vbr);
  STATS->song_mp3_mode = 1u + hq;
  if (dec) MP3SetOutputMode(dec, (int)(1u + hq));
  rs.phase = rs.have = rs.prev = 0;
}

/* One piece of sound into the ring: 1, 0 at the end of the file, -1 a card error. */
static int decode_step(void) {
  volatile struct gbv_stats *s = STATS;
  uint32_t t0 = cycles();
  unsigned n = 0;
  if (kind == SONG_GAC) {
    if (!have_block) {
      uint8_t *b;
      unsigned frames;
      int r = sf_gac_next(&b, &frames);
      if (r <= 0) return r;
      gbv_gacblk_begin(&gb, b, sf_gac()->channels, frames, gb.skip);
      have_block = 1;
    }
    if (lr) { int32_t e[2] = {err9, err_r}; n = gbv_gacblk_units_lr(&gb, 16, oa, ob, gain, e); err9 = e[0]; err_r = e[1]; }
    else n = gbv_gacblk_units(&gb, 16, oa, ob, gain, &err9);
    if (!gb.left) { have_block = 0; gb.skip = 0; }
    s->song_frames++;
  } else {
    uint8_t *f;
    unsigned bytes;
    int r = sf_mp3_next(&f, &bytes);
    if (r <= 0) return r;
    if (!dec) return -1;
    unsigned char *in = f;
    int left = (int)bytes;
    int e = MP3Decode(dec, &in, &left, pcm, 0);
    s->song_frames++;
    if (e) { if (discard) discard--; else s->song_errors++; goto done; }
    MP3FrameInfo fi;
    MP3GetLastFrameInfo(dec, &fi);
    discard = 0;
    if (fi.outputSamps <= 0 || fi.nChans != 1 || fi.outputRateDen <= 0) { s->song_errors++; goto done; }
    uint32_t step = (uint32_t)fi.samprate, scale = 32768u * (uint32_t)fi.outputRateDen;
    if (step < 2000 || step > 144000 || (scale & (scale - 1))) { s->song_errors++; goto done; }
    unsigned sh = 1;
    while ((32768u << (sh - 1)) < scale) sh++;
    rs.step = step;
    rs.scale = scale;
    rs.shift = sh;
    rs.gain = gain;
    rs.err = err9;
    n = song_resample(&rs, pcm, (unsigned)fi.outputSamps, oa, ob, OUT_MAX);
    err9 = rs.err;
  }
done:;
  uint32_t c = cycles() - t0;
  s->song_cycles += c;
  if (c > s->song_cycles_max) s->song_cycles_max = c;
  if (n) {
    wr_abs += n;
    audio_push(oa, ob, n, wr_abs);
  }
  return 1;
}

/* Fills the ring up to `target` (or the end); -1 on a card error. Stops
 * early when a key changes (as play.c between reads): one fill can take
 * several refreshes, and a short press would be missed. */
static int fill(unsigned target) {
  while (!eof && audio_queued() < target) {
    int r = decode_step();
    if (r < 0) return -1;
    if (r == 0) {
      /* 5.1: silence behind the last sample, so the sound does not run dry
       * (an underrun) before the loop sees that it has played out */
      eof = 1;
      end_abs = wr_abs;
      unsigned pad = audio_space() < 2048u ? audio_space() & ~3u : 2048u;
      memset(oa, 0, pad);
      memset(ob, 0, pad);
      if (pad) audio_push(oa, ob, pad, wr_abs + pad);
      break;
    }
    if (keys_debounced() != input_held || (keys_seen & ~input_held)) break;
  }
  return 0;
}

/* ---- the screen ---- */
static int sx0, sw;                  /* the layout's left edge and width (sideways: the middle 160 columns) */
static uint32_t shown_s = ~0u, shown_bar = ~0u;

/* BG2: the bitmap turned (sideways unscaled: its middle 160 x 160 shows) */
static void song_view(void) {
  int pa = 256, pb = 0, pc = 0, pd = 256;
  if (angle == ANGLE_UPSIDE_DOWN) { pa = -256; pd = -256; }
  else if (angle == ANGLE_RIGHT) { pa = pd = 0; pb = 256; pc = -256; }
  else if (angle == ANGLE_LEFT) { pa = pd = 0; pb = -256; pc = 256; }
  R16(REG_BG2PA) = (uint16_t)pa;
  R16(REG_BG2PB) = (uint16_t)pb;
  R16(REG_BG2PC) = (uint16_t)pc;
  R16(REG_BG2PD) = (uint16_t)pd;
  R32(REG_BG2X) = (uint32_t)((120 << 8) - (pa * 120 + pb * 80));
  R32(REG_BG2Y) = (uint32_t)((80 << 8) - (pc * 120 + pd * 80));
}

static void line(int y, const char *t, uint16_t c, int big) {
  if (!t || !t[0]) return;
  unsigned whole;
  char cut[208];
  if (big) {
    size_t k = txt_fit(t, (unsigned)sw - 12, &whole);
    if (k > 200) k = 200;
    memcpy(cut, t, k);
    strcpy(cut + k, whole ? "" : "...");
    int w = (int)txt_width(cut);
    txt_draw(sx0 + (sw - w) / 2, y, sx0, sx0 + sw, cut, 0, c);
  } else {
    unsigned k = strlen(t);
    if (k > 120) k = 120;
    memcpy(cut, t, k);
    cut[k] = 0;
    while (k && small_width(cut) > (unsigned)sw - 12) cut[--k] = 0;
    small_draw(sx0 + (sw - (int)small_width(cut)) / 2, y, cut, c);
  }
}

static void draw_time(int force) {
  uint32_t ms = now_ms(), sec = ms / 1000u;
  uint32_t bar = length_ms ? (uint32_t)((uint64_t)(ms < length_ms ? ms : length_ms) * (unsigned)(sw - 24) / length_ms) : 0;
  if (!force && sec == shown_s && bar == shown_bar) return;
  shown_s = sec;
  shown_bar = bar;
  STATS->song_ms = ms;
  int x = sx0 + 12, w = sw - 24, y = 112;
  ui_fill(x, y, w, 5, C_LIGHT);
  ui_fill(x, y, (int)bar, 5, C_BLACK);
  /* only the elapsed time is cleared and redrawn (the length once): no
   * flicker of a half drawn row */
  ui_fill(x, y + 9, w / 2, SMALL_HEIGHT, C_WHITE);
  char t[24];
  fmt_ms_time(t, ms);
  small_draw(x, y + 9, t, C_BLACK);
  if (force && length_ms) {
    fmt_ms_time(t, length_ms);
    small_draw(x + w - (int)small_width(t), y + 9, t, C_GREY);
  }
}

static void draw_screen(void) {
  int side = angle == ANGLE_RIGHT || angle == ANGLE_LEFT;
  sx0 = side ? 40 : 0;
  sw = side ? 160 : 240;
  for (unsigned i = 0; i < 240u * 160u / 2u; i++) ((volatile uint32_t *)VRAM)[i] = 0x7fff7fffu;
  const char *title = meta.title[0] ? meta.title : stitle;
  line(26, title, C_BLACK, 1);
  line(48, meta.artist, C_GREY, 1);
  line(70, meta.album, C_GREY, 0);
  char t[48], *o = t;
  if (kind == SONG_MP3) {
    o = fmt_s(o, "MP3");
    if (meta.bitrate && !meta.vbr) { o = fmt_s(o, " "); o = fmt_u(o, meta.bitrate); o = fmt_s(o, " kbps"); }
  } else {
    o = fmt_s(o, "GAC ");
    o = fmt_u(o, rate);
    o = fmt_s(o, " Hz");
  }
  fmt_s(o, lr ? ", stereo" : ", mono");
  line(88, t, C_GREY, 0);                           /* (the bottom: subtitles) */
  shown_s = shown_bar = ~0u;
  draw_time(1);
}

static void display_on(void) {
  ((volatile uint16_t *)0x05000000u)[0] = C_WHITE;   /* the backdrop (sideways: around the 160 x 160) */
  R16(REG_DISPCNT) = 0x0003u | 0x0400u | 0x1000u | 0x0040u;   /* mode 3, BG2, sprites 1D (the overlay, subtitles) */
  subs_display();
  song_view();
}

static void show_pause(void) {
  char t[48], *o = fmt_s(t, "Pause  ");
  o = fmt_ms_time(o, now_ms());
  if (length_ms) { o = fmt_s(o, " / "); fmt_ms_time(o, length_ms); }
  overlay_show(t, 0);
}

static unsigned turn_dpad(unsigned k) {
  unsigned r = k & KEY_RIGHT, l = k & KEY_LEFT, u = k & KEY_UP, d = k & KEY_DOWN;
  unsigned out = k & ~(unsigned)(KEY_RIGHT | KEY_LEFT | KEY_UP | KEY_DOWN);
  switch (angle) {
  case ANGLE_RIGHT: return out | (d ? KEY_RIGHT : 0) | (u ? KEY_LEFT : 0) | (r ? KEY_UP : 0) | (l ? KEY_DOWN : 0);
  case ANGLE_LEFT: return out | (u ? KEY_RIGHT : 0) | (d ? KEY_LEFT : 0) | (l ? KEY_UP : 0) | (r ? KEY_DOWN : 0);
  case ANGLE_UPSIDE_DOWN: return out | (l ? KEY_RIGHT : 0) | (r ? KEY_LEFT : 0) | (d ? KEY_UP : 0) | (u ? KEY_DOWN : 0);
  default: return k;
  }
}

/* ---- positions ---- */
/* Starts the sound (not paused): filled first. -1 on a card error. */
static int go(void) {
  if (fill(START_FILL) < 0) return -1;
  if (!paused && !ended && audio_queued()) audio_start(reload);
  return 0;
}

/* To ms (the sound stopped; started again by go()). -1 on a card error. */
static int jump(uint32_t ms) {
  volatile struct gbv_stats *s = STATS;
  if (length_ms && ms >= length_ms) ms = length_ms > 1000 ? length_ms - 1000 : 0;
  s->song_seek_ms = ms;
  audio_stop();
  err9 = err_r = 0;
  eof = ended = 0;
  if (kind == SONG_GAC) {
    uint32_t target = abs_of(ms), f0;
    if (target >= sf_gac()->total) target = sf_gac()->total - 1;
    if (sf_gac_seek(target, &f0) < 0) return -1;
    have_block = 0;
    gb.skip = target - f0;
    wr_abs = target;
  } else {
    int32_t t = ms ? sf_mp3_seek(ms, length_ms) : 0;
    if (ms && t < 0) return -1;
    if (!ms) {                                       /* from the start: the file again */
      int r = sf_open(spath, SONG_MP3, fbuf);
      if (r < 0) return -1;
    }
    decoder_start();
    discard = ms ? 3 : 0;
    wr_abs = abs_of(ms);
  }
  audio_reset(wr_abs);
  view_ms = ms;
  return 0;
}

static int seek(int dir) {
  uint32_t cur = now_ms(), d = seek_step_s * 1000u;
  uint32_t to = dir > 0 ? cur + d : (cur > d ? cur - d : 0);
  if (dir > 0 && length_ms && to >= length_ms) to = length_ms > 1000 ? length_ms - 1000 : 0;
  if (jump(to) < 0) return -1;
  subs_jump(to, 1);
  char t[40], *o = fmt_s(t, dir > 0 ? "+" : "-");
  uint32_t st = seek_step_s;
  if (st >= 60) { o = fmt_u(o, st / 60); fmt_s(o, " min"); } else { o = fmt_u(o, st); fmt_s(o, " s"); }
  overlay_show(t, 45);
  STATS->seeks++;
  draw_time(0);
  return 0;
}

static int song_bookmark(void) {
  if (!srec) return -1;
  uint32_t ms = now_ms();
  srec->frame = ms;
  srec->ms = ms;
  int r = save_write();
  volatile struct gbv_stats *s = STATS;
  if (r) { s->saves_failed++; return r; }
  s->saves_ok++;
  s->bookmark_saves++;
  settings_dirty = 0;
  return 0;
}

/* ---- the menu, the lock ---- */
static int open_menu(void) {
  volatile struct gbv_stats *s = STATS;
  if (!paused && !ended) { view_ms = now_ms(); audio_stop(); }
  seek_dir = 0;
  overlay_hide();
  uint32_t st0 = s->state;
  s->state = ST_MENU;
  s->menu_opens++;
  unsigned old_step = seek_step_s;
  int r = playback_menu(stitle, srec);
  if (seek_step_s != old_step) settings_dirty = 1;
  s->screen = SCR_PLAYBACK;
  if (r == MENU_LIST_SAVE) { song_bookmark(); return ACT_QUIT; }
  if (r == MENU_LIST_NOSAVE) return ACT_QUIT;
  angle = play_angle_now();
  if (play_ring_lost) {                              /* (the menu used the ring: from the card again) */
    play_ring_lost = 0;
    scratch_setup();
    if (sf_open(spath, kind, fbuf) < 0 || jump(view_ms) < 0) return -1;
  }
  draw_screen();
  display_on();
  subs_redraw(view_ms);
  if (subs_enabled() && subs_status() != SUBS_OK) {
    static const char *const why[4] = {"No subtitle file", "", "No subtitles in the file", "Cannot read the subtitles"};
    overlay_show(why[subs_status()], 120);
  }
  input_reset();
  s->state = st0;
  if (!paused && !ended) { if (go() < 0) return -1; s->state = ST_PLAYING; }
  if (paused) show_pause();
  if (ended) overlay_show("End", 0);
  return ACT_NONE;
}

static void lock(void) {
  volatile struct gbv_stats *s = STATS;
  locked = save.set.lock_screen == LOCK_SCREEN_ON ? LOCK_ON : LOCK_OFF;
  s->locked = (uint32_t)locked;
  s->lock_vbl = vblank_count;
  if (paused || ended) {                             /* nothing plays: sleep */
    overlay_hide();
    ui_sleep();
    locked = 0;
    s->locked = 0;
    s->unlocks++;
    s->unlock_vbl = vblank_count;
    draw_screen();
    display_on();
    subs_redraw(now_ms());
    if (paused) show_pause();
    if (ended) overlay_show("End", 0);
    return;
  }
  if (seek_dir) { seek_dir = 0; go(); s->state = ST_PLAYING; }
  if (locked == LOCK_OFF) {
    overlay_hide();
    R16(REG_DISPCNT) = (uint16_t)(R16(REG_DISPCNT) & ~0x0400u);   /* BG2 off: the black backdrop */
    ((volatile uint16_t *)0x05000000u)[0] = 0;
    subs_visible(0);
    screen_off = 1;
    s->screen_off = 1;
  } else {
    overlay_show("Locked", 90);
  }
}

static void unlock(void) {
  volatile struct gbv_stats *s = STATS;
  locked = 0;
  s->locked = 0;
  s->unlocks++;
  s->unlock_vbl = vblank_count;
  input_guard();
  if (screen_off) {
    screen_off = 0;
    s->screen_off = 0;
    display_on();
    draw_time(1);
    subs_visible(1);
    subs_jump(now_ms(), 1);
  }
  overlay_show("Unlocked", 60);
}

static int handle_keys(void) {
  volatile struct gbv_stats *s = STATS;
  unsigned p = turn_dpad(input_frame()), k = turn_dpad(input_held);
  if (locked) {
    /* 5.5: START held 1 s unlocks in day mode, SELECT held in night mode (the screen drawn again when it changed) */
    unsigned was = ui_night;
    if (input_held_for(KEY_START) >= 60) { ui_set_night(0); unlock(); }
    else if (input_held_for(KEY_SELECT) >= 60) { ui_set_night(1); unlock(); }
    if (!locked && was != ui_night) { draw_screen(); subs_redraw(now_ms()); if (paused) show_pause(); }
    return ACT_NONE;
  }
  if ((k & (KEY_L | KEY_R)) == (KEY_L | KEY_R) && (p & (KEY_L | KEY_R))) { lock(); return ACT_NONE; }
  if (p & KEY_SELECT) { s->menu_key_vbl = vblank_count; return open_menu(); }
  if (p & KEY_START) overlay_show(song_bookmark() ? "Saving failed" : "Bookmark saved", 60);
  if (ended && (p & KEY_A)) return ACT_QUIT;
  if ((p & (KEY_UP | KEY_DOWN)) && save.set.boost_on) {
    int l = (int)boost_level + ((p & KEY_UP) ? 1 : -1);
    if (l >= 0 && l < BOOST_LEVELS) {
      boost_level = (unsigned)l;
      save.set.boost_level = (uint8_t)l;
      settings_dirty = 1;
      gain = boost_gains[l];
      s->boost = boost_level;
      s->gain = (uint32_t)gain;
      s->boost_changes++;
      s->boost_vbl = vblank_count;
    }
    static const char *const lv[BOOST_LEVELS] = {"Volume Boost off", "Volume Boost +3 dB", "Volume Boost +6 dB", "Volume Boost +9 dB"};
    overlay_show(lv[boost_level], 60);
  }
  if ((p & KEY_A) && !ended) {
    paused = !paused;
    if (paused) {
      view_ms = ms_of(audio_abs_rd());
      audio_stop();
      s->pauses++;
      s->state = ST_PAUSED;
      show_pause();
    } else {
      overlay_hide();
      if (go() < 0) return -1;
      s->state = ST_PLAYING;
    }
  }
  if (p & (KEY_LEFT | KEY_RIGHT)) {
    if (!seek_dir && !paused && !ended) view_ms = now_ms();
    seek_dir = (p & KEY_RIGHT) ? 1 : -1;
    if (seek(seek_dir) < 0) return -1;
    repeat_at = vblank_count + REPEAT_FIRST;
    s->state = paused ? ST_PAUSED : ST_SEEKING;
  } else if (seek_dir) {
    unsigned held = seek_dir > 0 ? KEY_RIGHT : KEY_LEFT;
    if (!(k & held)) {
      seek_dir = 0;                                  /* let go: the sound goes on */
      if (!paused) { if (go() < 0) return -1; s->state = ST_PLAYING; }
      if (paused) show_pause();
    } else if ((int32_t)(vblank_count - repeat_at) >= 0) {
      if (seek(seek_dir) < 0) return -1;
      repeat_at = vblank_count + REPEAT_NEXT;
    }
  }
  return ACT_NONE;
}

int song_play(const char *path, const char *title, struct video_rec *rec, uint32_t start_ms) {
  volatile struct gbv_stats *s = STATS;
  int result = PLAY_OK;
  kind = sf_kind_of(path);
  if (!kind) return PLAY_BAD_FILE;
  srec = rec;
  stitle = title;
  spath = path;
  song_playing = 1;
  /* the metadata (gbamp3's reader: ID3 / GAC; the title from the name when there is none) */
  memset(&meta, 0, sizeof meta);
  {
    FIL *mf = sf_spare_fil();
    meta_scratch = ring;                           /* (free until the subtitles' index) */
    const char *b = strrchr(path, '/');
    if (f_open(mf, path, FA_READ) == FR_OK) { meta_read(mf, b ? b + 1 : path, &meta); f_close(mf); }
    if (meta.title_from_name) meta.title[0] = 0;   /* (shown as the list shows it) */
  }
  /* the subtitles first: their index is built in the stream ring */
  static struct gbv_header fake;   /* (subs keeps a pointer to it) */
  memset(&fake, 0, sizeof fake);
  fake.width = 240;
  fake.height = fake.picture_height = 160;
  subs_rom = 1;
  subs_open(path, rec, &fake);
  scratch_setup();
  int r = sf_open(path, kind, fbuf);
  if (r < 0) {
    sf_close();
    subs_close();
    subs_rom = 0;
    song_playing = 0;
    huffTablePtr = huffTable;
    if (r == -4) { strcpy((char *)GBV_STATS_TEXT, "It is an old GAC file: convert it again with gbamp3."); return PLAY_REFUSED; }
    return r == -1 ? PLAY_CANNOT_OPEN : PLAY_BAD_FILE;
  }
  if (kind == SONG_GAC) {
    rate = sf_gac()->rate;
    reload = rate == 44151 ? 380 : 512;
    length_ms = (uint32_t)((uint64_t)sf_gac()->total * 1000u / rate);
  } else {
    rate = 32768;
    reload = 512;
    length_ms = meta.duration_ms;
    iwov_use(IWOV_MP3);
  }
  R16(0x04000088) = (uint16_t)(rate > 32768 ? 0x4200 : 0x0200);
  lr = kind == SONG_GAC && sf_gac()->channels == 2;   /* 5.1: a stereo GAC song plays in stereo */
  audio_set_stereo(lr);
  s->out_stereo = lr;

  s->song_kind = kind;
  s->song_rate = rate;
  s->song_total_ms = length_ms;
  s->song_frames = s->song_errors = s->song_cycles = s->song_cycles_max = 0;
  s->state = ST_PLAYING;
  s->screen = SCR_PLAYBACK;
  s->underruns = s->underrun_samples = 0;
  for (unsigned i = 0; i < 63; i++) s->file[i] = path[i];
  play_settings();
  gain = boost_gains[boost_level];
  s->boost = boost_level;
  s->gain = (uint32_t)gain;
  paused = ended = eof = seek_dir = locked = screen_off = settings_dirty = 0;
  s->locked = s->screen_off = 0;
  play_angle(rec ? rec_angle(rec) : 0);
  angle = play_angle_now();
  overlay_init();
  draw_screen();
  display_on();
  input_reset();
  if (start_ms && length_ms && start_ms >= length_ms) start_ms = 0;
  if (jump(start_ms) < 0 || go() < 0) { result = PLAY_CARD_ERROR; goto out; }
  subs_jump(start_ms, 1);
  if (subs_enabled() && subs_cut()) overlay_show("Subtitles: only the first 3200 lines", 120);
  s->start_vbl = vblank_count;

  for (;;) {
    int a = handle_keys();
    if (a == ACT_QUIT) break;
    if (a < 0) { result = PLAY_CARD_ERROR; break; }
    if (locked && ended) {                           /* the end while locked: sleep */
      overlay_hide();
      ui_sleep();
      unlock();
      draw_screen();
      display_on();
      overlay_show("End", 0);
    }
    overlay_tick();
    if (!screen_off) draw_time(0);
    if (subs_live()) subs_time(now_ms());
    if (!paused && !seek_dir && !ended) {
      if (fill(FILL_TARGET) < 0) { result = PLAY_CARD_ERROR; break; }
      if (!audio_running() && audio_queued()) audio_start(reload);
      if (eof && (audio_queued() < 16 || (audio_running() && (int32_t)(audio_abs_rd() - end_abs) >= 0))) {   /* played out: the end */
        view_ms = length_ms ? length_ms : ms_of(wr_abs);
        audio_stop();
        ended = 1;
        s->state = ST_ENDED;
        s->ended_vbl = vblank_count;
        draw_time(1);
        overlay_show("End", 0);
        input_frame();
        continue;
      }
    }
    if (subs_work(CYCLES_PER_REFRESH / 2)) continue;
    /* 5.5: sound filled (or paused): the cart RAM read-ahead, 2 KB into pcm (free between decode steps) */
    if (!ended && !seek_dir && !locked && (paused || audio_queued() >= FILL_TARGET - 1024u)) sf_readahead(pcm, 2048);
    halt();
  }
out:
  audio_stop();
  overlay_hide();
  subs_close();
  subs_rom = 0;
  sf_close();
  huffTablePtr = huffTable;
  R16(0x04000088) = 0x0200;
  iwov_use(IWOV_VIDEO);
  if (settings_dirty) {
    if (save_write()) s->saves_failed++;
    else { s->saves_ok++; s->settings_saves++; }
  }
  srec = 0;
  play_ring_lost = 0;
  locked = screen_off = 0;
  s->locked = s->screen_off = 0;
  song_playing = 0;
  audio_set_stereo(0);                              /* (videos: mono) */
  ui_begin();
  if (result == PLAY_OK) s->state = ST_PICKER;
  return result;
}
