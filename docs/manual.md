# gbavideo 5.1

## Instruction manual

gbavideo plays videos on the Game Boy Advance, streamed from the SD card of
a SuperCard SD, EZ-Flash Omega or EverDrive GBA. You convert your videos on
a PC (Windows or Linux) into `.gbvideo` files with the GBA Video Converter,
copy them to the card, and play them with pictures at up to 30 frames per
second and mono sound. It also plays **songs**: `.mp3` files and gbamp3's
`.gac` files (stereo GAC files in stereo), with the same keys and settings. Bookmarks, `.srt`
subtitles, four screen angles, a lock and sleep are built in.

## Quickstart

For everyone who wants to start watching right away, here are the basics:

1. **Convert** your videos on a PC with the GBA Video Converter
   (`gbvideo-converter`): *Add videos…*, then *Convert all*. For the best
   result, keep the default settings (30 fps, peak rate 200 KiB/s: the
   optimal setting; if a video stutters on your card, see *Frame rate and
   peak rate*).
2. **Copy** the `.gbvideo` files into a folder `gbavideo` at the root of the
   SD card (a `.srt` file with the same name next to a video gives it
   subtitles), and `gbavideo.gba` anywhere on the card. `.mp3` and `.gac`
   songs can go in the same folder; they play as they are.
3. **Start** `gbavideo.gba` from your flashcart. Up / Down choose a video,
   A plays it.
4. **While it plays**: A pause / play, Left / Right seek, START saves a
   bookmark (the list then offers *Play from save*), SELECT opens the menu:
   angle, Screen (Original, Zoom, Stretch or Fill for widescreen videos),
   subtitles, back to the list.
5. **L+R** locks the buttons (the screen goes off, the sound plays on);
   hold START for 1 second to unlock.

It is highly recommended to read the rest of this manual: it explains every
screen, the settings, subtitles and the converter.

## The SD card

- **The ROM**: copy `gbavideo.gba` anywhere on the card and start it from
  the cart's menu (on an EZ-Flash Omega start it from the SD card, not from
  NOR).
- **Videos**: make a folder `gbavideo` at the root of the card and put the
  `.gbvideo` files in it (and songs: `.mp3`, `.gac`, see *Songs*). Folders inside it are shown as folders (a series
  in its own folder, for example). Up to 2048 entries per folder are listed.
- **Subtitles**: a `.srt` file with the video's name beside the video
  (`Film.srt` for `Film.gbvideo`; upper or lower case does not matter) is
  used by itself. Any other `.srt` anywhere on the card can be chosen during
  playback (*Import Subtitles*, below).
- **Save folder**: gbavideo makes the folder `gbavideo/GBAVIDEO.SYS` at its
  first start. It holds the settings and bookmarks (`SAVE0.DAT`, `SAVE1.DAT`:
  two copies, so a power cut during a save keeps the one before) and the
  imported subtitle links (`SUBLINKS.DAT`). It is not shown in the list.
  Delete the folder to start again with the defaults.
- **Cards**: FAT32 or exFAT, up to 2 TiB. On exFAT a video may be larger
  than 4 GiB (FAT32 cannot hold such files).

```screens
screens-list.png 0 Start: reading the card
screens-list.png 8 No /gbavideo folder or no videos
screens-list.png 9 A file that cannot be played
```

If the card cannot be read, gbavideo says so with the cart it found. A file
that is not a `.gbvideo` of this version is refused with the reason (for
example "old video: convert it again" for a video made for gbavideo 1.x); A
goes back to the list. Videos of gbavideo 1.x must be converted again with the
2.0 or 3.0 converter (videos of the 2.0 converter play in 3.0 as they are):
since 2.0 the player shows them in the GBA's 256-colour mode with two screen
buffers (no tearing, more time for the picture).

## The file list

The list shows the folders of `/gbavideo` first (with a folder icon), then
the videos and songs, both in alphabetical order; `.gbvideo`, `.mp3` and
`.gac` are left out of the names.
A long name scrolls in the selected row. A video with a bookmark shows the
bookmark's time in grey at the right. Greek and Cyrillic names are shown.

| Key | Action |
|---|---|
| Up / Down | choose (hold: repeats) |
| Left / Right | a page up / down |
| A | open the folder / play the video |
| B | up one folder |
| SELECT | Settings |
| L+R | sleep |

