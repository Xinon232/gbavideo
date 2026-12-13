# halimj, 2026. GPL-3.0-or-later.
"""Widgets of the converter window: the timeline with the trimmed range
(after GBA Video Studio's video label with its range bar) and a picture
label that scales its image without smoothing."""
from PySide6.QtCore import Qt, Signal, QRectF, QPointF, QSize
from PySide6.QtGui import QPainter, QColor, QImage, QPixmap, QPen, QPolygonF
from PySide6.QtWidgets import QWidget, QLabel, QSizePolicy


class Timeline(QWidget):
    """A scrub bar: the position (seconds) and the trimmed range [start, end].
    Click or drag to move; Left / Right step a frame, Page Up / Down 10 s,
    Home / End the start / end of the range."""
    moved = Signal(float)

    def __init__(self, parent=None):
        super().__init__(parent)
        self.duration = 0.0
        self.pos = 0.0
        self.start = 0.0
        self.end = 0.0
        self.step = 1 / 25
        self.setMinimumHeight(34)
        self.setFocusPolicy(Qt.StrongFocus)
        self.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Fixed)
        self.setToolTip('Click or drag to look at a picture. Keys: Left / Right one frame, '
                        'Page Up / Down 10 s, Home / End the start / end of the range.')

    def set_media(self, duration, step):
        self.duration = max(0.0, duration or 0.0)
        self.step = step if step > 0 else 1 / 25
        self.pos, self.start, self.end = 0.0, 0.0, self.duration
        self.update()

    def set_range(self, start, end):
        self.start, self.end = start, end
        self.update()

    def set_pos(self, t, emit=False):
        t = min(max(0.0, t), self.duration)
        if t != self.pos:
            self.pos = t
            self.update()
            if emit:
                self.moved.emit(t)

    def _x(self, t):
        m = 8
        return m + (self.width() - 2 * m) * (t / self.duration if self.duration else 0)

    def _t(self, x):
        m = 8
        w = max(1, self.width() - 2 * m)
        return min(max(0.0, (x - m) / w), 1.0) * self.duration

    def paintEvent(self, _):
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        pal = self.palette()
        h = self.height()
        groove = QRectF(8, h / 2 - 4, self.width() - 16, 8)
        p.setPen(Qt.NoPen)
        p.setBrush(pal.mid())
        p.drawRoundedRect(groove, 3, 3)
        if self.duration:
            sel = QRectF(self._x(self.start), groove.top(), max(2.0, self._x(self.end) - self._x(self.start)), groove.height())
            p.setBrush(QColor(80, 160, 230) if self.isEnabled() else pal.dark().color())
            p.drawRect(sel)
            # range ends
            p.setPen(QPen(QColor(30, 90, 160), 2))
            for t in (self.start, self.end):
                x = self._x(t)
                p.drawLine(QPointF(x, groove.top() - 5), QPointF(x, groove.bottom() + 5))
            # playhead
            x = self._x(self.pos)
            p.setPen(Qt.NoPen)
            p.setBrush(pal.text())
            p.drawPolygon(QPolygonF([QPointF(x - 6, 2), QPointF(x + 6, 2), QPointF(x, 10)]))
            p.drawRect(QRectF(x - 1, 2, 2, h - 4))
        if self.hasFocus():
            p.setPen(QPen(pal.highlight().color(), 1, Qt.DotLine))
            p.setBrush(Qt.NoBrush)
            p.drawRect(QRectF(0.5, 0.5, self.width() - 1, h - 1))
        p.end()

    def mousePressEvent(self, e):
        if self.duration and e.button() == Qt.LeftButton:
            self.set_pos(self._t(e.position().x()), emit=True)

    def mouseMoveEvent(self, e):
        if self.duration and e.buttons() & Qt.LeftButton:
            self.set_pos(self._t(e.position().x()), emit=True)

    def keyPressEvent(self, e):
        k = e.key()
        moves = {Qt.Key_Left: -self.step, Qt.Key_Right: self.step, Qt.Key_PageUp: -10.0, Qt.Key_PageDown: 10.0}
        if k in moves:
            self.set_pos(self.pos + moves[k], emit=True)
        elif k == Qt.Key_Home:
            self.set_pos(self.start, emit=True)
        elif k == Qt.Key_End:
            self.set_pos(self.end, emit=True)
        else:
            super().keyPressEvent(e)


def rgb_image(a):
    """QImage of an (h, w, 3) uint8 array (copied)."""
    h, w = a.shape[:2]
    return QImage(a.tobytes(), w, h, 3 * w, QImage.Format_RGB888).copy()


class Picture(QLabel):
    """Shows an image scaled to fit, keeping its aspect (smooth or pixelated)."""

    def __init__(self, text='', smooth=True, parent=None):
        super().__init__(text, parent)
        self.smooth = smooth
        self.image = None
        self.setAlignment(Qt.AlignCenter)
        self.setMinimumSize(240, 160)
        sp = QSizePolicy(QSizePolicy.Expanding, QSizePolicy.Preferred)
        sp.setHeightForWidth(True)
        self.setSizePolicy(sp)
        self._style()

    def _style(self):
        # black only as the empty frame; a picture sits on the window's own
        # colour, so a wide video gets no tall black bands around it
        self.setStyleSheet('background: black; color: #bbb;' if self.image is None else '')

    def hasHeightForWidth(self):
        return True

    def heightForWidth(self, w):
        if self.image is None or not self.image.width():
            return w * 2 // 3
        return max(160, w * self.image.height() // self.image.width())

    def sizeHint(self):
        return QSize(360, 240)

    def set_image(self, img):
        self.image = img
        self._style()
        self.updateGeometry()
        if img is None:
            self.setPixmap(QPixmap())          # (setText shows a message instead)
        self._rescale()

    def resizeEvent(self, e):
        super().resizeEvent(e)
        self._rescale()

    def _rescale(self):
        if self.image is None:
            return                             # keep a text shown in the empty frame
        size = self.size()
        if not self.smooth:      # whole multiples keep the GBA pixels square and sharp
            k = max(1, min(size.width() // self.image.width(), size.height() // self.image.height()))
            pm = QPixmap.fromImage(self.image.scaled(self.image.width() * k, self.image.height() * k,
                                                     Qt.IgnoreAspectRatio, Qt.FastTransformation))
        else:
            pm = QPixmap.fromImage(self.image.scaled(size, Qt.KeepAspectRatio, Qt.SmoothTransformation))
        self.setPixmap(pm)
