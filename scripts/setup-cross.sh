#!/usr/bin/env bash
# Bootstrap the local Qt/OpenSSL/SDK toolchains and optionally build every
# package supported from this host.
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
root="${OFM_CROSS_ROOT:-$HOME/ofm-cross}"
qt_version="${OFM_QT_VERSION:-6.12.0}"
android_ndk="${OFM_ANDROID_NDK_VERSION:-27.2.12479018}"
android_platform="${OFM_ANDROID_PLATFORM:-37}"
build_tools="${OFM_ANDROID_BUILD_TOOLS:-37.0.0}"
openssl_version="${OFM_OPENSSL_VERSION:-3.5.9}"
llvm_mingw_release="${OFM_LLVM_MINGW_RELEASE:-20261117}"
aqt_source="${OFM_AQT_SOURCE:-git+https://github.com/miurahr/aqtinstall.git@5a49f2b391ae8ee1d3c0dd87f8b33c1d49a4deb7}"
platforms="macos,ios,android,windows,linux"
dry_run=false
skip_host=false
force=false

usage() {
    cat <<'EOF'
Usage: scripts/setup-cross.sh [options]

Creates OFM_CROSS_ROOT (~/ofm-cross by default) and installs the cross-build
toolchains. It deliberately does not compile or package the app; use build.sh
or build.bat, followed by scripts/collect-packages.sh.

Options:
  --platforms LIST     Comma-separated: macos,ios,android,windows,linux
                       (default: all five platforms)
  --dry-run            Print commands without downloading or changing files
  --skip-host-check    Do not offer Homebrew installation hints
  --force              Reconfigure and rebuild OpenSSL and Qt installations
  -h, --help           Show this help

Environment:
  OFM_CROSS_ROOT              Toolchain root (default: ~/ofm-cross)
  OFM_QT_VERSION              Qt release (default: 6.12.0)
  OFM_ANDROID_NDK_VERSION     Android NDK (default: 27.2.12479018)
  OFM_ANDROID_PLATFORM        Android API/platform (default: 37)
  OFM_ANDROID_BUILD_TOOLS     Android build-tools (default: 37.0.0)
  OFM_OPENSSL_VERSION         Expected OpenSSL release (default: 3.5.9)
  OFM_AQT_SOURCE              aqtinstall package/source
  OFM_LLVM_MINGW_URL           llvm-mingw macOS archive URL override
  OFM_LLVM_MINGW_SHA256        Expected llvm-mingw archive checksum

Xcode, the Apple SDKs, and Android SDK licenses are not automatable signing
credentials. The script stops with a targeted error when one is unavailable.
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

has_platform() {
    [[ ",$platforms," == *",$1,"* ]]
}

require_command() {
    command -v "$1" >/dev/null 2>&1 || fail "Required command '$1' was not found."
}

brew_hint() {
    if [[ "$skip_host" == true ]]; then
        return
    fi
    local formula="$1"
    fail "Missing host dependency '$formula'. Install it with: brew install $formula"
}

check_host_macos() {
    [[ "$(uname -s)" == Darwin ]] || fail "This bootstrap currently requires macOS."
    for command in cmake ninja curl python3 perl make java; do
        command -v "$command" >/dev/null 2>&1 || brew_hint "$command"
    done
    command -v patchelf >/dev/null 2>&1 || brew_hint patchelf
    require_command cmake
    require_command ninja
    require_command curl
    require_command python3
    require_command perl
    require_command make
}

install_aqt() {
    local venv="$root/aqt-venv"
    if [[ ! -x "$venv/bin/aqt" || "$force" == true ]]; then
        run python3 -m venv "$venv"
        run "$venv/bin/pip" install --upgrade "$aqt_source"
    fi
    if [[ "$dry_run" == true ]]; then
        return
    fi
    [[ -x "$venv/bin/aqt" ]] || fail "aqtinstall was not installed."
}

install_qt() {
    local host="$1" target="$2" arch="$3" marker="$4"
    local version_root="$root/Qt/$qt_version"
    if [[ -e "$version_root/$marker/lib/cmake/Qt6/Qt6Config.cmake" && "$force" == false ]]; then
        printf 'Qt %s/%s already installed.\n' "$target" "$arch"
        return
    fi
    run "$root/aqt-venv/bin/aqt" install-qt "$host" "$target" "$qt_version" "$arch" \
        --outputdir "$root/Qt"
}

setup_qt() {
    install_qt mac desktop clang_64 macos
    if has_platform ios; then
        install_qt mac ios ios ios
    fi
    if has_platform android; then
        install_qt all_os android android_arm64_v8a android_arm64_v8a
    fi
    if has_platform windows; then
        install_qt windows desktop win64_llvm_mingw llvm-mingw_64
    fi
}

latest_llvm_mingw_url() {
    if [[ -n "${OFM_LLVM_MINGW_URL:-}" ]]; then
        printf '%s\n' "$OFM_LLVM_MINGW_URL"
        return
    fi
    printf 'https://github.com/mstorsjo/llvm-mingw/releases/download/%s/llvm-mingw-%s-ucrt-macos-universal.tar.xz\n' \
        "$llvm_mingw_release" "$llvm_mingw_release"
}

setup_llvm_mingw() {
    local compiler="$root/llvm-mingw/bin/x86_64-w64-mingw32-clang++"
    if [[ -x "$compiler" && "$force" == false ]]; then
        printf 'llvm-mingw already installed.\n'
        return
    fi
    local url archive temp
    url="$(latest_llvm_mingw_url)"
    archive="$root/archives/${url##*/}"
    temp="$root/.llvm-mingw-extract"
    if [[ "$dry_run" == false ]]; then
        mkdir -p "$root/archives"
    fi
    run curl -fL --retry 3 -o "$archive" "$url"
    if [[ -n "${OFM_LLVM_MINGW_SHA256:-}" && "$dry_run" == false ]]; then
        printf '%s  %s\n' "$OFM_LLVM_MINGW_SHA256" "$archive" | shasum -a 256 -c -
    fi
    run rm -rf "$temp" "$root/llvm-mingw"
    run mkdir -p "$temp"
    run tar -xJf "$archive" -C "$temp"
    if [[ "$dry_run" == false ]]; then
        extracted="$(find "$temp" -mindepth 1 -maxdepth 1 -type d -print -quit)"
        [[ -n "$extracted" ]] || fail "llvm-mingw archive did not contain a directory."
        mv "$extracted" "$root/llvm-mingw"
        rmdir "$temp"
    fi
}

setup_android_sdk() {
    local sdk="$root/android-sdk"
    local sdkmanager_path
    if [[ -n "${ANDROID_SDK_ROOT:-}" && -x "$ANDROID_SDK_ROOT/cmdline-tools/latest/bin/sdkmanager" ]]; then
        sdk="$ANDROID_SDK_ROOT"
    elif [[ -x "$sdk/cmdline-tools/latest/bin/sdkmanager" ]]; then
        :
    elif command -v sdkmanager >/dev/null 2>&1; then
        sdkmanager_path="$(command -v sdkmanager)"
    else
        fail "Android sdkmanager was not found. Install Android command-line tools."
    fi
    sdkmanager_path="${sdkmanager_path:-$sdk/cmdline-tools/latest/bin/sdkmanager}"
    run "$sdkmanager_path" --sdk_root="$sdk" \
        "platform-tools" "platforms;android-$android_platform.0" \
        "build-tools;$build_tools" "ndk;$android_ndk"
    run mkdir -p "$sdk/licenses"
    printf 'Export ANDROID_SDK_ROOT=%q before custom builds.\n' "$sdk"
}

openssl_ready() {
    local prefix="$1" kind="$2"
    [[ -f "$prefix/include/openssl/opensslv.h" ]] || return 1
    [[ "$(sed -n 's/^# *define OPENSSL_VERSION_TEXT .*OpenSSL \([0-9.]*\).*/\1/p' \
        "$prefix/include/openssl/opensslv.h" | head -1)" == "$openssl_version" ]] || return 1
    case "$kind" in
        static) [[ -f "$prefix/lib/libcrypto.a" ]] ;;
        windows) [[ -f "$prefix/bin/libcrypto-3-x64.dll" ]] ;;
        android) [[ -f "$prefix/lib/libcrypto_3.so" && -f "$prefix/lib/libssl_3.so" ]] ;;
    esac
}

