/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * Host decoder for .gbvideo files: the GBA player's decoder (app/src/
 * gbv_decoder.c, built with -DGBV_HOST) and sound decoder on a PC. Pictures
 * are written as the GBA shows them: palette indices through the palette.
 *
 *   gbvdec FILE.gbvideo [-o frames.raw] [-f rgb555|rgb24] [-c] [-a audio.raw] [-n N] [-S FRAME] [-q] [-s] [-k]
 *
 * -o writes every decoded frame (240 x 160 as the GBA shows it, letterbox
 * bars black; rgb24 is the GBA's 5-bit colour scaled by 255/31; -c: only
 * the 240 x height picture, without the bars); -a writes the sound as
 * signed 16-bit mono (little-endian) at the file's rate: the 9-bit samples
 * the GBA plays (a + b of DirectSound A and B) times 128.
 * -S FRAME starts like the player after a seek: at the last keyframe at or
 * before FRAME, with the sound position and ADPCM state from the index (the
 * first line printed is "start FRAME AUDIO_SAMPLE"). -n N stops after N
 * frames. -s skips the skippable frames (the player's "Half"; the previous
 * picture is written in their place). -k checks skippable frames: a second
 * picture is decoded with them skipped, and after every reference frame both
 * pictures must be equal. The file is read packet by packet (files larger
 * than 4 GiB work). Every keyframe met is checked against the index (offset,
 * sector alignment, sound position, ADPCM state, GOP size). Prints one line
 * per error; exit 0 when every packet decoded and used exactly its bytes. */
#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "gbv_decoder.h"
#include "gbv_format.h"
#include "gbv_audio.h"
#include "gbv_gac.h"

static FILE *f;
static uint8_t buf[GBV_MAX_PACKET + 64] __attribute__((aligned(4)));

static int read_at(uint64_t off, void *dst, size_t n) {
  if (fseeko(f, (off_t)off, SEEK_SET)) return 0;
  size_t got = fread(dst, 1, n, f);
  memset((uint8_t *)dst + got, 0, n - got);
  return got == n;
}