```screens
screens-list.png 1 The file list
screens-list.png 3 A folder
screens-list.png 5 A video with a bookmark
```

**Bookmarks.** When the video has a bookmark, A asks first: *Play from
save* (at the bookmark's time, shown at the right) or *Play from
beginning*. B goes back to the list.

**Sleep.** L+R in the list (also in Settings and in the menus) puts the
GBA to sleep: the screen goes off and it uses almost no power. Hold START
for 1 second to wake it, back where it was. A shorter press leaves it
asleep. After waking, keys count again once all have been let go.

## Playback

| Key | Action |
|---|---|
| A | pause / play; at the end: back to the list |
| B | nothing |
| START | save a bookmark |
| SELECT | the menu (playback pauses) |
| Left / Right | seek back / forward by the seek step (hold: repeats) |
| Up / Down | Volume Boost louder / softer (when Volume Boost is on) |

With the picture turned (Angle), the D-pad turns with it: left, right, up and
down are those of the picture as you see it, whichever way you hold the GBA.
| L+R | lock |

```screens
screens-playing.png 0 Playing
screens-playing.png 1 START: bookmark saved
screens-playing.png 2 Right: +10 s, now at 0:14
screens-playing.png 3 A: pause
screens-playing.png 16 The end
screens-playing.png 17 Widescreen video, Original
screens-playing.png 15 Zoom
screens-playing.png 18 Stretch
screens-playing.png 19 Fill
```

- **Seeking** goes by the seek step (10 s unless changed in the menu or in
  Settings) to the nearest keyframe in that direction; a message shows the
  step and the new time. The picture comes at once; holding the key goes
  on seeking (after half a second, four times a second); playback goes on
  when you let go. While paused, seeking moves the picture only.
- **Bookmarks**: START saves the picture on screen as the video's bookmark
  ("Bookmark saved"); one bookmark per video, kept for the last 256 videos
  played. *Play from save* starts at the keyframe at or just before it.
  Leaving with *Back to list (save)* saves one as well.
- **Volume Boost** (Settings > Volume Boost: On): Up / Down change it in
  steps: off, +3 dB, +6 dB, +9 dB, with a limiter so loud parts do not
  distort. The level is kept for the next video.
- **Pause** stops picture and sound and shows the time, for example
  "Pause  12:34 / 1:58:20" (the picture's time / the video's length; it
  follows a seek while paused); A goes on exactly where it stopped. Locked
  while paused, the GBA sleeps.
- **The end**: the last picture stays with "End"; A goes back to the list.
- When the card cannot keep up for a moment, the sound goes on and the
  pictures catch up at the next keyframe (with Frame rate *Auto*, frames
  that may be skipped are skipped first).

### Lock

L+R locks the keys: nothing works until START is held for 1 second
("Unlocked"). Settings > Lock chooses what the screen does:

- **Screen off** (default): the screen goes black and only the sound
  plays (it saves power). After the unlock the picture comes back at the
  next keyframe, in step with the sound.
- **Screen on**: playback goes on as it is ("Locked" shows briefly).

Locked while paused or at the end, the GBA sleeps (as in the list) until
START is held for 1 second.

```screens
screens-playing.png 10 Locked, screen off
screens-playing.png 11 Unlocked: back at the next keyframe
screens-playing.png 14 Locked, screen on
```

## Songs (MP3 and GAC)

gbavideo plays `.mp3` files and the `.gac` files of gbamp3's converter
(GAC version 4) from the same folders as the videos; they are listed with
them. A **stereo GAC file plays in stereo** by itself (left and right
through headphones, 8 bits each, exactly as gbamp3 plays it; the screen
says "stereo"). Everything else is **mono**, 9 bits: mono GAC files, MP3
files (a stereo MP3's two channels are mixed) and videos.

- **MP3**: MPEG-1, 2 and 2.5 Layer III, 8 to 48 kHz, constant or variable
  bitrate up to 320 kbps, with or without ID3 tags. It is decoded with
  gbamp3's Helix MP3 decoder in its mono mode and played at 32768 Hz (the
  highest frequencies of a 44.1 or 48 kHz song are left out, as in gbamp3).
- **GAC**: gbamp3's converted songs, at 32768 or 44151 Hz, played as
  converted (lossless to the GAC file). A GAC file of an older gbamp3
  version is refused ("convert it again with gbamp3").
- **The screen**: the song's title, artist and album (from its tags; the
  file name when it has none), a progress bar with the time and the
  length, and the format. White, as the menus.

