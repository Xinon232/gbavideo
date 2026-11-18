/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * Card speed test (built with GBV_SPEEDTEST: python3 app/build.py --speedtest).
 * Reads the largest file in /gbavideo the way the player does (16 sectors at
 * a time) and in other sizes, for a few seconds each, and shows what the
 * card delivers in KiB/s and which peak rate the converter may use. The
 * results also go to /gbavideo/speedtest.txt. Nothing else is written. */
#include <stdint.h>
#include <string.h>
#include "ff.h"
#include "hw.h"
#include "ui.h"
#include "font.h"
#include "text.h"
#include "stats.h"
#include "speedtest.h"

#define SECONDS 4u                    /* per test */
static uint8_t buf[64 * 512] __attribute__((aligned(4)));
static FIL f;
static FILINFO fi;
static char name[300], out[1400];

/* The largest file in /gbavideo (and its first-level folders). */
static int find_file(FSIZE_t *size) {
  static DIR d, d2;
  static char sub[300];
  FSIZE_t best = 0;
  if (f_opendir(&d, "/gbavideo") != FR_OK) return 0;
  while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
    if (fi.fattrib & AM_DIR) {
      if (strlen(fi.fname) > 200) continue;
      char *o = fmt_s(sub, "/gbavideo/");
      fmt_s(o, fi.fname);
      if (f_opendir(&d2, sub) != FR_OK) continue;
      while (f_readdir(&d2, &fi) == FR_OK && fi.fname[0])
        if (!(fi.fattrib & AM_DIR) && fi.fsize > best && strlen(sub) + strlen(fi.fname) < sizeof name - 2) {
          best = fi.fsize;
          char *p = fmt_s(name, sub);
          p = fmt_s(p, "/");
          fmt_s(p, fi.fname);
        }
      f_closedir(&d2);
    } else if (fi.fsize > best && strlen(fi.fname) < sizeof name - 12) {
      best = fi.fsize;
      char *p = fmt_s(name, "/gbavideo/");
      fmt_s(p, fi.fname);
    }
  }
  f_closedir(&d);
  *size = best;
  return best > 0;
}

/* KiB/s reading `sectors` at a time for SECONDS from `start` (wrapping at the
 * end of the file); jump: a seek to another place before every read. */
static uint32_t run(unsigned sectors, FSIZE_t size, FSIZE_t start, int jump, uint32_t *calls) {
  uint32_t t0 = cycles(), bytes = 0, n = 0, rnd = 12345;
  FSIZE_t pos = start - start % 512;
  unsigned len = sectors * 512;
  if (size < len * 2) return 0;
  f_lseek(&f, pos);
  while (cycles() - t0 < SECONDS * CPU_HZ) {
    if (jump) {
      rnd = rnd * 1103515245u + 12345u;
      pos = ((FSIZE_t)(rnd >> 8) * 512u) % (size - len);
      pos -= pos % 512;
      if (f_lseek(&f, pos) != FR_OK) return 0;
    } else if (pos + len > size) {
      pos = 0;
      if (f_lseek(&f, 0) != FR_OK) return 0;
    }
    UINT got = 0;
    if (f_read(&f, buf, len, &got) != FR_OK || got != len) return 0;
    pos += len;
    bytes += len;
    n++;
  }
  uint32_t c = cycles() - t0;
  *calls = n;
  return (uint32_t)((uint64_t)bytes * CPU_HZ / c / 1024u);
}

static void line(char **o, const char *label, uint32_t kib) {
  *o = fmt_s(*o, label);
  *o = kib ? fmt_u(*o, kib) : fmt_s(*o, "failed");
  *o = fmt_s(*o, kib ? " KiB/s\n" : "\n");
}

