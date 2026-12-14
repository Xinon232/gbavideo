# Credits and licences

gbavideo is by **halimj** (halimj.itch.io, halimj.itch.io),
**GPL-3.0-or-later** (see `LICENSE`), with the additional permission below.
Files written for this project start with "halimj, 2026.
GPL-3.0-or-later."

Additional permission under GNU GPL version 3 section 7 (5.0):

If you modify this Program, or any covered work, by linking or combining it
with the Helix MP3 decoder (or a modified version of that library),
containing parts covered by the terms of the RealNetworks Public Source
License 1.0, the licensor of this Program grants you additional permission
to convey the resulting work. Corresponding Source for a non-source form of
such a combination shall include the source code for the parts of the Helix
MP3 decoder used as well as that of the covered work.

halimj grants the same additional permission for his files in
`gbasd/`.

## Code from other projects

- **Ausar's GBA Video Player — GPL-3.0.** Used with the author's permission
  (https://github.com/ArcheyChen/gba_video). The video codec is Ausar's:
  YUV 4:2:0 2x2-block vector quantisation with a 255-entry codebook per GOP,
  4x4 macroblocks with the colour-block marker 0xFF, P-frames with zone
  bitmaps, 4/6/8-bit codebook segments and motion-compensation strips, the
  YUV matrix that the GBA inverts with shifts, the codebook converted to
  RGB555 once per I-frame, decoding into an EWRAM frame buffer from IWRAM
  code, and the VBlank accumulator frame timing.
  - `app/src/gbv_decoder.c` / `.h` is a C port of `source/video_decoder.cpp`
    and `bit_reader.h`. Changes: run-time picture height, 16-bit motion
    copies (odd horizontal vectors), codebook conversion without preload,
    no table-based clip, a bit reader that never reads past its segment,
    the "dirty zone" mask.
  - `converter/gbvconv.py` re-implements Ausar's encoder (`encoder/*.py`)
    with numpy only; the bitstream is unchanged. Changes are listed in
    `docs/gbvideo-format.md` ("Encoder").
  - The container (header, keyframe index, packets, audio) is new.
- **gbaSD** (`gbasd/`, git submodule, https://github.com/Xinon232/gbaSD,
  pinned to 3ee9d37) by halimj, **GPL-3.0-or-later**: cart detection,
  the EZ-Flash Omega and EverDrive GBA drivers, the emulator cart models and
  the large-card kit used by the tests. It contains:
  - the **SuperFW** SuperCard SD driver by David Guillen Fandos,
    **GPL-3.0-or-later**;
  - krikzz's EverDrive GBA SD code (edio-gba), **MIT**, ported in
    `edgba_driver.c`;
  - **FatFs R0.15** by ChaN (permissive licence in each file), with gbaSD's
    switches. `app/src/ffconf.h` is gbaSD's `fatfs/ffconf_example.h` with
    two settings changed.
- **gbamp3** (halimj, GPL-3.0-or-later): the build style (plain
  devkitARM, own start-up, linker script and runtime), the 16-sector disk
  glue and the sound interrupt scheme (timer 1 cascade, 16 samples per
  interrupt, 7 FIFO words) are taken over and rewritten for this player;
  the Volume Boost (`app/src/boost.h`, `boost_table.h`: the gain levels and
  the soft-limiter curve) and the FatFs fast-seek link map follow gbamp3.
  The **GAC** sound codec is gbamp3's GAC v4: `converter/gac4.py` is
  gbamp3's `tools/gac4.py` (its optional native helper left out, the LPC
  orders to choose from a parameter),
  `app/src/gbv_gac_tables.h` its `gac4_tables.h`, `app/src/gbv_gac_arm.S`
  its ARM synthesis loop (plus an order-4 loop and a 9-bit output loop
  written for gbavideo) and `app/src/gbv_gac.c` its subblock decoder,
  adapted to one block per packet (`converter/gacv.py`); the 9-bit noise
  shaping on DirectSound A + B follows gbamp3's output.
  5.0 (songs): `app/src/songfile.c` follows gbamp3's `storage.c`;
  `song_meta.c` is gbamp3's `meta.c` (metadata reader), `gac4.c` / `.h`
  the header, metadata and seek-table checks of gbamp3's `gac4.c`,
  `mp3_header.c` / `.h`, `mp3_copy.c` and `systime.h` gbamp3's files, and
  `song_rs.c` gbamp3's resampler; `gbv_gac.c`'s block decoder for songs
  (`gbv_gacblk_*`) follows gbamp3's GAC v4 block decoder.
