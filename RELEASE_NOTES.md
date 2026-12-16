# GBA Converter 6.0

The GBA Video Converter and gbamp3's GAC Converter in one program.

- **Two pages, chosen at the top: Audio and Video.** Audio is gbamp3's
  GAC Converter: music → .gac songs (44.151 kHz recommended, or 32.768 kHz;
  stereo or mono), or .gac → MP3; songs and whole folders (with or without
  subfolders); replace, next to the originals or into a folder; FFmpeg and
  MP3 quality under Advanced; Stop after the current songs / Cancel now.
  Video is the video converter as before. Music dropped on the window goes
  to the Audio page, videos to the Video page; .gac files turn the Audio page
  to GAC → MP3. Songs now convert at 44.151 kHz by default (5.x: 32.768 kHz
  only) and several at once.
- **Less hiss in songs** (gbamp3's encoder 3.6: finer steps on busy music,
  at both rates and in mono; files about 8% larger). The sound inside
  .gbvideo files is unchanged.
- The encoder's native helper is now in the package (songs convert several
  times faster).
- Smaller window (860×580) and smaller pictures.

# gbavideo 5.5

Based on 5.4.

- **Night mode:** wake from sleep with **Select** held 1 s instead of Start and the screens turn dark (light text on black; every colour's lightness inverted, hue kept). It is saved and stays after a restart; waking with Start turns it off. Videos, covers and subtitles keep their colours.
- **Fewer SD card reads while videos and songs play (read-ahead, as in
  gbamp3 28.0).** Up to 4 MB of the video or song is kept in the
  flashcart's spare RAM (8 MB past the ROM start). It is filled a few
  sectors at a time in the player's spare time once less than 512 KB
  (video) or 256 KB (song) is left: the card is read in bursts of some
  seconds with long quiet gaps (about a minute for a 60 KiB/s video)
  instead of all the time, so the SD read noise of some flashcarts comes
  less often. The cart RAM is checked at start (write, read back, the ROM
  unchanged, all restored); a cart that does not take the writes reads as
  before. Not yet tried on hardware.
- **EZ-Flash Omega DE B (blue board)** works (gbaSD).
- **L+R at start no longer forces the SuperCard driver** (gbaSD).

# GBA Video Converter 5.1

- **Quiet songs hiss less:** each song converted to GAC is raised so its loudest point is at -1 dBFS (at most +24 dB; songs already within 1 dB stay unchanged), as in the gbamp3 converter 3.5. Video sound was already levelled (Sound level auto).
- **Song tags from OGG/Opus audio streams** too.

# GBA Video Converter 5.0

The GBA app stays 5.1; this is the PC converter.

- **No settings in the window.** The Picture, Sound and Estimate panels,
  *Use these settings for all*, *Reset settings to default*, *Show encoded*,
  *Copy command* and the CPU cores are gone: every video gets the defaults
  (Auto size, black bars, 30 fps, Medium, 200 KiB/s, skippable frames, GAC
  32768 Hz, Louder). The command line keeps every option.
- **Music too.** Music files (mp3, flac, wav, ogg, opus, m4a, wma, …, also
  a sound-only mp4) become `.gac` songs at 32768 Hz in stereo, with
  gbamp3's encoder: the same bytes as gbamp3's converter. Folders can be
  dropped on the window.
- The preview and trimming stay; the pictures are only as tall as the video
  (no tall black bands). The *File* section shows the title and the output
  file (next to the original; type another path or use *…*); the *New
  files* folder choice is gone.
- `.srt` subtitles are no longer copied by the window: copy them next to
  the video on the SD card yourself.

# gbavideo 5.1

Videos, songs, settings and bookmarks of 5.0 are kept; the converter stays 4.2.

- **Stereo GAC songs play in stereo**, by themselves (no setting): FIFO A
  on the left, B on the right, 8 bits each, exactly as gbamp3 plays them
  (GAC v4's mid and half-rate side). The song screen says "stereo".
- Everything else stays 9-bit mono: mono GAC files, MP3 files and videos.
- Fix: the last moment of a song could run dry (one underrun) before the
  song ended; the end is now padded with silence.

# gbavideo 5.0

Videos, settings and bookmarks of 4.x are kept; the converter stays 4.2.

## Songs: MP3 and GAC

- **gbavideo plays `.mp3` files and gbamp3's `.gac` files** from the same
  folders as the videos (the list shows them with the videos, without
  their extension). The sound is always mono.
- MP3 (MPEG-1 / 2 / 2.5 Layer III, up to 320 kbps, constant or variable
  bitrate) is decoded with gbamp3's Helix MP3 decoder in its mono mode and
  resampled to 32768 Hz with gbamp3's resampler; GAC files (gbamp3's GAC
  v4, 32768 or 44151 Hz) with gbamp3's GAC decoder, as in gbamp3. The 9-bit
  noise-shaped sound of the videos is used for both.
- The song's screen: title, artist and album from its tags (gbamp3's
  metadata reader: ID3v1 / ID3v2, GAC metadata; else the file name), a
  progress bar with time and length, the format.
