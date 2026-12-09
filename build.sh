#!/bin/sh
set -eu

repo_dir=$(cd "$(dirname "$0")" && pwd)
cd "$repo_dir"

host_os=$(uname -s)
host_arch=$(uname -m)
mode=${1:-local}
[ "$#" -eq 0 ] || shift

fail() {
	printf 'Error: %s\n' "$*" >&2
	exit 1
}

usage() {
	cat <<'EOF'
Usage: ./build.sh <command> [arguments]

Build (one Release tree per platform, build-<preset>, that is developed,
tested and packaged):
  local              Build for this Mac or Linux host (default)
  macos [metal|opengl]
                     Build the macOS app (Metal by default)
  linux              Build the Linux app (Linux host only)
  ios [--xcode] [team-id]
                     Build the iOS app and IPA (unsigned by default; pass a team ID
                     or set OFM_IOS_TEAM_ID for automatic signing; --xcode only
                     configures and opens the Xcode project; macOS host only)
  android            Build the arm64 Android APK (macOS or Linux x86_64 host)

Test:
  test [ctest args]
                     Build and run the native tests; extra arguments go to CTest
  sanitize [ctest args]
                     Build and run the tests with ASan/UBSan (macOS or Linux)

Package (from the build tree without recompiling, written to build-<preset>/deploy):
  deploy             All packages of this host (macOS: ZIP; Linux: AppImage
                     and Flatpak)
  appimage           Linux AppImage only
  flatpak            Linux Flatpak bundle only

  clean              Remove the CMake build directories
  help               Show this help

Mobile builds use existing installations. See docs/DEVELOPMENT.md for paths
and environment variables. OFM_PACKAGE_VERSION overrides the package version
in file names (default: the project version).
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
	case "$(uname -s)-$(uname -m)" in
		Darwin-*|Linux-x86_64) ;;
		Linux-*) fail "Android builds on Linux require an x86_64 host; the Android NDK and SDK tools have no stable Linux arm64 release." ;;
		*) fail "Android builds require a macOS or Linux x86_64 host." ;;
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
	shift
	cmake --preset "$preset"
	cmake --build --preset "$preset" --target OpenForkMeasureTests --parallel
	ctest --preset "$preset" "$@"
}

package_version() {
	if [ -n "${OFM_PACKAGE_VERSION:-}" ]; then
		printf '%s\n' "$OFM_PACKAGE_VERSION"
	else
		sed -n 's/^project(OpenForkMeasure VERSION \([0-9.]*\).*/\1/p' "$repo_dir/CMakeLists.txt"
	fi
}

native_preset() {
	case "$host_os" in
		Darwin) preset=macos ;;
		Linux) preset=linux ;;
		*) fail "Use build.bat on Windows." ;;
	esac
	printf '%s\n' "$preset"
}

package_arch() {
	case "$host_arch" in
		aarch64|arm64) [ "$host_os" = Darwin ] && printf 'arm64\n' || printf 'aarch64\n' ;;
		*) printf '%s\n' "$host_arch" ;;
	esac
}

deploy_macos() {
	[ "$host_os" = Darwin ] || fail "macOS packages require macOS."
	require_command cmake
	require_command ninja
	setup_native_qt_prefix
	build_app macos OpenForkMeasureDeploy
	deploy="$repo_dir/build-macos/deploy"
	package="$deploy/OpenForkMeasure-$(package_version)-macos-$(package_arch).zip"
	rm -f "$deploy"/OpenForkMeasure-*-macos-*.zip
	mv "$deploy/OpenForkMeasure-macOS.zip" "$package"
	printf 'macOS ZIP: %s\n' "$package"
}

prepare_linux_package() {
	[ "$host_os" = Linux ] || fail "Linux packages require Linux."
	require_command cmake
	require_command ninja
	setup_native_qt_prefix
	build_app linux OpenForkMeasure
	mkdir -p "$repo_dir/build-linux/deploy"
}

package_appimage() {
	appimage="$repo_dir/build-linux/deploy/OpenForkMeasure-$(package_version)-linux-$(package_arch).AppImage"
	rm -f "$repo_dir"/build-linux/deploy/OpenForkMeasure-*.AppImage
	"$repo_dir/scripts/package-linux.sh" appimage "$repo_dir/build-linux" "$appimage"
	printf 'AppImage: %s\n' "$appimage"
}

package_flatpak() {
	OFM_LINUX_BUILD="$repo_dir/build-linux" "$repo_dir/scripts/build-flatpak.sh"
}

package_ios() {
	app="$OFM_IOS_BUILD/Release-iphoneos/OpenForkMeasure.app"
	deploy="$OFM_IOS_BUILD/deploy"
	if [ -n "${1:-}" ]; then
		suffix=''
		label='Signed iOS IPA'
	else
		suffix='-unsigned'
		label='Unsigned iOS IPA'
	fi
	ipa="$deploy/OpenForkMeasure-$(package_version)-ios-arm64$suffix.ipa"
	[ -d "$app" ] || fail "iOS app not found at $app."
	require_command zip
	stage=$(mktemp -d)
	mkdir -p "$stage/Payload" "$deploy"
	cp -R "$app" "$stage/Payload/"
	rm -f "$deploy"/OpenForkMeasure-*-ios-*.ipa
	(cd "$stage" && zip -qry "$ipa" Payload)
	rm -rf "$stage"
	printf '%s: %s\n' "$label" "$ipa"
}