build_openssl() {
    local prefix="$1" target="$2" kind="$3"
    if openssl_ready "$prefix" "$kind" && [[ "$force" == false ]]; then
        printf 'OpenSSL %s for %s already installed.\n' "$openssl_version" "$kind"
        return
    fi
    local build="$root/openssl-$kind-build"
    shift 3
    run env "$@" cmake \
        "-DBUILD_DIRECTORY=$build" "-DINSTALL_PREFIX=$prefix" \
        "-DOPENSSL_TARGET=$target" "-DOPENSSL_STATIC=$([[ "$kind" == static ]] && printf ON || printf OFF)" \
        -P "$repo/cmake/BuildOpenSSL.cmake"
}

write_windows_files() {
    cat > "$root/mingw-w64-x86_64.cmake" <<EOF
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)
set(LLVM_MINGW_ROOT "$root/llvm-mingw")
set(CMAKE_C_COMPILER "\${LLVM_MINGW_ROOT}/bin/x86_64-w64-mingw32-clang")
set(CMAKE_CXX_COMPILER "\${LLVM_MINGW_ROOT}/bin/x86_64-w64-mingw32-clang++")
set(CMAKE_RC_COMPILER "\${LLVM_MINGW_ROOT}/bin/x86_64-w64-mingw32-windres")
set(CMAKE_AR "\${LLVM_MINGW_ROOT}/bin/llvm-ar")
set(CMAKE_RANLIB "\${LLVM_MINGW_ROOT}/bin/llvm-ranlib")
list(APPEND CMAKE_FIND_ROOT_PATH
    "\${LLVM_MINGW_ROOT}/x86_64-w64-mingw32"
    "$root/Qt/$qt_version/llvm-mingw_64"
    "$root/openssl-windows")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
