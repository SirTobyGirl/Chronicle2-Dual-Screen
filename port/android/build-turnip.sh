#!/usr/bin/env bash
# Build Turnip, Mesa's open-source Vulkan driver for Adreno, from Mesa's own release, unmodified, for the app to carry as
# assets/driver/Turnip.zip (ChronicleTwoDriver.java). Mesa is under the MIT licence; its text goes into the zip.
#
#   CHRONICLE_TOOLCHAIN=~/android-toolchain ./build-turnip.sh
#
# Needs python3 with venv, bison, flex and m4 (on Fedora without them: dnf download and rpm2cpio; set BISON_PKGDATADIR and M4).
# build-android.sh puts the result in the APK when it is there. After a new Mesa: MESA_VERSION and MESA_SHA256 (from its release notes,
# https://docs.mesa3d.org/relnotes/), then a town and a dungeon on the Thor.
set -euo pipefail
MESA_VERSION=26.3.3
MESA_SHA256=36d5dd6f96244ceb3ab27e93cd20da63c8c57800151d032955d4d7adc81df025
HERE="$(cd "$(dirname "$0")" && pwd)"
TC="${CHRONICLE_TOOLCHAIN:-$HERE/.toolchain}"
BIN="$TC/android-sdk/ndk/27.0.12077973/toolchains/llvm/prebuilt/linux-x86_64/bin"
OUT="$TC/turnip"
say() { printf '\n== %s\n' "$*"; }

for tool in python3 bison flex m4 curl; do
    command -v "$tool" >/dev/null || { echo "$tool is needed" >&2; exit 1; }
done
[ -x "$BIN/clang" ] || { echo "no NDK in $TC: run ./build-android.sh first" >&2; exit 1; }
mkdir -p "$OUT/assets/driver"
cd "$OUT"

[ -x venv/bin/meson ] || { python3 -m venv venv; venv/bin/pip -q install meson ninja mako pyyaml packaging; }
export PATH="$OUT/venv/bin:$PATH:$TC/glslang/bin"

tarball="mesa-$MESA_VERSION.tar.xz"
[ -f "$tarball" ] || curl -fL -o "$tarball" "https://archive.mesa3d.org/$tarball"
echo "$MESA_SHA256  $tarball" | sha256sum -c -
rm -rf "mesa-$MESA_VERSION" build pack
tar xf "$tarball"

cat > cross.ini <<INI
[binaries]
ar = '$BIN/llvm-ar'
c = ['$BIN/aarch64-linux-android33-clang']
cpp = ['$BIN/aarch64-linux-android33-clang++', '-fno-exceptions', '-fno-unwind-tables', '-fno-asynchronous-unwind-tables', '--start-no-unused-arguments', '-static-libstdc++', '--end-no-unused-arguments']
c_ld = 'lld'
cpp_ld = 'lld'
strip = '$BIN/llvm-strip'
pkg-config = '/bin/false'
[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'armv8'
endian = 'little'
INI

say "Turnip $MESA_VERSION"
meson setup build "mesa-$MESA_VERSION" --cross-file cross.ini -Dbuildtype=release -Dplatforms=android -Dplatform-sdk-version=33 \
    -Dandroid-stub=true -Dgallium-drivers= -Dvulkan-drivers=freedreno -Dfreedreno-kmds=kgsl -Degl=disabled -Dgbm=disabled \
    -Dglx=disabled -Dopengl=false -Dllvm=disabled -Dzstd=disabled >meson.log
ninja -C build src/freedreno/vulkan/libvulkan_freedreno.so >ninja.log

mkdir pack
"$BIN/llvm-strip" -o pack/libvulkan_freedreno.so build/src/freedreno/vulkan/libvulkan_freedreno.so
cp "mesa-$MESA_VERSION/licenses/MIT" pack/LICENSE
cat > pack/meta.json <<JSON
{
  "schemaVersion": 1,
  "name": "Turnip $MESA_VERSION",
  "description": "Mesa's open-source Vulkan driver for Adreno, unmodified (MIT)",
  "author": "The Mesa project",
  "packageVersion": "1",
  "vendor": "Mesa",
  "driverVersion": "$MESA_VERSION",
  "minApi": 33,
  "libraryName": "libvulkan_freedreno.so"
}
JSON
rm -f assets/driver/Turnip.zip
python3 - <<'PY'
import zipfile
with zipfile.ZipFile("assets/driver/Turnip.zip", "w", zipfile.ZIP_DEFLATED, compresslevel=9) as out:
    for name in ("meta.json", "LICENSE", "libvulkan_freedreno.so"):
        out.writestr(zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0)), open("pack/" + name, "rb").read(), zipfile.ZIP_DEFLATED, 9)
PY
say "$OUT/assets/driver/Turnip.zip ($(du -h assets/driver/Turnip.zip | cut -f1))"
