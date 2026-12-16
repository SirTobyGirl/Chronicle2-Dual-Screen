#!/usr/bin/env bash
# Cross-compile Kazarov's pinned LGPL-only FFmpeg for Android arm64 with the NDK, into
# <repo>/.kazarov/ffmpeg/android-arm64 (the directory tools/kazarov/cmake/KazarovFfmpeg.cmake looks in).
#
# tools/kazarov/tools/ffmpeg/kz-ffmpeg has no Android target and tools/kazarov stays clean (CLAUDE.md constraint 3),
# so this reads that script's version, hash and configure flags instead of copying them.
#
#   NDK=<ndk dir> ./build-ffmpeg-android.sh
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
NDK="${NDK:-${ANDROID_NDK_HOME:-$HOME/android-toolchain/android-sdk/ndk/27.0.12077973}}"
API=29
OUT="${KZ_FFMPEG_DIR:-$ROOT/.kazarov/ffmpeg/android-arm64}"
WORK="${WORK:-$HERE/.toolchain/ffmpeg-build}"
TOOLS="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin"
[ -x "$TOOLS/aarch64-linux-android$API-clang" ] || { echo "no NDK clang under $NDK" >&2; exit 1; }

eval "$(python3 - "$ROOT/tools/kazarov/tools/ffmpeg/kz-ffmpeg" <<'PY'
import runpy, shlex, sys
g = runpy.run_path(sys.argv[1], run_name='kz_ffmpeg_import')
flags = [f for f in g['CONFIGURE_FLAGS'] if f != '--enable-ffmpeg']
print('FF_VERSION=%s FF_URL=%s FF_SHA256=%s' % (g['VERSION'], g['URL'], g['SHA256']))
print('FF_FLAGS=(%s)' % ' '.join(shlex.quote(f) for f in flags))
PY
)"
case " ${FF_FLAGS[*]} " in *" --enable-gpl "*|*" --enable-nonfree "*|*" --enable-version3 "*) echo "refusing a GPL configure" >&2; exit 1;; esac

mkdir -p "$WORK"
TARBALL="$WORK/ffmpeg-$FF_VERSION.tar.xz"
[ -f "$TARBALL" ] || curl -fL --retry 3 -o "$TARBALL.part" "$FF_URL" && mv -f "$TARBALL.part" "$TARBALL" 2>/dev/null || true
echo "$FF_SHA256  $TARBALL" | sha256sum -c - >/dev/null
rm -rf "$WORK/src"; mkdir -p "$WORK/src"; tar -xJf "$TARBALL" -C "$WORK/src" --strip-components=1
cd "$WORK/src"
./configure --prefix="$OUT" "${FF_FLAGS[@]}" \
    --enable-cross-compile --target-os=android --arch=aarch64 \
    --cc="$TOOLS/aarch64-linux-android$API-clang" --cxx="$TOOLS/aarch64-linux-android$API-clang++" \
    --ar="$TOOLS/llvm-ar" --ranlib="$TOOLS/llvm-ranlib" --strip="$TOOLS/llvm-strip" --nm="$TOOLS/llvm-nm" \
    --disable-x86asm --extra-cflags="-O2" --extra-ldflags="-Wl,-z,max-page-size=16384" > "$WORK/configure.log" 2>&1 \
    || { tail -40 "$WORK/configure.log"; exit 1; }
grep -qx 'License: LGPL version 2.1 or later' "$WORK/configure.log" || { echo "configure did not report LGPL" >&2; exit 1; }
make -j"$(nproc)" && make install
echo "FFmpeg $FF_VERSION for android-arm64 installed in $OUT"