int main(int argc, char **argv) {
  const char *in = 0, *out = 0, *aout = 0, *fmt = "rgb555";
  long limit = -1, start = -1;
  int quiet = 0, crop = 0, skip = 0, check = 0;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
    else if (!strcmp(argv[i], "-a") && i + 1 < argc) aout = argv[++i];
    else if (!strcmp(argv[i], "-f") && i + 1 < argc) fmt = argv[++i];
    else if (!strcmp(argv[i], "-n") && i + 1 < argc) limit = strtol(argv[++i], 0, 0);
    else if (!strcmp(argv[i], "-S") && i + 1 < argc) start = strtol(argv[++i], 0, 0);
    else if (!strcmp(argv[i], "-q")) quiet = 1;
    else if (!strcmp(argv[i], "-c")) crop = 1;
    else if (!strcmp(argv[i], "-s")) skip = 1;
    else if (!strcmp(argv[i], "-k")) check = 1;
    else in = argv[i];
  }
  if (!in) { fprintf(stderr, "usage: gbvdec FILE [-o OUT] [-f rgb555|rgb24] [-c] [-a AUDIO] [-n N] [-S FRAME] [-q] [-s] [-k]\n"); return 2; }
  f = fopen(in, "rb");
  if (!f) { perror(in); return 2; }
  fseeko(f, 0, SEEK_END);
  uint64_t size = (uint64_t)ftello(f);
  uint8_t sector[512];
  if (!read_at(0, sector, 512)) { fprintf(stderr, "%s: too short\n", in); return 1; }
  struct gbv_header h;
  const char *err = gbv_parse_header(sector, size, &h);
  if (err) { fprintf(stderr, "%s: %s\n", in, err); return 1; }
  struct gbv_key *keys = calloc(h.index_count, sizeof *keys);
  uint8_t *ix = malloc((size_t)h.index_count * GBV_INDEX_ENTRY);
  if (!read_at(h.index_offset, ix, (size_t)h.index_count * GBV_INDEX_ENTRY)) { fprintf(stderr, "%s: index truncated\n", in); return 1; }
  for (uint32_t i = 0; i < h.index_count; i++) gbv_parse_key(ix + i * GBV_INDEX_ENTRY, &keys[i]);
  if (!quiet)
    printf("%s: format %u.%u, 240x%u, %u frames, %u/%u fps, audio %u at %u Hz, %u keyframes, data %llu bytes, max packet %u\n",
           in, h.major, h.minor, h.height, h.frames, h.fps_num, h.fps_den, h.audio_format, h.audio_rate, h.index_count,
           (unsigned long long)h.data_bytes, h.max_packet);
  FILE *fo = out ? fopen(out, "wb") : 0, *fa = aout ? fopen(aout, "wb") : 0;
  /* (mode 4: palette indices; the palette of the frame decoded last) */
  static uint8_t fb[GBV_WIDTH * GBV_MAX_HEIGHT] __attribute__((aligned(4)));
  static uint8_t shown[GBV_WIDTH * GBV_MAX_HEIGHT] __attribute__((aligned(4)));
  static uint8_t fb2[GBV_WIDTH * GBV_MAX_HEIGHT] __attribute__((aligned(4)));   /* -k: skipping path */
  static uint8_t shown2[GBV_WIDTH * GBV_MAX_HEIGHT] __attribute__((aligned(4)));
  uint32_t skipped = 0, compared = 0;
  static uint16_t screen[240 * 160];
  static uint8_t rgb[240 * 160 * 3];
  static int8_t pcm[65536], pcm_b[65536];
  gbv_dec_init(h.height);
  uint64_t p = h.data_offset, end = h.data_offset + h.data_bytes;
  uint32_t frame = 0, errors = 0, k = 0, decoded = 0;
  uint64_t audio_samples = 0, audio_pos = 0;
  struct gbv_adpcm ad = {0, 0, 0};
  if (start >= 0) {
    k = 0;
    while (k + 1 < h.index_count && keys[k + 1].frame <= (uint32_t)start) k++;
    p = keys[k].offset;
    frame = keys[k].frame;
    audio_pos = keys[k].audio_sample;
    ad.pred = keys[k].adpcm_pred;
    ad.index = keys[k].adpcm_index;
    ad.err = 0;
    printf("start %u %llu\n", frame, (unsigned long long)audio_pos);
  }
  uint64_t gop_start = 0;
  while (frame < h.frames && p + 8 <= end && (limit < 0 || decoded < (uint32_t)limit)) {
    if (!read_at(p, buf, 8)) { printf("frame %u: read error\n", frame); errors++; break; }
    if (buf[0] == GBV_PKT_PAD) { p = (p + 512) & ~(uint64_t)511; continue; }
    if (k < h.index_count && keys[k].frame == frame) {
      if (k && keys[k - 1].gop_bytes != p - gop_start && start < 0) { printf("keyframe %u: GOP bytes %u, really %llu\n", k - 1, keys[k - 1].gop_bytes, (unsigned long long)(p - gop_start)); errors++; }
      if (keys[k].offset != p) { printf("frame %u: index offset %llu, packet at %llu\n", frame, (unsigned long long)keys[k].offset, (unsigned long long)p); errors++; }
      if (p & 511) { printf("frame %u: keyframe not sector aligned\n", frame); errors++; }
      if (buf[0] != GBV_PKT_I) { printf("frame %u: keyframe is not an I-frame\n", frame); errors++; }
      if (keys[k].audio_sample != audio_pos) { printf("frame %u: index sound position %u, really %llu\n", frame, keys[k].audio_sample, (unsigned long long)audio_pos); errors++; }
      if (h.audio_format == GBV_AUDIO_ADPCM4 && (keys[k].adpcm_pred != ad.pred || keys[k].adpcm_index != ad.index)) {
        printf("frame %u: index ADPCM state %d/%d, really %d/%d\n", frame, keys[k].adpcm_pred, keys[k].adpcm_index, (int)ad.pred, (int)ad.index);
        errors++;
      }
      gop_start = p;
      k++;
    }
    struct gbv_packet pkt;
    gbv_parse_packet(buf, &h, &pkt);
    if (pkt.total > GBV_MAX_PACKET || pkt.total > h.max_packet || p + pkt.total > end) { printf("frame %u: bad packet size %u\n", frame, pkt.total); errors++; break; }
    if (!read_at(p, buf, pkt.total)) { printf("frame %u: read error\n", frame); errors++; break; }
    gbv_parse_packet(buf, &h, &pkt);
    if (pkt.kind != GBV_PKT_I && pkt.kind != GBV_PKT_P) { printf("frame %u: bad packet kind %u\n", frame, pkt.kind); errors++; break; }
    if (pkt.audio_samples) {
      if (h.audio_format == GBV_AUDIO_PCM8) gbv_pcm_boost((const int8_t *)pkt.audio, pkt.audio_samples, pcm, pcm_b, 256);
      else if (h.audio_format == GBV_AUDIO_ADPCM4) gbv_adpcm_decode(&ad, pkt.audio, pkt.audio_samples, pcm, pcm_b, 256);
      else if (h.audio_format == GBV_AUDIO_GAC) gbv_gac_decode(pkt.audio, pkt.audio_bytes, pkt.audio_samples, pcm, pcm_b, 256, &ad.err);
      if (fa)
        for (unsigned i = 0; i < pkt.audio_samples; i++) {
          int v = (pcm[i] + pcm_b[i]) * 128;
          fputc(v & 255, fa);
          fputc((v >> 8) & 255, fa);
        }
      audio_samples += pkt.audio_samples;
      audio_pos += pkt.audio_samples;
    }
    int skippable = (pkt.flags & GBV_PKT_SKIPPABLE) != 0;
    if (skippable && skip) {
      skipped++;                                        /* fb keeps the previous picture */
    } else {
      const uint8_t *e = gbv_dec_frame(pkt.video, fb, shown);
      if (!e || (uint32_t)(e - pkt.video) != pkt.video_bytes) {
        printf("frame %u: decoder used %ld of %u bytes\n", frame, e ? (long)(e - pkt.video) : -1L, pkt.video_bytes);
        errors++;
      }
      memcpy(shown, fb, GBV_WIDTH * h.height);
    }
    if (check) {
      if (skippable) skipped++;
      else {
        gbv_dec_frame(pkt.video, fb2, shown2);
        memcpy(shown2, fb2, GBV_WIDTH * h.height);
        compared++;
        if (memcmp(fb2, fb, GBV_WIDTH * h.height)) { printf("frame %u: differs when skippable frames are skipped\n", frame); errors++; }
      }
    }
    if (fo) {
      memset(screen, 0, sizeof screen);                 /* (the bars: black) */
      uint16_t *dst = screen + (crop ? 0 : h.y_offset * 240);
      for (unsigned i = 0; i < GBV_WIDTH * h.height; i++) dst[i] = gbv_palette[fb[i]];
      int npx = crop ? 240 * h.height : 240 * 160;
      if (!strcmp(fmt, "rgb24")) {
        for (int i = 0; i < npx; i++) {
          unsigned c = screen[i];
          rgb[i * 3] = (uint8_t)((c & 31) * 255 / 31);
          rgb[i * 3 + 1] = (uint8_t)(((c >> 5) & 31) * 255 / 31);
          rgb[i * 3 + 2] = (uint8_t)(((c >> 10) & 31) * 255 / 31);
        }
        fwrite(rgb, 1, (size_t)npx * 3, fo);
      } else {
        fwrite(screen, 2, (size_t)npx, fo);
      }
    }
    p += pkt.total;
    frame++;
    decoded++;
  }
  int whole = limit < 0 && start < 0;
  if (whole && frame != h.frames) { printf("decoded %u of %u frames\n", frame, h.frames); errors++; }
  if (whole && k != h.index_count) { printf("found %u of %u keyframes\n", k, h.index_count); errors++; }
  if (whole && k && keys[k - 1].gop_bytes != p - gop_start) {
    printf("last keyframe: GOP bytes %u, really %llu\n", keys[k - 1].gop_bytes, (unsigned long long)(p - gop_start));
    errors++;
  }
  if (whole && h.audio_format && audio_samples != h.audio_samples) { printf("audio %llu of %u samples\n", (unsigned long long)audio_samples, h.audio_samples); errors++; }
  if (!quiet) printf("decoded %u frames (%u skippable skipped, %u compared), %llu audio samples, %u errors\n", decoded, skipped, compared,
                     (unsigned long long)audio_samples, errors);
  if (fo) fclose(fo);
  if (fa) fclose(fa);
  fclose(f);
  return errors ? 1 : 0;
}