EOF
}

setup_openssl() {
    if has_platform ios; then
        build_openssl "$root/openssl-ios" ios64-xcrun static
    fi
    if has_platform android; then
        local ndk="$root/android-sdk/ndk/$android_ndk"
        [[ -f "$ndk/build/cmake/android.toolchain.cmake" ]] ||
            fail "Android NDK $android_ndk is missing."
        local tools
        tools="$(find "$ndk/toolchains/llvm/prebuilt" -maxdepth 1 -type d \
            -name 'darwin-*' -print -quit)"
        [[ -n "$tools" ]] || fail "Android NDK host tools were not found."
        [[ -x "$tools/bin/clang" ]] || fail "Android NDK host tools were not found at $tools."
        build_openssl "$root/openssl-android" android-arm64 android \
            ANDROID_NDK_ROOT="$ndk" PATH="$tools/bin:$PATH"
    fi
    if has_platform windows; then
        local mingw_bin="$root/llvm-mingw/bin"
        build_openssl "$root/openssl-windows" mingw64 windows \
            CC="$mingw_bin/x86_64-w64-mingw32-clang" \
            CXX="$mingw_bin/x86_64-w64-mingw32-clang++" \
            AR="$mingw_bin/llvm-ar" RANLIB="$mingw_bin/llvm-ranlib" \
            PATH="$mingw_bin:$PATH"
        if [[ "$dry_run" == false ]]; then
            write_windows_files
        fi
    fi
}

