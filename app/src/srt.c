/* Halim Jarrar, 2026. GPL-3.0-or-later. The .srt reader (srt.h). */
#include "srt.h"
#include <string.h>

/* On the GBA the parsing runs from IWRAM as ARM code (ROM code is several
 * times slower): building the index of a film's file takes a fraction of a
 * second instead of seconds. */
/* 5.0: SRT_ROM builds a second copy (symbols *_rom) that runs from ROM, for
 * songs: the MP3 decoder then holds the IWRAM overlay place of this one. */
#if defined(__arm__) && !defined(GBV_HOST) && !defined(SRT_ROM)
#define HOT __attribute__((section(".iwram.srt"), target("arm"), noinline))
#else
#define HOT
#endif

/* Windows code pages 1252, 1250, 1251: bytes 0x80..0xFF as Unicode (U+FFFD: unused). */
static const uint16_t cp1252[128] = {
  0x20ac, 0xfffd, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6, 0x2030, 0x0160, 0x2039,
  0x0152, 0xfffd, 0x017d, 0xfffd, 0xfffd, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
  0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0xfffd, 0x017e, 0x0178, 0x00a0, 0x00a1, 0x00a2, 0x00a3,
  0x00a4, 0x00a5, 0x00a6, 0x00a7, 0x00a8, 0x00a9, 0x00aa, 0x00ab, 0x00ac, 0x00ad, 0x00ae, 0x00af,
  0x00b0, 0x00b1, 0x00b2, 0x00b3, 0x00b4, 0x00b5, 0x00b6, 0x00b7, 0x00b8, 0x00b9, 0x00ba, 0x00bb,
  0x00bc, 0x00bd, 0x00be, 0x00bf, 0x00c0, 0x00c1, 0x00c2, 0x00c3, 0x00c4, 0x00c5, 0x00c6, 0x00c7,
  0x00c8, 0x00c9, 0x00ca, 0x00cb, 0x00cc, 0x00cd, 0x00ce, 0x00cf, 0x00d0, 0x00d1, 0x00d2, 0x00d3,
  0x00d4, 0x00d5, 0x00d6, 0x00d7, 0x00d8, 0x00d9, 0x00da, 0x00db, 0x00dc, 0x00dd, 0x00de, 0x00df,
  0x00e0, 0x00e1, 0x00e2, 0x00e3, 0x00e4, 0x00e5, 0x00e6, 0x00e7, 0x00e8, 0x00e9, 0x00ea, 0x00eb,
  0x00ec, 0x00ed, 0x00ee, 0x00ef, 0x00f0, 0x00f1, 0x00f2, 0x00f3, 0x00f4, 0x00f5, 0x00f6, 0x00f7,
  0x00f8, 0x00f9, 0x00fa, 0x00fb, 0x00fc, 0x00fd, 0x00fe, 0x00ff,
};
static const uint16_t cp1250[128] = {
  0x20ac, 0xfffd, 0x201a, 0xfffd, 0x201e, 0x2026, 0x2020, 0x2021, 0xfffd, 0x2030, 0x0160, 0x2039,
  0x015a, 0x0164, 0x017d, 0x0179, 0xfffd, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
  0xfffd, 0x2122, 0x0161, 0x203a, 0x015b, 0x0165, 0x017e, 0x017a, 0x00a0, 0x02c7, 0x02d8, 0x0141,
  0x00a4, 0x0104, 0x00a6, 0x00a7, 0x00a8, 0x00a9, 0x015e, 0x00ab, 0x00ac, 0x00ad, 0x00ae, 0x017b,
  0x00b0, 0x00b1, 0x02db, 0x0142, 0x00b4, 0x00b5, 0x00b6, 0x00b7, 0x00b8, 0x0105, 0x015f, 0x00bb,
  0x013d, 0x02dd, 0x013e, 0x017c, 0x0154, 0x00c1, 0x00c2, 0x0102, 0x00c4, 0x0139, 0x0106, 0x00c7,
  0x010c, 0x00c9, 0x0118, 0x00cb, 0x011a, 0x00cd, 0x00ce, 0x010e, 0x0110, 0x0143, 0x0147, 0x00d3,
  0x00d4, 0x0150, 0x00d6, 0x00d7, 0x0158, 0x016e, 0x00da, 0x0170, 0x00dc, 0x00dd, 0x0162, 0x00df,
  0x0155, 0x00e1, 0x00e2, 0x0103, 0x00e4, 0x013a, 0x0107, 0x00e7, 0x010d, 0x00e9, 0x0119, 0x00eb,
  0x011b, 0x00ed, 0x00ee, 0x010f, 0x0111, 0x0144, 0x0148, 0x00f3, 0x00f4, 0x0151, 0x00f6, 0x00f7,
  0x0159, 0x016f, 0x00fa, 0x0171, 0x00fc, 0x00fd, 0x0163, 0x02d9,
};
static const uint16_t cp1251[128] = {
  0x0402, 0x0403, 0x201a, 0x0453, 0x201e, 0x2026, 0x2020, 0x2021, 0x20ac, 0x2030, 0x0409, 0x2039,
  0x040a, 0x040c, 0x040b, 0x040f, 0x0452, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
  0xfffd, 0x2122, 0x0459, 0x203a, 0x045a, 0x045c, 0x045b, 0x045f, 0x00a0, 0x040e, 0x045e, 0x0408,
  0x00a4, 0x0490, 0x00a6, 0x00a7, 0x0401, 0x00a9, 0x0404, 0x00ab, 0x00ac, 0x00ad, 0x00ae, 0x0407,
  0x00b0, 0x00b1, 0x0406, 0x0456, 0x0491, 0x00b5, 0x00b6, 0x00b7, 0x0451, 0x2116, 0x0454, 0x00bb,
  0x0458, 0x0405, 0x0455, 0x0457, 0x0410, 0x0411, 0x0412, 0x0413, 0x0414, 0x0415, 0x0416, 0x0417,
  0x0418, 0x0419, 0x041a, 0x041b, 0x041c, 0x041d, 0x041e, 0x041f, 0x0420, 0x0421, 0x0422, 0x0423,
  0x0424, 0x0425, 0x0426, 0x0427, 0x0428, 0x0429, 0x042a, 0x042b, 0x042c, 0x042d, 0x042e, 0x042f,
  0x0430, 0x0431, 0x0432, 0x0433, 0x0434, 0x0435, 0x0436, 0x0437, 0x0438, 0x0439, 0x043a, 0x043b,
  0x043c, 0x043d, 0x043e, 0x043f, 0x0440, 0x0441, 0x0442, 0x0443, 0x0444, 0x0445, 0x0446, 0x0447,
  0x0448, 0x0449, 0x044a, 0x044b, 0x044c, 0x044d, 0x044e, 0x044f,
};
static const uint16_t *const cp_table[3] = {cp1252, cp1250, cp1251};

