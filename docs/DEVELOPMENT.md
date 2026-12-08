# Developer guide

This guide covers building, testing and the conventions every change must
follow. Feature behavior is documented in [README.md](README.md); the build
matrix, CI and performance notes are in
[BUILD_AND_PERFORMANCE.md](BUILD_AND_PERFORMANCE.md). AI coding agents also
follow [AGENTS.md](../AGENTS.md).

## Requirements

- CMake 3.24+, Ninja and a C++17 compiler
- Qt 6.12 or newer (the minimum is also the reference version) with Qt Quick, Quick Controls and Qt Quick Effects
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

The checked-in [CMakePresets.json](../CMakePresets.json) provides one
consistent scheme. Each platform has one Release preset (`macos`, `linux`,
`windows-x64`, `windows-arm64`) and one build tree, `build-<preset>`, that is
developed in, tested and packaged, locally and in CI; packaging reuses the
built tree without recompiling. `macos-opengl`, `sanitizers` (Debug), `ios`
and `android` are single-purpose presets. The wrapper commands select the
action:

```sh
./build.sh                 # build for this Mac or Linux host
./build.sh macos opengl    # optional macOS OpenGL build
./build.sh ios             # unsigned iOS app and IPA; macOS and Xcode required
./build.sh android         # arm64 APK; macOS or Linux x86_64 host
./build.sh test            # native tests; extra arguments go to ctest (-R math)
./build.sh sanitize        # Debug ASan/UBSan tests in build-sanitizers
./build.sh deploy          # all packages of this host from the build tree
./build.sh --help
```

On native Ubuntu bootstrap the complete native
toolchain with:

```sh
scripts/setup-linux.sh --dry-run
scripts/setup-linux.sh
scripts/setup-linux.sh --doctor
./build.sh linux
./build.sh test
./build.sh deploy
```

The script supports x86_64 and ARM64 Ubuntu and installs the apt build/runtime
development dependencies, the pinned Qt 6.12 kit through `aqtinstall`, and the
project's verified OpenSSL 3.5.9 build under `~/ofm-linux`. `build.sh`
discovers those prefixes automatically. Set `OFM_LINUX_ROOT` to change the
installation root or `OFM_QT_PREFIX` / `OPENSSL_ROOT_DIR` for existing
installations. On older Ubuntu releases whose apt CMake is below 3.24, the
script installs a supported current CMake into its private virtual environment.
CMake 4.5 and newer use the install RPATH while linking the Linux application,
which avoids the Ninja generator's install-time RPATH relink restriction while
test executables retain their normal build RPATH.
`./build.sh deploy` builds every package of the host: the macOS ZIP on macOS,
the AppImage and the Flatpak bundle on Linux (`./build.sh appimage` and
`./build.sh flatpak` build one of them). Packages are made from the build
tree (`build-macos`, `build-linux`) and written to `<build-dir>/deploy` as
`OpenForkMeasure-<version>-<platform>-<arch>[-unsigned].<ext>`; both Linux
packages share the same `linuxdeploy` AppDir preparation. Linux deployment
uses `qmlimportscanner` to stage the QML modules imported by the application;
linuxdeploy collects the ELF dependencies. It then verifies that the bundled
OpenSSL libraries match the selected OpenSSL build. The desktop entry, icon
and AppStream metadata use the `io.github.speedy3wk.OpenForkMeasure` ID.
For AppImage, the same AppStream component is named
`OpenForkMeasure.appdata.xml` as expected by AppImage tooling.
`OFM_PACKAGE_VERSION` overrides the version in package file names (CI uses it
for untagged runs); otherwise the CMake project version is used.

On Windows, the native build uses Visual Studio 2026 MSVC with Ninja. From Command Prompt,
bootstrap a machine once and then check or build it:

```bat
build.bat setup
build.bat doctor
build.bat
build.bat test
build.bat deploy
```

`build.bat setup` detects the native Windows architecture and installs CMake,
Ninja, Python, Git, Inno Setup 6, the Visual Studio 2026 C++ Build Tools, the pinned Qt 6.12
MSVC kit and OpenSSL through vcpkg. Native x64 hosts receive the x64 kit and
Windows on ARM hosts receive the ARM64 kit. Visual Studio installation requires
an Administrator Command Prompt or PowerShell window. The script is idempotent;
installed prerequisites are reused. Toolchains are stored under
`%USERPROFILE%\ofm-windows` by default. Set `OFM_WINDOWS_ROOT` to move them or
`OFM_WINDOWS_ARCH=x64` / `arm64` to override detection. ARM64 setup also
installs the matching x64 Qt kit as host tools.
`build.bat deploy` brings the build tree up to date and runs `scripts/package-windows.ps1`, which
writes the portable ZIP and the Inno Setup installer
(`OpenForkMeasure-<version>-windows-<arch>[-setup].{zip,exe}`) to
`build-windows-<arch>\deploy`. The CI workflow uses the same script. With
`WINDOWS_CERTIFICATE_PFX` (base64 `.pfx`) and `WINDOWS_CERTIFICATE_PASSWORD`
set, the executable and installer are Authenticode-signed; `OFM_ISCC`
overrides the `ISCC.exe` location.

Set `OFM_QT_PREFIX`, `OFM_QT_HOST_ROOT`, `VCPKG_ROOT` and `OPENSSL_ROOT_DIR` to
use existing installations instead. `build.bat` discovers `vswhere`, loads
`VsDevCmd.bat` for the selected architecture and prepends the selected Qt and
OpenSSL runtime directories, so a Visual Studio Developer Command Prompt is not
required. An `OPENSSL_ROOT_DIR` without the runtime DLL for the selected
architecture is ignored in favor of the matching vcpkg installation. Use
`build.bat doctor` to diagnose missing or mismatched prerequisites. Native
MSVC builds run `windeployqt` after linking and copy the selected OpenSSL DLLs
beside `OpenForkMeasure.exe`, so the app can also be started directly from the
build directory after `build.bat` exits.

The mobile wrappers use existing installations; they do not install Qt,
the Android SDK/NDK, or Xcode. By default, mobile kits are located under
`~/ofm-cross`. For a reproducible local bootstrap, run:

```sh
scripts/setup-cross.sh --dry-run
scripts/setup-cross.sh
```

