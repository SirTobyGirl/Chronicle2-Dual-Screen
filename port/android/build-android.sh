#!/usr/bin/env bash
# Build the ChronicleTwo Android APK on Linux (the counterpart of fetch-deps.ps1 + gradlew.bat).
#
#   ./build-android.sh [debug|profile] [--setup-only] [--install]
#
# It applies patches/kazarov-dual-screen.patch to the Kazarov submodule first (once). Everything it needs is downloaded
# into port/android/.toolchain (JDK 17, Android SDK platform 35,
# build-tools 35.0.0, NDK 27.0.12077973, CMake 3.31.6, Gradle 8.13, SDL 3.4.16, glslang 16.6.0) and
# nothing outside that folder is touched. Downloads are checked against pinned SHA-256 sums where the
# upstream publishes one. The APK is written to app/build/outputs/apk/<variant>/ and copied to
# ./dist/chronicle-<variant>.apk. No disc image is needed to build.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TC="${CHRONICLE_TOOLCHAIN:-$HERE/.toolchain}"  # e.g. CHRONICLE_TOOLCHAIN=$HOME/android-toolchain to reuse an existing one
VARIANT=debug
SETUP_ONLY=0
INSTALL=0
for arg in "$@"; do
    case "$arg" in
        debug|profile) VARIANT="$arg" ;;
        --setup-only) SETUP_ONLY=1 ;;
        --install) INSTALL=1 ;;
        -h|--help) sed -n 2,11p "${BASH_SOURCE[0]}"; exit 0 ;;
        *) echo "unknown argument: $arg" >&2; exit 2 ;;
    esac
done

NDK_VERSION=27.0.12077973
CMAKE_VERSION=3.31.6
GRADLE_VERSION=8.13
GRADLE_SHA256=20f1b1176237254a6fc204d8434196fa11a4cfb387567519c61556e8710aed78
SDL_VERSION=3.4.16
SDL_SHA256=e1da8d9298471ea4ab8c6d48a804c0ac5415f35f30fcf7eba61aa7357e165765
GLSLANG_VERSION=16.6.0
ADRENOTOOLS_COMMIT=8fae8ce254dfc1344527e05301e43f37dea2df80 # bylaws/libadrenotools (BSD-2); its linkernsbypass submodule is pinned by it
GLSLANG_SHA256=a3fc4f083b1793eb53e55fa3577ac9649ffbe0340715e30d116290fb5382393f

mkdir -p "$TC/downloads" "$HERE/app/libs" "$HERE/dist"

say() { printf '\n== %s\n' "$*"; }

fetch() { # url dest [sha256]
    local url="$1" dest="$2" sha="${3:-}"
    if [ ! -f "$dest" ]; then
        curl -fL --retry 3 -o "$dest.part" "$url"
        mv "$dest.part" "$dest"
    fi
    if [ -n "$sha" ]; then
        echo "$sha  $dest" | sha256sum -c - >/dev/null || { echo "SHA-256 mismatch: $dest" >&2; rm -f "$dest"; exit 1; }
    fi
}

# --- JDK 17 (the system JDK is usually newer than the Android Gradle plugin accepts) ---
if [ ! -x "$TC/jdk17/bin/java" ]; then
    say "JDK 17"
    fetch "https://api.adoptium.net/v3/binary/latest/17/ga/linux/x64/jdk/hotspot/normal/eclipse" "$TC/downloads/jdk17.tar.gz"
    rm -rf "$TC/jdk17" "$TC/jdk17.tmp"; mkdir "$TC/jdk17.tmp"
    tar -xzf "$TC/downloads/jdk17.tar.gz" -C "$TC/jdk17.tmp" --strip-components=1
    mv "$TC/jdk17.tmp" "$TC/jdk17"
fi
export JAVA_HOME="$TC/jdk17"
export PATH="$JAVA_HOME/bin:$PATH"

# --- Android command-line tools, then the SDK packages ---
export ANDROID_HOME="$TC/android-sdk"
export ANDROID_SDK_ROOT="$ANDROID_HOME"
SDKMANAGER="$ANDROID_HOME/cmdline-tools/latest/bin/sdkmanager"
if [ ! -x "$SDKMANAGER" ]; then
    say "Android command-line tools"
    rev="$(curl -fsSL https://dl.google.com/android/repository/repository2-3.xml \
        | grep -o 'commandlinetools-linux-[0-9]*_latest.zip' | sort -t- -k3 -n -u | tail -1)"
    fetch "https://dl.google.com/android/repository/$rev" "$TC/downloads/$rev"
    rm -rf "$ANDROID_HOME/cmdline-tools"; mkdir -p "$ANDROID_HOME/cmdline-tools"
    unzip -q "$TC/downloads/$rev" -d "$ANDROID_HOME/cmdline-tools"
    mv "$ANDROID_HOME/cmdline-tools/cmdline-tools" "$ANDROID_HOME/cmdline-tools/latest"
fi
if [ ! -d "$ANDROID_HOME/ndk/$NDK_VERSION" ] || [ ! -d "$ANDROID_HOME/platforms/android-35" ] \
    || [ ! -d "$ANDROID_HOME/cmake/$CMAKE_VERSION" ] || [ ! -d "$ANDROID_HOME/build-tools/35.0.0" ]; then
    say "Android SDK packages (licences are accepted for the packages named below)"
    yes | "$SDKMANAGER" --licenses >/dev/null 2>&1 || true
    "$SDKMANAGER" "platform-tools" "platforms;android-35" "build-tools;35.0.0" \
        "ndk;$NDK_VERSION" "cmake;$CMAKE_VERSION"
