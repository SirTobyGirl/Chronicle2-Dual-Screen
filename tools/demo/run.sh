#!/usr/bin/env bash
# The install demo on a PC: see DemoPreview.java. Needs a JDK.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
javac -d "$out" "$here"/DemoPreview.java "$here"/../../port/android/app/src/main/java/org/themoonpeople/chronicletwo/demo/{DemoRoom,DemoLines,DemoOthers,DemoPose,DemoWords}.java
java -Djava.awt.headless=true -cp "$out" DemoPreview "$@"