/* ---- timing lines ---- */
static const char *skip_ws(const char *p) {
  while (*p == ' ' || *p == '\t') p++;
  return p;
}

/* [[h:]m:]s[,.:]f with 1..3 digits of fraction (",5" is 500 ms); also h:m:s:f. */
HOT static const char *parse_time(const char *p, uint32_t *ms) {
  uint32_t f[4];
  unsigned n = 0, frac = 0, fd = 0;
  for (;;) {
    if (*p < '0' || *p > '9') return 0;
    uint32_t v = 0;
    unsigned d = 0;
    while (*p >= '0' && *p <= '9') { if (d < 9) v = v * 10 + (uint32_t)(*p - '0'); p++; d++; }
    f[n++] = v;
    if (*p == ':' && n < 4 && p[1] >= '0' && p[1] <= '9') { p++; continue; }
    if ((*p == ',' || *p == '.') && p[1] >= '0' && p[1] <= '9') {
      p++;
      while (*p >= '0' && *p <= '9') { if (fd < 3) { frac = frac * 10 + (uint32_t)(*p - '0'); fd++; } p++; }
    }
    break;
  }
  if (n == 4 && !fd) { frac = f[3]; fd = 3; n = 3; }   /* h:m:s:ms */
  if (n < 2 || n > 3) return 0;
  while (fd && fd < 3) { frac *= 10; fd++; }
  uint32_t h = n == 3 ? f[0] : 0, m = f[n - 2], s = f[n - 1];
  if (m > 59 || s > 59 || h > 999) return 0;
  *ms = ((h * 60 + m) * 60 + s) * 1000 + frac;
  return p;
}

