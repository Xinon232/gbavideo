# Halim Jarrar, 2026. GPL-3.0-or-later.
"""GBA Video Converter: the window around gbvconv (converter/gbvconv.py).

The window's layout, the ffmpeg lookup through imageio-ffmpeg, the preview
with a timeline and trimming follow GBA Video Studio (CompuMaxx,
https://github.com/CompuMaxx/gba-video-studio, GPL-3.0); the code is written
anew for gbavideo and the conversion is gbvconv's (the same code path as the
command line)."""
import os
import sys

APP_NAME = 'GBA Video Converter'
VERSION = '1.1'

# gbvconv.py and gbvfile.py live in the folder above this package
_here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if _here not in sys.path:
    sys.path.insert(0, _here)
