# GBA Video Converter (PC)

Converts videos — anything FFmpeg reads: mp4, mkv, avi, mov, webm, mpg, wmv,
… — into `.gbvideo` files for the Game Boy Advance player. It runs on
**Windows and Linux**, as a window (`gbvideo-converter`) and as a command
(`gbvconv`). Both convert through the same code (`gbvconv.convert` in
[`converter/gbvconv.py`](../converter/gbvconv.py)): the window makes the
same file as the command with the same settings, byte for byte.

![The converter window](screens/converter.png)

*(The picture in the screenshot is from Big Buck Bunny, © 2008 Blender
Foundation, www.bigbuckbunny.org, CC BY 3.0.)*

## Installing and starting

### The package (no Python needed)

Download the archive for your system (built by the GitHub workflow
`.github/workflows/converter.yml`, see [Building the packages](#building-the-packages)),
unpack the whole archive and keep its files together. Python, Qt, numpy and
FFmpeg are inside.

| System | Archive | Start |
|---|---|---|
| Windows 10 / 11, 64-bit | `gbvideo-converter-1.2-windows-x64.zip` | double-click `gbvideo-converter.exe` |
| Linux x86-64 (glibc 2.35 or newer: Ubuntu 22.04, Debian 12, Fedora 36 …) | `gbvideo-converter-1.2-linux-x86_64.tar.gz` | `./gbvideo-converter` |

- Windows: the program is not signed, so SmartScreen may warn the first
  time ("More info" > "Run anyway" if you trust the download).
- Linux: a desktop is needed. If the window does not open, Qt's X11
  libraries are missing: `sudo apt install libxcb-cursor0
  libxkbcommon-x11-0 libegl1` (Fedora: `sudo dnf install xcb-util-cursor
  libxkbcommon-x11`).
- The command line converter is in the same folder: `gbvconv` /
  `gbvconv.exe` with the options below (`gbvconv --help`).

### From the source (Linux, Windows)

Python 3.10 or newer:

```sh
python3 -m venv .venv
.venv/bin/pip install -r converter/requirements.txt      # Windows: .venv\Scripts\pip install -r converter\requirements.txt
.venv/bin/python -m converter.gbvideo_converter          # the window  (or: cd converter && python -m gbvideo_converter)
.venv/bin/python converter/gbvconv.py film.mkv film.gbvideo
```

`converter/requirements.txt` is numpy, PySide6-Essentials (the window) and
imageio-ffmpeg (an FFmpeg program; the converter uses `$GBV_FFMPEG` when it
is set, else the one of imageio-ffmpeg, else `ffmpeg` on the PATH). The
command line alone needs only numpy and an FFmpeg.

## Using the window

1. **Add videos…** (or drop files on the window). Each video is a line in
   the list on the left; the one selected is shown and edited.
2. **Look at it.** Click or drag on the timeline (Left / Right move one
   frame, Page Up / Down 10 s). The left picture is the source; the right
   one is the GBA screen as the player will show it, scaled by the same
   FFmpeg filter as the conversion (5-bit colour, the picture where the
   player puts it). **Show encoded** shows the picture after encoding (as a
   keyframe at the chosen quality; slower).
3. **Trim** if you want only a part: **Start here** / **End here** at the
   picture shown, or type the times; **Whole video** undoes it.
4. **Settings** (below). They belong to the selected video; **Use these
   settings for all** copies them to every video in the list (not the trim,
   title or output). New videos get the settings shown.
5. **Convert all.** The videos are converted one after the other; the bar
   shows the progress, the frames per second and the time left; **Cancel**
   stops (nothing half-written is left behind). A video that fails says why
   (for example a file FFmpeg cannot read) and the others go on.
6. Copy the `.gbvideo` files to `/gbavideo` on the SD card.

The window remembers its settings, the output folder, the number of CPU
cores and its size (Linux: `~/.config/gbavideo/gbvideo-converter.ini`,
Windows: `%APPDATA%\gbavideo\gbvideo-converter.ini`). **Copy command** puts
the `gbvconv.py` command for the selected video on the clipboard. **Reset
settings to default** sets the settings of the selected video (and of the
videos added later) back to the defaults in bold below.

## Settings

| Setting | Values (default first) | What it does |
|---|---|---|
| Size | **Auto (fits the video)**, 240x160, 240x136 (16:9), 240x100 (2.4:1) | The picture on the GBA, always the whole width. *Auto* (3.0): with Fit *Black bars*, a video wider than 3:2 keeps only its picture lines (a 16:9 film: 240x136, 2.39:1: 240x100), the player draws the bars, and its *Screen* setting (Zoom, Stretch, Fill) can fill the screen with it; other videos and fits: 240x160. A fixed size of 240x160 puts the bars into the picture (the player's Screen setting then changes nothing). The wide sizes need less data. Never reduced by the player. |
| Fit | **Black bars**, Crop, Stretch | How the video fills that size: the whole picture with bars, filled and cut at the edges, or filled and distorted. |
| Frame rate | 15, 20, 24, **30** fps | The GBA's 59.73 Hz refresh / 4, / 3, / 2.5, / 2. 30 fps with 200 KiB/s is the default since 4.2 (the detail of 24 fps / 160 with smoother motion; see the manual's *Frame rate and peak rate*). 24 fps (the default 2.0 to 4.1) keeps every picture of a film made at 23.976 or 24 fps at its own rate and speed, each shown for 2 or 3 refreshes (about once in 5 s a picture is a refresh shorter); other sources get 23.89 (2.5 refreshes; `--gba-24`: 23.89 also for films, a picture left out every 12 / 9 s). 20 fps needs about 9 % less data and suits videos made at 25 fps. 30 fps (back in 4.0; 59.73 / 2 = 29.86, each picture 2 refreshes) suits videos made at 30 fps; the 2.0 player plays it, but decoding 30 pictures a second leaves less time to read the card, the peak rate stays 160 (4.1; 4.0 switched to 104). Measured (PSNR against the source): at 160 a calm film as at 24 fps (28.3 dB), a fast pan 27.3 dB against 29.8 at 24 fps; at 200 the pan matches (30.2); on a slower card model a fast pan at 160 is late, at 104 not. |
| Quality | Low, **Medium**, High | Compression: higher keeps more detail and makes bigger files. |
| Peak rate | **200 KiB/s** (0 = no cap) | The most data the GBA reads from the card in any second (picture, sound and padding together). 200 (4.2, with 30 fps; 160 from 3.0, before that 104) keeps busy film scenes from looking washed out; a card the speed test ROM measures at 320 KiB/s or more plays it. Lower it (104) if playback stutters on a slow card; a busy scene then loses detail for a moment. The same at 30 fps (manual: *Frame rate and peak rate*). |
| Skippable frames | **on** | Every second frame may be skipped by the player when it falls behind (player setting *Frame rate: Auto / Half*). About 20 % bigger files. |
| Sound format | **GAC**, No sound | Always mono. GAC (gbamp3's codec: prediction and Huffman codes) sounds as clean as IMA ADPCM with about 40 % less data (about 9.3 KiB/s at 32768 Hz). The command line also makes IMA ADPCM and 8-bit PCM (`--audio adpcm / pcm`, for tests); the player plays all of them. |
| Level | **Louder**, Louder and even out, As in the video | *Louder*: the sound as loud as it goes without clipping (its loudest 1/10000 at 90 %, at most 20 dB louder; the rare higher peaks rounded off by a soft limiter); *even out* first evens out quiet and loud passages (ffmpeg dynaudnorm). Films are often mixed 20–30 dB below full volume, too quiet for the GBA speaker. |
| Sound rate | 10512, 13379, 18157, 21024, 26758, **32768** Hz | Rates the GBA's timer makes exactly. 32768 Hz is the GBA sound output's own rate and the clearest; lower rates need less data. The sound and the pictures are placed by the source's timestamps (a hole in the sound is filled with silence, a picture that starts late is held from the start), so long films stay in step. |
| Volume | **0 dB** (−20 … +20) | Louder or quieter sound (after the level). |
| Title | the video's name | Stored in the file. |
| Output | `<video name>.gbvideo` next to the video | Or a folder of your choice for new videos (*New files*), or any file name (…). |
| Subtitles | **copy** | A `.srt` with the video's name (any case) is copied next to the output as `<output name>.srt`. The GBA reads `.srt` files as they are (UTF-8, UTF-16, Windows code pages); nothing is converted. |
| CPU cores | all | Encoder processes. The file is the same with any number. |

**Estimate.** The window shows the size and data rate of a typical film
with the settings and the trimmed length, worked out from measurements (Big Buck Bunny at 240x160 / 20 fps / medium: about 56 KiB/s
without and 68 KiB/s with skippable frames, sound included), and the most it
can be (the peak rate for the whole length). A still picture needs a quarter
of the typical size; noise, fast pans or grain run up to the peak rate.

## The command line

```sh
gbvconv film.mkv film.gbvideo [options]            # packaged
python3 converter/gbvconv.py film.mkv film.gbvideo [options]
gbvconv --info film.gbvideo                         # what a file holds
```

| Option | Window setting |
|---|---|
| `--size auto / 240x160 / 240x136 / 240x100` | Size (default `auto`) |
| `--fit bars / crop / stretch` | Fit |
| `--fps 15 / 20 / 24 / 30` | Frame rate (at most 30) |
| `--gba-24` | At 24 fps: 23.89 also for a 23.976 / 24 fps film (a picture left out every 12 / 9 s) |
| `--quality low / medium / high` | Quality |
| `--peak-rate KIB` (default 200, 0 = no cap) | Peak rate |
| `--skippable` / `--no-skippable` | Skippable frames |
| `--audio gac / none` (also `adpcm`, `pcm` for tests), `--rate HZ`, `--level auto / dynamic / off`, `--gain DB` | Sound |
| `--title TEXT` | Title |
| `--start S`, `--duration S` | Trim |
| `--workers N` | CPU cores |
| `--keyint S` | Longest GOP in seconds (default 4): a GOP that reaches it ends where the picture changes most in its second half (an I-frame in the middle of a quiet shot flickers) |
| `--keep-codebook F` | A GOP in the middle of a shot keeps the codebook of the one before when it fits within F more error (default 0.5): the shot is drawn the same way across the I-frame |
| `--warm-codebook F`, `--converge S` | Else a new codebook grown from the old one (within F, default 0.05); the last S seconds (default 0.7) before such an I-frame move the picture to what it draws, as far as the peak rate allows |
| `--even-gops` | 24 fps: keyframes only on the pictures shown for 3 refreshes (1.3's way; a cut on another picture waits one, which is then drawn smeared). Off by default since 2.0 |
| `--scene`, `--threshold`, `--codebook`, `--filter` … | (command line only: scene cuts, encoder details) |

It shows the progress on a terminal and ends with a summary line (size,
KiB/s, peak, frames, frames per second); `--stats FILE` writes a JSON
summary.

## Speed

The encoder runs in one process per CPU core (a GOP each); the sound is
encoded alongside. Measured on 4 cores (Intel Xeon 2.1 GHz) with the
packaged numpy (OpenBLAS), 240x160 / 20 fps / medium / ADPCM:

| | frames per second |
|---|---|
| one core, film clip (12 s) | 29.9 |
| 4 cores, film (Big Buck Bunny looped to 10.6 minutes) | 90.5 |
| 4 cores, test pattern (90 s) | 135.8 |

A 2-hour film at 20 fps is 143 000 frames: about 26 minutes on 4 cores,
about 13 on 8.

## Building the packages

PyInstaller builds only for the system it runs on, so the Windows package
is built on Windows: the workflow
[`.github/workflows/converter.yml`](../.github/workflows/converter.yml)
does it on GitHub (Windows Server 2022 and Ubuntu 22.04) when a tag `v*` or
`converter-v*` is pushed, or by hand (*Actions > Converter packages > Run
workflow*). It builds FFmpeg from source, builds and smoke-tests the
package, and keeps as workflow artifacts the package archives and the FFmpeg
source archive (nothing is published by it).

By hand, on either system:

```sh
python -m pip install -r converter/packaging/requirements-build.txt     # pinned versions (with meson and ninja)
python converter/build.py --smoke                                       # dist/gbvideo-converter-1.2-<system>/ and its archive
```

Building FFmpeg needs a C compiler, make, nasm and pkg-config: on Linux
`sudo apt install build-essential nasm pkg-config`; on Windows MSYS2 with
its UCRT64 packages and `FFMPEG_BASH` set to MSYS2's `bash.exe` (see
[`converter/packaging/ffmpeg/BUILD-NOTES.txt`](../converter/packaging/ffmpeg/BUILD-NOTES.txt)).

`converter/build.py` is the same on both systems:

1. **FFmpeg from source** (`converter/packaging/ffmpeg/build_ffmpeg.py`,
   in `dist/ffmpeg/`, reused while its sources and recipe are unchanged):
   FFmpeg 9.0.2 and dav1d 1.5.4 cloned at the commits of
   `ffmpeg-sources.json` (any other commit is refused), packed into
   `ffmpeg-9.0.2-dav1d-1.5.4-source.tar.gz` (the corresponding source:
   both trees and the recipe; the same bytes every time), and built from
   that archive by `build-ffmpeg.sh`: an LGPL build (no `--enable-gpl`,
   `--enable-version3` or `--enable-nonfree`; `--disable-autodetect`, so no
   library of the build machine is taken in), every native decoder,
   demuxer and filter, AV1 through dav1d, no network or devices. It is
   checked: the configuration and `ffmpeg -L` say LGPL, the decoders,
   demuxers and filters the converter needs are there, a test conversion
   works, and it needs no library beyond the system's.
2. **The program**: a PyInstaller one-folder program with the window
   (`gbvideo-converter`, no console on Windows), the command line
   (`gbvconv`) and that FFmpeg (`_internal/ffmpeg/`).
3. **Licences**: `LICENSES/` (it stops when one is missing), with
   FFmpeg's and dav1d's licence files and the FFmpeg source archive in
   `LICENSES/FFmpeg-source/`; `README.txt`, `BUILD-INFO.json` (versions,
   the FFmpeg configure line and checksums) and `SHA256SUMS`.
4. `--smoke` runs the built program: a command line conversion and a
   headless window conversion (`--smoke-test`), which must give the same
   file (`VERIFICATION.json`).
5. **The archive** (`.zip` on Windows, `.tar.gz` on Linux) and, beside it
   in `dist/`, the FFmpeg source archive: publish both on the release page.

`--ffmpeg PATH` bundles another FFmpeg instead, for tests only: the
package is then named `…-custom-ffmpeg` and carries no FFmpeg source.

The Linux package is about 340 MB unpacked (Qt 98 MB, numpy 41 MB, FFmpeg
29 MB, its source 18 MB), 106 MB as `.tar.gz` (it was 458 and 141 MB with
the GPL FFmpeg of imageio-ffmpeg).

## Licences

The converter is GPL-3.0-or-later. Its window, preview and trimming follow
GBA Video Studio by CompuMaxx (GPL-3.0); the codec is Ausar's GBA Video
Player (GPL-3.0). The package bundles FFmpeg (LGPL-2.1-or-later, built
from source, its source included) with dav1d (BSD-2-Clause), Qt and
PySide6 (LGPL-3.0, as separate replaceable libraries), numpy (BSD), Python
(PSF) and PyInstaller's bootloader (GPL-2.0 with its exception); see
[`NOTICES.md`](../NOTICES.md) and `LICENSES/THIRD-PARTY-SOURCES.txt` in the
package.
