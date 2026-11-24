# Developer guide

This guide covers building, testing and the conventions every change must
follow. Feature behavior is documented in [README.md](README.md); the build
matrix, CI and performance notes are in
[BUILD_AND_PERFORMANCE.md](BUILD_AND_PERFORMANCE.md). AI coding agents also
follow [AGENTS.md](../AGENTS.md).

## Requirements

- CMake 3.24+, Ninja and a C++17 compiler
- Qt 6.8 or newer with Qt Quick, Quick Controls and Qt Quick Effects
  (Qt 5 and Qt5Compat are not supported) and the Qt Linguist tools
  (`Qt6LinguistTools`: `lupdate`, `lrelease`)
- A maintained OpenSSL release, 3.5 or newer, for remote TLS identities

With Homebrew on macOS: `brew install cmake ninja qtbase qtdeclarative qttools openssl`.

### OpenSSL

Use `-DOPENSSL_ROOT_DIR=/path/to/openssl` for a non-system installation and
keep the upstream OpenSSL license with it. The bootstrap script
[`cmake/BuildOpenSSL.cmake`](../cmake/BuildOpenSSL.cmake) builds the verified
OpenSSL 3.5 LTS sources and installs the license under `share/licenses/OpenSSL`.
For a shared Windows installation, add its `bin` directory to `PATH`; for a
custom Linux installation, add its `lib` directory to `LD_LIBRARY_PATH` when
running tests or the app. iOS needs an iOS-targeted static OpenSSL library,
not the macOS Homebrew library.

### Metal on Apple platforms

Metal is the default on macOS and iOS and requires full Xcode, not just the
Command Line Tools. Open Xcode once, then select it with
`sudo xcode-select --switch /Applications/Xcode.app/Contents/Developer`.
If needed, run `xcodebuild -downloadComponent MetalToolchain`. Both
`xcrun --find metal` and `xcrun --find metallib` must succeed.

## Build and test

The checked-in [CMakePresets.json](../CMakePresets.json) provides per-platform
configurations. The wrappers are the simplest way to build:

```sh
./build.sh                 # native macOS or Linux build
./build.sh macos opengl    # optional macOS OpenGL build
./build.sh ios             # unsigned iOS build; macOS and Xcode required
./build.sh android         # arm64 APK; macOS or Linux host
./build.sh test            # native tests
./build.sh deploy          # self-contained macOS ZIP
./build.sh --help
```

On Windows, run `build.bat` or `build.bat test` from Command Prompt. It uses
the Visual Studio 2022 x64 generator. Set `OFM_QT_PREFIX` if CMake cannot find
the native Qt kit; set `OPENSSL_ROOT_DIR` for a non-system OpenSSL install.

The cross-build wrappers use existing installations; they do not install Qt,
the Android SDK/NDK, Xcode or Visual Studio. By default, cross-build kits and
outputs are located under `~/ofm-cross`:

| Variable | Default or purpose |
| --- | --- |
| `OFM_CROSS_ROOT` | `~/ofm-cross`, root for cross-build kits and outputs |
| `OFM_QT_VERSION_ROOT` | Newest version directory under `$OFM_CROSS_ROOT/Qt` |
| `OFM_QT_IOS_ROOT`, `OFM_QT_ANDROID_ROOT` | iOS or Android Qt kit; inferred from the Qt version root |
| `OFM_QT_HOST_ROOT` | Desktop Qt host tools for a cross-build; inferred from the host OS |
| `OFM_IOS_BUILD`, `OFM_ANDROID_BUILD` | Cross-build output directories, `build-ios` and `build-android` in the workspace |
| `ANDROID_SDK_ROOT`, `ANDROID_NDK_ROOT` | Android SDK/NDK; inferred from `ANDROID_HOME` and the SDK's newest NDK |
| `OFM_OPENSSL_IOS_ROOT`, `OFM_OPENSSL_ANDROID_ROOT` | Platform-specific OpenSSL installs under `OFM_CROSS_ROOT` |

Use `OFM_QT_PREFIX` to add a native desktop Qt installation to
`CMAKE_PREFIX_PATH`. The Android build requires API 29 or newer and shared
OpenSSL libraries named `libcrypto_3.so` and `libssl_3.so`. The iOS build
requires static iOS OpenSSL, Xcode and the Metal toolchain. Missing
prerequisites produce a targeted error; only the prerequisites of the requested
target are checked.

