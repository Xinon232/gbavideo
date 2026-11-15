# gbavideo 1.2

## Files

| File | What |
|---|---|
| `gbavideo.gba` | The ROM (SuperCard SD, EZ-Flash Omega / Omega DE, EverDrive GBA) |
| `gbvideo-converter-1.2-windows-x64.zip` | The converter for Windows 10 / 11 (64-bit) |
| `gbvideo-converter-1.2-linux-x86_64.tar.gz` | The converter for Linux x86-64 (glibc 2.35 or newer) |
| `ffmpeg-9.0.2-dav1d-1.5.4-source.tar.gz` | The source of the FFmpeg in the converter packages (also inside them) |
| `gbavideo-full-controls.pdf` | The instruction manual |

## Fixes

- **Sound and picture stay in step.** Two causes of the sound drifting away
  from the picture (and the subtitles) in long films, worse after seeking:
  - Player: when interrupts were off for a while during card reads (a card
    driver, the EZ-Flash Omega's kernel, a slow card), the sound refills
    that should have come meanwhile were lost and the sound fell behind for
    good, more with every read. The player now notices lost refills (by the
    cycle counter) and skips the same samples, so the sound stays in step.
  - Converter: the sound was taken sample by sample and its timestamps were
    ignored, so a hole in a film's sound (common after cuts or damaged
    frames) moved all the rest of it, and a picture that starts later than
    the sound was put at the start. Now sound and pictures are placed by
    the source's timestamps (holes filled with silence, a late picture held
    from the start), and the sound keeps the GBA's exact clock.
  Measured: a 1-hour film with 40 seeks stays within one picture (50 ms)
  all the way; a film with a 1-second hole in its sound was 1 s off after
  it, now within one picture. **Convert your videos again** to get the
  converter fix.
- **Better sound.** The converter's default sound rate is now 32768 Hz (was
  18157 Hz), the GBA sound output's own rate: clearer and without the
  dullness above 9 kHz. The player turns the sound into the GBA's 8 bits
  with noise shaping, as gbamp3 does (about 10 dB less hiss below 2 kHz).
  Older files play as before.
- **The D-pad turns with the picture.** With Angle 90° right, 90° left or
  upside down, left / right / up / down are those of the picture as you see
  it (Right seeks forward, Up raises the Volume Boost).
- **The time while paused**: "Pause  12:34 / 1:58:20" (the picture's time
  and the video's length), also after a seek while paused.

# gbavideo 1.1

## Files

| File | What |
|---|---|
| `gbavideo.gba` | The ROM (SuperCard SD, EZ-Flash Omega / Omega DE, EverDrive GBA) |
| `gbvideo-converter-1.1-windows-x64.zip` | The converter for Windows 10 / 11 (64-bit) |
| `gbvideo-converter-1.1-linux-x86_64.tar.gz` | The converter for Linux x86-64 (glibc 2.35 or newer) |
| `ffmpeg-9.0.2-dav1d-1.5.4-source.tar.gz` | The source of the FFmpeg in the converter packages (also inside them) |
| `gbavideo-full-controls.pdf` | The instruction manual |

## Changes

- Converter: a **24 fps** frame rate (23.89 fps, the GBA's 59.73 Hz / 2.5):
  films made at 24 fps keep every picture, each shown for 2 and 3 refreshes
  in turn. 20 fps stays the default.
- Converter: **Reset settings to default** sets the selected video's
  settings (and those of videos added later) back to the defaults.
- Player: subtitle timing in steps of **1 s and 100 ms** (*Timing +1 s /
  -1 s / +100 ms / -100 ms*; it was 10 ms). Timings saved by 1.0 are kept.

# gbavideo 1.0

The first release: a video player for the Game Boy Advance and the PC
converter for its videos.

## Files

| File | What |
|---|---|
| `gbavideo.gba` | The ROM (SuperCard SD, EZ-Flash Omega / Omega DE, EverDrive GBA) |
| `gbvideo-converter-1.0-windows-x64.zip` | The converter for Windows 10 / 11 (64-bit) |
| `gbvideo-converter-1.0-linux-x86_64.tar.gz` | The converter for Linux x86-64 (glibc 2.35 or newer) |
| `ffmpeg-9.0.2-dav1d-1.5.4-source.tar.gz` | The source of the FFmpeg in the converter packages (also inside them) |
| `gbavideo-full-controls.pdf` | The instruction manual |

## The player

- Streams `.gbvideo` files from `/gbavideo` on the SD card (FAT32 and
  exFAT, cards up to 2 TiB, files over 4 GiB): 240x160, 240x136 or
  240x100 pictures at 15, 20 or 30 fps (20 recommended), mono IMA ADPCM or
  PCM sound.
- File list with folders, long names scrolling, bookmark times; bookmarks
  with START, *Play from save* / *Play from beginning*.
- Seeking by a step of 1 s to 30 min (holding repeats), pause, Volume Boost
  up to +9 dB, the sound kept going when the card is slow for a moment.
- The SELECT menu: back to the list with or without a bookmark, the angle
  (normal, 90° right, 90° left, upside down), subtitles, the seek step.
- `.srt` subtitles read from the card as they are: UTF-8, UTF-16,
  Windows-1252 / 1250 / 1251; tags left out; broken files read as well as
  they can be; up to 3200 cues. Linked by name or imported from anywhere on
  the card; on / off and timing per video; three sizes, top or bottom,
  border, bars or half-transparent bars; turned with the angle; in the
  black bar of widescreen videos.
- Lock with the screen off (sound only) or on; sleep in the list, in the
  menus and when locked while paused; START held 1 s wakes or unlocks.
- Settings: Lock, subtitle size / position / style, Seek step, Frame rate
  (Full / Half / Auto), Widescreen videos (Original / Zoom), Volume Boost,
  About. Settings, bookmarks and subtitle links are saved in two copies
  (power-cut safe).

## The converter

- Windows and Linux; a window and a command line (`gbvconv`) that make the
  same file.
- The window: a queue of videos, the source and the GBA screen side by side
  with a timeline, trimming, an encoded preview, every setting, the size
  estimate, batch conversion with progress, time left and cancel; the
  `.srt` with the video's name copied along.
- Reads anything FFmpeg reads. The packages bundle FFmpeg 9.0.2 with dav1d
  1.5.4 (AV1), built from source as an LGPL build; its source is in the
  package (`LICENSES/FFmpeg-source/`) and on the release page.

## Known limits

- Tested on emulator models of the three carts; reports from real hardware
  are welcome.
- Subtitles: Latin, Greek and Cyrillic; Chinese, Japanese and Korean are not
  drawn, Arabic and Hebrew without joining or right-to-left order.
- The converter's programs are not signed (Windows SmartScreen warns once).

## Licence

GPL-3.0-or-later, © 2026 Halim Jarrar, no warranty. Source:
github.com/Xinon232/gbavideo. Credits: Ausar's GBA Video Player (GPL-3.0),
GBA Video Studio (GPL-3.0), SuperFW (GPL-3.0-or-later), krikzz's EverDrive
code (MIT), gbaSD, FatFs, UNSCII and GNU Unifont fonts, FFmpeg (LGPL) and
Qt (LGPL) in the converter; see NOTICES.md.
