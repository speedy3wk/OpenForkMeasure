# Build and performance baseline

## Supported build matrix

| Platform | Audio | Graphics | Validation |
| --- | --- | --- | --- |
| macOS | CoreAudio | Metal (default), OpenGL | CI compile and tests (Metal); local build and launch |
| Windows | WASAPI, optional ASIO | OpenGL | CI compile and tests |
| Linux | ALSA | OpenGL | CI compile and tests |
| iOS/iPadOS | AudioSession | Metal | CI compile without signing |
| Android | Oboe/AAudio | OpenGL | CI arm64 APK build; API 29+; emulator-tested, real devices not validated |

CMake is the only supported build system. Qt 6.12 or newer is required (the minimum is also the reference version),
including the Qt Linguist tools (`Qt6LinguistTools`, `lupdate` and `lrelease`;
Homebrew package `qttools`). Their `lrelease` compiles the report and profile catalogs in
`translations/` into each executable's `/i18n` resources. They are host tools:
a cross-build takes them from `QT_HOST_PATH`, so the desktop Qt used as host
tools for Android and iOS must contain them. CI uses the Linguist tools of the
Qt installation of each job.
The `update_translations` target runs `lupdate` and is not part of the default
build. Because `lupdate` does not read the HTML templates in
`src/report/templates`, the target first runs
`cmake/ExtractReportTemplateStrings.cmake`, which writes their `{{tr "…"}}`
texts to `build/report_template_strings.cpp` for `lupdate`. Likewise
`cmake/ExtractProfileStrings.cmake` writes the texts of
`src/assessment/profiles/catalog.json` to `build/profile_catalog_strings.cpp`.
The templates are
compiled into each executable through `src/report/templates.qrc`; a new template
file must be added there. The built-in report layout
(`src/report/layouts/default.json`) is compiled in through `src/report/layouts.qrc`,
and `src/report/reportlayout.cpp` belongs to every target that renders reports.
OpenSSL 3.5 or newer is required for in-process remote identity/certificate
creation; the application does not invoke an external `openssl` executable.
Use a currently maintained patch release. The OpenSSL license is included in
application bundles and installed license data. Each OpenSSL installation
(local or bootstrapped) resolves its own license, not an unrelated license on
the CMake search path.

Desktop Unix CI builds checksum-pinned OpenSSL 3.5 LTS sources with
`cmake/BuildOpenSSL.cmake`; Windows installs the library through vcpkg and adds
its runtime directory to the test environment. iOS builds a separate static
`ios64-xcrun` library for iOS 18 and passes its exact include/library paths to
CMake so host macOS libraries cannot satisfy the cross-build. The iOS archive
contains arm64 objects with `LC_BUILD_VERSION` platform IOS and minimum 18.0.

Cursor shadows use `QtQuick.Effects.MultiEffect`; Qt5Compat is not used and
not deployed. The regression suite passes with Metal and OpenGL on macOS/Qt 6.12.
On Metal, the app-based test targets generate and copy `lib.metallib`, so
building `OpenForkMeasureTests` does not require an app build first.

macOS deployment passes the selected Qt installation's library directory to
`macdeployqt`, including optional frameworks in split Homebrew installations.
Packaging stops on `macdeployqt` errors even when the tool returns exit code zero;
its output is kept in `build-macos/deploy/macdeployqt.log`.
Before signing, all bundled Mach-O dependencies are checked for missing libraries
and references outside the bundle (apart from macOS system libraries), and absolute
build-machine rpaths are removed. Ad-hoc signing is verified before creating the ZIP.
Local packaging (`./build.sh deploy`) uses `build-macos` and covers neither notarization nor
compatibility with other macOS versions.

Measurement activation/error notifications are emitted outside the DSP data lock,
so synchronous UI observers can read shared Leq state while an Input is switched
off or reports a failure without re-entering the same mutex.
The chart regression suite covers both notification paths without native capture.

CI uses GitHub's current runner images (`*-latest`; the newest versioned
label only where no `latest` label exists: Windows ARM64, Intel macOS). The
desktop Linux jobs deliberately use Ubuntu 24.04 because the AppImage needs at
least the glibc of its build system. Qt is a pinned release (`QT_VERSION` in
the workflow). Actions are
pinned to commit SHAs and updated by Dependabot. CI runs on manual dispatch
(*Actions → Build → Run workflow*) and for `v*` tags. A newer run on the same
ref cancels the superseded one; tag runs are never cancelled.

CI only installs toolchains (Qt, OpenSSL, MSVC/Xcode/NDK) and points the
project scripts at them through the `OFM_*` variables; configure, build, test
and packaging run through `build.sh`/`build.bat` and the presets in
`CMakePresets.json`, exactly as on a developer machine. A CI failure therefore
reproduces locally with the same command (`./build.sh test`,
`build.bat test`, `./build.sh sanitize`, `./build.sh deploy`, …).

| Job | Runner | Build | Checks |
| --- | --- | --- | --- |
| `quality` | Linux x86_64 | configure only, OpenGL | clang-format, QML strings/format, `all_qmllint`, QML compiler ratchet |
| `desktop` | Linux x86_64/aarch64, Windows x64/arm64 (MSVC) | `linux` / `windows-<arch>` preset, OpenGL | tests, application, packages |
| `macos` | macOS x86_64/arm64 | `macos` preset, Metal | tests, application, ZIP |
| `sanitizers` | Linux | `sanitizers` preset (Debug, ASan/UBSan) | tests |
| `android` | Linux | `android` preset, Release arm64 APK, API 29 | compile only, no emulator |
| `ios` | macOS | Xcode Release, Metal, iOS 18 | compile only, unsigned |

Platform-independent checks run once in `quality`; every desktop platform
builds, tests and packages one Release tree (`build-<preset>`), so the tested
binary is the one that is shipped. The sanitizer job keeps debug assertions;
its test timeouts are tripled and LeakSanitizer ignores only the leaks of the
system fontconfig library (`tests/lsan.supp`). Compiler warnings do not fail a job:
`scripts/ci-report-warnings.sh` turns GCC/Clang and MSVC (`/W4`) warnings from
the build log into annotations and a job-summary list. x86-64-only code (SSE)
is compiled only by the x64 jobs, so check their warnings too. Failing tests,
`qmllint` findings, formatting and build errors fail the job.
After configuration, test build, tests and the application build run
independently, so one failure neither hides other results nor prevents
packaging: a package is produced whenever the application itself builds (and,
on desktop, passes the architecture check).
OpenSSL builds are cached per platform, keyed on `cmake/BuildOpenSSL.cmake`.

Tests run once through [`.github/actions/test`](../.github/actions/test/action.yml);
failures are never retried away. After a failure the action reruns only the
failed tests with `OPENFORKMEASURE_TEST_SCREENSHOTS` set, marks a pass on that
rerun as timing-dependent, and uploads a `test-report-<platform>` artifact
(JUnit XML, CTest logs, rerun log, screenshots and, on Linux, the available
fonts). The job still fails.

On Unix, `scripts/qml-report.sh` runs the QML lint gate, classifies compiler
findings and reads Qt's active `all_aotstats` aggregate. It requires `python3`;
compiler coverage is not a runtime-performance measurement. CI runs the
`--ratchet` mode against `scripts/qml-baseline.json`, rejecting regressions in
AOT coverage or shadowable-member findings. QML source formatting and user-text
gaps are checked by `scripts/qml-format-check.sh` and
`scripts/check-qml-strings.sh`.

Packaging runs for a `v*` tag (which must match the CMake project version) or
for a manual run with *package* enabled:

- macOS x86_64 and arm64 ZIPs;
- Windows x64 and arm64 portable ZIPs and Inno Setup installers
  (`-setup.exe`), both from `scripts/package-windows.ps1` (`windeployqt`,
  app-local MSVC runtime, OpenSSL), the same script as `build.bat deploy`;
- Linux x86_64 and aarch64 AppImages and Flatpak bundles (`./build.sh deploy`,
  one shared `linuxdeploy` AppDir preparation);
- an Android arm64 APK (signed when a keystore secret exists, otherwise `-unsigned.apk`);
- an unsigned iOS arm64 IPA (`-ios-arm64-unsigned.ipa`; installation requires Apple
  signing and a provisioning profile).