- **All of gbavideo's options work for songs**: pause, seeking by the seek
  step (GAC exact through its seek table; MP3 by its size or its Xing
  table), Volume Boost, bookmarks (START, *Back to list (save)*, *Play from
  save*), the SELECT menu (Angle, Subtitles, Seeking; *Screen* is only for
  videos), the four angles (the D-pad turns with them), the lock (screen
  off: sound only) and sleep, `.srt` subtitles beside the song or imported
  (lyrics), and the default settings for new files.
- Measured in the emulator (SuperCard model): a 320 kbps / 44.1 kHz MP3
  needs 86 % of the GBA's time while it plays (48 kHz white noise at 320
  kbps, the hardest case: 89 %), a 44 kHz GAC 49 %; no gap in the sound
  for 320 kbps CBR, VBR, 22 kHz mono MP3s and 32 / 44 kHz GAC files, also
  while seeking and through the menu. A video played after a song plays as
  before (every picture on time).
- Memory: the MP3 decoder's fast code shares the IWRAM place of the video
  decoder (each is loaded when needed); its working memory, the file buffer
  and its Huffman table use the video's read buffer, which a song does not
  need.

## Other changes

- *Seeking* and the seek step are marked "(all files)" (were "(all
  videos)"); the empty list says "Nothing here" and names the three file
  types.
- About has a seventh page, *Songs*, with the Helix decoder's notice; the
  licence has gbamp3's additional permission for linking with the Helix MP3
  decoder (RealNetworks Public Source License 1.0; `NOTICES.md`,
  `app/vendor/libhelix`).
- The emulator runner can profile the code (`PROF=file`: cycles per
  16-byte block of code) and prints the song counters.

# gbavideo 4.1

Videos, settings and bookmarks of 4.0 are kept; the converter stays 4.2.

- **One press is one step.** A D-pad or button contact that bounces when
  it is released (opens and closes again for about a millisecond) could
  count as a second press while a video played (the sound interrupt reads
  the keys about every millisecond): about 1 release in 16 with such a
  contact. Every button now ignores a change that follows another within
  8 ms; a clean press or release is seen as fast as before. The same fix as
  gbamp3 13.3; the code the interrupt runs for it is in RAM (the EZ-Flash
  Omega has no ROM while it reads the card).

# gbavideo converter 4.2

The GBA side is unchanged (gbavideo 4.0).

- **New defaults: 30 fps and a peak rate of 200 KiB/s** (were 24 fps and
  160). Measured: the picture of 24 fps at 160 (fast pan 30.2 against 29.8
  dB, film 28.4 against 28.3) with smoother motion; on the SuperCard,
  EverDrive and Omega models a fast pan, a film and a Mandelbrot zoom play
  without a late picture, skipped picture or sound gap. A card needs about
  500 KiB/s in the speed test ROM (on a slowed card model the fast pan is
  late and the sound breaks up: then 160 or 104).
- The window takes the new defaults once (saved frame rate and peak rate
  of older versions are reset); other saved settings stay.
- The manual's *Frame rate and peak rate* explains why 30 fps / 200 is the
  optimal setting and what to choose when a card is slower.

# gbavideo converter 4.1

The GBA side is unchanged (gbavideo 4.0).

- **30 fps keeps the peak rate of 160 KiB/s** (4.0 switched to 104 when 30
  fps was chosen). All defaults stay as they were: 24 fps, 160 KiB/s, Size
  Auto, Fit Black bars, GAC.
- Measured (PSNR against the source, the player's decoder): at 30 fps and
  160 KiB/s a calm film looks as at 24 fps (28.3 dB both); a fast pan is a
  little more washed out (27.3 dB against 29.8 at 24 fps), at 200 KiB/s as
  at 24 fps (30.2). On a slower card model a fast pan at 30 fps and 160
  comes late, at 104 not.
- The manual's *Frame rate and peak rate* says when to choose 160 (normal
  cards), 200 (fast action on a fast card) or 104 (a slower card that
  stutters) at 30 fps; the window's help and tooltips say the same.