HOT int srt_timing_line(const char *line, uint32_t *start_ms, uint32_t *end_ms) {
  const char *p = parse_time(skip_ws(line), start_ms);
  if (!p) return 0;
  p = skip_ws(p);
  if (*p != '-') return 0;
  while (*p == '-') p++;
  if (*p++ != '>') return 0;
  p = parse_time(skip_ws(p), end_ms);
  return p != 0;
}

/* ---- the index ---- */
/* Bytes 0x80..0xFF: + for Windows-1250 (Central European), - for 1252 (Western). */
static int cp_weight(unsigned b) {
  switch (b) {
  case 0xB9: case 0xB3: return 3;                           /* ą ł (1252: ¹ ³) */
  case 0xA5: case 0xA3: case 0x9C: case 0x8C: case 0x9F: case 0x8F: case 0x8D: case 0x9D:
  case 0xEC: case 0xCC: case 0xAF: case 0xBE: return 2;     /* Ą Ł ś Ś ź Ź Ť ť ě Ě Ż ľ */
  case 0xBF: case 0xF8: case 0xD8: case 0xF9: case 0xD9: case 0xE8: case 0xC8: case 0xBC: case 0xF2:
    return 1;                                               /* ż ř Ř ů Ů č Č Ľ ň */
  case 0xF1: case 0xE3: case 0xE5: case 0xC3: case 0xD1: return -1;   /* ñ ã å Ã Ñ */
  case 0xC0: return -2;                                     /* À */
  case 0xE0: return -3;                                     /* à */
  default: return 0;
  }
}

static void pack(struct srt_cue *c, uint32_t start, uint32_t dur, uint32_t off) {
  c->a = start | (dur & 0xFFu) << 24;
  c->b = dur >> 8 | off << 8;
}

HOT static void sort_cues(struct srt_cue *a, struct srt_cue *tmp, unsigned n) {
  for (unsigned w = 1; w < n; w *= 2) {          /* bottom-up merge sort, stable */
    for (unsigned lo = 0; lo < n; lo += 2 * w) {
      unsigned mid = lo + w < n ? lo + w : n, hi = lo + 2 * w < n ? lo + 2 * w : n;
      unsigned i = lo, j = mid, o = lo;
      while (i < mid && j < hi) tmp[o++] = srt_start(&a[j]) < srt_start(&a[i]) ? a[j++] : a[i++];
      while (i < mid) tmp[o++] = a[i++];
      while (j < hi) tmp[o++] = a[j++];
    }
    memcpy(a, tmp, n * sizeof *a);
  }
}

/* Reads [off, off + want) as far as the file goes (the callback may return less per call). */
static unsigned fill(const struct srt_src *s, uint32_t off, uint8_t *buf, unsigned want) {
  unsigned n = 0;
  while (n < want) {
    unsigned k = s->read(s->ctx, off + n, buf + n, want - n);
    if (!k) break;
    n += k;
  }
  return n;
}

struct builder {
  struct srt_cue *cues;
  unsigned cap;
  struct srt_info *info;
  char line[128];
  unsigned ll;
};

HOT static void end_line(struct builder *b, uint32_t next_off) {
  b->line[b->ll] = 0;
  b->ll = 0;
  uint32_t s, e;
  if (!srt_timing_line(b->line, &s, &e)) return;
  s = (s + 5) / 10;
  e = (e + 5) / 10;
  if (s > SRT_MAX_TIME || next_off >= SRT_MAX_BYTES) return;
  b->info->found++;
  if (b->info->count >= b->cap) return;
  uint32_t d = e > s ? e - s : 0;                /* 0: no end (set after sorting) */
  if (d > 0xFFFFu) d = 0xFFFFu;
  pack(&b->cues[b->info->count++], s, d, next_off);
}

