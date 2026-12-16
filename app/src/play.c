/* halimj, 2026. GPL-3.0-or-later.
 * The playback core: plays one .gbvideo file streamed from the card.
 *
 * - Picture n is due at VBlank vbl0 + (n - n0) x 59.7275 / fps; the sound is
 *   locked to the same clock (its rate is a whole number of timer cycles),
 *   so picture and sound stay together. After every start, seek or pause
 *   the schedule is set again (n0, vbl0) and the sound is started with the
 *   picture, at that picture's sound position (audio_align).
 * - Sound first: before each picture the sound ring is checked; when it runs
 *   low (the picture lags), the card is read for the sound before anything
 *   else. A picture more than half a second late is dropped to the next
 *   I-frame whose sound is already in the ring ("catch-up").
 * - Frame rate Full / Half / Auto: skippable frames are always decoded /
 *   never decoded / skipped when they are already due.
 * - A: pause / play. Left / Right: seek by the seek step to the nearest
 *   keyframe (holding repeats; the keyframe's picture is shown at once,
 *   playback goes on when the key is let go). Up / Down: Volume Boost
 *   (gbamp3's +3 / +6 / +9 dB levels), at most about two pictures late: the
 *   sound ring is written again from the packets still in the stream ring.
 * - START saves a bookmark (the picture on screen). SELECT pauses and opens
 *   the menu (app.c): Continue, Back to list with or without saving, Angle,
 *   Seeking. B does nothing.
 * - L+R locks: keys do nothing until START is held 1 s. Lock "screen off":
 *   the screen goes black and only the sound plays (no picture is decoded,
 *   the packets are passed on time, so the card and the CPU do little); on
 *   unlock the picture comes back at the next I-frame. Lock "screen on":
 *   playback goes on as it was. Locked while paused or at the end: the GBA
 *   sleeps (BIOS Stop, ui_sleep) until START is held 1 s.
 * - Angle (per video): BG2's affine matrix turns the picture (sideways it is
 *   scaled to fit), the overlay turns with it.
 * - At the end the last picture stays (state ENDED); A goes back to the
 *   file list.
 * - Keyframes come from the index on the card (one sector cached), so the
 *   index costs no RAM however long the video is; FatFs fast seek (a cluster
 *   link map, as gbamp3) makes the jumps quick on fragmented files. */
#include <string.h>
#include "play.h"
#include "audio.h"
#include "gbv_decoder.h"
#include "gbv_format.h"
#include "boost.h"
#include "hw.h"
#include "input.h"
#include "overlay.h"
#include "save.h"
#include "ui.h"
#include "stats.h"
#include "stream.h"
#include "subs.h"
#include "text.h"

#define MARGIN 12000u             /* cycles kept free before the VBlank when reading ahead (6000 let a read run 3.5 ms into it) */
#define CATCHUP_VBL 30u           /* a picture this late (0.5 s) drops to the next I-frame */
#define REPEAT_FIRST 30u          /* seek key held: first repeat after 0.5 s */
#define REPEAT_NEXT 15u           /* then every 0.25 s */
/* Test builds only (tests/test_player.py shows each feature's test fails
 * without it): GBV_NO_SOUND_FIRST, GBV_NO_CATCHUP, GBV_NO_BOOST_REWIND,
 * GBV_NO_AV_ALIGN. */

unsigned frame_mode = FRAME_AUTO;
unsigned boost_level;
unsigned seek_step_s = 10;
unsigned screen_mode;              /* the video's SCREEN_* (subs.c: subtitles over the picture unless Original) */
unsigned picture_pos;              /* 5.4: PICTURE_* of the video */
static struct video_rec *vrec;    /* the video's record (bookmark, angle) */
static const char *vtitle;
static unsigned angle;
static int locked;                /* 0, LOCK_ON (screen on), LOCK_OFF (screen off: sound only) */
enum { LOCK_ON = 1, LOCK_OFF = 2 };
static int screen_off, resync;    /* screen off; the picture comes back at the next I-frame */
static int settings_dirty;
int play_ring_lost;

static FIL fil;
static DWORD linkmap[128];
static struct gbv_header hdr;
static uint8_t isec[512] __attribute__((aligned(4)));
static uint32_t isec_no;
/* Mode 4, two screen buffers: the decoder writes the hidden one (which must
 * first hold the picture on screen: back_stale, the 16-line zones where it
 * differs, is copied over before each frame) and reads the shown one for
 * motion compensation; at the picture's VBlank the buffers swap and the
 * I-frame's palette is loaded. No copy to the screen (mode 3 took 9 ms a
 * picture), no tearing. */
#define VRAM8 ((uint8_t *)0x06000000u)
#define BG_PAL ((volatile uint16_t *)0x05000000u)
#define PAL_LAST_LINE 224u          /* a new palette starts no later than this VBlank line (the copy: under one line) */
#define DISP_MODE4 (0x0004u | 0x0400u | 0x1000u | 0x0040u)   /* mode 4, BG2, sprites (1D: the overlay and the subtitles) */
static uint8_t *page[2];           /* the picture (from its top line) in each buffer */
static unsigned front;             /* the buffer on screen */
static uint32_t back_stale;
static uint16_t pal_shown[256] __attribute__((aligned(4)));   /* the palette on screen (loaded again after a menu); aligned: DMA in words */
static uint32_t est16, est4, est_snd, est_pf;   /* worst recent cost (cycles): a 16- / 4-sector read, one packet's sound */
static uint32_t q16;              /* VBlanks per frame, Q16 */
static uint32_t boost_keep;       /* sound kept ahead when Volume Boost writes the ring again */
static uint32_t low_sound;        /* sound ring level below which the card is read for the sound first */

/* playback position */
static uint32_t next;             /* frame of the packet at st.dpos */
static uint32_t dabs;             /* its sound position */
static uint32_t n0, vbl0;         /* schedule */
static int rebase, audio_pending, paused, ended, seek_dir, have_pending;
static uint32_t pend_frame, pend_abs, pend_dirty, pend_skippable;
static int half_cadence;           /* 2.5 refreshes a picture (24 fps): 3 for even pictures, 2 for odd ones */
static uint32_t shown_frame, shown_vbl, repeat_at;
extern void copy_frame(void *dst, const void *src, unsigned bytes);
extern char __iwram_start[], __iwram_bss_end[], __bss_end[];

static uint32_t due(uint32_t n) { return vbl0 + (uint32_t)(((uint64_t)(n - n0) * q16) >> 16); }

/* Cycles until vblank_count reaches d (0 when it has). */
static uint32_t time_until(uint32_t d) {
  uint32_t v = vblank_count;
  unsigned line = R16(REG_VCOUNT);
  int32_t refreshes = (int32_t)(d - v) - 1;
  if (refreshes < 0) return 0;
  unsigned lines = line < 160 ? 160 - line : 228 - line + 160;
  if (vblank_count != v) return 0;
  return (uint32_t)refreshes * CYCLES_PER_REFRESH + (lines - 1) * CYCLES_PER_LINE;
}

