# OpenForkMeasure

OpenForkMeasure is an independent fork of [Open Sound Meter](https://github.com/psmokotnin/osm), the cross-platform sound-system measurement application created by Pavel Smokotnin.

- Original author: Pavel Smokotnin
- Fork maintainer: speedy3wk

## Platforms

- macOS: CoreAudio with OpenGL or Metal
- Windows: WASAPI, with optional ASIO SDK support
- Linux: ALSA
- iOS/iPadOS: AudioSession with Metal

The macOS Apple Silicon OpenGL and Metal configurations are locally validated. Windows, Linux, and iOS are represented in CMake and checked by CI as the project evolves.

## Build

Requirements: CMake 3.24+, Ninja, a C++17 compiler, and Qt 6.8 or newer.

The Qt installation must include Qt Quick, Quick Controls, and Qt Quick Effects.
With Homebrew on macOS, install the dependencies with
`brew install cmake ninja qtbase qtdeclarative`.
Qt 5 and the Qt5Compat module are not required or supported.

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

Select Metal on Apple platforms with:

```sh
cmake -S . -B build-metal -G Ninja \
	-DCMAKE_PREFIX_PATH=/path/to/Qt \
	-DOPENFORKMEASURE_GRAPHICS_BACKEND=METAL
```

On Apple platforms Metal is the default; pass `-DOPENFORKMEASURE_GRAPHICS_BACKEND=OPENGL` to select OpenGL. On Windows, set `OPENFORKMEASURE_ASIO_SDK_ROOT` to enable optional ASIO support.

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
