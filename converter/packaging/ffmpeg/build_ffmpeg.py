#!/usr/bin/env python3
# Halim Jarrar, 2026. GPL-3.0-or-later.
"""Builds the FFmpeg program the packaged converter bundles, from source, and
the archive of its complete corresponding source.

  python build_ffmpeg.py --out DIR [--sources DIR] [--reuse]

FFmpeg and dav1d at the commits of ffmpeg-sources.json (no patches), built
by build-ffmpeg.sh as an LGPL program (no GPL, version 3 or non-free parts;
nothing taken from the system by itself). In DIR:

  ffmpeg(.exe)                                  the program
  ffmpeg-9.0.2-dav1d-1.5.4-source.tar.gz        the corresponding source: both
                                                source trees and this recipe
  ffmpeg-build.json                             versions, commits, configure
                                                line, checksums, the checks
  logs/                                         configure / build logs

The sources come from --sources DIR when it holds the unpacked trees
(ffmpeg-9.0.2/, dav1d-1.5.4/: an unpacked source archive works offline),
else they are cloned (git) at the tag and the commit is checked. --reuse
keeps an earlier build in DIR when it was made from the same sources and
recipe. The build is checked: the licence (LGPL), the decoders, demuxers
and filters the converter needs, a test conversion, and that the program
needs no libraries beyond the system's (no MSYS2 / MinGW DLLs on Windows).

On Windows run it with a normal Python; FFMPEG_BASH names MSYS2's bash.exe
(…/msys64/usr/bin/bash.exe) and the build runs in UCRT64. See
BUILD-NOTES.txt."""
import argparse
import gzip
import hashlib
import io
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
RECIPE = ('build_ffmpeg.py', 'build-ffmpeg.sh', 'ffmpeg-sources.json', 'BUILD-NOTES.txt')
WIN = sys.platform == 'win32'
EXE = 'ffmpeg.exe' if WIN else 'ffmpeg'
NEEDED = {
    'decoders': ['h264', 'hevc', 'vp8', 'vp9', 'libdav1d', 'mpeg4', 'mpeg2video', 'mpeg1video', 'msmpeg4', 'wmv3',
                 'vc1', 'prores', 'mjpeg', 'theora', 'ffv1', 'rawvideo', 'aac', 'mp3float', 'ac3', 'eac3', 'opus',
                 'vorbis', 'flac', 'alac', 'wmav2', 'pcm_s16le', 'dca'],
    'demuxers': ['mov', 'matroska', 'avi', 'mpegts', 'mpeg', 'flv', 'asf', 'ogg', 'wav', 'm4v', 'image2'],
    'filters': ['fps', 'scale', 'pad', 'crop', 'setsar', 'format', 'split', 'transpose', 'hflip', 'vflip',
                'volume', 'aresample'],
    'encoders': ['mpeg4', 'aac', 'rawvideo', 'pcm_s16le'],
}


def lock():
    return json.loads((HERE / 'ffmpeg-sources.json').read_text(encoding='utf-8'))['sources']


def source_name():
    s = lock()
    return f"ffmpeg-{s['ffmpeg']['version']}-dav1d-{s['dav1d']['version']}-source"


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


def recipe_bytes(name):
    """A recipe file as committed (LF line ends, also from a Windows checkout)."""
    return (HERE / name).read_bytes().replace(b'\r\n', b'\n')


def recipe_hash():
    h = hashlib.sha256()
    for n in RECIPE:
        h.update(n.encode() + b'\0' + recipe_bytes(n) + b'\0')
    return h.hexdigest()


def git(*args, cwd=None):
    return subprocess.run(['git', '-c', 'core.autocrlf=false', '-c', 'core.eol=lf', *args], cwd=cwd, check=True,
                          capture_output=True).stdout


def fetch(name, src, work):
    """The git tree of a source at its pinned commit, as a tar stream (git archive)."""
    repo = work / f'{name}.git'
    if not repo.exists():
        print(f'  cloning {src["repository"]} {src["tag"]}', flush=True)
        subprocess.run(['git', '-c', 'core.autocrlf=false', 'clone', '-q', '--depth', '1', '--branch', src['tag'],
                        '--no-checkout', src['repository'], str(repo)], check=True)
    head = git('rev-parse', 'HEAD^{commit}', cwd=repo).decode().strip()
    if head != src['commit']:
        sys.exit(f'{name}: tag {src["tag"]} is commit {head}, not the pinned {src["commit"]}')
    return git('archive', '--format=tar', src['commit'], cwd=repo)


def norm(info, mtime):
    info.uid = info.gid = 0
    info.uname = info.gname = ''
    info.mtime = mtime
    info.pax_headers = {}
    return info


def tree_tar(root):
    """A tar stream of an unpacked tree (from an earlier source archive)."""
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode='w', format=tarfile.PAX_FORMAT) as t:
        for p in sorted(root.rglob('*')):
            t.add(p, arcname=p.relative_to(root).as_posix(), recursive=False)
    return buf.getvalue()