static unsigned timed_read(unsigned k) {
  uint32_t t = cycles();
  unsigned got = stream_read(k);
  uint32_t c = cycles() - t;
  /* worst recent cost, decaying slowly (1/64 per read) */
  if (stream_from_cram) return got;   /* 5.5: not a card read: no cost estimate */
  if (got == 16) est16 = c > est16 ? c : est16 - (est16 >> 6);
  else if (got == 4) est4 = c > est4 ? c : est4 - (est4 >> 6);
  return got;
}

/* Sound first: while the sound ring is low and the demuxer waits for card
 * data, read for it (before decoding the next picture). */
static void feed_sound(void) {
#ifdef GBV_NO_SOUND_FIRST
  return;
#endif
  if (!hdr.audio_format) return;
  while (audio_queued() < low_sound) {
    int r = demux();
    if (r == DEMUX_MORE) continue;
    if (r != DEMUX_NEED_DATA) break;           /* not waiting for data */
    if (stream_eof() || stream_free() < 512) break;
    STATS->audio_first_reads++;
    if (!timed_read(16)) break;
  }
}

/* Makes sure stream bytes [pos, pos + len) are in the ring. 0 on error. */
static int need(uint32_t pos, unsigned len) {
  while (!stream_has(pos, len)) {
    STATS->stall_reads++;
    if (!timed_read(16)) {
      demux();                                 /* frees nothing, but the ring may be full of sound-ahead */
      if (!timed_read(16)) return 0;
    }
  }
  return 1;
}

/* ---- keyframe index (on the card) ---- */
static int key_get(uint32_t i, struct gbv_key *k) {
  uint64_t off = (uint64_t)hdr.index_offset + (uint64_t)i * GBV_INDEX_ENTRY;
  uint32_t s = (uint32_t)(off / 512u);
  if (s != isec_no) {
    UINT got = 0;
    int ok = f_lseek(&fil, (FSIZE_t)s * 512u) == FR_OK && f_read(&fil, isec, 512, &got) == FR_OK && got == 512;
    /* the stream reads on from where it was */
    if (f_lseek(&fil, (FSIZE_t)st.fpos) != FR_OK) st.error = 96;
    if (!ok) return 0;
    isec_no = s;
  }
  gbv_parse_key(isec + (off & 511u), k);
  return 1;
}

/* The last keyframe at or before frame (binary search). */
static uint32_t key_find(uint32_t frame) {
  uint32_t lo = 0, hi = hdr.index_count - 1;
  struct gbv_key k;
  while (lo < hi) {
    uint32_t mid = (lo + hi + 1) / 2;
    if (!key_get(mid, &k)) return lo;
    if (k.frame <= frame) lo = mid; else hi = mid - 1;
  }
  return lo;
}

static void show_text(const char *s, uint32_t vbl) { overlay_show(s, vbl); }

/* "Pause  0:12:34 / 1:58:20": the time of the picture on screen and the video's length. */
static void show_pause(void) {
  char t[48], *o = fmt_s(t, "Pause  ");
  o = fmt_time(o, (uint32_t)((uint64_t)shown_frame * hdr.fps_den / hdr.fps_num));
  o = fmt_s(o, " / ");
  fmt_time(o, (uint32_t)((uint64_t)hdr.frames * hdr.fps_den / hdr.fps_num));
  show_text(t, 0);
}

/* The D-pad as the picture is seen: turned with the angle (the picture's
 * right, left, up and down), so Right seeks forward and Up raises the volume
 * whichever way the GBA is held. */
static unsigned turn_dpad(unsigned k) {
#ifdef GBV_NO_TURN_DPAD
  return k;                                     /* test build: the keys as they are */
#endif
  unsigned r = k & KEY_RIGHT, l = k & KEY_LEFT, u = k & KEY_UP, d = k & KEY_DOWN;
  unsigned out = k & ~(unsigned)(KEY_RIGHT | KEY_LEFT | KEY_UP | KEY_DOWN);
  switch (angle) {
  case ANGLE_RIGHT:          /* the picture's top is at the screen's right */
    return out | (d ? KEY_RIGHT : 0) | (u ? KEY_LEFT : 0) | (r ? KEY_UP : 0) | (l ? KEY_DOWN : 0);
  case ANGLE_LEFT:           /* its top at the screen's left */
    return out | (u ? KEY_RIGHT : 0) | (d ? KEY_LEFT : 0) | (l ? KEY_UP : 0) | (r ? KEY_DOWN : 0);
  case ANGLE_UPSIDE_DOWN:
    return out | (l ? KEY_RIGHT : 0) | (r ? KEY_LEFT : 0) | (d ? KEY_UP : 0) | (u ? KEY_DOWN : 0);
  default:
    return k;
  }
}

static uint32_t ms_q24;            /* ms per frame, Q24 (no division per call: these run in the player's tight loop) */
#define REFRESH_MS_Q24 280896000u     /* ms per refresh, Q24: 280896 / 2^24 s = 16.7427 ms */
static uint32_t frame_ms(uint32_t n) { return (uint32_t)(((uint64_t)n * ms_q24) >> 24); }

/* The video time now (ms), for the subtitles: the schedule's while playing
 * (the clock the sound follows, a refresh at a time), else the picture's. */
static uint32_t video_ms(void) {
  if (paused || ended || seek_dir || rebase || audio_pending) return frame_ms(shown_frame);
  int32_t dv = (int32_t)(vblank_count - vbl0);
  if (dv < 0) return frame_ms(shown_frame);
  return frame_ms(n0) + (uint32_t)(((uint64_t)(uint32_t)dv * REFRESH_MS_Q24) >> 24);
}
/* (nothing at all while there are no subtitles to draw) */
static inline void subs_now(void) { if (subs_live()) subs_time(video_ms()); }

void play_settings(void) {
  frame_mode = save.set.frame_mode;
  boost_level = save.set.boost_on ? save.set.boost_level : 0;
  seek_step_s = seek_steps[save.set.seek_step];
  screen_mode = vrec ? rec_screen(vrec) : SCREEN_ORIGINAL;
  picture_pos = vrec ? rec_picture(vrec) : PICTURE_MIDDLE;
  STATS->picture_pos = picture_pos;
  STATS->seek_step = seek_step_s;
  STATS->boost_on = save.set.boost_on;
  STATS->lock_screen = save.set.lock_screen;
}

/* BG2's affine matrix (no CPU cost): texture = M (screen - centre) + centre.
 * Screen modes (3.0, a picture of fewer than 160 lines): Zoom fills the
 * screen's height with the picture lines, true to shape, the sides cut off;
 * Stretch fills the height, the width unchanged (taller); Fill fills the
 * height stretching at most 1.25 times and cuts the rest at the sides.
 * Sideways (90 degrees) the picture's 240 columns fit the screen's 160 lines
 * (scale 1.5), whatever the mode. */
