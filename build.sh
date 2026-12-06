#!/bin/sh
set -eu

repo_dir=$(cd "$(dirname "$0")" && pwd)
cd "$repo_dir"

host_os=$(uname -s)
host_arch=$(uname -m)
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
  macos-deploy       Create a self-contained macOS ZIP
  linux-deploy       Create a self-contained Linux Flatpak bundle
  flatpak            Alias for linux-deploy
  linux-vm           Build the Linux app in the prepared ofm-linux Lima VM
  ios                Build the unsigned iOS app (macOS host only)
  android            Build the arm64 Android APK (macOS or Linux host)
  windows            Cross-build the Windows x64 app (macOS host only)
  test               Build and run native tests
  deploy             Deploy for the current host (ZIP on macOS, Flatpak on Linux)
  clean              Remove host CMake build directories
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
	if [ "$host_os" = Linux ]; then
		linux_root=${OFM_LINUX_ROOT:-"$HOME/ofm-linux"}
		if [ -x "$linux_root/aqt-venv/bin/cmake" ]; then
			PATH="$linux_root/aqt-venv/bin:$PATH"
			export PATH
		fi
	fi

	if [ -z "${OFM_QT_PREFIX:-}" ] && [ "$host_os" = Darwin ]; then
		version_root=$(qt_version_root || true)
		if [ -n "$version_root" ] && [ -d "$version_root/macos" ]; then
			OFM_QT_PREFIX="$version_root/macos"
		fi
	fi
	if [ -z "${OFM_QT_PREFIX:-}" ] && [ "$host_os" = Linux ]; then
		linux_root=${OFM_LINUX_ROOT:-"$HOME/ofm-linux"}
		version_root=$(latest_version_dir "$linux_root/Qt" || true)
		if [ -n "$version_root" ]; then
			case "$host_arch" in
				x86_64) qt_directory=gcc_64 ;;
				aarch64|arm64) qt_directory=gcc_arm64 ;;
			esac
			if [ -n "${qt_directory:-}" ] && [ -d "$version_root/$qt_directory" ]; then
				OFM_QT_PREFIX="$version_root/$qt_directory"
			fi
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

	if [ "$host_os" = Linux ] && [ -z "${OPENSSL_ROOT_DIR:-}" ]; then
		linux_root=${OFM_LINUX_ROOT:-"$HOME/ofm-linux"}
		if [ -f "$linux_root/openssl/include/openssl/opensslv.h" ]; then
			OPENSSL_ROOT_DIR="$linux_root/openssl"
			export OPENSSL_ROOT_DIR
			printf 'OpenSSL prefix: %s\n' "$OPENSSL_ROOT_DIR"
		fi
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

setup_windows() {
	[ "$(uname -s)" = Darwin ] || fail "llvm-mingw Windows builds require a macOS host."
	require_command cmake
	require_command ninja

	cross_root=${OFM_CROSS_ROOT:-"$HOME/ofm-cross"}
	version_root=$(qt_version_root) || fail "Qt for Windows was not found. Set OFM_QT_VERSION_ROOT."
	OFM_QT_WINDOWS_ROOT=${OFM_QT_WINDOWS_ROOT:-"$version_root/llvm-mingw_64"}
	OFM_QT_HOST_ROOT=${OFM_QT_HOST_ROOT:-"$version_root/macos"}
	OFM_OPENSSL_WINDOWS_ROOT=${OFM_OPENSSL_WINDOWS_ROOT:-"$cross_root/openssl-windows"}
	OFM_WINDOWS_TOOLCHAIN=${OFM_WINDOWS_TOOLCHAIN:-"$cross_root/mingw-w64-x86_64.cmake"}
	OFM_WINDOWS_BUILD=${OFM_WINDOWS_BUILD:-"$cross_root/build-windows"}

	[ -f "$OFM_QT_WINDOWS_ROOT/lib/cmake/Qt6/Qt6Config.cmake" ] ||
		fail "Qt llvm-mingw kit not found under $OFM_QT_WINDOWS_ROOT."
	[ -f "$OFM_QT_HOST_ROOT/lib/cmake/Qt6/Qt6Config.cmake" ] ||
		fail "Desktop Qt host tools not found under $OFM_QT_HOST_ROOT."
	[ -f "$OFM_OPENSSL_WINDOWS_ROOT/bin/libcrypto-3-x64.dll" ] ||
		fail "Windows OpenSSL not found under $OFM_OPENSSL_WINDOWS_ROOT."
	[ -f "$OFM_WINDOWS_TOOLCHAIN" ] ||
		fail "Windows cross toolchain not found. Run scripts/setup-cross.sh --platforms windows."

	export OFM_QT_WINDOWS_ROOT OFM_QT_HOST_ROOT OFM_OPENSSL_WINDOWS_ROOT
	export OFM_WINDOWS_TOOLCHAIN OFM_WINDOWS_BUILD
}

