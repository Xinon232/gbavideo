# halimj, 2026. GPL-3.0-or-later.
"""The Audio page (6.0): gbamp3's GAC converter in the same window as the
video converter. Music -> .gac songs for gbamp3 and gbavideo, or .gac -> MP3.
Same choices as gbamp3's GAC Converter 3.5 (gacsong = its gbacache.py), in a
smaller layout; the choices are remembered (QSettings, group audio/)."""
import os
import threading
from pathlib import Path

from PySide6.QtCore import Qt, QObject, Signal, QThread
from PySide6.QtWidgets import (
    QWidget, QVBoxLayout, QHBoxLayout, QGridLayout, QGroupBox, QLabel, QPushButton, QRadioButton, QButtonGroup,
    QLineEdit, QListWidget, QAbstractItemView, QProgressBar, QPlainTextEdit, QComboBox, QFileDialog, QCheckBox,
)

import gacsong

RATES = [(44151, '44.151 kHz (recommended)'), (32768, '32.768 kHz')]
DEFAULTS = {'direction': 'mp3_to_gac', 'output_mode': 'beside', 'output_dir': '', 'recursive': True,
            'rate': 44151, 'channels': 2, 'ffmpeg_mode': 'auto', 'ffmpeg_path': '', 'quality': 0}


class _Events(QObject):
    log = Signal(str)
    song = Signal(str)
    progress = Signal(float, str)
    done = Signal(dict)
    failed = Signal(str)


class _Run(QThread):
    """Finds the songs, then converts them (gacsong.convert_batch)."""

    def __init__(self, inputs, options, ffmpeg, events, stop, cancel, confirm_replace):
        super().__init__()
        self.inputs, self.options, self.ffmpeg, self.ev = inputs, options, ffmpeg, events
        self.stop, self.cancel, self.confirm_replace = stop, cancel, confirm_replace
        self.pairs = None

    def run(self):
        o = self.options
        try:
            out = Path(o['output_dir']).expanduser() if o['output_mode'] == 'folder' else None
            pairs = gacsong.collect(self.inputs, recursive=o['recursive'], output_dir=out, direction=o['direction'])
        except Exception as e:
            self.ev.failed.emit(str(e))
            return
        if not pairs:
            self.ev.failed.emit('No ' + ('music' if o['direction'] == 'mp3_to_gac' else '.gac') + ' files found.')
            return
        self.pairs = pairs
        total = len(pairs)
        counts = dict(succeeded=0, skipped=0, failed=0, completed=0)
        frac, running = {}, {}
        lock = threading.Lock()

        def show():
            with lock:
                names = ', '.join(running.values())
                part = (counts['completed'] + sum(frac.values())) / total
            done = counts['completed']
            self.ev.song.emit(f'{done}/{total} done' + (f'; converting: {names}' if names else ''))
            self.ev.progress.emit(part, f'{int(part * 100)}% of all songs')

        def on_start(i):
            with lock:
                running[i] = pairs[i][0].name
                frac[i] = 0.
            show()

        def on_progress(i, f, m):
            with lock:
                frac[i] = max(0., min(1., f))
            show()

        def on_result(i, status, text):
            with lock:
                frac.pop(i, None)
                name = running.pop(i, pairs[i][0].name)
            if status == 'cancelled':
                self.ev.log.emit(f'Cancelled: {name}; no files changed.')
                return
            counts['completed'] += 1
            if status == 'ok':
                counts['succeeded'] += 1
                self.ev.log.emit('Saved: ' + text)
            elif status == 'skipped':
                counts['skipped'] += 1
                self.ev.log.emit(f'Skipped: {name}: {text}')
            else:
                counts['failed'] += 1
                self.ev.log.emit(f'ERROR: {name}: {text}')
            show()

        if o['direction'] == 'mp3_to_gac':
            opts = dict(rate=o['rate'], channels=o['channels'], cover=None, overwrite=False,
                        replace=o['output_mode'] == 'replace')
        else:
            opts = dict(quality=o['quality'], overwrite=False, replace=o['output_mode'] == 'replace')
        try:
            gacsong.convert_batch(pairs, self.ffmpeg, opts, direction=o['direction'], on_start=on_start,
                                  on_progress=on_progress, on_result=on_result, cancel=self.cancel.is_set,
                                  stop=self.stop.is_set)
        except Exception as e:
            self.ev.log.emit(f'ERROR: {e}')
        self.ev.done.emit(dict(succeeded=counts['succeeded'], skipped=counts['skipped'], failed=counts['failed'],
                               remaining=total - counts['completed'], stopped=self.stop.is_set()))