```screens
screens-songs.png 0 A video and songs in the list
screens-songs.png 1 A song playing
screens-songs.png 2 Paused, with a line of subtitles
screens-songs.png 3 90° right
screens-songs.png 4 The SELECT menu of a song
```

Everything else is as for a video:

- **Keys**: A pause / play (at the end: back to the list), Left / Right seek
  by the seek step (hold: repeats; the song goes on when you let go), Up /
  Down Volume Boost, START bookmark, SELECT menu, L+R lock (Screen off: the
  screen goes black, the song plays on), hold START 1 s to unlock. Locked
  while paused or at the end, the GBA sleeps.
- **Bookmarks** are saved per song (the time); the list shows them, and
  *Play from save* starts exactly there.
- **Seeking**: a GAC song jumps exactly to the time; an MP3 to about the
  time (by its size, or by its table of contents when it has one: most
  variable-bitrate MP3s). A seek step of 30 minutes jumps at once.
- **The SELECT menu**: *Continue*, *Back to list (save / without saving)*,
  *Angle*, *Subtitles* and *Seeking* as for videos (*Screen* is only for
  videos). Angle turns the song's screen and the D-pad.
- **Subtitles** (lyrics, for example): a `.srt` with the song's name beside
  it (`Song.srt` for `Song.mp3`), or any `.srt` on the card through *Import
  Subtitles*, with the same timing, size, position and style settings.
- **Settings** (Lock, Volume Boost, default settings for new files) apply
  to songs too.

## The SELECT menu