/* 5.4: Top / Bottom moves a picture with black bars to the top or bottom of
 * the screen as it is seen (one register: no cost). Upright only Original
 * has bars, (160 - lines) / 2 on each side; sideways every mode, the page's
 * 160 lines shown 1.5 times smaller across 240, 120 - lines / 3 pixels on
 * each side: 180 - lines / 2 texture lines. */
int picture_shift(unsigned lines, unsigned mode, unsigned a) {
  if (picture_pos == PICTURE_MIDDLE || !lines || lines >= 160) return 0;
  int sideways = a == ANGLE_RIGHT || a == ANGLE_LEFT;
  if (!sideways && mode != SCREEN_ORIGINAL) return 0;
  int d = sideways ? 180 - (int)lines / 2 : (160 - (int)lines) / 2;
  return picture_pos == PICTURE_TOP ? d : -d;
}

void play_view(unsigned lines, unsigned mode, unsigned a) {
  int sh = picture_shift(lines, mode, a);
  int k = 256;
  if (mode != SCREEN_ORIGINAL && lines && lines < 160) k = (int)((lines * 256u + 80u) / 160u);
  int kx = mode == SCREEN_ZOOM ? k : mode == SCREEN_STRETCH ? 256 : mode == SCREEN_FILL ? (k * 5 + 2) / 4 : k;
  if (kx > 256) kx = 256;   /* (Fill of a picture taller than 128 lines: stretched only) */
  int pa = kx, pb = 0, pc = 0, pd = k;
  if (a == ANGLE_UPSIDE_DOWN) { pa = -kx; pd = -k; }
  else if (a == ANGLE_RIGHT) { pa = pd = 0; pb = 384; pc = -384; }
  else if (a == ANGLE_LEFT) { pa = pd = 0; pb = -384; pc = 384; }
  /* (written only when they change: a write during the refresh restarts
   * the picture from the reference point for the lines still to come) */
  static int cur[5] = {-1, -1, -1, -1, -1};
  if (cur[0] == pa && cur[1] == pb && cur[2] == pc && cur[3] == pd && cur[4] == sh) return;
  cur[0] = pa; cur[1] = pb; cur[2] = pc; cur[3] = pd; cur[4] = sh;
  STATS->picture_shift = (uint32_t)sh;
  R16(REG_BG2PA) = (uint16_t)pa;
  R16(REG_BG2PB) = (uint16_t)pb;
  R16(REG_BG2PC) = (uint16_t)pc;
  R16(REG_BG2PD) = (uint16_t)pd;
  R32(REG_BG2X) = (uint32_t)((120 << 8) - (pa * 120 + pb * 80));
  R32(REG_BG2Y) = (uint32_t)((80 << 8) - (pc * 120 + pd * 80) + (sh << 8));
}

unsigned play_angle_now(void) { return angle; }

void play_angle(unsigned a) {
  angle = a & 3;
  STATS->angle = angle;
  overlay_angle(angle);
}

/* ---- showing a picture ---- */
/* The hidden buffer brought up to the shown one where it differs (VRAM to
 * VRAM: a whole picture is about 2 ms; any time, it is not on screen). */
static void sync_back(void) {
  uint32_t dirty = back_stale;
  back_stale = 0;
  uint8_t *to = page[front ^ 1];
  const uint8_t *from = page[front];
  for (unsigned z = 0, rows = hdr.height; z * 16 < rows; z++) {
    if (!(dirty >> z & 1)) continue;
    unsigned z1 = z + 1;
    while (z1 * 16 < rows && (dirty >> z1 & 1)) z1++;
    unsigned y1 = z1 * 16 < rows ? z1 * 16 : rows;
    copy_frame(to + z * 16 * 240, from + z * 16 * 240, (y1 - z * 16) * 240);
    z = z1;
  }
}

/* The palette into the BG palette by DMA3 (128 words: under one scanline;
 * the loop took about 2), the new one remembered for after a menu. */
static void dma_palette(const uint16_t *from) {
  *(volatile uint32_t *)0x040000D4 = (uint32_t)from;
  *(volatile uint32_t *)0x040000D8 = 0x05000000u;
  *(volatile uint32_t *)0x040000DC = 128u | 0x84000000u;   /* 32-bit units, enable */
}
static void load_palette(void) {
  if (gbv_palette_new) {
    dma_palette(gbv_palette);
    for (unsigned i = 0; i < 256; i++) pal_shown[i] = gbv_palette[i];
    gbv_palette_new = 0;
    return;
  }
  dma_palette(pal_shown);
}

/* The hidden buffer on screen (call it in the VBlank). */
static void flip(void) {
  unsigned line = R16(REG_VCOUNT);
  front ^= 1;
  R16(REG_DISPCNT) = (uint16_t)((R16(REG_DISPCNT) & ~0x0010u) | (front << 4));
  STATS->flips++;
  if (line > STATS->flip_line_max) STATS->flip_line_max = line;
  if (gbv_palette_new) {
    load_palette();
    STATS->pal_loads++;
    unsigned end = R16(REG_VCOUNT);
    if (end < 160 || line < 160) STATS->pal_spills++;
  }
}

static void clear_pages(void) {
  for (unsigned i = 0; i < 0x14000u / 4; i++) ((uint32_t *)VRAM8)[i] = 0;   /* both buffers: index 0, black */
}

static void wait_vblank(void) {
  uint32_t v = vblank_count;
  while (vblank_count == v) halt();
}

/* ---- starting at a keyframe ---- */
static int restart(uint32_t key_index, struct gbv_key *k) {
  if (!key_get(key_index, k)) return 0;
  audio_stop();
  if (!stream_seek(k)) return 0;
  audio_reset(k->audio_sample);
  next = k->frame;
  dabs = k->audio_sample;
  have_pending = 0;
  rebase = audio_pending = 1;
  STATS->key_offset_lo = (uint32_t)k->offset;
  STATS->key_offset_hi = (uint32_t)(k->offset >> 32);
  return 1;
}

/* Reads ahead before the sound starts (after a start or a seek). */
static void prefill(void) {
  while (!stream_eof() && stream_free() >= 8192 && !st.error &&
         (stream_ahead() < 48u * 1024u || (hdr.audio_format && audio_queued() < 2 * low_sound))) {
    if (!timed_read(16)) break;
    demux_n(64);
  }
  demux_n(64);
}

/* The packet at st.dpos (padding skipped): 0 at the end of the data or on a card error. */
static int packet_at_dpos(struct gbv_packet *k) {
  for (;;) {
    if (!need(st.dpos, GBV_PKT_HEADER)) return 0;
    const uint8_t *p = stream_view(st.dpos, GBV_PKT_HEADER);
    if (p[0] != GBV_PKT_PAD) {
      gbv_parse_packet(p, &hdr, k);
      if ((k->kind != GBV_PKT_I && k->kind != GBV_PKT_P) || k->total > GBV_MAX_PACKET) return 0;
      return need(st.dpos, k->total);
    }
    st.dpos = (st.dpos + 512u) & ~511u;
  }
}

