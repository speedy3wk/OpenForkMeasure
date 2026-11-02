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

## Sound-level workspace: initial foundation

Open **View > Sound level & protocol** (also available from the side drawer).
Each invocation opens an independent window; **New window** opens another view
of the same local jobs without opening another audio stream. Create draft jobs,
select a provisional assessment profile, and document local Measurement sources
and microphone/interface/calibrator identification for their measurement points.
Job creation, point creation and draft archival are journalled in the same
SQLite transaction as their metadata. Archived drafts remain available read-only.

**Prepare measurement** creates a separate individual session with immutable
copies of the current rule profile and all point/chain descriptions. It never
copies another session's field checks or acceptance. A preparation does not
open an audio stream or start recording. Preparations may be cancelled with a
reason; their snapshots and observations remain retained. Cancel outstanding
preparations before archiving the parent draft.

The preparation UI can document an **external pre-check observation** performed
after that individual preparation was created. It requires the chain's
calibrator identification, actual observation start time with UTC offset, operator,
reference/observed SPL, frequency, duration, observed stability range and an
external instrument protocol reference. These are manually transcribed values:
the whole stated observation interval must have elapsed before recording it.
These entries are not a minimum-duration acceptance test:
the software has not captured their samples, verified the external evidence,
applied an adjustment, or evaluated a normative tolerance. The result remains
**unassessed**, and the post-check remains missing. Do not enter a theoretical
or earlier measurement's check as if it were performed for this session.
Corrections append a new revision linked to the previous observation and require
a reason; originals are not overwritten. Cross-session correction links are rejected.

The database is separate from project/autosave files, under the application's
platform-specific data directory at `soundlevel/workspace.sqlite`. A project
export does **not** include these drafts. Source UUIDs and a setup snapshot are
retained, not a live/locked measurement-chain association. Unsupported future
schema versions are rejected rather than overwritten. SQLite uses foreign keys,
WAL and FULL synchronous commits; this is not a power-loss certification or a
tamper-proof evidence archive.

All four starter profile families are explicitly **unvalidated** and contain
no regulatory limit tables. Referenced public pages are research pointers, not
proof that a complete normative method is implemented.
Hardware descriptions are not certificates. Every future measurement session
will require its own documented pre/post checks according to the applicable
procedure; a reusable hardware profile never replaces those checks.

The independent sample-energy accumulator integrates all finite input samples
with compensated summation, calibrated pressure scaling, sampled absolute peak,
duration and clipping/invalid-sample counters. It is not connected to acquisition
or the existing Numeric chart. It does not implement frequency/time weighting,
intersample peak detection, or IEC instrument-class validation.

This is a **setup preview, not a measurement recorder**. The acquisition worker,
captured pre/post-check and measurement lifecycle, durable time-series/audio archive, calibrated weighted
metrics, scheduling/recovery, PDF reports, browser access, roles and alarms are
still pending. No recording, DIN compliance, instrument class or authority
acceptance is claimed. Do not use this preview as a regulatory measurement log.

Build with `-DOPENFORKMEASURE_BUILD_TESTS=ON`, then run
`ctest --test-dir <build-directory> --output-on-failure`.
The sound-level tests cover analytic sample integration and block invariance,
metadata restart persistence, profile snapshots, invalid inputs, archival,
concurrent views, schema rejection, storage errors and journal rollback.
Session tests additionally cover migration from draft schema 1 to schema 2,
per-session snapshot isolation, non-reuse of checks, observation provenance and
numeric validation, cancellation, correction history and transaction rollback.
An offscreen QML integration test exercises the actual preparation and external
observation dialogs against a temporary SQLite workspace.
SQLite driver deployment must also be verified for distributable bundles.
The native macOS preview was checked with two shared windows, job/point creation,
archival, clean application shutdown and restart persistence. The minimum-size
layout was checked in light and dark themes. These checks do not replace the
planned Windows, acquisition, long-duration or metrological acceptance tests.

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
