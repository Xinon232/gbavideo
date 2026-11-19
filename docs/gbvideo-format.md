# .gbvideo format 1.0

The container of gbavideo's videos, final for version 1. All numbers are
little-endian. `converter/gbvfile.py` (used by `converter/gbvconv.py`)
writes and reads it, `app/src/gbv_format.h` reads it on the GBA and in
`host/gbvdec.c`.

## Versions

The header carries the format version, major 1, minor 0.

- A **minor** version only adds fields in space that is zero in 1.0 (the
  reserved header bytes, the reserved index bytes). A 1.x reader reads
  every 1.y file and ignores what it does not know.
- Anything else is a new **major** version. The player and `gbvconv.py
  --info` refuse other major versions with a message ("made for a newer
  gbavideo", or for the early drafts 0.1 / 0.2 "old draft format: convert
  it again"), as well as unknown video modes and truncated files; the app
  keeps running.

## File layout

```
offset 0              header (one 512-byte sector)
index_offset (512)    keyframe index, 32 bytes per entry, padded to a sector
data_offset           packets, one per frame; every GOP starts on a sector boundary
data_offset+data_bytes padding to the end of the last sector
```

Everything the GBA reads in bulk starts on a 512-byte sector: the player
reads whole sectors straight into its ring buffer (FatFs copies nothing) and
can start at any keyframe from the index. Packets inside a GOP follow each
other without padding (aligning every packet would cost about 5 KiB/s at
20 fps); the GBA reads the stream in sector-aligned 8 KiB pieces anyway.

## Header (sector 0)

| Offset | Type | Field |
|---|---|---|
| 0 | char[8] | magic `GBVIDEO\0` |
| 8 | u16, u16 | format version major (1), minor (0) |
| 12 | u16, u16 | width (240), coded height (8..160, multiple of 8) |
| 16 | u32, u32 | frame rate numerator, denominator (19.91 fps = 262144 / 13167 = 59.7275 / 3) |
| 24 | u32 | frame count |
| 28 | u8 | audio format: 0 none, 1 PCM signed 8-bit, 2 IMA ADPCM 4-bit (one continuous stream), 3 GAC (gbamp3's GAC v4, a block per packet; 2.0) |
| 29 | u8 | channels (1; 0 without audio) |
| 30 | u8 | **video mode**: 1 = VQ8 (gbavideo 2.0: Ausar's codec with a 256-colour palette, GBA mode 4, below); 0 = VQ with RGB555 codebooks (gbavideo 1.x, GBA mode 3: refused since 2.0, "convert it again"). Others reserved |
| 31 | u8 | reserved (0) |
| 32 | u32 | audio rate in Hz (nominal, e.g. 13379, 18157) |
| 36 | u32 | GBA timer reload = round(16777216 / rate) (1254 for 13379 Hz, 924 for 18157 Hz) |
| 40 | u32, u32 | keyframe index offset (sector aligned), number of entries (≥ 1) |
| 48 | u32 | data offset (sector aligned) |
| 52 | u32 | flags: bit 0 = the file has skippable frames |
| 56 | u64 | data size in bytes (files larger than 4 GiB) |
| 64 | u32 | largest packet in bytes (≤ 16384, the player's limit) |
| 68 | u32 | total audio samples |
| 72 | u16 | picture top line on the 160-line screen ((160 − height) / 2, even) |
| 74 | u16 | codebook entries used (≤ 255) |
| 76 | u32 | peak-rate cap the encoder kept, in bytes per window (0: none; see "Peak rate") |
| 80 | u16 | picture lines: the picture inside the coded height, centred (0: all of it; 100 for 240x100) |
| 82 | | reserved (0) |
| 96 | char[32] | encoder name and settings, NUL padded |
| 128 | char[128] | title, UTF-8, NUL padded (optional; the converter puts the input's name) |
| 256 | | reserved (0): room for later metadata (e.g. subtitles) |

Picture sizes the converter makes (`--size`): 240x160 (full screen),
240x136 (16:9) and 240x100 (2.4:1); `auto` (the default since 3.0) with
fit *bars* gives a video wider than 3:2 its own picture height (round(240 ×
height / width), even, 48..160; coded height the next multiple of 8) and
other videos 240x160. The codec works on 8-line strips, so
240x100 is coded as 240x104 with the 100-line picture centred in it (two
black lines above and below, which cost nothing); the header says height
104, top line 28, picture lines 100. The player's per-video *Screen* setting (3.0)
scales the picture lines with the hardware: *Zoom* to the screen's height
(sides cut), *Stretch* to the whole screen, *Fill* stretched at most 1.25
times with the sides cut.

## Keyframe index

One entry per GOP (each starts with an I-frame and its own codebook), in
frame order:

| Offset | Type | Field |
|---|---|---|
| 0 | u32 | frame number |
| 4 | u32 | sound position: the number of samples before this frame |
| 8 | u64 | file offset of the frame's packet (sector aligned) |
| 16 | s16 | IMA ADPCM predictor at that sample (0 without ADPCM) |
| 18 | u8 | IMA ADPCM step index at that sample |
| 19 | u8 | reserved (0) |
| 20 | u32 | GOP size: bytes from this packet to the next keyframe's packet (or the end of the data) |
| 24 | u64 | reserved (0) |

The player does not load the index: it reads the entries it needs from the
card when it seeks (a binary search, one sector cached), so a long film's
index (3600 entries for 2 hours) costs no RAM. A seek starts the stream at
the entry's offset, the sound at its sound position with its ADPCM state.

Mid-GOP I-frames (a P-frame that would be larger than an I-frame) are not in
the index; the player may still restart there (its catch-up, `app/src/play.c`).

## Packets

One packet per frame, 4-byte aligned:

| Offset | Type | Field |
|---|---|---|
| 0 | u8 | kind: 1 I-frame, 2 P-frame; **0 = padding**: skip to the next 512-byte boundary |
| 1 | u8 | flags: bit 0 = **skippable** (not a reference frame) |
| 2 | u16 | audio samples of this frame |
| 4 | u32 | video bytes (audio format 3: u16 video bytes at 4, u16 audio bytes at 6) |
| 8 | | audio payload, padded to 4 bytes |
| | | video payload (the frame, below), padded to 4 bytes |

Sound of frame *n*: the samples from ⌊n·r/f⌋ to ⌊(n+1)·r/f⌋, with *r* the
rate the GBA really plays (16777216 / reload) and *f* the frame rate, so
sound and picture stay locked to the same clock: at 19.91 fps that is
exactly 672 samples (13379 Hz) or 912 (18157 Hz) per frame.

- PCM: one signed byte per sample.
- IMA ADPCM: 4-bit codes, low nibble first (standard IMA / DVI). The whole
  file is **one continuous ADPCM stream** starting from predictor 0, step
  index 0; a packet holds ⌈n/2⌉ bytes (after an odd count the last high
  nibble is unused and the state carries on). The state at each keyframe is
  in the index, so playback can start at any keyframe. (Draft 0.2 started
  every packet with its own 4-byte state.)
- GAC (2.0, `converter/gacv.py`, `app/src/gbv_gac.c`): gbamp3's GAC v4
  codec, one block per packet, so every packet decodes on its own (no state
  in the index: its ADPCM fields are 0). Its size is in the packet header.

  | Offset | Type | Field |
  |---|---|---|
  | 0 | u8 | LPC order *p* (0..8) |
  | 1 | u8 | initial step index (1..63) |
  | 2 | *p* × u8 | reflection coefficient codes (gbamp3's table, turned into the predictor by the step-up recursion) |
  | | u8 | 0, when 2 + *p* is odd |
  | | *p* × s16 | history: the source samples before the packet, newest first |
  | | | bitstream: ⌈n/64⌉ units of two 32-sample subblocks, gbamp3's subblock coding (step change, Huffman table choice, residuals), LSB first in little-endian 16-bit words |

  Samples past *n* (the rest of the last unit) are decoded and dropped. A
  payload of fewer than 2 bytes is silence. The encoder chooses the order
  per packet from its first 2048 samples (orders 1, 2 and 4: the GBA's
  order-4 loop is twice as fast as order 8) and each subblock's step by rate
  and distortion (gbamp3's search, slope 9000, step floor 14): about 9.3
  KiB/s at 32768 Hz, against 16 KiB/s of ADPCM at the same quality. A
  decoder must still take orders up to 8.
- The player plays every format with 9 bits (2.0): each sample, times the
  Volume Boost, is noise shaped to steps of 128 (first-order error
  feedback, gbamp3) and split into two signed bytes a + b for DirectSound A
  and B, both at 100 % on both speakers.

## Peak rate

The converter's `--peak-rate` (default 200 KiB/s since 4.2, 160 from 3.0, 104 before) caps what the player has
to read in any second: in every run of *W* = round(fps) consecutive packets
(about one second: 20 at 19.91 fps), the bytes from the end of the packet
before the run to the end of its last packet (picture, sound, headers and
the sector padding before keyframes) are at most `peak_bytes` = cap × 1024.
It holds across GOP boundaries although GOPs are encoded in parallel: each
GOP assumes that the *W* − 1 packets before it took *p* bytes each, where
*p* = (peak_bytes − largest possible I-frame packet with 511 bytes of
padding) / (*W* − 1), and keeps each of its own last *W* − 1 packets (but
its I-frame) at most *p*; GOPs are at least *W* frames long. Inside a GOP
the window slides over the real packet sizes. (The first drafts restarted a leaky bucket in
every GOP and kept the rewrites after skippable frames whatever the cap
said: 1.2–1.4 times the cap across GOP boundaries, 117 KiB/s on a fast pan
with a cap of 96.)

## Skippable frames

With the converter's `--skippable` (default on), every second frame of a GOP
(GOP positions 1, 3, 5, …) is a non-reference frame and carries packet flag
bit 0. The frame after it is coded against the picture *before* it and
rewrites every 2x2 block the skippable frame changed (or covers it with a
motion strip whose source the skippable frame did not touch). So it decodes
to the same picture whether the skippable frame was decoded and shown or
skipped (checked bit for bit by `gbvdec -k` and the tests). The player may
skip such frames without decoding them: setting "Frame rate: Full / Half /
Auto" (Half: always, Auto: only frames that are already due). The sound of a
skipped frame still plays. The forced rewrites count against the peak rate
like everything else: when they do not fit, the encoder codes the skippable
frame with fewer changes (at last as a repeat of the picture before) and
the frame after it again.

## Video frames (Ausar's bitstream; video mode 1: palette codebooks)

The picture is cut into 2x2 pixel blocks and 4x4 macroblocks (four 2x2
blocks: top-left, top-right, bottom-left, bottom-right). Video mode 1 (since
gbavideo 2.0) shows it in GBA mode 4: 8-bit pixels (palette indices), two
screen buffers that swap at the VBlank. Each I-frame carries a palette of
256 RGB555 colours (index 0: black, the bars and the backdrop) and the
codebook as 4 palette indices per entry, so every pixel of an entry has its
own colour. The encoder still trains the codebook in Ausar's colour space
(YUV 4:2:0 vectors) and then puts the entries' pixels into the palette:

```
Y = (2R + 4G + B) / 7     Cb = (-R - 2G + 3B) / 7     Cr = (2.5R - 2G - 0.5B) / 7
R = Y + 2Cr               G = Y - (Cb >> 1) - Cr       B = Y + 2Cb      (clamped 0..255, then >> 3)
```

### I-frame

```
u8  0
256 x u16 RGB555                                   palette (entry 0: black)
256 x { u8 p00, p01, p10, p11 }                    codebook: palette indices (entry 255 unused)
for each 4x4 block, rows top to bottom, left to right:
    u8 0xFF, u8 e          colour block: entry e, each Y of it fills a 2x2 quarter
  | u8 e0, e1, e2, e3      four 2x2 blocks (entries 0..254)
```

The palette is loaded at the VBlank that shows the I-frame (the picture
before it keeps its palette until then). Video mode 0 (1.x) had
`256 x { u8 Y00, Y01, Y10, Y11; s8 Cb; s8 Cr }` here instead, converted to
RGB555 by the GBA.

### P-frame

```
u8  1
motion compensation (8x8 blocks, 64-line zones):
  u8 zone bitmap (bit z: lines 64z..64z+63)
  per zone set: u8 strips, then strips x { u8 first block in zone (row*30+col), u8 vector ((dy+7)<<4 | (dx+7)), u8 blocks }
     a strip copies 8 lines x 8*blocks pixels from the previous picture, moved by (dx, dy), -7..7
     (video mode 1: dx even, the GBA's VRAM takes 16-bit writes)
u16 detail zone bitmap, u16 colour zone bitmap (bit z: lines 16z..16z+15)
per detail zone:
  u16 4-bit segment bitmap; per segment s set: segment(bits 4, entries 16s..16s+15)
  u8  6-bit segment bitmap; per segment s set: segment(bits 6, entries 64s..64s+63)
  segment(bits 8, entries 0..255)                     always present (count may be 0)
per colour zone:
  u8 n, then n x { u8 block in zone (row*60+col), u8 entry }    4x4 colour blocks
segment(bits):
  u8 n (4x4 blocks)
  pairs: u8 bitmap (low nibble: first block's 2x2 blocks to update, high: second), u8 block, u8 block
  odd last: u8 bitmap, u8 block
  then the entries of the updated 2x2 blocks, `bits` each, LSB first, padded to a byte
```

Motion compensation reads the picture as it was on screen (the GBA reads it
from the buffer on screen) and runs first; the block updates then write over
it. The GBA decodes into the hidden buffer, which first gets the 16-line
zones in which it differs from the shown one (VRAM to VRAM).

## Encoder (`converter/gbvconv.py`)

A numpy re-implementation of Ausar's encoder, same bitstream. Kept: the
colour space, YUV 4:2:0 2x2 vectors, weighted k-means codebook per GOP
trained on the blocks that change (I-frame blocks weight 3, colour-block
vectors weight 4), entries sorted by use so the 4/6-bit segments reach the
common ones, the flatness test for colour blocks with a fall-back to detail
blocks, ±7-pixel motion compensation of 8x8 blocks accepted only when it
leaves ≤ 6 of 16 blocks to update and saves ≥ 2, strips of equal vectors,
the "P-frame becomes I-frame" rule (70 % of blocks).

Changed:

- **Closed loop.** The encoder keeps the picture the decoder will show and
  decides against it: a 2x2 block is updated when the best codebook entry
  lowers its squared error (Y and chroma, sum over the 4 pixels) by more
  than `threshold` (the quality knob). Ausar compared against the previous
  source frame; deciding against the decoded picture removes drift and makes
  the encoder's picture equal the decoder's bit for bit.
- **Segment choice with slack.** A 4x4 block may use a 4- or 6-bit segment
  when its best entries inside one segment cost at most `seg_slack ×
  threshold` more error per updated block than the best entries overall
  (Ausar: only when the best entries already fall into one segment).
- **Motion search** is a full search of all 225 vectors on the luma of the
  decoded picture (Ausar: diamond search on 2x2 block averages, whose vectors
  did not match the decoder's pixel copy), with odd horizontal vectors
  allowed (the decoder copies 16-bit units).
- **GOPs** end at the keyframe interval (`--keyint`, default 4 s, 2 s before 1.3; a GOP that reaches it ends where the picture changes most in its second half) or at a
  scene cut: a mean |ΔY| above 28 that is also 3 times the recent average
  change (so a zoom or a fast pan, which change every frame evenly, do not
  cut a GOP every few frames), at least one second after the last keyframe.
- **Peak-rate cap** (`--peak-rate KiB/s`, default 200): see "Peak rate"
  above. A frame that does not fit its room is an I-frame only if one fits;
  otherwise it becomes a P-frame that updates only the 4x4 blocks with the
  largest error gain that fit — the rest are refined by the following
  frames. This is the first quality knob to turn when a cart cannot read
  fast enough.
- A P-frame larger than the I-frame of the same picture is sent as an
  I-frame.
- k-means in numpy (k-means++ seeding, 12 Lloyd iterations on up to 20000
  weighted vectors) instead of scikit-learn; no numba, no OpenCV.

Quality presets (`--quality`): threshold 320 / 160 / 72 for low / medium /
high, with matching segment and colour-block slack.