setup_linux_vm() {
	[ "$(uname -s)" = Darwin ] || fail "Lima Linux builds require a macOS host."
	require_command limactl

	OFM_LIMA_INSTANCE=${OFM_LIMA_INSTANCE:-ofm-linux}
	OFM_LIMA_BUILD=${OFM_LIMA_BUILD:-'~/build'}
	OFM_QT_VERSION=$(basename "$(qt_version_root)" 2>/dev/null) ||
		fail "Qt version was not found. Run scripts/setup-cross.sh --platforms linux."
	limactl list -q 2>/dev/null | grep -qx "$OFM_LIMA_INSTANCE" ||
		fail "Lima instance '$OFM_LIMA_INSTANCE' was not found. Run scripts/setup-cross.sh --platforms linux."
	lima_status=$(limactl list "$OFM_LIMA_INSTANCE" 2>/dev/null |
		awk 'NR > 1 { print $2; exit }')
	if [ "$lima_status" != Running ]; then
		limactl start "$OFM_LIMA_INSTANCE" >/dev/null
	elif ! limactl shell "$OFM_LIMA_INSTANCE" -- true >/dev/null 2>&1; then
		limactl stop "$OFM_LIMA_INSTANCE" >/dev/null 2>&1 || true
		limactl start "$OFM_LIMA_INSTANCE" >/dev/null
	fi
	guest_arch=$(limactl shell "$OFM_LIMA_INSTANCE" -- uname -m) ||
		fail "Cannot access Lima instance '$OFM_LIMA_INSTANCE'."
	case "$guest_arch" in
		aarch64|arm64) OFM_QT_LINUX_ROOT=${OFM_QT_LINUX_ROOT:-"\$HOME/Qt/$OFM_QT_VERSION/gcc_arm64"} ;;
		x86_64) OFM_QT_LINUX_ROOT=${OFM_QT_LINUX_ROOT:-"\$HOME/Qt/$OFM_QT_VERSION/gcc_64"} ;;
		*) fail "Unsupported Lima guest architecture: $guest_arch" ;;
	esac
	export OFM_LIMA_INSTANCE OFM_LIMA_BUILD OFM_QT_VERSION OFM_QT_LINUX_ROOT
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

deploy_macos() {
	[ "$host_os" = Darwin ] || fail "macOS deployment requires macOS."
	require_command cmake
	require_command ninja
	setup_native_qt_prefix
	build_app macos-deploy OpenForkMeasureDeploy
	printf 'Deploy ZIP: build-macos-deploy/deploy/OpenForkMeasure-macOS.zip\n'
}

deploy_linux_flatpak() {
	[ "$host_os" = Linux ] || fail "Linux deployment requires Linux."
	require_command cmake
	require_command ninja
	require_command flatpak
	require_command flatpak-builder
	setup_native_qt_prefix
	build_app linux OpenForkMeasure
	"$repo_dir/scripts/build-flatpak.sh"
}

