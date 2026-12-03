GBA Video Converter {version}
==========================

Converts videos (anything FFmpeg reads: mp4, mkv, avi, mov, webm...) to
.gbvideo files for gbavideo, the Game Boy Advance video player.

Nothing needs to be installed: Python, Qt and FFmpeg are included. Unpack
the whole archive and keep its files together.

  Windows: double-click gbvideo-converter.exe.
           (The program is not signed: Windows SmartScreen may warn the
           first time; "More info" > "Run anyway" if you trust the download.)
  Linux:   run ./gbvideo-converter (x86-64, glibc 2.35 or newer, a desktop).
           If it does not start, the Qt X11 libraries may be missing:
           sudo apt install libxcb-cursor0 libxkbcommon-x11-0 libegl1
  macOS:   open gbvideo-converter.app (macos-arm64: Apple Silicon, M1 and
           newer; macos-x64: Intel Macs; macOS 12 or newer). It is not
           signed by Apple: the first time, right-click (Control-click) it >
           Open > Open, or System Settings > Privacy & Security > "Open
           Anyway". If macOS says it "is damaged", run once in Terminal:
           xattr -dr com.apple.quarantine gbvideo-converter.app

Using it
  1. "Add videos..." (or drop files on the window).
  2. Look at the picture: drag the timeline, "Start here" / "End here" to
     convert only a part. The right picture is the GBA screen.
  3. Choose the settings (Help > Settings explained). The defaults are the
     recommended ones: 240x160, 20 fps, medium quality, peak rate 104 KiB/s,
     skippable frames, mono IMA ADPCM at 18157 Hz.
  4. "Convert all". The .gbvideo files go next to the videos (or to the
     folder you chose). Copy them to /gbavideo on the SD card. A .srt with
     the video's name is copied too: the GBA shows it as subtitles.

The command line converter is included: gbvconv (gbvconv.exe; on macOS
gbvideo-converter.app/Contents/MacOS/gbvconv), with the options of
gbvconv.py (gbvconv --help).

Licence: GPL-3.0-or-later (LICENSE.txt), (c) Halim Jarrar 2026, no warranty.
Credits and the licences of the bundled parts: NOTICES.md and LICENSES/
(LICENSES/THIRD-PARTY-SOURCES.txt says where each source is).
Source: github.com/Xinon232/gbavideo. The bundled FFmpeg (LGPL) is built
from the source in LICENSES/FFmpeg-source/.
