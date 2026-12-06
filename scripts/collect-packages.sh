#!/usr/bin/env bash
# Collects the newest distributable package of every platform build into packages/.
# The script only collects; build the packages first (see docs/DEVELOPMENT.md).
#
# Build locations (override via environment):
#   OFM_MACOS_BUILD     build dir with the OpenForkMeasureDeploy output (default: build-macos-deploy)
#   OFM_IOS_BUILD       Xcode build dir                 (default: ~/ofm-cross/build-ios)
#   OFM_ANDROID_BUILD   Android build dir               (default: ~/ofm-cross/build-android)
#   OFM_LINUX_BUILD     local Linux build dir           (used when running on Linux)
#   OFM_LIMA_INSTANCE   Lima VM holding the Linux build (default: ofm-linux)
#   OFM_LIMA_BUILD      Linux build dir inside the VM   (default: ~/build)
#   OFM_FLATPAK_BUNDLE  finished native Linux Flatpak bundle (optional)
#   OFM_WINDOWS_PACKAGE path to a finished Windows zip  (optional)
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
out="$repo/packages"
version="$(sed -n 's/^project(OpenForkMeasure VERSION \([0-9.]*\).*/\1/p' "$repo/CMakeLists.txt")"
commit="$(git -C "$repo" describe --always --dirty)"
stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT
mkdir -p "$out"

collected=()
missing=()

publish() { # <platform> <file>
    local platform="$1" file="$2" ext name
    [[ "$file" == *.tar.gz ]] && ext=".tar.gz" || ext=".${file##*.}"
    name="OpenForkMeasure-$version-$platform$ext"
    rm -f "$out/OpenForkMeasure-"*"-$platform".*
    cp "$file" "$out/$name"
    collected+=("$name|$(date -r "$file" '+%Y-%m-%d %H:%M')")
}

macos="${OFM_MACOS_BUILD:-$repo/build-macos-deploy}/deploy/OpenForkMeasure-macOS.zip"
if [[ -f "$macos" ]]; then
    publish "macos-$(uname -m)" "$macos"
else
    missing+=("macOS: $macos (build target OpenForkMeasureDeploy)")
fi

ios_app="${OFM_IOS_BUILD:-$HOME/ofm-cross/build-ios}/Release-iphoneos/OpenForkMeasure.app"
if [[ -d "$ios_app" ]]; then
    mkdir -p "$stage/ios/Payload"
    cp -R "$ios_app" "$stage/ios/Payload/"
    (cd "$stage/ios" && zip -qry OpenForkMeasure.ipa Payload)
    touch -r "$ios_app" "$stage/ios/OpenForkMeasure.ipa"
    publish ios-unsigned "$stage/ios/OpenForkMeasure.ipa"
else
    missing+=("iOS: $ios_app")
fi

android_dir="${OFM_ANDROID_BUILD:-$HOME/ofm-cross/build-android}/android-build/build/outputs/apk/release"
android_apk="$(find "$android_dir" -maxdepth 1 -type f -name '*.apk' \
    -printf '%T@ %p\n' 2>/dev/null | sort -nr | head -1 | cut -d' ' -f2-)"
if [[ -z "$android_apk" ]]; then
    missing+=("Android: $android_dir/*.apk (build target apk)")
elif [[ "$android_apk" == *unsigned* ]]; then
    publish android-arm64-unsigned "$android_apk"
else
    publish android-arm64 "$android_apk"
fi

linux_archive="$stage/OpenForkMeasure-linux.tar.gz"
lima_vm="${OFM_LIMA_INSTANCE:-ofm-linux}"
if [[ "$(uname -s)" == Linux && -n "${OFM_LINUX_BUILD:-}" ]]; then
    DESTDIR="$stage/linux" cmake --install "$OFM_LINUX_BUILD" --prefix /usr >/dev/null
    tar -C "$stage/linux" -czf "$linux_archive" .
    publish "linux-$(uname -m)" "$linux_archive"
elif command -v limactl >/dev/null &&
    grep -qx "$lima_vm" <<< "$(limactl list -q 2>/dev/null)"; then
    vm_build="${OFM_LIMA_BUILD:-~/build}"
    if limactl shell "$lima_vm" -- bash -lc "test -x $vm_build/OpenForkMeasure && rm -rf /tmp/ofm-pkg \
        && DESTDIR=/tmp/ofm-pkg cmake --install $vm_build --prefix /usr >/dev/null \
        && tar -C /tmp/ofm-pkg -czf /tmp/ofm-linux.tar.gz . \
        && touch -r $vm_build/OpenForkMeasure /tmp/ofm-linux.tar.gz"; then
        limactl copy "$lima_vm:/tmp/ofm-linux.tar.gz" "$linux_archive"
        publish "linux-$(limactl shell "$lima_vm" -- uname -m)" "$linux_archive"
    else
        missing+=("Linux: $lima_vm:$vm_build/OpenForkMeasure")
    fi
else
    missing+=("Linux: set OFM_LINUX_BUILD or OFM_LIMA_INSTANCE")
fi

if [[ -n "${OFM_FLATPAK_BUNDLE:-}" && -f "$OFM_FLATPAK_BUNDLE" ]]; then
    publish "linux-$(uname -m)-flatpak" "$OFM_FLATPAK_BUNDLE"
elif [[ "$(uname -s)" == Linux ]]; then
    flatpak_bundle="$(find "$repo/build-flatpak" -maxdepth 1 -type f -name '*.flatpak' -print -quit 2>/dev/null || true)"
    if [[ -n "$flatpak_bundle" ]]; then
        publish "linux-$(uname -m)-flatpak" "$flatpak_bundle"
    else
        missing+=("Linux Flatpak: build with ./build.sh linux-deploy")
    fi
fi

if [[ -n "${OFM_WINDOWS_PACKAGE:-}" && -f "$OFM_WINDOWS_PACKAGE" ]]; then
    publish windows-x64 "$OFM_WINDOWS_PACKAGE"
else
    missing+=("Windows: set OFM_WINDOWS_PACKAGE")
fi

{
    echo "OpenForkMeasure $version packages"
    echo "Collected $(date '+%Y-%m-%d %H:%M') from source $commit"
    echo
    for entry in ${collected[@]+"${collected[@]}"}; do
        file="${entry%%|*}"
        printf '%s  built %s  sha256 %s\n' "$file" "${entry##*|}" "$(shasum -a 256 "$out/$file" | cut -d' ' -f1)"
    done
} > "$out/MANIFEST.txt"

cat "$out/MANIFEST.txt"
if ((${#missing[@]})); then
    echo
    echo "Not collected:"
    printf '  %s\n' "${missing[@]}"
fi
