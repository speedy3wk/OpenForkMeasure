#!/usr/bin/env bash
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
mode="${1:-}"
build="${2:-}"
output="${3:-}"

usage() {
    cat <<'EOF'
Usage: scripts/package-linux.sh <appdir|appimage> <build-dir> <output>

appdir   Build a deployable AppDir tree, shared by AppImage and Flatpak.
appimage Build an AppImage bundle from the same prepared tree.
EOF
}

fail() {
    printf 'Error: %s\n' "$*" >&2
    exit 1
}

[[ "$mode" == appdir || "$mode" == appimage ]] || { usage >&2; exit 2; }
[[ -n "$build" && -n "$output" ]] || { usage >&2; exit 2; }
[[ -f "$build/OpenForkMeasure" ]] || fail "Linux application not found at $build/OpenForkMeasure. Build it first."
command -v cmake >/dev/null 2>&1 || fail "CMake was not found."
command -v curl >/dev/null 2>&1 || fail "curl was not found."

case "$(uname -m)" in
    x86_64) linuxdeploy_arch=x86_64 ;;
    aarch64|arm64) linuxdeploy_arch=aarch64 ;;
    *) fail "Unsupported Linux architecture: $(uname -m)" ;;
esac

tools="${OFM_LINUXDEPLOY_ROOT:-${OFM_LINUX_ROOT:-$HOME/ofm-linux}/tools}"
linuxdeploy="$tools/linuxdeploy-$linuxdeploy_arch.AppImage"
plugin="$tools/linuxdeploy-plugin-qt-$linuxdeploy_arch.AppImage"
base=https://github.com/linuxdeploy

mkdir -p "$tools"
if [[ ! -x "$linuxdeploy" ]]; then
    curl -fL --retry 3 \
        -o "$linuxdeploy" \
        "$base/linuxdeploy/releases/download/continuous/linuxdeploy-$linuxdeploy_arch.AppImage"
    chmod +x "$linuxdeploy"
fi
if [[ ! -x "$plugin" ]]; then
    curl -fL --retry 3 \
        -o "$plugin" \
        "$base/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-$linuxdeploy_arch.AppImage"
    chmod +x "$plugin"
fi

appdir="$output"
if [[ "$mode" == appimage ]]; then
    appdir="$(dirname "$output")/AppDir"
fi
rm -rf "$appdir"
mkdir -p "$appdir/usr"

cmake --install "$build" --prefix "$appdir/usr"

qt_prefix="${OFM_QT_PREFIX:-}"
if [[ -z "$qt_prefix" ]]; then
    linux_root="${OFM_LINUX_ROOT:-$HOME/ofm-linux}"
    version_root="$(find "$linux_root/Qt" -mindepth 1 -maxdepth 1 -type d -print 2>/dev/null |
        sort -V | tail -n 1)"
    case "$(uname -m)" in
        x86_64) qt_prefix="$version_root/gcc_64" ;;
        aarch64|arm64) qt_prefix="$version_root/gcc_arm64" ;;
    esac
fi
[[ -x "$qt_prefix/bin/qmake" ]] || fail "Qt qmake was not found. Set OFM_QT_PREFIX."

openssl_prefix="${OPENSSL_ROOT_DIR:-${OFM_LINUX_ROOT:-$HOME/ofm-linux}/openssl}"
ssl="$openssl_prefix/lib/libssl.so.3"
crypto="$openssl_prefix/lib/libcrypto.so.3"
[[ -f "$ssl" && -f "$crypto" ]] ||
    fail "OpenSSL 3 runtime libraries were not found under $openssl_prefix/lib."

mkdir -p "$appdir/usr/lib" "$appdir/usr/plugins" "$appdir/usr/qml"
cp -a "$qt_prefix/lib"/libQt6*.so* "$appdir/usr/lib/"
cp -a "$qt_prefix/lib"/libicu*.so* "$appdir/usr/lib/"
for plugin_dir in imageformats platforms styles tls; do
    if [[ -d "$qt_prefix/plugins/$plugin_dir" ]]; then
        cp -a "$qt_prefix/plugins/$plugin_dir" "$appdir/usr/plugins/"
    fi
done
mkdir -p "$appdir/usr/plugins/sqldrivers"
cp -a "$qt_prefix/plugins/sqldrivers/libqsqlite.so" "$appdir/usr/plugins/sqldrivers/"
cp -a "$qt_prefix/qml"/. "$appdir/usr/qml/"
cp -a "$ssl" "$crypto" "$appdir/usr/lib/"

extra=()
if [[ "$mode" == appimage ]]; then
    extra=(--output appimage)
    export OUTPUT="$output"
fi

APPIMAGE_EXTRACT_AND_RUN=1 \
QML_SOURCES_PATHS="$repo/qml" \
QMAKE="$qt_prefix/bin/qmake" \
    "$linuxdeploy" \
    --appdir "$appdir" \
    --plugin qt \
    --desktop-file "$appdir/usr/share/applications/OpenForkMeasure.desktop" \
    --icon-file "$appdir/usr/share/pixmaps/OpenForkMeasure.png" \
    --library "$ssl" \
    --library "$crypto" \
    "${extra[@]}"

if [[ "$mode" == appimage && ! -f "$output" ]]; then
    generated="$(find "$repo" "$(dirname "$output")" -maxdepth 1 -type f \
        -name 'OpenForkMeasure-*.AppImage' -print0 2>/dev/null |
        xargs -0 -r stat --printf='%Y %n\n' |
        sort -nr |
        head -n 1 |
        cut -d' ' -f2-)"
    [[ -n "$generated" ]] || fail "linuxdeploy did not create an AppImage."
    mv "$generated" "$output"
fi

printf 'Linux %s ready: %s\n' "$mode" "$output"
