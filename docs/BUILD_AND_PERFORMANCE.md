# Build and performance baseline

## Supported build matrix

| Platform | Audio | Graphics | Validation |
| --- | --- | --- | --- |
| macOS | CoreAudio | Metal (default), OpenGL | Local build and launch |
| Windows | WASAPI, optional ASIO | OpenGL | CI compile and tests |
| Linux | ALSA | OpenGL | CI compile and tests |
| iOS/iPadOS | AudioSession | Metal | CI compile without signing |

CMake is the only supported build system. Qt 5.15 and Qt 6.8 or newer are accepted by CMake; Qt 6 is the runtime and release target.

Desktop CI covers Qt 6.8.3 and 6.12.0. Metal, iOS, and sanitizer jobs use
Qt 6.12.0. The Qt 5.15.2 compile/test compatibility job uses an Intel runner
to match its `clang_64` binaries; it does not certify the Qt 6 QML runtime
on Qt 5. Qt 6 macOS and iOS jobs explicitly select Xcode 26.3 rather than
relying on the runner default. Metal and iOS jobs also download and verify
the Metal toolchain.
Workflow changes were checked locally with `actionlint`; successful hosted
execution must still be confirmed after pushing.

## Qt 6.12 macOS validation

The Metal build was compiled and launched with Qt 6.12.0 and Xcode 27.2 on
Apple M1. All 16 Qt regression-test results passed.

The native GUI walkthrough covered rendering all 13 chart types (including
experimental types), measurement properties, generator settings with output
disabled, filter and equalizer source creation/removal, numeric meters,
light/dark themes, calculator, About, shortcuts, remote settings, and the
single/double/three-chart layouts. Calculator layout and vertical scrolling
were also checked at the minimum 768 x 540 window size.

A project containing Measurement, Equalizer, and Filter sources was saved,
the workspace reset, and the project reopened through the native file dialog.
Its subsequent clean-close autosave was byte-identical to the saved project.
The original measurement-only project was restored afterwards. Generator
output selection was switched from BlackHole to built-in speakers and back
with output disabled. Only one input device was available, so input-device
switching and physical device disconnection were not exercised.

A clean rebuild after replacing legacy `Q_ENUMS` declarations with `Q_ENUM`
completed with one compiler warning: `MTLGPUFamilyMac2` is deprecated in the
macOS 27 SDK. This capability check is retained for older Intel Metal devices;
replacing it with Apple's suggested Apple-family check alone would change
their backend selection. No warning suppression was added. CMake's optional
`WrapVulkanHeaders` discovery message does not block the Metal backend.

This is a rendering and interaction smoke test, not a complete feature
certification. Audio-output accuracy, calibrated SPL, remote communication
between devices, other project/source types, import/export formats, and other
operating systems still need separate end-to-end validation. A saved unavailable audio-device
identifier can produce an `audio device not present` startup warning; select
the intended local device before taking measurements.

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