void speedtest_run(const char *cart) {
  FSIZE_t size = 0;
  for (;;) {
    ui_message("Card speed test", "Looking for a large file\nin /gbavideo ...");
    if (!find_file(&size) || size < 1024u * 1024u) {
      ui_message("Card speed test", "Put a large file (a .gbvideo\nof at least 1 MB) into the\nfolder gbavideo on the card\nand start again.");
      for (;;) halt();
    }
    if (f_open(&f, name, FA_READ) != FR_OK) {
      ui_message("Card speed test", "Cannot open the file.");
      for (;;) halt();
    }
    ui_message("Card speed test", "Reading for about 20 s.\nDo not switch off.");
    uint32_t c16, c4, c64, c1, cj;
    uint32_t k16 = run(16, size, 0, 0, &c16);              /* the player's reads */
    uint32_t k4 = run(4, size, size / 3, 0, &c4);          /* its small reads */
    uint32_t k64 = run(64, size, size / 2, 0, &c64);
    uint32_t k1 = run(1, size, size / 5, 0, &c1);
    uint32_t kj = run(16, size, 0, 1, &cj);                /* 16 sectors at random places (seeking) */
    f_close(&f);
    /* Safe peak rate: the player reads 16 sectors at a time and must leave
     * time for decoding and sound. Calibrated on the emulator's cart models
     * slowed down: at 177 / 195 KiB/s (SuperCard / Omega) a film plays at a
     * peak rate of 104 and stutters at 130 (1.7 times); a fast pan needs more,
     * so the factor is 2.5 (SPEED_FACTOR_X10). Above 200 KiB/s little is gained. */
    uint32_t safe = k16 * 10u / SPEED_FACTOR_X10;
    char *o = out;
    o = fmt_s(o, "Cart: ");
    o = fmt_s(o, cart);
    o = fmt_s(o, "\nFile: ");
    {
      const char *b = name;
      for (const char *p = name; *p; p++) if (*p == '/') b = p + 1;
      unsigned n = strlen(b);
      if (n > 30) { o = fmt_s(o, "..."); b += n - 27; }
      o = fmt_s(o, b);
    }
    o = fmt_s(o, "\n");
    line(&o, "16 sectors (the player): ", k16);
    line(&o, "4 sectors: ", k4);
    line(&o, "64 sectors: ", k64);
    line(&o, "1 sector: ", k1);
    line(&o, "16 sectors, seeking: ", kj);
    o = fmt_s(o, "\nSafe peak rate: ");
    if (safe > 200) o = fmt_s(o, "200 KiB/s or more");
    else { o = fmt_s(o, "about "); o = fmt_u(o, safe); o = fmt_s(o, " KiB/s"); }
    o = fmt_s(o, safe >= 160 ? "\nPeak rate 160: OK\n" : safe >= 104 ? "\nPeak rate 160: too fast, 104: OK\n" : "\nSet a lower peak rate\n");
    o = fmt_s(o, "\nA: test again");
    *o = 0;
    STATS->state = ST_SPEEDTEST_DONE;
    STATS->speed16 = k16;
    STATS->speed4 = k4;
    STATS->speed64 = k64;
    STATS->speed1 = k1;
    STATS->speedj = kj;
    /* the results into /gbavideo/speedtest.txt */
    if (f_open(&f, "/gbavideo/speedtest.txt", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
      UINT w;
      f_write(&f, out, (UINT)(o - out), &w);
      f_close(&f);
    }
    ui_begin();
    ui_header("Card speed test", 0);
    ui_fill(0, 16, 240, 144, 0x7FFF);
    int y = 20;
    for (const char *p = out; *p && y < 156;) {
      static char ln[64];
      unsigned n = 0;
      while (*p && *p != '\n' && n < sizeof ln - 1) ln[n++] = *p++;
      ln[n] = 0;
      if (*p) p++;
      small_draw(6, y, ln, 0);
      y += 9;
    }
    unsigned prev = keys_held();
    for (;;) {
      halt();
      unsigned k = keys_held();
      if ((k & ~prev) & 1u) break;   /* A */
      prev = k;
    }
  }
}