/* Consumes the packet at dpos without decoding it (its sound plays). */
static void pass_packet(const struct gbv_packet *k) {
  if ((int32_t)(st.mpos - st.dpos) <= 0) demux_drop(st.dpos, next, k->total);
  st.dpos += k->total;
  dabs += k->audio_samples;
  next++;
}

static int decode_packet(const struct gbv_packet *k0) {
  struct gbv_packet k;
  gbv_parse_packet(stream_view(st.dpos, k0->total), &hdr, &k);
  if ((int32_t)(st.mpos - st.dpos) <= 0) demux_drop(st.dpos, next, k.total);   /* sound ring full */
  uint32_t t = cycles();
  sync_back();
  gbv_dec_frame(k.video, page[front ^ 1], page[front]);
  t = cycles() - t;
  if (t > STATS->decode_max) STATS->decode_max = t;
  pend_dirty = gbv_dirty;
  back_stale = gbv_dirty;                        /* (the hidden buffer now differs there, shown or not) */
  pend_skippable = k.flags & GBV_PKT_SKIPPABLE;
  pend_frame = next;
  pend_abs = dabs;
  have_pending = 1;
  st.dpos += k.total;
  dabs += k.audio_samples;
  next++;
  STATS->frames_decoded++;
  return 1;
}

/* Shows the pending picture now (we are at its VBlank). */
static uint32_t menu_closed_vbl;   /* (tests: the first picture after the menu) */
static void show_pending(int on_time) {
  volatile struct gbv_stats *s = STATS;
  if (menu_closed_vbl) { s->menu_pad[0] = vblank_count - menu_closed_vbl; menu_closed_vbl = 0; }
  if (audio_pending && hdr.audio_format) {
#ifndef GBV_NO_AV_ALIGN
    audio_align(pend_abs);
#endif
    int32_t av = (int32_t)(audio_abs_rd() - pend_abs);
    unsigned i = s->seeks ? (s->seeks - 1) % 16 : 0;
    if (s->seeks && s->seek[i].resume_frame == ~0u) {
      s->seek[i].resume_frame = pend_frame;
      s->seek[i].resume_abs = pend_abs;
      s->seek[i].resume_av = av;
    }
    s->restarts++;
    if ((av < 0 ? -av : av) > s->restart_av_max) s->restart_av_max = av < 0 ? -av : av;
    audio_start(hdr.audio_reload);
    s->av_min = 0x7FFFFFFF;
    s->av_max = -0x7FFFFFFF;
  } else if (on_time && audio_running()) {
    int32_t av = (int32_t)(audio_abs_rd() - pend_abs);
    s->av_offset = av;
    if (av > s->av_max) s->av_max = av;
    if (av < s->av_min) s->av_min = av;
  }
  audio_pending = 0;
  shown_frame = pend_frame;
  /* a late picture waits for the next VBlank (the buffers swap only there: no tearing);
   * with a new palette also when the VBlank is nearly over, so that the palette is
   * never still being written while the first lines are drawn */
  unsigned line = R16(REG_VCOUNT);
  if (line < 160 || (gbv_palette_new && line >= PAL_LAST_LINE)) { uint32_t v = vblank_count; while (vblank_count == v) halt(); }
  flip();
  subs_now();
  have_pending = 0;
  shown_vbl = vblank_count;
  s->shown_frame = pend_frame;
  s->shown_abs = pend_abs;
  s->shown_vbl = shown_vbl;
  s->played_frames++;
}

/* ---- seeking ---- */
static void seek(int dir) {
  volatile struct gbv_stats *s = STATS;
  uint32_t step = (uint32_t)(((uint64_t)seek_step_s * hdr.fps_num + hdr.fps_den / 2) / hdr.fps_den);
  uint32_t cur = shown_frame;
  uint32_t target = dir > 0 ? cur + step : (cur > step ? cur - step : 0);
  if (target >= hdr.frames) target = hdr.frames - 1;
  uint32_t i = key_find(target);
  struct gbv_key a, b;
  int best = -1;
  uint32_t bestd = ~0u;
  for (uint32_t j = i; j <= i + 1 && j < hdr.index_count; j++) {
    if (!key_get(j, j == i ? &a : &b)) break;
    struct gbv_key *k = j == i ? &a : &b;
    if (dir > 0 ? k->frame <= cur : k->frame >= cur) continue;
    uint32_t d = k->frame > target ? k->frame - target : target - k->frame;
    if (d < bestd) { bestd = d; best = (int)j; }
  }
  if (best < 0 && dir < 0 && i > 0) best = (int)i - 1;     /* (cur on keyframe i) */
  if (best < 0) {                                           /* no keyframe that way */
    show_text(dir > 0 ? "End" : "Start", 40);
    return;
  }
  struct gbv_key k;
  if (!restart((uint32_t)best, &k)) { st.error = 97; return; }
  unsigned li = s->seeks % 16;
  s->seek[li].from_frame = cur;
  s->seek[li].target_frame = target;
  s->seek[li].key_frame = k.frame;
  s->seek[li].key_audio = k.audio_sample;
  s->seek[li].resume_frame = ~0u;
  s->seek[li].resume_abs = 0;
  s->seek[li].resume_av = 0;
  s->seek[li].vbl = vblank_count;
  s->seeks++;
  /* the keyframe's picture at once */
  struct gbv_packet p;
  if (!packet_at_dpos(&p)) return;
  decode_packet(&p);
  wait_vblank();
  flip();
  have_pending = 0;
  shown_frame = pend_frame;
  shown_vbl = vblank_count;
  s->shown_frame = pend_frame;
  s->shown_abs = pend_abs;
  ended = 0;
  subs_jump(frame_ms(shown_frame), 1);
  char t[40], *o = t;
  *o++ = dir > 0 ? '+' : '-';
  if (seek_step_s >= 60) { o = fmt_u(o, seek_step_s / 60); o = fmt_s(o, " min  "); }
  else { o = fmt_u(o, seek_step_s); o = fmt_s(o, " s  "); }
  fmt_time(o, (uint32_t)((uint64_t)k.frame * hdr.fps_den / hdr.fps_num));
  if (paused) show_pause();                     /* paused: the time stays on screen */
  else show_text(t, 50);
}

/* ---- the picture back after a menu or a screen-off lock ---- */
static void display_on(void) {
  R16(REG_DISPCNT) = (uint16_t)(DISP_MODE4 | front << 4);
  subs_display();
  play_view(hdr.picture_height, screen_mode, angle);
}

