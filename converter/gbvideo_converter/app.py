# halimj, 2026. GPL-3.0-or-later.
"""The converter window. 5.0: no picture or sound settings (the defaults are
the best); a list of videos and music, the picture with a timeline and start
/ end markers (videos only), and where each file goes. Videos become
.gbvideo files (gbvconv's defaults), music becomes .gac songs (32768 Hz
stereo, gbamp3's encoder). Earlier layout after GBA Video Studio
(CompuMaxx, GPL-3.0)."""
import os
import sys

from PySide6.QtCore import Qt, QSettings, QTimer, QByteArray
from PySide6.QtGui import QAction, QKeySequence
from PySide6.QtWidgets import (
    QApplication, QMainWindow, QWidget, QVBoxLayout, QHBoxLayout, QFormLayout, QGroupBox, QLabel,
    QPushButton, QCheckBox, QLineEdit, QListWidget, QListWidgetItem, QProgressBar, QFileDialog, QMessageBox,
    QSplitter, QTimeEdit, QStyle, QAbstractItemView, QButtonGroup, QStackedWidget,
)

from . import APP_NAME, VERSION, core
from .widgets import Timeline, Picture, rgb_image
from .worker import ConvertThread, PreviewWorker
from .audio import AudioPage
import gbvconv

FILE_FILTER = ('Videos and music (' + ' '.join('*' + e for e in core.VIDEO_EXT + core.AUDIO_EXT) + ');;'
               'Videos (' + ' '.join('*' + e for e in core.VIDEO_EXT) + ');;'
               'Music (' + ' '.join('*' + e for e in core.AUDIO_EXT) + ');;All files (*)')
EMPTY_TEXT = 'Drop videos or music here\n(or use "Add files…")'
SONG_TEXT = 'Music\n\nbecomes a .gac song\n(32768 Hz, stereo)'


def settings_store():
    """Where the window remembers its size and the folder files were added
    from: an INI file
    in the user's settings folder ($GBV_CONVERTER_SETTINGS names another
    file, for tests)."""
    path = os.environ.get('GBV_CONVERTER_SETTINGS')
    if path:
        return QSettings(path, QSettings.IniFormat)
    return QSettings(QSettings.IniFormat, QSettings.UserScope, 'gbavideo', 'gbvideo-converter')


def _time_to_ms(qt):
    return ((qt.hour() * 60 + qt.minute()) * 60 + qt.second()) * 1000 + qt.msec()