Each platform uploads a `package-*` artifact; the `packages` job then merges
all available packages, even when tests or other platforms failed, into one
`OpenForkMeasure-<version>` artifact with `SHA256SUMS` and lists missing
packages in the run summary. In a public repository the `packages` job also
signs SLSA build-provenance attestations for every file listed in `SHA256SUMS`
(`actions/attest`, Sigstore via the job's OIDC token, no secrets). Users verify
a download with

```sh
gh attestation verify OpenForkMeasure-<version>-<platform>.<ext> -R speedy3wk/OpenForkMeasure
```

which proves that the file was built by this workflow from the recorded
commit. Private repositories skip the step (GitHub requires Enterprise Cloud
there). Tags also create a draft GitHub release from that
artifact; a release requires every job to pass. Signing is optional
and driven by repository secrets; see [Signing and distribution](SIGNING.md).

Metal jobs download and verify the runner's Metal toolchain. The Android job
uses the runner-provided SDK/NDK and Java 17. Android audio requires API 29 or
newer. The iOS build targets iOS 18 or newer, matching Qt's supported platform
floor.
Windows uses the matching Qt MSVC 2022 ABI package and defines
`NOMINMAX` for application and tests so Windows SDK macros do not rewrite chart
methods or standard-library min/max calls.
The native local path uses Ninja; `build.bat` (locally and in CI) initializes the
matching Visual Studio x64 or ARM64 environment through `vswhere` and
`VsDevCmd.bat`;
`build.bat setup` installs the same Qt, OpenSSL and compiler prerequisites used
for local validation, and `build.bat doctor` checks their exact locations.
Native tests are built and run before the full application, so test failures
are reported without waiting for chart compilation. Windows tests force Qt's
stderr logging; otherwise Qt Test may send failure details only to the Windows
debugger when run through CTest. Windows test executables are placed in
`<build>/tests`, not next to the application, and CTest prepends the Qt kit and
OpenSSL `bin` directories to `PATH`; the `windeployqt` copy of Qt beside the
application contains only the native platform plugin, not `offscreen`. CTest
also points `QT_QPA_FONTDIR` at the Windows font folder: the offscreen platform
otherwise searches only the Qt kit, which ships no fonts, so text metrics are
wrong and font fallback slows UI tests by minutes.
Archive write-failure tests block the exact next output path with a directory,
then remove that blocker for retry; they do not rename a directory containing
the still-open archive lock, which Windows prevents.
Until a released aqt includes the split Windows Qt >= 6.11 repository layout,
Windows and Android installation pins the upstream fix to immutable revision
`5a49f2b391ae8ee1d3c0dd87f8b33c1d49a4deb7`.
Individual jobs have bounded runtime and four build workers.

The local companion launcher is gated on Qt's process feature. iOS cannot start
an independent `QProcess`: its UI disables the action with an explanation and
direct launch requests fail.

Android capture uses Oboe/AAudio through the worker and a
microphone foreground service; a partial wake lock is held only while capture
is active. Android 10 (API 29) is the minimum so system-reported microphone
silencing can stop capture. If a device does not advertise unprocessed input,
capture remains available with a warning in the selected Input's properties;
automatic gain or filtering may affect the measured levels. When the app
returns from the background, the UI reconnects to the worker and reloads its
status; unconfirmed start/stop commands are never resent. A live view dropped
by the worker after a long pause resubscribes once and marks the gap.
The APK was exercised on an API 35 emulator without host audio (background
recording, privacy interruption, archive, resume, landscape-only layout).
Real devices and audio interfaces are not validated.

## Android build

The activity is fixed to landscape (`sensorLandscape`); the measurement layout
is not designed for portrait phone screens. The APK targets `arm64-v8a`.

OpenSSL must be shared libraries with Android-specific names, because Android
may already provide unrelated system `libcrypto.so`/`libssl.so`. With the NDK's
`toolchains/llvm/prebuilt/<host>/bin` directory on `PATH`, `ANDROID_NDK_ROOT`
set, and `patchelf` installed, the bootstrap creates `libcrypto_3.so` and
`libssl_3.so` with matching ELF SONAMEs:

```sh
cmake -DBUILD_DIRECTORY=/tmp/openssl-android-build \
	-DINSTALL_PREFIX=/path/to/openssl-android \
	-DOPENSSL_TARGET=android-arm64 -P cmake/BuildOpenSSL.cmake
```

Configure with Qt for Android and a desktop Qt (including its Linguist tools) as
host tools; the minimum platform must be API 29 or newer:

```sh
/path/to/qt-android/bin/qt-cmake -S . -B build-android \
	-DCMAKE_BUILD_TYPE=Release -DQT_HOST_PATH=/path/to/desktop-qt \
	-DANDROID_SDK_ROOT=/path/to/android-sdk -DANDROID_PLATFORM=android-29 \
	-DOPENSSL_ROOT_DIR=/path/to/openssl-android
cmake --build build-android --target apk
```

Configuration verifies that the linked and packaged OpenSSL libraries are
identical and only reference the suffixed names. It also rejects a Qt for
Android build whose Core, Network, or OpenSSL TLS plugin links the unsuffixed
`libcrypto.so`/`libssl.so`; rebuild such a Qt against the `_3` libraries.
The resulting APK is unsigned; sign it before installation as described in
[Signing and distribution](SIGNING.md#android-release-keystore).

## Workspace

### Test fixture baselines

Synthetic single-run regression samples on arm64 macOS 27.2, Qt 6.12,
Apple LLVM 21, release build with Metal. They are not sustained real-time,
device, filesystem or acoustic measurements.

- `tst_workerinput boundedConcurrentRecording`: four concurrent Measurements
  with eight Points, and rejection of the next request at the Point/Measurement
  budget. `/usr/bin/time -l`: 0.98 s elapsed, 0.21 s user, 0.10 s system,
  44,318,720 bytes maximum resident set size (includes startup, command and
  stop work).
- Eight-Point fixture, five seconds of 48 kHz input: 315 ms without and 309 ms
  with event audio; the test process reached 58,785,792 bytes maximum RSS.
- Same fixture with 70 seconds of input, crossing the 60-second event-clip
  boundary at every Point: 4173 ms without and 4143 ms with event audio; 71,270,400
  bytes maximum RSS. Every frame is retained; the event case produces two clips
  per Point within the shared budget.
- A clock-aligned 30-minute input at 4 kHz runs through the shared capture
  pipeline; its A-Leq is verified against a 1 kHz reference tone and the
  ten-second pre-roll is checked. A separate test runs 1,200 rapid retriggers
  across four contiguous clips with one compact rule reference per clip. Queue
  saturation and audio or metadata budget exhaustion are tested as failure states.

Reproduce on macOS:

```sh
cmake --build build-cmake --target OpenForkMeasure OpenForkMeasureTests -j 4
env -u OPENFORKMEASURE_TEST_AUDIO_DEVICE -u OPENFORKMEASURE_TEST_SCREENSHOTS \
    -u OPENFORKMEASURE_TEST_REPORTS QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \
    ctest --test-dir build-cmake --output-on-failure
# macOS: independent fixture timing/resource sample
/usr/bin/time -l build-cmake/tests/tst_workerinput boundedConcurrentRecording
```

### Verification scope

OpenForkMeasure verifies its own processing, not the user's measurement chain.
Microphone, interface and calibrator vary per user; they are recorded in the
report, and the in-app limits note states that instruments and regulatory
compliance are not certified. Hardware qualification is out of scope.
The synthetic suites do not exercise:

- the Linux and Windows audio input/output backends on real or virtual/loopback
  devices (capture, rejection of unsupported formats and mismatched output rates);
- multi-hour real-time capture with event audio up to the
  four-Measurement/eight-Point limit (missed frames, numerical results, CPU and
  memory use);
- a genuinely slow or full filesystem (failure states, retained level evidence).

The synthetic budget and queue tests do not establish physical filesystem
behavior. The bounded queues (32 blocks of at most 4096 frames), 10 ms drain
scheduling and 128-interval writer buffer are design limits; a faster but
incomplete recording is not an improvement.

### Jobs and preparations

Switch to **Measurements** with **View > Measurements** (also available from the side drawer).
**Measurements > New Measurements Window** opens an independent window with another view
of the same local Jobs without opening another audio stream. A draft Job has a
provisional Profile and documents local Inputs and the
microphone/interface/calibrator identification of its Points.
Job creation, Point creation and draft archival are journalled in the same
SQLite transaction as their metadata. Archived drafts are read-only.

**Prepare measurement** creates a Measurement with frozen copies of the current
Profile and all Point and chain descriptions; checks and acceptance start empty.
A preparation can be cancelled with a reason; its snapshots and observations
are kept. A draft Job can be archived once none of its Measurements is still in
preparation.

**Guided calibration check** runs in each prepared Point. Fit the documented
calibrator, enter its reference level and nominal frequency, and capture 3-300
whole seconds (default 5). The capture runs in the worker through the shared
input registry, source consumer, energy accumulator and field-check
accumulator. It stops once the requested duration is present (including the
remainder of the last input block); Stop ends it earlier, and a shorter capture
must be repeated. The inspect view shows raw Z level and deviation, fixed-window
stability, sample count and duration, input coverage and the SHA-256 evidence
digest.

Confirming copies the numerical summary, source snapshot, input-quality status
and digest into the SQLite field-check table and its journal event in one
transaction. The operator comes from the Measurement; the calibrator comes
from the Point's chain. The observation time comes from the capture start on
the worker clock. The capture must start after the preparation and match the
documented calibrator. A capture already documented for the Point is rejected.
The journal summary is independent of the capture archive.

A complete, unclipped pre-check with at least two one-second stability windows,
a range at most 0.5 dB and an absolute deviation of at least 0.1 dB offers a
gain adjustment while the preparation is unrecorded. Confirming it sets the
Input gain (not the reference-channel offset or the FFT calibration file),
stores the adjusted chain and its Pa/full-scale factor in the preparation, marks
the Point's earlier pre-checks as outdated and journals `acoustic-gain-adjusted`.
If the transaction fails, the previous gain is restored; a failed restoration
is reported. A changed live source or Job chain blocks the adjustment. After an
adjustment, Recording requires a repeated complete pre-check. The prepared
pressure factor applies to raw recorder samples, which are taken before the
Input gain, so it is applied exactly once. Reports show the applied gain,
pressure factor and the IDs and digest of the check that set it.

After the stopped Recording is verified, the same dialog captures **post**
checks with the frozen Recording pressure factor; they must start after the
Recording ended and cannot adjust gain. Disconnects use the worker status path,
and quitting is blocked while a capture is active, as during a Recording. The
report lists each post-check with its post–pre deviation.

### Measurement report export

Each Measurement offers **Export Report…** (*Measurement report* /
*Messbericht*), also before Recording and for cancelled preparations. Select
a report language (English and every language with catalogs in `translations/`)
and an existing local directory. A new readable
`<job>_<measurement>_<yyyyMMdd-HHmm>Z` directory (UTC; `-2`, `-3` … if it exists)
contains `<same name>.pdf`, `<same name>.json` and `manifest.json`; existing
exports are not overwritten. The PDF has A4 pagination, report identity/digest and
page numbers. It lists the immutable Measurement chain, original Profile/source
references, every retained check, captured observation availability
and quality counters, and the Measurement journal. Missing pre/post checks,
time series, uncertainty, corrections and normative assessment are
marked as missing; an observation never becomes an accepted check.
Original operator/Profile declarations stay in their stored language.

The report snapshot is read from SQLite in one transaction, not assembled from
mutable QML models. PDF and JSON use this same frozen snapshot. The manifest
binds their exact byte sizes and SHA-256 digests and records the HTML template set,
its SHA-256 and the language the PDF was rendered with (`rendering`), and an export event records the
report identity/manifest in the Job journal. The complete file set is staged in
the chosen directory and published by a directory rename; write/render/rename
errors are reported. If journal persistence fails,
only the just-created bundle is removed, with a notification if cleanup
cannot complete. Filesystem publication and SQLite journaling are not one atomic
transaction: a process/power failure between those steps may leave an intact
unjournaled bundle. Reports have no signature, trusted external timestamp, PDF/A or
accessible-PDF certification, reviewer release or original-audio backup.
Archive reads, PDF rendering, hashing and clip copies run on a worker thread for
every export; the UI thread only prepares the request and publishes the result.
The worker thread belongs to a thread pool that the Workspace owns for exports:
one thread at low priority (`QThread::LowPriority`), for local and remote exports
alike, so Recording, capture and remote status keep their latency. Destroying the
Workspace discards a queued export, waits for the running one and removes its
staging folder; a report is never published after that.
The published folder and subfolders are 0755 and files 0644 on POSIX.

The report text, headers, footers and the level chart use the bundled Roboto
(`fonts/Roboto`, compiled in through `fonts/fonts.qrc`), registered once with the
font database by `report::reportFontFamily()` before the first report is rendered,
so a PDF looks the same on a host without system fonts, and the PDF embeds
Roboto Regular and Bold. Roboto is licensed under Apache-2.0; its license text is
compiled into the resources and installed with the application
(`share/licenses/OpenForkMeasure/Roboto`, `Resources/licenses/Roboto` in the macOS
bundle). Every target that renders reports lists `fonts/fonts.qrc` in its resources.
The UI uses Roboto too: `appfonts::install()` makes it the application font in
the app and in every UI test, so layout tests measure the same text on every host.

#### Remote report protocol

A remote client exports a report through the measurement host with four messages,
each a request and a reply on its own TLS connection; they need the pairing of
the other remote messages. The host renders the report; the client downloads the
finished bundle.

| Message | Request fields | Reply |
| --- | --- | --- |
| `reportBegin` | `measurementId`, `recorded`, `language`, `layoutId` | `{state: "pending", transferId}`, or `error` (invalid request, unknown layout, no workspace, a busy host, too many transfers) |
| `reportStatus` | `transferId` | `{state: "pending"}`, `{state: "failed", error}` or `{state: "ready", reportId, folder, files}` (`files`: `name`, `size`, `sha256` of the snapshot, the PDF and `manifest.json`) |
| `reportChunk` | `transferId`, `name`, `offset` | `{name, offset, data}` with at most 64 KiB, base64 (ready transfers only) |
| `reportEnd` | `transferId` | `reportEnd`; releases the transfer |

`reportBegin` validates the request, starts the Workspace's asynchronous export
(the same pipeline as a local export) and answers at once, so the host keeps
serving its other requests while the export stages on the low-priority thread.
The host runs one export at a time; a `reportBegin` meanwhile is answered with an
error that says the host is busy. The host keeps at most four transfers. A
transfer expires ten minutes after the last request that named it; `reportStatus`
and `reportChunk` renew it. `reportEnd` and expiry remove the transfer and its
folder in the host's report storage. A transfer that ends while its export is
still staging only waits for the export to finish and then removes the folder; the
export stays journaled in the Workspace like every export.

`Client::exportReport` polls `reportStatus` 300 ms after `reportBegin`, then at
intervals that grow by half up to 2 s, for at most 10 minutes (the host's
`failed` text or a timeout ends the export with an error); three failed polls in a
row end it too. It stops when `Client::cancelReportExport` (`Host::cancelExport`,
the Cancel button of the export sheet for a remote host) is called or the
connection is dropped, and sends `reportEnd` for the transfer. A `ready` reply is
validated: names are checked as safe file names, sizes and hashes
are verified while downloading, and an existing folder gets a numeric suffix.

The same pipeline exports the clips selected in Events without a report: no
snapshot and no PDF, but the same clip verification, staging, SHA-256 hashing,
`manifest.json` (kind `measurement-event-audio-bundle`), unchanged-Measurement
check, rename, permissions and Job journal entry
(`measurement-event-audio-exported`). Its folder name carries the suffix `_events`.

Report layout lives in the embedded HTML resources under
`src/report/templates/`: document, point, check and field templates.
CSS/markup stay there; data selection, localization and numeric semantics stay in
the C++ renderer. Templates use only named `{{placeholder}}` substitutions and the
HTML/CSS subset supported by Qt's `QTextDocument`; there is no JavaScript, runtime
template download or template-engine dependency. User values are HTML-escaped
and inserted once, so literal tags and placeholder-like input cannot change the
template. Missing resources or unknown placeholders stop generation.
Tests load the same resource bundle used by the app and check English and translated output,
literal-input handling, retained revisions, unavailable captured values,
manifest integrity, frozen exports and failed-export rollback.

The database is separate from project/autosave files, under the application's
platform-specific data directory at `workspace/workspace.sqlite`. A project
export does **not** include the Workspace. A Point keeps the Input UUID and a
snapshot of its setup; the live Input stays editable. Workspace schema 5
is the only format; a database with any other or no schema version is
discarded and recreated atomically as an empty Workspace. SQLite uses foreign
keys, WAL and FULL synchronous commits; this is neither a power-loss
certification nor a tamper-proof evidence archive.

The Profile catalog holds the built-in audience and occupational Profiles and
the custom Profile described in [Measurement profiles](README.md#measurement-profiles);
each built-in Profile carries a revision, and a Measurement keeps the snapshot of
the revision it was prepared with. Occupational Profiles assess the area level
at the microphone position. Each Measurement keeps its own pre- and
post-checks; when a Recording starts, a matching Input calibration is adopted as
the Point's documented calibration.

The shared recorder integrates Z energy and reuses the shared A/C weighting and
Fast/Slow meters on those same samples. It persists weighted statistics in the
same source/archive consumer and reports them from that evidence. Its LCpeak
(parabolic intersample interpolation) is tested against the IEC 61672-1 C-peak
tone-burst reference differences; this verifies the software method only, not
an IEC instrument class.

The software method is verified by the tests listed in
[IEC conformance](IEC_CONFORMANCE.md); instrument class, DIN conformity and
acceptance by an authority depend on the user's measurement chain and are
judged by the person responsible for the Measurement. The operator starts and
stops each Recording.

Build with `-DOPENFORKMEASURE_BUILD_TESTS=ON`, then run
`ctest --test-dir <build-directory> --output-on-failure`.
The Workspace and worker tests cover analytic sample integration and block invariance,
metadata restart persistence, Profile snapshots, invalid inputs, archival,
concurrent views, schema rejection, storage errors, journal rollback,
per-Measurement snapshot isolation, non-reuse of checks, observation provenance and
numeric validation, and cancellation. An offscreen QML integration test exercises
the preparation and guided check dialogs against a temporary SQLite Workspace.
Distributable bundles must include the SQLite driver.

### Input acquisition

Analysis and Measurements use the same Inputs. A Point references an Input by
its UUID and freezes its configuration in the preparation.

Analysis reads samples through `audio::Client::openInput` -> `InputDevice` ->
`InputSource::writeData`. A Recording subscribes to the same worker-owned native
input registry and uses the shared capture and consumer components.

Source selection, channel routing, gain/level adjustment, weighting and
calibration-file facilities are shared where their semantics fit. `Meter`
supports both rectangular 125-ms/1-s means and exponential Fast/Slow time
weighting in the same class. The **Input options** offer **Moving average**
and **Fast / Slow: exponential**. Exponential Fast/Slow is the default,
including files without `levelResponse`; FFT bin averaging is unaffected. The
choice is saved, restored, cloned, exposed through remote Measurement metadata
and included in source snapshots. Switching resets level history and numeric
peak hold instead of mixing responses. In exponential mode, the sampled peak and
time-response maxima are held since reset, not interpreted as rolling-window
peaks. Invalid input makes the exponential response unavailable until reset.
Sample-rate changes reset it.

The recorder's Z adapter delegates Fast/Slow and maxima to that same
`Meter`, with no independent exponential formula; it adds pressure scaling
and the sample-energy summary. The desktop recorder requires an
exponential source selected **before** creating its preparation; a Moving
average source is rejected.
For exponential sources, Numeric Leq reads source-owned
sample-energy windows, not UI-timer snapshots. OFM weighting is applied
once per curve and the identical weighted sample feeds Fast, Slow and Leq.
`math::Leq` and the integration tree reuse `EnergyAccumulator` for
compensated second energies.
All selectable 1--120-minute windows share one bounded history per curve.
Values describe the latest complete sample-aligned second and are unavailable
until the entire selected window is present and valid. A partial second is never
stretched into a full second; silence is `-inf`, not missing data.
Reported input discontinuities, rejected packets and relevant chain changes
reset coverage; non-finite samples invalidate every window containing their
completed second. These are sample-count windows, not a guarantee of
wall-clock continuity where a backend does not report loss.
Moving average sources keep timer-based Numeric Leq.
The remote level packet carries the same source-computed Leq windows;
viewers do not integrate them again. Values missing from a packet remain
unavailable. Level packets carry silence as `"-inf"` and unavailable
values as `null`; neither decodes as zero dB.
The shared integration tree uses double precision and has capacity for
all 7,200 seconds of the 120-minute choice.
Source gain, reference-channel
offset, frequency calibration, acoustic pre/post checks and location correction
are separate adjustments and must not be treated as interchangeable or applied twice.

### Shared native input ownership

`audio::Client::openInput` routes local Measurements through
`InputStreamRegistry`, not directly into repeated plugin opens. Compatible
subscriptions with the same device ID receive distinct logical
`audio::Stream` handles from one native plugin stream. The original interleaved
Float32 bytes and all available native timing/quality flags reach each
`InputDevice`; each Input source applies its own channel/FFT
analysis and offers its raw archive subscriptions.

Logical close is idempotent and removes only that subscriber. Closing a handle
waits for in-flight packet fanout, so its endpoint may then be destroyed safely.
Endpoints and logical handles must be opened/closed on the owner's thread, and
each endpoint's handle must be closed before its endpoint is destroyed.
The last removal schedules native shutdown on the owner event loop; immediate
compatible source reconfiguration can rejoin without reopening the device.
The native endpoint stays alive until the backend destroys its stream,
including asynchronous WASAPI shutdown. A new subscription while shutdown is
pending fails; it never creates a competing native stream.
Incompatible rate/channel requests and duplicate endpoints also fail
without disturbing existing Inputs. There is no implicit resampling or channel
remapping. Actual backend rate, channel count and buffering depth are preserved.

Rate-change notifications reach every logical stream. Delivery is paused across
a native-thread rate change until subscribers have received the new format, so
no packet is delivered under an old rate. Active Recordings
terminate on that notification. Native input disappearance closes all subscribers and
is logged. Different device IDs remain independent; aliases referring to the
same hardware through different driver/plugin IDs are not detected.
Callback fanout is serial and uses synchronization.

Tests use injected native streams and cover one-open/eight-subscriber fanout,
exact timing/bytes, separate devices, independent/idempotent stop, actual
rate/depth, incompatible formats, same-turn reattachment, asynchronous shutdown,
native loss, cross-thread rate changes and concurrent packet delivery/endpoint
destruction.

### Worker-owned desktop inputs

The desktop installs a transport opener before creating any Measurements. For
CoreAudio, WASAPI and ALSA, `Client::openInput` opens an authenticated local
worker subscription instead of a native desktop input. The worker uses the same
`Client::openInput` / plugin / `InputStreamRegistry` path, with no second
backend or FFT/level implementation. `InputDevice`,
Input channel routing and analysis receive the
original Float32 bytes, native timing/flags, actual rate and buffer depth.
Output/generator streams stay in the desktop path. The desktop shares each remote
subscription among its Inputs through a second registry.

ASIO belongs to the desktop registry, because its plugin couples input and
output to one loaded driver. The worker leaves the ASIO plugin to the desktop
and rejects ASIO opens, so Recording uses a non-ASIO input. iOS captures in
process through its native path.

Each device observer has a dedicated authenticated socket. After `input-open`
acknowledges the actual format, it carries length-prefixed binary protocol-1
packets with unchanged native Float32 payloads and integer frame/timing metadata.
Header integers are little-endian; native sample bytes are not converted because
both processes run on the same host. Bounds are 64 channels, 4096 frames per
native packet, 16 preallocated callback queue slots and a transport write queue
of four maximum-size packets. Unsupported/oversized input fails;
there is no resampling, truncation or fallback to a competing desktop
input, which limits supported desktop device formats accordingly.
The callback only enqueues; socket encoding/writes happen on the worker event
loop every 5 ms, which adds transport latency.

A slow observer is disconnected when its write budget is exceeded, independently
of other subscribers. Callback queue loss preserves frame gaps and
`InputRejectedBefore`; malformed packets, worker loss, native disappearance and
a five-second delivery timeout terminate the affected desktop input.
Unexpected stream destruction sets the Input error state.
Native rate changes are sent after queued old-rate packets and before resumed
new-rate packets; Recordings terminate on reconfiguration. A reconnect starts a
new stream and is never treated as uninterrupted Recording.

Opening an Input attaches to the existing worker or launches this
application's companion. Startup/authentication/open failures surface as Input
errors. A companion without the bridge capability must be stopped while
idle and restarted from the current executable; it is not replaced forcibly.
Initial connection/open is synchronous and bounded; steady-state delivery is
event-driven. Disconnecting the Workspace's status client does not close these
separate audio subscriptions. Closing a Measurement detaches only its handle;
closing the last observer releases that device. The idle worker stays available
until explicit shutdown, which is refused while any input subscription is active.

Subprocess tests cover eight independent observers sharing one synthetic native
input, the desktop registry/analysis byte path, actual rate/depth,
timing and exact sample bits (including NaN payloads), independent close,
format conflicts, rate changes, native loss, UI stalls, bounded slow-reader
isolation, status and shutdown refusal.

### Recording

**Recording / status** opens a prepared Measurement; starting it asks for
confirmation. Before the request is frozen, `Workspace::prepareRecording`

- switches on the Input of every Point and binds it again; a missing Input, an
  ASIO Input or a generator-loopback channel stops the start, and the
  Measurement stays in preparation,
- adopts a matching Input calibration as the Point's documented calibration,
- requires a repeated captured pre-check after an acoustic gain adjustment and a
  location correction determined at the Point's own position,
- freezes per Point the pressure factor from `Workspace::preparedPressureScale`:
  the captured calibration's Pa/full scale, otherwise
  `math::Calibration::pressureScaleFromGainDb` of the Input gain.

The recorder applies this factor once to the raw samples. Analysis gain,
polarity, filters, reference offset and microphone frequency correction act on
Analysis only. The preparation, checks, Input/channel/device bindings, pressure
factors, event-audio budget and time zone are frozen in the journal event
`measurement-recording-requested` before dispatch; from then on pre-checks,
cancellation and preparation-only report export are unavailable. The Workspace
state is **recording requested** until the authenticated worker reply confirms
that capture started. Stopped Recordings are verified for post-checks and the
report as described below.

The worker supports at most four simultaneous Measurements and eight total Points.
Each Point uses the `SourceCapture` -> `SourceArchiveConsumer` ->
`BlockEnergyWriter` -> `TimeSeriesArchive` chain and the same native registry as
ordinary desktop Measurements; it opens no parallel plugin/device path.
Per-Point 32-slot raw queues accept at most 4096 frames and 64 channels per packet.
Callbacks enqueue; the worker event loop drains bounded batches and periodically
commits pending energy intervals (nominally about once per second). This gives no
realtime, unlimited-throughput, bounded disk-latency or power-loss guarantee.
At the maximum channel count the raw queues alone may use approximately 256 MiB
across eight Points, plus archive/DSP/observer overhead.

The status dialog shows committed Leq(Z), sampled peak, exponential Fast/Slow
and maxima, plus the corresponding A/C statistics from the shared filters. It also
shows pressure factors, actual rate, committed/dropped frames and invalid/clipped
samples. A level without valid samples is shown as unavailable and silence as
`-inf`. Archives retain
Z and A/C statistics with a 20 uPa pressure reference.

Each Measurement has a `recordings/<measurement UUID>/measurement.json` manifest under the
worker state directory and hashed archives in Point-UUID subdirectories.
The manifest is atomically replaced, but is not a signature and is not
transactionally atomic with SQLite or the individual Point files.
The archive path is displayed. Multiple Points attach sequentially; there is no
sample-synchronous multi-device start or verified UTC alignment.
A Recording keeps its frozen configuration when the desktop source is later
edited or disabled. Closing its dialog/window or disconnecting UI control does
not stop it. A known or unconfirmed active Recording prevents ordinary app exit:
return to stop it, or keep the application minimized.
After a confirmed exit, the worker first checks for active or uncommitted
Recordings and acknowledges a request to stop when unused. It stays alive
until all input and control connections have closed; another client or any
later active capture keeps it running. A failed confirmation leaves the
application open with an error. No process is forcibly terminated.

**Stop recording** detaches via the registry barrier, drains pending samples and
closes the archives. Missing data, native loss, rate changes and storage
failures stay visible; another independent Measurement is not stopped. Stopped
Measurements release their raw queues and archive locks. A storage-state commit failure
is reported as `persistence-error`, not as a successful stop acknowledgement.
Once storage is available, Stop retries the retained terminal state without
restarting capture or discarding recorded samples.
The input health check compares progress over five-second polling windows, not
a precise last-packet timeout. Packet/queue gaps stay visible in archive quality.

A lost start reply has an unknown outcome. Reconnect and refresh that Measurement;
resending its identical frozen request cannot overwrite or restart
existing evidence. On worker restart, persisted `starting`/`recording` manifests
become `interrupted`, without reopening devices or assuming continuity.
Retained status summaries do not replace revalidating the hashed archives.
Unreadable or malformed manifests prevent worker startup.
Event audio is opt-in and limited to triggered clips, not continuous Recording.

### Recorded evidence, post-checks and report reuse

After a confirmed stop, **Verify archives for post-checks and evidence report**
opens each Point archive with its existing lock, recovery, hash-chain
and closure validation. An active/locked archive, different immutable request,
wrong Measurement/source/channel/pressure binding, absent data or damaged chain
is rejected. `stopped`, finalized `incomplete` and `interrupted` manifests are
verified the same way. An `interrupted` Recording whose archive has its closure
is a normal verified Recording. Without a closure the archive is accepted when
its hash chain is whole and holds no gap or invalid sample; the report then
states that the Recording ended irregularly and was recovered. A Recording that never wrote a chunk is rejected.

The immutable SQLite import event retains manifest SHA-256, archive-chain roots,
actual sample rates, pressure factors, sample durations, quality counters and
worker-system-clock times/provenance. Leq(Z) and sampled peak are derived from
validated original energy totals through `EnergyAccumulator`,
not copied from runtime status or calculated by a second report engine.
Incomplete input keeps aggregate levels unavailable; counters stay visible.
Clipping and uncertain clock intervals stay visible even when input coverage
is complete. Identical verified imports are idempotent; different replacement evidence is refused.

A post-check is a guided calibration capture after the verified Recording end.
The report lists it with the post–pre deviation next to the frozen pre-checks,
or states that no post-check was made.

After Recording, the same report export adds the recorded results;
it uses the same embedded HTML field/point/check templates, PDF renderer, frozen
JSON snapshot, staged SHA-256 bundle and journal rollback. Reports, in English
and every shipped language, include recorded levels, quality, archive
references and pre/post history, with missing checks marked as missing.
The standard report does not copy original archive chunks or audio. Selected
event clips can be exported with the recorded report (all clips of the Recording,
at most 4096) or alone from Events (the selected clips): their metadata and audio are
verified into a private staging directory, the manifest records hashes, and a
publishing or journal failure is reported and rolled back where possible.
Verification covers the copied files.

Synthetic subprocess tests cover native sharing, UI disconnect/reconnect, exact
archived energy, forced worker loss, interrupted recovery, failed partial starts,
rate/device loss isolated from another Measurement, the four-Measurement/eight-Point
limits and manifest write failure. QML tests run prepare/start/stop through the
dialog and inspect the resulting archives in both themes and narrow/
large-font layouts.

### Captured check processing

The source/archive consumer observes a pre- or post-check on the **same
selected raw channel** as the archive, using `FieldCheckAccumulator` and
`EnergyAccumulator` on the archive's sample queue. Samples
are scaled with the archive's pressure factor; the declared reference level
enters only the deviation. Source snapshot, Measurement/Point IDs, scaling and
check phase accompany the result. Every capture produces a new observation; an
Input calibration is reused only through the adoption described under
[Recording](#recording).

Before consuming any queued block, a requested check's phase, reference level
and nominal frequency are committed with the source start (schema 2). They
cannot be changed or removed when recording the result. A start without a
requested check is written as schema 1.
`fieldCheckState()` distinguishes `NotRequested`, `Pending` and `Recorded`.
Interrupted capture, a crash between source closure and check-result commit,
or a missing requested result stays `Pending` after recovery.
`inputComplete()` describes input coverage only; the check result is the
separate `fieldCheckState()`.

Stability is the max-minus-min of complete, sample-counted **one-second Z-energy
windows**, not the range of arbitrary audio packets or GUI timer readings.
At least two complete windows are needed to report that range. A partial final
window is counted separately and excluded from the range, but included in total
energy and duration. Silence, non-finite values, clipping and discontinuities
cannot produce an apparently stable check. Gaps/native position jumps invalidate
continuity. Failed archive writes keep their retry semantics without
integrating the same check samples twice. `archiveComplete` stays false during
capture, after a failed final commit, and for incomplete terminal input, including
a loss at the end with no subsequent packet.

After the source closure commits, the consumer atomically writes
`field-check.ofmfc`: a schema-1 machine-observation summary (compact JSON plus
SHA-256), bounded to 1 MiB including the digest. It binds the Measurement/Point,
exact source-start payload digest and source-closure digest, and records the
phase/reference, raw energy/peak/counters and fixed-window extrema/counts.
Recovery validates the strict shape, checksum, bindings, count/duration
relationships, derived levels and raw energy/peak/clipping against the committed
chunks. A result cannot be replaced; an exact repeat is idempotent.
Missing or damaged prerequisite evidence is rejected. Archives without a
requested check have no check result.
Failed check-result commits are reported and retryable; the consumer cannot
claim finished until both source closure and requested observation are committed.
Failed acoustic observations (silence, clipping, invalid input) are retained.
`persisted` is separate from technical input coverage.

The stored fixed-window summary is read back as written. Checksums detect
changes to the file; the
Workspace journal records which checks exist, and a deleted result leaves the
source-start request visibly pending. The nominal frequency is declared by the
operator.

The Workspace evaluates the observation (`workspace_capturedchecks.cpp`): a
calibration check is usable when the capture is complete and unclipped and its
stability range over at least two one-second windows is at most 0.5 dB. A
absolute deviation under 0.1 dB confirms the Input calibration; at least 0.1 dB
can be applied as a confirmed gain change, after which a repeated pre-check is
required before Recording.

### Native timing on the macOS input

`audio::InputTiming` is the shared audio-side metadata type; the queue's
`SampleTiming` name is an alias of it. `InputDevice`
accepts packet metadata through `writePacket` in addition to byte-only
`writeData`. Its packet observer runs before the analysis callback, once per
delivered packet. Byte-only writes supply empty timing every time; they cannot
reuse the previous packet's position or timestamp. Callbacks are configured
before input starts.

The CoreAudio input callback respects `AudioTimeStamp` validity flags:
valid nonnegative integral sample positions below 2^53 are copied; valid host
time is converted using `AudioConvertHostTimeToNanos` into the native monotonic
clock domain when representable by signed 64-bit nanoseconds. Invalid supplied
fields set `TimestampError`; no positions are made up. Missing flags stay
unavailable. The adapter does **not** substitute callback arrival time, claim
UTC, or turn the host clock into a wall clock.

The raw capture queue preserves this timing. The channel writer uses
native positions to detect device jumps independently of queue overflow,
invalidates continuous time response on discontinuity, and persists the
monotonic start and quality flags. Absolute native sample positions are
not part of the interval schema. With no trustworthy UTC mapping,
`ClockUncertain` stays set even when native monotonic timing is available.
`inputComplete` is only technical input coverage, not verified clock
accuracy or calibration.

CoreAudio's initial input buffers are **only enqueued**, not passed
through the input callback as if their allocated contents were recorded audio.
Failure of initial enqueue disposes the queue and reports the native error.
Only actual input callbacks deliver data to the endpoint. Output
buffer priming is separate.

Synthetic tests verify packet/byte-only equality, timing reset on byte-only
writes, queue-loss flag composition, native-position discontinuity and binary
archive timing readback. macOS tests also exercise the real host-time conversion
and native validity/position boundaries. ASIO and iOS use byte-only writes and
report timing as unavailable. ALSA timing is described in "Native backend
robustness" below.

### Native timing and silent packets on Windows

The WASAPI input requests device position and QPC position from
`IAudioCaptureClient::GetBuffer`. QPC is already expressed in 100-nanosecond
units by this API, not raw counter ticks; conversion to signed nanoseconds is
range-checked. `TIMESTAMP_ERROR` leaves both position outputs unavailable and
sets the error flag. `DATA_DISCONTINUITY` is forwarded independently. No UTC
mapping is claimed.

Every available packet is drained before the next event wait. A native
`SILENT` packet delivers the actual number of zero-valued Float32 frames to
the same input/analysis endpoint instead of omitting that time.
The zero buffer is allocated once, bounded by the negotiated capture-buffer
size, not per packet. Invalid packet size/missing non-silent data
and native get/release errors are logged and stop the input loop; cleanup
destroys the source stream.

Portable tests cover 100-nanosecond conversion and its exact overflow boundary,
timestamp-error/discontinuity flags, and synthetic timed silence through the
input, analysis callback and archive readback.
API semantics: [Microsoft GetBuffer documentation](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudiocaptureclient-getbuffer).

### Native backend robustness

Every backend delivers through the `Stream`, shared input registry and
`InputTiming` contract. A lost device ends its stream
through `Stream::close()`, so consumers observe source loss instead of a
stalled input.

- ALSA transfers one 1024-frame period per call from a four-period buffer and
  delivers only the frames actually read. Read errors deliver nothing; they are
  recovered with `snd_pcm_recover()` and the next packet carries
  `DeviceDiscontinuity`. Capture packets report the delivered frame position and,
  when the PCM supports it, a `CLOCK_MONOTONIC` start derived from
  `snd_pcm_htimestamp()` minus the buffered backlog. Unrecoverable errors or a
  two-second stall close the stream. Enumeration offers the `default`,
  `pipewire` and `pulse` PCMs when present, plus `plughw:` cards, without
  holding the device-list lock while probing. Stop uses `snd_pcm_drop()`.
- WASAPI opens the device at its mix-format channel count and selects the
  requested channels itself; requesting more channels than the mix format
  provides is rejected instead of up/down-mixed by Windows. Device invalidation,
  a two-second event timeout or any capture/render error closes the stream. An
  `IMMNotificationClient` refreshes the device list. Audio threads join COM as
  MTA and register with MMCSS (`Pro Audio`, link library `avrt`); close stops and
  joins the thread before releasing the client or closing its endpoint.
- CoreAudio always re-enqueues input buffers, falls back to numbered channel
  names, uses `kAudioObjectPropertyName`/`kAudioObjectPropertyElementName`,
  removes every property listener it registers, and closes the stream when
  `kAudioDevicePropertyDeviceIsAlive` or `kAudioQueueProperty_IsRunning`
  reports device loss.
- iOS configures `AVAudioSessionModeMeasurement`, checks session errors, reads
  back the actual session sample rate, primes input queues without delivering
  unfilled buffers, honours `ShouldResume` after interruptions (otherwise the
  stream closes), rebuilds queues after a media-services reset, and flags the
  first packet after a restart as `DeviceDiscontinuity`. Queue stop/dispose
  happens exactly once and before the endpoint closes.
- ASIO converts every standard PCM sample type, including 16/18/20/24-bit
  samples in 32-bit containers and both byte orders; Float64 buffers receive
  8-byte doubles. Unsupported (DSD) types reject the device instead of
  terminating the application. A driver reset request stops the current driver
  and re-enumerates.

The ALSA timing arithmetic and ASIO sample conversion are portable headers
covered by `tst_sourcecapture`. The Linux, Windows and iOS backends are compiled
in CI and not validated on physical devices; CoreAudio is exercised by
the optional BlackHole smoke test in `tests/README.md`.

### Draining an attached source to its archive

`SourceArchiveConsumer` connects a `SourceCapture` handle to the
per-channel energy/time-response writer. It opens no audio devices, changes no
source settings and never closes the analysis input. The caller must provide
an open, empty archive with the same sample rate and a determined
Pa/full-scale factor; source gain is not interpreted as acoustic
calibration. A fresh zero-based source cannot append to an old archive and
pretend continuity. Each `SourceCapture` permits one archive-consumer claim.
Do not also call `tryPop` from another consumer.

Construction commits the immutable source configuration before any queued
block is consumed. Storage failure throws, releases the consumer
claim and leaves queued input available for retry. An existing start record
cannot be rebound to a new capture, even if no chunks were committed: a new
capture is a new segment, not proven continuity after interruption.

Each `drain()` accepts a bounded number of blocks (1-65536). If an automatic
flush fails after a block was popped, the consumer retains that exact block
for retry before popping anything else. `flush()` can commit buffered intervals
without claiming the source ended. When the source publishes a terminal state,
drain verifies the queue is empty, flushes the final buffer and
commits the source closure before reporting `finished`. Publication is acquired before the empty-queue
check, so concurrent final input cannot be skipped. Source producer calls and
closure must be serialized by the producer's input mutex.

`inputComplete` is a narrow technical result: deliberate source stop, at least
one sample, all observed frames committed, no dropped/rejected input or
counter overflow, and finite selected-channel samples. Configuration changes,
malformed input, invalid samples and input loss are never normal completion.
The status retains source end reason, total input/loss counters, committed
frontier and trailing missing frames. A final overflow cannot
disappear for lack of a later interval to carry `GapBefore`.
`finished` means final drain/flush finished, **not** that input was complete.
Neither property establishes acoustic calibration, trustworthy timestamps,
norm compliance or power-loss durability.

The source closure is persisted and checked on archive recovery (see below).
Re-reading only the chunks cannot establish whether trailing data was
lost or a normal stop occurred. Destruction before finalization warns instead of
flushing implicitly or claiming success.
The consumer runs on a caller-owned non-callback thread; Measurement Recording
owns and drains it on the worker event loop.

Synthetic tests cover `InputDevice` -> source capture -> bounded
consumer -> archive, exact-once retry after write failure, failed final flush,
end-of-input overflow, invalid samples, source changes, single-consumer ownership,
archive mismatch/recovery rejection, and concurrent producer closure.

### Persistent source closure

After final interval commit, `source-closure.ofmsc` stores the source UUID,
unchanged configuration snapshot, native channel count/selected channel, end
reason, observed frame count, dropped frames, rejected blocks and counter
overflow state. It binds these to Measurement/Point IDs, sample rate, pressure
scaling, chunk count, final chunk SHA-256, committed sample frontier, known gaps
and invalid-sample total. It is not a measurement signoff or calibration certificate.

The closure is a compact UTF-8 JSON object followed by its 32-byte
SHA-256 checksum. All 64-bit counters use decimal strings, not lossy JSON
numbers. Reads and writes are bounded to 1 MiB including the checksum; unknown
fields, unsupported versions, malformed counters and inconsistent accounting
are rejected. Known gaps plus trailing missing frames must equal dropped frames;
after counter overflow only lower-bound consistency is possible and completion
is always false. A present but invalid, unreadable or linked closure fails
archive opening instead of falling back to an unfinished archive.

Writing uses the archive writer lock and `QSaveFile` without direct
write fallback. An existing closure is never overwritten; repeating the exact
same finalization is idempotent. Finalized archives reject further appends,
including after reopening. Failure to commit the closure leaves the consumer
unfinished and retryable without rewriting already committed chunks.

Aborted archives without a closure remain readable but do not establish
normal completion. Deleting a final chunk while retaining the closure causes
recovery to fail. The checksum is **not a signature**: deletion of the closure
or coordinated rewriting of the entire archive cannot be proven without an
external trusted manifest. Atomic replacement is not a tested power-loss or
filesystem/hardware durability guarantee. Recording manifests provide
start/stop/crash classification; there is no external backup or signoff.

### Source configuration before the first archived sample

`source-start.ofmss` records schema 1 (ordinary source) or schema 2 (requested
field check), Measurement/Point IDs, sample rate, pressure
scaling, source UUID/snapshot and physical channel selection. It uses the same
bounded checksummed JSON reader and atomic writer as source closures. The
archive writer lock covers both records. A source start can only be introduced
before the first chunk; repeating identical configuration is idempotent and
changes/overwrites are rejected. This records the consumer's attachment
configuration, not a native capture timestamp or completed calibration.

After an interrupted consumer, recovery retains the source start and committed
chunks without claiming normal completion. An archive without a start record
remains readable. Present but malformed, mismatched, unreadable or
linked start records fail opening.

Closures for started archives use schema 2 and include the exact SHA-256
of the start record's payload. Both channel/source configuration and this
digest must match on finalization/recovery. Removing or changing the start
record while retaining a schema-2 closure therefore fails recovery. Schema-1
closures (archives without a start record) remain readable and are not rewritten.
Deletion of both records or a coordinated rewrite still requires external
trusted evidence to detect.

### Sample-continuous Z time response

The separate `ZLevelDetector` reuses `EnergyAccumulator` for original sampled
energy/peak/count diagnostics and adds unweighted exponential Fast/Slow responses
and their segment maxima. Each supplied sample updates mean square with
`y += (1 - exp(-1 / (rate * tau))) * (sample² - y)`, using time constants
0.125 s and 1 s. The coefficient uses `expm1` and the update uses fused
multiply-add. Calibration is applied in the logarithmic domain, avoiding
overflow from squaring extreme finite calibration factors.

State persists across arbitrary input block boundaries; it is not a rectangular
moving average, UI-timer integrator or peak-hold approximation. A new segment
starts from zero response, including its initial settling behavior. Silence is
valid negative-infinity level; no samples is unavailable. The maxima are
time-weighted maxima, not sampled pressure peaks.

A non-finite sample or capture discontinuity makes all time responses
and their maxima unavailable for the rest of that segment; later valid samples
do not restore validity. Raw-energy diagnostics continue
to count the supplied positions, without adding missing samples or duration.
`reset()` starts a new analysis segment; an acquisition caller must retain
the gap/invalid interval in the archive and must not present reset as continuous
recovery. Result validity denotes technical sample continuity only, never
calibration acceptance, regulatory suitability or instrument-class validation.

Analytic tests cover step rise/decay at 8, 44.1, 48, 96 and 192 kHz, impulse
maxima, exact block partition invariance, pressure calibration, silence/empty
inputs, discontinuities, invalid inputs/count overflow and extreme finite
values. They also pass with address/undefined sanitizers.
The detector feeds the shared hardware/synthetic channel consumer,
archive, imported evidence, reports and live UI. Analysis and recording use
the same frequency-weighting core described below. Spectra, true-peak
estimation and personal-exposure procedures are not provided.

### Shared frequency weighting

The shared A/B/C filter uses matched low-frequency poles and two first-order
low-pass sections for the analogue high-frequency roll-off. The closed-form
starting design uses two identical sections that match the analogue response at
the reference and at 64% and 96% of `min(20 kHz, 0.44 * sample rate)`. Where
that design deviates by more than 0.02 dB from the analogue curve within
10 Hz to `min(20 kHz, 0.46 * sample rate)` (below about 80 kHz), the two sections
are refitted with different zeros and poles by a Levenberg-Marquardt fit with
reweighted residuals (approximately minimax) from a few fixed starting points
and are kept only if the maximum deviation drops by at least 10%. The fit runs
once per curve and sample rate at construction (about 1 ms, cached); the cost
per sample is unchanged. The deviation from the analogue response in that band
falls from up to 0.2 dB to at most 0.035 dB at every tested rate from 16 to 192 kHz (below
0.01 dB from 96 kHz). The final digital response is normalized
against the analogue curve at 1 kHz for rates of at least 4 kHz. At lower
rates, an in-band reference at one quarter of the sample rate retains the
analogue 1 kHz normalization. Filter state and coefficients use double
precision. [IEC conformance tests](IEC_CONFORMANCE.md) check the weighting at the
standard's nominal frequencies.

The reference curves use corner frequencies 20.598997, 107.65265, 737.86223
and 12194.217 Hz (plus 158.489032 Hz for B). See
[Rimell et al., Design of digital filters for frequency weightings](https://pmc.ncbi.nlm.nih.gov/articles/PMC4331191/).
Independent reference-tone tests cover A/B/C at multiple frequencies and rates
from 4 to 192 kHz, plus selected tones at 384 kHz and 1.536 MHz. Their
tolerances are 0.02 dB at 1 kHz, 0.10 dB below 1 kHz and 0.27 dB at higher
tested frequencies. A 64-point logarithmic sweep at 13 representative rates
from 4 kHz through 1.536 MHz also checks all three curves to within 0.25 dB.
Both tests stop at `min(20 kHz, 0.44 * sample rate)`. Separate C-weighted
Gaussian-pulse and one-cycle-burst tests compare sample peaks against a high-rate
analogue reference; partition, reset and analysis/recording consistency are
also tested. Recording and captured checks reject requested, negotiated and
imported rates outside 4 kHz–1.536 MHz. Low sample rates cannot represent
frequencies above Nyquist. The tests do not cover accuracy near Nyquist or all
transients. Event times describe filtered samples and are not compensated for
filter delay.

### Recording A/C and configuring comparisons

The recorder retains A/C/Z Leq and sampled peaks, plus A/C
exponential Fast/Slow endpoints and maxima. Live committed values, reopened
archives, imported evidence and PDF/JSON reports share the archive's
statistics. Archives with a different chunk schema are rejected;
silence is `"-inf"`, never a substitute for missing data.

In **New job**, choose **Custom / long-term monitoring** to enter optional
Leq(A) and sampled-peak(C) thresholds with a required rationale/source.
Leaving both blank means monitoring without threshold assessment.
The Profile and rules are frozen with the Job/preparation; create a new Job
for different thresholds. Imported evidence freezes the diagnostic result too,
so Measurement views and reports use the same result after reopening.

Custom LAE and LEX,8h metrics use only the recorded sample duration; they do
not establish personal occupational exposure or extrapolate a whole shift.
Unsupported environmental and occupational procedures are not assessable;
the supported occupational references are described below.
Missing evidence, discontinuities, clipping and unsupported revisions cannot
yield an under-limit result. These comparisons do not prove an IEC instrument
class.

### Time-series archive format

The shared `TimeSeriesArchive` stores raw Z and filtered A/C energy intervals,
not audio samples. One writer holds a process lock
per archive directory. Files named `00000000000000000000.ofmts`, etc. are committed
using `QSaveFile` without direct-write fallback; existing chunks are never
overwritten by the archive API. Encoding, hashing, locking and storage belong on
the worker/consumer side, never in the realtime audio callback.

Chunks use schema 11 with little-endian fixed-width integers and IEEE-754 binary64 values
(Qt data stream version 6.8, double precision):

| Section | Fields | Bytes |
| --- | --- | --- |
| Header | `OFMSLTS` plus NUL; uint16 schema 11; uint32 sample rate; float64 Pa/full-scale; measurement UUID and measurement-point UUID as 16 RFC-4122 bytes each; uint64 chunk sequence; previous SHA-256 (32 zero bytes for the first chunk); uint32 interval count | 98 |
| Interval base | uint64 first sample, sample count, invalid count, clipped count; float64 sum of squared raw full-scale samples and absolute sampled peak; int64 UTC start (ms since Unix epoch), monotonic start (ns); uint32 quality flags | 68 each |
| Interval Z extension | uint32 availability flags (bit 0 only); float64 Fast mean square, Slow mean square, Fast maximum mean square, Slow maximum mean square, all in squared full-scale units | 36 each |
| Interval A extension, then C extension | uint32 availability flags (bit 0: weighted values, bit 1: interpolated peak); float64 energy sum, sampled absolute peak, Fast mean square, Slow mean square, Fast maximum mean square, Slow maximum mean square, interpolated peak | 60 each per curve |
| Dose extension | uint32 availability (bit 0); one float64 interval dose percentage per entry of `math::occupationalDoses`: NIOSH REL, OSHA PEL, OSHA HCA, NR-15 | 36 each |
| Trailer | SHA-256 of header and all interval bytes | 32 |

Each schema-11 interval is 260 bytes. The detector stores time-response
state at the interval's exclusive sample end, with Fast/Slow maxima over the
entire uninterrupted detector segment. Interpolated peaks are
attributed to the subsequent sample that resolves the peak; the interpolated
vertex can be up to 1.5 samples earlier and may fall in the preceding interval. Values
are calibration-independent; pressure levels follow
from the immutable header's Pa/full-scale factor and the 20-micropascal reference.
Available zero is valid silence (`-infinity` dB). Unavailable responses have flag
zero and all four fields zero; those zeros must never be displayed as silence.
Negative, non-finite, out-of-range or unavailable-but-nonzero states, current
states greater than their maxima, decreasing segment maxima, and availability
after a sample gap/invalid sample/device discontinuity are rejected.

Short A-Leq records both the current value and the highest fully covered
window at sample-aligned one-second endpoints. The maximum is tracked inside
the shared Leq calculation, including endpoints within a single input block;
the last window is not a substitute for the recorded maximum. Clipped,
incomplete or otherwise invalid evidence cannot produce a successful assessment.

The reader rejects other schema versions without modifying their files.
A/C display requires complete weighted coverage, not just the latest available
interval. The shared Weighting filter runs once per curve; the same weighted samples
feed the energy accumulator and Fast/Slow meters. ADC clipping counts
always refer to the unfiltered input; filter overshoot is not ADC clipping.

Chunks contain 1-65536 intervals; decoding checks size before allocation and
rejects unknown schemas/flags, checksum failures and inconsistent energy/counts.
Pressure scaling applies to the whole chunk's immutable chain configuration.
Only finite samples contribute to energy; invalid samples still occupy positions
in the interval. Clipping is raw absolute sample >= 1. Silence, invalid data and
clipping have separate counters. The stored peak is not intersample true peak.

Quality bits are `1 = gap before` (an explicit positive missing-sample count
derived from the sample indices), `2 = clock uncertain`, and `4 = device
discontinuity` (possibly unknown missing duration). Recovery verifies sequence,
hash linkage, configuration and non-overlapping sample coverage before allowing
append. It reports known missing samples and uncertain intervals and never
inserts zero samples to conceal a gap. A writer-process exit without cleanup,
corruption/truncation, locked archives and failed writes are regression-tested.

The committed frontier contains only successfully finalized chunks. Buffers not
committed before a crash cannot be recovered or claimed as recorded; this is not
a power-cut/OS-cache durability qualification. A local hash chain does not prove
completeness: deleting its final chunk or rewriting the entire local chain cannot
be disproved without an independent trusted manifest. A waveform, frequency
weighting, spectra, or arbitrary historical true peaks cannot be reconstructed
from these unweighted interval summaries.

### Callback handoff and consumer pipeline

`SampleBlockQueue` is a fixed-capacity, preallocated single-producer/
single-consumer handoff for interleaved Float32 blocks. Its producer does no
allocation, mutex locking, I/O or logging. Construction requires lock-free
64-bit/bool atomics and caps sample storage at 256 MiB. The consumer may allocate
and must never run inside the audio callback.

The producer returns an acceptance/full/invalid/overflow result.
Known frame positions advance even when a block is rejected, so a later
successful block cannot conceal lost samples. Rejected blocks and frame losses
are counted, the next successful block carries a rejection flag, and counters
saturate/fail rather than wrapping. Silence consists of actual zero
samples with real duration, not a skipped packet. A queue statistics read is a
diagnostic snapshot, not an atomic recording frontier.

`BlockEnergyWriter` consumes queue blocks outside the callback, extracts a fixed
input channel, and uses the same compensated accumulator as the analytic DSP
tests. It buffers bounded per-block energy intervals and writes chunks only on
an explicit `flush()` or before accepting a new block into a full buffer.
`bufferBlock()` success means **buffered, not recorded**. A failed flush retains
the old buffer and does not consume the new block. Unflushed destruction warns
and never claims a commit.

The consumer also runs the sample-continuous Z Fast/Slow detector on that same
selected channel. `bufferedInputLevels()` summarizes all accepted inputs in this
writer lifetime; `committedInputLevels()` advances only after their energy
intervals were successfully committed. Both include an exclusive input-frame
frontier. Failed writes and invalid new blocks do not advance either summary;
a successful retry processes a new block exactly once. Automatic chunk flushes
do not reset detector history. These are **in-memory summaries of inputs**; the
consumer also stores the per-interval detector states/maxima and A/C energy in
schema-11 chunks. Runtime cumulative
energy summaries are not reconstructed when reopening an archive.

Queue gaps, native discontinuities, rejected input and recovered-archive
continuation invalidate the time response for this writer lifetime, while
raw-energy diagnostics continue. Missing wall/monotonic timestamps alone flag
archive clock uncertainty without a sample gap. Reopening an
archive exposes its original committed sample frontier but no reconstructed
historical detector state.

Missing timestamp validity or a backend timestamp error becomes clock
uncertainty. A known queue gap is stored as missing sample coverage; a native
device-position jump or input rejection becomes a discontinuity. A recovered
archive's first new interval is always discontinuous/uncertain because archive
readability does not prove runtime continuity. Raw device positions are used for
continuity detection, not stored as a separate original backend trace.

The synthetic end-to-end regression runs queue -> channel integration ->
buffer/flush -> binary readback and checks analytic SPL energy, clipping,
non-finite samples, queue loss, channel/format rejection, missing/native timing,
recovery discontinuity, and failed-write retry behavior.
Level tests additionally compare the consumer to direct continuous DSP across
channel extraction and repeated chunk flushes, reject contamination from other
channels, check separate buffered/committed frontiers, and ensure failed-write
retry cannot double-integrate samples.
Producer/consumer ordering and accounting are exercised with 50,000 blocks on
separate threads.
These four suites also pass the address/undefined sanitizer build.

### Headless server mode

`--headless` runs the remote server without a window. The entry point creates a
`QApplication` on the offscreen platform (unless `QT_QPA_PLATFORM` is set),
skips the QML engine and starts only the remote server. `--remote-port`,
`--remote-control`, `--remote-generator` and `--print-pairing-code` configure it
from the command line; `--data-dir` overrides the application data directory for
settings, Workspace, worker and remote identity. The windowed and headless entry
points share one bootstrap (`src/app/application.cpp`), so both wire the same
Workspace resolvers, worker and server.

A single-instance guard (`src/app/instanceguard.cpp`) holds `instance.lock` in
the data directory. A second instance for the same directory exits with code 3
and names the owning process; a stale lock from a crashed process is reclaimed.
The windowed application shows the same message in a dialog before exiting.
The windowed application starts the server from Remote
settings, so the headless mode is an alternative to the window, not an addition
to it. One instance can open several Windows; they share its process.

The headless server and the windowed application stop on SIGINT/SIGTERM
(Ctrl+C, `kill`, systemd) and on the Windows console Ctrl+C/Ctrl+Break/close
events: the signal ends the event loop
(`src/app/shutdownsignals.cpp`), the services are destroyed normally and the
instance lock is released. The worker is a separate process and
keeps running, as after any GUI exit.

### Headless companion transport

The same application binary supports an internal `--measurement-worker` entry
point that creates a `QCoreApplication` without loading QML, creating windows,
selecting a graphics backend or opening audio devices at startup. Audio plugins
are initialized lazily on the first authenticated input request. On Windows the
headless entry point initializes COM for the existing backends. The
Workspace can connect to or start this companion; desktop input opens
also attach/start it. There is no login autostart or scheduling.

The worker holds an exclusive process lock under `workspace/worker` in the
application data directory. A duplicate process exits with code 2 and must not
remove the active owner's endpoint or replace its key. A restart after process
loss acquires the stale lock and rotates the key; no Measurement is assumed to
have survived or recovered continuously.

The local endpoint name is `ofm-worker-` plus the first 24 hexadecimal
SHA-256 characters of the canonical worker directory path. Qt provides a
current-user local socket; it is not an HTTP endpoint.
A fresh 256-bit random startup key is written
atomically to `worker.key` after the endpoint is listening and before dispatching
requests, restricted to its owner
and never logged. Clients
must read that key locally and authenticate within five seconds. Local
administrators or code running as the same user are outside this trust boundary.
Windows ACL behavior is not validated.

Protocol 1 uses newline-delimited UTF-8 JSON objects, at most 65536 bytes per
request, with `protocol: 1`, a nonempty string `id` (at most 128 characters),
and a string `method`. The first method is `authenticate` with the hex key in
`token`. Replies echo `protocol` and `id` and contain either `result` or an
`error` object with `code` and `message`. Unsupported versions/methods,
malformed JSON, oversized frames and authentication failures are rejected;
there is no permissive fallback. Active connections are capped at 32 and
queued replies at 256 KiB per connection.

Authenticated methods are `status`, idle `shutdown`, `input-open` (above),
`measurement-start`, `measurement-status` and `measurement-stop`. Status reports `idle`,
`observing` or `recording`, unique active device IDs, active Measurement IDs/count,
`inputBridgeAvailable` and `measurementRecordingAvailable`. It also carries
`captureAvailable`, always `false`; the desktop client rejects any other value.
Measurement command rejections
retain the authenticated connection and display an error. Shutdown refuses active
input subscriptions and Recordings; stop them first.

Independent-process tests cover authentication, ownership, client reconnect
without worker replacement, key rotation after process loss, malformed and
fragmented requests, pipelined IDs, connection deadlines and slow-reader
backpressure. They pass with address/undefined sanitizers.

### Desktop companion connection

All desktop Measurements windows share one client. **Connect / start companion**
first attempts to attach to the existing owner and launches at most one detached
process per connection attempt if needed. The launch uses the current application
executable and creates no append-only diagnostic file: worker
diagnostics use standard error. A detached launch is not
proof that initialization succeeded; only authenticated, matching-instance
status enables the connected controls. Launch, authentication, protocol and
deadline errors are shown in the Workspace.

The client has a ten-second connection/reconnection budget, five-second request
deadline and two-second status heartbeat. A lost connection immediately clears
all displayed status and timestamps before retrying. Repeated authentication
disconnects do not extend the budget. The status timestamp denotes a control
reply, **not an audio sample or durable recording frontier**.

**Disconnect UI** and UI destruction do not stop the companion. Reconnection
attaches to the same worker instance while it remains alive. **Stop idle
companion** requires confirmation, refreshes idle status and waits for
the shutdown acknowledgement. If that acknowledgement is lost, the outcome is
reported as unknown; the stop intent is not replayed against a replacement
worker. The control client accepts idle/observing status and disables
idle shutdown while inputs are active. The Recording UI requires
explicit start/stop and does not infer a stopped Recording from UI destruction.
On shutdown the companion removes its key and process lock.

Automated client tests cover attachment, heartbeat, UI destruction, owner
replacement, stale-status removal, failed launch, invalid keys/replies/status,
unknown shutdown outcomes, reentrant disconnects and bounded connection/request
deadlines. Shared QML controls are exercised in light and dark themes, including
confirmation and reconnection without a replacement worker.

## Qt 6.12 macOS validation

The Metal build was compiled and launched with Qt 6.12.0 and Xcode 27.2 on
Apple M1. All 16 Qt regression-test results passed.

The native GUI walkthrough covered rendering all 13 chart types, measurement
properties, generator settings with output
disabled, filter and equalizer source creation/removal, numeric meters,
light/dark themes, calculator, About, shortcuts, remote settings, and the
single/double/three-chart layouts. Calculator layout and vertical scrolling
were also checked at the minimum 768 x 540 window size.

A project containing Input, Equalizer, and Filter sources was saved,
the Workspace reset, and the project reopened through the native file dialog.
Its clean-close autosave was byte-identical to the saved project.
Generator output selection was switched from BlackHole to built-in speakers and
back with output disabled. Input-device switching and physical device
disconnection were not exercised (one input device was available).

Numeric meter settings retain integration time (including Leq duration)
and peak hold. The numeric grid follows its chart's settings group instead
of capturing it only during component creation. A native close/restart test
confirmed restoration of Fast integration, enabled peak hold, and a 30-minute
Leq duration.

CMake's optional `WrapVulkanHeaders` discovery message does not block the Metal
backend. A saved unavailable audio-device
identifier can produce an `audio device not present` startup warning; select
the intended local device before taking measurements.

## Portable macOS bundle

The application bundle produced by the normal build is for local development and may reference the Qt installation used to build it. Do not copy that bundle to another Mac.

Create a self-contained, ad-hoc-signed bundle and transfer-safe ZIP with:

```sh
./build.sh deploy
```

Distribute `build-macos/deploy/OpenForkMeasure-<version>-macos-<arch>.zip`. The archive contains the required Qt 6 frameworks, platform plug-ins, and QML modules, including Qt Quick Effects. A public release still requires Developer ID signing and Apple notarization to avoid Gatekeeper warnings; see [Signing and distribution](SIGNING.md#macos-developer-id-and-notarization).

## Linux packages

The shared AppDir preparation stages only QML modules reported by
`qmlimportscanner`; linuxdeploy collects the shared-library dependencies of
the application, QML modules and Qt plugins. The selected OpenSSL libraries
are recopied and checked after linuxdeploy so the package contains the same
build that the application linked against. Desktop entry, icon and AppStream
metadata use the `io.github.speedy3wk.OpenForkMeasure` application ID.
The AppImage package uses the AppImage-compatible
`OpenForkMeasure.appdata.xml` filename for that same component.

## Startup profiling

Set `OPENFORKMEASURE_PROFILE_STARTUP=1` to log elapsed time until QML is loaded and until the first frame is presented.

Measurements on an Apple M1 MacBook Pro with Qt 6.11.1 Release builds:

| Backend | QML loaded | First frame |
| --- | ---: | ---: |
| OpenGL | 879 ms | 1124 ms |
| Metal | 664 ms | 914 ms |

Metal was approximately 24% faster to load QML and 19% faster to present the first frame in this run, so it is the default on Apple platforms. OpenGL remains selectable and is the default elsewhere.

Single-config builds and the platform presets use `Release`; only the `sanitizers` preset builds Debug.

These figures are regression baselines, not universal performance guarantees. Compare like-for-like build types and hardware when investigating rendering changes.

## Log transform benchmark

`tst_fouriertransform` compares the log (LTW) transform bit-for-bit with a
literal copy of the original per-bin accumulation for Hann/Blackman-Harris,
Sqrt/Lin norm, right/center alignment, window denominators 1/10/25 and
circular-buffer wrap positions. Its `logBenchmark` case times one `log()` call:

```sh
./build/tests/tst_fouriertransform logBenchmark -minimumtotal 2000
```

The kernel unwraps the needed input once per call and runs four bins per pass
so their independent add chains overlap; every bin keeps its ascending sample
order and separate SIMD multiply/add, so results stay bit-identical. Apple
M-series, RelWithDebInfo, 48 kHz, 264 bins:

| Window | Before | After |
| --- | ---: | ---: |
| 1:1 (right/center) | 4.25 ms | 1.2 ms |
| 1:10 | 0.42 ms | 0.11 ms |
| 1:25 | 0.17 ms | 0.045 ms |

The coefficient table stores one complex value per sample (about 24 MB for 1:1).

## Bounded recording assessment profiles

`assessment::profileCatalog()` supplies the 21 built-in Profiles of
`catalog.json` (15 audience, 6 occupational) and the custom Profile.
`Assessment::evaluate(profile, points)` is a pure JSON assessment of the frozen
Measurement profile. A built-in Profile has revision 3 or higher and must match
its embedded catalog entry exactly; a custom Profile has revision 2 and saved
`assessmentRules`. Any other Profile is not assessable.

NIOSH REL (85 dB(A), 8 h, 3 dB exchange, 80 dB(A) threshold) and OSHA PEL
(90 dB(A), 8 h, 5 dB exchange, 90 dB(A) threshold) / HCA (80 dB(A) threshold)
integrate calibrated A-weighted SLOW levels **at every sample** in the
`LevelDetector`. Dose is `100 * sum(dt / T(L))`, with
`T(L) = 8 h / 2^((L - criterion)/exchange)`. No overall-Leq approximation,
block-end sampling or level quantization is used. The shared archive persists
interval contributions, recovers their compensated sums and supplies the same
values to live displays and reports. NIOSH TWA is `85 + 10 log10(D/100)`;
OSHA TWA is `90 + 16.61 log10(D/100)`. Decisions compare dose directly:
NIOSH flags 100%, OSHA PEL allows 100%, HCA flags 50% as an action warning.
This avoids rounding the HCA boundary through the approximate 16.61 coefficient.
Chile DS 594 and Argentina Res. 295/2003 use the same 85 dB(A) / 8 h / 3 dB /
80 dB(A) parameters and therefore read the NIOSH integrator. Brazil NR-15 has
its own integrator (85 dB(A), 8 h, 5 dB exchange, 85 dB(A) threshold; TWA =
`85 + 16.61 log10(D/100)`). All integrators are the rows of one table,
`math::occupationalDoses`; the level detector, the live input (per sample,
from the A-weighted Slow lane), the archive intervals, the timeline curves and
the assessment are sized by it, so a further norm with other dose parameters
adds one row there, one stored timeline curve id and one catalog rule. The live
and the recorded dose come from the same `math::DoseBank`, and `TWA` from
`DosimeterSettings::twaDb`.
Values above the tabulated range continue to add dose; the NIOSH ceiling and
OSHA impulsive peak advice are documented, not automatically
assessed. Sources: [NIOSH 98-126](https://www.cdc.gov/niosh/docs/98-126/pdfs/CriteriaDoc_98-126.pdf)
and [OSHA 29 CFR 1910.95](https://www.ecfr.gov/current/title-29/subtitle-B/chapter-XVII/part-1910/subpart-G/section-1910.95).

Public occupational references (retrieved 2026-11-02):

- EU Directive 2003/10/EC, [official EUR-Lex record](https://eur-lex.europa.eu/eli/dir/2003/10/oj).
- [Article 2, UK National Archives public legislative reproduction](https://www.legislation.gov.uk/eudr/2003/10/article/2):
  daily exposure is normalized to an eight-hour working day and covers all work
  noise; peak pressure is the C-weighted instantaneous maximum.
- [Article 3, UK National Archives public legislative reproduction](https://www.legislation.gov.uk/eudr/2003/10/article/3):
  lower/upper action values are 80/85 dB(A) and 112/140 Pa; the exposure limit
  is 87 dB(A) and 200 Pa. Hearing-protector attenuation applies to exposure limits,
  not action values. The reproduction does not include EU amendments after 2020.

The six EU rules keep source, article, rule revision and the original
pressure thresholds. C-peak reference levels are computed as
`20 log10(pressurePa / 0.00002)` from the pressure threshold (the directive's
135/137/140 dB footnotes are rounded). Action values are compared with the
unattenuated level, and reaching one is a warning. Exposure limits apply after
hearing-protector attenuation; without attenuation data they are
`not-assessable`. A fixed Point describes the area level at the microphone, not
an employee's personal exposure, so `under-limit` states that the recorded data
stay below the reference. Audience transfer corrections are never applied to
occupational rules.

Per-Point `laeDb = leqADb + 10 log10(durationSeconds / 1 second)` and
`lex8hDb = leqADb + 10 log10(durationSeconds / 28800 seconds)` use only actual
recorded sample duration. The latter is the recorded contribution normalized
to eight hours. Each Point is assessed on its own recorded samples; gaps are
not filled and a short Recording is not extrapolated to a shift. The assessment
reads the stored per-Point results.

Custom profiles require `id: "custom"`, `revision: 2`, a nonempty `source` (the
operator's threshold rationale), and a nonempty `assessmentRules` array, for example:

```json
{
  "id": "custom",
  "revision": 2,
  "source": "Operator-selected monitoring threshold, not a regulatory limit",
  "assessmentRules": [
    {"id": "monitor-a", "metric": "leqADb", "limitDb": 80, "comparison": "less-or-equal"}
  ]
}
```

Save this whole object before Measurement preparation; evaluation never looks up
replacement custom thresholds. Rule IDs must be unique, limits finite JSON
numbers, and the metric one of `leqADb`, `leqCDb`, `leqZDb`,
`sampledPeakCDb`, `fastMaximumADb`, `slowMaximumADb`, `impulseMaximumADb`,
`laeDb`, or `lex8hDb`. Custom `under-limit`/`over-limit` refers to these saved
operator thresholds.

Each input Point requires boolean `inputComplete: true`, positive finite numeric
`durationSeconds`, and string-integer `clippedSamples`, `invalidSamples`,
`missingSamples` all exactly `"0"`. Metrics must be finite JSON numbers or the
valid-silence string `"-inf"`; null, missing, other strings and invalid evidence
never become zero or pass. Assessment output retains the original profile,
individual rule thresholds and per-Point metrics/results. Any unassessable Point
or rule makes the overall result `not-assessable`, including when another Point
exceeds a threshold. The focused validation target is `tst_assessment` / CTest
`assessment`.
