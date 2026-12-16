/* halimj, 2026. GPL-3.0-or-later.
 * Streaming a .gbvideo file from the card (after the Phase 0 test ROM): an
 * EWRAM ring that is filled with whole sectors (FatFs reads them straight
 * into the ring, 64-bit file offsets, a cluster link map for seeks), a
 * demuxer that runs ahead of the decoder and moves the sound of each packet
 * into the sound ring (decoding ADPCM with the Volume Boost), and contiguous
 * views of packets for the decoder. A packet that wraps around the end of
 * the ring has its wrapped part copied behind the end. */
#include "stream.h"
#include "audio.h"
#include "hw.h"
#include "stats.h"
#include "gbv_gac.h"
#include "cartram.h"

uint8_t ring[RING_SIZE + GBV_MAX_PACKET] __attribute__((aligned(32)));
struct stream st;
static int8_t pcm[2304] __attribute__((aligned(4)));   /* one packet's sound (32768 Hz at 15 fps: 2195): a halves */
static int8_t pcm_b[2304] __attribute__((aligned(4)));  /* b halves */

/* The last packets the demuxer did, to write the sound again (Volume Boost). */
#define HIST 32u
static struct { uint32_t pos, frame, abs; struct gbv_adpcm ad; } hist[HIST];
static unsigned hist_n;

/* 5.5 read-ahead (cartram.h): file bytes [cw_lo, cw_hi) are in the cart RAM
 * (sector multiples). stream_read takes them from there; stream_prefetch
 * adds 4 sectors at a time from the card once less than CW_LOW is left,
 * until CRAM_SIZE is: the card is read in bursts with quiet gaps (about a
 * minute at 60 KiB/s). */
#define CW_LOW (512u * 1024u)
static uint64_t cw_lo, cw_hi;
static unsigned cw_filling;
unsigned stream_from_cram;
static void cw_at(uint64_t at) { cw_lo = cw_hi = at; cw_filling = 0; }

void stream_open(FIL *f, const struct gbv_header *h) {
  st.f = f;
  st.h = h;
  st.fend = (h->data_offset + h->data_bytes + 511u) & ~(uint64_t)511u;
  st.gain = 256;
}

int stream_seek(const struct gbv_key *k) {
  st.wpos = st.dpos = st.mpos = 0;
  st.widx = 0;
  st.mframe = k->frame;
  st.mabs = k->audio_sample;
  st.ad.pred = k->adpcm_pred;
  st.ad.index = k->adpcm_index;
  st.ad.err = 0;
  st.fpos = k->offset;
  st.error = 0;
  hist_n = 0;
  cw_at(k->offset);
  if (k->offset >= st.fend || f_lseek(st.f, (FSIZE_t)k->offset) != FR_OK) { st.error = 98; return 0; }
  return 1;
}

static uint32_t tail(void) { return (int32_t)(st.mpos - st.dpos) < 0 ? st.mpos : st.dpos; }
unsigned stream_free(void) { return RING_SIZE - (st.wpos - tail()); }
unsigned stream_ahead(void) { return st.wpos - st.dpos; }
int stream_eof(void) { return st.fpos >= st.fend; }

/* Reads up to max sectors into the ring (fewer at the ring's end, when the
 * ring is full or at the end of the data). Returns the sectors read. */
