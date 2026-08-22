# SoundMeter

Local, independent development fork of a cross-platform sound-system measurement application.

## Platforms

- macOS: CoreAudio with OpenGL or Metal
- Windows: WASAPI, with optional ASIO SDK support
- Linux: ALSA
- iOS/iPadOS: AudioSession with Metal

The macOS Apple Silicon OpenGL and Metal configurations are locally validated. Windows, Linux, and iOS are represented in CMake and checked by CI as the project evolves.

## Build

Requirements: CMake 3.24+, Ninja, a C++17 compiler, and Qt 6.8 or newer.

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Select Metal on Apple platforms with:

```sh
cmake -S . -B build-metal -G Ninja \
	-DCMAKE_PREFIX_PATH=/path/to/Qt \
	-DSOUNDMETER_GRAPHICS_BACKEND=METAL
```

On Apple platforms Metal is the default; pass `-DSOUNDMETER_GRAPHICS_BACKEND=OPENGL` to select OpenGL. On Windows, set `SOUNDMETER_ASIO_SDK_ROOT` to enable optional ASIO support.

## Diagnostics

Enable AddressSanitizer and UndefinedBehaviorSanitizer on Clang or GCC builds:

```sh
cmake -S . -B build-sanitized -G Ninja \
	-DSOUNDMETER_ENABLE_SANITIZERS=ON
cmake --build build-sanitized --target tst_math
ctest --test-dir build-sanitized --output-on-failure
```

See `tests/README.md` for the current DSP regression coverage.

## License

GPL-3.0. See `LICENSE` and the copyright notices retained in source files.