class AudioPage(QWidget):
    """message(kind, title, text) and confirm(title, text) come from the window."""

    def __init__(self, store, message, confirm, parent=None):
        super().__init__(parent)
        self.store, self._message, self._confirm = store, message, confirm
        self.inputs = []                    # Path, in the order added
        self.busy = False
        self.run = None
        self.last_result = None
        self.stop_flag, self.cancel_flag = threading.Event(), threading.Event()
        self.ev = _Events()
        self.ev.log.connect(self.append_log)
        self.ev.song.connect(lambda t: self.lbl_song.setText(t))
        self.ev.progress.connect(self._progress)
        self.ev.done.connect(self._done)
        self.ev.failed.connect(self._failed)
        self._build()
        self._load()
        self.update_state()

    # ------------------------------------------------------------ layout
    def _radios(self, layout, choices, slot=None):
        group = QButtonGroup(self)
        buttons = []
        for value, text in choices:
            b = QRadioButton(text)
            b.setProperty('value', value)
            group.addButton(b)
            layout.addWidget(b)
            buttons.append(b)
        group.buttonToggled.connect(lambda *_: (slot or self._changed)())
        return group, buttons

    def _build(self):
        v = QVBoxLayout(self)
        v.setContentsMargins(6, 4, 6, 4)
        v.setSpacing(5)
        head = QHBoxLayout()
        self.lbl_direction = QLabel()
        self.lbl_direction.setStyleSheet('font-size: 15pt; font-weight: bold;')
        head.addWidget(self.lbl_direction)
        self.btn_direction = QPushButton('⇄')
        self.btn_direction.setFixedWidth(40)
        self.btn_direction.setToolTip('Switch between music -> GAC and GAC -> MP3')
        self.btn_direction.clicked.connect(self.switch_direction)
        head.addWidget(self.btn_direction)
        head.addStretch()
        self.btn_files = QPushButton('Add songs…')
        self.btn_files.clicked.connect(self.select_files)
        self.btn_folder = QPushButton('Add folder…')
        self.btn_folder.clicked.connect(self.select_folder)
        self.btn_remove = QPushButton('Remove')
        self.btn_remove.clicked.connect(self.remove_selected)
        self.btn_clear = QPushButton('Clear')
        self.btn_clear.clicked.connect(self.clear_inputs)
        for b in (self.btn_files, self.btn_folder, self.btn_remove, self.btn_clear):
            head.addWidget(b)
        v.addLayout(head)

        self.list = QListWidget()
        self.list.setSelectionMode(QAbstractItemView.ExtendedSelection)
        self.list.setMinimumHeight(70)
        self.list.setToolTip('The songs and folders to convert. Drop them here or use the buttons above.')
        v.addWidget(self.list, 1)
        self.chk_recursive = QCheckBox('Include subfolders')
        self.chk_recursive.toggled.connect(self._changed)
        v.addWidget(self.chk_recursive)

        grid = QGridLayout()
        grid.setHorizontalSpacing(8)
        self.box_rate = QGroupBox('Sample rate')
        h = QHBoxLayout(self.box_rate)
        h.setContentsMargins(6, 2, 6, 2)
        self.grp_rate, self.rate_radios = self._radios(h, RATES)
        grid.addWidget(self.box_rate, 0, 0)
        self.box_channels = QGroupBox('Channels')
        h = QHBoxLayout(self.box_channels)
        h.setContentsMargins(6, 2, 6, 2)
        self.grp_channels, self.channel_radios = self._radios(h, [(2, 'Stereo'), (1, 'Mono')])
        grid.addWidget(self.box_channels, 0, 1)
        self.box_quality = QWidget()
        h = QHBoxLayout(self.box_quality)
        h.setContentsMargins(0, 0, 0, 0)
        h.addWidget(QLabel('MP3 VBR quality (V0 highest)'))
        self.cmb_quality = QComboBox()
        self.cmb_quality.addItems([str(i) for i in range(10)])
        self.cmb_quality.currentIndexChanged.connect(self._changed)
        h.addWidget(self.cmb_quality)
        h.addStretch()
        grid.addWidget(self.box_quality, 1, 0, 1, 2)
        v.addLayout(grid)

        box = QGroupBox('Output')
        ov = QVBoxLayout(box)
        ov.setContentsMargins(6, 2, 6, 4)
        ov.setSpacing(2)
        self.grp_output, self.output_radios = self._radios(ov, [('replace', ''), ('beside', ''), ('folder', '')])
        row = QHBoxLayout()
        self.edit_out = QLineEdit()
        self.edit_out.editingFinished.connect(self._changed)
        row.addWidget(self.edit_out, 1)
        self.btn_out = QPushButton('Browse…')
        self.btn_out.clicked.connect(self.select_output)
        row.addWidget(self.btn_out)
        ov.addLayout(row)
        v.addWidget(box)

        self.btn_advanced = QPushButton('▸ Advanced')
        self.btn_advanced.setFlat(True)
        self.btn_advanced.setStyleSheet('text-align: left;')
        self.btn_advanced.clicked.connect(self.toggle_advanced)
        v.addWidget(self.btn_advanced)
        self.advanced = QGroupBox('FFmpeg')
        av = QVBoxLayout(self.advanced)
        av.setContentsMargins(6, 2, 6, 4)
        h = QHBoxLayout()
        self.grp_ffmpeg, self.ffmpeg_radios = self._radios(h, [('auto', 'Automatic'), ('manual', 'Choose executable')])
        h.addStretch()
        av.addLayout(h)
        row = QHBoxLayout()
        self.edit_ffmpeg = QLineEdit()
        self.edit_ffmpeg.editingFinished.connect(self._changed)
        row.addWidget(self.edit_ffmpeg, 1)
        self.btn_ffmpeg = QPushButton('Browse…')
        self.btn_ffmpeg.clicked.connect(self.select_ffmpeg)
        row.addWidget(self.btn_ffmpeg)
        av.addLayout(row)
        self.advanced.hide()
        v.addWidget(self.advanced)

        row = QHBoxLayout()
        self.btn_convert = QPushButton('Convert')
        self.btn_convert.setStyleSheet('font-weight: bold;')
        self.btn_convert.clicked.connect(self.start)
        self.btn_stop = QPushButton('Stop after current songs')
        self.btn_stop.clicked.connect(self.request_stop)
        self.btn_cancel = QPushButton('Cancel now')
        self.btn_cancel.clicked.connect(self.request_cancel)
        row.addWidget(self.btn_convert)
        row.addStretch()
        row.addWidget(self.btn_stop)
        row.addWidget(self.btn_cancel)
        v.addLayout(row)
        self.lbl_song = QLabel('')
        self.lbl_song.setWordWrap(True)
        v.addWidget(self.lbl_song)
        self.progress = QProgressBar()
        self.progress.setRange(0, 1000)
        self.progress.setTextVisible(False)
        v.addWidget(self.progress)
        self.lbl_status = QLabel('Add songs or a folder, then press Convert.')
        self.lbl_status.setWordWrap(True)
        v.addWidget(self.lbl_status)
        self.log = QPlainTextEdit()
        self.log.setReadOnly(True)
        self.log.setMaximumHeight(90)
        v.addWidget(self.log)
        hint = QLabel('Copy the .gac songs to the SD card: gbamp3 plays them from any folder, gbavideo from /gbavideo.')
        hint.setStyleSheet('color: gray;')
        hint.setWordWrap(True)
        v.addWidget(hint)

    # ------------------------------------------------------------ settings
    @staticmethod
    def _pick(group, value):
        for b in group.buttons():
            if b.property('value') == value:
                b.setChecked(True)

    @staticmethod
    def _picked(group, default):
        b = group.checkedButton()
        return b.property('value') if b is not None else default

    def _load(self):
        st = self.store
        s = dict(DEFAULTS)
        for k, d in DEFAULTS.items():
            val = st.value('audio/' + k, d)
            try:
                s[k] = (str(val).lower() in ('1', 'true')) if isinstance(d, bool) else type(d)(val)
            except (TypeError, ValueError):
                s[k] = d
        if s['direction'] not in ('mp3_to_gac', 'gac_to_mp3'): s['direction'] = DEFAULTS['direction']
        if s['output_mode'] not in ('replace', 'beside', 'folder'): s['output_mode'] = DEFAULTS['output_mode']
        if s['rate'] not in (32768, 44151): s['rate'] = DEFAULTS['rate']
        if s['channels'] not in (1, 2): s['channels'] = 2
        if s['ffmpeg_mode'] not in ('auto', 'manual'): s['ffmpeg_mode'] = 'auto'
        if not 0 <= s['quality'] <= 9: s['quality'] = 0
        self._loading = True
        self.direction = s['direction']
        self._pick(self.grp_output, s['output_mode'])
        self.edit_out.setText(s['output_dir'])
        self.chk_recursive.setChecked(s['recursive'])
        self._pick(self.grp_rate, s['rate'])
        self._pick(self.grp_channels, s['channels'])
        self._pick(self.grp_ffmpeg, s['ffmpeg_mode'])
        self.edit_ffmpeg.setText(s['ffmpeg_path'])
        self.cmb_quality.setCurrentIndex(s['quality'])
        self._loading = False

    def options(self):
        return {'direction': self.direction, 'output_mode': self._picked(self.grp_output, 'beside'),
                'output_dir': self.edit_out.text().strip(), 'recursive': self.chk_recursive.isChecked(),
                'rate': int(self._picked(self.grp_rate, 44151)), 'channels': int(self._picked(self.grp_channels, 2)),
                'ffmpeg_mode': self._picked(self.grp_ffmpeg, 'auto'), 'ffmpeg_path': self.edit_ffmpeg.text().strip(),
                'quality': self.cmb_quality.currentIndex()}

    def save(self):
        for k, val in self.options().items():
            self.store.setValue('audio/' + k, val)
        self.store.sync()

    def _changed(self):
        if getattr(self, '_loading', False):
            return
        self.save()
        self.update_state()

    # ------------------------------------------------------------ state
    def update_state(self):
        fwd = self.direction == 'mp3_to_gac'
        src, dst = ('Music', 'GAC') if fwd else ('GAC', 'MP3')
        files = 'music files' if fwd else 'GACs'
        self.lbl_direction.setText(f'{src} → {dst}')
        for b, t in zip(self.output_radios, (f'Replace {files} with {dst} files',
                                             f'Keep {files}; {dst} copies in the same folder',
                                             f'Keep {files}; {dst} copies here:')):
            b.setText(t)
        self.box_rate.setVisible(fwd)
        self.box_channels.setVisible(fwd)
        self.box_quality.setVisible(not fwd)
        idle = not self.busy
        for w in (self.btn_direction, self.btn_files, self.btn_folder, self.btn_remove, self.btn_clear,
                  self.btn_convert, self.box_rate, self.box_channels, self.box_quality, self.list,
                  *self.output_radios, *self.ffmpeg_radios):
            w.setEnabled(idle)
        self.chk_recursive.setEnabled(idle and any(p.is_dir() for p in self.inputs))
        folder = self._picked(self.grp_output, 'beside') == 'folder'
        self.edit_out.setEnabled(idle and folder)
        self.btn_out.setEnabled(idle and folder)
        manual = self._picked(self.grp_ffmpeg, 'auto') == 'manual'
        self.edit_ffmpeg.setEnabled(idle and manual)
        self.btn_ffmpeg.setEnabled(idle and manual)
        self.btn_stop.setEnabled(self.busy and not self.stop_flag.is_set())
        self.btn_cancel.setEnabled(self.busy and not self.cancel_flag.is_set())

    def toggle_advanced(self):
        show = not self.advanced.isVisible()
        self.advanced.setVisible(show)
        self.btn_advanced.setText(('▾' if show else '▸') + ' Advanced')

    # ------------------------------------------------------------ the list
    def _exts(self):
        return gacsong.MUSIC_EXT if self.direction == 'mp3_to_gac' else ('.gac',)

    def add_inputs(self, paths, sound_only=False):
        """Adds songs and folders; returns how many were added. sound_only:
        files with a video extension that hold only sound (the Video page
        sends them)."""
        known = {str(p) for p in self.inputs}
        files = [Path(p) for p in paths if not Path(p).is_dir()]
        other = ('.gac',) if self.direction == 'mp3_to_gac' else gacsong.MUSIC_EXT
        if not self.busy and files and all(p.suffix.lower() in other for p in files):
            self.switch_direction()       # .gac files dropped while Music -> GAC is shown, or music the other way
            known = {str(p) for p in self.inputs}
        n = 0
        for p in map(Path, paths):
            if str(p) in known or not (p.is_dir() or p.suffix.lower() in self._exts() or sound_only):
                continue
            self.inputs.append(p)
            known.add(str(p))
            n += 1
        self._refresh()
        return n

    def _refresh(self):
        self.list.clear()
        for p in self.inputs:
            self.list.addItem(('📁 ' if p.is_dir() else '') + str(p))
        self.update_state()

    def select_files(self):
        exts = ' '.join('*' + e for e in self._exts())
        paths, _ = QFileDialog.getOpenFileNames(self, 'Add songs', self.store.value('paths/open', '') or '',
                                                f'Songs ({exts});;All files (*)')
        if paths:
            self.store.setValue('paths/open', os.path.dirname(paths[0]))
            self.add_inputs(paths)

    def select_folder(self):
        d = QFileDialog.getExistingDirectory(self, 'Add folder', self.store.value('paths/open', '') or '')
        if d:
            self.store.setValue('paths/open', d)
            self.add_inputs([d])

    def remove_selected(self):
        rows = sorted((self.list.row(i) for i in self.list.selectedItems()), reverse=True)
        for r in rows:
            self.inputs.pop(r)
        self._refresh()

    def clear_inputs(self):
        self.inputs = []
        self._refresh()

    def select_output(self):
        d = QFileDialog.getExistingDirectory(self, 'Output folder', self.edit_out.text())
        if d:
            self.edit_out.setText(d)
            self._changed()

    def select_ffmpeg(self):
        p, _ = QFileDialog.getOpenFileName(self, 'FFmpeg executable')
        if p:
            self.edit_ffmpeg.setText(p)
            self._changed()

    def switch_direction(self):
        if self.busy:
            return
        self.direction = 'gac_to_mp3' if self.direction == 'mp3_to_gac' else 'mp3_to_gac'
        exts = self._exts()
        before = len(self.inputs)
        self.inputs = [p for p in self.inputs if p.is_dir() or p.suffix.lower() in exts]
        self._refresh()
        self.save()
        what = 'music' if self.direction == 'mp3_to_gac' else '.gac'
        self.lbl_status.setText(f'Direction changed; removed {before - len(self.inputs)} file(s) that do not fit. '
                                f'Folders will be scanned for {what} files.')

    # ------------------------------------------------------------ converting
    def append_log(self, text):
        self.log.appendPlainText(text)

    def _fail(self, text):
        self.lbl_status.setText(text)
        self._message('error', 'Cannot convert', text)

    def start(self):
        if self.busy:
            return
        self.last_result = None
        o = self.options()
        if not self.inputs:
            return self._fail('Choose at least one song or folder.')
        if o['output_mode'] == 'folder' and not o['output_dir']:
            return self._fail('Choose an output folder with Browse.')
        if o['ffmpeg_mode'] == 'manual' and not o['ffmpeg_path']:
            return self._fail('Choose the FFmpeg executable in Advanced.')
        try:
            if o['ffmpeg_mode'] == 'manual':
                ffmpeg = gacsong.find_ffmpeg(o['ffmpeg_path'])
            else:                          # the FFmpeg the Video page uses (the package's own one)
                import gbvconv
                ffmpeg = gbvconv.find_ffmpeg()
        except Exception as e:
            return self._fail(str(e))
        if not ffmpeg:
            return self._fail('FFmpeg was not found: choose the FFmpeg program under Advanced.')
        if o['output_mode'] == 'replace':
            what = 'music files' if o['direction'] == 'mp3_to_gac' else '.gac files'
            if not self._confirm('Replace files?', f'The {what} are deleted once their converted copy is written '
                                 'and checked. Continue?'):
                self.lbl_status.setText('Cancelled: no files changed.')
                return
        self.save()
        self.busy = True
        self.stop_flag.clear()
        self.cancel_flag.clear()
        self.progress.setValue(0)
        self.lbl_song.setText('')
        self.lbl_status.setText('Looking for songs…')
        self.update_state()
        self.run = _Run(list(self.inputs), o, ffmpeg, self.ev, self.stop_flag, self.cancel_flag, None)
        self.run.start()

    def _progress(self, f, msg):
        self.progress.setValue(int(f * 1000))
        self.lbl_status.setText(msg + (' — stopping after the songs being converted' if self.stop_flag.is_set() else ''))

    def _idle(self):
        self.busy = False
        if self.run is not None:
            self.run.wait()
            self.run = None
        self.update_state()

    def _failed(self, text):
        self._idle()
        self._fail(text)

    def _done(self, r):
        self.last_result = r
        self._idle()
        self.progress.setValue(1000)
        text = ('Stopped' if r['stopped'] else 'Complete') + f": {r['succeeded']} succeeded, {r['skipped']} skipped, " \
               f"{r['failed']} failed."
        if r['remaining']:
            text += f" {r['remaining']} not started."
        self.lbl_status.setText(text)
        self.append_log(text)

    def request_stop(self):
        self.stop_flag.set()
        self.lbl_status.setText('Stopping after the songs being converted; no next song starts.')
        self.update_state()

    def request_cancel(self):
        self.cancel_flag.set()
        self.lbl_status.setText('Cancelling; the songs being converted are left unchanged.')
        self.update_state()