def make_source_archive(trees, out):
    """trees: (name, version, tar bytes). Deterministic: sorted members, no
    owners, the times git gives (the commit's), gzip without a name or time."""
    top = source_name()
    raw = io.BytesIO()
    first_mtime = None
    with tarfile.open(fileobj=raw, mode='w', format=tarfile.PAX_FORMAT) as t:
        for name, ver, data in trees:
            with tarfile.open(fileobj=io.BytesIO(data), mode='r:') as src:
                members = sorted((m for m in src.getmembers() if m.type in (tarfile.REGTYPE, tarfile.DIRTYPE,
                                                                             tarfile.SYMTYPE)), key=lambda m: m.name)
                for m in members:
                    rel = m.name.rstrip('/')
                    if not rel or rel == '.':
                        continue
                    ti = tarfile.TarInfo(f'{top}/{name}-{ver}/{rel}')
                    ti.type, ti.mode, ti.linkname = m.type, (0o755 if m.mode & 0o111 else 0o644), m.linkname
                    norm(ti, m.mtime)
                    if first_mtime is None:
                        first_mtime = m.mtime
                    if m.isfile():
                        ti.size = m.size
                        t.addfile(ti, src.extractfile(m))
                    else:
                        t.addfile(ti)
        for n in RECIPE:
            b = recipe_bytes(n)
            ti = norm(tarfile.TarInfo(f'{top}/recipe/{n}'), first_mtime)
            ti.mode = 0o755 if n.endswith(('.py', '.sh')) else 0o644
            ti.size = len(b)
            t.addfile(ti, io.BytesIO(b))
    data = raw.getvalue()
    with open(out, 'wb') as f, gzip.GzipFile(filename='', mode='wb', fileobj=f, mtime=0, compresslevel=9) as g:
        g.write(data)
    return hashlib.sha256(data).hexdigest()


def unpack(archive, dest):
    with tarfile.open(archive) as t:
        t.extractall(dest, filter='tar')
    return dest / source_name()


def run_build(ffsrc, dvsrc, out):
    script = HERE / 'build-ffmpeg.sh'
    if WIN:
        bash = os.environ.get('FFMPEG_BASH')
        if not bash or not Path(bash).is_file():
            sys.exit('FFMPEG_BASH must name MSYS2\'s usr/bin/bash.exe (see BUILD-NOTES.txt)')
        env = dict(os.environ, MSYSTEM='UCRT64', CHERE_INVOKING='1')
        q = lambda p: "'" + str(p).replace('\\', '/') + "'"
        cmd = [bash, '--login', '-c', f'exec bash {q(script)} {q(ffsrc)} {q(dvsrc)} {q(out)}']
    else:
        env, cmd = dict(os.environ), ['bash', str(script), str(ffsrc), str(dvsrc), str(out)]
    subprocess.run(cmd, env=env, check=True)


def listing(ff, what):
    """The names ffmpeg -decoders / -demuxers / ... lists (after its legend)."""
    r = subprocess.run([str(ff), '-hide_banner', f'-{what}'], capture_output=True, text=True, timeout=60)
    names, started = set(), False
    for line in r.stdout.splitlines():
        if line.strip().startswith('--'):
            started = True
        elif started and len(line.split()) >= 2:
            names.update(line.split()[1].split(','))
    return names


