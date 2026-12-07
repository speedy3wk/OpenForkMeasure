#!/usr/bin/env bash
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build="${OFM_LINUX_BUILD:-$repo/build-linux-deploy}"
work="${OFM_FLATPAK_BUILD:-$build/flatpak}"
deploy="$build/deploy"
version="${OFM_PACKAGE_VERSION:-$(sed -n 's/^project(OpenForkMeasure VERSION \([0-9.]*\).*/\1/p' "$repo/CMakeLists.txt")}"
app_id=io.github.speedy3wk.OpenForkMeasure
runtime_version="${OFM_FLATPAK_RUNTIME_VERSION:-25.08}"

fail() {
    printf 'Error: %s\n' "$*" >&2
    exit 1
}

[[ "$(uname -s)" == Linux ]] || fail "Flatpak deployment requires Linux."
for command in cmake flatpak flatpak-builder; do
    command -v "$command" >/dev/null 2>&1 ||
        fail "$command was not found. Run scripts/setup-linux.sh first."
done
flatpak --default-arch >/dev/null 2>&1 ||
    fail "The Flatpak installation is not usable."

rm -rf "$work"
mkdir -p "$work"
appdir="$work/appdir"
"$repo/scripts/package-linux.sh" appdir "$build" "$appdir"

desktop="$appdir/usr/share/applications/OpenForkMeasure.desktop"
target_desktop="$appdir/usr/share/applications/$app_id.desktop"
[[ -f "$desktop" ]] || fail "The prepared AppDir has no desktop entry."
mv "$desktop" "$target_desktop"

manifest="$work/$app_id.yml"
cat > "$manifest" <<EOF
app-id: $app_id
runtime: org.freedesktop.Platform
runtime-version: '$runtime_version'
sdk: org.freedesktop.Sdk
command: OpenForkMeasure
finish-args:
  - --share=network
  - --share=ipc
  - --socket=wayland
  - --socket=fallback-x11
  - --socket=pulseaudio
  - --device=all
  - --filesystem=xdg-documents
  - --filesystem=xdg-music
  - --filesystem=xdg-pictures
modules:
  - name: openforkmeasure
    buildsystem: simple
    sources:
      - type: dir
        path: appdir
    build-commands:
      - cp -a usr/. /app/
EOF

repo_dir="$work/repository"
state_dir="$work/state"
flatpak-builder \
    --user \
    --force-clean \
    --disable-rofiles-fuse \
    --install-deps-from=flathub \
    --repo="$repo_dir" \
    "$state_dir" \
    "$manifest"

architecture="$(flatpak --default-arch)"
mkdir -p "$deploy"
rm -f "$deploy"/OpenForkMeasure-*.flatpak
output="$deploy/OpenForkMeasure-$version-linux-$architecture.flatpak"
flatpak build-bundle \
    --arch="$architecture" \
    "$repo_dir" \
    "$output" \
    "$app_id" \
    master

printf 'Flatpak bundle ready: %s\n' "$output"
