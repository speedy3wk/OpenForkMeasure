# OpenForkMeasure

OpenForkMeasure is an independent fork of [Open Sound Meter](https://github.com/psmokotnin/osm), the cross-platform sound-system measurement application created by Pavel Smokotnin.

- Original author: Pavel Smokotnin
- Fork maintainer: speedy3wk

## Platforms

- macOS: CoreAudio with OpenGL or Metal
- Windows: WASAPI, with optional ASIO SDK support
- Linux: ALSA
- iOS/iPadOS: AudioSession with Metal
- Android 10 (API 29) or newer: Oboe/AAudio with OpenGL, landscape only

The macOS Apple Silicon OpenGL and Metal configurations are locally validated. Windows, Linux, and iOS are represented in CMake and checked by CI as the project evolves. Android builds locally and was exercised on an API 35 emulator without host audio; real devices and audio interfaces have not been validated yet.

## Build

Requirements: CMake 3.24+, Ninja, a C++17 compiler, Qt 6.8 or newer, and a
maintained OpenSSL release (3.5 or newer) for automatic remote TLS identities.

The Qt installation must include Qt Quick, Quick Controls, and Qt Quick Effects.
With Homebrew on macOS, install the dependencies with
`brew install cmake ninja qtbase qtdeclarative openssl`.
Qt 5 and the Qt5Compat module are not required or supported.
Use `-DOPENSSL_ROOT_DIR=/path/to/openssl` for a non-system installation.
Keep the upstream OpenSSL license with that installation; the bootstrap below
installs it under `share/licenses/OpenSSL`. For a shared Windows installation,
add its `bin` directory to `PATH`; for a custom Linux installation, make its
`lib` directory available through `LD_LIBRARY_PATH` when running tests/the app.
An iOS build requires an iOS-targeted static OpenSSL library, not the macOS
Homebrew library. CI builds the verified OpenSSL 3.5 LTS sources using
[`cmake/BuildOpenSSL.cmake`](cmake/BuildOpenSSL.cmake).

The default macOS Metal build also requires full Xcode, not just Command Line
Tools. Open Xcode once to complete setup, then select its developer directory
with `sudo xcode-select --switch /Applications/Xcode.app/Contents/Developer`.
If needed, install the Metal toolchain with
`xcodebuild -downloadComponent MetalToolchain`. Verify that both
`xcrun --find metal` and `xcrun --find metallib` succeed before building.

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The `all_qmllint` build target checks the QML modules. CI requires it to pass
without warnings, including unused imports.

Select Metal on Apple platforms with:

```sh
cmake -S . -B build-metal -G Ninja \
	-DCMAKE_PREFIX_PATH=/path/to/Qt \
	-DOPENFORKMEASURE_GRAPHICS_BACKEND=METAL
```

On Apple platforms Metal is the default; pass `-DOPENFORKMEASURE_GRAPHICS_BACKEND=OPENGL` to select OpenGL. On Windows, set `OPENFORKMEASURE_ASIO_SDK_ROOT` to enable optional ASIO support.

Android requires Qt for Android, the Android SDK/NDK, a desktop Qt as host
tools, and shared Android OpenSSL libraries named `libcrypto_3.so` and
`libssl_3.so`. Oboe is downloaded and checksum-verified during configuration.
See [Android build](docs/BUILD_AND_PERFORMANCE.md#android-build) for the
OpenSSL bootstrap and the APK build.

## Diagnostics

Enable AddressSanitizer and UndefinedBehaviorSanitizer on Clang or GCC builds:

```sh
cmake -S . -B build-sanitized -G Ninja \
	-DOPENFORKMEASURE_ENABLE_SANITIZERS=ON
cmake --build build-sanitized --target tst_math
ctest --test-dir build-sanitized --output-on-failure
```

See `tests/README.md` for the current DSP regression coverage.

## Documentation

Fork-specific technical documentation is indexed in [docs/README.md](docs/README.md).

## License

GPL-3.0-or-later. See `LICENSE` and the original copyright notices retained in source files.
