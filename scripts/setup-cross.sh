#!/usr/bin/env bash
# Bootstrap the macOS host Qt plus the iOS and Android cross toolchains
# (Qt, OpenSSL, Android SDK/NDK) under OFM_CROSS_ROOT. On Linux x86_64 hosts
# only the Android toolchain is available.
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
root="${OFM_CROSS_ROOT:-$HOME/ofm-cross}"
qt_version="${OFM_QT_VERSION:-6.12.0}"
android_ndk="${OFM_ANDROID_NDK_VERSION:-27.2.12479018}"
android_platform="${OFM_ANDROID_PLATFORM:-37}"
build_tools="${OFM_ANDROID_BUILD_TOOLS:-37.0.0}"
openssl_version="${OFM_OPENSSL_VERSION:-3.5.9}"
aqt_source="${OFM_AQT_SOURCE:-git+https://github.com/miurahr/aqtinstall.git@5a49f2b391ae8ee1d3c0dd87f8b33c1d49a4deb7}"
platforms=""
host_os="$(uname -s)"
dry_run=false
skip_host=false
force=false

usage() {
    cat <<'EOF'
Usage: scripts/setup-cross.sh [options]

Creates OFM_CROSS_ROOT (~/ofm-cross by default) and installs the macOS Qt kit
and the iOS/Android cross-build toolchains. On a Linux x86_64 host it installs
the Android toolchain with desktop Qt host tools (the Android NDK and SDK tools
have no stable Linux arm64 release). It deliberately does not compile or
package the app; use build.sh, followed by scripts/collect-packages.sh.
Windows and Linux desktop builds are native (build.bat, setup-linux.sh).

Options:
  --platforms LIST     Comma-separated: macos,ios,android
                       (default: macos,ios,android on macOS, android on Linux)
  --dry-run            Print commands without downloading or changing files
  --skip-host-check    Do not offer Homebrew/apt installation hints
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

package_hint() {
    if [[ "$skip_host" == true ]]; then
        return
    fi
    local command="$1" package="$1" installer="brew install"
    if [[ "$host_os" == Linux ]]; then
        installer="sudo apt-get install"
        case "$command" in
            java) package=openjdk-17-jdk-headless ;;
            ninja) package=ninja-build ;;
            python3) package="python3 python3-venv" ;;
        esac
    fi
    fail "Missing host dependency '$command'. Install it with: $installer $package"
}

check_host() {
    case "$host_os" in
        Darwin) ;;
        Linux)
            [[ "$(uname -m)" == x86_64 ]] ||
                fail "Android builds on Linux require an x86_64 host; the Android NDK and SDK tools have no stable Linux arm64 release."
            for platform in "${selected[@]}"; do
                [[ "$platform" == android ]] || fail "Platform '$platform' requires a macOS host."
            done
            ;;
        *) fail "This bootstrap requires macOS or Linux x86_64." ;;
    esac
    for command in cmake ninja curl python3 perl make java; do
        command -v "$command" >/dev/null 2>&1 || package_hint "$command"
    done
    if [[ "$host_os" == Darwin ]]; then
        command -v patchelf >/dev/null 2>&1 || package_hint patchelf
    fi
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
    if [[ "$host_os" == Darwin ]]; then
        install_qt mac desktop clang_64 macos
    else
        install_qt linux desktop linux_gcc_64 gcc_64
    fi
    if has_platform ios; then
        install_qt mac ios ios ios
    fi
    if has_platform android; then
        install_qt all_os android android_arm64_v8a android_arm64_v8a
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
            -name "$([[ "$host_os" == Darwin ]] && printf 'darwin-*' || printf 'linux-x86_64')" -print -quit)"
        [[ -n "$tools" ]] || fail "Android NDK host tools were not found."
        [[ -x "$tools/bin/clang" ]] || fail "Android NDK host tools were not found at $tools."
        build_openssl "$root/openssl-android" android-arm64 android \
            ANDROID_NDK_ROOT="$ndk" PATH="$tools/bin:$PATH"
    fi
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

if [[ -z "$platforms" ]]; then
    [[ "$host_os" == Darwin ]] && platforms="macos,ios,android" || platforms="android"
fi
IFS=',' read -ra selected <<< "$platforms"
for platform in "${selected[@]}"; do
    case "$platform" in
        macos|ios|android) ;;
        *) fail "Unknown platform '$platform'." ;;
    esac
done

check_host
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
has_platform android && setup_android_sdk
setup_openssl
printf 'Cross environment ready at %s\n' "$root"
if [[ "$host_os" == Darwin ]]; then
    printf 'Build with ./build.sh deploy|ios|android.\n'
else
    printf 'Build with ./build.sh android.\n'
fi