def _ms_to_time(ms):
    from PySide6.QtCore import QTime
    ms = int(max(0, ms))
    return QTime(ms // 3600000 % 24, ms // 60000 % 60, ms // 1000 % 60, ms % 1000)


class MainWindow(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle(f'{APP_NAME} {VERSION}')
        self.jobs = []                     # core.Job, in queue order
        self.current = None                # the job shown
        self.thread = None                 # ConvertThread while converting
        self.batch, self.batch_done = [], 0
        self.store = settings_store()
        self.messages = []                 # (kind, title, text) of every message shown (for tests)
        self._loading = False              # filling the fields from a job: no write-back
        self._last_pic = None
        self.ffmpeg, self.ffmpeg_error = None, None
        self.preview = PreviewWorker()
        self.preview.ready.connect(self._preview_ready)
        self.preview.failed.connect(self._preview_failed)
        self._scrub_timer = QTimer(self, singleShot=True, interval=40)
        self._scrub_timer.timeout.connect(self._request_preview)
        self._build()
        self._load_store()
        self._show_job(None)
        self._update_enabled()
        QTimer.singleShot(0, self._check_ffmpeg)

    # ------------------------------------------------------------------ layout
    def _build(self):
        menu = self.menuBar()
        m = menu.addMenu('&File')
        self.act_add = QAction('&Add files…', self, shortcut=QKeySequence.Open, triggered=self.add_dialog)
        self.act_convert = QAction('&Convert all', self, shortcut='Ctrl+Return', triggered=self.start)
        self.act_quit = QAction('&Quit', self, shortcut=QKeySequence.Quit, triggered=self.close)
        m.addAction(self.act_add)
        m.addAction(self.act_convert)
        m.addSeparator()
        m.addAction(self.act_quit)
        m = menu.addMenu('&Help')
        m.addAction(QAction('&About', self, triggered=self.show_about))

        # 6.0: one window for both: Audio (gbamp3's GAC converter) and Video.
        central = QWidget()
        self.setCentralWidget(central)
        root = QVBoxLayout(central)
        root.setContentsMargins(6, 6, 6, 6)
        modes = QHBoxLayout()
        self.btn_mode_audio = QPushButton('♪  Audio: music → .gac songs')
        self.btn_mode_video = QPushButton('▶  Video: videos → .gbvideo')
        self.mode_group = QButtonGroup(self)
        for i, b in enumerate((self.btn_mode_audio, self.btn_mode_video)):
            b.setCheckable(True)
            b.setMinimumHeight(30)
            b.setStyleSheet('QPushButton:checked { font-weight: bold; }')
            self.mode_group.addButton(b, i)
            modes.addWidget(b, 1)
        self.mode_group.idClicked.connect(self.set_mode)
        root.addLayout(modes)
        self.stack = QStackedWidget()
        root.addWidget(self.stack, 1)
        self.audio = AudioPage(self.store, self._message, self._confirm)
        self.stack.addWidget(self.audio)
        video_page = QWidget()
        self.stack.addWidget(video_page)
        outer = QVBoxLayout(video_page)
        outer.setContentsMargins(0, 4, 0, 0)

        top = QHBoxLayout()
        self.btn_add = QPushButton('Add files…')
        self.btn_add.setToolTip('Add videos and music (or drop them on the window)')
        self.btn_add.clicked.connect(self.add_dialog)
        self.btn_remove = QPushButton('Remove')
        self.btn_remove.clicked.connect(self.remove_selected)
        self.btn_convert = QPushButton('Convert all')
        self.btn_convert.setStyleSheet('font-weight: bold;')
        self.btn_convert.clicked.connect(self.start)
        self.btn_cancel = QPushButton('Cancel')
        self.btn_cancel.clicked.connect(self.cancel)
        top.addWidget(self.btn_add)
        top.addWidget(self.btn_remove)
        top.addStretch()
        top.addWidget(self.btn_convert)
        top.addWidget(self.btn_cancel)
        outer.addLayout(top)

        split = QSplitter(Qt.Horizontal)
        outer.addWidget(split, 1)

        # left: the list
        self.queue = QListWidget()
        self.queue.setSelectionMode(QAbstractItemView.SingleSelection)
        self.queue.currentRowChanged.connect(self._select_row)
        self.queue.setMinimumWidth(170)
        self.queue.setToolTip('The files to convert. Drop videos and music here or use "Add files…".')
        split.addWidget(self.queue)

        # right: pictures, timeline, trim, file
        mid = QWidget()
        mv = QVBoxLayout(mid)
        mv.setContentsMargins(4, 0, 4, 0)
        pics = QHBoxLayout()
        col = QVBoxLayout()
        col.setAlignment(Qt.AlignTop)
        col.addWidget(QLabel('Source'))
        self.pic_source = Picture(EMPTY_TEXT, smooth=True)
        col.addWidget(self.pic_source)
        pics.addLayout(col, 1)
        col = QVBoxLayout()
        col.setAlignment(Qt.AlignTop)
        col.addWidget(QLabel('GBA screen'))
        self.pic_gba = Picture('', smooth=False)
        col.addWidget(self.pic_gba)
        pics.addLayout(col, 1)
        mv.addLayout(pics)

        self.timeline = Timeline()
        self.timeline.moved.connect(self._scrubbed)
        mv.addWidget(self.timeline)
        row = QHBoxLayout()
        self.lbl_pos = QLabel('0:00.0')
        self.lbl_pos.setMinimumWidth(150)
        row.addWidget(self.lbl_pos)
        style = self.style()
        self.btn_prev = QPushButton(style.standardIcon(QStyle.SP_MediaSeekBackward), '')
        self.btn_prev.setToolTip('Back one frame (Left)')
        self.btn_prev.clicked.connect(lambda: self._step(-1))
        self.btn_next = QPushButton(style.standardIcon(QStyle.SP_MediaSeekForward), '')
        self.btn_next.setToolTip('On one frame (Right)')
        self.btn_next.clicked.connect(lambda: self._step(1))
        row.addWidget(self.btn_prev)
        row.addWidget(self.btn_next)
        row.addStretch()
        self.btn_mark_start = QPushButton('Start here')
        self.btn_mark_start.setToolTip('Convert from the picture shown')
        self.btn_mark_start.clicked.connect(self.mark_start)
        self.btn_mark_end = QPushButton('End here')
        self.btn_mark_end.setToolTip('Convert up to the picture shown')
        self.btn_mark_end.clicked.connect(self.mark_end)
        self.btn_trim_reset = QPushButton('Whole video')
        self.btn_trim_reset.clicked.connect(self.reset_trim)
        for b in (self.btn_mark_start, self.btn_mark_end, self.btn_trim_reset):
            row.addWidget(b)
        mv.addLayout(row)
        row = QHBoxLayout()
        row.addWidget(QLabel('Start:'))
        self.edit_start = QTimeEdit()
        self.edit_start.setDisplayFormat('H:mm:ss.zzz')
        self.edit_start.editingFinished.connect(self._trim_edited)
        row.addWidget(self.edit_start)
        row.addWidget(QLabel('End:'))
        self.edit_end = QTimeEdit()
        self.edit_end.setDisplayFormat('H:mm:ss.zzz')
        self.edit_end.editingFinished.connect(self._trim_edited)
        row.addWidget(self.edit_end)
        self.lbl_length = QLabel('')
        row.addWidget(self.lbl_length)
        row.addStretch()
        mv.addLayout(row)
        self.lbl_source = QLabel('')
        self.lbl_source.setStyleSheet('color: gray;')
        self.lbl_source.setWordWrap(True)
        mv.addWidget(self.lbl_source)

        g = QGroupBox('File')
        f = QFormLayout(g)
        self.edit_title = QLineEdit()
        self.edit_title.setMaxLength(120)
        self.edit_title.setToolTip('The title stored in the video file (default: the video\'s name). '
                                   'Songs take their title from the music file\'s tags.')
        self.edit_title.editingFinished.connect(self._job_fields_edited)
        f.addRow('Title:', self.edit_title)
        row = QHBoxLayout()
        self.edit_output = QLineEdit()
        self.edit_output.setToolTip('Where the converted file is written. Copy it to /gbavideo on the SD card.')
        self.edit_output.editingFinished.connect(self._job_fields_edited)
        row.addWidget(self.edit_output, 1)
        b = QPushButton('…')
        b.setFixedWidth(30)
        b.setToolTip('Choose the output file')
        b.clicked.connect(self.browse_output)
        self.btn_browse = b
        row.addWidget(b)
        f.addRow('Output:', row)
        hint = QLabel('Copy the converted files to the <b>/gbavideo</b> folder on the SD card.')
        hint.setStyleSheet('color: gray;')
        f.addRow('', hint)
        mv.addWidget(g)
        mv.addStretch(1)
        split.addWidget(mid)
        split.setStretchFactor(0, 0)
        split.setStretchFactor(1, 1)
        split.setCollapsible(1, False)
        split.setSizes([200, 640])

        row = QHBoxLayout()
        self.progress = QProgressBar()
        self.progress.setRange(0, 1000)
        self.progress.setValue(0)
        self.progress.setTextVisible(True)
        self.progress.setFormat('')
        row.addWidget(self.progress, 1)
        self.lbl_status = QLabel('Ready')
        self.lbl_status.setMinimumWidth(320)
        row.addWidget(self.lbl_status)
        outer.addLayout(row)

        self.setAcceptDrops(True)
        self.resize(860, 580)

    # ------------------------------------------------------------------ messages (tests replace these)
    def _message(self, kind, title, text):
        self.messages.append((kind, title, text))
        if os.environ.get('GBV_CONVERTER_TEST'):
            return
        {'error': QMessageBox.critical, 'warning': QMessageBox.warning}.get(kind, QMessageBox.information)(self, title, text)

    def _confirm(self, title, text):
        self.messages.append(('confirm', title, text))
        if os.environ.get('GBV_CONVERTER_TEST'):
            return os.environ.get('GBV_CONVERTER_TEST_ANSWER', 'yes') == 'yes'
        return QMessageBox.question(self, title, text, QMessageBox.Yes | QMessageBox.No, QMessageBox.No) == QMessageBox.Yes

    def _check_ffmpeg(self):
        try:
            self.ffmpeg = gbvconv.find_ffmpeg()
            self.ffmpeg_error = None
        except gbvconv.ConvertError as e:
            self.ffmpeg, self.ffmpeg_error = None, str(e)
            self.lbl_status.setText('ffmpeg is missing')
            self._message('error', 'ffmpeg is missing', str(e))
        return self.ffmpeg_error is None

    # ------------------------------------------------------------------ remembered: folder, subtitles, window
    def _load_store(self):
        st = self.store
        self.out_folder = ''               # set_out_folder (tests): new files there instead of next to the source
        self.last_dir = st.value('paths/open', '') or ''
        self.set_mode(1 if st.value('window/mode', 'audio') == 'video' else 0)
        geo = st.value('window/geometry')
        if isinstance(geo, QByteArray):
            self.restoreGeometry(geo)

    def save_store(self):
        st = self.store
        st.setValue('paths/open', self.last_dir)
        st.setValue('window/mode', 'video' if self.stack.currentIndex() == 1 else 'audio')
        self.audio.save()
        st.setValue('window/geometry', self.saveGeometry())
        st.sync()

    # ------------------------------------------------------------------ the list
    def dragEnterEvent(self, e):
        if e.mimeData().hasUrls():
            e.acceptProposedAction()

    def dropEvent(self, e):
        paths = [u.toLocalFile() for u in e.mimeData().urls() if u.isLocalFile()]
        if paths:
            self.add_files(paths)

    def add_dialog(self):
        paths, _ = QFileDialog.getOpenFileNames(self, 'Add videos and music', self.last_dir, FILE_FILTER)
        if paths:
            self.add_files(paths)

    def add_files(self, paths):
        """Adds videos and music (a folder: the videos and music in it); returns the jobs added."""
        if self.ffmpeg_error and not self._check_ffmpeg():
            return []
        files = []
        for p in paths:
            if os.path.isdir(p):
                for d, dirs, names in os.walk(p):
                    dirs.sort()
                    files += [os.path.join(d, n) for n in sorted(names) if core.wanted(n)]
            else:
                files.append(p)
        added, bad = [], []
        # 6.0: music goes to the Audio page (gbamp3's converter, 44.1 kHz).
        music = [p for p in files if os.path.splitext(p)[1].lower() in core.AUDIO_EXT + ('.gac',)]
        files = [p for p in files if p not in music]
        if music:
            self.audio.add_inputs(music)
            if not files:
                self.set_mode(0)
        for p in files:
            try:
                job = core.make_job(p, self.out_folder or None)
            except gbvconv.ConvertError as e:
                bad.append(str(e))
                continue
            job.settings['copy_srt'] = False      # 5.0: subtitles are the user's to copy
            if job.kind == 'song':                # sound only (e.g. an .mp4 without picture): Audio page
                if self.audio.direction != 'mp3_to_gac':
                    self.audio.switch_direction()
                self.audio.add_inputs([p], sound_only=True)
                if not added and p == files[-1]:
                    self.set_mode(0)
                continue
            self.jobs.append(job)
            item = QListWidgetItem()
            item.setData(Qt.UserRole, job.id)
            self.queue.addItem(item)
            self._refresh_item(job)
            added.append(job)
            self.last_dir = os.path.dirname(job.source)
        if added:
            self.queue.setCurrentRow(self.jobs.index(added[0]))
            self.set_mode(1)
        if bad:
            self._message('warning', 'Some files were not added', '\n'.join(bad))
        self._update_enabled()
        return added

    def set_mode(self, i):
        """0: Audio, 1: Video."""
        self.stack.setCurrentIndex(i)
        (self.btn_mode_audio, self.btn_mode_video)[i].setChecked(True)
        for w in (self.act_add, self.act_convert):
            w.setVisible(i == 1)

    def remove_selected(self):
        if self.current is None or self.thread is not None:
            return
        row = self.jobs.index(self.current)
        self.jobs.pop(row)
        self.queue.takeItem(row)
        self.current = None
        if self.jobs:
            self.queue.setCurrentRow(min(row, len(self.jobs) - 1))
        else:
            self._show_job(None)
        self._update_enabled()

    def _job(self, job_id):
        for j in self.jobs:
            if j.id == job_id:
                return j
        return None

    def _refresh_item(self, job):
        item = self.queue.item(self.jobs.index(job))
        status = job.status
        if job.status in ('Converting', 'Done') and job.message:
            status = f'{job.status}: {job.message}'
        kind = 'video' if job.kind == 'video' else 'music'
        item.setText(f'{job.name}\n{kind} · {status}')
        tip = f'{job.source}\n→ {job.output}'
        if job.status == 'Failed':
            tip += f'\n\n{job.message}'
        item.setToolTip(tip)
        color = {'Done': Qt.darkGreen, 'Failed': Qt.red, 'Cancelled': Qt.darkYellow}.get(job.status)
        item.setForeground(color if color is not None else self.queue.palette().text())

    def _select_row(self, row):
        self._show_job(self.jobs[row] if 0 <= row < len(self.jobs) else None)

    def _show_job(self, job):
        self.current = job
        self._last_pic = None
        self._loading = True
        try:
            if job is None or job.kind == 'song':
                self.timeline.set_media(0, 0)
                self.pic_source.set_image(None)
                self.pic_source.setText(EMPTY_TEXT if job is None else SONG_TEXT)
                self.pic_gba.set_image(None)
                self.pic_gba.setText('' if job is None else 'Songs show their title\nand artist on the GBA')
                self.edit_title.setText('')
                self.edit_output.setText(job.output if job else '')
                self.lbl_source.setText(job.source if job else '')
                self.lbl_pos.setText('')
            else:
                info = job.info
                fps = info.get('fps') or 25.0
                self.timeline.set_media(info.get('duration') or 0, 1.0 / fps)
                self.timeline.set_range(job.start, job.end if job.end is not None else (info.get('duration') or 0))
                self.timeline.set_pos(job.start)
                self.edit_title.setText(job.title)
                self.edit_output.setText(job.output)
                self.lbl_source.setText(
                    f'{job.source}\n{info.get("width")}x{info.get("height")}, {fps:g} fps, '
                    f'{core.human_time(info.get("duration"))}, ' +
                    (f'sound: {info["audio"].split(",")[0]}' if info.get('has_audio') else 'no sound'))
                self._request_preview()
        finally:
            self._loading = False
        self._show_trim()
        self._update_enabled()

    # ------------------------------------------------------------------ title, output, folder
    def _job_fields_edited(self):
        if self._loading or self.current is None:
            return
        j = self.current
        if j.kind == 'video':
            j.title = self.edit_title.text().strip() or os.path.splitext(j.name)[0]
        out = self.edit_output.text().strip()
        if out:
            ext = '.gbvideo' if j.kind == 'video' else '.gac'
            if not out.lower().endswith(ext):
                out += ext
            j.output = os.path.abspath(out)
        self.edit_output.setText(j.output)
        self._reset_status(j)
        self._refresh_item(j)

    def _reset_status(self, job):
        if job.status in ('Done', 'Failed', 'Cancelled'):
            job.status, job.message = 'Waiting', ''
            self._refresh_item(job)

    def browse_output(self):
        if self.current is None:
            return
        flt = 'GBA videos (*.gbvideo)' if self.current.kind == 'video' else 'GAC songs (*.gac)'
        path, _ = QFileDialog.getSaveFileName(self, 'Output file', self.current.output, flt)
        if path:
            self.edit_output.setText(path)
            self._job_fields_edited()

    def set_out_folder(self, d):
        """New files (and the selected one) go to folder d (for tests and
        scripts; in the window each file's Output line says where it goes)."""
        self.out_folder = d
        j = self.current
        if j is not None and self.thread is None:
            j.output = core.default_output(j.source, d, '.gbvideo' if j.kind == 'video' else '.gac')
            self.edit_output.setText(j.output)
            self._refresh_item(j)

    def _update_enabled(self):
        busy = self.thread is not None
        has = self.current is not None
        video = has and self.current.kind == 'video'
        self.btn_add.setEnabled(not busy)
        for w in (self.edit_output, self.btn_browse, self.btn_remove):
            w.setEnabled(has and not busy)
        for w in (self.edit_title, self.btn_mark_start, self.btn_mark_end, self.btn_trim_reset, self.edit_start,
                  self.edit_end):
            w.setEnabled(video and not busy)
        for w in (self.timeline, self.btn_prev, self.btn_next):
            w.setEnabled(video)
        self.btn_convert.setEnabled(bool(self.jobs) and not busy)
        self.act_convert.setEnabled(bool(self.jobs) and not busy)
        self.act_add.setEnabled(not busy)
        self.btn_cancel.setEnabled(busy)

    # ------------------------------------------------------------------ preview and trim
    def _scrubbed(self, t):
        self._show_pos()
        self._scrub_timer.start()

    def _step(self, n):
        self.timeline.set_pos(self.timeline.pos + n * self.timeline.step, emit=True)

    def _show_pos(self):
        self.lbl_pos.setText(f'{core.human_time(self.timeline.pos, 2)} / {core.human_time(self.timeline.duration, 1)}')

    def _request_preview(self):
        job = self.current
        if job is None or job.kind != 'video' or self.ffmpeg_error:
            return
        self.preview.request(dict(path=job.source, t=self.timeline.pos, info=job.info, settings=job.settings,
                                  source=True, encoded=False, job=job.id))
        self._show_pos()

    def _preview_ready(self, req, src, pic, enc):
        job = self.current
        if job is None or req['job'] != job.id:
            return
        if src is not None:
            self.pic_source.set_image(rgb_image(src))
        else:
            self.pic_source.set_image(None)
            self.pic_source.setText('No picture here')
        self._last_pic = pic
        if pic is None:
            self.pic_gba.set_image(None)
            self.pic_gba.setText('')
        else:
            self.pic_gba.set_image(rgb_image(core.gba_screen(pic, req['settings'])))

    def _preview_failed(self, req, msg):
        self.lbl_status.setText(f'Preview: {msg}')

    def mark_start(self):
        j = self.current
        if j is None or j.kind != 'video':
            return
        t = self.timeline.pos
        if j.end is not None and t >= j.end:
            j.end = None
        j.start = t
        self._trim_changed()

    def mark_end(self):
        j = self.current
        if j is None or j.kind != 'video':
            return
        t = self.timeline.pos
        if t <= j.start:
            j.start = 0.0
        j.end = t
        self._trim_changed()

    def reset_trim(self):
        j = self.current
        if j is None or j.kind != 'video':
            return
        j.start, j.end = 0.0, None
        self._trim_changed()

    def set_trim(self, start, end):
        """Trim the selected video to [start, end] seconds (end None: to the end)."""
        j = self.current
        dur = j.info.get('duration')
        start = max(0.0, start)
        if dur is not None:
            start = min(start, dur)
        if end is not None and dur is not None and end >= dur - 0.0005:
            end = None
        if end is not None and end <= start:
            end = None
        j.start, j.end = start, end
        self._trim_changed()

    def _trim_edited(self):
        if self._loading or self.current is None or self.current.kind != 'video':
            return
        self.set_trim(_time_to_ms(self.edit_start.time()) / 1000, _time_to_ms(self.edit_end.time()) / 1000)

    def _trim_changed(self):
        j = self.current
        self.timeline.set_range(j.start, j.end if j.end is not None else self.timeline.duration)
        self._reset_status(j)
        self._show_trim()

    def _show_trim(self):
        j = self.current
        self._loading = True
        try:
            if j is None or j.kind != 'video':
                self.edit_start.setTime(_ms_to_time(0))
                self.edit_end.setTime(_ms_to_time(0))
                self.lbl_length.setText('')
                return
            dur = j.info.get('duration') or 0
            self.edit_start.setTime(_ms_to_time(j.start * 1000))
            self.edit_end.setTime(_ms_to_time((j.end if j.end is not None else dur) * 1000))
            d = j.duration()
            self.lbl_length.setText(f'Length: {core.human_time(d)}' if d is not None else '')
        finally:
            self._loading = False

    # ------------------------------------------------------------------ converting
    def start(self):
        """Converts every file in the list not converted yet (in a background thread)."""
        if self.thread is not None or not self.jobs:
            return False
        if self.ffmpeg_error and not self._check_ffmpeg():
            return False
        todo = [j for j in self.jobs if j.status != 'Done'] or list(self.jobs)
        outs = {}
        for j in todo:
            key = os.path.normcase(os.path.abspath(j.output))
            if key in outs:
                self._message('error', 'Same output twice', f'{outs[key].name} and {j.name} would both be written to\n{j.output}')
                return False
            outs[key] = j
        exist = [j for j in todo if os.path.exists(j.output)]
        if exist:
            names = '\n'.join(os.path.basename(j.output) for j in exist[:10]) + ('\n…' if len(exist) > 10 else '')
            if not self._confirm('Replace files?', f'These files exist already:\n{names}\n\nReplace them?'):
                todo = [j for j in todo if j not in exist]
                if not todo:
                    return False
        for j in todo:
            j.status, j.message, j.summary = 'Waiting', '', None
            self._refresh_item(j)
        self.batch = [j.id for j in todo]
        self.batch_done = 0
        self.thread = ConvertThread([j.work() for j in todo], self.ffmpeg, self)
        self.thread.job_started.connect(self._job_started)
        self.thread.progress.connect(self._job_progress)
        self.thread.job_done.connect(self._job_done)
        self.thread.job_failed.connect(self._job_failed)
        self.thread.job_cancelled.connect(self._job_cancelled)
        self.thread.finished.connect(self._batch_finished)
        self.progress.setValue(0)
        self.progress.setFormat('%p %')
        self.lbl_status.setText('Starting…')
        self._update_enabled()
        self.thread.start()
        return True

    def cancel(self):
        if self.thread is not None:
            self.thread.cancel()
            self.lbl_status.setText('Cancelling…')
            self.btn_cancel.setEnabled(False)

    def busy(self):
        return self.thread is not None

    def _job_started(self, job_id):
        j = self._job(job_id)
        j.status, j.message = 'Converting', ''
        self._refresh_item(j)
        self._job_progress(job_id, 0.0)

    def _job_progress(self, job_id, frac):
        j = self._job(job_id)
        if j is None:
            return
        n = len(self.batch)
        self.progress.setValue(int(1000 * (self.batch_done + frac) / max(1, n)))
        self.lbl_status.setText(f'{j.name} ({self.batch_done + 1} of {n}): {100 * frac:.0f} %')
        j.message = f'{100 * frac:.0f} %'
        self._refresh_item(j)

    def _job_done(self, job_id, summary):
        j = self._job(job_id)
        self.batch_done += 1
        j.status, j.summary = 'Done', summary
        j.message = core.human_bytes(summary['bytes'])
        self._refresh_item(j)

    def _job_failed(self, job_id, msg):
        j = self._job(job_id)
        self.batch_done += 1
        j.status, j.message = 'Failed', msg
        self._refresh_item(j)

    def _job_cancelled(self, job_id):
        j = self._job(job_id)
        j.status, j.message = 'Cancelled', ''
        self._refresh_item(j)

    def _batch_finished(self):
        jobs = [self._job(i) for i in self.batch]
        self.thread.wait()
        self.thread.deleteLater()
        self.thread = None
        done = [j for j in jobs if j and j.status == 'Done']
        failed = [j for j in jobs if j and j.status == 'Failed']
        cancelled = [j for j in jobs if j and j.status == 'Cancelled']
        if not cancelled and not failed:
            self.progress.setValue(1000)
        parts = []
        if done:
            parts.append(f'{len(done)} converted')
        if failed:
            parts.append(f'{len(failed)} failed')
        if cancelled:
            parts.append(f'{len(cancelled)} cancelled')
        self.lbl_status.setText(', '.join(parts) or 'Ready')
        self._update_enabled()
        if failed:
            self._message('error', 'Conversion failed', '\n\n'.join(f'{j.name}:\n{j.message}' for j in failed))
        warn = [f'{j.name}: {w}' for j in done for w in (j.summary.get('warnings') or [])]
        if warn:
            self._message('warning', 'Converted with warnings', '\n'.join(warn))

    # ------------------------------------------------------------------ about, closing
    def show_about(self):
        try:
            ff = gbvconv.find_ffmpeg()
        except gbvconv.ConvertError:
            ff = 'not found'
        text = (f'<h3>{APP_NAME} {VERSION}</h3>'
                '<p>Converts videos to <b>.gbvideo</b> files and music to <b>.gac</b> songs for gbavideo, '
                'the Game Boy Advance video player (halimj.itch.io).</p>'
                '<p>© halimj, 2026. GPL-3.0-or-later. This program comes with ABSOLUTELY NO WARRANTY.</p>'
                '<p><b>Credits</b><br>'
                'Video codec: Ausar\'s GBA Video Player — GPL-3.0 (used with permission).<br>'
                'GAC sound: gbamp3\'s encoder (GPL-3.0-or-later).<br>'
                'Preview and trimming after GBA Video Studio by CompuMaxx — GPL-3.0 '
                '(github.com/CompuMaxx/gba-video-studio).<br>'
                'FFmpeg (GPL / LGPL) reads the files; Qt for Python (PySide6, LGPL-3.0); NumPy (BSD).<br>'
                'Licences and sources: the LICENSES folder and NOTICES.md.</p>'
                f'<p style="color:gray">ffmpeg: {ff}</p>')
        QMessageBox.about(self, f'About {APP_NAME}', text)

    def closeEvent(self, e):
        if self.audio.busy:
            if not self._confirm('Stop converting?', 'Songs are being converted. Stop and quit? '
                                 '(The songs being converted are left unchanged.)'):
                e.ignore()
                return
            self.audio.request_cancel()
            if self.audio.run is not None:
                self.audio.run.wait(60000)
        if self.thread is not None:
            if not self._confirm('Stop converting?', 'A conversion is running. Stop it and quit?'):
                e.ignore()
                return
            self.thread.cancel()
            self.thread.wait(30000)
        self.save_store()
        self.preview.stop()
        for w in self.findChildren(QWidget):
            w.blockSignals(True)
        self.queue.blockSignals(True)
        e.accept()


def smoke_test(args):
    """--smoke-test FILE OUT [SECONDS]: opens the window, adds the file and
    converts it to OUT through the window's own path (a video: its first
    SECONDS, default 3, after its preview came; music: all of it); prints a
    JSON line, exit 0 when it was converted (for the package tests, also
    headless with QT_QPA_PLATFORM=offscreen)."""
    import json
    import tempfile
    import time
    src, out = args[0], args[1]
    secs = float(args[2]) if len(args) > 2 else 3.0
    os.environ.setdefault('GBV_CONVERTER_TEST', '1')
    tmp = tempfile.TemporaryDirectory(prefix='gbv-smoke-')
    os.environ.setdefault('GBV_CONVERTER_SETTINGS', os.path.join(tmp.name, 'settings.ini'))   # not the user's
    app = QApplication.instance() or QApplication(sys.argv[:1])
    w = MainWindow()
    w.show()
    app.processEvents()
    import gac4
    res = dict(ok=False, ffmpeg=w.ffmpeg, native=gac4.native_available())
    if os.path.splitext(src)[1].lower() in core.AUDIO_EXT:
        # 6.0: music through the Audio page (into a folder, then moved to OUT)
        import shutil
        t0 = time.time()
        w.audio.add_inputs([src])
        w.audio._pick(w.audio.grp_output, 'folder')
        w.audio.edit_out.setText(os.path.join(tmp.name, 'out'))
        w.audio.start()
        while w.audio.busy and time.time() - t0 < 600:
            app.processEvents()
            time.sleep(0.02)
        app.processEvents()
        made = os.path.join(tmp.name, 'out', os.path.splitext(os.path.basename(src))[0] + '.gac')
        if os.path.exists(made):
            shutil.move(made, out)
        r = w.audio.last_result or {}
        res.update(kind='song', status='Done' if r.get('succeeded') == 1 else 'Failed', message=w.audio.log.toPlainText(),
                   bytes=os.path.getsize(out) if os.path.exists(out) else 0, mode=w.stack.currentIndex())
        res['ok'] = res['status'] == 'Done' and res['mode'] == 0
        jobs = []
    else:
        jobs = w.add_files([src])
    if jobs:
        j = jobs[0]
        t0 = time.time()
        if j.kind == 'video':
            w.set_trim(0.0, secs)
            while not w.preview.idle() and time.time() - t0 < 30:
                app.processEvents()
                time.sleep(0.02)
            app.processEvents()
            res['preview'] = w._last_pic is not None
        j.output = os.path.abspath(out)
        if w.start():
            while w.busy() and time.time() - t0 < 600:
                app.processEvents()
                time.sleep(0.02)
        res.update(kind=j.kind, status=j.status, message=j.message,
                   bytes=os.path.getsize(out) if os.path.exists(out) else 0)
        if j.kind == 'video':
            res['argv'] = j.argv()
        res['ok'] = j.status == 'Done' and res.get('preview', True)
    res['messages'] = w.messages
    w.close()
    print(json.dumps(res))
    if os.environ.get('GBV_SMOKE_REPORT'):          # a windowed program on Windows has no output
        with open(os.environ['GBV_SMOKE_REPORT'], 'w') as f:
            json.dump(res, f)
    tmp.cleanup()
    return 0 if res['ok'] else 1


def run(args):
    QApplication.setApplicationName('gbvideo-converter')
    QApplication.setOrganizationName('gbavideo')
    if args[:1] == ['--smoke-test']:
        return smoke_test(args[1:])
    app = QApplication.instance() or QApplication(sys.argv[:1])
    w = MainWindow()
    w.show()
    files = [a for a in args if os.path.exists(a)]
    if files:
        QTimer.singleShot(0, lambda: w.add_files(files))
    return app.exec()