run_ios() {
	open_xcode=0
	team_id=${OFM_IOS_TEAM_ID:-}
	while [ "$#" -gt 0 ]; do
		case "$1" in
			--xcode)
				open_xcode=1
				;;
			-*)
				fail "Unknown iOS option: $1"
				;;
			*)
				[ -z "${team_arg:-}" ] || fail "Too many arguments."
				team_arg=$1
				team_id=$1
				;;
		esac
		shift
	done

	setup_ios
	set -- --preset ios
	if [ -n "$team_id" ]; then
		set -- "$@" \
			-DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=YES \
			-DCMAKE_XCODE_ATTRIBUTE_CODE_SIGN_STYLE=Automatic \
			"-DCMAKE_XCODE_ATTRIBUTE_DEVELOPMENT_TEAM=$team_id"
	else
		set -- "$@" \
			-DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO \
			-DCMAKE_XCODE_ATTRIBUTE_DEVELOPMENT_TEAM=
	fi
	if [ -n "${OFM_IOS_BUNDLE_ID:-}" ]; then
		set -- "$@" "-DOPENFORKMEASURE_BUNDLE_IDENTIFIER=$OFM_IOS_BUNDLE_ID"
	else
		set -- "$@" -DOPENFORKMEASURE_BUNDLE_IDENTIFIER=io.github.speedy3wk.OpenForkMeasure
	fi

	cmake "$@"
	if [ "$open_xcode" -eq 1 ]; then
		project="$OFM_IOS_BUILD/OpenForkMeasure.xcodeproj"
		printf 'Xcode project: %s\n' "$project"
		open "$project"
		return
	fi

	if [ -n "$team_id" ]; then
		cmake --build --preset ios --target OpenForkMeasure --parallel -- -allowProvisioningUpdates
	else
		cmake --build --preset ios --target OpenForkMeasure --parallel
	fi
	package_ios "$team_id"
}

package_android() {
	outputs="$OFM_ANDROID_BUILD/android-build/build/outputs/apk/release"
	deploy="$OFM_ANDROID_BUILD/deploy"
	case "${QT_ANDROID_SIGN_APK:-OFF}" in
		ON|on|1|TRUE|true) pattern='*-signed.apk' suffix='' ;;
		*) pattern='*-unsigned.apk' suffix='-unsigned' ;;
	esac
	apk=$(find "$outputs" -maxdepth 1 -type f -name "$pattern" | head -n 1)
	[ -n "$apk" ] || fail "Android APK ($pattern) not found under $outputs."
	mkdir -p "$deploy"
	rm -f "$deploy"/OpenForkMeasure-*-android-*.apk
	package="$deploy/OpenForkMeasure-$(package_version)-android-arm64$suffix.apk"
	cp "$apk" "$package"
	printf 'Android APK: %s\n' "$package"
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
	macos|ios|test|sanitize) ;;
	*) [ "$#" -eq 0 ] || fail "Too many arguments." ;;
esac

case "$mode" in
	macos)
		[ "$#" -le 1 ] || fail "Too many arguments."
		[ "$host_os" = Darwin ] || fail "macOS builds require macOS."
		require_command cmake
		require_command ninja
		setup_native_qt_prefix
		case "${1:-metal}" in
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
		build_app "$(native_preset)" OpenForkMeasure
		;;
	ios)
		run_ios "$@"
		;;
	android)
		setup_android
		build_app android apk
		package_android
		;;
	test)
		require_command cmake
		require_command ninja
		setup_native_qt_prefix
		run_tests "$(native_preset)" "$@"
		;;
	sanitize)
		case "$host_os" in
			Darwin|Linux) ;;
			*) fail "Sanitizer builds require macOS or Linux." ;;
		esac
		require_command cmake
		require_command ninja
		setup_native_qt_prefix
		run_tests sanitizers "$@"
		;;
	deploy)
		case "$host_os" in
			Darwin) deploy_macos ;;
			Linux)
				require_command flatpak
				require_command flatpak-builder
				prepare_linux_package
				package_appimage
				package_flatpak
				;;
			*) fail "Use build.bat deploy on Windows." ;;
		esac
		;;
	appimage)
		prepare_linux_package
		package_appimage
		;;
	flatpak)
		require_command flatpak
		require_command flatpak-builder
		prepare_linux_package
		package_flatpak
		;;
	clean)
		ios_build=${OFM_IOS_BUILD:-"$repo_dir/build-ios"}
		android_build=${OFM_ANDROID_BUILD:-"$repo_dir/build-android"}

		set -- \
			"$repo_dir/build-macos" \
			"$repo_dir/build-macos-opengl" \
			"$repo_dir/build-linux" \
			"$repo_dir/build-sanitizers" \
			"$ios_build" \
			"$android_build"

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
