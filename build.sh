#!/bin/sh
set -eu

repo_dir=$(cd "$(dirname "$0")" && pwd)
cd "$repo_dir"

mode=${1:-local}
backend=${2:-metal}

fail() {
	printf 'Error: %s\n' "$*" >&2
	exit 1
}

usage() {
	cat <<'EOF'
Usage: ./build.sh [command]

Commands:
  local              Build for this Mac or Linux host (default)
  macos [metal|opengl]
                     Build the macOS app (Metal by default)
  linux              Build the Linux app (Linux host only)
  ios                Build the unsigned iOS app (macOS host only)
  android            Build the arm64 Android APK (macOS or Linux host)
  test               Build and run native tests
  deploy             Create a self-contained macOS ZIP
  clean              Remove local CMake build directories only
  help               Show this help

Cross-builds use existing installations. See docs/DEVELOPMENT.md for paths
and environment variables.
EOF
}

require_command() {
	command -v "$1" >/dev/null 2>&1 || fail "Required command '$1' was not found."
}

latest_version_dir() {
	search_dir=$1
	[ -d "$search_dir" ] || return 1
	find "$search_dir" -mindepth 1 -maxdepth 1 -type d -print 2>/dev/null |
		awk -F/ '{
			n = split($NF, part, ".")
			printf "%03d.%03d.%03d\t%s\n", part[1], part[2], part[3], $0
		}' |
		sort |
		tail -n 1 |
		cut -f 2-
}

qt_version_root() {
	if [ -n "${OFM_QT_VERSION_ROOT:-}" ]; then
		[ -d "$OFM_QT_VERSION_ROOT" ] || fail "Qt version directory not found: $OFM_QT_VERSION_ROOT"
		printf '%s\n' "$OFM_QT_VERSION_ROOT"
		return
	fi

	root=${OFM_CROSS_ROOT:-"$HOME/ofm-cross"}
	latest_version_dir "$root/Qt"
}

setup_native_qt_prefix() {
	if [ -z "${OFM_QT_PREFIX:-}" ] && [ "$(uname -s)" = Darwin ]; then
		version_root=$(qt_version_root || true)
		if [ -n "$version_root" ] && [ -d "$version_root/macos" ]; then
			OFM_QT_PREFIX="$version_root/macos"
		fi
	fi

	if [ -n "${OFM_QT_PREFIX:-}" ]; then
		if [ -n "${CMAKE_PREFIX_PATH:-}" ]; then
			CMAKE_PREFIX_PATH="$OFM_QT_PREFIX:$CMAKE_PREFIX_PATH"
		else
			CMAKE_PREFIX_PATH=$OFM_QT_PREFIX
		fi
		export CMAKE_PREFIX_PATH
		printf 'Qt kit: %s\n' "$OFM_QT_PREFIX"
	else
		printf 'Qt kit: from CMAKE_PREFIX_PATH or the system default\n'
	fi
}

setup_ios() {
	[ "$(uname -s)" = Darwin ] || fail "iOS builds require macOS and Xcode."
	require_command cmake
	require_command xcodebuild
	require_command xcrun

	cross_root=${OFM_CROSS_ROOT:-"$HOME/ofm-cross"}
	version_root=$(qt_version_root) || fail "Qt for iOS was not found. Set OFM_QT_VERSION_ROOT."
	OFM_QT_IOS_ROOT=${OFM_QT_IOS_ROOT:-"$version_root/ios"}
	OFM_QT_HOST_ROOT=${OFM_QT_HOST_ROOT:-"$version_root/macos"}
	OFM_OPENSSL_IOS_ROOT=${OFM_OPENSSL_IOS_ROOT:-"$cross_root/openssl-ios"}
	OFM_IOS_BUILD=${OFM_IOS_BUILD:-"$repo_dir/build-ios"}

	[ -f "$OFM_QT_IOS_ROOT/lib/cmake/Qt6/qt.toolchain.cmake" ] ||
		fail "Qt for iOS toolchain not found under $OFM_QT_IOS_ROOT."
	[ -f "$OFM_QT_HOST_ROOT/lib/cmake/Qt6/Qt6Config.cmake" ] ||
		fail "Desktop Qt host tools not found under $OFM_QT_HOST_ROOT."
	[ -f "$OFM_OPENSSL_IOS_ROOT/include/openssl/opensslv.h" ] ||
		fail "iOS OpenSSL headers not found under $OFM_OPENSSL_IOS_ROOT."
	[ -f "$OFM_OPENSSL_IOS_ROOT/lib/libcrypto.a" ] ||
		fail "iOS static OpenSSL library not found under $OFM_OPENSSL_IOS_ROOT."
	xcrun --find metal >/dev/null 2>&1 ||
		fail "Metal toolchain is missing. In Xcode run: xcodebuild -downloadComponent MetalToolchain"
	xcrun --find metallib >/dev/null 2>&1 ||
		fail "Metal toolchain is missing. In Xcode run: xcodebuild -downloadComponent MetalToolchain"

	export OFM_QT_IOS_ROOT OFM_QT_HOST_ROOT OFM_OPENSSL_IOS_ROOT OFM_IOS_BUILD
}