unsigned stream_read(unsigned max) {
  unsigned room = stream_free() / 512u;
  unsigned idx = st.widx;
  unsigned to_end = (RING_SIZE - idx) / 512u;
  uint64_t left = (st.fend - st.fpos) / 512u;
  unsigned k = max;
  /* never across a 16-sector (8 KiB) boundary of the file: clusters are at
   * least that big, so one read is one driver command run on one cluster */
  unsigned to16 = 16u - (unsigned)((st.fpos / 512u) & 15u);
  if (k > to16) k = to16;
  if (k > room) k = room;
  if (k > to_end) k = to_end;
  if (k > left) k = (unsigned)left;
  if (!k || st.error) return 0;
  UINT got = 0;
  uint32_t t = cycles();
  FRESULT r = FR_OK;
  stream_from_cram = cram_ok && st.fpos >= cw_lo && st.fpos < cw_hi;
  if (stream_from_cram) {
    if ((uint64_t)k * 512u > cw_hi - st.fpos) k = (unsigned)((cw_hi - st.fpos) / 512u);
    cram_get(ring + idx, (uint32_t)st.fpos, k * 512u);
    got = k * 512u;
    cw_lo = st.fpos + got;
    STATS->cram_hits++;
  } else {
    if (f_tell(st.f) != st.fpos && f_lseek(st.f, (FSIZE_t)st.fpos) != FR_OK) r = FR_INT_ERR;
    if (r == FR_OK) r = f_read(st.f, ring + idx, k * 512u, &got);
    cw_at(st.fpos + got);
  }
  uint32_t c = cycles() - t;
  STATS->read_calls++;
  STATS->bytes_read += got;
  if (c > STATS->read_max) STATS->read_max = c;
  if (r != FR_OK || got == 0) { st.error = r ? r : 99; st.fend = st.fpos; return 0; }
  st.widx += k * 512u;
  if (st.widx == RING_SIZE) st.widx = 0;
  st.wpos += k * 512u;     /* the last sector of the file may be short; the data size is padded */
  st.fpos += k * 512u;
  return k;
}

unsigned stream_prefetch(void) {
  if (!cram_ok || st.error || cw_hi >= st.fend) return 0;
  uint64_t fill = cw_hi - cw_lo;
  if (!cw_filling) { if (fill > CW_LOW) return 0; cw_filling = 1; }
  unsigned k = 4;
  unsigned to16 = 16u - (unsigned)((cw_hi / 512u) & 15u);
  unsigned i = (uint32_t)cw_hi & (CRAM_SIZE - 1);
  if (k > to16) k = to16;
  if ((uint64_t)k * 512u > CRAM_SIZE - fill) k = (unsigned)((CRAM_SIZE - fill) / 512u);
  if ((uint64_t)k * 512u > st.fend - cw_hi) k = (unsigned)((st.fend - cw_hi) / 512u);
  if (k * 512u > CRAM_SIZE - i) k = (CRAM_SIZE - i) / 512u;
  if (!k) { cw_filling = 0; return 0; }
  UINT got = 0;
  if (f_tell(st.f) != cw_hi && f_lseek(st.f, (FSIZE_t)cw_hi) != FR_OK) { cw_filling = 0; return 0; }
  if (f_read(st.f, pcm, k * 512u, &got) != FR_OK || got != k * 512u) { cw_filling = 0; cw_at(st.fpos); return 0; }
  cram_put(i, pcm, got);
  STATS->cram_fills++;
  cw_hi += got;
  if (cw_hi - cw_lo >= CRAM_SIZE || cw_hi >= st.fend) cw_filling = 0;
  return k;
}

const uint8_t *stream_view(uint32_t pos, unsigned len) {
  uint32_t back = st.wpos - pos;               /* 0..RING_SIZE: pos is in the ring */
  unsigned idx = back <= st.widx ? st.widx - back : st.widx + RING_SIZE - back;
  if (idx + len > RING_SIZE) {   /* copy the wrapped part behind the end */
    uint32_t *d = (uint32_t *)(ring + RING_SIZE);
    const uint32_t *s = (const uint32_t *)ring;
    for (unsigned n = (idx + len - RING_SIZE + 3) / 4; n; n--) *d++ = *s++;
  }
  return ring + idx;
}

