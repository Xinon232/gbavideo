# halimj, 2026. GPL-3.0-or-later.
"""Background work of the converter window: the conversions, one after the
other (videos through gbvconv.convert, which runs the encoder in processes
of its own; songs through gacsong, gbamp3's GAC converter)."""
import os
import subprocess
import threading
import time
import traceback

from PySide6.QtCore import QObject, QThread, Signal

from . import core
import gacsong
import gbvconv


class ConvertThread(QThread):
    """Converts the queued jobs in turn: (job id, 'video', gbvconv options,
    copy .srt) through gbvconv, (job id, 'song', (source, output), _)
    through gbamp3's GAC encoder at 32768 Hz stereo."""
    job_started = Signal(int)
    progress = Signal(int, float)                      # job, fraction done
    job_done = Signal(int, dict)
    job_failed = Signal(int, str)
    job_cancelled = Signal(int)

    def __init__(self, jobs, ffmpeg, parent=None):
        super().__init__(parent)
        self.jobs = list(jobs)
        self.ffmpeg = ffmpeg
        self._cancel = threading.Event()

    def cancel(self):
        self._cancel.set()

    def cancelled(self):
        return self._cancel.is_set()

    def run(self):
        for job_id, kind, what, copy_srt in self.jobs:
            if self._cancel.is_set():
                self.job_cancelled.emit(job_id)
                continue
            self.job_started.emit(job_id)
            last = [0.0]

            def tell(frac, job_id=job_id):
                now = time.monotonic()
                if now - last[0] >= 0.1 or frac >= 1:
                    last[0] = now
                    self.progress.emit(job_id, float(frac))
            try:
                if kind == 'song':
                    src, dst = what
                    gacsong.convert(src, dst, self.ffmpeg, core.SONG_RATE, channels=2, overwrite=True,
                                    progress=lambda f, m: tell(f), cancel=self._cancel.is_set)
                    self.job_done.emit(job_id, dict(bytes=os.path.getsize(dst)))
                    continue
                a = gbvconv.parse_options(what)
                summary = gbvconv.convert(a, progress=lambda p: tell(min(1.0, p['frames'] / p['expected'])
                                                                     if p['expected'] else 0.0),
                                          cancel=self._cancel.is_set)
                if copy_srt:
                    try:
                        summary['srt'] = core.copy_srt(a.input, a.output)
                    except OSError as e:
                        summary.setdefault('warnings', []).append(f'the subtitles were not copied: {e}')
                self.job_done.emit(job_id, summary)
            except (gbvconv.Cancelled, gacsong.Cancelled):
                self.job_cancelled.emit(job_id)
            except gbvconv.ConvertError as e:
                self.job_failed.emit(job_id, str(e))
            except SystemExit as e:              # argparse
                self.job_failed.emit(job_id, f'bad options ({e})')
            except (ValueError, OSError, subprocess.SubprocessError) as e:   # the song encoder's messages
                self.job_failed.emit(job_id, str(e))
            except Exception as e:               # a bug: say what it was
                traceback.print_exc()
                self.job_failed.emit(job_id, f'{type(e).__name__}: {e}')
class PreviewWorker(QObject):
    """Makes preview pictures in a thread of its own; request() replaces any
    request not started yet. ready(request, source, gba screen, encoded or
    None) comes back in the window's thread."""
    ready = Signal(object, object, object, object)
    failed = Signal(object, str)

    def __init__(self):
        super().__init__()
        self._cv = threading.Condition()
        self._pending = None
        self._busy = False
        self._stop = False
        self._thread = threading.Thread(target=self._loop, name='preview', daemon=True)
        self._thread.start()

    def request(self, req):
        """req: dict(path, t, info, settings, source (bool), encoded (bool), cached source picture or None)."""
        with self._cv:
            self._pending = req
            self._cv.notify()

    def idle(self):
        with self._cv:
            return self._pending is None and not self._busy

    def stop(self):
        """Ends the thread (waits for a picture being made), so that this
        object is released in the window's thread."""
        with self._cv:
            self._stop = True
            self._cv.notify()
        self._thread.join(30)

    def _loop(self):
        while True:
            with self._cv:
                while self._pending is None and not self._stop:
                    self._cv.wait()
                if self._stop:
                    return
                req, self._pending = self._pending, None
                self._busy = True
            try:
                src, pic = core.grab(req['path'], req['t'], req['info'], req['settings'], want_source=req['source'])
                enc = core.encoded_picture(pic, req['settings']) if (req['encoded'] and pic is not None) else None
                self.ready.emit(req, src, pic, enc)
            except Exception as e:
                self.failed.emit(req, str(e))
            finally:
                with self._cv:
                    self._busy = False
