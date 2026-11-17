/* Halim Jarrar, 2026. GPL-3.0-or-later.
 * .gbvideo container, format 1.0 (docs/gbvideo-format.md): header, keyframe
 * index and packets. Shared by the GBA player and host/gbvdec.c. A player
 * of format 1.x reads every 1.y file (minor versions only add fields where
 * 1.0 has zeros) and refuses other major versions and unknown video modes. */
#ifndef GBV_FORMAT_H
#define GBV_FORMAT_H
#include <stdint.h>

#define GBV_SECTOR 512
#define GBV_FORMAT_MAJOR 1
#define GBV_FORMAT_MINOR 0
#define GBV_AUDIO_NONE 0
#define GBV_AUDIO_PCM8 1
#define GBV_AUDIO_ADPCM4 2
#define GBV_AUDIO_GAC 3        /* 2.0: gbamp3's GAC v4, one block per packet (gbv_gac.c); the packet header holds its length */
#define GBV_PKT_PAD 0
#define GBV_PKT_I 1
#define GBV_PKT_P 2
#define GBV_PKT_HEADER 8
#define GBV_MAX_PACKET 16384
#define GBV_INDEX_ENTRY 32
#define GBV_MODE_VQ 0       /* gbavideo 1.x: RGB555 codebook (mode 3); refused since 2.0 */
#define GBV_MODE_VQ8 1      /* 2.0: 256-colour palette per I-frame, mode 4 */
#define GBV_FLAG_SKIPPABLE 1   /* header flags: odd frames of each GOP are not references */
#define GBV_PKT_SKIPPABLE 1    /* packet flags (byte 1) */

struct gbv_header {
  uint16_t major, minor, width, height;
  uint32_t fps_num, fps_den, frames;
  uint8_t audio_format, audio_channels, video_mode;
  uint32_t audio_rate, audio_reload;
  uint32_t index_offset, index_count, data_offset, flags;
  uint64_t data_bytes;
  uint32_t max_packet, audio_samples, y_offset, codebook, peak_bytes;
  uint32_t picture_height;     /* lines of picture inside the coded height (240x100 is coded as 104) */
  char encoder[33];
  char title[129];
};

struct gbv_key {               /* one keyframe index entry */
  uint32_t frame, audio_sample;
  uint64_t offset;             /* file offset of the keyframe's packet (sector aligned) */
  int32_t adpcm_pred, adpcm_index;
  uint32_t gop_bytes;          /* from this packet to the next keyframe's */
};

struct gbv_packet {
  unsigned kind, flags, audio_samples, audio_bytes, video_bytes, total;
  const uint8_t *audio, *video;
};

static inline uint32_t gbv_rd16(const uint8_t *p) { return p[0] | p[1] << 8; }
static inline uint32_t gbv_rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static inline uint64_t gbv_rd64(const uint8_t *p) { return gbv_rd32(p) | (uint64_t)gbv_rd32(p + 4) << 32; }

static inline unsigned gbv_audio_bytes(unsigned format, unsigned samples) {
  if (format == GBV_AUDIO_PCM8) return samples;
  if (format == GBV_AUDIO_ADPCM4) return (samples + 1) / 2;
  return 0;
}

/* Returns 0 when the first sector is a header this player understands,
 * else the reason (shown to the user). file_size 0: not checked. */
