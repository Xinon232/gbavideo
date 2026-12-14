# gbavideo 5.4

halimj.itch.io

A video and music player for the Game Boy Advance. It plays videos streamed from the
SD card of a **SuperCard SD**, **EZ-Flash Omega** (also the Definitive
Edition) or **EverDrive GBA**: full-screen pictures at 24 frames per second
(15 or 20 if you like) with mono sound, from cards with FAT32 or exFAT up to
2 TiB, files larger than 4 GiB included. The videos are converted on a PC
(Windows, Linux or macOS) with the **GBA Video Converter**, which comes with it.
It also plays **songs**: `.mp3` files and gbamp3's `.gac` files (stereo GAC in stereo),
with the same keys, menu and settings (5.0, stereo 5.1).

- A file list of the `/gbavideo` folder with sub-folders (videos and
  songs); bookmarks
  (START), resumed with *Play from save*.
- Seeking by 1 s to 30 min, pause, Volume Boost, a lock with the screen off
  (sound only) or on, sleep.
- `.srt` subtitles read from the card as they are (UTF-8, UTF-16, Windows
  code pages; Latin, Greek, Cyrillic, Chinese, Japanese, Korean and Arabic),
  in three styles, at the top
  or bottom, with a timing offset; any `.srt` on the card can be linked.
- Four screen angles (normal, sideways both ways, upside down); widescreen
  videos with their bars, zoomed, stretched or filled (per video); default
  settings for new videos; a frame rate setting for slow scenes.
- The converter: a window without settings for videos and music (a list,
  a preview of the GBA screen, trimming, where the files go), and the same
  video conversion on the command line.

The instruction manual with every screen and key is
[`gbavideo-full-controls.pdf`](gbavideo-full-controls.pdf).

## Install

1. **The ROM**: download `gbavideo.gba` from the release and copy it to the
   SD card. Start it from the cart's menu (on an EZ-Flash Omega from the SD
   card, not from NOR).
2. **The converter**: download the archive for your PC from the release and
   unpack it:

   | System | Archive | Start |
   |---|---|---|
   | Windows 10 / 11, 64-bit | `gbvideo-converter-5.0-windows-x64.zip` | `gbvideo-converter.exe` |
   | Linux x86-64 (glibc 2.35 or newer) | `gbvideo-converter-5.0-linux-x86_64.zip` | `./gbvideo-converter` |
   | macOS 12 or newer, Apple Silicon | `gbvideo-converter-5.0-macos-arm64.zip` | `gbvideo-converter.app` |
   | macOS 12 or newer, Intel | `gbvideo-converter-5.0-macos-x64.zip` | `gbvideo-converter.app` |

   Nothing else needs to be installed. Windows may warn the first time
   because the program is not signed (*More info* > *Run anyway*). On Linux,
   if the window does not open: `sudo apt install libxcb-cursor0
   libxkbcommon-x11-0 libegl1`.

## Quick start

1. Open the converter, **Add files…** (videos and music) and **Convert
   all**. Each video becomes a `.gbvideo` file next to it, each music file
   a `.gac` song.
2. Make a folder `gbavideo` at the root of the SD card and copy the
   `.gbvideo` and `.gac` files into it (and a `.srt` with a video's name
   for subtitles).
3. Start `gbavideo.gba`, choose a video, press **A**. Songs (`.mp3`,
   `.gac`) can be copied into the same folder as they are.

| Key | File list | Playback |
|---|---|---|
| A | open a folder / play | pause / play |
| B | up a folder | |
| Up / Down | choose | Volume Boost (when on in Settings) |
| Left / Right | page | seek (hold: repeats) |
| START | | save a bookmark |
| SELECT | Settings | menu: angle, subtitles, seek step, back to the list |
| L+R | sleep | lock (hold START 1 s to unlock or wake) |

The converter's command line does the same as the window:

```sh
gbvconv film.mkv film.gbvideo                    # the defaults: auto size, 30 fps, medium quality, peak 200 KiB/s
gbvconv film.mkv film.gbvideo --size 240x136 --quality high
gbvconv --info film.gbvideo
```

More in the manual and in [`docs/converter.md`](docs/converter.md).

## Build

The ROM, with devkitARM (devkitPro) and Python 3:

```sh
git clone https://github.com/Xinon232/gbavideo
cd gbavideo
git submodule update --init                      # gbaSD (SD card drivers and FatFs)
export DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM
python3 app/build.py                             # app/build/gbavideo.gba
```

The ROM is the same, byte for byte, as the released `gbavideo.gba`
(devkitARM r68: GCC 16.1, binutils 2.46; other versions may give other bytes).

The converter from source (Python 3.10 or newer, Windows or Linux):

```sh
python3 -m venv .venv
.venv/bin/pip install -r converter/requirements.txt    # numpy, PySide6, imageio-ffmpeg
cd converter && ../.venv/bin/python -m gbvideo_converter   # the window
.venv/bin/python converter/gbvconv.py film.mkv film.gbvideo
```

The converter packages (with FFmpeg built from source):
`python converter/build.py --smoke`, see
[`docs/converter.md`](docs/converter.md#building-the-packages). The manual:
`python3 tools/build_manual_pdf.py` (ReportLab, pypdf, Pillow).

| Path | What |
|---|---|
| `app/` | The GBA app (plain C, devkitARM, no libgba): player, song player (`song*.c`), file list, menus, subtitles, save file; `app/vendor/libhelix`: the Helix MP3 decoder (RPSL) |
| `converter/` | The converter: `gbvconv.py` (encoder, command line), `gbvideo_converter/` (window), `build.py` and `packaging/` (Windows and Linux packages, FFmpeg build) |
| `host/gbvdec.c` | A `.gbvideo` decoder for the PC (frames and sound) |
| `docs/` | The `.gbvideo` format ([`gbvideo-format.md`](docs/gbvideo-format.md)), the converter, the manual's source and screenshots |
| `gbasd/` | gbaSD (git submodule): SD card drivers for the three carts and FatFs |

## Licence

gbavideo 5.4, © 2026 halimj, GPL-3.0-or-later ([`LICENSE`](LICENSE))
with an additional permission for linking with the Helix MP3 decoder,
without any warranty. The video codec is Ausar's GBA Video Player
(GPL-3.0), the converter's window follows GBA Video Studio (GPL-3.0); the
MP3 decoder is gbamp3's copy of the Helix MP3 decoder (RealNetworks Public
Source License 1.0; Helix DNA Client technology included, Copyright (c)
RealNetworks, Inc., 1995-2002, all rights reserved). All credits and
licences are in [`NOTICES.md`](NOTICES.md).

halimj.itch.io · halimj.itch.io