# gbavideo 4.0

Videos of the 2.0 and 3.0 converters play as before; settings and bookmarks
are kept.

## Continue after the menu at once

- **Continue (and every other way back from the SELECT menu) takes about
  0.07 s** instead of up to 1.1 s (1.7 s on a slow card). The menu draws
  over both screen buffers; until 3.0 the player then read the video again
  from the last keyframe (up to 4 s back) and decoded every picture up to
  the paused one unseen. Now the picture on screen and its palette are kept
  in memory while the menu is open and put back after it, and playback goes
  on from where it was. Only when the menu needed the video's read buffer
  (switching subtitles on, Import Subtitles) is the video read from the
  keyframe again, as before. Measured on the cart models at the worst place
  (just before a keyframe): Continue to the next picture 4 refreshes (was
  67, slow card 94 to 100).
- **The buttons are read between card reads too.** Reading ahead could last
  until the next picture was due, and a press (SELECT, A, ...) waited for it.

## Converter: 30 fps is back

- **30 fps is back** in the converter (window and `--fps 30`): 59.73 / 2 =
  29.86 pictures a second, each shown for 2 refreshes. For videos made at
  30 fps (games, phone videos, animation). Removed in 1.3 because it played
  smoothly only for easy videos; the 2.0 player (256 colours, two screen
  buffers) decodes fast enough: on the cart models a fast pan, a Mandelbrot
  zoom and Big Buck Bunny play at 30 fps without a late picture.
- **Peak rate 104 KiB/s at 30 fps.** Decoding 30 pictures a second leaves
  less time to read the card, so a lower rate is safe. Measured on a slower
  card model with a fast pan: 30 fps at 104 KiB/s no late picture, at 160
  1153 of 2688 late, with no cap also the sound broke up (24 fps at 160: 340
  late). Choosing 30 in the window sets 104 (and 24 again 160, unless the
  rate was changed by hand); `--fps 30` uses 104 unless `--peak-rate` is
  given. A higher rate gives sharper busy scenes, never smoother playback.
  The defaults stay 24 fps and 160 KiB/s.
- The manual explains which peak rate suits which frame rate (The PC
  converter > Frame rate and peak rate).
- The window's *Settings explained* is up to date again (Auto size, 30 fps,
  peak rate 160, GAC).

# gbavideo 3.0

Videos made by the 2.0 converter play as before; settings and bookmarks
are kept.

## Screen: Original, Zoom, Stretch, Fill (per video)

- The SELECT menu during playback has a new row **Screen** for a
  widescreen video (black bars at the top and bottom): *Original*
  (default, with the bars), *Zoom* (the screen's height, sides cut),
  *Stretch* (the whole screen, nothing cut, the picture taller) and *Fill*
  (stretched at most 1.25 times, the rest cut at the sides). The GBA scales
  the picture in hardware: no extra work for the player. Saved per video.
  Applies to the normal and upside-down angles; sideways the picture
  already uses the full height. With Zoom, Stretch or Fill the subtitles
  lie over the picture.
- The old Settings row *Widescreen videos* (Original / Zoom for all videos)
  is gone: videos already played keep the choice they had.

## Subtitle look per video, default settings for new videos

- Subtitle size, position and style are now saved per video (the video's
  Subtitles page), like the angle and the timing.
- **Settings > Change default settings**: Angle, Screen, Subtitles On/Off,
  Subtitle size, position and style for videos played for the first time,
  and *Reset to default*. Videos already played keep their own settings.
- Settings is shorter: Lock, Frame rate, Volume Boost, Change default
  settings, About. The seek step stays in the SELECT menu (*Seeking*).
- Saved settings of 2.0: every video already played keeps the subtitle look
  and widescreen choice it had.

## Converter

- **Size: Auto (fits the video)** is the new default. With Fit *Black bars*
  (still the default) a video wider than 3:2 is stored with only its
  picture lines (16:9: 240x136, 2.39:1: 240x100) and the player draws the
  bars, so the Screen setting can fill the screen; other videos 240x160.
  Less data than bars inside a 240x160 picture.
- **Peak rate 160 KiB/s** (before 104): busy film scenes no longer look
  washed out (measured). The card speed test ROM says whether a card
  manages it (about 320 KiB/s needed; 104 for slower cards).
- **Sound format: GAC or No sound** in the window (IMA ADPCM and PCM stay
  on the command line for tests; the player plays them all).
- The window's settings change to the new defaults once (size and peak
  rate); later changes are remembered as before.

