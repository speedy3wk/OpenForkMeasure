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
command -v python3 >/dev/null 2>&1 || fail "Python 3 was not found."

case "$(uname -m)" in
    x86_64) linuxdeploy_arch=x86_64 ;;
    aarch64|arm64) linuxdeploy_arch=aarch64 ;;
    *) fail "Unsupported Linux architecture: $(uname -m)" ;;
esac

tools="${OFM_LINUXDEPLOY_ROOT:-${OFM_LINUX_ROOT:-$HOME/ofm-linux}/tools}"
linuxdeploy="$tools/linuxdeploy-$linuxdeploy_arch.AppImage"
base=https://github.com/linuxdeploy

mkdir -p "$tools"
if [[ ! -x "$linuxdeploy" ]]; then
    curl -fL --retry 3 \
        -o "$linuxdeploy" \
        "$base/linuxdeploy/releases/download/continuous/linuxdeploy-$linuxdeploy_arch.AppImage"
    chmod +x "$linuxdeploy"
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
qt_libexecs="$("$qt_prefix/bin/qmake" -query QT_INSTALL_LIBEXECS)"
qmlimportscanner="$qt_libexecs/qmlimportscanner"
[[ -x "$qmlimportscanner" ]] ||
    fail "Qt qmlimportscanner was not found at $qmlimportscanner."

openssl_prefix="${OPENSSL_ROOT_DIR:-${OFM_LINUX_ROOT:-$HOME/ofm-linux}/openssl}"
ssl="$openssl_prefix/lib/libssl.so.3"
crypto="$openssl_prefix/lib/libcrypto.so.3"
[[ -f "$ssl" && -f "$crypto" ]] ||
    fail "OpenSSL 3 runtime libraries were not found under $openssl_prefix/lib."

mkdir -p "$appdir/usr/lib" "$appdir/usr/plugins" "$appdir/usr/qml" "$appdir/usr/bin"
cp -a "$qt_prefix/lib"/libicu*.so* "$appdir/usr/lib/"
for plugin_dir in imageformats platforms styles tls; do
    if [[ -d "$qt_prefix/plugins/$plugin_dir" ]]; then
        cp -a "$qt_prefix/plugins/$plugin_dir" "$appdir/usr/plugins/"
    fi
done
mkdir -p "$appdir/usr/plugins/sqldrivers"
cp -a "$qt_prefix/plugins/sqldrivers/libqsqlite.so" "$appdir/usr/plugins/sqldrivers/"
qml_imports="$appdir/.qml-imports.json"
"$qmlimportscanner" \
    -rootPath "$repo/qml" \
    -importPath "$qt_prefix/qml" \
    -importPath "$appdir/usr/qml" > "$qml_imports"
python3 - "$qml_imports" "$qt_prefix/qml" "$appdir/usr/qml" <<'PY'
import json
import os
import shutil
import sys

imports_path, qt_qml_root, app_qml_root = sys.argv[1:]
qt_qml_root = os.path.realpath(qt_qml_root)

with open(imports_path, encoding="utf-8") as imports_file:
    imports = json.load(imports_file)

modules = {
    os.path.realpath(module["path"])
    for module in imports
    if module.get("path") and os.path.isdir(module["path"])
    and os.path.commonpath((qt_qml_root, os.path.realpath(module["path"]))) == qt_qml_root
}

if not modules:
    raise SystemExit("qmlimportscanner found no QML modules in the selected Qt kit.")

def ignore_unimported_modules(directory, entries):
    ignored = []
    for entry in entries:
        candidate = os.path.join(directory, entry)
        if os.path.isdir(candidate) and os.path.isfile(os.path.join(candidate, "qmldir")):
            if os.path.realpath(candidate) not in modules:
                ignored.append(entry)
    return ignored

for source in sorted(modules, key=lambda path: (path.count(os.sep), path)):
    relative = os.path.relpath(source, qt_qml_root)
    destination = os.path.join(app_qml_root, relative)
    if source != os.path.realpath(destination):
        shutil.copytree(
            source,
            destination,
            dirs_exist_ok=True,
            ignore=ignore_unimported_modules,
            symlinks=True,
        )
PY
rm -f "$qml_imports"
cat > "$appdir/usr/bin/qt.conf" <<'EOF'
[Paths]
Prefix=..
Libraries=lib
Plugins=plugins
QmlImports=qml
EOF
for library in "$ssl" "$crypto"; do
    library_name="${library##*/}"
    cp -L --remove-destination "$library" "$appdir/usr/lib/$library_name"
done

extra=()
if [[ "$mode" == appimage ]]; then
    extra=(--output appimage)
    export LDAI_OUTPUT="$output"
    mv "$appdir/usr/share/metainfo/io.github.speedy3wk.OpenForkMeasure.metainfo.xml" \
        "$appdir/usr/share/metainfo/io.github.speedy3wk.OpenForkMeasure.appdata.xml"
fi

LD_LIBRARY_PATH="$openssl_prefix/lib:$qt_prefix/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
APPIMAGE_EXTRACT_AND_RUN=1 \
    "$linuxdeploy" \
    --appdir "$appdir" \
    --desktop-file "$appdir/usr/share/applications/io.github.speedy3wk.OpenForkMeasure.desktop" \
    --icon-file "$appdir/usr/share/icons/hicolor/512x512/apps/io.github.speedy3wk.OpenForkMeasure.png" \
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

# linuxdeploy strips and patches the bundled libraries, so compare the
# OpenSSL version text instead of the bytes.
openssl_version() {
    local version
    version="$(grep -aoE -m 1 'OpenSSL [0-9]+\.[0-9]+\.[0-9]+[^ ]* +[0-9]+ [A-Z][a-z]+ [0-9]{4}' "$1" || true)"
    printf '%s\n' "${version%%$'\n'*}"
}
expected_openssl="$(openssl_version "$crypto")"
if [[ ! -f "$appdir/usr/lib/libssl.so.3" || ! -f "$appdir/usr/lib/libcrypto.so.3" ||
    -z "$expected_openssl" ||
    "$(openssl_version "$appdir/usr/lib/libcrypto.so.3")" != "$expected_openssl" ]]; then
    [[ "$mode" != appimage ]] || rm -f "$output"
    fail "Packaged OpenSSL differs from the selected build ${expected_openssl:-(version unknown)}."
fi

printf 'Linux %s ready: %s\n' "$mode" "$output"
