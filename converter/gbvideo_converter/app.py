# Halim Jarrar, 2026. GPL-3.0-or-later.
"""The converter window. Layout after GBA Video Studio (CompuMaxx, GPL-3.0):
the picture with a timeline and start / end markers on the left, the
settings on the right; here with a queue of videos, the GBA screen beside
the source and gbvconv as the encoder."""
import os
import sys

from PySide6.QtCore import Qt, QSettings, QTimer, QByteArray
from PySide6.QtGui import QAction, QKeySequence, QGuiApplication
from PySide6.QtWidgets import (
    QApplication, QMainWindow, QWidget, QVBoxLayout, QHBoxLayout, QFormLayout, QGroupBox, QLabel,
    QPushButton, QComboBox, QCheckBox, QDoubleSpinBox, QSpinBox, QLineEdit, QListWidget, QListWidgetItem,
    QProgressBar, QFileDialog, QMessageBox, QSplitter, QScrollArea, QTimeEdit, QStyle,
    QDialog, QDialogButtonBox, QTextBrowser, QAbstractItemView,
)

from . import APP_NAME, VERSION, core
from .widgets import Timeline, Picture, rgb_image
from .worker import ConvertThread, PreviewWorker
import gbvconv

VIDEO_FILTER = ('Videos (*.mp4 *.mkv *.avi *.mov *.webm *.m4v *.mpg *.mpeg *.ts *.m2ts *.wmv *.flv *.ogv '
                '*.3gp *.vob *.gif);;All files (*)')