static void resync_stream(void);
static void last_picture_back(void);
static int resync_dark;           /* resync_stream with BG2 off (black) instead of a forced blank (white) */

/* The picture again after a menu (resync_stream decoded it), with its palette. */
static void picture_back(void) {
  load_palette();
  display_on();
}

/* A decoded picture not shown yet becomes the one on screen (the menu
 * covers the screen; after it that picture is decoded again and shown). */
static void promote_pending(void) {
  if (!have_pending) return;
  have_pending = 0;
  shown_frame = pend_frame;
  STATS->shown_frame = pend_frame;
  STATS->shown_abs = pend_abs;
}

int play_bookmark(void) {
  volatile struct gbv_stats *s = STATS;
  if (!vrec) return -1;
  uint32_t v = vblank_count;
  vrec->frame = shown_frame;
  vrec->ms = (uint32_t)((uint64_t)shown_frame * 1000u * hdr.fps_den / hdr.fps_num);
  int r = save_write();
  uint32_t t = vblank_count - v;
  if (t > s->save_vbl_max) s->save_vbl_max = t;
  if (r) { s->saves_failed++; return r; }
  s->saves_ok++;
  s->bookmark_saves++;
  s->bookmark_frame = shown_frame;
  settings_dirty = 0;
  return 0;
}

static void lock(void) {
  volatile struct gbv_stats *s = STATS;
  locked = save.set.lock_screen == LOCK_SCREEN_ON ? LOCK_ON : LOCK_OFF;
  s->locked = (uint32_t)locked;
  s->lock_vbl = vblank_count;
  if (paused || ended) {                        /* nothing plays: sleep */
    overlay_hide();
    ui_sleep();
    locked = 0;
    s->locked = 0;
    s->unlocks++;
    s->unlock_vbl = vblank_count;
    if (paused) show_pause();
    if (ended) show_text("End", 0);
    return;
  }
  if (seek_dir) {                               /* (a seek key was held) */
    seek_dir = 0;
    prefill();
    s->state = ST_PLAYING;
  }
  if (locked == LOCK_OFF) {
    overlay_hide();
    R16(REG_DISPCNT) = (uint16_t)((DISP_MODE4 & ~0x0400u) | front << 4);   /* BG2 off: the black backdrop (messages after the unlock still show) */
    have_pending = 0;                           /* (a decoded picture is not shown) */
    subs_visible(0);
    screen_off = 1;
    resync = 0;
    s->screen_off = 1;
  } else {
    show_text("Locked", 90);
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
    if (ended || paused) {
      screen_off = 0;
      if (ended) last_picture_back();            /* (the pictures since the lock were only passed) */
      else display_on();
      s->screen_off = 0;
      subs_visible(1);
      subs_jump(frame_ms(shown_frame), 1);
    }
    else resync = 1;                            /* the screen comes back with the next I-frame */
  } else {
    show_text("Unlocked", 60);
  }
}

/* After the menu used the stream ring: the stream starts again at the
 * keyframe before the picture on screen, and the pictures up to it are
 * decoded unseen (the screen blank meanwhile: VRAM is the decoder's
 * reference); the sound goes on from the picture after it. */
static void resync_stream(void) {
  volatile struct gbv_stats *s = STATS;
  uint32_t target = shown_frame;
  struct gbv_key k;
  uint32_t v0 = vblank_count, pics = 0;
  play_ring_lost = 0;
  s->resyncs++;
  if (!restart(key_find(target), &k)) { st.error = 97; return; }
  /* (forced blank; from a black screen: BG2 off, the black backdrop, no white flash) */
  R16(REG_DISPCNT) = resync_dark ? (uint16_t)((DISP_MODE4 & ~0x0400u) | front << 4) : 0x0080;
  clear_pages();
  back_stale = 0;
  while (next <= target) {
    struct gbv_packet p;
    if (!packet_at_dpos(&p)) break;
    /* (a skippable picture before the target: nothing depends on it) */
    if ((p.flags & GBV_PKT_SKIPPABLE) && next < target) { pass_packet(&p); continue; }
    decode_packet(&p);
    pics++;
    front ^= 1;                                  /* (blank: the buffers swap at once) */
  }
  s->resync_vbls = vblank_count - v0;
  s->resync_pics = pics;
  if (s->resync_vbls > s->resync_max_vbls) s->resync_max_vbls = s->resync_vbls;
  have_pending = 0;
  shown_frame = pend_frame;
  s->shown_frame = pend_frame;
  s->shown_abs = pend_abs;
  if (!paused && !ended) prefill();
}

/* At the end with the screen off: the last picture decoded (from its
 * keyframe, unseen) and shown. */
static void last_picture_back(void) {
  shown_frame = next ? next - 1 : 0;
  resync_dark = 1;
  resync_stream();
  resync_dark = 0;
  picture_back();
}

/* 4.0: the picture on screen (or the one decoded but not shown yet) and its
 * palette are kept in EWRAM while the menu draws over both screen buffers;
 * after it they are put back and playback goes on from the stream as it was,
 * without decoding from the keyframe again (resync_stream: up to 4 s of
 * pictures, about 1 s). Only when the menu used the stream ring (subtitles
 * switched on, Import Subtitles) is the stream started again. */
static uint8_t menu_pic[GBV_WIDTH * 160] __attribute__((aligned(4)));   /* (bss: EWRAM) */
static uint16_t menu_pal[256] __attribute__((aligned(4)));

static void keep_picture(int pending) {
  const uint8_t *from = page[pending ? front ^ 1 : front];   /* (pending: decoded into the hidden buffer) */
  copy_frame(menu_pic, from, hdr.height * GBV_WIDTH);
  const uint16_t *pal = pending && gbv_palette_new ? gbv_palette : pal_shown;
  for (unsigned i = 0; i < 256; i++) menu_pal[i] = pal[i];
}

static void picture_kept_back(void) {
  clear_pages();                                 /* (the menu's pixels; the lines outside the picture black) */
  copy_frame(page[0], menu_pic, hdr.height * GBV_WIDTH);
  copy_frame(page[1], menu_pic, hdr.height * GBV_WIDTH);
  back_stale = 0;
  have_pending = 0;
  for (unsigned i = 0; i < 256; i++) pal_shown[i] = menu_pal[i];
  gbv_palette_new = 0;
  STATS->menu_pad[1]++;                          /* (tests: menus left without decoding again) */
  if (!paused && !ended) prefill();
}

