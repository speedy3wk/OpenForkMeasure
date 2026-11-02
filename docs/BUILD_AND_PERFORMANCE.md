# Build and performance baseline

## Supported build matrix

| Platform | Audio | Graphics | Validation |
| --- | --- | --- | --- |
| macOS | CoreAudio | Metal (default), OpenGL | Local build and launch |
| Windows | WASAPI, optional ASIO | OpenGL | CI compile and tests |
| Linux | ALSA | OpenGL | CI compile and tests |
| iOS/iPadOS | AudioSession | Metal | CI compile without signing |

CMake is the only supported build system. Qt 6.8 or newer is required for
building and running the application. Qt 5 support has been removed.
Cursor shadows use native `QtQuick.Effects.MultiEffect`; Qt5Compat is not needed.
The Qt 6-only configuration was built and its regression suite passed with
both Metal and OpenGL on macOS/Qt 6.12. The native cursor effect was visually
checked in both light and dark themes with Metal.
The deployment bundle also launched and contained Qt Quick Effects but no
Qt5Compat module. However, Homebrew `macdeployqt` reported unresolved framework
paths for additional modules such as QtPdf and Qt3D during packaging. A
successful local launch does not certify that archive for distribution.

Desktop CI covers Qt 6.8.3 and 6.12.0. Metal, iOS, and sanitizer jobs use
Qt 6.12.0. macOS and iOS jobs explicitly select Xcode 26.3 rather than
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

Numeric meter settings now retain integration time (including Leq duration)
and peak hold. The numeric grid follows its chart's settings group instead
of capturing it only during component creation. A native close/restart test
confirmed restoration of Fast integration, enabled peak hold, and a 30-minute
Leq duration.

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

Distribute `build-metal/deploy/OpenForkMeasure-macOS.zip`. The archive contains the required Qt 6 frameworks, platform plug-ins, and QML modules, including Qt Quick Effects. A public release still requires Developer ID signing and Apple notarization to avoid Gatekeeper warnings.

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
