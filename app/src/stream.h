/* halimj, 2026. GPL-3.0-or-later. Card streaming and demuxing. */
#ifndef GBV_STREAM_H
#define GBV_STREAM_H
#include <stdint.h>
#include "ff.h"
#include "gbv_format.h"
#include "gbv_audio.h"

#ifndef RING_KIB
#define RING_KIB 96u
#endif
#define RING_SIZE (RING_KIB * 1024u)   /* a multiple of 8 KiB (not a power of two) */

/* Positions are bytes from the keyframe the stream started at (they wrap
 * modulo 2^32; only differences are compared). The ring index of a position
 * is found from the write position's (widx), which the reads keep. */
struct stream {
  FIL *f;
  const struct gbv_header *h;
  uint64_t fpos;      /* file offset of the next card read */
  uint64_t fend;      /* end of the data area, padded to a sector */
  uint32_t wpos;      /* bytes read so far */
  uint32_t widx;      /* ring index of wpos */
  uint32_t dpos;      /* next packet for the decoder (everything before it is free) */
  uint32_t mpos;      /* next packet for the demuxer */
  uint32_t mframe;    /* frame number of that packet */
  uint32_t mabs;      /* sound position of its first sample */
  struct gbv_adpcm ad;   /* ADPCM state there */
  int gain;           /* Volume Boost gain, Q8 */
  unsigned error;
};
extern struct stream st;
extern uint8_t ring[];

void stream_open(FIL *f, const struct gbv_header *h);
/* Restarts at a keyframe: card position, demuxer, ADPCM state. 0 on error. */
int stream_seek(const struct gbv_key *k);
unsigned stream_read(unsigned max_sectors);
/* 5.5: up to 4 sectors from the card into the cart RAM read-ahead (cartram.h); 0: none due */
unsigned stream_prefetch(void);
extern unsigned stream_from_cram;   /* the last stream_read came from the cart RAM */
unsigned stream_free(void);
unsigned stream_ahead(void);      /* bytes read ahead of the decoder */
int stream_eof(void);
static inline int stream_has(uint32_t pos, unsigned len) { return (int32_t)(st.wpos - pos) >= (int32_t)len; }
const uint8_t *stream_view(uint32_t pos, unsigned len);
/* Moves the sound of the packets the demuxer has not done yet into the
 * sound ring, as far as the data read and the ring's room allow, at most
 * `max` packets (the work is spread over the idle time). Returns
 * DEMUX_NEED_DATA when it stopped for want of card data, DEMUX_MORE at the
 * packet limit, DEMUX_FULL for want of ring room (or at the end). */
enum { DEMUX_FULL, DEMUX_NEED_DATA, DEMUX_MORE };
int demux_n(unsigned max);
static inline int demux(void) { return demux_n(4); }
/* The decoder is at the packet at pos (frame) before the demuxer: its sound
 * is decoded (the ADPCM state runs on) and dropped. */
void demux_drop(uint32_t pos, uint32_t frame, unsigned total);
/* Volume Boost changed: writes the sound ring again with the new gain from
 * the first packet that is still in the stream ring and starts at least
 * `ahead` samples after the read position. Returns where the new gain
 * starts (the end of the sound ring when nothing could be written again). */
uint32_t demux_rewind(unsigned ahead);
#endif