HOT int srt_build(const struct srt_src *s, void *scratch, unsigned scratch_size, unsigned max_cues, struct srt_info *info) {
  memset(info, 0, sizeof *info);
  uint8_t *buf = (uint8_t *)scratch + scratch_size - SRT_CHUNK;
  struct builder b = {.cues = scratch, .cap = (scratch_size - SRT_CHUNK) / (2 * sizeof(struct srt_cue)), .info = info};
  if (b.cap > max_cues) b.cap = max_cues;
  uint32_t total = s->size;
  if (total > SRT_MAX_BYTES) { info->too_big = 1; total = SRT_MAX_BYTES; }
  unsigned n = total ? fill(s, 0, buf, total < SRT_CHUNK ? total : SRT_CHUNK) : 0;
  if (total && !n) return -1;
  /* the encoding: a BOM, else UTF-16 by its zero bytes, else decided at the end */
  unsigned enc = SRT_UTF8, us = 1;
  uint32_t off = 0;
  if (n >= 3 && buf[0] == 0xEF && buf[1] == 0xBB && buf[2] == 0xBF) off = 3;
  else if (n >= 2 && buf[0] == 0xFF && buf[1] == 0xFE) { enc = SRT_UTF16LE; off = 2; }
  else if (n >= 2 && buf[0] == 0xFE && buf[1] == 0xFF) { enc = SRT_UTF16BE; off = 2; }
  else {
    unsigned z[2] = {0, 0}, m = n < 512 ? n & ~1u : 512;
    for (unsigned i = 0; i < m; i++) if (!buf[i]) z[i & 1]++;
    if (m >= 8 && z[1] * 4 >= m / 2 && z[1] > 8 * z[0]) enc = SRT_UTF16LE;
    else if (m >= 8 && z[0] * 4 >= m / 2 && z[0] > 8 * z[1]) enc = SRT_UTF16BE;
  }
  if (enc != SRT_UTF8) us = 2;
  /* 8-bit files: UTF-8 check and code page statistics */
  unsigned u8_need = 0, u8_multi = 0, letters_ascii = 0, letters_high = 0;
  int score = 0;
  uint32_t base = 0, last_cr = 0;
  int cr = 0;
  for (;;) {
    for (uint32_t i = off - base; i + us <= n; i += us, off += us) {
      unsigned u;
      if (us == 2) u = enc == SRT_UTF16LE ? buf[i] | buf[i + 1] << 8 : buf[i] << 8 | buf[i + 1];
      else {
        u = buf[i];
        int cont = (u & 0xC0) == 0x80;
        if (u8_need && cont) { if (!--u8_need) u8_multi++; }
        else {
          if (u8_need) { info->utf8_errors++; u8_need = 0; }
          if (u >= 0xC2 && u <= 0xDF) u8_need = 1;
          else if (u >= 0xE0 && u <= 0xEF) u8_need = 2;
          else if (u >= 0xF0 && u <= 0xF4) u8_need = 3;
          else if (u >= 0x80) info->utf8_errors++;
        }
        if (u >= 0x80) { score += cp_weight(u); if (u >= 0xC0) letters_high++; }
        else if ((u | 32) >= 'a' && (u | 32) <= 'z') letters_ascii++;
      }
      if (u == '\n' && cr && last_cr + us == off) { cr = 0; continue; }   /* (the LF of CR LF) */
      if (u == '\n' || u == '\r') {
        cr = u == '\r';
        last_cr = off;
        end_line(&b, off + us);
        continue;
      }
      if (b.ll < sizeof b.line - 1) b.line[b.ll++] = (char)(u < 0x80 ? u : 0x7F);
    }
    if (off == base) break;                      /* (an odd byte at the end of a UTF-16 file) */
    base = off;                                  /* (a unit cut by the chunk's end is read again) */
    if (base >= total) break;
    unsigned want = total - base < SRT_CHUNK ? total - base : SRT_CHUNK;
    n = fill(s, base, buf, want);
    if (!n) break;
  }
  if (b.ll) end_line(&b, off);
  if (u8_need) info->utf8_errors++;
  info->cp_score = score;
  if (enc == SRT_UTF8 && info->utf8_errors && u8_multi < 10 * info->utf8_errors) {
    if (letters_high * 2 > letters_high + letters_ascii) enc = SRT_CP1251;
    else enc = score > 0 ? SRT_CP1250 : SRT_CP1252;
  }
  info->enc = enc;
  /* sorted by start; a cue without an end lasts until the next starts, at most 3 s */
  unsigned c = info->count;
  sort_cues(b.cues, b.cues + b.cap, c);
  for (unsigned i = 0; i < c; i++) {
    struct srt_cue *q = &b.cues[i];
    uint32_t st = srt_start(q), d = srt_dur(q);
    if (!d) {
      d = 300;
      for (unsigned j = i + 1; j < c; j++)
        if (srt_start(&b.cues[j]) > st) { if (srt_start(&b.cues[j]) - st < d) d = srt_start(&b.cues[j]) - st; break; }
      pack(q, st, d, srt_offset(q));
    }
    if (d > info->max_dur) info->max_dur = d;
  }
  return 0;
}