The script only installs and verifies the supported Qt 6.12 kits (macOS, iOS,
Android), the Android SDK/NDK and platform-specific OpenSSL builds under
`~/ofm-cross`. On a Linux x86_64 host it sets up Android only, with the desktop
Qt host tools (`gcc_64`) in the same tree; Linux arm64 cannot build Android
because the stable Android NDK and SDK build tools exist only for x86_64. Compilation remains in the existing wrappers:

```sh
./build.sh deploy
./build.sh ios
./build.sh android
scripts/collect-packages.sh
```

Use `--platforms` for a subset and `--dry-run` to inspect the bootstrap without
changing the machine. See `--help` for version and path overrides. Xcode, its
Metal toolchain and signing credentials remain external prerequisites.
Linux and Windows are built natively on their own hosts (`setup-linux.sh`,
`build.bat setup`); there is no desktop cross-build.

| Variable | Default or purpose |
| --- | --- |
| `OFM_CROSS_ROOT` | `~/ofm-cross`, root for the macOS, iOS and Android kits |
| `OFM_LINUX_ROOT` | `~/ofm-linux`, root for native Ubuntu dependencies |
| `OFM_QT_VERSION_ROOT` | Newest version directory under `$OFM_CROSS_ROOT/Qt` |
| `OFM_QT_IOS_ROOT`, `OFM_QT_ANDROID_ROOT` | Platform Qt kit; inferred from the Qt version root |
| `OFM_QT_HOST_ROOT` | Desktop Qt host tools for a mobile build; inferred from the host OS |
| `OFM_IOS_BUILD`, `OFM_ANDROID_BUILD` | Mobile build directories, `build-ios` and `build-android` in the workspace |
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
scripts/clang-format.sh --check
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

Every package command writes to `<build-dir>/deploy` with uniform names
(`OpenForkMeasure-<version>-<platform>-<arch>[-unsigned].<ext>`).
`scripts/collect-packages.sh` copies the packages found in the Release, iOS and
Android build directories, plus package files passed as arguments (for example
from another host), into the git-ignored `packages/` directory and writes a
`MANIFEST.txt` with build time and SHA-256. It only collects; build the
packages first:

| Platform | Package | Produced by |
| --- | --- | --- |
| macOS | `.zip` with a self-contained app bundle | `./build.sh deploy` (target `OpenForkMeasureDeploy`) |
| Linux | AppImage and `.flatpak` bundle | `./build.sh deploy`; shared AppDir preparation |
| Windows | portable `.zip` and Inno Setup `-setup.exe` | `build.bat deploy` |
| iOS | unsigned `.ipa` | `./build.sh ios` |
| Android | `.apk` (unsigned unless a keystore is configured) | `./build.sh android` |

Build directories are named after their preset: `build-macos`,
`build-macos-opengl`, `build-linux`, `build-sanitizers`,
`build-windows-<arch>`, `build-ios` and `build-android` in the
workspace; `OFM_IOS_BUILD` and `OFM_ANDROID_BUILD` override the mobile paths.
Workspace build outputs are covered by `/build*/` in `.gitignore`.
`./build.sh clean` and `build.bat clean` remove the build directories of their
host, including the paths selected through `OFM_IOS_BUILD` and
`OFM_ANDROID_BUILD`.

A native build prints the Qt kit it selected. On macOS the script prefers the
newest kit under `$OFM_CROSS_ROOT/Qt` over a system installation; set
`OFM_QT_PREFIX` to use a different one.

The CI workflow builds x64 and ARM64 packages for supported desktop platforms
(`v*` tags or a manual package run), plus Android APKs and unsigned iOS IPAs,
and drafts a release for tags. Unsigned mobile packages require signing before
installation on a device; see [Signing and distribution](SIGNING.md).

## Warning policy

The tree builds without compiler warnings under `-Wall -Wextra` on macOS,
iOS, Linux, Android and Windows, and `all_qmllint` reports no
findings. Keep it that way:

- Fix warnings with the supported replacement API; do not suppress them.
- Clang also enables `-Wshorten-64-to-32`, so a 64-bit count, sample position
  or offset is never narrowed implicitly. Convert explicitly
  (`static_cast<int>` for Qt model counts) only where the value is bounded.
- MSVC uses `/W4`.
- Qt and standard-library headers are treated as external by MSVC; project
  source files and project headers retain `/W4` diagnostics.
- Third-party sources (Oboe, the ASIO SDK) are compiled with warnings off.
- In CI, compiler warnings are reported as annotations and in the job summary
  but do not fail the build; fix them anyway. SSE code is compiled only for
  x86-64, so ARM64-only local builds do not show its warnings.
- [`.qmllint.ini`](../.qmllint.ini) sets `MaxWarnings=0` and treats unused
  imports as warnings. The CI `quality` job runs `all_qmllint` once and fails
  on any finding.
- C, C++ and Objective-C++ use `.clang-format` with clang-format 21 or newer
  (CI pins `clang-format==21.1.8`). Run
  `scripts/clang-format.sh --fix` after C/C++ changes and
  `scripts/clang-format.sh --check` before committing. QML remains covered by
  `scripts/qml-format-check.sh`.

## QML architecture

- Each directory under [`qml/`](../qml) is a static Qt 6 QML module,
  created by `openforkmeasure_add_qml_module` in
  [`qml/CMakeLists.txt`](../qml/CMakeLists.txt). New `.qml` files are picked
  up automatically; new module dependencies go into `DEPENDS`. Analysis and
  Measurements contain area-specific views, while Charts, Checks, Generator,
  Remote, Design and Elements provide shared UI functionality. Area modules depend
  on shared modules, not on the application shell.
- `Design` holds tokens, re-skins of Qt controls and domain-free compositions
  and imports no C++ core type; `Theme.dark` is set by one `Binding` in
  [`Main.qml`](../qml/Main.qml). `Elements` holds shared domain components and
  may use the core and `Design`. Tests that load components without `Main.qml`
  set `Theme.dark` with `provideTestTheme()`.