/* The SELECT menu: playback pauses; Continue goes on as before. */
enum { ACT_NONE, ACT_QUIT };
static int open_menu(void) {
  volatile struct gbv_stats *s = STATS;
  int was_paused = paused;
  if (!paused && !ended) audio_stop();
  seek_dir = 0;
  keep_picture(have_pending);
  promote_pending();
  overlay_hide();
  uint32_t st0 = s->state;
  s->state = ST_MENU;
  s->menu_opens++;
  unsigned old_step = seek_step_s;
  int r = playback_menu(vtitle, vrec);
  menu_closed_vbl = vblank_count;
  if (seek_step_s != old_step) settings_dirty = 1;
  STATS->screen = SCR_PLAYBACK;
  if (r == MENU_LIST_SAVE) { play_bookmark(); return ACT_QUIT; }
  if (r == MENU_LIST_NOSAVE) return ACT_QUIT;
  {
    uint32_t v0 = vblank_count;
    if (play_ring_lost) resync_stream();         /* (the menu used the stream ring: from the keyframe again) */
    else picture_kept_back();                    /* (the menu drew over both screen buffers) */
    s->menu_pad[0] = 0;
    s->resync_vbls = vblank_count - v0;
  }
  picture_back();
  subs_redraw(frame_ms(shown_frame));
  if (subs_enabled() && subs_status() != SUBS_OK) {
    static const char *const why[4] = {"No subtitle file", "", "No subtitles in the file", "Cannot read the subtitles"};
    show_text(why[subs_status()], 120);
  } else if (subs_enabled() && subs_cut()) show_text("Subtitles: only the first 3200 lines", 120);
  input_reset();
  s->state = st0 == ST_SEEKING ? ST_PLAYING : st0;
  if (!was_paused && !ended) { rebase = audio_pending = 1; s->state = ST_PLAYING; }
  if (paused) show_pause();
  if (ended) show_text("End", 0);
  return ACT_NONE;
}

static int handle_keys(void) {
  volatile struct gbv_stats *s = STATS;
  unsigned p = turn_dpad(input_frame()), k = turn_dpad(input_held);
#ifdef GBV_TEST_BUSY
  /* test build: B is a busy stretch of one second (a card stall) */
  if (p & KEY_B) { uint32_t v = vblank_count; while (vblank_count - v < 60) {} s->busy_presses = 0; }
  if (p & KEY_A) s->busy_presses++;
#endif
  if (locked) {
    /* 5.5: START held 1 s unlocks in day mode, SELECT held in night mode (for the menus) */
    if (input_held_for(KEY_START) >= 60) { ui_set_night(0); unlock(); }
    else if (input_held_for(KEY_SELECT) >= 60) { ui_set_night(1); unlock(); }
    return ACT_NONE;
  }
  if ((k & (KEY_L | KEY_R)) == (KEY_L | KEY_R) && (p & (KEY_L | KEY_R))) { lock(); return ACT_NONE; }
  if (p & KEY_SELECT) { STATS->menu_key_vbl = vblank_count; return open_menu(); }
  if (p & KEY_START) {
    show_text(play_bookmark() ? "Saving failed" : "Bookmark saved", 60);
  }
  if (ended && (p & KEY_A)) return ACT_QUIT;
  if ((p & (KEY_UP | KEY_DOWN)) && save.set.boost_on) {
    int l = (int)boost_level + ((p & KEY_UP) ? 1 : -1);
    if (l >= 0 && l < BOOST_LEVELS) {
      boost_level = (unsigned)l;
      save.set.boost_level = (uint8_t)l;
      settings_dirty = 1;
      st.gain = boost_gains[l];
      s->boost = boost_level;
      s->gain = (uint32_t)st.gain;
      s->boost_changes++;
      s->boost_vbl = vblank_count;
      s->boost_from = audio_abs_rd();
#ifdef GBV_NO_BOOST_REWIND
      s->boost_abs = audio_wr_abs;
#else
      s->boost_abs = demux_rewind(boost_keep);      /* (the sound already in the ring for the next 33 ms stays) */
#endif
    }
    static const char *const lv[BOOST_LEVELS] = {"Volume Boost off", "Volume Boost +3 dB", "Volume Boost +6 dB", "Volume Boost +9 dB"};
    show_text(lv[boost_level], 60);
  }
  if ((p & KEY_A) && !ended) {
    paused = !paused;
    if (paused) {
      audio_stop();
      s->pauses++;
      s->state = ST_PAUSED;
      show_pause();
    } else {
      rebase = audio_pending = 1;
      s->state = ST_PLAYING;
      overlay_hide();
    }
  }
  if (p & (KEY_LEFT | KEY_RIGHT)) {
    seek_dir = (p & KEY_RIGHT) ? 1 : -1;
    seek(seek_dir);
    repeat_at = vblank_count + REPEAT_FIRST;
    s->state = paused ? ST_PAUSED : ST_SEEKING;
  } else if (seek_dir) {
    unsigned held = seek_dir > 0 ? KEY_RIGHT : KEY_LEFT;
    if (!(k & held)) {
      seek_dir = 0;                            /* let go: playback goes on */
      if (!paused && !ended) s->state = ST_PLAYING;
      if (!paused) prefill();
    } else if ((int32_t)(vblank_count - repeat_at) >= 0) {
      seek(seek_dir);
      repeat_at = vblank_count + REPEAT_NEXT;
    }
  }
  return ACT_NONE;
}

/* Idle work while paused, holding a seek key or at the end: read ahead, sleep. */
static void idle(void) {
  overlay_tick();
  subs_now();
  if (subs_work(CYCLES_PER_REFRESH)) return;
  if (!ended && !stream_eof() && stream_free() >= 8192 && stream_ahead() < 96u * 1024u) {
    timed_read(16);
    demux();
    return;
  }
  halt();
}

static void end_of_video(void) {
  volatile struct gbv_stats *s = STATS;
  /* the last picture's own period, then the sound plays out */
  uint32_t under = s->underruns, under_s = s->underrun_samples;
  uint32_t end_due = due(shown_frame + 1);
  while ((int32_t)(vblank_count - end_due) < 0) { overlay_tick(); halt(); }
  for (unsigned guard = 0; audio_running() && audio_queued() >= 16 && guard < 180; guard++) halt();
  audio_stop();
  s->underruns = under;                          /* the last short block is not an underrun */
  s->underrun_samples = under_s;
  ended = 1;
  if (screen_off && !locked) {                   /* unlocked, but no I-frame came before the end */
    screen_off = resync = 0;
    last_picture_back();
    s->screen_off = 0;
    subs_visible(1);
    subs_jump(frame_ms(shown_frame), 1);
  }
  show_text("End", 0);
  input_frame();                                 /* (the play-out was a busy stretch: keys from now on) */
  s->state = ST_ENDED;
  s->ended_vbl = vblank_count;
}

/* Until VBlank d: the sound, card reads that fit before it, else sleep;
 * keys are handled at once. 1: the user left; -1: cut short (a pause, a
 * seek, the menu, the end; with `pending`, the picture waiting was taken);
 * 0: d has come. */