def check(ff, work):
    """The checks of a built program; returns the report, exits on a failure."""
    rep = {}
    v = subprocess.run([str(ff), '-hide_banner', '-version'], capture_output=True, text=True, timeout=60).stdout
    conf = next((ln for ln in v.splitlines() if ln.startswith('configuration:')), '')
    rep['version'] = v.splitlines()[0] if v else ''
    rep['configuration'] = conf
    bad = [f for f in ('--enable-gpl', '--enable-version3', '--enable-nonfree') if f in conf]
    if bad or not conf:
        sys.exit(f'ffmpeg configuration not LGPL: {bad or "no configuration line"}')
    lic = subprocess.run([str(ff), '-hide_banner', '-L'], capture_output=True, text=True, timeout=60).stdout
    if 'GNU Lesser General Public' not in lic or 'GNU General Public License as' in lic.split('Lesser', 1)[0]:
        sys.exit('ffmpeg -L does not say LGPL')
    rep['licence'] = 'LGPL-2.1-or-later'
    for what, names in NEEDED.items():
        have = listing(ff, what)
        missing = [n for n in names if n not in have]
        if missing:
            sys.exit(f'ffmpeg lacks {what}: {missing}')
        rep[what] = len(have)
    clip = work / 'check.mp4'
    subprocess.run([str(ff), '-v', 'error', '-y', '-f', 'lavfi', '-i', 'testsrc2=s=320x240:r=30:d=2', '-f', 'lavfi',
                    '-i', 'sine=f=440:d=2', '-shortest', '-c:v', 'mpeg4', '-c:a', 'aac', str(clip)], check=True,
                   timeout=300)
    r = subprocess.run([str(ff), '-v', 'error', '-threads', '2', '-i', str(clip), '-an', '-vf',
                        'fps=20,scale=w=240:h=160:force_original_aspect_ratio=decrease:flags=area,pad=240:160:(ow-iw)/2:'
                        '(oh-ih)/2,setsar=1,format=rgb24', '-f', 'rawvideo', '-'], capture_output=True, timeout=300)
    frames = len(r.stdout) // (240 * 160 * 3)
    a = subprocess.run([str(ff), '-v', 'error', '-i', str(clip), '-vn', '-ac', '1', '-ar', '18157', '-f', 's16le', '-'],
                       capture_output=True, timeout=300)
    if r.returncode or frames != 40 or a.returncode or abs(len(a.stdout) // 2 - 2 * 18157) > 2048:
        sys.exit(f'ffmpeg test conversion failed: {frames} frames, {len(a.stdout)} sound bytes')
    rep['test_conversion'] = f'{frames} pictures 240x160, {len(a.stdout) // 2} samples'
    deps = (work.parent / 'logs' / 'dependencies.txt')
    text = deps.read_text(errors='replace') if deps.exists() else ''
    if WIN:
        dlls = re.findall(r'DLL Name:\s*(\S+)', text)
        foreign = [d for d in dlls if d.lower().startswith('lib')]
    elif sys.platform == 'darwin':          # otool -L: only macOS's own libraries
        dlls = [ln.split()[0] for ln in text.splitlines() if ln.strip()]
        foreign = [d for d in dlls if not d.startswith(('/usr/lib/', '/System/Library/'))]
    else:
        dlls = [ln.split()[0] for ln in text.splitlines() if ln.strip()]
        foreign = [d for d in dlls if not re.match(r'(linux-vdso|/lib.*/ld-linux|ld-linux|libc\.so|libm\.so|'
                                                   r'libpthread\.so|libdl\.so|librt\.so)', d)]
    if foreign:
        sys.exit(f'ffmpeg needs libraries that are not part of the system: {foreign}')
    rep['libraries'] = dlls
    return rep


def build(out, sources=None, reuse=False):
    out = Path(out).resolve()
    src = lock()
    info_path = out / 'ffmpeg-build.json'
    if reuse and info_path.exists():
        info = json.loads(info_path.read_text())
        ok = (info.get('recipe_sha256') == recipe_hash() and info.get('platform') == sys.platform and
              (out / EXE).exists() and sha256(out / EXE) == info.get('ffmpeg_sha256') and
              (out / info['source_archive']).exists() and sha256(out / info['source_archive']) == info.get('source_archive_sha256'))
        if ok:
            print(f'ffmpeg: reusing {out / EXE}', flush=True)
            return info
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    work = out / 'work'
    work.mkdir()
    trees = []
    for name in ('ffmpeg', 'dav1d'):
        s = src[name]
        local = Path(sources) / f'{name}-{s["version"]}' if sources else None
        if local and local.is_dir():
            data = tree_tar(local)
        else:
            data = fetch(name, s, work)
        trees.append((name, s['version'], data))
    archive = out / f'{source_name()}.tar.gz'
    tar_sha = make_source_archive(trees, archive)
    # build from the archive just made: what is built is what is offered
    tree = unpack(archive, work / 'src')
    build_dir = out / 'build'
    run_build(tree / f'ffmpeg-{src["ffmpeg"]["version"]}', tree / f'dav1d-{src["dav1d"]["version"]}', build_dir)
    shutil.move(str(build_dir / EXE), str(out / EXE))
    shutil.move(str(build_dir / 'logs'), str(out / 'logs'))
    rep = check(out / EXE, out / 'work')
    info = dict(platform=sys.platform, machine=platform.machine(), system=platform.platform(), sources=src,
                configure=(out / 'logs' / 'configure-command.txt').read_text(errors='replace').strip(),
                ffmpeg=EXE, ffmpeg_sha256=sha256(out / EXE), source_archive=archive.name,
                source_archive_sha256=sha256(archive), source_tar_sha256=tar_sha, recipe_sha256=recipe_hash(),
                checks=rep)
    info_path.write_text(json.dumps(info, indent=1) + '\n', encoding='utf-8')
    shutil.rmtree(work, ignore_errors=True)
    shutil.rmtree(build_dir, ignore_errors=True)
    print(f'ffmpeg: {out / EXE} ({(out / EXE).stat().st_size / 1048576:.1f} MiB), source {archive.name} '
          f'({archive.stat().st_size / 1048576:.1f} MiB)', flush=True)
    return info


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--out', required=True, help='output folder (emptied unless --reuse finds a matching build)')
    ap.add_argument('--sources', help='folder with the unpacked source trees (an unpacked source archive)')
    ap.add_argument('--reuse', action='store_true')
    a = ap.parse_args()
    info = build(a.out, a.sources, a.reuse)
    print(json.dumps({k: info[k] for k in ('ffmpeg_sha256', 'source_archive', 'source_archive_sha256')}, indent=1))


if __name__ == '__main__':
    main()