/* ---- a cue's text ---- */
struct rd {
  const struct srt_src *s;
  unsigned enc;
  uint32_t off, end;
  uint8_t buf[256];
  unsigned n, i;
};

HOT static int rd_byte(struct rd *r) {
  if (r->i >= r->n) {
    if (r->off >= r->end) return -1;
    unsigned want = r->end - r->off < sizeof r->buf ? r->end - r->off : sizeof r->buf;
    r->n = r->s->read(r->s->ctx, r->off, r->buf, want);
    r->i = 0;
    if (!r->n) { r->end = r->off; return -1; }
    r->off += r->n;
  }
  return r->buf[r->i++];
}

/* The next code point (U+FFFD for bad bytes), -1 at the end. */
HOT static int32_t rd_cp(struct rd *r) {
  int a = rd_byte(r);
  if (a < 0) return -1;
  switch (r->enc) {
  case SRT_UTF16LE: case SRT_UTF16BE: {
    int b2 = rd_byte(r);
    if (b2 < 0) return -1;
    uint32_t u = r->enc == SRT_UTF16LE ? (uint32_t)(a | b2 << 8) : (uint32_t)(a << 8 | b2);
    if (u >= 0xD800 && u <= 0xDBFF) {             /* a surrogate pair */
      int c = rd_byte(r), d = rd_byte(r);
      if (c < 0 || d < 0) return -1;
      uint32_t lo = r->enc == SRT_UTF16LE ? (uint32_t)(c | d << 8) : (uint32_t)(c << 8 | d);
      if (lo < 0xDC00 || lo > 0xDFFF) return 0xFFFD;
      return (int32_t)(0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00));
    }
    return u >= 0xDC00 && u <= 0xDFFF ? 0xFFFD : (int32_t)u;
  }
  case SRT_UTF8: {
    if (a < 0x80) return a;
    unsigned need = a >= 0xC2 && a <= 0xDF ? 1 : a >= 0xE0 && a <= 0xEF ? 2 : a >= 0xF0 && a <= 0xF4 ? 3 : 0;
    if (!need) return 0xFFFD;
    uint32_t cp = (uint32_t)a & ((1u << (6 - need)) - 1);
    for (unsigned k = 0; k < need; k++) {
      if (r->i >= r->n && r->off >= r->end) return 0xFFFD;
      int c = rd_byte(r);
      if (c < 0) return -1;
      if ((c & 0xC0) != 0x80) { r->i--; return 0xFFFD; }   /* (the byte starts the next one) */
      cp = cp << 6 | (uint32_t)(c & 0x3F);
    }
    if (cp < (need == 1 ? 0x80u : need == 2 ? 0x800u : 0x10000u) || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0xFFFD;
    return (int32_t)cp;
  }
  default:
    return a < 0x80 ? a : cp_table[r->enc - SRT_CP1252][a - 0x80];
  }
}