static int wait_until(uint32_t d, int pending) {
  while ((int32_t)(vblank_count - d) < 0) {
    /* one packet's sound at a time, when it fits before the picture (at
     * 32768 Hz one is about a third of a refresh; four at once made the next
     * subtitle a refresh late, and after the Volume Boost wrote the sound
     * again, decoding without looking at the time made pictures late) */
    uint32_t left = time_until(d);
    if (left > est_snd + MARGIN || !audio_queued()) {
      uint32_t t0 = cycles();
      if (demux_n(1) == DEMUX_MORE) {
        uint32_t c = cycles() - t0;
        est_snd = c > est_snd ? c : est_snd - (est_snd >> 6);
      }
      left = time_until(d);
    }
    unsigned want = 0;
    if (!stream_eof() && stream_free() >= 2048) {
      unsigned to16 = 16u - (unsigned)((st.fpos / 512u) & 15u);
      /* before the first picture after a start it was read ahead: small
       * reads only, with room to spare (the cost estimates are guesses
       * until the first reads; on the Omega with the IRQ hook a 16-sector
       * read made the picture a refresh late) */
      if (audio_pending) { if (left > 2 * (est4 + MARGIN)) want = to16 < 4 ? to16 : 4; }
      else if (to16 == 16 && left > est16 + MARGIN && stream_free() >= 8192) want = 16;
      else if (left > est4 + MARGIN) want = to16 < 4 ? to16 : 4;
    }
    if (want && timed_read(want)) {
      /* 4.0: a key between card reads too (reading ahead can last until the
       * picture is due: SELECT, A, ... waited for it) */
      if (keys_debounced() != input_held || (keys_seen & ~input_held)) {
        if (handle_keys() == ACT_QUIT) return 1;
        if (paused || seek_dir || ended || (pending && !have_pending)) return -1;
      }
      continue;
    }
    if (subs_work(left > MARGIN ? left - MARGIN : 0)) continue;   /* the next subtitle, a piece at a time */
    /* 5.5: spare time: the cart RAM read-ahead (4 sectors and their copy into
     * the cart RAM; its own worst recent cost, as the reads); a key after it */
    if (left > est_pf + MARGIN && !audio_pending) {
      uint32_t t0 = cycles();
      if (stream_prefetch()) {
        uint32_t c = cycles() - t0;
        est_pf = c > est_pf ? c : est_pf - (est_pf >> 6);
        if (keys_debounced() != input_held || (keys_seen & ~input_held)) {
          if (handle_keys() == ACT_QUIT) return 1;
          if (paused || seek_dir || ended || (pending && !have_pending)) return -1;
        }
        continue;
      }
    }
    overlay_tick();
    halt();
    subs_now();
    if (keys_debounced() != input_held || (keys_seen & ~input_held) || locked) {   /* a key: handle it now */
      if (handle_keys() == ACT_QUIT) return 1;
      if (paused || seek_dir || ended || (pending && !have_pending)) return -1;
    }
  }
  return 0;
}