static void sound_of(const struct gbv_packet *k) {
  const struct gbv_header *h = st.h;
  uint32_t t0 = cycles();
  if (h->audio_format == GBV_AUDIO_PCM8) gbv_pcm_boost((const int8_t *)k->audio, k->audio_samples, pcm, pcm_b, st.gain);
  else if (h->audio_format == GBV_AUDIO_GAC) gbv_gac_decode(k->audio, k->audio_bytes, k->audio_samples, pcm, pcm_b, st.gain, &st.ad.err);
  else gbv_adpcm_decode(&st.ad, k->audio, k->audio_samples, pcm, pcm_b, st.gain);
  uint32_t c = cycles() - t0;
  STATS->snd_packets++;
  STATS->snd_cycles += c;
  if (c > STATS->snd_max) STATS->snd_max = c;
}

int demux_n(unsigned max) {
  const struct gbv_header *h = st.h;
  while (st.mframe < h->frames) {
    if (!max--) return DEMUX_MORE;
    if (!stream_has(st.mpos, GBV_PKT_HEADER)) return DEMUX_NEED_DATA;
    const uint8_t *p = stream_view(st.mpos, GBV_PKT_HEADER);
    if (p[0] == GBV_PKT_PAD) { st.mpos = (st.mpos + 512u) & ~511u; max++; continue; }
    struct gbv_packet k;
    gbv_parse_packet(p, h, &k);
    if (k.audio_samples) {
      if (!stream_has(st.mpos, GBV_PKT_HEADER + k.audio_bytes)) return DEMUX_NEED_DATA;
      if (audio_space() < k.audio_samples + audio_debt || k.audio_samples > sizeof pcm) return DEMUX_FULL;
      unsigned i = hist_n++ % HIST;
      hist[i].pos = st.mpos; hist[i].frame = st.mframe; hist[i].abs = st.mabs; hist[i].ad = st.ad;
      p = stream_view(st.mpos, GBV_PKT_HEADER + k.audio_bytes);
      gbv_parse_packet(p, h, &k);
      sound_of(&k);
      audio_push(pcm, pcm_b, k.audio_samples, st.mabs + k.audio_samples);
    }
    st.mpos += k.total;
    st.mframe++;
    st.mabs += k.audio_samples;
  }
  return DEMUX_FULL;
}

void demux_drop(uint32_t pos, uint32_t frame, unsigned total) {
  const struct gbv_header *h = st.h;
  struct gbv_packet k;
  gbv_parse_packet(stream_view(pos, total), h, &k);
  if (k.audio_samples && k.audio_samples <= sizeof pcm) sound_of(&k);
  STATS->audio_dropped += k.audio_samples;
  st.mpos = pos + total;
  st.mframe = frame + 1;
  st.mabs += k.audio_samples;
  audio_wr_abs = st.mabs;      /* the ring's end is that far on now (its samples were never there) */
}

uint32_t demux_rewind(unsigned ahead) {
  uint32_t want = audio_abs_rd() + ahead;
  unsigned n = hist_n < HIST ? hist_n : HIST;
  int best = -1;
  uint32_t bd = ~0u;
  for (unsigned j = 0; j < n; j++) {   /* the earliest packet after `want` still in the stream ring */
    unsigned i = (hist_n - n + j) % HIST;  /* (after a rewind, older slots may repeat later packets: as good) */
    uint32_t d = hist[i].abs - want;
    if ((int32_t)d < 0 || (int32_t)(hist[i].pos - st.dpos) < 0) continue;   /* too soon / the decoder freed it */
    if (d < bd) { bd = d; best = (int)j; }
  }
  if (best < 0) return audio_wr_abs;
  unsigned i = (hist_n - n + (unsigned)best) % HIST;
  if (!audio_cut(hist[i].abs)) return audio_wr_abs;
  uint32_t from = hist[i].abs;
  st.mpos = hist[i].pos;
  st.mframe = hist[i].frame;
  st.mabs = hist[i].abs;
  st.ad = hist[i].ad;
  hist_n = hist_n - n + (unsigned)best;     /* demux records them again from this slot */
  STATS->boost_rewinds++;
  demux_n(1);                               /* the rest follows in the idle time */
  return from;
}