setup_linux() {
    require_command limactl
    if ! limactl list -q 2>/dev/null | grep -qx ofm-linux; then
        run limactl start --name=ofm-linux --tty=false template://ubuntu
    elif [[ "$(limactl list ofm-linux 2>/dev/null | awk 'NR > 1 { print $2; exit }')" != Running ]]; then
        run limactl start ofm-linux
    elif [[ "$dry_run" == false ]] &&
         ! limactl shell ofm-linux -- true >/dev/null 2>&1; then
        run limactl stop ofm-linux
        run limactl start ofm-linux
    fi

    if [[ "$dry_run" == true ]]; then
        printf '+ configure Qt/OpenSSL in Lima VM ofm-linux\n'
        return
    fi

    local setup
    setup=$(cat <<EOF
set -e
cd "\$HOME"
sudo -n apt-get update
sudo -n apt-get install -y build-essential cmake ninja-build python3-venv \
    libasound2-dev libgl1-mesa-dev libxkbcommon-x11-0 libxcb-cursor0 \
    libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-render-util0 \
    libxcb-shape0 libxcb-xinerama0
if [ ! -x "\$HOME/.venvs/aqt/bin/aqt" ]; then
    python3 -m venv "\$HOME/.venvs/aqt"
    "\$HOME/.venvs/aqt/bin/pip" install --upgrade "$aqt_source"
fi
if [ "\$(uname -m)" = aarch64 ]; then
    arch=linux_gcc_arm64
    qt_dir=gcc_arm64
    host=linux_arm64
else
    arch=linux_gcc_64
    qt_dir=gcc_64
    host=linux
fi
if [ ! -f "\$HOME/Qt/$qt_version/\$qt_dir/lib/cmake/Qt6/Qt6Config.cmake" ]; then
    "\$HOME/.venvs/aqt/bin/aqt" install-qt "\$host" desktop \
        "$qt_version" "\$arch" --outputdir "\$HOME/Qt"
fi
if [ ! -f "\$HOME/ofm-openssl/include/openssl/opensslv.h" ] || \
   ! grep -q 'OPENSSL_VERSION_TEXT.*OpenSSL $openssl_version ' \
       "\$HOME/ofm-openssl/include/openssl/opensslv.h"; then
    cmake -DBUILD_DIRECTORY="\$HOME/ofm-openssl-build" \
        -DINSTALL_PREFIX="\$HOME/ofm-openssl" \
        -P "$repo/cmake/BuildOpenSSL.cmake"
fi
EOF
)
    limactl shell ofm-linux -- bash -lc "$setup"
}

while (($#)); do
    case "$1" in
        --platforms) platforms="${2:-}"; shift 2 ;;
        --platforms=*) platforms="${1#*=}"; shift ;;
        --dry-run) dry_run=true; shift ;;
        --skip-host-check) skip_host=true; shift ;;
        --force) force=true; shift ;;
        -h|--help) usage; exit 0 ;;
        *) fail "Unknown option: $1" ;;
    esac
done

[[ -n "$platforms" ]] || fail "At least one platform is required."
IFS=',' read -ra selected <<< "$platforms"
for platform in "${selected[@]}"; do
    case "$platform" in
        macos|ios|android|windows|linux) ;;
        *) fail "Unknown platform '$platform'." ;;
    esac
done

check_host_macos
if [[ "$dry_run" == false ]]; then
    mkdir -p "$root" "$root/archives"
fi

if has_platform ios; then
    require_command xcodebuild
    require_command xcrun
    [[ -d /Applications/Xcode.app ]] || fail "Full Xcode is required for iOS builds."
fi

install_aqt
setup_qt
has_platform windows && setup_llvm_mingw
has_platform android && setup_android_sdk
setup_openssl
has_platform linux && setup_linux
printf 'Cross environment ready at %s\n' "$root"
printf 'Build with ./build.sh deploy|ios|android|windows|linux-vm, or build.bat on native Windows.\n'
