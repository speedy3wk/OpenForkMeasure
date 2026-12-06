#!/usr/bin/env bash
# Bootstrap a native Ubuntu build environment without modifying the project.
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
root="${OFM_LINUX_ROOT:-$HOME/ofm-linux}"
qt_version="${OFM_QT_VERSION:-6.12.0}"
aqt_source="${OFM_AQT_SOURCE:-git+https://github.com/miurahr/aqtinstall.git@5a49f2b391ae8ee1d3c0dd87f8b33c1d49a4deb7}"
openssl_version=3.5.9
dry_run=false
doctor=false
force=false
skip_apt=false

usage() {
    cat <<'EOF'
Usage: scripts/setup-linux.sh [options]

Prepares a native Ubuntu build environment with Qt 6.12 and OpenSSL 3.5.
It supports x86_64 and aarch64 hosts and does not build the application.

Options:
  --doctor        Check the environment without changing it
  --dry-run       Print setup commands without installing anything
  --skip-apt      Do not install or check apt system packages
  --force         Reinstall Qt, aqtinstall and OpenSSL
  -h, --help      Show this help

Environment:
  OFM_LINUX_ROOT      Install root (default: ~/ofm-linux)
  OFM_QT_VERSION      Qt release (default: 6.12.0)
  OFM_QT_PREFIX       Override the Qt kit path
  OPENSSL_ROOT_DIR    Override the OpenSSL prefix
  OFM_AQT_SOURCE      aqtinstall package/source
EOF
}

fail() {
    printf 'Error: %s\n' "$*" >&2
    exit 1
}

run() {
    printf '+'
    printf ' %q' "$@"
    printf '\n'
    if [[ "$dry_run" == false ]]; then
        "$@"
    fi
}

command_path() {
    command -v "$1" 2>/dev/null || true
}

apt_run() {
    if [[ "$(id -u)" == 0 ]]; then
        run "$@"
    else
        run sudo "$@"
    fi
}

version_at_least() {
    local actual="$1" required="$2"
    dpkg --compare-versions "$actual" ge "$required"
}

while (($#)); do
    case "$1" in
        --doctor) doctor=true; shift ;;
        --dry-run) dry_run=true; shift ;;
        --skip-apt) skip_apt=true; shift ;;
        --force) force=true; shift ;;
        -h|--help) usage; exit 0 ;;
        *) fail "Unknown option: $1" ;;
    esac
done

[[ "$(uname -s)" == Linux ]] || fail "This bootstrap requires Linux."
[[ -f /etc/os-release ]] || fail "/etc/os-release was not found."
# shellcheck disable=SC1091
source /etc/os-release
case "${ID:-}" in
    ubuntu|debian) ;;
    *) fail "This bootstrap supports apt-based Ubuntu/Debian systems; found ${PRETTY_NAME:-unknown}." ;;
esac

case "$(uname -m)" in
    x86_64)
        aqt_host=linux
        qt_arch=linux_gcc_64
        qt_directory=gcc_64
        ;;
    aarch64|arm64)
        aqt_host=linux_arm64
        qt_arch=linux_gcc_arm64
        qt_directory=gcc_arm64
        ;;
    *) fail "Unsupported architecture: $(uname -m)" ;;
esac

qt_prefix="${OFM_QT_PREFIX:-$root/Qt/$qt_version/$qt_directory}"
openssl_prefix="${OPENSSL_ROOT_DIR:-$root/openssl}"
venv="$root/aqt-venv"
if [[ -x "$venv/bin/cmake" ]]; then
    PATH="$venv/bin:$PATH"
    export PATH
fi

check_openssl_version() {
    local header="$1/include/openssl/opensslv.h"
    [[ -f "$header" ]] &&
        sed -n 's/^# *define OPENSSL_VERSION_TEXT .*OpenSSL \([0-9.]*\).*/\1/p' "$header" |
            head -n 1
}

print_status() {
    local ok="$1" name="$2" detail="$3"
    if [[ "$ok" == true ]]; then
        printf '[ok] %s: %s\n' "$name" "$detail"
    else
        printf '[fail] %s: %s\n' "$name" "$detail"
    fi
}