def settings_store():
    """The remembered settings: an INI file in the user's settings folder
    ($GBV_CONVERTER_SETTINGS names another file, for tests)."""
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
        self.setWindowTitle(APP_NAME)
        self.jobs = []                     # core.Job, in queue order
        self.current = None                # the job shown and edited
        self.thread = None                 # ConvertThread while converting
        self.store = settings_store()
        self.messages = []                 # (kind, title, text) of every message shown (for tests)
        self._loading = False              # filling the form from a job: no write-back
        self._src_cache = None             # (path, t) -> the source picture shown
        self._last_pic = None
        self.ffmpeg_error = None
        self.preview = PreviewWorker()
        self.preview.ready.connect(self._preview_ready)
        self.preview.failed.connect(self._preview_failed)
        self._scrub_timer = QTimer(self, singleShot=True, interval=40)
        self._scrub_timer.timeout.connect(self._request_preview)
        self._build()
        self._load_store()
        self._update_form_enabled()
        QTimer.singleShot(0, self._check_ffmpeg)

    # ------------------------------------------------------------------ layout
    def _build(self):
        menu = self.menuBar()
        m = menu.addMenu('&File')
        self.act_add = QAction('&Add videos…', self, shortcut=QKeySequence.Open, triggered=self.add_dialog)
        self.act_convert = QAction('&Convert all', self, shortcut='Ctrl+Return', triggered=self.start)
        self.act_quit = QAction('&Quit', self, shortcut=QKeySequence.Quit, triggered=self.close)
        for a in (self.act_add, self.act_convert):
            m.addAction(a)
        m.addSeparator()
        m.addAction(self.act_quit)
        m = menu.addMenu('&Help')
        m.addAction(QAction('&Settings explained', self, triggered=self.show_help))
        m.addAction(QAction('&About', self, triggered=self.show_about))

        central = QWidget()
        self.setCentralWidget(central)
        outer = QVBoxLayout(central)

        # top row: queue buttons
        top = QHBoxLayout()
        self.btn_add = QPushButton('Add videos…')
        self.btn_add.clicked.connect(self.add_dialog)
        self.btn_remove = QPushButton('Remove')
        self.btn_remove.clicked.connect(self.remove_selected)
        self.btn_apply_all = QPushButton('Use these settings for all')
        self.btn_apply_all.setToolTip('Copy the picture and sound settings of the selected video to every video in the list '
                                      '(not the trim, title or output)')
        self.btn_apply_all.clicked.connect(self.apply_to_all)
        self.btn_reset = QPushButton('Reset settings to default')
        self.btn_reset.setToolTip('Set the picture, sound and subtitle settings of the selected video (and of videos '
                                  'added later) back to the recommended defaults')
        self.btn_reset.clicked.connect(self.reset_settings)
        self.btn_convert = QPushButton('Convert all')
        self.btn_convert.setStyleSheet('font-weight: bold;')
        self.btn_convert.clicked.connect(self.start)
        self.btn_cancel = QPushButton('Cancel')
        self.btn_cancel.clicked.connect(self.cancel)
        self.btn_cancel.setEnabled(False)
        for b in (self.btn_add, self.btn_remove, self.btn_apply_all, self.btn_reset):
            top.addWidget(b)
        top.addStretch()
        top.addWidget(self.btn_convert)
        top.addWidget(self.btn_cancel)
        outer.addLayout(top)

        split = QSplitter(Qt.Horizontal)
        outer.addWidget(split, 1)

        # left: the queue
        self.queue = QListWidget()
        self.queue.setSelectionMode(QAbstractItemView.SingleSelection)
        self.queue.currentRowChanged.connect(self._select_row)
        self.queue.setMinimumWidth(160)
        self.queue.setToolTip('The videos to convert. Drop video files here or use "Add videos…".')
        split.addWidget(self.queue)

        # middle: pictures, timeline, trim
        mid = QWidget()
        mv = QVBoxLayout(mid)
        mv.setContentsMargins(4, 0, 4, 0)
        pics = QHBoxLayout()
        col = QVBoxLayout()
        col.addWidget(QLabel('Source'))
        self.pic_source = Picture('Add a video to see it here', smooth=True)
        col.addWidget(self.pic_source, 1)
        pics.addLayout(col, 3)
        col = QVBoxLayout()
        row = QHBoxLayout()
        row.addWidget(QLabel('GBA screen'))
        row.addStretch()
        self.chk_encoded = QCheckBox('Show encoded')
        self.chk_encoded.setToolTip('Show the picture as the encoder makes it (a keyframe at the chosen quality; slower)')
        self.chk_encoded.toggled.connect(self._settings_changed_preview)
        row.addWidget(self.chk_encoded)
        col.addLayout(row)
        self.pic_gba = Picture('', smooth=False)
        self.pic_gba.setMinimumSize(240, 160)
        col.addWidget(self.pic_gba, 1)
        pics.addLayout(col, 2)
        mv.addLayout(pics, 1)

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
        split.addWidget(mid)

        # right: settings
        right = QWidget()
        rv = QVBoxLayout(right)
        rv.setContentsMargins(4, 0, 4, 0)
        g = QGroupBox('Picture')
        f = QFormLayout(g)
        self.cmb_size = self._combo(core.SIZES)
        self.cmb_size.setToolTip('The picture size on the GBA (always the whole width). Auto: a widescreen video with '
                                 'black bars keeps only its picture lines; the GBA draws the bars, and its Screen setting '
                                 '(Zoom, Stretch, Fill) can fill the screen with the picture. 240x160 fills the screen; '
                                 'the wide sizes leave black bars on the GBA and need less data.')
        f.addRow('Size:', self.cmb_size)
        self.cmb_fit = self._combo(core.FITS)
        self.cmb_fit.setToolTip('How the video fills that size: black bars keep the whole picture, crop fills it '
                                'and cuts the edges, stretch fills it and distorts.')
        f.addRow('Fit:', self.cmb_fit)
        self.cmb_fps = self._combo(core.FPS)
        self.cmb_fps.setToolTip('Pictures per second (59.73 / 4, / 3, / 2.5, / 2). 24 (default) keeps every picture of a film '
                                'made at 24 fps; 20 needs less data and suits videos made at 25 fps. 30 suits videos made at '
                                '30 fps (games, phones): smoother motion, a little less detail; choosing it sets the peak '
                                'rate to 104 KiB/s.')
        f.addRow('Frame rate:', self.cmb_fps)
        self.cmb_quality = self._combo(core.QUALITIES)
        self.cmb_quality.setToolTip('Compression quality: higher keeps more detail and makes larger files.')
        f.addRow('Quality:', self.cmb_quality)
        self.spin_peak = QDoubleSpinBox()
        self.spin_peak.setRange(0, 1024)
        self.spin_peak.setDecimals(0)
        self.spin_peak.setSuffix(' KiB/s')
        self.spin_peak.setSpecialValueText('No cap')
        self.spin_peak.setToolTip('The most data the GBA reads from the card in any one second (picture, sound and '
                                  'padding). 160 KiB/s is the default (104 at 30 fps); lower it if a card stutters. '
                                  '0 = no cap.')
        f.addRow('Peak rate:', self.spin_peak)
        self.chk_skip = QCheckBox('Skippable frames')
        self.chk_skip.setToolTip('Every second frame may be skipped by the player when it falls behind '
                                 '(Settings > Frame rate: Auto / Half). About 20 % larger files.')
        f.addRow('', self.chk_skip)
        rv.addWidget(g)

        g = QGroupBox('Sound (mono)')
        f = QFormLayout(g)
        self.cmb_audio = self._combo(core.AUDIO)
        self.cmb_audio.setToolTip('GAC: gbamp3\'s sound codec, clear sound with little data (about 9 KiB/s).')
        f.addRow('Format:', self.cmb_audio)
        self.cmb_level = self._combo(core.LEVELS)
        self.cmb_level.setToolTip('Louder: the sound as loud as it goes without clipping (films are often mixed far '
                                  'below full volume, too quiet for the GBA speaker). Even out: also quiet speech '
                                  'louder next to loud scenes.')
        f.addRow('Level:', self.cmb_level)
        self.cmb_rate = QComboBox()
        for r in core.RATES:
            self.cmb_rate.addItem(f'{r} Hz', r)
        self.cmb_rate.setToolTip('Samples per second (rates the GBA timer makes exactly). 32768 Hz is the default: '
                                 'the GBA sound output\'s own rate, the clearest; lower rates need less data.')
        f.addRow('Rate:', self.cmb_rate)
        self.spin_gain = QDoubleSpinBox()
        self.spin_gain.setRange(-20, 20)
        self.spin_gain.setSingleStep(1)
        self.spin_gain.setDecimals(1)
        self.spin_gain.setSuffix(' dB')
        self.spin_gain.setToolTip('Makes the sound louder or quieter (after the level).')
        f.addRow('Volume:', self.spin_gain)
        rv.addWidget(g)

        g = QGroupBox('File')
        f = QFormLayout(g)
        self.edit_title = QLineEdit()
        self.edit_title.setMaxLength(120)
        self.edit_title.setToolTip('The title stored in the file (default: the video\'s name).')
        self.edit_title.editingFinished.connect(self._job_fields_edited)
        f.addRow('Title:', self.edit_title)
        row = QHBoxLayout()
        self.edit_output = QLineEdit()
        self.edit_output.setToolTip('Where the .gbvideo file is written. Copy it to /gbavideo on the SD card.')
        self.edit_output.editingFinished.connect(self._job_fields_edited)
        row.addWidget(self.edit_output, 1)
        b = QPushButton('…')
        b.setFixedWidth(30)
        b.setToolTip('Choose the output file')
        b.clicked.connect(self.browse_output)
        row.addWidget(b)
        f.addRow('Output:', row)
        row = QHBoxLayout()
        self.chk_same_folder = QCheckBox('Next to the video')
        self.chk_same_folder.setToolTip('New videos are written next to their source; untick to choose a folder for them.')
        self.chk_same_folder.toggled.connect(self._out_folder_mode)
        row.addWidget(self.chk_same_folder)
        self.btn_out_folder = QPushButton('Folder…')
        self.btn_out_folder.clicked.connect(self.choose_out_folder)
        row.addWidget(self.btn_out_folder)
        f.addRow('New files:', row)
        self.lbl_out_folder = QLabel('')
        self.lbl_out_folder.setStyleSheet('color: gray;')
        self.lbl_out_folder.setMaximumWidth(260)
        f.addRow('', self.lbl_out_folder)
        self.chk_srt = QCheckBox('Copy the .srt with the same name')
        self.chk_srt.setToolTip('Copies "<video name>.srt" beside the output as "<output name>.srt". The GBA reads '
                                '.srt files as they are; nothing is converted.')
        f.addRow('Subtitles:', self.chk_srt)
        rv.addWidget(g)

        g = QGroupBox('Estimate')
        v = QVBoxLayout(g)
        self.lbl_estimate = QLabel('')
        self.lbl_estimate.setWordWrap(True)
        self.lbl_estimate.setTextInteractionFlags(Qt.TextSelectableByMouse)
        v.addWidget(self.lbl_estimate)
        rv.addWidget(g)
        row = QHBoxLayout()
        row.addWidget(QLabel('CPU cores:'))
        self.spin_workers = QSpinBox()
        self.spin_workers.setRange(1, max(1, os.cpu_count() or 1))
        self.spin_workers.setToolTip('Encoder processes; the file is the same with any number.')
        row.addWidget(self.spin_workers)
        row.addStretch()
        self.btn_cmd = QPushButton('Copy command')
        self.btn_cmd.setToolTip('Copy the gbvconv.py command line that converts the selected video the same way')
        self.btn_cmd.clicked.connect(self.copy_command)
        row.addWidget(self.btn_cmd)
        rv.addLayout(row)
        rv.addStretch()
        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarAlwaysOff)
        scroll.setWidget(right)
        scroll.setMinimumWidth(right.sizeHint().width() + scroll.verticalScrollBar().sizeHint().width() + 4)
        split.addWidget(scroll)
        split.setStretchFactor(0, 0)
        split.setStretchFactor(1, 1)
        split.setStretchFactor(2, 0)
        split.setCollapsible(1, False)
        split.setSizes([200, 700, 360])

        # bottom: progress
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

        self.cmb_fps.currentIndexChanged.connect(self._fps_edited)      # (before the write-back below)
        self._fps_was = None
        for w in (self.cmb_size, self.cmb_fit, self.cmb_fps, self.cmb_quality, self.cmb_audio, self.cmb_level, self.cmb_rate):
            w.currentIndexChanged.connect(self._settings_edited)
        for w in (self.spin_peak, self.spin_gain):
            w.valueChanged.connect(self._settings_edited)
        for w in (self.chk_skip, self.chk_srt):
            w.toggled.connect(self._settings_edited)
        self.setAcceptDrops(True)
        self.resize(1320, 760)

    def _combo(self, items):
        c = QComboBox()
        for key, text in items:
            c.addItem(text, key)
        return c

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

    # ------------------------------------------------------------------ remembered settings
    def _load_store(self):
        st = self.store
        saved = {k: st.value(f'settings/{k}') for k in core.DEFAULTS if st.value(f'settings/{k}') is not None}
        try:
            ver = int(st.value('settings/version', 1))
        except (TypeError, ValueError):
            ver = 1
        if ver < 2:
            saved.pop('audio', None)          # 2.0: GAC the new default sound format
        if ver < 3:
            saved.pop('fps', None)            # 2.0: 24 fps the new default
        if ver < 4:
            saved.pop('size', None)           # 3.0: Auto size and peak rate 160 the new defaults
            saved.pop('peak_rate', None)

        self.defaults = core.clean_settings(saved)
        self.same_folder = str(st.value('output/same_folder', 'true')).lower() == 'true'
        self.out_folder = st.value('output/folder', '') or ''
        if self.out_folder and not os.path.isdir(self.out_folder):
            self.out_folder = ''
        self.last_dir = st.value('paths/open', '') or ''
        w = int(st.value('encoder/workers', os.cpu_count() or 1))
        self.spin_workers.setValue(min(max(1, w), self.spin_workers.maximum()))
        self.chk_encoded.setChecked(str(st.value('preview/encoded', 'false')).lower() == 'true')
        geo = st.value('window/geometry')
        if isinstance(geo, QByteArray):
            self.restoreGeometry(geo)
        self._loading = True
        self.chk_same_folder.setChecked(self.same_folder or not self.out_folder)
        self._loading = False
        self._show_out_folder()
        self._fill_settings(self.defaults)

    def save_store(self):
        st = self.store
        s = self.current.settings if self.current else self.defaults
        for k, v in s.items():
            st.setValue(f'settings/{k}', v)
        st.setValue('settings/version', core.SETTINGS_VERSION)
        st.setValue('output/same_folder', 'true' if self.same_folder else 'false')
        st.setValue('output/folder', self.out_folder)
        st.setValue('paths/open', self.last_dir)
        st.setValue('encoder/workers', self.spin_workers.value())
        st.setValue('preview/encoded', 'true' if self.chk_encoded.isChecked() else 'false')
        st.setValue('window/geometry', self.saveGeometry())
        st.sync()

    # ------------------------------------------------------------------ queue
    def dragEnterEvent(self, e):
        if e.mimeData().hasUrls():
            e.acceptProposedAction()

    def dropEvent(self, e):
        paths = [u.toLocalFile() for u in e.mimeData().urls() if u.isLocalFile()]
        if paths:
            self.add_files(paths)

    def add_dialog(self):
        paths, _ = QFileDialog.getOpenFileNames(self, 'Add videos', self.last_dir, VIDEO_FILTER)
        if paths:
            self.add_files(paths)

    def add_files(self, paths):
        """Adds videos to the queue (with the settings shown); returns the jobs added."""
        if self.ffmpeg_error and not self._check_ffmpeg():
            return []
        added, bad = [], []
        for p in paths:
            try:
                info = gbvconv.probe(p)
            except gbvconv.ConvertError as e:
                bad.append(str(e))
                continue
            out_dir = None if self.same_folder or not self.out_folder else self.out_folder
            job = core.Job(p, info, self.current.settings if self.current else self.defaults, out_dir)
            self.jobs.append(job)
            item = QListWidgetItem()
            item.setData(Qt.UserRole, job.id)
            self.queue.addItem(item)
            self._refresh_item(job)
            added.append(job)
            self.last_dir = os.path.dirname(job.source)
        if added:
            self.queue.setCurrentRow(self.jobs.index(added[0]))
        if bad:
            self._message('warning', 'Some files were not added', '\n'.join(bad))
        self._update_form_enabled()
        return added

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
        self._update_form_enabled()

    def _job(self, job_id):
        for j in self.jobs:
            if j.id == job_id:
                return j
        return None

    def _refresh_item(self, job):
        item = self.queue.item(self.jobs.index(job))
        status = job.status
        if job.status == 'Converting' and job.message:
            status = job.message
        item.setText(f'{job.name}\n{status}')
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
        self._loading = True
        try:
            if job is None:
                self.timeline.set_media(0, 0)
                self.pic_source.set_image(None)
                self.pic_source.setText('Add a video to see it here')
                self.pic_gba.set_image(None)
                self.edit_title.setText('')
                self.edit_output.setText('')
                self.lbl_source.setText('')
                self._fill_settings(self.defaults)
            else:
                info = job.info
                fps = info.get('fps') or 25.0
                self.timeline.set_media(info.get('duration') or 0, 1.0 / fps)
                self.timeline.set_range(job.start, job.end if job.end is not None else (info.get('duration') or 0))
                self.timeline.set_pos(job.start)
                self.edit_title.setText(job.title)
                self.edit_output.setText(job.output)
                self._fill_settings(job.settings)
                srt = core.find_srt(job.source)
                self.lbl_source.setText(
                    f'{job.source}\n{info.get("width")}x{info.get("height")}, {fps:g} fps, '
                    f'{core.human_time(info.get("duration"))}, ' +
                    (f'sound: {info["audio"].split(",")[0]}' if info.get('has_audio') else 'no sound') +
                    (f'; subtitles: {os.path.basename(srt)}' if srt else ''))
                self._src_cache = None
                self._request_preview()
        finally:
            self._loading = False
        self._show_trim()
        self._update_estimate()
        self._update_form_enabled()

    # ------------------------------------------------------------------ the form
    def _fill_settings(self, s):
        was = self._loading
        self._loading = True
        try:
            for w, k in ((self.cmb_size, 'size'), (self.cmb_fit, 'fit'), (self.cmb_fps, 'fps'),
                         (self.cmb_quality, 'quality'), (self.cmb_audio, 'audio'), (self.cmb_level, 'level'),
                         (self.cmb_rate, 'rate')):
                i = w.findData(s[k])
                if i < 0 and k == 'rate':
                    w.addItem(f'{s[k]} Hz', s[k])
                    i = w.count() - 1
                w.setCurrentIndex(max(0, i))
            self.spin_peak.setValue(s['peak_rate'])
            self.spin_gain.setValue(s['gain'])
            self.chk_skip.setChecked(s['skippable'])
            self.chk_srt.setChecked(s['copy_srt'])
        finally:
            self._loading = was
        self._update_audio_enabled()

    def form_settings(self):
        return core.clean_settings(dict(
            size=self.cmb_size.currentData(), fit=self.cmb_fit.currentData(), fps=self.cmb_fps.currentData(),
            quality=self.cmb_quality.currentData(), peak_rate=self.spin_peak.value(), skippable=self.chk_skip.isChecked(),
            audio=self.cmb_audio.currentData(), level=self.cmb_level.currentData(), rate=self.cmb_rate.currentData(),
            gain=self.spin_gain.value(),
            copy_srt=self.chk_srt.isChecked()))

    def _fps_edited(self, *_):
        """30 fps (4.0): the peak rate follows when it is the other's default
        (160 -> 104 on choosing 30, 104 -> 160 on leaving it); a rate set by hand stays."""
        fps = self.cmb_fps.currentData()
        was, self._fps_was = self._fps_was, fps
        if self._loading or was is None or was == fps:
            return
        old, new = gbvconv.default_peak_rate(was), gbvconv.default_peak_rate(fps)
        if old != new and self.spin_peak.value() == old:
            self.spin_peak.setValue(new)

    def _settings_edited(self, *_):
        self._update_audio_enabled()
        if self._loading:
            return
        s = self.form_settings()
        if self.current is not None:
            old = self.current.settings
            self.current.settings = s
            self._reset_status(self.current)
            if (old['size'], old['fit']) != (s['size'], s['fit']) or (old['quality'] != s['quality'] and self.chk_encoded.isChecked()):
                self._request_preview(keep_source=True)
        self.defaults = s
        self._update_estimate()

    def _settings_changed_preview(self, *_):
        if self.current is not None:
            self._request_preview(keep_source=True)

    def _update_audio_enabled(self):
        on = self.cmb_audio.currentData() != 'none'
        self.cmb_rate.setEnabled(on and self.thread is None)
        self.spin_gain.setEnabled(on and self.thread is None)
        self.cmb_level.setEnabled(on and self.thread is None)

    def _job_fields_edited(self):
        if self._loading or self.current is None:
            return
        self.current.title = self.edit_title.text().strip() or os.path.splitext(self.current.name)[0]
        out = self.edit_output.text().strip()
        if out:
            if not out.lower().endswith('.gbvideo'):
                out += '.gbvideo'
            self.current.output = os.path.abspath(out)
        self.edit_output.setText(self.current.output)
        self._reset_status(self.current)
        self._refresh_item(self.current)

    def _reset_status(self, job):
        if job.status in ('Done', 'Failed', 'Cancelled'):
            job.status, job.message = 'Waiting', ''
            self._refresh_item(job)

    def browse_output(self):
        if self.current is None:
            return
        path, _ = QFileDialog.getSaveFileName(self, 'Output file', self.current.output, 'GBA videos (*.gbvideo)')
        if path:
            self.edit_output.setText(path)
            self._job_fields_edited()

    def _out_folder_mode(self, on):
        if self._loading:
            return
        if not on and not self.out_folder:
            self.choose_out_folder()
            if not self.out_folder:
                self._loading = True
                self.chk_same_folder.setChecked(True)
                self._loading = False
                return
        self.same_folder = on
        self._show_out_folder()

    def choose_out_folder(self):
        d = QFileDialog.getExistingDirectory(self, 'Folder for the converted videos', self.out_folder or self.last_dir)
        if d:
            self.set_out_folder(d)

    def set_out_folder(self, d):
        """New videos (and the selected one) go to folder d."""
        self.out_folder = d
        self.same_folder = False
        self._loading = True
        self.chk_same_folder.setChecked(False)
        self._loading = False
        if self.current is not None and self.thread is None:
            self.current.output = core.default_output(self.current.source, d)
            self.edit_output.setText(self.current.output)
            self._refresh_item(self.current)
        self._show_out_folder()

    def _show_out_folder(self):
        text = 'next to each video' if self.same_folder or not self.out_folder else self.out_folder
        fm = self.lbl_out_folder.fontMetrics()
        self.lbl_out_folder.setText(fm.elidedText(text, Qt.ElideMiddle, 250))
        self.lbl_out_folder.setToolTip(text)

    def reset_settings(self):
        """The picture, sound and subtitle settings back to the defaults: for
        the selected video and for videos added later."""
        self._fill_settings(core.clean_settings({}))
        self._settings_edited()
        self.lbl_status.setText('Settings reset to default')

    def apply_to_all(self):
        s = self.form_settings()
        for j in self.jobs:
            if j.status != 'Converting':
                j.settings = dict(s)
                self._reset_status(j)
        self._update_estimate()

    def copy_command(self):
        if self.current is None:
            return
        cmd = core.command_line(self.current.argv())
        QGuiApplication.clipboard().setText(cmd)
        self.lbl_status.setText('Command copied')

    def _update_form_enabled(self):
        busy = self.thread is not None
        has = self.current is not None
        for w in (self.cmb_size, self.cmb_fit, self.cmb_fps, self.cmb_quality, self.spin_peak, self.chk_skip,
                  self.cmb_audio, self.chk_srt, self.spin_workers, self.btn_apply_all, self.btn_add, self.btn_reset):
            w.setEnabled(not busy)
        for w in (self.edit_title, self.edit_output, self.btn_mark_start, self.btn_mark_end, self.btn_trim_reset,
                  self.edit_start, self.edit_end, self.btn_remove):
            w.setEnabled(has and not busy)
        for w in (self.timeline, self.btn_prev, self.btn_next, self.btn_cmd):
            w.setEnabled(has)
        self.btn_convert.setEnabled(bool(self.jobs) and not busy)
        self.act_convert.setEnabled(bool(self.jobs) and not busy)
        self.act_add.setEnabled(not busy)
        self.btn_cancel.setEnabled(busy)
        self._update_audio_enabled()

    # ------------------------------------------------------------------ estimate
    def _update_estimate(self):
        job = self.current
        s = job.settings if job else self.form_settings()
        secs = job.duration() if job else None
        e = core.estimate(s, secs or 0)
        cap = f'{s["peak_rate"]:g} KiB/s' if s['peak_rate'] else 'no cap'
        lines = []
        if secs:
            lines.append(f'<b>About {core.human_bytes(e["typical_bytes"])}</b> for {core.human_time(secs)} '
                         f'(a typical film; at most {core.human_bytes(e["max_bytes"])}).')
        lines.append(f'Data rate: about {e["typical_kibs"]:.0f} KiB/s on average, at most {e["peak_kibs"]:.0f} KiB/s '
                     f'in any second (peak cap: {cap}); sound {e["audio_kibs"]:.1f} KiB/s.')
        safe = gbvconv.default_peak_rate(s['fps'])
        if s['peak_rate'] == 0 or s['peak_rate'] > safe:
            lines.append(f'<span style="color:#b06000">Above {safe:g} KiB/s{" at 30 fps" if s["fps"] == "30" else ""} '
                         f'a slow card may make the picture stutter.</span>')
        if self.jobs and len(self.jobs) > 1:
            tot = sum(core.estimate(j.settings, j.duration() or 0)['typical_bytes'] for j in self.jobs)
            lines.append(f'All {len(self.jobs)} videos: about {core.human_bytes(tot)}.')
        self.lbl_estimate.setText('<br>'.join(lines))

    # ------------------------------------------------------------------ preview and trim
    def _scrubbed(self, t):
        self._show_pos()
        self._scrub_timer.start()

    def _step(self, n):
        self.timeline.set_pos(self.timeline.pos + n * self.timeline.step, emit=True)

    def _show_pos(self):
        self.lbl_pos.setText(f'{core.human_time(self.timeline.pos, 2)} / {core.human_time(self.timeline.duration, 1)}')

    def _request_preview(self, keep_source=False):
        job = self.current
        if job is None or self.ffmpeg_error:
            return
        t = self.timeline.pos
        cached = self._src_cache if keep_source and self._src_cache and self._src_cache[0] == (job.source, t) else None
        self.preview.request(dict(path=job.source, t=t, info=job.info, settings=job.settings, source=cached is None,
                                  encoded=self.chk_encoded.isChecked(), job=job.id))
        self._show_pos()

    def _preview_ready(self, req, src, pic, enc):
        job = self.current
        if job is None or req['job'] != job.id:
            return
        if src is not None:
            self._src_cache = ((req['path'], req['t']), src)
            self.pic_source.set_image(rgb_image(src))
        elif req['source']:
            self.pic_source.set_image(None)
            self.pic_source.setText('No picture here')
        self._last_pic = pic
        shown = enc if enc is not None else pic
        if pic is None:
            self.pic_gba.set_image(None)
        else:
            self.pic_gba.set_image(rgb_image(core.gba_screen(shown, req['settings'])))

    def _preview_failed(self, req, msg):
        self.lbl_status.setText(f'Preview: {msg}')

    def mark_start(self):
        if self.current is None:
            return
        j = self.current
        t = self.timeline.pos
        if j.end is not None and t >= j.end:
            j.end = None
        j.start = t
        self._trim_changed()

    def mark_end(self):
        if self.current is None:
            return
        j = self.current
        t = self.timeline.pos
        if t <= j.start:
            j.start = 0.0
        j.end = t
        self._trim_changed()

    def reset_trim(self):
        if self.current is None:
            return
        self.current.start, self.current.end = 0.0, None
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
        if self._loading or self.current is None:
            return
        self.set_trim(_time_to_ms(self.edit_start.time()) / 1000, _time_to_ms(self.edit_end.time()) / 1000)

    def _trim_changed(self):
        j = self.current
        self.timeline.set_range(j.start, j.end if j.end is not None else self.timeline.duration)
        self._reset_status(j)
        self._show_trim()
        self._update_estimate()

    def _show_trim(self):
        j = self.current
        self._loading = True
        try:
            if j is None:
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
        """Converts every waiting video in the list (in a background thread)."""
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
        work = []
        for j in todo:
            j.status, j.message, j.summary = 'Waiting', '', None
            self._refresh_item(j)
            work.append((j.id, j.argv(self.spin_workers.value()) + ['--quiet'], j.settings['copy_srt']))
        self.batch = [j.id for j in todo]
        self.batch_done = 0
        self.thread = ConvertThread(work, self)
        self.thread.job_started.connect(self._job_started)
        self.thread.progress.connect(self._job_progress)
        self.thread.job_done.connect(self._job_done)
        self.thread.job_failed.connect(self._job_failed)
        self.thread.job_cancelled.connect(self._job_cancelled)
        self.thread.finished.connect(self._batch_finished)
        self.progress.setValue(0)
        self.progress.setFormat('%p %')
        self.lbl_status.setText('Starting…')
        self._update_form_enabled()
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
        j.status, j.message = 'Converting', 'Converting…'
        self._refresh_item(j)
        self._job_progress(job_id, 0, None, 0.0)

    def _job_progress(self, job_id, frames, expected, seconds):
        j = self._job(job_id)
        if j is None:
            return
        n = len(self.batch)
        frac = min(1.0, frames / expected) if expected else 0.0
        self.progress.setValue(int(1000 * (self.batch_done + frac) / max(1, n)))
        speed = frames / seconds if seconds > 0 else 0
        txt = f'{j.name} ({self.batch_done + 1} of {n}): {frames}'
        if expected:
            txt += f' / {expected} frames, {100 * frac:.0f} %'
            if speed > 0 and frames:
                left = (expected - frames) / speed
                txt += f', {core.human_time(left, 0)} left'
        else:
            txt += ' frames'
        if speed:
            txt += f' ({speed:.0f} frames/s)'
        self.lbl_status.setText(txt)
        j.message = f'Converting {100 * frac:.0f} %' if expected else f'Converting ({frames} frames)'
        self._refresh_item(j)

    def _job_done(self, job_id, summary):
        j = self._job(job_id)
        self.batch_done += 1
        j.status, j.summary = 'Done', summary
        j.message = (f'{core.human_bytes(summary["bytes"])}, {summary["kib_per_s"]:.0f} KiB/s, '
                     f'{summary["encode_seconds"]:.0f} s')
        self._refresh_item(j)
        item = self.queue.item(self.jobs.index(j))
        item.setText(f'{j.name}\nDone: {j.message}')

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
        self.progress.setValue(1000 if not cancelled and not failed else self.progress.value())
        parts = []
        if done:
            parts.append(f'{len(done)} converted')
        if failed:
            parts.append(f'{len(failed)} failed')
        if cancelled:
            parts.append(f'{len(cancelled)} cancelled')
        self.lbl_status.setText(', '.join(parts) or 'Ready')
        self._update_form_enabled()
        if failed:
            self._message('error', 'Conversion failed', '\n\n'.join(f'{j.name}:\n{j.message}' for j in failed))
        warn = [f'{j.name}: {w}' for j in done for w in (j.summary.get('warnings') or [])]
        if warn:
            self._message('warning', 'Converted with warnings', '\n'.join(warn))

    # ------------------------------------------------------------------ help
    def show_about(self):
        try:
            ff = gbvconv.find_ffmpeg()
        except gbvconv.ConvertError:
            ff = 'not found'
        text = (f'<h3>{APP_NAME} {VERSION}</h3>'
                '<p>Converts videos to <b>.gbvideo</b> files for gbavideo, the Game Boy Advance video player '
                '(github.com/Xinon232/gbavideo).</p>'
                '<p>© Halim Jarrar, 2026. GPL-3.0-or-later. This program comes with ABSOLUTELY NO WARRANTY.</p>'
                '<p><b>Credits</b><br>'
                'Video codec: Ausar\'s GBA Video Player — GPL-3.0 (used with permission).<br>'
                'Window, preview and trimming after GBA Video Studio by CompuMaxx — GPL-3.0 '
                '(github.com/CompuMaxx/gba-video-studio).<br>'
                'FFmpeg (GPL / LGPL) reads the videos; Qt for Python (PySide6, LGPL-3.0); NumPy (BSD).<br>'
                'Licences and sources: the LICENSES folder and NOTICES.md.</p>'
                f'<p style="color:gray">ffmpeg: {ff}</p>')
        QMessageBox.about(self, f'About {APP_NAME}', text)

    def show_help(self):
        d = QDialog(self)
        d.setWindowTitle('Settings explained')
        v = QVBoxLayout(d)
        t = QTextBrowser()
        t.setOpenExternalLinks(True)
        t.setHtml(HELP)
        v.addWidget(t)
        b = QDialogButtonBox(QDialogButtonBox.Close)
        b.rejected.connect(d.reject)
        v.addWidget(b)
        d.resize(620, 560)
        d.exec()

    # ------------------------------------------------------------------ closing
    def closeEvent(self, e):
        if self.thread is not None:
            if not self._confirm('Stop converting?', 'A conversion is running. Stop it and quit?'):
                e.ignore()
                return
            self.thread.cancel()
            self.thread.wait(30000)
        self.save_store()
        self.preview.stop()
        # no slot may run while Qt takes the widgets apart (a list or combo
        # box being emptied would call them on half-deleted widgets)
        for w in self.findChildren(QWidget):
            w.blockSignals(True)
        self.queue.blockSignals(True)
        e.accept()