For direct CMake builds or CI-equivalent commands:

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt
cmake --build build --parallel
cmake --build build --target OpenForkMeasureTests --parallel
ctest --test-dir build --output-on-failure
cmake --build build --target all_qmllint
```

`OpenForkMeasureTests` builds every test executable; build it before running
the complete CTest suite. Test coverage and opt-in hardware tests are
described in [tests/README.md](../tests/README.md).

Build options:

| Option | Effect |
| --- | --- |
| `-DOPENFORKMEASURE_GRAPHICS_BACKEND=METAL` / `OPENGL` | Select the chart renderer on Apple platforms (Metal is the default) |
| `-DOPENFORKMEASURE_ASIO_SDK_ROOT=/path` | Enable optional ASIO support on Windows |
| `-DOPENFORKMEASURE_ENABLE_SANITIZERS=ON` | AddressSanitizer and UndefinedBehaviorSanitizer (Clang/GCC) |

Android also requires Qt for Android, the Android SDK/NDK and a desktop Qt as
host tools; see [Android build](BUILD_AND_PERFORMANCE.md#android-build).

### Distributable packages

`scripts/collect-packages.sh` copies the newest distributable package of each
platform build into the git-ignored `packages/` directory, with uniform names
(`OpenForkMeasure-<version>-<platform>.<ext>`) and a `MANIFEST.txt` listing
build time and SHA-256. It only collects; build the packages first:

| Platform | Package | Produced by |
| --- | --- | --- |
| macOS | `.zip` with a self-contained app bundle | target `OpenForkMeasureDeploy` |
| iOS | unsigned `.ipa` | Xcode build (`Release-iphoneos`) |
| Android | `.apk` (unsigned unless a keystore is configured) | target `apk` |
| Linux | `.tar.gz` of `cmake --install` (needs system Qt) | target `OpenForkMeasure` |
| Windows | zip passed via `OFM_WINDOWS_PACKAGE` | Windows build (MSVC, or llvm-mingw cross-build from macOS) |

Build directories default to `build/`, `build-ios`, `build-android` and a
Lima VM `ofm-linux`; the header of the script lists the environment variables
that override them. Only the Qt kits and the platform SDKs live under
`OFM_CROSS_ROOT`, so a cross-build leaves its output in the workspace where
`/build*/` already ignores it.

A native build prints the Qt kit it selected. On macOS the script prefers the
newest kit under `$OFM_CROSS_ROOT/Qt` over a system installation; set
`OFM_QT_PREFIX` to use a different one.

The CI workflow builds the same packages for `v*` tags and drafts a release.
Signing for every platform (local and via repository secrets) is described in
[Signing and distribution](SIGNING.md).

## Warning policy

The tree builds without compiler warnings under `-Wall -Wextra` on macOS,
iOS, Linux, Android and Windows (llvm-mingw), and `all_qmllint` reports no
findings. Keep it that way:

- Fix warnings with the supported replacement API; do not suppress them.
- Clang also enables `-Wshorten-64-to-32`, so a 64-bit count, sample position
  or offset is never narrowed implicitly. Convert explicitly
  (`static_cast<int>` for Qt model counts) only where the value is bounded.
- MSVC uses `/W4`.
- Third-party sources (Oboe, the ASIO SDK) are compiled with warnings off.
- In CI, compiler warnings are reported as annotations and in the job summary
  but do not fail the build; fix them anyway.
- [`.qmllint.ini`](../.qmllint.ini) sets `MaxWarnings=0` and treats unused
  imports as warnings. CI runs `all_qmllint` and fails on any finding.

## QML architecture

- Each directory under [`qml/`](../qml) is a static Qt 6 QML module,
  created by `openforkmeasure_add_qml_module` in
  [`qml/CMakeLists.txt`](../qml/CMakeLists.txt). New `.qml` files are picked
  up automatically; new module dependencies go into `DEPENDS`. Analysis and
  Measurements contain area-specific views, while Charts, Generator, Remote,
  Design and Elements provide shared UI functionality. Area modules depend
  on shared modules, not on the application shell.
- C++ types are registered declaratively in the `OpenForkMeasure` module
  (`QML_ELEMENT`, `QML_NAMED_ELEMENT`, `QML_UNCREATABLE`); add their headers
  to the `qt_add_qml_module(OpenForkMeasureCore …)` source list in the root
  [`CMakeLists.txt`](../CMakeLists.txt). Do not use `qmlRegisterType`.
- Application services are typed singletons (`ApplicationSettings`,
  `Sources`, `GeneratorModel`, …) declared in
  [`qmlservices.h`](../src/common/qmlservices.h). Do not add context
  properties.
- Colors come from the semantic tokens in
  [`Theme.qml`](../qml/Design/Theme.qml); shared controls live in `Design`.
- Editors bound to a model keep their binding: bind `value`/`currentIndex` to
  the model and write back only from user signals
  (`FloatSpinBox.onValueModified`, `ComboBox.onActivated`), never from
  `on…Changed` or `Connections` that assign the bound property. Standalone
  draft fields assign `value = newValue` in `onValueModified`. `ColorPicker`
  instances bind `color` to the model and persist only `onColorEdited`.
- Size layout fill items independently of their content. A `SplitView` fill
  item whose implicit height follows its content, or a `Flow` that sets its
  `RowLayout` width, can feed back into a relayout loop; give them a fixed
  implicit/preferred size. Popups and dialogs are not children of layouts.

### Typed QML when touching a file

The QML compiler can only check and compile bindings whose types it knows.
Roughly half of the existing bindings are evaluated dynamically; typos there
only surface at runtime. Reduce this incrementally:
**whenever you edit a QML file, type the parts you touch.**

- Declare properties with their real type: `required property SpectrogramPlot
  dataObject`, not `property var dataObject` or `QtObject`.
- Give JavaScript functions parameter and return types:
  `function format(value: real): string`.
- In SpinBox `textFromValue`/`valueFromText` callbacks, use `locale: var`;
  Qt exposes locale values as an anonymous QML type, and annotating them as
  `Locale` causes a runtime coercion warning. Keep the other types concrete.
- Access members through an id or a typed property (`root.foo`), not through
  unqualified lookups from an outer scope.
- Use `required property` for delegate model data instead of `model.x`.
- Prefer typed C++ properties and `Q_INVOKABLE` functions over `QVariant`
  maps when a value crosses into QML.
- Do not re-erase a typed value through a `var` alias (`readonly property var
  workspace: backend`); keep the concrete type or use the singleton directly.
  When a dynamic container holds a stable object, type it once at the edge
  (`readonly property MeterPlot meter: dataObject.meter as MeterPlot`). Typed
  object properties become `null` when the object is destroyed, so bindings
  that can outlive it need `?.`/`??` guards.
- Expose C++ enums to QML with `Q_ENUM(Name)` (unqualified, or moc drops it)
  and, for gadgets, a `QML_FOREIGN_NAMESPACE` such as `InputOptions` or
  `LevelOptions`. Enum keys must start with an uppercase letter to be
  reachable from QML; write enum values, not combo-box indexes.

The workspace is the exception. Its jobs, measurements, points and checks stay
`QVariantMap` because the same data crosses SQLite, the worker IPC and the
remote JSON snapshot, and a typed hierarchy would make every new field more
expensive to add. QVariant-based compiler findings are fallbacks, not runtime
defects, and dynamic model boundaries need not be typed. Some findings reveal a
stable value that can be typed cleanly; inspect them individually. Do not add
adapters just to raise the compiler-coverage percentage. `scripts/qml-report.sh`
lists these findings separately.

[`SpectrogramProperties.qml`](../qml/Plot/SpectrogramProperties.qml) is the
reference example. To see what the compiler cannot handle in a file, run
`qmllint` with `--compiler info`; these findings are not part of the CI gate,
but a touched file should not gain new ones. Only claim performance gains
that were measured.

## Report translations

Report texts are translated with Qt Linguist catalogs, independent of the GUI
language: the report language is chosen per report and stored in its snapshot.

- English is the source language. Every report text is an English source string
  in [`measurementreport.cpp`](../src/report/measurementreport.cpp), written as
  `ctx.translate("report", "English text")` (context `report`; `%1` placeholders
  stay in the source and `.arg()` is called after translating). `lupdate`
  extracts `translate("report", …)` calls from any object, so no macro or alias
  option is needed.
- Assessment reasons are English sentences stored in snapshots. They are looked
  up as source texts when rendering and listed once in `AssessmentReasons`
  (`QT_TRANSLATE_NOOP`) so that `lupdate` extracts them. A new reason in
  `assessment.cpp` needs an entry there.
- `translations/report_<language>.ts` holds the translation of one language;
  `lrelease` compiles it into the resource `:/i18n/report_<language>.qm`.
  `report::Translator` loads that catalog without installing it, returns the
  source text for English and records source texts without a translation
  (`missing()`).
- `report::availableLanguages()` is `en` plus every shipped catalog, read from
  the resource listing. Workspace, remote client and remote host validate the
  requested language with it, and `WorkspaceProxy::reportLanguages` offers the
  `{code, name}` list (native language names) to the export sheet.
- Every target that renders reports calls
  `openforkmeasure_add_report_translations(<target>)` from
  [`cmake/ReportTranslations.cmake`](../cmake/ReportTranslations.cmake).

`cmake --build build --target update_translations` regenerates the catalogs from
`src/report` (`-no-obsolete`, no source locations, messages sorted); translate
the new `type="unfinished"` entries and commit the result. `tst_measurementreport`
fails if a catalog lacks a source text, keeps an obsolete one or has an
unfinished translation.

To add a language, create `translations/report_<language>.ts` with an empty
catalog element,

```xml
<?xml version="1.0" encoding="utf-8"?>
<!DOCTYPE TS>
<TS version="2.1" language="fr" sourcelanguage="en">
</TS>
```

re-run CMake, run `update_translations` and translate the entries. No code
changes are needed; the language appears in the export sheet with its native
name once `lrelease` has built the catalog.

## Keyboard shortcuts

All application shortcuts are defined once in
[`shortcutregistry.cpp`](../src/common/shortcutregistry.cpp) with an id,
title, group, scope (Global, Analysis or Measurements) and defaults. Prefer
`QKeySequence::StandardKey` defaults so each platform gets its native binding;
portable `Ctrl` maps to ⌘ on macOS. The registry rejects system-reserved
sequences and collisions within overlapping scopes, and stores user overrides.
Bind actions in QML through [`AppActions.qml`](../qml/AppActions.qml) with
`shortcut: root.sequence("id")`; menus show the current binding automatically.
Add new defaults to the collision test in
[`tst_shortcutregistry.cpp`](../tests/tst_shortcutregistry.cpp).

## Vocabulary

One word has one meaning. Use these terms in the UI, code, tests and docs.

| Term | Meaning | Code |
| --- | --- | --- |
| Mode | The app area, **Analysis** or **Measurements**; both share one acquisition and DSP pipeline | `measurementsMode`, shortcut scopes, `qml/Analysis`, `qml/Measurements` |
| Source | An entry of the source list: Input, Stored, Filter, Union, Windowing, Group, Equalizer, Meter, Remote item | `Abstract::Source`, `Source::*` |
| Input | The source type that captures a live audio input; its channels are the measurement channel and the reference channel | `InputSource`, `Meta::Input`, `InputOptions`, `remote::InputItem` |
| Profile | A catalog or custom assessment profile with limits, rules and instructions (the UI never says "procedure") | `profile`, `assessment::profileCatalog()` |
| Job | A measurement task: a profile plus its measurement points | `jobId`, `Workspace::createJob()` |
| Point | A named measurement point of a job (`jobPointId`); a measurement freezes its own copy (`measurementPointId`) | `jobPointId`, `measurementPointId` |
| Measurement | One individually prepared, calibrated and recorded run under a job, with a frozen profile and point snapshot | `measurementId`, `MeasurementWorkspace` |
| Preparation | The phase of a measurement before recording is requested | `prepareMeasurement()`, `SetupPane` |
| Recording | The running or finished capture of a measurement in the worker | `Recording` |
| Check, Capture | A guided calibration or location check; its captured audio (`captureId`) | `CapturedCheck`, `LocationCheck` |
| Workspace | The persistent store of jobs, measurements and profiles, plus its local/remote proxy | `workspace::Workspace`, `WorkspaceProxy` |
| Worker | The process that owns capture and recording | `worker::*` |
| Window | A GUI window: the main window, `MeasurementsWindow` and `AnalysisWindow`; the content of the Measurements mode is `MeasurementsView` | `qml/Measurements`, `qml/Analysis` |
| Windowing | The FFT window function, never a GUI window | `SourceWindowing`, `windowfunction.h` |
| Plot | The C++ data and rendering object of a chart type | `Chart::*Plot` |
| Chart | The QML container and layout of plots | `qml/Charts` |
| Layout | A saved arrangement of charts | `ViewLayout`, `LayoutSelector` |
| History navigator | The bar above a History timeline that shows the whole recording and the range the timeline shows | `HistoryNavigator` |
| Sheet / Dialog | A sheet edits or inspects; a dialog confirms or reports | `Design.Sheet`, `ModalDialog` |

Namespaces follow the responsibility directories below (`workspace`, `worker`,
`assessment`, `storage`, `report`, `math`, `audio`, `source`, `remote`, `app`,
`common`). New namespaces are lower case.

## Source layout

OpenForkMeasure is one application. Organize C++ code by responsibility, not
by whether a feature originated in Analyze or the Measurements UI:

| Directory | Responsibility |
| --- | --- |
| `src/math/` | Shared signal processing, calibration, energy intervals and level calculations |
| `src/source/` | The source list and the sources it holds (Input, Stored, Filter, …) consumed by the chart/meter pipeline, including archived timelines |
| `src/audio/` | Audio devices, input device, streams, playback and the shared `capture/` path |
| `src/storage/` | Archive integrity, persistence and read-only archive queries |
| `src/worker/` | Recording-process lifecycle, input transport and measurement coordination |
| `src/assessment/` | Metric catalog, assessment rules and profile definitions |
| `src/report/` | Reports, their templates and report translation lookup |
| `translations/` | Linguist catalogs of the report texts (`report_<language>.ts`) |
| `src/workspace/` | Jobs, points, frozen measurements and local/remote command routing |
| `src/model/` | Qt item models and QML-facing list models (source list model, meter table, target trace) |
| `src/common/` | Application services and shared boundary helpers, including the timeline JSON projection |
| `src/app/` | Startup: command line, single-instance guard and the shared service bootstrap for the windowed and headless entry points |

These are functional owners, not independent engines or a second app. Analysis,
Measurements, reports and Remote reuse the same processing and source contracts.
Keep numerical types independent of workspace maps and transport encoding;
convert at the UI/JSON boundary, not inside DSP or rendering.
The workspace and its proxy each span several implementation files of one class,
with no additional service or routing layer. Embedded report and catalog URLs,
persisted formats and C++ QML type names do not depend on file locations.

## Engineering rules

- **One pipeline.** Extend OpenForkMeasure's existing acquisition, DSP and
  recording code. Displays, recordings and reports reuse the same
  implementation; never build a parallel engine or a second capture path.
- **Timeline contract.** Sources publish immutable `EnergyTimeline` snapshots
  containing the sample rate and `EnergyInterval` sequence together. Consumers
  retain that snapshot; render synchronization never mutates a source cache.
  `Source::timelineSnapshot()` is the source-facing API; do not introduce a
  second accessor that copies or exposes a mutable interval sequence.
  `timelineintervaljson` is the projection shared by observation,
  archived report timelines and remote transport. Sample positions/counts are
  decimal strings, energies are linear full-scale squared sums; seconds are
  derived labels, never an input for reconstructing sample positions or energy.
  Keep invalid-sample counts distinct from display validity: an interrupted
  bucket or unavailable curve must not gain invalid samples or become
  drawable on a round trip.
  Display buckets are not complete raw intervals or profile-assessment evidence.
- **Clock windows.** Clock-aligned Leq windows (live meters, capture and
  archive) use `math::ClockWindow` in `src/math/clockwindow.h`. A gap or clock
  discontinuity inside a window yields no value; invalid samples keep the
  value with `valid = false`. Do not add another window accumulator.
- **Recorded sources.** While a Measurement records, `Measurement` setters for
  level-relevant settings check its configuration guard. The recording Live
  view takes levels and profile values from the recording point and only peaks
  and live Leq meters from the recorded source.
- **Scientific correctness.** The scope is correct and efficient software.
  Hardware qualification, physical isolation and IEC class are out of scope;
  the app states its limits and reports list the user's equipment.
- **Calibration.** Use `math::Calibration` for the 140 dB SPL convention:
  `Pa/fullscale = 20e-6 * 10^((140 + gainDb) / 20)`, applied to raw recorder
  samples exactly once.
- **Bit-exact optimization.** Performance work must not change results: keep
  the order of floating-point operations, use no fast-math, FMA contraction or
  approximations, and prove equality against the previous implementation with
  a bitwise comparison before merging (see `tst_fouriertransform`). Hot
  per-sample paths such as `Measurement::Meters::add` cache stable pointers
  instead of looking up containers per sample.
- **Evidence is frozen.** Recordings snapshot their profile, points and
  settings; later edits never rewrite them. Until recording is requested, a
  preparation follows its source settings and each update is journaled.
- **Deletion is host-local.** Deleting measurements or archives is never
  exposed to remote clients, including authenticated controllers.
- **No pre-release compatibility.** Until the first release there are no
  migrations or compatibility layers for development formats; unsupported
  schemas are rejected.
- **Tests.** Add focused regression tests for behavior a change introduces or
  fixes, in the existing test files. Tests use synthetic data and temporary
  workspaces; never run deletion tests on copies of real workspaces.

## Documentation

Update the relevant document together with a behavior change:
user-visible behavior in [README.md](README.md), build and CI in
[BUILD_AND_PERFORMANCE.md](BUILD_AND_PERFORMANCE.md), test coverage in
[tests/README.md](../tests/README.md), and the feature summary in the
repository [README](../README.md).
