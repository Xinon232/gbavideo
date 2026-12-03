#!/usr/bin/env bash
# Halim Jarrar, 2026. GPL-3.0-or-later.
# Builds the converter's FFmpeg (LGPL, no GPL or non-free parts) from the
# unpacked sources: dav1d (AV1 decoder, BSD-2-Clause) as a static library,
# then FFmpeg's ffmpeg program linked statically against it.
#
#   bash build-ffmpeg.sh FFMPEG_SOURCE DAV1D_SOURCE BUILD_DIR
#
# Native builds only: Linux x86-64 (gcc, nasm, meson, ninja, pkg-config),
# Windows x64 in MSYS2 UCRT64 (mingw-w64-ucrt-x86_64-gcc, -nasm, -meson,
# -ninja, -pkgconf, make) or macOS, Apple Silicon or Intel (Xcode's clang;
# nasm, meson, ninja, pkg-config from Homebrew). The program is BUILD_DIR/ffmpeg(.exe); the
# configure line, tool versions and logs are in BUILD_DIR/logs/.
# converter/packaging/ffmpeg/build_ffmpeg.py calls this; see BUILD-NOTES.txt.
set -euo pipefail
ffsrc=$1 dvsrc=$2 out=$3
if [[ "${MSYSTEM:-}" == UCRT64 ]]; then
  ffsrc=$(cygpath -u "$ffsrc"); dvsrc=$(cygpath -u "$dvsrc"); out=$(cygpath -u "$out")
fi
mkdir -p "$out/logs"
out=$(cd "$out" && pwd)
case "$out" in *' '*) echo 'the build folder must not contain spaces' >&2; exit 1;; esac
prefix="$out/prefix"
jobs=${BUILD_JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}
unset PKG_CONFIG_PATH CPATH LIBRARY_PATH C_INCLUDE_PATH CPLUS_INCLUDE_PATH CFLAGS LDFLAGS CPPFLAGS
export PKG_CONFIG_LIBDIR="$prefix/lib/pkgconfig" LC_ALL=C

extra=()
exe=
case "$(uname -s)" in
  Linux) extra+=(--enable-pthreads);;
  Darwin) extra+=(--enable-pthreads);;   # links only macOS's own libSystem (no frameworks: autodetect is off)
  MINGW*|MSYS*)
    [[ "${MSYSTEM:-}" == UCRT64 ]] || { echo 'run this in MSYS2 UCRT64' >&2; exit 1; }
    # self-contained ffmpeg.exe: no libgcc / libwinpthread DLLs
    extra+=(--enable-w32threads --extra-ldflags=-static --extra-ldexeflags=-static)
    exe=.exe;;   # the make target carries the suffix on Windows
  *) echo "unsupported system: $(uname -s)" >&2; exit 1;;
esac

{
  uname -a; gcc --version | sed -n 1p; nasm -v; meson --version; ninja --version; make --version | sed -n 1p
  pkg-config --version
} > "$out/logs/tools.txt" 2>&1 || true

# dav1d: static, 8- and 16-bit, no tools or tests
meson setup "$out/dav1d-build" "$dvsrc" --prefix="$prefix" --libdir=lib --buildtype=release \
  --default-library=static -Denable_tools=false -Denable_tests=false -Denable_examples=false \
  -Denable_docs=false > "$out/logs/dav1d-setup.log" 2>&1 || { cat "$out/logs/dav1d-setup.log"; exit 1; }
ninja -C "$out/dav1d-build" -j "$jobs" install > "$out/logs/dav1d-build.log" 2>&1 || { tail -50 "$out/logs/dav1d-build.log"; exit 1; }

# FFmpeg: LGPL (no --enable-gpl, --enable-version3 or --enable-nonfree), nothing
# taken from the system by itself (--disable-autodetect), no network or
# devices (lavfi for test pictures), every native decoder, demuxer, parser
# and filter, and only the encoders the tests and the smoke test use.
mkdir -p "$out/ffmpeg-build"
cd "$out/ffmpeg-build"
conf=("$ffsrc/configure" --prefix="$prefix" --pkg-config-flags=--static
  --disable-autodetect --disable-shared --enable-static --disable-debug --disable-doc
  --disable-ffplay --disable-ffprobe --disable-network --disable-devices --enable-indev=lavfi
  --disable-encoders --enable-encoder=mpeg4,aac,pcm_s16le,pcm_f32le,pcm_u8,rawvideo,wrapped_avframe,ffv1
  --enable-libdav1d --extra-version=gbavideo "${extra[@]}")
printf '%q ' "${conf[@]}" > "$out/logs/configure-command.txt"
"${conf[@]}" > "$out/logs/configure.log" 2>&1 || { tail -40 "$out/logs/configure.log"; tail -40 ffbuild/config.log; exit 1; }
make -j"$jobs" "ffmpeg$exe" > "$out/logs/make.log" 2>&1 || { tail -60 "$out/logs/make.log"; exit 1; }
if [[ -f ffmpeg.exe ]]; then
  strip ffmpeg.exe; cp ffmpeg.exe "$out/ffmpeg.exe"
  objdump -p "$out/ffmpeg.exe" | grep 'DLL Name' > "$out/logs/dependencies.txt" || true
else
  strip ffmpeg; cp ffmpeg "$out/ffmpeg"
  if [[ "$(uname -s)" == Darwin ]]; then
    otool -L "$out/ffmpeg" | tail -n +2 > "$out/logs/dependencies.txt" || true
  else
    ldd "$out/ffmpeg" > "$out/logs/dependencies.txt" || true
  fi
fi
echo "built $out/ffmpeg"
