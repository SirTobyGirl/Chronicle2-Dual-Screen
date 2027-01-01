#!/usr/bin/env bash
# Publish the Thor APK as a GitHub release of this fork, for the in-app updater (ChronicleTwoUpdater.java).
#
#   ./release-apk.sh [notes.txt]  build the profile APK at HEAD and release it as thor-build-<commit count>
#
# notes.txt, if given, is the player-facing "What's new:" list (one "- " line per change) that the app's update prompt
# shows (ChronicleTwoUpdater.whatsNew). Without it the prompt lists the commit subjects, minus docs and test ones.
#
# The tag's number is the APK's versionCode (app/build.gradle counts the commits), which is what the updater
# compares. HEAD must be committed and pushed so the release points at a commit on GitHub. Build on the machine
# whose debug key signed the APKs already installed: Android refuses an update signed with another key.
set -euo pipefail
NOTES="${1:+$(realpath "$1")}" # before the cd below
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
cd "$ROOT"

if ! git diff --quiet -- . ':!tools/kazarov' || ! git diff --cached --quiet; then
    echo "commit your changes first: the release must match a commit" >&2
    exit 1
fi
git fetch --quiet origin
branch="$(git rev-parse --abbrev-ref HEAD)"
if [ "$(git rev-parse HEAD)" != "$(git rev-parse "origin/$branch" 2>/dev/null || true)" ]; then
    echo "push $branch first: the release tag must point at a commit GitHub has" >&2
    exit 1
fi

# Always this fork: with an upstream remote, gh would otherwise pick TheMoonPeople/ChronicleTwo.
REPO="$(git remote get-url origin | sed -E 's#(git@github.com:|https://github.com/)##; s#\.git$##')"
build="$(git rev-list --count HEAD)"
tag="thor-build-$build"
if gh release view -R "$REPO" "$tag" >/dev/null 2>&1; then
    echo "$tag is already released" >&2
    exit 1
fi

# Players' reports would go nowhere (ChronicleTwoCrashReport.java).
case "${CHRONICLE_CRASH_URL:-}" in
    http://*)
        echo "CHRONICLE_CRASH_URL is a test address: unset it, or give the collector's https:// one" >&2
        exit 1
        ;;
esac

case "${CHRONICLE_HUB_URL:-}" in
    ws://*)
        echo "CHRONICLE_HUB_URL is a test address: unset it, or give the hub's wss:// one" >&2
        exit 1
        ;;
esac

if [ ! -f "${CHRONICLE_TOOLCHAIN:-$HERE/.toolchain}/turnip/assets/driver/Turnip.zip" ]; then
    echo "no graphics driver to carry: run ./build-turnip.sh first" >&2
    exit 1
fi

# Repeated builds update the APK in place and leave empty space in it: 12 MB once. A release is packed anew.
rm -rf "$HERE/app/build/outputs/apk/profile" "$HERE/app/build/intermediates/incremental/packageProfile"
"$HERE/build-android.sh" profile
apk="$HERE/dist/chronicletwo-thor-$build.apk"
cp "$HERE/dist/chronicletwo-profile.apk" "$apk"

previous="$(gh release list -R "$REPO" --limit 1 --json tagName --jq '.[0].tagName' 2>/dev/null || true)"
notes="$(mktemp)"
{
    echo "Thor dual-screen build $build ($(git rev-parse --short HEAD))."
    echo
    echo "Install the APK, or update from the prompt the app shows at start."
    echo "No game data is inside: the app converts your own Dark Chronicle (PAL) or Dark Cloud 2 (US) disc image on the device."
    if [ -n "$NOTES" ]; then
        echo
        echo "What's new:"
        cat "$NOTES"
    fi
    # Without notes of our own only: commit subjects are for developers (the user, 2027-01-01).
    if [ -z "$NOTES" ] && [ -n "$previous" ] && git rev-parse -q --verify "refs/tags/$previous" >/dev/null; then
        echo
        echo "Changes since $previous:"
        git log --format='- %s' "$previous..HEAD"
    fi
} > "$notes"

# The tag goes up with git: creating it through the API wants the token's "workflow" scope (the tree has workflows).
git tag -f "$tag" HEAD
git push origin "refs/tags/$tag"
gh release create -R "$REPO" "$tag" "$apk" --verify-tag --title "Thor build $build" --notes-file "$notes"
rm -f "$notes"
echo "released $tag"