static unsigned put_utf8(char *o, uint32_t c) {
  if (c < 0x80) { o[0] = (char)c; return 1; }
  if (c < 0x800) { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 63)); return 2; }
  if (c < 0x10000) { o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | (c >> 6 & 63)); o[2] = (char)(0x80 | (c & 63)); return 3; }
  o[0] = (char)(0xF0 | c >> 18); o[1] = (char)(0x80 | (c >> 12 & 63)); o[2] = (char)(0x80 | (c >> 6 & 63)); o[3] = (char)(0x80 | (c & 63));
  return 4;
}

static int letter(char c) { return (c | 32) >= 'a' && (c | 32) <= 'z'; }

/* Tags, \N and entities out of a line (in place); \N becomes '\n'. */
static unsigned clean(char *l, unsigned n) {
  unsigned o = 0;
  for (unsigned i = 0; i < n;) {
    char c = l[i];
    if (c == '<' && i + 1 < n && (letter(l[i + 1]) || l[i + 1] == '/')) {
      unsigned j = i + 1;
      while (j < n && l[j] != '>' && l[j] != '<') j++;
      if (j < n && l[j] == '>') { i = j + 1; continue; }
    }
    if (c == '{' && i + 1 < n && l[i + 1] == '\\') {
      unsigned j = i + 1;
      while (j < n && l[j] != '}') j++;
      if (j < n) { i = j + 1; continue; }
    }
    if (c == '\\' && i + 1 < n && (l[i + 1] == 'N' || l[i + 1] == 'n')) { l[o++] = '\n'; i += 2; continue; }
    if (c == '\\' && i + 1 < n && l[i + 1] == 'h') { l[o++] = ' '; i += 2; continue; }
    if (c == '&') {
      static const char *const ent[6] = {"amp;", "lt;", "gt;", "quot;", "apos;", "nbsp;"};
      static const char rep[6] = {'&', '<', '>', '"', '\'', ' '};
      int hit = 0;
      for (unsigned k = 0; k < 6 && !hit; k++) {
        unsigned m = (unsigned)strlen(ent[k]);
        if (i + 1 + m <= n && !memcmp(l + i + 1, ent[k], m)) { l[o++] = rep[k]; i += 1 + m; hit = 1; }
      }
      if (!hit && i + 2 < n && l[i + 1] == '#') {
        unsigned j = i + 2;
        uint32_t v = 0;
        while (j < n && j < i + 9 && l[j] >= '0' && l[j] <= '9') v = v * 10 + (uint32_t)(l[j++] - '0');
        if (j > i + 2 && j < n && l[j] == ';' && v >= 32 && v <= 0x10FFFF && !(v >= 0xD800 && v <= 0xDFFF)) {
          char t[4];
          unsigned k = put_utf8(t, v);
          if (o + k <= j + 1) { memcpy(l + o, t, k); o += k; i = j + 1; hit = 1; }
        }
      }
      if (hit) continue;
    }
    l[o++] = l[i++];
  }
  return o;
}

static int digits_only(const char *l, unsigned n) {
  if (!n || n > 9) return 0;
  for (unsigned i = 0; i < n; i++) if (l[i] < '0' || l[i] > '9') return 0;
  return 1;
}