- Numeric meter capabilities follow the chart types available in that view;
  do not mirror the Analysis/Measurements area toggle into meter state.
  Pass fixed and live chart sources by typed reference. Persist trace
  selections as lists of strings, not as serialized JSON text.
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
  A wait that has no progress to report uses `Design.BusyIndicator`, so a
  background export, a recording start and a timeline load read as the same
  kind of wait; do not build a local spinner or use `QtQuick.Controls.Basic`'s
  `BusyIndicator`, whose palette colour is not the theme accent.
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
- Let `ApplicationWindow` compute its default content padding: Qt includes
  the header, menu bar, footer and safe area in that geometry. Sheet bodies
  report their full content height; the host caps the sheet to the window
  and only the body scrolls.

### Typed QML when touching a file

Concrete types let the QML compiler check member access and compile more
bindings to C++. Keep these types visible at the boundaries you edit:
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
  `LevelOptions`. Use standalone `Q_NAMESPACE` enum groups when an enum value
  type also needs to stay lowercase. Enum keys must start with an uppercase
  letter to be reachable from QML; write enum values, not combo-box indexes.

The workspace QML boundary uses value types for copied records and QObject
object lists for growing, stable-identity collections such as measurements.
The records in `workspacevalues.h` carry typed domain values. Worker IPC,
SQLite columns and remote messages serialize at their boundaries; frozen
evidence stays in its original JSON representation. Adding a workspace field
updates its typed member and, as applicable, its wire key and QML property.
Guided check editors accept a `measurementPoint`; the remote source editor
reads typed source metadata from `control::Host`. Command payloads and
per-source editable fields keep their protocol representation at that boundary.
The generic QML command and result envelopes may use variants where the
operation selects the schema. Event-clip export options are typed inside
Workspace and marshaled by Host at the QML edge.

[`SpectrogramProperties.qml`](../qml/Plot/SpectrogramProperties.qml) is the
reference example. To see what the compiler cannot handle in a file, run
`qmllint` with `--compiler info`; these findings are not part of the CI gate,
but a touched file should not gain new ones. Only claim performance gains
that were measured.

### Showing errors

Qt shows no errors by itself; every red text is one of our own labels bound to
`lastError`. Follow one line:

- A failed action shows its error once, where the operator acted: inside the
  open dialog, otherwise in the page notice. Never bind the same error to a
  second label, and never copy `lastError` into a context warning.
- Dialogs clear the workspace error when they open (`onAboutToShow`), and a page
  clears it when the page changes, so an old error never reappears.
- A notice that can be acted on offers **Dismiss**, which clears its source.
- Prefer a status in the affected item (for example "Input unavailable" with a
  button that fixes it) over a transient error.

## QML coding conventions

QML follows the Qt coding order: `id`, property declarations, signal
declarations, functions, object properties and child objects, separated by
blank lines. `.qmlformat.ini` enforces grouping and spacing through
`scripts/qml-format-check.sh`.

Design QML uses concrete types, `required property` for delegate inputs,
`pragma ComponentBehavior: Bound`, and id-qualified parent lookups. Use the
shared `Design/` controls and tokens instead of restyling Qt controls locally.
User text goes through `qsTr()`, formatted values through `Formatter`, and own
QML properties use `final` unless a deliberate override or extension point is
required.

Controls inherit the body font from `Design.AppWindow`; use the caption token
for secondary text and the title token for dialog and sheet headers. Use
compact controls in property strips and toolbars, standard controls in forms.
In Properties panels, keep quick controls at the top. Separate substantial
groups with a thin divider and section heading, without a card or extra inset.
Leave short panels unsectioned. Let controls wrap within the available width
and size the scrollable content to the resulting layout. Use the shared compact
controls' implicit height rather than setting a fixed row height; this preserves
room for larger text and the shared touch inset.
These are minimum visual heights, not fixed sizes: content may grow with the
font and touch targets are sized separately. Chart annotations and meter
readouts retain their own scale.
Measurements Overview and Setup use the same centered detail width, with
page gutters on narrow windows.

## QML design rules

The Qt column names the version a rule applies to.