validate_build_directory() {
	build_dir=$1
	[ -n "$build_dir" ] || fail "Refusing to remove an empty build directory."
	while [ "$build_dir" != "${build_dir%/}" ]; do
		build_dir=${build_dir%/}
	done
	[ -n "$build_dir" ] || fail "Refusing to remove the filesystem root."
	case "$build_dir" in
		/*) ;;
		*) fail "Build directory must be an absolute path for cleanup: $build_dir" ;;
	esac
	case "$build_dir" in
		/|"$HOME"|"$repo_dir") fail "Refusing to remove unsafe build directory: $build_dir" ;;
	esac
}

clean_build_directory() {
	validate_build_directory "$1"
	rm -rf "$build_dir"
}

case "$mode" in
	local)
		case "$host_os" in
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
		[ "$host_os" = Darwin ] || fail "macOS builds require macOS."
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
		[ "$host_os" = Linux ] || fail "Linux builds must run on Linux."
		require_command cmake
		require_command ninja
		setup_native_qt_prefix
		build_app linux OpenForkMeasure
		;;
	linux-vm)
		setup_linux_vm
		linux_build_command="cmake -S '$repo_dir' -B $OFM_LIMA_BUILD -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=\"$OFM_QT_LINUX_ROOT\" -DOPENSSL_ROOT_DIR=\"\\\$HOME/ofm-openssl\" -DOPENFORKMEASURE_BUILD_TESTS=OFF -DOPENFORKMEASURE_GRAPHICS_BACKEND=OPENGL && cmake --build $OFM_LIMA_BUILD --target OpenForkMeasure --parallel 2"
		limactl shell "$OFM_LIMA_INSTANCE" -- bash -lc "$linux_build_command"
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
	windows)
		setup_windows
		cmake -S "$repo_dir" -B "$OFM_WINDOWS_BUILD" -G Ninja \
			"-DCMAKE_TOOLCHAIN_FILE=$OFM_WINDOWS_TOOLCHAIN" \
			"-DCMAKE_PREFIX_PATH=$OFM_QT_WINDOWS_ROOT" \
			-DCMAKE_BUILD_TYPE=Release \
			"-DQT_HOST_PATH=$OFM_QT_HOST_ROOT" \
			"-DOPENSSL_ROOT_DIR=$OFM_OPENSSL_WINDOWS_ROOT" \
			-DOPENFORKMEASURE_BUILD_TESTS=ON \
			-DOPENFORKMEASURE_GRAPHICS_BACKEND=OPENGL
		cmake --build "$OFM_WINDOWS_BUILD" --target OpenForkMeasure --parallel
		printf 'Windows executable: %s/OpenForkMeasure.exe\n' "$OFM_WINDOWS_BUILD"
		;;
	test)
		require_command cmake
		require_command ninja
		setup_native_qt_prefix
		case "$host_os" in
			Darwin) run_tests macos ;;
			Linux) run_tests linux ;;
			*) fail "Use build.bat test for Windows tests." ;;
		esac
		;;
	macos-deploy)
		deploy_macos
		;;
	linux-deploy|flatpak)
		deploy_linux_flatpak
		;;
	deploy)
		case "$host_os" in
			Darwin) deploy_macos ;;
			Linux) deploy_linux_flatpak ;;
			*) fail "Deployment is supported on macOS and Linux hosts." ;;
		esac
		;;
	clean)
		cross_root=${OFM_CROSS_ROOT:-"$HOME/ofm-cross"}
		ios_build=${OFM_IOS_BUILD:-"$repo_dir/build-ios"}
		android_build=${OFM_ANDROID_BUILD:-"$repo_dir/build-android"}
		windows_build=${OFM_WINDOWS_BUILD:-"$cross_root/build-windows"}

		set -- \
			"$repo_dir/build-macos-deploy" \
			"$repo_dir/build-macos" \
			"$repo_dir/build-macos-opengl" \
			"$repo_dir/build-linux" \
			"$repo_dir/build-flatpak" \
			"$repo_dir/build-windows" \
			"$ios_build" \
			"$android_build" \
			"$windows_build"

		for build_dir do
			validate_build_directory "$build_dir"
		done
		for build_dir do
			clean_build_directory "$build_dir"
		done
		;;
	*)
		usage >&2
		exit 1
		;;
esac