HELP = '''
<h3>Picture</h3>
<p><b>Size</b>: the picture is always 240 pixels wide. <i>Auto</i> (default): with Fit <i>Black bars</i> a widescreen
video keeps only its picture lines (16:9: 240x136, 2.39:1: 240x100) and the GBA draws the bars, so its <i>Screen</i>
setting (Zoom, Stretch, Fill) can fill the screen; other videos get 240x160. The fixed sizes force one.</p>
<p><b>Fit</b>: <i>Black bars</i> keeps the whole picture; <i>Crop</i> fills the size and cuts the edges;
<i>Stretch</i> fills it and distorts.</p>
<p><b>Frame rate</b>: 15, 20, 24 or 30 pictures per second (the GBA's 59.73 Hz refresh / 4, / 3, / 2.5, / 2).
24 fps (default) keeps every picture of a film made at 24 fps (shown for 2 and 3 refreshes in turn, as on a TV).
20 fps needs less data. 30 fps suits videos made at 30 fps (games, phone videos, animation): smoother motion,
but the GBA decodes 30 pictures a second and has less time left to read the card, so use a peak rate of
104 KiB/s (set by itself when you choose 30) and the same data spread over more pictures shows a little less
detail in busy scenes.</p>
<p><b>Quality</b>: Low, Medium, High. Higher keeps more detail and makes larger files.</p>
<p><b>Peak rate</b>: the most data the GBA reads in any second (picture, sound and padding).
160 KiB/s is the default (at 30 fps: 104). Higher keeps busy scenes sharper but needs a faster card;
lower it when playback stutters (the card speed test ROM tells what a card manages). At 30 fps more than
104 KiB/s often stutters on slower cards; above 160 or with no cap even the sound can break up.</p>
<p><b>Skippable frames</b>: every second frame may be skipped when the GBA falls behind (Settings &gt;
Frame rate: Auto or Half). About 20 % larger files; recommended.</p>
<h3>Sound</h3>
<p>Always mono. <b>GAC</b> (default, gbamp3's codec) sounds clean with little data (about 9.3 KiB/s at 32768 Hz);
<b>No sound</b> leaves it out. <b>Rate</b>: 32768 Hz is the default, the GBA sound output's own rate and the clearest;
lower rates need less data and sound duller.</p>
<h3>File</h3>
<p><b>Title</b> is stored in the file. <b>Output</b> is the .gbvideo file (default: the video's name, next to it).
Copy it to <i>/gbavideo</i> on the SD card. <b>Subtitles</b>: a .srt file with the video's name is copied beside
the output; the GBA reads it as it is.</p>
<h3>Trimming</h3>
<p>Move along the timeline (click, drag, or the arrow keys for one frame), then <i>Start here</i> and
<i>End here</i>; or type the times. <i>Whole video</i> undoes it.</p>
<h3>Estimate</h3>
<p>The size of a typical film with these settings; still pictures need much less, very busy videos run up to the
peak rate.</p>
'''