| Topic | Rule | Reason | Qt |
|---|---|---|---|
| Style base | **Basic**, selected at compile time with `import QtQuick.Controls.Basic` in every file; all `Design.*` build on Basic. | Compile-time style choice lets the QML compiler translate bindings on Controls types to C++. | 6.12 |
| Mobile | Laid out for tablets and desktops. Layouts adapt through the `compact` step in `Breakpoints`; `Design/` components size from their content; `AppWindow` applies `SafeArea`. | | 6.12 |
| Qt minimum | 6.12 = reference. Technology-preview modules (`FlexboxLayout`, `SortFilterProxyModel`, `Synchronizer`, Qt Labs StyleKit) are not used. | Excluded from Qt's compatibility promise. | 6.12 |
| Storage format | Domain records are JSON in SQLite, parsed strictly into typed C++ values at the QML boundary. | | 6.12 |
| Data types | `Measurement` is a `QObject`; host state uses domain `Q_GADGET` values. Point records and worker snapshots are value types (`Q_GADGET` + `QML_VALUE_TYPE`); values QML constructs from object literals use `QML_STRUCTURED_VALUE`. | Use objects for shared identity and values for snapshots. | 6.12 |
| `FINAL` | Add `FINAL` where shadowing is intentionally forbidden; extensible C++ properties stay unmarked. Own QML properties use `final` where supported unless an extension point requires otherwise. | Marking extensible properties gives no compiler gain; the ratchet guards regressions. | 6.12 |
| Modules | `OpenForkMeasure.Checks` holds `CapturedCheck`, `LocationCheck`, `CalibrationState` and `GeneratorOutput`; `RangeWarning` is in `Elements/`. | `Source` and `Measurements` share the checks without depending on each other. | 6.12 |
| `Design/` vs `Elements/` | `Design/`: tokens, re-skins of Qt controls, domain-free compositions; no C++ core types. `Elements/`: shared domain components; may use core and `Design`. | | 6.12 |
| `Theme` | `Theme.dark` is set by a single `Binding` in `Main.qml`, not read from `ApplicationAppearance`. | Keeps `Design/` free of the core module. | 6.12 |
| Windows | Base `Design/AppWindow.qml` for `Main`, `AnalysisWindow`, `MeasurementsWindow`. | | 6.12 |
| Number format | C++ singleton `Formatter` (`QLocale`), registered in `src/common/qmlservices.h`, tested. | | 6.12 |
| Numeric editors | Separate unit symbols from values with a space, except for degrees. Hide redundant trailing zeros where the editor accepts fractional values but usually shows integers. | Keep editing precision independent of display precision. | 6.12 |
| Font | `pointSize` tokens in `Theme`. | Device-independent sizing. | 6.12 |
| GUI language | GUI stays English and is built translatable (`qsTr`, no composed sentences). No GUI catalog or `QTranslator`; only the report is translated. | | 6.12 |
| Reading direction | Left to right only; `Row`/`RowLayout` instead of absolute `x`. | | 6.12 |
| States | One enum per domain; state sets are named C++ functions with tests. | | 6.12 |
| Keyboard/accessibility | `Design` components get `activeFocusOnTab`, a focus ring (`Theme.borderWidthFocus`) and `Accessible.*`; lists support arrow keys. | | 6.12 |
| Lists | `Repeater` only for small fixed sets; otherwise `ListView`. | | 6.12 |
| Script logic | No `.js` QML support files; reusable logic lives in C++ or typed QML components. | Keeps the static QML module as the complete UI source. | 6.12 |
| Imports | QML imports are versionless. | Qt resolves the version from the module dependency. | 6.12 |
| Series colors | `Theme.chartSeries1` to `chartSeries3`. | | 6.12 |
| `ResponsiveFlow` | Children size with `width`/`implicitWidth`, not `Layout.*`; rows wrap. | | 6.12 |
| `Layout.useDefaultSizePolicy` | Not global; only per layout where needed. | | 6.12 |
| Qt 6.12 features | Used: `Color` singleton, `DoubleSpinBox` (with parity test), `positionViewAtChild`, multiple `arg()`, `SearchField`, `SafeArea`, `final`/`override`, `qmlformat` gate, `pragma ValueTypeBehavior: Assertable`. | | 6.12 |
| Rendering | OpenGL and Metal, selected in `chooseRhi()`. | | 6.12 |
| AOT ratchet | `scripts/qml-report.sh --ratchet` compares the QML compiler result with `scripts/qml-baseline.json`. | | 6.12 |
| `EQPoints.plot` | `plot`, typed `Plot`: it holds the C++ `Plot` renderer (`x2v`, `v2x`). | Matches the vocabulary table. | 6.12 |
| Factory layout spec | The factory preset key `layout` is `node` (a split-tree node); saved snapshots keep `layout`. | "Layout" is a saved arrangement. | 6.12 |
| Radii | One token per surface: `radiusTiny` thin bars and handles, `radiusSmall` list rows, menu items and swatches, `radiusMedium` input fields, `radius` buttons and other controls, `radiusLarge` cards, `radiusXLarge` sheets and dialogs. No literal radii in QML. | | 6.12 |
| Font units | `Theme.fontSize*` are points. Text sized from an item's geometry converts with `Theme.pointsForPixels()`. The C++ plot axis and piano key label sizes stay pixel tokens. macOS is pixel-identical (72 dpi); Windows and Linux render 4/3 larger and must be checked for clipped text. | Qt: `pixelSize` makes the font device dependent. | 6.12 |
| Touch | `Theme.touchInset` (7 px on iOS and Android) adds hit area around the 34 px control body; `scrollBarWidth` and `splitHandleWidth` are wider on touch. | 34 + 14 = 48 px target. | 6.12 |
| Dialogs | Use `Design.Dialog` for themed titles, content and supported standard buttons; use `Design.ConfirmationDialog` for simple confirmations. | Keeps dialog styling and focus behavior shared. | 6.12 |
| AOT coverage | `scripts/qml-report.sh` reports the current share of bindings and functions compiled to C++, dynamic fallbacks and shadowable findings. | | 6.12 |
| Baseline 2026-11-29 | `scripts/qml-report.sh`: 1670 findings (7 to review, 726 dynamic, 937 known), 4210 of 6428 bindings compiled to C++ (65.5 %); 134 files, 25100 lines; `ctest` 32/32. | Starting point for the ratchet. | 6.12 |

## Known compiler residue

Qt 6.12 still reports shadowable-member fallbacks for exposed C++ methods and
Qt-owned item types; no `Q_PROPERTY` or QML keyword eliminates those method and
framework lookups. The chart-subsystem `FINAL` sample made no measurable
difference (884 shadowable findings before and after adding `FINAL` to every
chart property), so a project-wide annotation-only migration was rejected.