int play(const char *path, const char *title, struct video_rec *rec, uint32_t start_frame) {
  volatile struct gbv_stats *s = STATS;
  static uint8_t sector[512] __attribute__((aligned(4)));
  UINT got;
  int result = PLAY_OK;
  vrec = rec;
  vtitle = title;
  /* the subtitles first (their index is built in the stream ring; their
   * card reads come before the video's, so the stream starts as without) */
  subs_open(path, rec, &hdr);
  if (f_open(&fil, path, FA_READ) != FR_OK) { subs_close(); return PLAY_CANNOT_OPEN; }
  if (f_read(&fil, sector, 512, &got) != FR_OK || got != 512) { f_close(&fil); subs_close(); return PLAY_BAD_FILE; }
  const char *err = gbv_parse_header(sector, f_size(&fil), &hdr);
  if (err) {
    f_close(&fil);
    subs_close();
    char *d = (char *)GBV_STATS_TEXT;
    for (unsigned i = 0; i < 63 && (d[i] = err[i]); i++) {}
    return PLAY_REFUSED;
  }
  /* the cluster link map for fast seeks (gbamp3: storage.c); too fragmented: plain seeks */
  linkmap[0] = sizeof linkmap / sizeof linkmap[0];
  fil.cltbl = linkmap;
  if (f_lseek(&fil, CREATE_LINKMAP) != FR_OK) fil.cltbl = 0;
  s->linkmap = fil.cltbl != 0;
  isec_no = ~0u;
  s->state = ST_PLAYING;
  s->screen = SCR_PLAYBACK;
  s->frames_total = hdr.frames;
  s->height = hdr.height;
  s->fps_num = hdr.fps_num;
  s->fps_den = hdr.fps_den;
  s->audio_format = hdr.audio_format;
  s->audio_rate = hdr.audio_rate;
  s->file_size_lo = (uint32_t)f_size(&fil);
  s->file_size_hi = (uint32_t)((uint64_t)f_size(&fil) >> 32);
  s->iwram_used = (uint32_t)(__iwram_bss_end - __iwram_start);
  s->ewram_used = (uint32_t)((uintptr_t)__bss_end - 0x02000000u);
  s->ring_min = s->audio_min = ~0u;
  s->av_min = 0x7FFFFFFF;
  s->av_max = -0x7FFFFFFF;
  play_settings();
  s->frame_mode = frame_mode;
  s->boost = boost_level;
  for (unsigned i = 0; i < 63; i++) s->file[i] = path[i];

  q16 = (uint32_t)(((uint64_t)CPU_HZ * hdr.fps_den << 16) / ((uint64_t)CYCLES_PER_REFRESH * hdr.fps_num));
  half_cadence = (q16 & 0xFFFFu) == 0x8000u;
  ms_q24 = (uint32_t)(((uint64_t)1000u * hdr.fps_den << 24) / hdr.fps_num);
  /* a third of a second of sound, at most 2/5 of the sound ring (16 KiB is
   * 0.5 s at 32768 Hz: the read-ahead wants twice this before a start) */
  low_sound = hdr.audio_format ? (CPU_HZ / hdr.audio_reload) / 3 : 0;
  boost_keep = hdr.audio_format ? (CPU_HZ / hdr.audio_reload) / 30 : 0;   /* 33 ms (128 samples left a heavy picture's decode without sound) */
  if (low_sound > (AUDIO_RING - 32u) * 2u / 5u) low_sound = (AUDIO_RING - 32u) * 2u / 5u;
  est16 = 16 * 7000 + 30000;
  est4 = 4 * 7000 + 30000;
  est_snd = 40000;
  est_pf = est4 + 40000;
  stream_open(&fil, &hdr);
  st.gain = boost_gains[boost_level];
  s->gain = (uint32_t)st.gain;
  gbv_dec_init(hdr.height);
  page[0] = VRAM8 + hdr.y_offset * 240;
  page[1] = VRAM8 + 0xA000u + hdr.y_offset * 240;
  front = 0;
  back_stale = 0;
  clear_pages();
  for (unsigned i = 0; i < 256; i++) pal_shown[i] = 0;
  gbv_palette_new = 0;
  load_palette();
  overlay_init();
  play_angle(rec ? rec_angle(rec) : 0);
  display_on();
  s->widescreen = screen_mode;
  paused = ended = seek_dir = 0;
  locked = screen_off = resync = settings_dirty = 0;
  s->locked = s->screen_off = 0;
  shown_frame = 0;
  input_reset();
  struct gbv_key k0;
  uint32_t first = start_frame && start_frame < hdr.frames ? key_find(start_frame) : 0;
  if (!restart(first, &k0)) { result = PLAY_CARD_ERROR; goto out; }
  s->start_frame = k0.frame;
  shown_frame = k0.frame;
  prefill();
  subs_jump(frame_ms(shown_frame), 1);
  if (subs_enabled() && subs_cut()) show_text("Subtitles: only the first 3200 lines", 120);
  s->start_vbl = vblank_count;

  for (;;) {
    if (st.error) { result = PLAY_CARD_ERROR; break; }
    if (handle_keys() == ACT_QUIT) break;
    if (locked && ended) {                       /* the end while locked: nothing plays, sleep */
      overlay_hide();
      ui_sleep();
      unlock();
      show_text("End", 0);
    }
    if (paused || seek_dir || ended) { idle(); continue; }
    overlay_tick();
    subs_now();
    if (!have_pending) {
      if (next >= hdr.frames) { end_of_video(); continue; }
      feed_sound();
      struct gbv_packet k;
      if (!packet_at_dpos(&k)) {
        if (st.error) { result = PLAY_CARD_ERROR; break; }
        end_of_video();                          /* the data ended early */
        continue;
      }
      /* 24 fps: the schedule starts on an even picture, so the I- and reference
       * frames (even, the converter places them so) keep the 3-refresh slots
       * after a pause too: an odd skippable one there is passed */
      if (rebase && half_cadence && (next & 1) && (k.flags & GBV_PKT_SKIPPABLE) && !screen_off) { pass_packet(&k); continue; }
      if (rebase) { n0 = next; vbl0 = vblank_count + 1; }
      /* screen off (lock): the packets are passed when they are due, the
       * sound plays; after the unlock the next I-frame brings the picture back */
      if (screen_off && !(resync && k.kind == GBV_PKT_I)) {
        if (rebase) rebase = 0;
        int w = wait_until(due(next), 0);
        if (w > 0) break;
        if (w < 0) continue;
        pass_packet(&k);
        s->frames_passed_off++;
        continue;
      }
      if (screen_off) {
        screen_off = resync = 0;
        s->resync_frame = next;
        decode_packet(&k);
        /* the subtitle of this picture ready before it shows (the screen is still blank) */
        subs_visible(1);
        subs_jump(frame_ms(pend_frame), 1);
        int w = wait_until(due(pend_frame), 1);
        if (w > 0) break;
        display_on();
        s->screen_off = 0;
        if (w < 0) continue;
        show_pending(1);
        show_text("Unlocked", 60);
        continue;
      }
      int32_t late = (int32_t)(vblank_count - due(next));
      /* far behind: drop to the latest I-frame (whose sound is in the ring) that is due */
#ifdef GBV_NO_CATCHUP
      late = 0;
#endif
      if (!rebase && late >= (int32_t)CATCHUP_VBL) {
        uint32_t pos = st.dpos, f = next, abs = dabs, hit = 0, hpos = 0, habs = 0;
        while ((int32_t)(st.mpos - pos) > 0 && f < hdr.frames && stream_has(pos, GBV_PKT_HEADER)) {
          const uint8_t *p = stream_view(pos, GBV_PKT_HEADER);
          if (p[0] == GBV_PKT_PAD) { pos = (pos + 512u) & ~511u; continue; }
          struct gbv_packet q;
          gbv_parse_packet(p, &hdr, &q);
          if ((int32_t)(vblank_count - due(f)) < 0) break;
          if (q.kind == GBV_PKT_I && f > next) { hit = f; hpos = pos; habs = abs; }
          pos += q.total;
          abs += q.audio_samples;
          f++;
        }
        if (hit) {
          st.dpos = hpos;
          next = hit;
          dabs = habs;
          s->catchups++;
          if (!packet_at_dpos(&k)) continue;
        }
      }
      if ((k.flags & GBV_PKT_SKIPPABLE) && !rebase &&
          (frame_mode == FRAME_HALF || (frame_mode == FRAME_AUTO && (int32_t)(vblank_count - due(next)) >= 0))) {
        pass_packet(&k);
        s->frames_skipped++;
        continue;
      }
      uint32_t ahead = stream_ahead();
      if (ahead < s->ring_min && !stream_eof()) s->ring_min = ahead;
      decode_packet(&k);
    }
    if (rebase && half_cadence && (pend_frame & 1) && pend_skippable) { have_pending = 0; continue; }   /* (as above; decoded before a pause) */
    if (rebase) { n0 = pend_frame; vbl0 = vblank_count + 1; rebase = 0; }
    /* until the picture is due: sound, then card reads that fit, else sleep */
    uint32_t d = due(pend_frame);
    int w = wait_until(d, 1);
    if (w > 0) break;
    if (w < 0 || paused || seek_dir || !have_pending || screen_off) continue;
    /* show it */
    uint32_t now = vblank_count;
    unsigned line = R16(REG_VCOUNT);
    uint32_t lateness = now - d;
    int on_time = !lateness && line >= 160;
    /* the first picture after a start, a seek or a pause starts the
     * schedule (the sound starts with it): it cannot be late */
    if (audio_pending && line >= 160) on_time = 1;
    if (!on_time) {
      s->frames_late++;
      if (!s->pad) s->pad = pend_frame + 1;     /* (the first late picture + 1, for the tests) */
      uint32_t lv = lateness + (line < 160);
      if (lv > s->max_late_vbl) s->max_late_vbl = lv;
    }
    if (pend_frame && now == shown_vbl && !audio_pending) s->frames_dropped++;
    /* the first picture after a start, a seek or a pause is late: the sound
     * starts with it, so the schedule moves with it (else every later picture
     * would come that much before its sound) */
    if (audio_pending && lateness) vbl0 += lateness;
    show_pending(on_time);
    unsigned q = audio_queued();
    if (hdr.audio_format && st.mframe < hdr.frames && q < s->audio_min && s->played_frames > 2) s->audio_min = q;
    s->vblanks = vblank_count - s->start_vbl;
  }
out:
  audio_stop();
  overlay_hide();
  subs_close();
  f_close(&fil);
  if (settings_dirty) {                          /* the Volume Boost level, the seek step */
    if (save_write()) s->saves_failed++;
    else { s->saves_ok++; s->settings_saves++; }
  }
  vrec = 0;
  play_ring_lost = 0;
  locked = screen_off = 0;
  s->locked = s->screen_off = 0;
  ui_begin();
  if (result == PLAY_OK) s->state = ST_PICKER;
  return result;
}
