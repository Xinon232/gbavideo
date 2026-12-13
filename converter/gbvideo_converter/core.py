# halimj, 2026. GPL-3.0-or-later.
"""The converter window's model, without Qt: the settings of a conversion,
the gbvconv options they make (the window converts through the same
gbvconv.convert as the command line), the size estimate, the preview
pictures (from ffmpeg, with gbvconv's own scaling filter) and the .srt copy."""
import os
import shutil
import subprocess
import tempfile

import numpy as np

from . import _here  # noqa: F401  (gbvconv is on the path)
import gbvconv

SIZES = [('auto', 'Auto (fits the video)'), ('240x160', '240x160 (full screen)'), ('240x136', '240x136 (16:9)'), ('240x100', '240x100 (2.4:1 cinema)')]
FITS = [('bars', 'Black bars (whole picture)'), ('crop', 'Crop to fill'), ('stretch', 'Stretch')]
FPS = [('15', '15 fps'), ('20', '20 fps'), ('24', '24 fps'), ('30', '30 fps')]
QUALITIES = [('low', 'Low (smaller)'), ('medium', 'Medium'), ('high', 'High (larger)')]
AUDIO = [('gac', 'GAC'), ('none', 'No sound')]   # 3.0: ADPCM and PCM only on the command line (tests)
LEVELS = [('auto', 'Louder (recommended)'), ('dynamic', 'Louder, even out quiet and loud parts'), ('off', 'As in the video')]
RATES = list(gbvconv.AUDIO_RATES)

DEFAULTS = dict(size='auto', fit='bars', fps='30', quality='medium', peak_rate=gbvconv.DEFAULT_PEAK_RATE,
                skippable=True, audio='gac', level='auto', rate=32768, gain=0.0, copy_srt=True)
SETTINGS_VERSION = 5           # 2.0: GAC and levelling the new defaults (2), 24 fps (3); 3.0: Auto size, peak rate 160 (4); 4.2: 30 fps, 200 (5): saved older settings take them


def clean_settings(s):
    """The encoding settings with every key present and valid (from a saved
    or edited dict)."""
    out = dict(DEFAULTS)
    for k, v in (s or {}).items():
        if k not in DEFAULTS:
            continue
        try:
            if k in ('peak_rate', 'gain'):
                v = float(v)
            elif k == 'rate':
                v = int(v)
            elif k in ('skippable', 'copy_srt'):
                v = v if isinstance(v, bool) else str(v).lower() in ('1', 'true', 'yes')
            else:
                v = str(v)
        except (TypeError, ValueError):
            continue
        out[k] = v
    if out['size'] not in dict(SIZES):
        out['size'] = DEFAULTS['size']
    if out['fit'] not in dict(FITS):
        out['fit'] = DEFAULTS['fit']
    if out['fps'] not in dict(FPS):
        out['fps'] = DEFAULTS['fps']
    if out['quality'] not in dict(QUALITIES):
        out['quality'] = DEFAULTS['quality']
    if out['audio'] not in dict(AUDIO):
        out['audio'] = DEFAULTS['audio']
    if out['level'] not in dict(LEVELS):
        out['level'] = DEFAULTS['level']
    if not 4000 <= out['rate'] <= 65536:
        out['rate'] = DEFAULTS['rate']
    if out['peak_rate'] != 0 and not 16 <= out['peak_rate'] <= 4096:
        out['peak_rate'] = DEFAULTS['peak_rate']
    return out


