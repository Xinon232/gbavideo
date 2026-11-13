# Halim Jarrar, 2026. GPL-3.0-or-later.
"""Starts the converter window: python3 -m gbvideo_converter [VIDEO...]
(in converter/; or python3 -m converter.gbvideo_converter in the
repository), or the packaged program. `--cli ARGS` runs the command
line converter instead (gbvconv.py's options), `--version` prints the
version."""
import multiprocessing
import os
import sys


def _main():
    multiprocessing.freeze_support()          # the encoder processes of the packaged program
    for name in ('stdout', 'stderr'):         # a windowed program on Windows has none
        if getattr(sys, name) is None:
            setattr(sys, name, open(os.devnull, 'w'))
    conv = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))   # converter/
    if conv not in sys.path:
        sys.path.insert(0, conv)
    import gbvideo_converter
    args = sys.argv[1:]
    if args[:1] == ['--version']:
        print(f'{gbvideo_converter.APP_NAME} {gbvideo_converter.VERSION}')
        return 0
    if args[:1] == ['--cli']:
        import gbvconv
        gbvconv.main(args[1:])
        return 0
    from gbvideo_converter.app import run
    return run(args)


if __name__ == '__main__':
    sys.exit(_main())
