# Build and performance baseline

## Supported build matrix

| Platform | Audio | Graphics | Validation |
| --- | --- | --- | --- |
| macOS | CoreAudio | Metal (default), OpenGL | Local build and launch |
| Windows | WASAPI, optional ASIO | OpenGL | CI compile and tests |
| Linux | ALSA | OpenGL | CI compile and tests |
| iOS/iPadOS | AudioSession | Metal | CI compile without signing |

CMake is the only supported build system. Qt 5.15 and Qt 6.8 or newer are accepted by CMake; Qt 6 is the runtime and release target.

## Portable macOS bundle

The application bundle produced by the normal build is for local development and may reference the Qt installation used to build it. Do not copy that bundle to another Mac.

Create a self-contained, ad-hoc-signed bundle and transfer-safe ZIP with:

```sh
cmake --build build-metal --target OpenForkMeasureDeploy
```

Distribute `build-metal/deploy/OpenForkMeasure-macOS.zip`. The archive contains the required Qt frameworks, platform plug-ins, and QML modules, including `Qt5Compat.GraphicalEffects`. A public release still requires Developer ID signing and Apple notarization to avoid Gatekeeper warnings.

## Startup profiling

Set `OPENFORKMEASURE_PROFILE_STARTUP=1` to log elapsed time until QML is loaded and until the first frame is presented.

Measurements on an Apple M1 MacBook Pro with Qt 6.11.1 Release builds:

| Backend | QML loaded | First frame |
| --- | ---: | ---: |
| OpenGL | 879 ms | 1124 ms |
| Metal | 664 ms | 914 ms |

Metal was approximately 24% faster to load QML and 19% faster to present the first frame in this run, so it is the default on Apple platforms. OpenGL remains selectable and is the default elsewhere.

The earlier unoptimized CMake prototype had no `CMAKE_BUILD_TYPE`; single-config builds now default to `RelWithDebInfo`. Release measurements use `-DCMAKE_BUILD_TYPE=Release`.

These figures are regression baselines, not universal performance guarantees. Compare like-for-like build types and hardware when investigating rendering changes.