fi

# --- SDL3 (the AAR) and glslang (the host shader compiler) ---
if [ ! -f "$HERE/app/libs/SDL3-$SDL_VERSION.aar" ]; then
    say "SDL $SDL_VERSION"
    zip="$TC/downloads/SDL3-devel-$SDL_VERSION-android.zip"
    fetch "https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VERSION/SDL3-devel-$SDL_VERSION-android.zip" "$zip" "$SDL_SHA256"
    unzip -q -o -j "$zip" "SDL3-$SDL_VERSION.aar" -d "$HERE/app/libs"
fi
GLSLANG="$TC/glslang/bin/glslang"
if [ ! -x "$GLSLANG" ]; then
    say "glslang $GLSLANG_VERSION"
    zip="$TC/downloads/glslang-$GLSLANG_VERSION-linux-x86_64-release.zip"
    fetch "https://github.com/KhronosGroup/glslang/releases/download/$GLSLANG_VERSION/glslang-$GLSLANG_VERSION-linux-x86_64-release.zip" "$zip" "$GLSLANG_SHA256"
    rm -rf "$TC/glslang"; mkdir -p "$TC/glslang"
    unzip -q "$zip" -d "$TC/glslang"
    chmod +x "$GLSLANG"
fi

# --- libadrenotools (loads the GPU driver the user picks in the settings) ---
ADRENOTOOLS="$TC/libadrenotools-${ADRENOTOOLS_COMMIT:0:12}"
if [ ! -f "$ADRENOTOOLS/lib/linkernsbypass/CMakeLists.txt" ]; then
    say "libadrenotools ${ADRENOTOOLS_COMMIT:0:12}"
    rm -rf "$ADRENOTOOLS"
    git clone -q https://github.com/bylaws/libadrenotools "$ADRENOTOOLS"
    git -C "$ADRENOTOOLS" checkout -q "$ADRENOTOOLS_COMMIT"
    git -C "$ADRENOTOOLS" submodule update -q --init --recursive
fi

# --- Gradle (the checked-in wrapper only has a Windows launcher) ---
GRADLE="$TC/gradle-$GRADLE_VERSION/bin/gradle"
if [ ! -x "$GRADLE" ]; then
    say "Gradle $GRADLE_VERSION"
    zip="$TC/downloads/gradle-$GRADLE_VERSION-bin.zip"
    fetch "https://services.gradle.org/distributions/gradle-$GRADLE_VERSION-bin.zip" "$zip" "$GRADLE_SHA256"
    unzip -q "$zip" -d "$TC"
fi

# Changes to TheMoonPeople's Kazarov are patches in patches/, applied to the submodule once and never committed inside it
# (CLAUDE.md constraint 3): kazarov-android.patch (the Android build) and, from Phase 1, kazarov-dual-screen.patch.
ROOT="$(cd "$HERE/../.." && pwd)"
for KZ_PATCH in "$ROOT"/patches/kazarov-*.patch; do
    [ -f "$KZ_PATCH" ] || continue
    if git -C "$ROOT/tools/kazarov" apply --reverse --check "$KZ_PATCH" >/dev/null 2>&1; then
        : # already applied
    elif git -C "$ROOT/tools/kazarov" apply --check "$KZ_PATCH" >/dev/null 2>&1; then
        say "applying $(basename "$KZ_PATCH") to tools/kazarov"
        git -C "$ROOT/tools/kazarov" apply "$KZ_PATCH"
    else
        echo "tools/kazarov does not take $KZ_PATCH: is the submodule at the commit this branch records?" >&2
        echo "(git submodule update --init tools/kazarov puts it there)" >&2
        exit 1
    fi
done

# The disc image never enters the build, but a stale local.properties would point elsewhere.
printf 'sdk.dir=%s\n' "$ANDROID_HOME" > "$HERE/local.properties"

[ "$SETUP_ONLY" = 1 ] && { say "toolchain ready in $TC"; exit 0; }

# The graphics driver the app offers (ChronicleTwoDriver.java), if build-turnip.sh has made it; without it the app does not ask.
DRIVER=()
if [ -f "$TC/turnip/assets/driver/Turnip.zip" ]; then
    DRIVER=("-PdriverAssets=$TC/turnip/assets")
else
    say "no Turnip driver to carry: ./build-turnip.sh makes it"
fi

say "Gradle assemble${VARIANT^}"
cd "$HERE"
export GRADLE_USER_HOME="$TC/gradle-home"
"$GRADLE" --no-daemon "-PglslangPath=$GLSLANG" "-PadrenotoolsDir=$ADRENOTOOLS" ${DRIVER[@]+"${DRIVER[@]}"} "assemble${VARIANT^}"

apk="$(ls app/build/outputs/apk/"$VARIANT"/*.apk | head -1)"
cp "$apk" "dist/chronicletwo-$VARIANT.apk"
say "built dist/chronicletwo-$VARIANT.apk ($(du -h "dist/chronicletwo-$VARIANT.apk" | cut -f1))"

if [ "$INSTALL" = 1 ]; then
    say "adb install"
    "$ANDROID_HOME/platform-tools/adb" install -r "dist/chronicletwo-$VARIANT.apk"
fi