static inline const char *gbv_parse_header(const uint8_t *s, uint64_t file_size, struct gbv_header *h) {
  static const char magic[8] = {'G', 'B', 'V', 'I', 'D', 'E', 'O', 0};
  for (int i = 0; i < 8; i++)
    if (s[i] != (uint8_t)magic[i]) return "not a .gbvideo file";
  h->major = (uint16_t)gbv_rd16(s + 8); h->minor = (uint16_t)gbv_rd16(s + 10);
  if (h->major != GBV_FORMAT_MAJOR)
    return h->major > GBV_FORMAT_MAJOR ? "made for a newer gbavideo (format version)" : "old draft format: convert it again";
  h->width = (uint16_t)gbv_rd16(s + 12); h->height = (uint16_t)gbv_rd16(s + 14);
  h->fps_num = gbv_rd32(s + 16); h->fps_den = gbv_rd32(s + 20); h->frames = gbv_rd32(s + 24);
  h->audio_format = s[28]; h->audio_channels = s[29]; h->video_mode = s[30];
  h->audio_rate = gbv_rd32(s + 32); h->audio_reload = gbv_rd32(s + 36);
  h->index_offset = gbv_rd32(s + 40); h->index_count = gbv_rd32(s + 44);
  h->data_offset = gbv_rd32(s + 48); h->flags = gbv_rd32(s + 52);
  h->data_bytes = gbv_rd64(s + 56);
  h->max_packet = gbv_rd32(s + 64); h->audio_samples = gbv_rd32(s + 68);
  h->y_offset = gbv_rd16(s + 72); h->codebook = gbv_rd16(s + 74); h->peak_bytes = gbv_rd32(s + 76);
  h->picture_height = gbv_rd16(s + 80);
  for (int i = 0; i < 32; i++) h->encoder[i] = (char)s[96 + i];
  h->encoder[32] = 0;
  for (int i = 0; i < 128; i++) h->title[i] = (char)s[128 + i];
  h->title[128] = 0;
  if (h->video_mode == GBV_MODE_VQ) return "old video: convert it again";
  if (h->video_mode != GBV_MODE_VQ8) return "unsupported video mode";
  if (h->width != 240 || h->height < 8 || h->height > 160 || (h->height & 7)) return "unsupported picture size";
  if (!h->fps_num || !h->fps_den || !h->frames) return "bad frame rate or count";
  if (h->audio_format > GBV_AUDIO_GAC) return "unsupported sound format";
  if (h->audio_format && (h->audio_reload < 256 || h->audio_reload > 65535)) return "bad sound rate";
  if (h->max_packet > GBV_MAX_PACKET) return "packets too large";
  if (h->picture_height > h->height) return "bad picture height";
  if (!h->picture_height) h->picture_height = h->height;
  if (!h->index_count || (h->index_offset & (GBV_SECTOR - 1)) || (h->data_offset & (GBV_SECTOR - 1)) ||
      h->index_offset < GBV_SECTOR || (uint64_t)h->index_offset + (uint64_t)h->index_count * GBV_INDEX_ENTRY > h->data_offset ||
      h->y_offset + h->height > 160)
    return "bad layout";
  if (file_size && (uint64_t)h->data_offset + h->data_bytes > file_size) return "file is truncated";
  return 0;
}

static inline void gbv_parse_key(const uint8_t *e, struct gbv_key *k) {
  k->frame = gbv_rd32(e);
  k->audio_sample = gbv_rd32(e + 4);
  k->offset = gbv_rd64(e + 8);
  k->adpcm_pred = (int16_t)gbv_rd16(e + 16);
  k->adpcm_index = e[18];
  k->gop_bytes = gbv_rd32(e + 20);
}

/* p points at a packet (kind != PAD) whose header and body are in memory. */
static inline void gbv_parse_packet(const uint8_t *p, const struct gbv_header *h, struct gbv_packet *k) {
  k->kind = p[0];
  k->flags = p[1];
  k->audio_samples = gbv_rd16(p + 2);
  if (h->audio_format == GBV_AUDIO_GAC) {          /* u16 video bytes, u16 sound bytes */
    k->video_bytes = gbv_rd16(p + 4);
    k->audio_bytes = gbv_rd16(p + 6);
  } else {
    k->video_bytes = gbv_rd32(p + 4);
    k->audio_bytes = gbv_audio_bytes(h->audio_format, k->audio_samples);
  }
  k->audio = p + GBV_PKT_HEADER;
  k->video = k->audio + ((k->audio_bytes + 3) & ~3u);
  k->total = GBV_PKT_HEADER + ((k->audio_bytes + 3) & ~3u) + ((k->video_bytes + 3) & ~3u);
}

#endif