The [CI ratchet](../scripts/qml-baseline.json) guards AOT coverage and the
shadowable count. Review the [compiler report](../scripts/qml-report.sh) across
all modules. Give data with a fixed schema a concrete type at the QML boundary
and document remaining dynamic boundaries by cause. Keep Qt runtime fallbacks
separate from app-owned dynamic data in this review. AOT coverage measures
compiler output, not runtime performance. See the [native acceptance
checklist](../tests/README.md#native-qml-acceptance) for UI coverage.

Remote command replies share an operation-dependent payload; convert a reply
to a typed value once its operation is known. Captured-check evidence and
live observations still use dynamic payloads; type verified fields at the UI
boundary when changing those workflows. Editable Profile rule drafts use
`ListModel` roles until validation creates the Profile snapshot.

## Report templates

The page and every section of the report HTML are templates in
[`src/report/templates/`](../src/report/templates) (resource prefix
`/measurement/report`, listed in [`templates.qrc`](../src/report/templates.qrc)),
rendered by the small engine `report::TemplateEngine`
([`templateengine.h`](../src/report/templateengine.h)). A layout designer can
change structure, CSS and wording in the templates; C++ only prepares data.

- **View model.** [`measurementreport.cpp`](../src/report/measurementreport.cpp)
  turns the frozen snapshot into a `QVariantMap` tree: one function per part
  (`metadataModel`, `pointModel`, `chainModel`, `historyModel`, `verdictModel`, `gateModel`,
  `levelTable`, …) that returns
  final strings and flags. Number, unit and date formatting stay in C++
  (`ReportContext`); the model contains no HTML. The one exception is the level
  chart: its PNG data URI is passed as a raw value. Level values come from the
  snapshot as the archive supplied them (`halfHourLeqA`, the report timeline's
  per-row `windowLeqADb`); the view model applies the report correction only and
  never re-derives an Leq from rows. The workspace builds the snapshot from the
  typed `MeasurementData`/`RecordingPoint`; the frozen evidence JSON is copied
  verbatim and never read back to drive the export.
- **Sections.** `ReportLayout::sectionIds()` in
  [`reportlayout.cpp`](../src/report/reportlayout.cpp) is the only list of
  sections. The [report layout](#report-layouts) selects and orders them: each
  enabled section is rendered from the partial `section-<id>.html` with the whole
  view model, and the results reach the page `report.html` as `sections`
  (`{id, html}`), which only has to place them. Points are rendered by
  `point.html` and its sub-partials (`point-chain`, `point-checks`,
  `point-strip`, `point-chart`, `point-levels`, `point-results`, `point-input-gain`,
  `point-quality`, `point-history` (the level table), `point-clipping`, `point-clock`);
  the layout's point parts reach them as `parts` (`{{#if parts.history}}`). The page
  `report.html` places the `banner` (verdict and evidence bar) before the sections.
  `status`, `chart`, `bar` and `point-check-status` are shared partials.
- **Rich text limits.** The PDF is rendered by `QTextDocument`: tables, `bgcolor`,
  `border` and `border-style` (solid, dashed, dotted) carry the layout; there is no
  flexbox, no rounded corner and no shape. Bars are tables of percentage cells
  (`bar.html`); a state is carried by symbol, frame style and colour together.
  Symbols are glyphs of Roboto (`×`, `!`, `√`, `–`); the arrows, check marks and
  geometric shapes of other fonts are not.
- **Syntax.**

  | Tag | Meaning |
  | --- | --- |
  | `{{name}}`, `{{a.b}}` | HTML-escaped value; a line break becomes `<br>` |
  | `{{{name}}}` | raw HTML; only for the chart data URI and sub-rendered sections |
  | `{{tr "English text"}}` | text translated in the context `report` |
  | `{{tr "Text %1 and %2" a b}}` | `%1`, `%2` are replaced by the values of the paths `a`, `b` after the translation; they are escaped and never rescanned |
  | `{{#if path}}…{{else}}…{{/if}}`, `{{#if !path}}`, `{{#unless path}}` | condition; false, empty text, 0, empty list or map and missing values are false |
  | `{{#each path}}…{{else}}…{{/each}}` | repeats for every list item; `{{this}}`, `{{@index}}`; `else` renders for an empty list |
  | `{{#with path}}…{{/with}}` | the value becomes the scope; skipped when it is false or empty |
  | `{{> name}}` | includes `name.html` with the current scope (at most 16 levels deep) |
  | `{{! comment }}` | removed |

  A name is looked up in the innermost scope that has it, then in the enclosing
  scopes, and finally in the root. A `tr` text allows only the escapes `\"` and
  `\\` and cannot contain `}}`. Block and comment tags alone on a line remove
  the line, and the final line break of a template is dropped, so a partial can
  sit inside a line. Whitespace next to text is output as written.
  Inserted values are never interpreted as template syntax.
- **Errors.** The engine runs strict: an unknown path, an unknown partial, an
  unbalanced block or a bad `tr` makes the report fail with
  `<template>:<line>: <message>`; it never renders an empty gap.
- **Change a text:** edit the `{{tr "…"}}` source text and run
  `update_translations`. **Add a field:** add the key to the model function of
  its part (every key a template reads must exist, with an empty value when not
  applicable), then use it in the partial. **Add a section:** create
  `section-<id>.html`, add the file to `templates.qrc`, the id to
  `SectionIdList` in `reportlayout.cpp` and a `{"id": "<id>", "enabled": true}`
  entry to `layouts/default.json`. Every template must be reachable from the page or a section
  through `{{> …}}` and every included partial must exist; `tst_measurementreport`
  checks both.
- **Font.** Reports use the bundled Roboto (`fonts/Roboto`, `fonts/fonts.qrc`).
  Every character of a template, a catalog or the report code has a glyph in
  Roboto; an arrow is written as ASCII (`-&gt;`). `tst_measurementreport`
  renders every golden fixture in every shipped language and checks all
  `report_*.ts` and `profile_*.ts` texts against the font.
  `report::reportFontFamily()` registers the font files once (`std::call_once`) and
  returns the family; the page template reads it as `{{fontFamily}}`, and the PDF
  document, header, footer and chart fonts take it from the same function. A target
  that renders reports lists `fonts/fonts.qrc` in its resources.
- **Rendering metadata.** `report::templateSetDigest()` is the SHA-256 of all
  template files concatenated in file-name order
  (`cat $(ls src/report/templates/*.html | LC_ALL=C sort) | shasum -a 256`).
  The export `manifest.json` records it as `rendering.templateSha256` together
  with `rendering.templateSet` (`templateSetId()`), `rendering.language` and
  `rendering.catalogSha256`, the SHA-256 of the compiled report and profile
  catalogs of the report language, report catalog first
  (`report::catalogDigest()`; empty for English, which has no catalog). The
  layout of the report is recorded in the same object (see Report layouts).

## Report layouts

A report layout is data that selects the sections of a report, their order and
the parts of a point. `report::ReportLayout`
([`reportlayout.h`](../src/report/reportlayout.h)) is the only place that parses,
validates, completes with defaults and serializes a layout. The renderer takes it
as an explicit parameter, `measurementReportHtml(snapshot, digest, layout, …)`
and `writeMeasurementReportPdf(…, layout, …)`. C++ only builds the template data
from it (`sections` for the page, `parts` for the point partials); the snapshot
is not changed by a layout.

```json
{
  "schema": 1,
  "id": "default",
  "name": "Default",
  "sections": [
    {"id": "metadata", "enabled": true},
    {"id": "summary", "enabled": true},
    {"id": "points", "enabled": true},
    {"id": "profile", "enabled": true},
    {"id": "integrity", "enabled": true}
  ],
  "options": {
    "points": {"chain": true, "checks": true, "results": true, "inputGain": true,
               "quality": true, "history": true, "clipping": true, "clock": true}
  }
}
```

- **Validation.** `schema` is 1. `id` has 1-64 characters (letters, digits, `.`,
  `_`, `-`); `name` has 1-200 characters after trimming. `sections` is a
  non-empty list of `{id, enabled}`; the list order is the report order, `enabled`
  defaults to `true` and `false` hides the section. An id is one of
  `ReportLayout::sectionIds()` and occurs once; a section that is not listed is
  not rendered. `metadata`, `summary` and `integrity` are required: a layout that
  omits or disables one is invalid. `options.points` lists the parts of a point;
  an omitted part is shown, and `results` cannot be disabled. Unknown keys, wrong
  types, unknown sections and unknown parts are rejected with a message that names
  them (`The report layout schema must be 1.`, `Unknown section "x".`,
  `Required section "integrity" cannot be disabled.`, …).
- **Canonical form.** `toJson()` writes every default explicitly;
  `canonicalJson()` is its compact serialization with sorted keys, and
  `sha256()` its SHA-256 (hex). Layouts that differ only in formatting, key order
  or omitted defaults have the same bytes and digest.
- **Built-in layout.** [`layouts/default.json`](../src/report/layouts/default.json)
  (resource `/measurement/report/layouts/default.json`, listed in
  [`layouts.qrc`](../src/report/layouts.qrc)) has the id `default` and reproduces
  the standard report. It cannot be changed or deleted.
- **Storage.** Custom layouts are rows `(id, definition)` of the Workspace table
  `saved_report_layouts`, next to the saved profiles, with the canonical JSON as
  definition and a UUID as id; the Workspace validates them when it loads. At most
  64 custom layouts are saved. `Workspace::reportLayouts()` lists
  `{id, name, builtIn}` (built-in first), `reportLayout(id)` returns
  `{id, name, builtIn, sha256, layout}`, `saveReportLayout(layout)` creates (no
  id) or updates (id of a custom layout) and returns the id, and
  `deleteReportLayout(id)` deletes a custom layout. `Host` exposes the
  same list as the property `reportLayouts` and the typed invokables
  `reportLayout`, `saveReportLayout` and `deleteReportLayout`. Saving and deleting
  are local only: `Host` refuses them for a remote host and the host answers
  `saveReportLayout` and `deleteReportLayout` commands with `denied`.
- **Export.** `exportReport(…, layoutId)` (`Host`, Workspace and remote client; the
  default is `default`) resolves the layout on the host that renders the report.
  The remote workspace snapshot lists the host's layouts with their definitions
  (`reportLayouts`) and `reportBegin` carries the `layoutId`. The manifest records
  `rendering.layoutId`, `rendering.layoutSha256` and the canonical
  `rendering.layout`, so `snapshot.json`, the manifest and the template set
  reproduce the report.
- **Add a section.** See Report templates; the layout accepts the new id once it
  is in `SectionIdList`, and `layouts/default.json` lists where it appears.
- **Add a part of a point.** Create the partial `point-<part>.html` (or wrap an
  existing include), include it from `point.html` (or its parent partial) inside
  `{{#if parts.<part>}}`, and add the key to `PointPartList` in
  `reportlayout.cpp` and to `options.points` in `layouts/default.json`. The keys of
  `parts` are `ReportLayout::pointParts()`, so no model code changes.
- **Tests.** `tst_measurementreport` covers parsing, every validation message, the
  canonical form and digest, the default layout against the golden files, a custom
  layout (order, disabled sections, reduced parts, PDF) and the manifest;
  `tst_workspace` covers storage and protection; `tst_remote` the remote list,
  export and refusal; `tst_measurementui` the selector of the export sheet.

## Report translations

Report texts are translated with Qt Linguist catalogs, independent of the GUI
language: the report language is chosen per report and stored in its snapshot.

- English is the source language. Static report text is an English source
  string in a template, written as `{{tr "English text"}}` (`%1` placeholders
  stay in the source and are filled by the engine after translating). Text that
  depends on data and is built in C++ is written as
  `ctx.translate("report", "English text")` in
  [`measurementreport.cpp`](../src/report/measurementreport.cpp) (context `report`;
  `.arg()` is called after translating). `lupdate` extracts
  `translate("report", …)` calls from any object, so no macro or alias option
  is needed.
- `lupdate` does not read HTML.
  [`cmake/ExtractReportTemplateStrings.cmake`](../cmake/ExtractReportTemplateStrings.cmake)
  copies the `{{tr "…"}}` texts of the templates into a generated C++ file of
  `QT_TRANSLATE_NOOP("report", …)` entries (`build/report_template_strings.cpp`),
  which the `update_translations` target passes to `lupdate` together with
  `src/report` and `src/assessment/assessmenttext.cpp`. The catalog test runs
  the same script.
- Assessment sentences (reasons, scopes, duration bases, notes, location
  problems and metric labels that are words) are English sentences stored in snapshots. They are registered once
  in [`assessmenttext.cpp`](../src/assessment/assessmenttext.cpp): the enum
  `assessment::Text` names every sentence and the switch in `sourceText()`
  holds its `QT_TRANSLATE_NOOP("report", …)` source text, which `lupdate`
  extracts. `assessment.cpp` and every other emitter create a sentence only
  through `assessment::sentence(Text, arguments)`, so a sentence that is not
  registered cannot be emitted, and the compiler rejects an enum value without
  a source text. Variable parts are `%1` placeholders in the source text; the
  snapshot stores the sentence with the values filled in. The report finds the
  registered source text of a stored sentence with `assessment::parseText()`,
  translates it and fills the placeholders with the extracted values. A text
  that is no registered sentence is translated as it is and reported missing.
  **Add a sentence:** add a value to `assessment::Text` and a `case` with its
  source text in `sourceText()`, emit it with `sentence()`, run
  `update_translations` and translate the new messages in every
  `report_<language>.ts`. The coverage test of `tst_assessment` evaluates every
  built-in profile and custom profiles over recorded, clipped, invalid,
  incomplete and missing evidence, partial and complete windows, unavailable
  levels and doses and every kind of location documentation, and fails for a
  stored sentence that is not registered and for a registered sentence that no
  evaluation reaches (the invalid limit comparison, which only the live preview
  reaches, and the metric catalog labels that no rule result stores are exempt). The texts of the live preview are not stored in
  snapshots and are not registered.
- `translations/report_<language>.ts` holds the translation of one language;
  `lrelease` compiles it into the resource `:/i18n/report_<language>.qm`.
  `report::Translator` loads that catalog without installing it, returns the
  source text for English and records source texts without a translation
  (`missing()`); the template engine translates through it.
- **Profile texts.** The name, scope, basis, legal status, instructions and
  rule labels (`assessmentRules[].label`) of the built-in profiles are the
  English source texts in
  [`catalog.json`](../src/assessment/profiles/catalog.json). Their translations are in
  `translations/profile_<language>.ts` (context `profile`, one message per
  distinct English text), compiled into `:/i18n/profile_<language>.qm`. The
  `Translator` of a language loads this catalog in addition to the report
  catalog, and the report translates the profile texts of a snapshot through it
  (`ReportContext::profileString()`). A snapshot keeps the English texts of the
  profile; text equal to a catalog source text is translated when rendering.
  The text of a custom profile (id `custom`) is user text: it is shown as
  stored and never reported as missing. The label that the assessment derives
  from a metric when a custom rule has none is a registered assessment text
  when it is a word (`LC sampled peak`, `Max LAeq,15 min (sliding)`;
  `Metric…` and `RollingLeqWindow` of `assessment::Text`) and is translated;
  symbols and units (`LAeq`, `dB(A)`, `min`) stay as they are. Every language has both catalogs;
  `availableLanguages()` lists the languages of the shipped report catalogs.
  **Change or add a profile text:** edit the English text in `catalog.json`,
  run `update_translations` and translate the new `type="unfinished"` entry in
  `profile_<language>.ts`. One English text has one translation, also when
  several profiles use it.
- `lupdate` does not read JSON.
  [`cmake/ExtractProfileStrings.cmake`](../cmake/ExtractProfileStrings.cmake)
  copies the texts of `catalog.json` (rule labels included) into a generated C++ file of
  `QT_TRANSLATE_NOOP("profile", …)` entries (`build/profile_catalog_strings.cpp`),
  which the `update_translations` target passes to `lupdate`. The catalog test
  runs the same script.
- `report::availableLanguages()` is `en` plus every shipped catalog, read from
  the resource listing. Workspace, remote client and remote host validate the
  requested language with it, and `Host::reportLanguages` offers the
  `{code, name}` list (native language names) to the export sheet.
- `REPORT_LANGUAGES` in
  [`cmake/ReportTranslations.cmake`](../cmake/ReportTranslations.cmake)
  (`de nl fr it sv es pt`) is the only language list. `update_translations`
  updates `report_<language>.ts` and `profile_<language>.ts` of every language
  in it. `lrelease` compiles a language only when both of its catalogs are
  complete: CMake parses the `.ts` files at configure time, and a catalog with
  an empty translation, a `type="unfinished"` message or without messages
  keeps the language out of the build. Configuring prints the result
  (`Report languages shipped: en de` and the languages not shipped), so a
  skeleton with empty translations is never compiled and
  `availableLanguages()` equals `en` plus the complete languages.
- Every target that renders reports calls
  `openforkmeasure_add_report_translations(<target>)` from
  [`cmake/ReportTranslations.cmake`](../cmake/ReportTranslations.cmake).

`cmake --build build --target update_translations` extracts the template and
profile texts and regenerates the catalogs from `src/report`, the templates and
`catalog.json` (`-no-obsolete`, no source locations, messages sorted); translate
the new `type="unfinished"` entries and commit the result. `tst_measurementreport`
fails if a catalog lacks a source text of the code, the templates or the
profiles, keeps an obsolete one or has an unfinished translation.

**Add a language.** Append its code to `REPORT_LANGUAGES`, create
`translations/report_<language>.ts` and `translations/profile_<language>.ts`,
each with an empty catalog element,

```xml
<?xml version="1.0" encoding="utf-8"?>
<!DOCTYPE TS>
<TS version="2.1" language="fr" sourcelanguage="en">
</TS>
```

re-run CMake and run `update_translations`: every source message is written to
the files with an empty translation. Translate the messages following
[`translations/TRANSLATING.md`](../translations/TRANSLATING.md) and check the
files with `scripts/check-translation-catalog.py` (below). Once no message is
unfinished, re-run CMake; the language is compiled, and it appears in the
export sheet with its native name (`nativeName()` in `reporttranslator.cpp`
knows the language). No other code changes are needed.

**Update a language.** After a text of the code, a template or `catalog.json`
changes, run `update_translations`; new and changed messages are written with
an empty, unfinished translation to every catalog. A language with an
unfinished message is not shipped until the message is translated.

**Checks.** `python3 scripts/check-translation-catalog.py translations/report_fr.ts
translations/profile_fr.ts` (python3, standard library only) reports per
message an empty or unfinished translation, a different set of `%1`…`%9`/`%n`
placeholders, HTML tags of the source missing in the translation, different
leading or trailing whitespace and a different number of line breaks; it exits
with a non-zero status when it finds a problem. Typographic quotes and numeric
entities may differ. `tst_measurementreport` checks every shipped language
(no empty or unfinished translation, same placeholders, same leading and
trailing whitespace), that a language is shipped exactly when both of its
catalogs are complete, and that every catalog contains the messages of the
German catalog.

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

| Term | Meaning | Code | Do not use for |
| --- | --- | --- | --- |
| Mode | The app area, **Analysis** or **Measurements**; both share one acquisition and DSP pipeline | `measurementsMode`, shortcut scopes, `qml/Analysis`, `qml/Measurements` | units, display modes, filter types |
| Source | An entry of the source list: Input, Stored, Filter, Union, Windowing, Group, Equalizer, Meter, Remote item | `Abstract::Source`, `Source::*` | Qt properties (`Image.source`, `MouseEvent.source`) |
| Input | The source type that captures a live audio input; its channels are the measurement channel and the reference channel | `InputSource`, `Meta::Input`, `InputOptions`, `remote::InputItem` | — |
| Profile | A catalog or custom assessment profile with limits, rules and instructions (the UI never says "procedure") | `profile`, `assessment::profileCatalog()` | — |
| Job | A measurement task: a profile plus its measurement points | `jobId`, `Workspace::createJob()` | — |
| Point | A named measurement point of a job (`jobPointId`); a measurement freezes its own copy (`measurementPointId`) | `jobPointId`, `measurementPointId` | — |
| Measurement | One individually prepared, calibrated and recorded run under a job, with a frozen profile and point snapshot | `measurementId`, `Host::measurements` | — |
| Preparation | The phase of a measurement before recording is requested | `prepareMeasurement()`, `SetupPane` | — |
| Recording | The running or finished capture of a measurement in the worker | `Recording` | — |
| Check, Capture | A guided calibration or location check; its captured audio (`captureId`) | `CapturedCheck`, `LocationCheck` | — |
| Workspace | The persistent store of jobs, measurements and profiles | `workspace::Workspace` | — |
| Host | The computer whose worker captures and records and which executes commands; Remote controllers connect to it | `control::Commands`, `remote::Server`, `control::Host` | — |
| Command | An operation the local UI or a Remote controller asks the host to execute; one implementation in `control::Commands` | `control::Commands::execute`, `Host::call` | — |
| Worker | The process that owns capture and recording | `worker::*` | — |
| Window | A GUI window: the main window, `MeasurementsWindow` and `AnalysisWindow`; the content of the Measurements mode is `MeasurementsView` | `qml/Measurements`, `qml/Analysis` | — |
| Windowing | The FFT window function, never a GUI window | `SourceWindowing`, `windowfunction.h` | — |
| Plot | The C++ data and rendering object of a chart type | `Chart::*Plot` | QML chart containers |
| Chart | The QML container and layout of plots | `qml/Charts` | — |
| Layout | A saved arrangement of charts | `ViewLayout`, `LayoutSelector` | split-tree nodes (use `node`), `QtQuick.Layouts` attached properties |
| Report layout | The sections of a report, their order and the parts of a point, as data; the export sheet calls it Layout | `report::ReportLayout`, `layoutId` | — |
| History navigator | The bar above a History timeline that shows the whole recording and the range the timeline shows | `HistoryNavigator` | — |
| Sheet / Dialog | A sheet edits or inspects; a dialog confirms or reports | `Design.Sheet`, `Design.Dialog`, `Design.ConfirmationDialog` | — |

Namespaces follow the responsibility directories below (`workspace`, `worker`,
`assessment`, `storage`, `report`, `math`, `audio`, `source`, `control`,
`remote`, `app`, `common`). New namespaces are lower case.

## Source layout

C++ code is organized by responsibility:

| Directory | Responsibility |
| --- | --- |
| `src/math/` | Shared signal processing, calibration, energy intervals and level calculations |
| `src/source/` | The source list and the sources it holds (Input, Stored, Filter, …) consumed by the chart/meter pipeline, including archived timelines |
| `src/audio/` | Audio devices, input device, streams, playback and the shared `capture/` path |
| `src/storage/` | Archive integrity, persistence and read-only archive queries |
| `src/worker/` | Recording-process lifecycle, input transport and measurement coordination |
| `src/assessment/` | Metric catalog, assessment rules and profile definitions |
| `src/report/` | Reports: view model, HTML templates and template engine, report layouts, report translation lookup |
| `translations/` | Linguist catalogs of the report texts (`report_<language>.ts`) and the built-in profile texts (`profile_<language>.ts`), translator guide `TRANSLATING.md` |
| `src/workspace/` | Jobs, points, frozen measurements and the persistent workspace store |
| `src/control/` | `control::Commands`, the one implementation of every host operation, and `control::Host`, the QML view of a local or remote host; `remote` is transport and permissions only |
| `src/model/` | Qt item models and QML-facing list models (source list model, meter table, target trace) |
| `src/common/` | Application services and shared boundary helpers, including the timeline JSON projection |
| `src/app/` | Startup: command line, single-instance guard and the shared service bootstrap for the windowed and headless entry points |

Analysis, Measurements, reports and Remote use these owners for processing and
sources.
Keep numerical types independent of workspace maps and transport encoding;
convert at the UI/JSON boundary, not inside DSP or rendering.
The workspace, Commands and Host each span implementation files by area.
Host operations are implemented once in `control::Commands`. Embedded report and catalog URLs,
persisted formats and C++ QML type names do not depend on file locations.

## Engineering rules

- **One pipeline.** Extend OpenForkMeasure's existing acquisition, DSP and
  recording code. Displays, recordings and reports reuse the same
  implementation; never build a parallel engine or a second capture path.
- **Data types and commands.** Inside the app, domain data is typed `Q_GADGET`
  structs; `QJsonObject` is only used at storage, worker and remote boundaries
  with one `fromJson`/`toJson` per struct; no `QVariantMap` in domain code;
  frozen evidence stays verbatim JSON. Workspace operations have exactly one
  implementation, `control::Commands`, used by the local UI and remote server.
- **Host state.** `control::Host` is the one QML-visible control contract.
  `Application` owns the stable `LocalHost`; each `remote::Client` host entry
  owns one stable `Host`. Context owners select a host and pass that reference
  down. Network/discovery and report-transfer transport stay on `remote::Client`.
  Command tracking, including unknown outcomes and recording confirmations,
  belongs to the selected `Host`. Request IDs are unique across Hosts and do not
  follow a view to another Host. Losing contact does not cancel a Recording:
  the request is unknown until a fresh worker snapshot confirms the result or
  the operator acknowledges the uncertainty against a current Host snapshot.
  Each Dashboard releases its own timeline context on a Host switch or close.
- **Recording lifecycle.** Recording preparation, start, stop and archive
  import use `control::Commands`, reached through `Host::call` in the local
  UI or through the Remote server. Headless startup opens the Workspace before
  listening. Commands observes pending Measurements and starts one asynchronous
  verification when a fresh worker snapshot shows an ended Recording; this works without an open
  window or connected Remote client. An explicit retry uses the same command,
  and QML only displays Workspace progress and results. Workspace freezes
  recording requests, reads archive evidence off-thread and journals the
  verbatim result on its own thread; WorkerClient only transports worker
  commands. Guided acoustic, source calibration and location captures share
  the Commands confirmation, readiness, observation and fresh-completion flow;
  Workspace retains check-specific evidence validation and persistence. QML
  must not call worker transport or Workspace capture/persistence paths.
- **Recording snapshots.** The worker and remote transports serialize typed
  recording status, points, and assessment projections. Frame counts retain
  their integer precision in C++ and use decimal strings on the wire. Imported
  evidence is passed intact from Workspace archive verification to its journal;
  a typed projection is never used to rewrite it.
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
  samples exactly once. The shared level offset retains the established
  floating-point operation order and is checked bit-for-bit by the level
  detector tests.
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