/* Appends a cleaned line's parts (split at \N), trimmed, empty ones left out. */
static unsigned emit(char *out, unsigned o, unsigned max, char *l, unsigned n) {
  n = clean(l, n);
  for (unsigned i = 0; i <= n;) {
    unsigned j = i;
    while (j < n && l[j] != '\n') j++;
    unsigned a = i, b = j;
    while (a < b && l[a] == ' ') a++;
    while (b > a && l[b - 1] == ' ') b--;
    if (b > a) {
      unsigned need = (o ? 1 : 0) + (b - a);
      if (o + need + 1 > max) {                   /* (full: as much of the line as fits, whole characters) */
        if (o) out[o++] = '\n';
        while (a < b && o + 1 < max) {
          unsigned k = 1;
          while (a + k < b && (l[a + k] & 0xC0) == 0x80) k++;
          if (o + k + 1 > max) break;
          memcpy(out + o, l + a, k); o += k; a += k;
        }
        return o;
      }
      if (o) out[o++] = '\n';
      memcpy(out + o, l + a, b - a);
      o += b - a;
    }
    i = j + 1;
  }
  return o;
}

#define TEXT_RAW_MAX 4096u   /* a cue's text is read at most this far */
unsigned srt_text(const struct srt_src *s, unsigned enc, uint32_t off, char *out, unsigned max) {
  struct rd r = {.s = s, .enc = enc, .off = off, .end = s->size};
  if (r.end > off + TEXT_RAW_MAX) r.end = off + TEXT_RAW_MAX;
  if (r.end > SRT_MAX_BYTES) r.end = SRT_MAX_BYTES;
  char line[400], num[10];
  unsigned ln = 0, o = 0, nn = 0, lines = 0;
  int32_t c;
  int end = 0, prev_cr = 0;
  if (!max) return 0;
  while (!end) {
    c = rd_cp(&r);
    if (c == '\n' && prev_cr) { prev_cr = 0; continue; }
    prev_cr = c == '\r';
    if (c >= 0 && c != '\n' && c != '\r') {
      if (c == '\t') c = ' ';
      if (c < 0x20 || c == 0xFEFF || c == 0x7F) continue;
      if (ln + 4 < sizeof line) ln += put_utf8(line + ln, (uint32_t)c);
      continue;
    }
    if (c < 0) end = 1;
    /* a whole line */
    line[ln] = 0;
    unsigned a = 0, b = ln;
    while (a < b && line[a] == ' ') a++;
    while (b > a && line[b - 1] == ' ') b--;
    uint32_t t0, t1;
    if (a == b) {                                 /* blank: the end of the text (blanks before it are skipped) */
      if (lines || nn) { if (nn) o = emit(out, o, max, num, nn); break; }
    } else if (srt_timing_line(line, &t0, &t1)) {   /* the next cue (a number line before it is not text) */
      break;
    } else if (digits_only(line + a, b - a) && !nn) {
      memcpy(num, line + a, b - a);
      nn = b - a;
    } else {
      if (nn) { o = emit(out, o, max, num, nn); nn = 0; lines++; }
      o = emit(out, o, max, line + a, b - a);
      lines++;
    }
    ln = 0;
  }
  if (end && nn) o = emit(out, o, max, num, nn);
  out[o < max ? o : max - 1] = 0;
  return o < max ? o : max - 1;
}

/* ---- the cues on screen ---- */
unsigned srt_active(srt_at_fn at, unsigned n, uint32_t max_dur, int32_t t, uint16_t *out, unsigned max, uint32_t *next) {
  unsigned lo = 0, hi = n;
  while (lo < hi) {                              /* the first cue starting after t */
    unsigned mid = (lo + hi) / 2;
    if ((int32_t)srt_start(at(mid)) <= t) lo = mid + 1; else hi = mid;
  }
  uint32_t nx = lo < n ? srt_start(at(lo)) : SRT_NO_CHANGE;
  unsigned k = 0;
  for (unsigned j = lo, scanned = 0; j > 0 && scanned < 2048; scanned++) {
    const struct srt_cue *c = at(--j);
    if ((int64_t)t - (int32_t)srt_start(c) >= (int64_t)max_dur) break;
    if ((int32_t)srt_end(c) > t) {
      if (k < max) out[k++] = (uint16_t)j;
      if (srt_end(c) < nx) nx = srt_end(c);
    }
  }
  for (unsigned i = 0; i < k / 2; i++) { uint16_t x = out[i]; out[i] = out[k - 1 - i]; out[k - 1 - i] = x; }
  *next = nx;
  return k;
}