SELECT during playback pauses the video and opens the menu (its title is the
video's name). Up / Down choose, A opens a row, B or SELECT closes the menu
(*Continue*). Playback goes on only if it was playing before.

- **Continue**: back to the video; it goes on at once (after switching
  subtitles on or Import Subtitles it may take up to a second: the video is
  read again from its last keyframe).
- **Back to list (save)**: saves a bookmark at the picture on screen and
  goes back to the list.
- **Back to list (without saving)**: back to the list; an older bookmark is
  kept as it was.
- **Angle** (this video): *Normal*, *90° right*, *90° left*, *Upside down*.
  The picture turns at once (hold the GBA turned: a sideways picture uses
  the screen's full height, 160 by 107 pixels); messages and subtitles turn
  with it, and so does the D-pad (its directions are the picture's).
  Saved for the video.
- **Screen** (this video): how a widescreen video (one with black bars at
  the top and bottom) fills the screen. *Original* (default): as converted,
  with the bars. *Zoom*: fills the screen's height and cuts the sides (the
  picture keeps its shape). *Stretch*: fills the whole screen, nothing cut
  (the picture gets taller). *Fill*: in between, stretched at most 1.25
  times and the rest cut at the sides. The GBA scales the picture, at no
  cost. Applies to the normal and the upside-down angles (sideways the
  picture already uses the full height); a video without bars (4:3, or
  converted at 240x160 with the bars in the picture) looks the same in
  every mode. Saved for the video. With Zoom, Stretch or Fill the subtitles
  lie over the picture.
- **Subtitles** (this video): On / Off, opens the Subtitles page (below).
- **Seeking** (all files): the seek step, *1 s*, *10 s*, *1 min*, *5 min*,
  *10 min* or *30 min*.

Rows marked "(all files)" change a setting that every video and song uses; the
others belong to this video and are saved for it. A video played for the
first time starts with the default settings (Settings > Change default
settings). A choice list marks the current value with a
tick; A chooses, B leaves it unchanged.

```screens
screens-playing.png 4 The SELECT menu
screens-playing.png 5 Angle
screens-playing.png 20 Screen (this video)
screens-playing.png 6 Seek step (all files)
screens-playing.png 8 90° right, paused
screens-playing.png 12 90° left
screens-playing.png 13 Upside down
```

## Subtitles

gbavideo reads `.srt` files straight from the card, as they are: UTF-8 (with
or without a BOM), UTF-16, Windows-1252 (Western), Windows-1250 (Central
European) and Windows-1251 (Cyrillic), found by their letters. Tags such as
`<i>` or `{\an8}` are left out; broken files (missing numbers, odd blank
lines, overlapping cues) are read as well as they can be. Latin, Greek and
Cyrillic letters are shown; letters the font lacks show as "?". A file's
first 3200 cues are used (a film has 1000 to 1800).

The text is white, centred and wrapped at the edge of the screen (nothing
is cut off); it turns with the angle. At the bottom of a widescreen video it
sits in the black bar when it fits.

```screens
screens-subtitles.png 0 Medium, Border (default)
screens-subtitles.png 2 Big, Bars
screens-subtitles.png 3 Small, Border
screens-subtitles.png 4 Half-transparent bars, Top
screens-subtitles.png 6 90° right
screens-subtitles.png 8 16:9 video: in the black bar
```

### The Subtitles page

SELECT > Subtitles. Up / Down choose, A changes or opens, B goes back to the
menu.

- **Subtitles: On / Off** (this video). On by itself when a file is linked
  or found. When Off, the rows below are grey.
- **Import Subtitles**: choose any `.srt` on the card (the linked file's
  name shows at the right, "(none)" when there is none).
- **Timing (this video)**: the offset now; *Timing +1 s*, *-1 s*,
  *+100 ms*, *-100 ms* change it. "+" shows the subtitles later, "−" earlier.
- **Size** (this video): *Small* (a small, thin font; Latin letters only:
  other text is drawn in Medium), *Medium* (default), *Big*. A cue too
  large for the screen is drawn one size smaller.
- **Position** (this video): *Top* or *Bottom* (default).
- **Style** (this video): *Border* (a black outline, default), *Bars*
  (black bars behind the lines), *Half-transparent bars*.

Size, position and style are saved for the video; a new video starts with
those of Settings > Change default settings.

```screens
screens-subtitles.png 9 The menu with Subtitles On
screens-subtitles.png 10 The Subtitles page
screens-subtitles.png 11 Timing changed
screens-subtitles.png 18 Subtitles Off: the rest grey
```

### Import Subtitles

A browser from the card's root ("SD card") that lists folders and `.srt`
files only. A opens a folder or links the file to this video (it is saved,
and replaces the `.srt` with the video's name); B goes up a folder, and from
the root back to the Subtitles page. If an imported file is later deleted,
the `.srt` with the video's name is used again.

After the menu a message says when subtitles are on but there is no file,
the file has no cues, or it cannot be read.

```screens
screens-subtitles.png 14 Import: the card's root
screens-subtitles.png 16 Folders and .srt files only
screens-subtitles.png 17 Linked
```

## Settings

SELECT in the file list. Up / Down choose a row, A changes it (or opens its
choices), B or SELECT goes back to the list. Changes are saved when you
leave.

| Row | Values (default first) | What it does |
|---|---|---|
| Lock | **Screen off**, Screen on | What the screen does when L+R locks during playback |
| Frame rate | Full, Half, **Auto** | Below |
| Volume Boost | **Off**, On | Up / Down change the sound level during playback when On |
| Change default settings | | Below |
| About | | Six pages: version, keys, licence, credits; Left / Right turn the pages, B goes back |

The seek step is chosen in the SELECT menu during playback (*Seeking*).

```screens
screens-settings.png 0 Settings
screens-settings.png 1 Frame rate
screens-settings.png 2 Change default settings
screens-settings.png 3 Screen (new videos)
screens-settings.png 4 About (page 1 of 6)
```

**Frame rate.** A video converted with *skippable frames* (the converter's
default) has every second frame marked as one the player may leave out.
*Full* shows every frame. *Half* never decodes the skippable frames (half
the pictures, all the sound; it needs less of the GBA). *Auto* (default)
leaves them out only when the player falls behind. Videos without skippable
frames always play in full.

**Change default settings.** The settings a video starts with when it is
played for the first time (videos already played keep their own, changed
in the SELECT menu):

| Row | Values (default first) |
|---|---|
| Angle | **Normal**, 90° right, 90° left, Upside down |
| Screen | **Original**, Zoom, Stretch, Fill |
| Subtitles | **On**, Off |
| Subtitle size | Small, **Medium**, Big |
| Subtitle position | Top, **Bottom** |
| Subtitle style | **Border**, Bars, Half-transparent bars |
| Reset to default | sets all of them back to the defaults (bold) |

Subtitle timing and Import Subtitles belong to one video only, so they are
not here.

## The PC converter

The GBA Video Converter turns any video FFmpeg reads (mp4, mkv, avi, mov,
webm, mpg, wmv and more; H.264, H.265, VP9, AV1, MPEG-4 and others) into
`.gbvideo` files. It has a window (`gbvideo-converter`) and a command line
(`gbvconv`); both make the same file from the same settings.

![The converter window (picture: Big Buck Bunny, © 2008 Blender Foundation, www.bigbuckbunny.org, CC BY 3.0)](screens/converter.png)

### Installing

| System | Download | Start |
|---|---|---|
| Windows 10 / 11, 64-bit | `gbvideo-converter-4.2-windows-x64.zip` | `gbvideo-converter.exe` |
| Linux x86-64 (glibc 2.35 or newer: Ubuntu 22.04, Debian 12, Fedora 36 or newer) | `gbvideo-converter-4.2-linux-x86_64.tar.gz` | `./gbvideo-converter` |

Unpack the whole archive and keep its files together; Python, Qt and FFmpeg
are inside, nothing else needs to be installed.

- Windows: the program is not signed, so SmartScreen may warn the first
  time (*More info* > *Run anyway*).
- Linux: if the window does not open, install Qt's X11 libraries:
  `sudo apt install libxcb-cursor0 libxkbcommon-x11-0 libegl1` (Fedora:
  `sudo dnf install xcb-util-cursor libxkbcommon-x11`).
- The command line converter is in the same folder: `gbvconv`
  (`gbvconv.exe`).

From the source instead (Python 3.10 or newer, Windows or Linux):
`pip install -r converter/requirements.txt`, then `python -m
gbvideo_converter` in the `converter` folder for the window, or `python
converter/gbvconv.py IN OUT` for the command line.

### The window

1. **Add videos…** (or drop files on the window). Each video is a line in
   the queue on the left; *Remove* takes the selected one out.
2. **Look at it**: click or drag on the timeline (Left / Right one frame,
   Page Up / Down 10 s). The left picture is the source, the right one the
   GBA screen as the player shows it. *Show encoded* shows the picture
   after compression (slower).
3. **Trim** (optional): *Start here* / *End here* at the picture shown, or
   type the times; *Whole video* undoes it.
4. **Settings** (right; below). They belong to the selected video; new
   videos get the settings shown; *Use these settings for all* copies the
   picture and sound settings to every video in the queue; *Reset settings
   to default* sets the selected video's settings (and those of videos added
   later) back to the defaults (bold in the table).
5. **Convert all**: the videos are converted one after another; the bar
   shows the progress, the speed and the time left; *Cancel* stops (nothing
   half-written is left). A video that fails is marked with the reason and
   the others go on.
6. Copy the `.gbvideo` files (and `.srt` files) to `/gbavideo` on the card.

The window remembers its settings, the output folder and its size. *Copy
command* puts the matching `gbvconv` command on the clipboard. Help >
*Settings explained* describes every setting.

### Settings

| Setting | Values (default first) | What it does |
|---|---|---|
| Size | **Auto (fits the video)**, 240x160, 240x136 (16:9), 240x100 (2.4:1) | The picture on the GBA, always the full width. *Auto*: a widescreen video (with Fit: Black bars) keeps only its picture lines and the player draws the bars, so its Screen setting (Zoom, Stretch, Fill) can fill the screen; other videos get 240x160. Wide sizes need less data. The player never makes it smaller. |
| Fit | **Black bars**, Crop, Stretch | How the video fills that size: the whole picture with bars, filled and cut at the edges, or filled and distorted. Keep Black bars for widescreen videos (the GBA's Screen setting fills the screen); Crop fills the screen with a 4:3 video. |
| Frame rate | 15, 20, 24, **30** fps | The GBA's 59.73 Hz screen / 4, / 3, / 2.5, / 2. 30 fps with the peak rate of 200 KiB/s is the optimal setting: the smoothest motion with the detail of 24 fps at 160 (see *Frame rate and peak rate* below). 24 fps keeps every picture of a film made at 24 fps (each shown for 2 and 3 refreshes in turn) and needs less data (for slower cards). 20 fps needs even less. |
| Quality | Low, **Medium**, High | Higher keeps more detail and makes bigger files. |
| Peak rate | **200 KiB/s** (0 = no cap) | The most data the GBA reads from the card in any second (picture, sound and padding). Lower it if playback stutters on a slow card (below). |
| Skippable frames | **On** | Every second frame may be left out by the player (Frame rate Auto / Half). About 20 % bigger files. |
| Sound format | **GAC**, No sound | Always mono. GAC (gbamp3's codec) sounds clean with little data (about 9.3 KiB/s at 32768 Hz). |
| Level | **Louder**, Louder and even out, As in the video | *Louder*: the sound as loud as it goes without clipping (films are often mixed 20–30 dB below full volume, too quiet for the GBA speaker); *even out* also makes quiet speech louder next to loud scenes. |
| Sound rate | 10512, 13379, 18157, 21024, 26758, **32768** Hz | 32768 Hz is the GBA sound output's own rate and sounds clearest; lower rates need less data and sound duller. The GBA plays the sound noise shaped (as gbamp3). |
| Volume | **0 dB** (−20 to +20) | Louder or softer sound (after the level). |
| Title | the video's name | Stored in the file. |
| Output | `<name>.gbvideo` next to the video | Or a folder for new files (*Folder…*), or any name (*…*). Existing files are replaced only after a Yes. |
| Subtitles | **Copy** | A `.srt` with the video's name is copied next to the output with the output's name, so the GBA finds it. |
| CPU cores | all | How many encoder processes run; the file is the same with any number. |

**Frame rate and peak rate: 30 fps and 200 KiB/s are optimal.** The
default settings, 30 fps with a peak rate of 200 KiB/s, give the smoothest
motion the GBA can show (each picture two screen refreshes) with the same
detail as 24 fps at 160 KiB/s. Measured with the player's own decoder
(picture quality against the source, higher is better; 1 dB or less is hard
to see) and on the cart models (late pictures):

| | 30 fps, **200** (default) | 24 fps, 160 | 30 fps, 160 | 30 fps, 104 |
|---|---|---|---|---|
| Fast pan, picture (average / worst second) | **30.2 / 25.5 dB** | 29.8 / 24.1 dB | 27.3 / 20.9 dB | 24.0 / 20.7 dB |
| Film, picture (average / worst second) | **28.4 / 28.2 dB** | 28.3 / 28.1 dB | 28.3 / 27.8 dB | 27.7 / 25.3 dB |
| Normal card (SuperCard, EverDrive, Omega) | **smooth** | smooth | smooth | smooth |
| Slower card, fast pan | late pictures, sound breaks up | some late pictures | many late pictures | smooth |

On the normal cards the three test videos (a fast pan, a film, a Mandelbrot
zoom) played at 30 fps and 200 KiB/s without a single late picture, skipped
picture or gap in the sound.

The one condition is a card fast enough for 200 KiB/s: the card speed test
ROM should show about 500 KiB/s or more. If a video stutters on your card,
lower the peak rate:

- **160 KiB/s** (or 24 fps at 160): a little less detail in fast scenes,
  needs about 400 KiB/s.
- **104 KiB/s**: for a slow card; fast scenes look washed out.

A higher peak rate gives sharper fast scenes, never smoother playback: if a
video stutters, lower it, not raise it. 24 fps remains the choice for a film
on a slower card (it needs less data than 30 fps for the same picture).

**The size estimate** (bottom right) shows the expected file size and data
rate for the settings and the trimmed length, for a typical film (worked out
from measured films), and the most it can be (the peak rate for the whole
length). A still picture needs about a quarter of the typical size; noise,
grain or fast pans run up to the peak rate. With several videos in the
queue it adds them up. A typical film at the defaults needs about 68 KiB/s:
about 480 MiB for two hours.

### The command line

```
gbvconv INPUT OUTPUT.gbvideo [options]            (the package; Windows: gbvconv.exe)
python converter/gbvconv.py INPUT OUTPUT [options] (from the source)
gbvconv --info FILE.gbvideo                       what a file holds
```

| Option | Values (default first) |
|---|---|
| `--size` | `auto` (default), `240x160`, `240x136`, `240x100` |
| `--fit` | `bars`, `crop`, `stretch` |
| `--fps` | `30` (default), `24`, `20`, `15` |
| `--quality` | `medium`, `low`, `high` |
| `--peak-rate KIB` | `200`; `0` = no cap |
| `--skippable` / `--no-skippable` | on |
| `--audio` | `gac`, `none` (`adpcm`, `pcm`: for tests) |
| `--level` | `auto`, `dynamic`, `off` |
| `--rate HZ` | `32768` |
| `--gain DB` | `0` |
| `--title TEXT` | the input's name |
| `--start S`, `--duration S` | convert a part (seconds) |
| `--keyint S` | `4`: the most seconds between keyframes (the seek precision); a GOP that reaches it ends where the picture changes most |
| `--workers N` | the number of CPU cores |
| `--stats FILE`, `--quiet` | a JSON summary; no progress line |

It shows the progress and ends with a summary (size, KiB/s, peak, frames).
`gbvconv --help` lists every option, also the encoder details.

### Speed

The encoder uses every CPU core. On a 4-core PC a film converts at about
90 frames per second: a 2-hour film in about 26 minutes, about half that on
8 cores.

## Supported carts

| Cart | Notes |
|---|---|
| SuperCard SD (and compatible SuperCard models) | |
| EZ-Flash Omega and Omega Definitive Edition | Start the ROM from the SD card, not from NOR. |
| EverDrive GBA (X5, Mini) | |

The cart is found by itself at start. Holding L+R while gbavideo starts uses
the SuperCard driver without checking for the other carts. gbavideo has been
tested on emulator models of these carts; reports from real hardware are
welcome.

## About / licence

gbavideo 5.0

© 2026 halimj · halimj.itch.io · halimj.itch.io

License: GPL-3.0-or-later, with an additional permission for linking with the Helix MP3 decoder (in NOTICES.md). gbavideo is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version.

No warranty. gbavideo is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

Source code: github.com/Xinon232/gbavideo

### Credits

Ausar's GBA Video Player — GPL-3.0. The video codec and the frame timing (github.com/ArcheyChen/gba_video), used with Ausar's permission.

GBA Video Studio by CompuMaxx — GPL-3.0. The converter window follows its editor; it showed IMA ADPCM for GBA video (github.com/CompuMaxx/gba-video-studio).

SuperFW by David Guillen Fandos — GPL-3.0-or-later. The SuperCard SD driver, the font renderer and the font packs (superfw.davidgf.net).

krikzz — MIT. The EverDrive GBA SD code (edio-gba), ported in gbaSD.

gbaSD by halimj — GPL-3.0-or-later. Cart detection, the EZ-Flash Omega driver (written after the EZ-Flash Omega kernels, Apache 2.0) and the EverDrive driver (github.com/Xinon232/gbaSD).

FatFs by ChaN — BSD-style licence. The FAT32 / exFAT file system.

Helix MP3 decoder — RealNetworks Public Source License 1.0. Helix DNA Client technology included. Copyright (c) RealNetworks, Inc., 1995-2002. All rights reserved. By Jon Recker and Ken Cooke; gbamp3's modified copy (through arduino-libhelix by Phil Schatzmann). It plays the MP3 songs.

gbamp3 by halimj — GPL-3.0-or-later. The song player's file reading, metadata reader, GAC decoder and resampler (github.com/Xinon232/gbamp3).

Fonts: UNSCII by Viznut (GPL; with public-domain Fixedsys Excelsior glyphs); GNU Unifont by Roman Czyborra, Paul Hardy and contributors (GPL-2.0-or-later with the GNU font embedding exception); the 5x7 font from gbamp3 by halimj (GPL-3.0-or-later).

The converter package: FFmpeg 9.0.2 (LGPL-2.1-or-later build, its source beside the package and inside it) with dav1d (BSD-2-Clause); Qt 6 and Qt for Python (LGPL-3.0); NumPy (BSD-3-Clause); Python (PSF License); the PyInstaller bootloader (GPL-2.0 with its exception).
