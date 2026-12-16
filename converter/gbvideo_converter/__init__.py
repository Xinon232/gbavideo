# halimj, 2026. GPL-3.0-or-later.
"""GBA Video Converter: a window without settings around gbvconv
(converter/gbvconv.py, the same code path as the command line) for videos
and gacsong (gbamp3's GAC converter) for music. Earlier versions' window
followed GBA Video Studio (CompuMaxx, GPL-3.0); since 5.0 it is a plain list."""
import os
import sys

APP_NAME = 'GBA Video Converter'
VERSION = '5.1'

# gbvconv.py and gbvfile.py live in the folder above this package
_here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if _here not in sys.path:
    sys.path.insert(0, _here)