class Job:
    """One video in the queue: its source, trim, title, output and settings."""
    _next = 1

    def __init__(self, source, info, settings, out_dir=None, kind='video'):
        self.kind = kind                      # 'video' (.gbvideo) or 'song' (.gac)
        self.id = Job._next
        Job._next += 1
        self.source = os.path.abspath(source)
        self.info = info
        self.settings = clean_settings(settings)
        self.start = 0.0
        self.end = None                       # None: to the end
        self.title = os.path.splitext(os.path.basename(source))[0]
        self.output = default_output(self.source, out_dir, '.gbvideo' if kind == 'video' else '.gac')
        self.status = 'Waiting'
        self.message = ''
        self.summary = None

    @property
    def name(self):
        return os.path.basename(self.source)

    def duration(self):
        """Seconds the conversion covers (None when the source's length is unknown)."""
        total = self.info.get('duration')
        end = self.end if self.end is not None else total
        if end is None:
            return None
        return max(0.0, end - self.start)

    def argv(self, workers=None):
        """The gbvconv options of this job (what `gbvconv.py` would be given)."""
        s = self.settings
        a = [self.source, self.output, '--size', s['size'], '--fit', s['fit'], '--fps', s['fps'],
             '--quality', s['quality'], '--peak-rate', f'{s["peak_rate"]:g}',
             '--skippable' if s['skippable'] else '--no-skippable', '--audio', s['audio']]
        if s['audio'] != 'none':
            a += ['--rate', str(s['rate']), '--level', s['level']]
        if s['gain']:
            a += ['--gain', f'{s["gain"]:g}']
        a += ['--title', self.title]
        if self.start > 0:
            a += ['--start', f'{self.start:.3f}']
        total = self.info.get('duration')
        if self.end is not None and (total is None or self.end < total - 0.001):
            a += ['--duration', f'{max(0.001, self.end - self.start):.3f}']
        if workers:
            a += ['--workers', str(workers)]
        return a

    def work(self):
        """What the convert thread does: (id, kind, gbvconv options or (source, output), copy .srt)."""
        if self.kind == 'video':
            return (self.id, 'video', self.argv() + ['--quiet'], self.settings['copy_srt'])
        return (self.id, 'song', (self.source, self.output), False)


VIDEO_EXT = ('.mp4', '.mkv', '.avi', '.mov', '.webm', '.m4v', '.mpg', '.mpeg', '.ts', '.m2ts', '.wmv', '.flv',
             '.ogv', '.3gp', '.vob', '.gif')
AUDIO_EXT = ('.mp3', '.wav', '.flac', '.ogg', '.oga', '.opus', '.m4a', '.aac', '.wma', '.aif', '.aiff', '.mka',
             '.ape', '.wv', '.mp2', '.ac3')
SONG_RATE = 32768                  # the GBA sound output's own rate: no false tones (44.1 kHz has them)


def wanted(name):
    """A file a dropped folder contributes (by its extension)."""
    return os.path.splitext(name)[1].lower() in VIDEO_EXT + AUDIO_EXT


def _has_audio(path):
    p = subprocess.run([gbvconv.find_ffmpeg(), '-hide_banner', '-nostdin', '-i', path], capture_output=True,
                       **gbvconv.popen_kw())
    return ' Audio: ' in p.stderr.decode('utf-8', 'replace')


def make_job(path, out_dir=None):
    """A Job for a video (with a picture) or a song (sound only, or a music
    file whose picture is just its cover). ConvertError when neither."""
    path = os.path.abspath(path)
    if not os.path.isfile(path):
        raise gbvconv.ConvertError(f'{path}: no such file')
    if os.path.splitext(path)[1].lower() not in AUDIO_EXT:
        try:
            return Job(path, gbvconv.probe(path), DEFAULTS, out_dir)
        except gbvconv.ConvertError:
            if not _has_audio(path):
                raise
    elif not _has_audio(path):
        raise gbvconv.ConvertError(f'{os.path.basename(path)}: no sound ffmpeg can read')
    return Job(path, dict(duration=None), DEFAULTS, out_dir, kind='song')


def default_output(source, out_dir=None, ext='.gbvideo'):
    stem = os.path.splitext(os.path.basename(source))[0]
    return os.path.join(out_dir or os.path.dirname(os.path.abspath(source)), stem + ext)


def command_line(argv):
    """The command that converts the same (for the user to copy)."""
    import shlex
    import sys
    if sys.platform == 'win32':
        quote = subprocess.list2cmdline
        args = quote([x for x in argv if x != '--quiet'])
    else:
        args = ' '.join(shlex.quote(x) for x in argv if x != '--quiet')
    prog = 'gbvconv' if getattr(sys, 'frozen', False) else 'python3 converter/gbvconv.py'
    return f'{prog} {args}'