- **Helix MP3 decoder — RealNetworks Public Source License 1.0** (5.0).
  **Helix DNA Client technology included. Copyright (c) RealNetworks, Inc.,
  1995-2002. All rights reserved.** Jon Recker / Ken Cooke (Helix MP3
  decoder), RealNetworks (original Helix technology), Phil Schatzmann
  (arduino-libhelix, inherited integration). gbamp3's modified copy is in
  `app/vendor/libhelix` with its licence texts (`RPSL.txt`, `LICENSE.txt`,
  `RCSL.txt`) and the list of changes (`MODIFICATIONS.md`, also gbamp3's);
  it plays the `.mp3` files.
- **SuperFW font renderer, UTF-8 helpers and font data** by David Guillen
  Fandos, **GPL-3.0-or-later** (`app/vendor/superfw_font`, copied unchanged
  from gbamp3, which took it from GBAVocab; see its `NOTICE.txt`). The
  glyphs derive from **UNSCII** by Viznut (the full variant: GPL; it
  includes public-domain Fixedsys Excelsior glyphs) and **GNU Unifont**
  (Roman Czyborra, Paul Hardy and contributors; GPL-2.0-or-later with the
  GNU font embedding exception). 5.4: the whole pack (Latin, Greek,
  Cyrillic, Japanese kana, CJK ideographs, Hangul), the same file as
  gbawiki's. `app/src/font.c` is gbamp3's text renderer for mode 3
  with its 5x7 label font (halimj, GPL-3.0-or-later);
  `app/src/fold_table.h` is GBAVocab's accent-folding table (halimj,
  GPL-3.0). The app's look, its list widget, the sleep (BIOS Stop, START
  held 1 s, wake guard) and the two-copy save file follow gbamp3 and
  gbareader (halimj, GPL-3.0-or-later). gbaSD's `exfat_repair` and
  `alloc_hint` are used at start. The subtitles draw the same
  SuperFW glyphs at full size (5.4: the only size); `app/src/srt.c` holds the Windows-1250 / 1251 / 1252 to Unicode
  tables (the public Unicode mappings of those code pages).
- **Ghoulam Regular** Arabic pixel font by Imad AlFil / mloukhiyye, **CC BY
  4.0** (https://mloukhiyye.itch.io/ghoulam-arabic-pixel-art-font-version-1):
  `app/src/arabic_data.h` (its contextual forms and lam-alef ligatures, 11
  pixels high, in gbawiki's column format; copied unchanged from gbawiki,
  see `app/vendor/ghoulam/NOTICE.txt`). Arabic subtitles are shaped and
  drawn right to left with it (5.4). This conversion is not endorsed by the
  font's author.
- **GBA Video Studio** (CompuMaxx, https://github.com/CompuMaxx/gba-video-studio,
  **GPL-3.0**). It showed that IMA ADPCM suits GBA video; the ADPCM decoder
  here (`app/src/gbv_audio.c`) is the standard IMA algorithm written anew.
  The PC converter's window (`converter/gbvideo_converter/`)
  follows its editor: the source picture with a timeline, start / end
  markers and frame steps (its `VideoControls` and `VideoLabel` with the
  range bar), the GBA preview beside it with letterbox / crop applied, the
  settings in groups on the right, the export with a progress bar and
  cancel in a worker thread, and its FFmpeg lookup through imageio-ffmpeg
  before the PATH (`encoder/ffmpeg_utils.py`). That code is rewritten for
  gbavideo (Qt widgets without OpenCV, the preview through gbvconv's own
  FFmpeg filter, a queue of videos); its encoder and everything that builds
  ROMs (the GBA player sources, `video.c`, pret integration, presets for
  them) are not used: the encoder is gbvconv.

## The packaged converter

`converter/build.py` makes a program for Windows or Linux that bundles,
besides gbavideo's converter (GPL-3.0-or-later):

- **FFmpeg 9.0.2** (https://ffmpeg.org) with **dav1d 1.5.4**
  (https://code.videolan.org/videolan/dav1d), run as a separate program to
  read the videos. It is built from source for gbavideo
  (`converter/packaging/ffmpeg/`: the unchanged sources at pinned commits,
  configured without `--enable-gpl`, `--enable-version3` and
  `--enable-nonfree` and without any other library), so FFmpeg is under the
  **LGPL-2.1-or-later** and dav1d under the **BSD-2-Clause** licence. Its
  complete corresponding source (both source trees and the build recipe,
  `ffmpeg-9.0.2-dav1d-1.5.4-source.tar.gz`) is inside the package
  (`LICENSES/FFmpeg-source/`) and published beside it with every release.
  Running from source, the converter uses the FFmpeg it finds
  (`$GBV_FFMPEG`, imageio-ffmpeg's, or the PATH).
- **Qt 6** and **Qt for Python (PySide6, Shiboken6)**, The Qt Company,
  **LGPL-3.0** (the text is in `converter/packaging/licenses/`); separate
  libraries in the package that can be replaced.
- **NumPy**, **BSD-3-Clause**, with its bundled libraries (OpenBLAS and
  others) under their own licences (collected from the installed package).
- **Python**, PSF License; **PyInstaller**'s bootloader, GPL-2.0 with the
  bootloader exception.

The package's `LICENSES/THIRD-PARTY-SOURCES.txt` lists each part with its
licence and where its source is.

## The instruction manual

`gbavideo-full-controls.pdf` (made by `tools/build_manual_pdf.py` from
`docs/manual.md` and `docs/screens/`) embeds the **DejaVu Sans** fonts
(Bitstream Vera Fonts copyright, DejaVu changes public domain; free
licence, https://dejavu-fonts.github.io).

## Pictures in the documentation

The converter screenshot (`docs/screens/converter.png`, also in the manual)
shows a frame of *Big Buck Bunny*, (c) 2008 Blender Foundation,
www.bigbuckbunny.org, **CC BY 3.0** (the clip in the sk-video 1.1.10 wheel
on PyPI). The test media the development tests generate (synthetic
patterns, Big Buck Bunny and public-domain NASA photos from the
scikit-image wheel) are not part of the source.

## Tools (not redistributed)

devkitARM (devkitPro), mGBA / libmgba (MPL-2.0) for the emulator tests,
FFmpeg for conversion and quality measurement, numpy, PySide6 and
PyInstaller for the converter window and its packages, ReportLab, pypdf
and Pillow for the manual.