# gbavideo 2.0

**Convert your videos again:** 2.0 plays only videos made by the 2.0
converter (1.x videos show "old video: convert it again").

## 256-colour pictures with two screen buffers (GBA mode 4)

- The picture is shown in the GBA's mode 4: 8-bit pixels from a 256-colour
  palette, two screen buffers. The player decodes the next picture into the
  hidden buffer and swaps the buffers at the screen's VBlank, the palette
  with them: **no tearing** (a late picture waits for the next VBlank
  instead of appearing half drawn) and **no copy to the screen** (mode 3
  copied every picture, up to 9 ms; now only the changed stripes are
  brought up to date inside the video memory, about 2 ms at most, at any
  time).
- The pictures look the same: the codec already used only 126-595 colours
  per keyframe group. Each 2x2 block's four pixels now have their own
  colour (mode 3: one colour per block), so the picture model is even a
  little closer to the film (28.18 dB against 28.14 on a film clip).
- **More time and memory:** a card 1.5 times slower than 1.x managed still
  plays a file at the peak rate without a late picture (SuperCard model
  3200, Omega 12000: 1.x 179 / 194 late, 2.0 none); 70 KB of the 256 KB
  main RAM are free now (the frame buffer is gone): room for better sound.
- Motion compensation moves blocks sideways by an even number of pixels
  only (the GBA's video memory takes 16-bit writes).
- After the menu the picture is decoded again from its keyframe (the menu
  draws over both screen buffers): a short black moment.

## Scene cuts without a smeared picture

- At 24 fps the first picture of a new scene was often drawn blurred and
  blocky ("washed out") for one picture: half of all scene cuts. 1.3 put
  keyframes only on every second picture (the ones shown for 3 refreshes,
  for the decoding time mode 3 needed); a cut on the other pictures waited
  one picture, and that picture had to draw the whole new scene as a small
  change of the old one. Measured on an animated film clip: those pictures
  had 20 dB against 28 dB for the others.
- Now the keyframe comes on the cut itself. Mode 4 decodes it in time also
  on the 2-refresh pictures: an animated film, a fast pan and a busy zoom
  (60 s each, 24 fps) play without a late picture on every cart model, and
  on slow cards as before. The worst picture of the film clip: 24.7 dB.
  `--even-gops` brings the old way back.

## Clearer, louder sound

Measured on a film clip (Big Buck Bunny, 64 s, 32768 Hz), signal to noise
of what the GBA plays against the source: 1.x 15.8 dB, 2.0 29.8 dB.

- **9-bit output.** The sound went out as 8 bits on DirectSound A; that
  alone held it to 15.8 dB, whatever the codec. Now every sample is noise
  shaped to 9 bits (gbamp3's error feedback, the noise moved away from the
  frequencies the ear hears best) and played on DirectSound A and B
  together: 21.8 dB at most with the same sound (+6 dB).
- **Louder (converter: Level).** Films are mixed quiet (this one at −34
  dBFS, its loudest peak at −11 dBFS), which wastes most of the GBA's few
  bits and leaves the speaker faint. The converter now makes the sound as
  loud as it goes without clipping (+10 dB here; the loudest 1/10000 at
  90 %, rarer peaks rounded off by a soft limiter); *Louder and even out*
  also lifts quiet speech next to loud scenes. *As in the video* keeps the
  old level; Volume still works on top.
- **GAC, gbamp3's codec (the new default).** The sound is coded with
  gbamp3's GAC (prediction of order up to 8, Huffman-coded residuals, the
  step chosen for size and noise), one block per frame: as clean as IMA
  ADPCM (21.3 dB against 21.6 at the same level) with 9.3 KiB/s instead of
  16 (about 40 % less sound data: smaller files, and in the busiest scenes
  6 KiB/s more for the picture). The GBA decoder is gbamp3's; ADPCM and PCM
  can still be chosen.
- **GAC needs more of the GBA than ADPCM:** about 8 ms of every 50 ms of
  sound (16 % of the CPU) against ADPCM's 4 ms. gbamp3's decoder took 12 ms;
  the converter now predicts with at most 4 coefficients (gbamp3: 8; 0.4 dB
  less, 2 % smaller) and the GBA has a new order-4 loop and a faster 9-bit
  output loop. On normal card speeds nothing changes (no late picture, no
  gap). On a card 1.5 times slower than the slowest one modelled, a file at
  the peak rate plays more silence than with ADPCM; *IMA ADPCM* in the
  converter is the choice for such a card.