# --------------------------------------------------------------------------
# Size estimate
# --------------------------------------------------------------------------
# Picture data of a typical film (Big Buck Bunny, Phase 0 measurements at
# 240x160 / 20 fps / medium without skippable frames: 47 KiB/s) and how the
# settings scale it (measured: picture size, quality, frame rate, skippable
# frames). Content changes it a lot: a still picture needs a quarter, noise or
# fast pans run into the cap.
_FILM_VIDEO_KIBS = 47.0
_SIZE_F = {'auto': 0.89, '240x160': 1.0, '240x136': 0.89, '240x100': 0.72}   # (auto: a 16:9 film)
_QUALITY_F = {'low': 0.92, 'medium': 1.0, 'high': 1.23}
_FPS_F = {'15': 0.99, '20': 1.0, '24': 1.09, '30': 1.18}   # (30: measured, Big Buck Bunny uncapped against 24)
_SKIP_F = 1.22
_WORST_VIDEO_KIBS = 230.0        # colour noise, all I-frames, 240x160 at 20 fps


def estimate(settings, seconds):
    """dict(typical / most bytes, typical / peak KiB/s, sound KiB/s) of a
    conversion of `seconds`; typical is a film like the Phase 0 one."""
    s = clean_settings(settings)
    fps = float(gbvconv.FPS_CHOICES[s['fps']])
    # GAC: about 9.3 KiB/s at 32768 Hz (a film clip, 2.0)
    audio = {'gac': s['rate'] * 0.29, 'adpcm': s['rate'] / 2.0, 'pcm': float(s['rate']), 'none': 0.0}[s['audio']] / 1024
    overhead = (8 + 3) * fps / 1024 + 0.3           # packet headers, padding, index
    f = _SIZE_F[s['size']] * _QUALITY_F[s['quality']] * _FPS_F[s['fps']] * (_SKIP_F if s['skippable'] else 1.0)
    typical = _FILM_VIDEO_KIBS * f + audio + overhead
    worst = _WORST_VIDEO_KIBS * _SIZE_F[s['size']] * fps / float(gbvconv.FPS_CHOICES['20']) + audio + overhead
    cap = s['peak_rate']
    if cap:
        typical, worst = min(typical, cap), min(worst, cap)
    secs = seconds or 0.0
    return dict(typical_bytes=int(typical * 1024 * secs), max_bytes=int(worst * 1024 * secs), typical_kibs=typical,
                peak_kibs=worst, audio_kibs=audio, seconds=secs)


def human_bytes(n):
    if n >= 1 << 30:
        return f'{n / (1 << 30):.2f} GiB'
    if n >= 1 << 20:
        return f'{n / (1 << 20):.1f} MiB'
    return f'{n / 1024:.0f} KiB'


def human_time(t, decimals=1):
    """h:mm:ss.d (or m:ss.d)."""
    if t is None:
        return '?'
    t = max(0.0, t)
    h, rem = divmod(t, 3600)
    m, s = divmod(rem, 60)
    sec = f'{s:0{3 + decimals if decimals else 2}.{decimals}f}'
    return f'{int(h)}:{int(m):02d}:{sec}' if h else f'{int(m)}:{sec}'


# --------------------------------------------------------------------------
# Pictures for the preview
# --------------------------------------------------------------------------
def _run_ffmpeg(args, timeout=30):
    exe = gbvconv.find_ffmpeg()
    p = subprocess.run([exe, '-v', 'error', '-nostdin', *args], capture_output=True, timeout=timeout,
                       **gbvconv.popen_kw())
    return p