def smoke_test(args):
    """--smoke-test VIDEO OUT.gbvideo [SECONDS]: opens the window, adds the
    video, converts its first SECONDS (default 3) to OUT through the window's
    own path and prints a JSON line; exit 0 when it was converted (for the
    package tests, also headless with QT_QPA_PLATFORM=offscreen)."""
    import json
    import time
    src, out = args[0], args[1]
    secs = float(args[2]) if len(args) > 2 else 3.0
    import tempfile
    os.environ.setdefault('GBV_CONVERTER_TEST', '1')
    tmp = tempfile.TemporaryDirectory(prefix='gbv-smoke-')
    os.environ.setdefault('GBV_CONVERTER_SETTINGS', os.path.join(tmp.name, 'settings.ini'))   # not the user's
    app = QApplication.instance() or QApplication(sys.argv[:1])
    w = MainWindow()
    w.show()
    app.processEvents()
    res = dict(ok=False, ffmpeg=getattr(w, 'ffmpeg', None))
    jobs = w.add_files([src])
    if jobs:
        j = jobs[0]
        w.set_trim(0.0, secs)
        j.output = os.path.abspath(out)
        t0 = time.time()
        while not w.preview.idle() and time.time() - t0 < 30:
            app.processEvents()
            time.sleep(0.02)
        app.processEvents()
        res['preview'] = w._last_pic is not None
        if w.start():
            while w.busy() and time.time() - t0 < 600:
                app.processEvents()
                time.sleep(0.02)
        res.update(status=j.status, message=j.message, bytes=os.path.getsize(out) if os.path.exists(out) else 0,
                   argv=j.argv())
        res['ok'] = j.status == 'Done' and res['preview']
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
    files = [a for a in args if os.path.isfile(a)]
    if files:
        QTimer.singleShot(0, lambda: w.add_files(files))
    return app.exec()