setup_android() {
	case "$(uname -s)" in
		Darwin|Linux) ;;
		*) fail "Android builds require a macOS or Linux host." ;;
	esac
	require_command cmake
	require_command ninja
	require_command java

	cross_root=${OFM_CROSS_ROOT:-"$HOME/ofm-cross"}
	version_root=$(qt_version_root) || fail "Qt for Android was not found. Set OFM_QT_VERSION_ROOT."
	OFM_QT_ANDROID_ROOT=${OFM_QT_ANDROID_ROOT:-"$version_root/android_arm64_v8a"}
	if [ -z "${OFM_QT_HOST_ROOT:-}" ]; then
		case "$(uname -s)" in
			Darwin) OFM_QT_HOST_ROOT="$version_root/macos" ;;
			Linux)
				if [ -d "$version_root/linux_gcc_64" ]; then
					OFM_QT_HOST_ROOT="$version_root/linux_gcc_64"
				elif [ -d "$version_root/gcc_64" ]; then
					OFM_QT_HOST_ROOT="$version_root/gcc_64"
				else
					fail "Desktop Qt host tools not found. Set OFM_QT_HOST_ROOT."
				fi
				;;
		esac
	fi
	ANDROID_SDK_ROOT=${ANDROID_SDK_ROOT:-"${ANDROID_HOME:-$cross_root/android-sdk}"}
	if [ -z "${ANDROID_NDK_ROOT:-}" ]; then
		ANDROID_NDK_ROOT=${ANDROID_NDK_HOME:-${ANDROID_NDK:-}}
	fi
	if [ -z "${ANDROID_NDK_ROOT:-}" ]; then
		ANDROID_NDK_ROOT=$(latest_version_dir "$ANDROID_SDK_ROOT/ndk" || true)
	fi
	OFM_OPENSSL_ANDROID_ROOT=${OFM_OPENSSL_ANDROID_ROOT:-"$cross_root/openssl-android"}
	OFM_ANDROID_BUILD=${OFM_ANDROID_BUILD:-"$repo_dir/build-android"}

	[ -f "$OFM_QT_ANDROID_ROOT/lib/cmake/Qt6/qt.toolchain.cmake" ] ||
		fail "Qt for Android toolchain not found under $OFM_QT_ANDROID_ROOT."
	[ -f "$OFM_QT_HOST_ROOT/lib/cmake/Qt6/Qt6Config.cmake" ] ||
		fail "Desktop Qt host tools not found under $OFM_QT_HOST_ROOT."
	[ -d "$ANDROID_SDK_ROOT/platforms" ] && [ -d "$ANDROID_SDK_ROOT/build-tools" ] ||
		fail "Android SDK platforms/build-tools not found under $ANDROID_SDK_ROOT."
	[ -f "$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake" ] ||
		fail "Android NDK not found. Set ANDROID_NDK_ROOT to its directory."
	[ -f "$OFM_OPENSSL_ANDROID_ROOT/include/openssl/opensslv.h" ] ||
		fail "Android OpenSSL headers not found under $OFM_OPENSSL_ANDROID_ROOT."
	for library in libcrypto.so libssl.so libcrypto_3.so libssl_3.so; do
		[ -f "$OFM_OPENSSL_ANDROID_ROOT/lib/$library" ] ||
			fail "Android OpenSSL library missing: $OFM_OPENSSL_ANDROID_ROOT/lib/$library"
	done

	export ANDROID_SDK_ROOT ANDROID_NDK_ROOT
	export OFM_QT_ANDROID_ROOT OFM_QT_HOST_ROOT OFM_OPENSSL_ANDROID_ROOT OFM_ANDROID_BUILD
}

build_app() {
	preset=$1
	target=$2
	cmake --preset "$preset"
	cmake --build --preset "$preset" --target "$target" --parallel
}

run_tests() {
	preset=$1
	cmake --preset "$preset"
	cmake --build --preset "$preset" --target OpenForkMeasureTests --parallel
	ctest --preset "$preset"
}

case "$mode" in
	local)
		case "$(uname -s)" in
			Darwin) mode=macos ;;
			Linux) mode=linux ;;
			*) fail "Use build.bat for native Windows builds." ;;
		esac
		;;
	help|-h|--help)
		usage
		exit 0
		;;
esac

case "$mode" in
	macos)
		[ "$#" -le 2 ] || fail "Too many arguments."
		[ "$(uname -s)" = Darwin ] || fail "macOS builds require macOS."
		require_command cmake
		require_command ninja
		setup_native_qt_prefix
		case "$backend" in
			metal) preset=macos ;;
			opengl) preset=macos-opengl ;;
			*) fail "Graphics backend must be 'metal' or 'opengl'." ;;
		esac
		build_app "$preset" OpenForkMeasure
		;;
	linux)
		[ "$(uname -s)" = Linux ] || fail "Linux builds must run on Linux."
		require_command cmake
		require_command ninja
		setup_native_qt_prefix
		build_app linux OpenForkMeasure
		;;
	ios)
		setup_ios
		build_app ios OpenForkMeasure
		printf 'Unsigned iOS app: %s/Release-iphoneos/OpenForkMeasure.app\n' "$OFM_IOS_BUILD"
		;;
	android)
		setup_android
		build_app android apk
		printf 'Android APK output: %s/android-build/\n' "$OFM_ANDROID_BUILD"
		;;
	test)
		require_command cmake
		require_command ninja
		setup_native_qt_prefix
		case "$(uname -s)" in
			Darwin) run_tests macos ;;
			Linux) run_tests linux ;;
			*) fail "Use build.bat test for Windows tests." ;;
		esac
		;;
	deploy)
		[ "$(uname -s)" = Darwin ] || fail "macOS deployment requires macOS."
		require_command cmake
		require_command ninja
		setup_native_qt_prefix
		build_app macos-deploy OpenForkMeasureDeploy
		printf 'Deploy ZIP: build-deploy/deploy/OpenForkMeasure-macOS.zip\n'
		;;
	clean)
		rm -rf build build-deploy build-cmake build-measurement-sanitized \
			build-qt6-opengl build-linux build-opengl build-windows
		;;
	*)
		usage >&2
		exit 1
		;;
esac