def source_size(info, max_w=960, max_h=540):
    """The size the source is shown at (its display aspect, at most max_w x max_h)."""
    w, h = info.get('width') or 320, info.get('height') or 240
    k = min(1.0, max_w / w, max_h / h)
    return max(2, int(w * k) // 2 * 2), max(2, int(h * k) // 2 * 2)


def grab(path, t, info, settings=None, want_source=True, max_w=960, max_h=540):
    """The pictures at time t: (source RGB at its display aspect or None,
    GBA picture RGB 240 x coded height or None). The GBA one goes through
    gbvconv's own scaling filter, as in the conversion."""
    out = {}
    with tempfile.TemporaryDirectory(prefix='gbv-preview-') as d:
        chains, outs = [], []
        if want_source:
            sw, sh = source_size(info, max_w, max_h)
            chains.append(f'scale={sw}:{sh}:flags=bicubic,setsar=1,format=rgb24')
            outs.append(('source', sw, sh))
        if settings is not None:
            s = clean_settings(settings)
            height, picture = gbvconv.size_of(s['size'], s['fit'], info.get('width', 0), info.get('height', 0))
            chains.append(gbvconv.scale_filter(height, s['fit'], picture) + ',format=rgb24')
            outs.append(('gba', 240, height))
        if not chains:
            return None, None
        n = len(chains)
        fc = f'[0:v]split={n}' + ''.join(f'[i{k}]' for k in range(n)) + ';' + \
            ';'.join(f'[i{k}]{c}[o{k}]' for k, c in enumerate(chains))
        args = ['-ss', f'{max(0.0, t):.3f}', '-i', path, '-filter_complex', fc]
        for k, (name, _, _) in enumerate(outs):
            args += ['-map', f'[o{k}]', '-frames:v', '1', '-f', 'rawvideo', '-y', os.path.join(d, name + '.rgb')]
        _run_ffmpeg(args)
        for name, w, h in outs:
            f = os.path.join(d, name + '.rgb')
            if os.path.exists(f) and os.path.getsize(f) >= w * h * 3:
                out[name] = np.fromfile(f, np.uint8)[:w * h * 3].reshape(h, w, 3)
    return out.get('source'), out.get('gba')


def gba_screen(pic, settings):
    """The 240x160 GBA screen with the picture (240 x coded height) where the
    player puts it, in the GBA's 5-bit colour."""
    s = clean_settings(settings)
    height = pic.shape[0] if pic is not None else 160   # (3.0: Auto sizes from the source)
    screen = np.zeros((160, 240, 3), np.uint8)
    if pic is not None:
        y = ((160 - height) // 2) & ~1
        p = pic & 0xF8
        screen[y:y + height] = p | (p >> 5)
    return screen


def encoded_picture(pic, settings):
    """The picture as the GBA shows it after encoding (a keyframe of a GOP of
    one frame, with the settings' quality): 240 x coded height RGB."""
    s = clean_settings(settings)
    height = pic.shape[0]
    prm = dict(gbvconv.PRESETS[s['quality']])
    prm.update(skippable=False, peak_bytes=0, win=20, fps=20.0, motion=False, force_i=0.7, i_weight=3.0,
               train_max=20000, kmeans_iter=12, mc_max_updates=6)
    enc = gbvconv.GopEncoder(height, prm)
    enc.force = None
    fr = gbvconv.Frame(pic, prm['var_thr'])
    cbk = enc.train([fr])
    _, shown = enc.encode_i(fr, cbk, enc.quantise(fr, cbk))
    v = gbvconv.yuv_to_rgb555(*shown).astype(np.uint16)
    rgb = np.stack([(v & 31), (v >> 5) & 31, (v >> 10) & 31], -1).astype(np.uint8)
    return (rgb << 3) | (rgb >> 2)


# --------------------------------------------------------------------------
# Subtitles
# --------------------------------------------------------------------------
def find_srt(source):
    """The .srt with the video's name in its folder (any case), or None."""
    folder = os.path.dirname(os.path.abspath(source))
    stem = os.path.splitext(os.path.basename(source))[0].lower()
    try:
        names = os.listdir(folder)
    except OSError:
        return None
    for n in sorted(names):
        b, e = os.path.splitext(n)
        if e.lower() == '.srt' and b.lower() == stem:
            return os.path.join(folder, n)
    return None


def copy_srt(source, output):
    """Copies the source's .srt beside the output as <output name>.srt (the
    GBA reads it as it is). Returns the new path, or None when there is no
    .srt or it is already there."""
    srt = find_srt(source)
    if not srt:
        return None
    dst = os.path.splitext(output)[0] + '.srt'
    if os.path.abspath(srt) == os.path.abspath(dst):
        return None
    if os.path.exists(dst) and os.path.normcase(os.path.abspath(srt)) == os.path.normcase(os.path.abspath(dst)):
        return None
    shutil.copyfile(srt, dst)
    return dst
