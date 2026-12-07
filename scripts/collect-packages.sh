#!/usr/bin/env bash
# Collects the packages written by ./build.sh deploy|ios|android and
# build.bat deploy (<build-dir>/deploy/OpenForkMeasure-*) into packages/ and
# writes MANIFEST.txt. It only collects; build the packages first.
#
# Usage: scripts/collect-packages.sh [package files from other hosts...]
#
# Searched build directories (override via environment):
#   OFM_IOS_BUILD      (default: build-ios)
#   OFM_ANDROID_BUILD  (default: build-android)
#   build-macos-deploy, build-linux-deploy, build-windows-<arch>-deploy
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
out="$repo/packages"
commit="$(git -C "$repo" describe --always --dirty)"
mkdir -p "$out"

build_dirs=(
    "$repo/build-macos-deploy"
    "$repo/build-linux-deploy"
    "$repo/build-windows-x64-deploy"
    "$repo/build-windows-arm64-deploy"
    "${OFM_IOS_BUILD:-$repo/build-ios}"
    "${OFM_ANDROID_BUILD:-$repo/build-android}"
)

files=()
for build in "${build_dirs[@]}"; do
    for file in "$build"/deploy/OpenForkMeasure-*; do
        [[ -f "$file" ]] && files+=("$file")
    done
done
for file in "$@"; do
    [[ -f "$file" ]] || { printf 'Error: package not found: %s\n' "$file" >&2; exit 1; }
    files+=("$file")
done
((${#files[@]})) || { printf 'Error: no packages found. Run ./build.sh deploy|ios|android or build.bat deploy first.\n' >&2; exit 1; }

{
    echo "OpenForkMeasure packages"
    echo "Collected $(date '+%Y-%m-%d %H:%M') from source $commit"
    echo
    for file in "${files[@]}"; do
        name="${file##*/}"
        cp "$file" "$out/$name"
        printf '%s  built %s  sha256 %s\n' "$name" "$(date -r "$file" '+%Y-%m-%d %H:%M')" \
            "$(shasum -a 256 "$out/$name" | cut -d' ' -f1)"
    done
} > "$out/MANIFEST.txt"

cat "$out/MANIFEST.txt"
