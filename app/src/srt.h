/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * The .srt reader: plain C without the GBA, so the host tests
 * (tests/host/srt_host.c, tests/test_srt.py) run the same code.
 *
 * - srt_build reads the whole file once (in chunks, through a read
 *   callback) and makes the time index: one 8-byte entry per cue (start,
 *   duration, the file offset of its text), sorted by start time. It also
 *   finds the encoding: a BOM (UTF-8, UTF-16 LE / BE), UTF-16 without a BOM
 *   (zero bytes in every other place), valid UTF-8, else a Windows code page
 *   by the letters in the file (1251 when most letters are in the upper
 *   half: Cyrillic; else 1250 or 1252 by the letters typical for each;
 *   1252 when in doubt).
 * - srt_text reads one cue's text when it is needed: UTF-8 lines separated
 *   by '\n', tags removed (<i>, </b>, <font ...>, {\an8} ...), \N as a line
 *   break, a few HTML entities.
 * - srt_active gives the cues on screen at a time and the time of the next
 *   change.
 * Broken files: CR LF / LF / CR line ends, missing cue numbers, extra blank
 * lines, a cue without the blank line before the next one, hours or
 * milliseconds missing or short, '.' for ',', overlapping and out-of-order
 * cues (sorted; overlapping ones are shown together), an end before the start
 * (shown until the next cue, at most 3 s).
 * Times are in centiseconds (10 ms), the unit of the timing setting. */
#ifndef GBV_SRT_H
#define GBV_SRT_H
#include <stdint.h>

enum { SRT_UTF8, SRT_UTF16LE, SRT_UTF16BE, SRT_CP1252, SRT_CP1250, SRT_CP1251, SRT_ENCODINGS };
#define SRT_MAX_BYTES (16u << 20)    /* text offsets have 24 bits: the first 16 MiB of a file */
#define SRT_MAX_TIME 0xFFFFFFu        /* starts have 24 bits: 46.6 hours */
#define SRT_NO_CHANGE 0xFFFFFFFFu

/* A cue: start (24 bits, cs), duration (16 bits, cs, at most 655.35 s),
 * text offset (24 bits). */
struct srt_cue { uint32_t a, b; };
static inline uint32_t srt_start(const struct srt_cue *c) { return c->a & 0xFFFFFFu; }
static inline uint32_t srt_dur(const struct srt_cue *c) { return c->a >> 24 | (c->b & 0xFFu) << 8; }
static inline uint32_t srt_end(const struct srt_cue *c) { return srt_start(c) + srt_dur(c); }
static inline uint32_t srt_offset(const struct srt_cue *c) { return c->b >> 8; }

/* Reads up to n bytes at off into buf; returns the bytes read (0 at the end
 * or on an error). */
struct srt_src {
  unsigned (*read)(void *ctx, uint32_t off, uint8_t *buf, unsigned n);
  void *ctx;
  uint32_t size;
};

struct srt_info {
  unsigned enc;          /* SRT_* */
  unsigned count;        /* cues in the index */
  unsigned found;        /* timing lines found (more than count: the index was full) */
  uint32_t max_dur;      /* longest cue (cs) */
  unsigned too_big;      /* the file is larger than SRT_MAX_BYTES (only its start is used) */
  unsigned utf8_errors;  /* (for the tests) */
  int cp_score;          /* > 0: 1250, else 1252 (for the tests) */
};

/* Builds the index in scratch: on success the sorted cues are at
 * (struct srt_cue *)scratch [0, info->count). scratch needs 16 bytes per cue
 * plus SRT_CHUNK. Returns 0, or -1 when the file cannot be read. */
#define SRT_CHUNK 4096u
int srt_build(const struct srt_src *s, void *scratch, unsigned scratch_size, unsigned max_cues, struct srt_info *info);

/* The text of the cue whose text starts at off: UTF-8, lines separated by
 * '\n', no trailing '\n'; NUL terminated. Returns its length (0: empty). */
unsigned srt_text(const struct srt_src *s, unsigned enc, uint32_t off, char *out, unsigned max);

/* The cues on screen at time t (cs; may be negative): those with
 * start <= t < end, at most `max` of them (the latest starting), in start
 * order, written as indexes to out; returns how many. *next: the time of
 * the next change (a start or an end after t), SRT_NO_CHANGE when none.
 * at(i): the i-th cue of the sorted index (n cues); max_dur: the longest. */
typedef const struct srt_cue *(*srt_at_fn)(unsigned i);
unsigned srt_active(srt_at_fn at, unsigned n, uint32_t max_dur, int32_t t, uint16_t *out, unsigned max, uint32_t *next);

/* The subtitle time (cs) of a video time: the timing setting (cs, + shows
 * the subtitles later) is taken off. */
static inline int32_t srt_time(uint32_t video_ms, int32_t timing_cs) { return (int32_t)(video_ms / 10u) - timing_cs; }

/* Parses a timing line ("00:01:02,500 --> 00:01:04,000"): 1 and the times
 * in ms when it is one. (Exported for the tests.) */
int srt_timing_line(const char *line, uint32_t *start_ms, uint32_t *end_ms);
#endif