run_doctor() {
    local failed=false command actual
    printf 'Ubuntu toolchain check\nRoot: %s\nArchitecture: %s\n' "$root" "$(uname -m)"

    for command in cmake ninja g++ perl make python3 git; do
        if command_path "$command" >/dev/null; then
            print_status true "$command" "$(command_path "$command")"
        else
            print_status false "$command" "not found"
            failed=true
        fi
    done

    if command_path cmake >/dev/null; then
        actual="$(cmake --version | head -n 1 | sed 's/^cmake version //')"
        if version_at_least "$actual" 3.24; then
            print_status true "CMake version" "$actual"
        else
            print_status false "CMake version" "$actual (3.24+ required)"
            failed=true
        fi
    fi

    for command in flatpak flatpak-builder; do
        if command_path "$command" >/dev/null; then
            print_status true "$command" "$(command_path "$command")"
        else
            print_status false "$command" "not found"
            failed=true
        fi
    done
    if command_path flatpak >/dev/null; then
        if grep -qx flathub <<< "$(flatpak remotes --user --columns=name 2>/dev/null)"; then
            print_status true "Flathub remote" "installed for user"
        else
            print_status false "Flathub remote" "not configured"
            failed=true
        fi
    fi

    if [[ -f "$qt_prefix/lib/cmake/Qt6/Qt6Config.cmake" ]]; then
        print_status true "Qt $qt_version" "$qt_prefix"
    else
        print_status false "Qt $qt_version" "not found at $qt_prefix"
        failed=true
    fi

    actual="$(check_openssl_version "$openssl_prefix" || true)"
    if [[ "$actual" == "$openssl_version" ]]; then
        print_status true "OpenSSL" "$actual at $openssl_prefix"
    else
        print_status false "OpenSSL $openssl_version" \
            "${actual:-not found} at $openssl_prefix"
        failed=true
    fi

    if [[ "$failed" == true ]]; then
        fail "The Ubuntu build environment is incomplete. Run scripts/setup-linux.sh."
    fi
    printf 'The Ubuntu build environment is ready.\n'
}

if [[ "$doctor" == true ]]; then
    run_doctor
    exit 0
fi

if [[ "$skip_apt" == false ]]; then
    apt_run apt-get update
    apt_run apt-get install -y \
        build-essential \
        cmake \
        curl \
        git \
        ninja-build \
        perl \
        pkg-config \
        python3 \
        python3-venv \
        flatpak \
        flatpak-builder \
        libasound2-dev \
        libgl1-mesa-dev \
        libxkbcommon-x11-0 \
        libxcb-cursor0 \
        libxcb-icccm4 \
        libxcb-image0 \
        libxcb-keysyms1 \
        libxcb-render-util0 \
        libxcb-shape0 \
        libxcb-xinerama0
fi

if [[ "$dry_run" == false ]]; then
    mkdir -p "$root"
    run flatpak remote-add --if-not-exists --user \
        flathub https://dl.flathub.org/repo/flathub.flatpakrepo
fi

if [[ ! -x "$venv/bin/aqt" || "$force" == true ]]; then
    run python3 -m venv "$venv"
    run "$venv/bin/pip" install --upgrade "$aqt_source"
fi

cmake_version="$(cmake --version | head -n 1 | sed 's/^cmake version //')"
if ! version_at_least "$cmake_version" 3.24; then
    printf 'Installing a supported CMake in %s.\n' "$venv"
    run "$venv/bin/pip" install --upgrade 'cmake>=3.24'
    if [[ "$dry_run" == false ]]; then
        PATH="$venv/bin:$PATH"
        export PATH
    fi
fi

if [[ ! -f "$qt_prefix/lib/cmake/Qt6/Qt6Config.cmake" || "$force" == true ]]; then
    run "$venv/bin/aqt" install-qt "$aqt_host" desktop \
        "$qt_version" "$qt_arch" --outputdir "$root/Qt"
fi

if [[ "$(check_openssl_version "$openssl_prefix" || true)" != "$openssl_version" ||
      "$force" == true ]]; then
    run cmake \
        "-DBUILD_DIRECTORY=$root/openssl-build" \
        "-DINSTALL_PREFIX=$openssl_prefix" \
        -P "$repo/cmake/BuildOpenSSL.cmake"
fi

if [[ "$dry_run" == false ]]; then
    run_doctor
fi

printf '\nReady. The Linux build wrapper discovers this installation automatically:\n'
printf '  ./build.sh linux\n'
printf '  ./build.sh test\n'