- **24 fps is the converter's default** (was 20): most films are made at
  24 fps and keep every picture. 20 fps is still there (about 9 % less data,
  for videos made at 25 or 30 fps). Settings saved by an older converter
  take the new default once.
- A quick second Volume Boost press right after the first was sometimes
  lost with GAC (the sound is decoded again after a change, up to 7
  refreshes): brief presses now count after up to 8 refreshes (was 4).
- A cleverer ADPCM was planned first; the measurements above showed the
  codec was not what limited the sound (the 8-bit output and the low level
  were), so GAC took its place.

# gbavideo 1.3 (not released separately: part of 2.0)

## Much less flicker

- Every I-frame (keyframe) draws the whole picture again with a new
  codebook (colour table): the same picture, drawn a little differently.
  With an I-frame every 2 s, in the middle of most shots, the picture
  shimmered every 2 s. Now:
  - an I-frame comes at most every 4 s and, when it is not at a scene cut
    anyway, where the picture changes most in its last 2 s;
  - in the middle of a shot it keeps the codebook of the one before when
    that still fits (within 50 %), else a new one is grown from the old
    one, so the picture is drawn (nearly) the same way;
  - the last 0.7 s before such an I-frame move the picture to what it will
    draw, a little at a time, as far as the peak rate allows.
  Measured (visible re-draws in the middle of a shot): a still shot 1 -> 0,
  a slow camera pan 2 -> 0, a busy film clip (30 s, 24 fps, at the peak
  rate) 16 -> 5, and weaker. Same picture quality and size. `--keyint`,
  `--keep-codebook`, `--warm-codebook`, `--converge` set it.
- Seeking still lands on I-frames: with them up to 4 s apart, a 1 s seek
  step goes to the next or previous one; a slow card catches up at the next
  one, and after unlocking with the screen off the picture comes back
  within 4 s. After the menu (when it needed the stream's memory, e.g.
  subtitles turned on) the pictures nothing depends on are no longer
  decoded on the way back, so it takes about as long as with 2 s GOPs.

## 24 fps

- **Films keep every picture at 24 fps, at their own speed.** The GBA's
  24 fps was 23.89 (59.73 Hz / 2.5); a film made at 23.976 fps lost a
  picture every 12 s (at 24 fps every 9 s), a small jump in every pan. Now
  such a film keeps its own rate (23.976 or 24): every picture, sound and
  subtitles at their normal times. The player shows each picture for 2 or 3
  refreshes (about once in 5 s a picture is a refresh shorter, instead of a
  picture missing). `--gba-24` keeps the old way. Other sources (25, 30 fps)
  get 23.89 as before.
- **Fewer late pictures at 23.89 fps.** Pictures alternate between 3 and 2
  refreshes (50 and 33 ms). The converter now gives every I-frame and every
  picture the next one depends on the 3-refresh slots (even GOP lengths;
  a scene cut's I-frame may come one picture later), the skippable ones get
  the 2-refresh slots; the player keeps that order after a pause. (2.0:
  off by default, see "Scene cuts" above; `--even-gops` turns it on.)
- **30 fps is gone from the converter**: it played smoothly only for easy
  videos. Older 30 fps files still play.

## Fixes

- After unlocking with the screen off, the subtitle of the first picture
  shows with it (it came 2-3 pictures later).
- Volume Boost: changing the level while a heavy picture was decoded could
  leave the sound without data for a moment (a click); the sound already in
  the ring for the next 33 ms now stays (the new level is heard within about
  70 ms instead of 20-50 ms).

## Subtitles

- Checked over a whole hour (a 1-hour 24 fps film, pauses and seeks): the
  subtitles stay within two refreshes of the picture, the sound within one
  picture, no drift.
- A subtitle file with more than 3200 lines: the player now says "Subtitles:
  only the first 3200 lines" (the rest were left out without a word).

Convert your 24 fps videos again to get this. The file format is unchanged:
1.2 and 1.3 players play each other's files.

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

GPL-3.0-or-later, © 2026 halimj, no warranty. Source:
github.com/Xinon232/gbavideo. Credits: Ausar's GBA Video Player (GPL-3.0),
GBA Video Studio (GPL-3.0), SuperFW (GPL-3.0-or-later), krikzz's EverDrive
code (MIT), gbaSD, FatFs, UNSCII and GNU Unifont fonts, FFmpeg (LGPL) and
Qt (LGPL) in the converter; see NOTICES.md.
