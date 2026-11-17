# Build and performance baseline

## Supported build matrix

| Platform | Audio | Graphics | Validation |
| --- | --- | --- | --- |
| macOS | CoreAudio | Metal (default), OpenGL | CI compile and tests (Metal); local build and launch |
| Windows | WASAPI, optional ASIO | OpenGL | CI compile and tests |
| Linux | ALSA | OpenGL | CI compile and tests |
| iOS/iPadOS | AudioSession | Metal | CI compile without signing |
| Android | Oboe/AAudio | OpenGL | CI arm64 APK build; API 29+; emulator-tested, real devices not validated |

CMake is the only supported build system. Qt 6.8 or newer is required for
building and running the application. Qt 5 support has been removed.
OpenSSL 3.5 or newer is required for in-process remote identity/certificate
creation; the application does not invoke an external `openssl` executable.
Use a currently maintained patch release. The OpenSSL license is included in
application bundles and installed license data.

Desktop Unix CI builds checksum-pinned OpenSSL 3.5 LTS sources with
`cmake/BuildOpenSSL.cmake`; Windows installs the library through vcpkg and adds
its runtime directory to the test environment. iOS builds a separate static
`ios64-xcrun` library for iOS 18, passing its exact include/library paths to CMake
so host macOS libraries cannot accidentally satisfy the cross-build.
The bootstrap was validated locally for both macOS and iOS; the latter archive
contains arm64 objects with `LC_BUILD_VERSION` platform IOS and minimum 18.0.
Both the locally installed OpenSSL and the bootstrapped LTS installation resolve
their own licenses rather than an unrelated license on the CMake search path.
Cursor shadows use native `QtQuick.Effects.MultiEffect`; Qt5Compat is not needed.
The Qt 6-only configuration was built and its regression suite passed with
both Metal and OpenGL on macOS/Qt 6.12. The native cursor effect was visually
checked in both light and dark themes with Metal.
The deployment bundle contains Qt Quick Effects but no Qt5Compat module.
macOS deployment passes the selected Qt installation's library directory to
`macdeployqt`, including optional frameworks in split Homebrew installations.
Packaging stops on `macdeployqt` errors even when the tool returns exit code zero;
its output is retained in `build-deploy/deploy/macdeployqt.log`.
Before signing, all bundled Mach-O dependencies are checked for missing libraries
and references outside the bundle (apart from macOS system libraries), and absolute
build-machine rpaths are removed. Ad-hoc signing is verified before creating the ZIP.
This verifies local packaging, not notarization or compatibility with another macOS
version. A successful local launch alone does not certify distribution.

Measurement activation/error notifications are emitted outside the DSP data lock.
Synchronous UI observers can therefore read shared Leq state while switching an
input off or reporting an input failure without re-entering the same mutex.
The chart regression suite covers both notification paths without native capture.

CI uses GitHub's current `*-latest` runner images and a pinned Qt release
(`QT_VERSION` in the workflow). It runs on pushes to `main`, `v*` tags, pull
requests and manual dispatch; changes that only touch `docs/` or Markdown do
not trigger it. A newer push or PR update cancels the superseded run; tag runs
are never cancelled.

| Job | Runner | Build | Checks |
| --- | --- | --- | --- |
| `desktop` | Linux, Windows (MSVC) | Release, OpenGL | tests, `all_qmllint` (Linux), application |
| `macos` | macOS | Release, Metal | tests, application |
| `sanitizers` | Linux | Debug, ASan/UBSan | tests |
| `android` | Linux | Release arm64 APK, API 29 | compile only, no emulator |
| `ios` | macOS | Xcode Release, Metal, iOS 18 | compile only, unsigned |

The Release test builds check what is shipped; the sanitizer job keeps debug
assertions. Compiler warnings never fail a job: `scripts/ci-report-warnings.sh`
turns GCC/Clang and MSVC warnings from the build log into annotations and a
job-summary list. MSVC compiles with `/W4`, which was not available locally,
so the first Windows runs may report conversion warnings to fix. Failing
tests, `qmllint` findings and build errors still fail the job.
OpenSSL builds are cached per platform, keyed on `cmake/BuildOpenSSL.cmake`.

On Unix, `scripts/qml-report.sh` runs the QML lint gate, classifies compiler
findings and reads Qt's active `all_aotstats` aggregate. It requires `python3`;
compiler coverage is not a runtime-performance measurement.

Packaging runs for a `v*` tag (which must match the CMake project version) or
for a manual run with *package* enabled: macOS zip, Windows zip
(`windeployqt`, app-local MSVC runtime, OpenSSL), Linux x86_64 AppImage
(`linuxdeploy`) and, if a keystore secret exists, a signed Android APK. Tags
also create a draft GitHub release with `SHA256SUMS`. Signing is optional and
driven by repository secrets; see [Signing and distribution](SIGNING.md).
The Windows and AppImage packaging steps have not run on hosted runners yet.

Metal jobs download and verify the runner's Metal toolchain. The Android job
uses the runner-provided SDK/NDK and Java 17. Android audio requires API 29 or
newer. The iOS build targets iOS 18 or newer, matching Qt's supported platform
floor; this changes deployment eligibility, not just CI settings.
Windows selects MSVC explicitly with the matching Qt MSVC 2022 ABI package.
Windows compilation defines `NOMINMAX` for application and tests so Windows SDK
macros do not rewrite chart methods or standard-library min/max calls.
Tests are built and run before the full application, so native test failures
are reported without waiting for chart compilation. Windows tests force Qt's
stderr logging; otherwise Qt Test may send failure details only to the Windows
debugger when run through CTest.
Archive write-failure tests block the exact next output path with a directory,
then remove that blocker for retry. They do not require renaming a directory
containing the still-open archive lock, which Windows correctly prevents.
Until a released aqt includes the split Windows Qt >= 6.11 repository layout,
Windows and Android installation pins the upstream fix to immutable revision
`5a49f2b391ae8ee1d3c0dd87f8b33c1d49a4deb7`.
Individual jobs have bounded runtime and four build workers.
Workflow changes were checked locally with `actionlint`; successful hosted
execution must still be confirmed after pushing.

The local companion launcher is capability-gated using Qt's process feature.
iOS does not support starting an independent `QProcess`; its UI disables that
action and explains the limitation, and direct launch requests fail explicitly.
This keeps the mobile build honest: compiling the workspace does not claim
desktop-style background companion recording on iOS.

Android capture uses Oboe/AAudio through the existing measurement worker and a
microphone foreground service; a partial wake lock is held only while capture
is active. Android 10 (API 29) is the minimum so system-reported microphone
silencing can stop capture. If a device does not advertise unprocessed input,
capture remains available with a warning in the selected input's properties;
automatic gain or filtering may affect the measured levels. When the app
returns from the background, the UI reconnects to the worker and reloads its
status; unconfirmed start/stop commands are never resent. A live view dropped
by the worker after a long pause resubscribes once and marks the gap.
The APK builds and was exercised on an API 35 emulator without host audio
(background recording, privacy interruption, archive, resume, landscape-only
layout). Real devices and audio interfaces have not been validated.

## Android build

The activity is fixed to landscape (`sensorLandscape`); the measurement layout
is not designed for portrait phone screens. Only `arm64-v8a` was built locally.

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

Configure with Qt for Android and a desktop Qt as host tools; the minimum
platform must be API 29 or newer:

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

## Sound-level workspace: initial foundation

### Measurement modernization baseline

Before the Phase-A cleanup, the aggregate `OpenForkMeasureTests` build and all
19 registered CTest suites passed locally (247.61 s). Environment: arm64 macOS
27.2, Qt 6.12, Apple LLVM 21, existing release build with Metal. This is a
synthetic regression baseline, not hardware or acoustic certification.
The build emitted the pre-existing `MTLGPUFamilyMac2` deprecation in the Metal
renderer; it was not suppressed or changed by the Measurement cleanup.

After cleanup, the application and aggregate tests build passed again. All
four affected suites (`sessionui`, `meterplot`, `remote`, `workerclient`) passed
(211.23 s). Focused cases additionally verify the canonical preparation action,
visible rejected-start errors, frozen retry/observation ownership and raw
diagnostics without independent hard-coded 99/135 dB threshold verdicts.

The current Phase-B application and aggregate test build passed, followed by
all 21 CTest suites (264.25 s). Tests ran offscreen with hardware-audio,
screenshot and report-output environment variables unset. This is synthetic
software validation, not hardware or acoustic qualification.

The existing `tst_workerinput boundedConcurrentRecording` cases passed:
four concurrent sessions/eight points and rejection of the next request at the
point/session budget. `/usr/bin/time -l` measured 0.98 s elapsed, 0.21 s user,
0.10 s system and 44,318,720 bytes maximum resident set size for the test run.
This short fixture includes startup/command/stop work; it is **not** sustained
eight-channel audio throughput, total system memory or an event-writer benchmark.

An additional synthetic eight-point fixture processed five seconds of 48 kHz
input in 328 ms without event audio and 343 ms with it before the weighting
correction, and in 315 ms and 309 ms respectively afterward. The latter test
process reached 58,785,792 bytes maximum RSS. These single-run figures are
regression samples, not sustained real-time, device, filesystem or acoustic
measurements.

The same synthetic eight-point fixture was extended to 70 seconds of 48 kHz
input, crossing the 60-second event-clip boundary at every point. It processed
the input in 4173 ms without and 4143 ms with event audio; the test process
reached 71,270,400 bytes maximum RSS. Both cases retained every frame; the
event case produced two clips per point within the shared budget. This is a
bounded synthetic workload, not a long-duration hardware or storage test.

Additional synthetic tests process a complete clock-aligned 30-minute input
at 4 kHz through the shared capture pipeline, verify its A-Leq against a
1 kHz reference tone and check the resulting ten-second pre-roll. A separate
test exercises 1,200 rapid retriggers across four contiguous clips while
keeping one compact rule reference per clip. Queue saturation and audio or
metadata budget exhaustion are also tested as explicit failure states.

Reproduce on macOS with the existing build/test tooling:

```sh
cmake --build build-cmake --target OpenForkMeasure OpenForkMeasureTests -j 4
env -u OPENFORKMEASURE_TEST_AUDIO_DEVICE -u OPENFORKMEASURE_TEST_SCREENSHOTS \
    -u OPENFORKMEASURE_TEST_REPORTS QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \
    ctest --test-dir build-cmake --output-on-failure
# macOS: independent fixture timing/resource sample
/usr/bin/time -l build-cmake/tests/tst_workerinput boundedConcurrentRecording
```

### Pre-release software verification TODO

OpenForkMeasure verifies its own processing, not the user's measurement chain.
Microphone, interface and calibrator vary per user; they are recorded in the
report, and the in-app limits note states that instruments and regulatory
compliance are not certified. Hardware qualification is therefore out of scope.
The remaining checks cover behavior of this software that the synthetic suites
do not yet exercise; none of them needs specific measurement hardware.

- [ ] Run the changed Linux and Windows audio input/output backends (for
  example in CI or with a virtual/loopback device). Verify capture, explicit
  rejection of unsupported formats and mismatched output rates.
- [ ] Run a multi-hour real-time capture with event audio up to the
  four-session/eight-point limit. Verify no missed frames, unchanged numerical
  results and bounded CPU/memory use.
- [ ] Record onto a genuinely slow and a genuinely full filesystem (for example
  a throttled or size-limited RAM disk). Verify explicit failure states and that
  completed level evidence is retained.

The synthetic budget and queue tests do not establish physical filesystem
behavior. Protect the existing bounded queues (32 blocks, at most 4096 frames
per block), 10 ms drain scheduling and 128-interval writer buffer. A faster
but incomplete recording is not an improvement.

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

**Guided acoustic pre-check / import capture** opens the shared capture and
inspect/confirm workflow in each prepared session point. Fit the documented
calibrator, enter its reference and nominal frequency, and capture 3-300 whole
sample seconds (default 5). The existing recording worker, native input registry,
source consumer, energy accumulator and field-check accumulator are reused.
Capture automatically stops once the requested sample duration is present; it
may include the remainder of an input block. Stop can also be requested early.
The nominal frequency is declared, not measured by this workflow.
Alternatively select an existing local capture archive. The software validates
the entire archive and requires matching
session/point IDs, the same source UUID and exact source-configuration snapshot,
a persisted pre-check request and finalized observation. The preview shows raw
Z level/deviation, fixed-window stability (or unavailable), sample count/duration,
technical input coverage and a canonical evidence SHA-256 digest.
Changing the directory clears the preview and confirmation.

The operator supplies their identification, actual observation start with UTC
offset, and calibrator certificate/protocol reference, and explicitly confirms
the documented acoustic chain was used for this individual measurement.
The full declared interval must fall after preparation and in the past.
Its time is operator-declared, not verified by the native audio clock.
Saving revalidates the archive and preview digest. The complete numerical
evidence summary, source snapshot, input-quality status, operator declaration
and digest are copied into the existing SQLite field-check table and audit
event in one transaction. Duplicate imports are rejected; external manual
corrections cannot replace a captured record. Failed acoustic observations
remain documentable and **unassessed**, not hidden or passed.
Retained journal summaries survive removal of the imported archive, but are
not a backup of its original chunks/audio. The original archive is not modified
or relocated. Certificate contents and normative acoustic acceptance are not
validated.

The initial guided pre-check uses the existing OSM gain/SPL convention, not an
assumption that a legacy gain was physically calibrated. A complete unclipped
captured pre-check with at least two valid one-second stability windows offers
an **explicit** gain adjustment. Its confirmation shows the proposed gain.
This changes the existing Measurement gain, not the reference-channel offset
or FFT frequency/phase calibration file. The original preparation and check
remain intact in a cancelled preparation; the existing preparation writer
creates a replacement with the adjusted source snapshot. All its points need
new pre-checks. The matching Pa/full-scale factor is retained and automatically
filled in the recorder. Raw recorder samples are before Measurement gain, so
this factor is applied once, not in addition to gain-corrected samples.
The shared DE/EN reports show the applied gain, pressure factor, original
preparation/check IDs and original check digest.
Recording after adjustment requires a complete captured control check and the
retained pressure factor. Stability availability alone is not a tolerance test.
If the journal transaction fails, the gain is restored; a failed restoration
is explicitly reported. A changed live source or job chain prevents adjustment.

After verifying stopped recording evidence, the same dialog captures/imports
**post** observations with the frozen recording pressure factor. They must
start after the recording ended. A post-check cannot adjust gain or hide drift.
Capture disconnect/reconnect uses the existing worker status path; closing the
application is blocked while capture may be active, like ordinary recording.
These observations remain unassessed; drift limits, reviewer release and
normative acceptance are separate remaining work.

### Preparation evidence export (not a completed measurement report)

Each individual preparation now offers **Export preparation evidence**, including
cancelled preparations. Select German or English, choose an existing local directory,
and acknowledge the draft-only scope. A new `ofm-preparation-<report UUID>` directory
contains `report.pdf`, `snapshot.json` and `manifest.json`; existing exports are not
overwritten. The PDF has A4 pagination, report identity/digest and page numbers.
It lists the immutable session chain, original profile/source references, every
retained pre-check revision with correction links, captured observation availability
and quality counters, and the session-specific journal. Missing pre/post checks,
measurement time series, uncertainty, corrections and normative assessment are
explicitly marked; the export never turns an observation into an accepted check.
Original operator/profile declarations remain in their stored language.

The report snapshot is read from SQLite in one transaction, not assembled from
mutable QML models. Both PDF and JSON use this same frozen snapshot. The manifest
binds their exact byte sizes and SHA-256 digests, and an export event records the
report identity/manifest in the job journal. The complete file set is staged in
the chosen directory and published by a directory rename; write/render/rename
errors are surfaced without reporting success. If journal persistence fails,
only the just-created bundle is removed, with explicit notification if cleanup
cannot complete. Filesystem publication and SQLite journaling are not one atomic
transaction: a process/power failure between those steps may leave an intact
unjournaled bundle. There is no signature, trusted external timestamp, PDF/A or
accessible-PDF certification, reviewer release, original-audio backup or full
completed-measurement report yet. Generation currently runs synchronously on the
UI thread; this preparation-only export is not a recording-time background service.

Report layout lives in the embedded HTML resources under
`src/report/templates/`: document, point, check and field templates.
Keep CSS/markup there and data selection, localization and numeric semantics in
the C++ renderer. Templates use only named `{{placeholder}}` substitutions and the
HTML/CSS subset supported by Qt's `QTextDocument`; there is no JavaScript, runtime
template download or new template-engine dependency. User values are HTML-escaped
and inserted once, so literal tags and placeholder-like input cannot change the
template. Missing resources or unknown placeholders stop generation explicitly.
Tests load the same resource bundle used by the app and check DE/EN output,
literal-input handling, retained revisions, unavailable captured values,
manifest integrity, frozen exports and failed-export rollback.

The database is separate from project/autosave files, under the application's
platform-specific data directory at `soundlevel/workspace.sqlite`. A project
export does **not** include these drafts. Source UUIDs and a setup snapshot are
retained, not a live/locked measurement-chain association. Workspace schema 4
is the only format; there is no released format to migrate. A database with any
other or no schema version is discarded and recreated atomically as an empty
workspace. SQLite uses foreign keys, WAL and FULL
synchronous commits; this is not a power-loss certification or a tamper-proof
evidence archive.

The selectable profile catalog contains the versioned German audience,
Vienna audience, NIOSH/OSHA/EU occupational references and custom procedures
described in the README. Obsolete
development profiles are explicitly rejected, not reinterpreted. Site-specific
immission and personal occupational-exposure procedures remain unsupported.
Referenced public pages do not prove that a complete normative method is implemented.
Hardware descriptions are not certificates. Each session retains its own
pre/post observations; a reusable hardware profile never replaces them, and
documented observations are not automatically accepted calibration.

The shared recorder integrates Z energy and reuses the shared A/C weighting and
Fast/Slow meters on those same samples. It persists weighted statistics in the
same source/archive consumer and reports them from that evidence. It does not
claim that its parabolic intersample estimate is a validated true-peak detector
or an IEC instrument-class measurement.

This is an **experimental, unvalidated A/C/Z recorder, not a regulatory measurement log**.
Worker-owned desktop input delivery, session start/stop, durable energy intervals
and interrupted-session classification are implemented, as are guided captured
pre/post-checks, explicit existing-gain adjustments, technical sample-coverage
validation and frozen PDF/JSON evidence reports. Session scheduling, complete
review/release lifecycle and full normative method validation are still pending.
Web access and alarms are outside the current plan. No DIN compliance,
instrument class or authority acceptance is claimed.

Build with `-DOPENFORKMEASURE_BUILD_TESTS=ON`, then run
`ctest --test-dir <build-directory> --output-on-failure`.
The sound-level tests cover analytic sample integration and block invariance,
metadata restart persistence, profile snapshots, invalid inputs, archival,
concurrent views, schema rejection, storage errors and journal rollback.
Session tests additionally cover non-destructive rejection of obsolete
workspaces, per-session snapshot isolation, non-reuse of checks, observation provenance and
numeric validation, cancellation, correction history and transaction rollback.
An offscreen QML integration test exercises the actual preparation and external
observation dialogs against a temporary SQLite workspace.
SQLite driver deployment must also be verified for distributable bundles.
The native macOS preview was checked with two shared windows, job/point creation,
archival, clean application shutdown and restart persistence. The minimum-size
layout was checked in light and dark themes. These checks do not replace the
planned Windows, acquisition, long-duration or metrological acceptance tests.

### Reuse boundary: existing OSM measurements

The sound-level module extends existing local OSM Measurement sources; it is
not a second standalone measurement application. The point dialog already
selects an existing Measurement UUID and snapshots its configuration. That
reference alone does **not** connect samples or create a recorder.

The integration path is the existing `audio::Client::openInput` ->
`InputDevice` -> `Measurement::writeData` flow. A C++ source-capture attachment
now taps that existing input callback, as described below. Analysis and logging must share
one native input owner, including after moving ownership to the companion.
Do not enable an independent companion input while the desktop still owns
that same capture. Native timestamps, bounded handoff, format/chain changes
and lifetime guarantees must be wired into that common path first.

Reuse existing source selection, channel routing, gain/level adjustment,
weighting and calibration-file facilities where their semantics fit.
OSM `Meter` now supports both rectangular 125-ms/1-s means and exponential
Fast/Slow time weighting in the same class. The existing **Measurement options**
offer **Level: rolling window (legacy)** and **Level: exponential Fast/Slow**.
Rolling windows remain the default, including files without `levelResponse`;
FFT bin averaging is unchanged. The choice is saved, restored, cloned, exposed
through existing remote Measurement metadata and included in source snapshots.
Numeric RMS/Peak/Crest titles identify `[window]` or `[exp]` for these sources.
Switching resets level history and numeric peak hold rather than mixing responses.
In exponential mode, the sampled peak and time-response maxima are held since
reset, not interpreted as rolling-window peaks. Invalid input makes the
exponential response unavailable until reset. Sample-rate changes reset it.

The recorder's Z adapter now delegates Fast/Slow and maxima to that same
`Meter`, with no independent exponential formula. It only adds pressure scaling
and the existing sample-energy summary. The desktop recorder requires an
exponential source selected **before** creating its preparation; a legacy-window
source is explicitly rejected, not silently reinterpreted.
For exponential sources, the existing Numeric Leq now reads source-owned
sample-energy windows, not UI-timer snapshots. Existing OSM weighting is applied
once per curve and the identical weighted sample feeds Fast, Slow and Leq.
The existing `math::Leq` and integration tree reuse `EnergyAccumulator` for
compensated second energies, rather than introducing another integrator.
All selectable 1--120-minute windows share one bounded history per curve.
Values describe the latest complete sample-aligned second and remain unavailable
until the entire selected window is present and valid. A partial second is never
stretched into a full second; silence is `-inf`, not missing data.
Reported input discontinuities, rejected packets and relevant chain changes
reset coverage; non-finite samples invalidate every window containing their
completed second. These are sample-count windows, not a guarantee of
wall-clock continuity where a backend does not report loss.
Numeric titles distinguish `[samples/1s]` from `[legacy timer]`. Legacy-window
sources retain the previous timer-based Numeric Leq semantics.
The existing remote level packet carries the same source-computed Leq windows;
viewers do not independently integrate them. Missing values from older peers
remain unavailable. Level packets preserve silence as `"-inf"` and unavailable
values as `null`, instead of decoding them as zero dB.
The shared integration tree uses double precision and sufficient capacity for
all 7,200 seconds of the existing 120-minute choice.
A/C recording now reuses the same OSM Weighting/Meter implementation in the
shared recorder; this is not IEC instrument-class validation.
Source gain, reference-channel
offset, frequency calibration, acoustic pre/post checks and location correction
must not be treated as interchangeable adjustments or applied twice.

The session recorder reuses these DSP/queue/archive components directly. Supported
desktop Measurements and session points share a worker-owned native input per
device ID, as described below. Guided capture/calibration reuses this workflow.

### Shared native input ownership

The existing `audio::Client::openInput` now routes local Measurements through
`InputStreamRegistry`, not directly into repeated plugin opens. Compatible
subscriptions with the same existing device ID receive distinct logical
`audio::Stream` handles from one native plugin stream. The original interleaved
Float32 bytes and all available native timing/quality flags reach each existing
`InputDevice`; each Measurement still applies its own established channel/FFT
analysis and offers its existing raw archive subscriptions.

Logical close is idempotent and removes only that subscriber. Closing a handle
waits for in-flight packet fanout, so its endpoint may then be destroyed safely.
Endpoints and logical handles must be opened/closed on the owner's thread, and
each endpoint's handle must be closed before its endpoint is destroyed.
The last removal schedules native shutdown on the owner event loop; immediate
compatible source reconfiguration can rejoin without reopening the device.
The native endpoint remains alive until the backend actually destroys its stream,
including asynchronous WASAPI shutdown. A new subscription while shutdown is
still pending fails explicitly; it never creates a competing native stream.
Incompatible rate/channel requests and duplicate endpoints also fail explicitly
without disturbing existing inputs. There is no implicit resampling or channel
remapping. Actual backend rate, channel count and buffering depth are preserved.

Rate-change notifications reach every logical stream. Delivery is paused across
a native-thread rate change until subscribers have received the new format, so
no packet is intentionally delivered under their old rate. Existing source
attachments terminate on that notification, rather than claiming continuity
across reconfiguration. Native input disappearance closes all subscribers and
is logged. Different device IDs remain independent; aliases referring to the
same hardware through different driver/plugin IDs are not detected.

Tests cover one-open/eight-subscriber fanout, exact timing/bytes, separate
devices, independent/idempotent stop, actual rate/depth, incompatible formats,
same-turn reattachment, asynchronous shutdown, native loss, cross-thread rate
changes and concurrent packet delivery/endpoint destruction. They use injected
native streams, not physical hardware. The same registry is now used in the
worker for supported desktop inputs, with a second registry in the desktop
sharing each remote subscription among existing Measurements (see below).
This is not realtime certification or long-duration acceptance. Legacy callback
fanout is serial and uses synchronization.

### Worker-owned desktop inputs

The desktop installs a transport opener before creating any Measurements. For
CoreAudio, WASAPI and ALSA, `Client::openInput` now opens an authenticated local
worker subscription instead of a native desktop input. The worker uses the same
existing `Client::openInput` / plugin / `InputStreamRegistry` path; no second
backend or FFT/level implementation is introduced. Existing `InputDevice`,
Measurement channel routing, raw source attachments and analysis receive the
original Float32 bytes, native timing/flags, actual rate and buffer depth.
Output/generator streams remain in their established desktop path.

ASIO deliberately remains in its existing desktop registry: its plugin couples
input and output to one loaded driver. The worker rejects ASIO opens rather than
competing with that owner and does not initialize/enumerate the ASIO plugin.
Moving ASIO requires migrating shared duplex ownership,
including generator output; it is not supported for worker recording yet. iOS
retains its native in-process path and does not launch a companion.

Each device observer has a dedicated authenticated socket. After `input-open`
acknowledges the actual format, it carries length-prefixed binary protocol-1
packets with unchanged native Float32 payloads and integer frame/timing metadata.
Header integers are little-endian; native sample bytes are not converted because
both processes run on the same host. Bounds are 64 channels, 4096 frames per
native packet, 16 preallocated callback queue slots and a transport write queue
of four maximum-size packets. Unsupported/oversized input fails explicitly;
there is no resampling, truncation or silent fallback to a competing desktop
input. This currently limits supported desktop device formats accordingly.
The callback only enqueues; socket encoding/writes happen on the worker event
loop every 5 ms, not on the native callback. This adds transport latency and is
not a hard realtime or latency-equivalence claim.

A slow observer is disconnected when its write budget is exceeded, independently
of other subscribers. Callback queue loss preserves frame gaps and
`InputRejectedBefore`; malformed packets, worker loss, native disappearance and
a five-second delivery timeout terminate the affected desktop input explicitly.
Unexpected stream destruction now also sets the existing Measurement error state,
instead of leaving an active source with no stream. Native rate changes are sent
after queued old-rate packets and before resumed new-rate packets; source
attachments still terminate on reconfiguration. A reconnect starts a new stream,
never a claim of uninterrupted recording.

Opening input automatically attaches to the existing worker or launches this
application's companion. Startup/authentication/open failures surface as input
errors. An old companion without the bridge capability must be stopped while
idle and restarted using the new executable; it is not forcibly replaced.
Initial connection/open is synchronous and bounded; steady-state delivery is
event-driven. Disconnecting the workspace's status client does not close these
separate audio subscriptions. Closing a Measurement detaches only its handle;
closing the last observer releases that device. The idle worker remains available
until explicit shutdown, which is refused while any input subscription is active.

Subprocess tests cover eight independent observers sharing one synthetic native
input, the existing desktop registry/analysis byte path, actual rate/depth,
timing and exact sample bits (including NaN payloads), independent close,
format conflicts, rate changes, native loss, UI stalls, bounded slow-reader
isolation, truthful status and shutdown refusal. These are not physical driver,
generator-duplex, metrological, hardware-duration or worker-recorder acceptance.
Worker session recording now uses the same native owner, without routing archive
samples back through the UI.

### Experimental worker session recording

**Recording / status** opens a prepared individual measurement. Supply each
point's independently established Pa/digital-full-scale pressure factor and
explicitly confirm unvalidated recording. There is deliberately no invented
sensitivity default or conversion from a calibrator's nominal dB reference.
This does not perform calibration or apply the legacy source gain, polarity,
filters, reference offset or microphone frequency correction.
First select exponential Fast/Slow in the original Measurement options, then
prepare that source. Changing an older preparation's source configuration does
not retroactively alter its snapshot; create a fresh preparation.

The existing source UUID and its exact prepared OSM configuration are resolved
again before starting. Changed, missing, ASIO and generator-loopback sources are
rejected. The entire preparation, original checks, source/channel/device binding
and pressure factors are frozen in a SQLite audit event before dispatch.
Pre-check edits, cancellation and preparation-only report export then become
unavailable. The persistent workspace state is **recording requested**, not
proof that samples were acquired; only the authenticated worker reply confirms that.
The original preparation and pre-checks remain frozen after stop. Stopped
recordings can now be verified/imported for external post-check observations
and an unvalidated recorded-evidence PDF/JSON bundle, as described below.

The worker supports at most four simultaneous sessions and eight total points.
Each point uses the existing `SourceCapture` -> `SourceArchiveConsumer` ->
`BlockEnergyWriter` -> `TimeSeriesArchive` chain and the same native registry as
ordinary desktop Measurements. It does not open a parallel plugin/device path.
Per-point 32-slot raw queues accept at most 4096 frames and 64 channels per packet.
Callbacks enqueue; the worker event loop drains bounded batches and periodically
commits pending energy intervals (nominally about once per second). This is not
a realtime, unlimited-throughput, bounded disk-latency or power-loss guarantee.
At the maximum channel count the raw queues alone may use approximately 256 MiB
across eight points, plus archive/DSP/observer overhead. No hardware capacity
acceptance is implied.

The status dialog shows committed Leq(Z), sampled peak, exponential Fast/Slow
and maxima, plus corresponding A/C statistics from the shared filters. It also
shows pressure factors, actual rate, committed/dropped frames and invalid/clipped
samples. Unavailable levels remain unavailable; silence is `-inf`, not 0 dB.
Technical input coverage is not acoustic acceptance. Current archives retain
Z and A/C statistics with a 20 uPa pressure reference.

Each session has a `recordings/<session UUID>/session.json` manifest under the
worker state directory and existing hashed archives in point-UUID subdirectories.
The manifest is atomically replaced, but is not a signature and is not
transactionally atomic with SQLite or the individual point files.
The archive path is displayed. Multiple points attach sequentially; no
sample-synchronous multi-device start or verified UTC alignment is claimed.
Recording retains its frozen configuration when the desktop source is subsequently
edited or disabled. Closing its dialog/window or disconnecting UI control does
not stop it. A known or unconfirmed active recording prevents ordinary app exit:
return to stop it explicitly, or keep the application minimized.

**Stop recording** detaches via the registry barrier, drains pending samples and
closes the existing archives. Missing data, native loss, rate changes and storage
failures stay explicit; another independent session is not stopped. Stopped
sessions release their raw queues and archive locks. A storage-state commit failure
is reported as `persistence-error`, never a successful stop acknowledgement.
The input health check compares progress over five-second polling windows, not
a precise last-packet timeout. Packet/queue gaps remain visible in archive quality.

A lost start reply has an unknown outcome. Reconnect and refresh that session;
resending its identical frozen request cannot overwrite or silently restart
existing evidence. On worker restart, persisted `starting`/`recording` manifests
become `interrupted`, without reopening devices or inventing continuity.
Retained status summaries do not replace revalidating the hashed archives.

### Recorded evidence, external post-checks and report reuse

After a confirmed stop, **Verify archives for post-checks and evidence report**
opens each existing point archive with its existing lock, recovery, hash-chain
and closure validation. An active/locked archive, different immutable request,
wrong session/source/channel/pressure binding, absent data or damaged chain
is rejected explicitly. `stopped` and finalized `incomplete` manifests are
supported; interrupted or partially started recordings still need a separate
recovery/review workflow. No automatic repair or invented closure occurs.

The immutable SQLite import event retains manifest SHA-256, archive-chain roots,
actual sample rates, pressure factors, sample durations, quality counters and
worker-system-clock times/provenance. Leq(Z) and sampled peak are derived from
validated original energy totals through the existing `EnergyAccumulator`,
not copied from runtime status or calculated by a second report engine.
Incomplete input keeps aggregate levels unavailable; counters remain visible.
Clipping and uncertain clock intervals remain explicit even when input coverage
is complete. Import does not certify native timestamps, clocks or acoustic validity.
Identical verified imports are idempotent; different replacement evidence is refused.

The existing external-check form now also documents **post** observations after
the imported recording end. Calibrator/source identity, actual duration, UTC
offset, operator, protocol and correction history retain the existing checks.
Corrections cannot replace a pre-check with a post-check or replace captured
evidence. Pre-check history stays frozen. A documented post-check is unassessed,
not passed drift, calibration or instrument acceptance.

**Export recording evidence** reuses the same embedded HTML field/point/check
templates, PDF renderer, frozen JSON snapshot, staged SHA-256 bundle and journal
rollback as preparation exports. DE/EN reports include recorded levels, quality,
archive references and pre/post history, with missing checks explicitly missing.
The standard report does not copy original archive chunks or audio. A separate
local backend operation can export selected event clips after verifying their
metadata and audio into a private staging directory. Its manifest records
hashes; publishing or journal failure is reported and rolled back where possible.
Verification describes the copied evidence, not a promise that original files
remain unchanged. These remain draft evidence reports, not a normative
assessment, reviewer release, signed report or full measurement-archive bundle.
Automatic drift assessment, review/release and full job closeout
remain pending. Guided pre/post acquisition and captured post-check imports
now use the shared workflow described above.
Unreadable or malformed manifests explicitly prevent worker startup.
No automatic resume or scheduling is included in this recording increment.
Event audio is opt-in and limited to triggered clips, not continuous recording.

Synthetic subprocess tests cover native sharing, UI disconnect/reconnect, exact
archived energy, forced worker loss, interrupted recovery, failed partial starts,
rate/device loss isolated from another session, the four-session/eight-point
limits and manifest write failure. QML tests run prepare/start/stop through the
actual dialog and inspect the resulting archives in both themes and narrow/
large-font layouts. They are not physical driver or long-duration acceptance.

### Existing Measurement source attachment

`Measurement::beginSourceCapture()` attaches a bounded raw Float32 queue to an
already active physical input channel of that same Measurement. It does not call
`openInput`, reopen a device or start the companion. Inactive inputs and
synthetic generator-loopback channels are rejected.
The handle snapshots the source UUID, existing source configuration, native
format and selected channel. Queue configuration is validated before use.

The existing `InputDevice` callback copies the unchanged multichannel bytes
before invoking the original analysis path. The source's gain, reference offset,
polarity, filters and frequency calibration are not applied to these raw copies.
The source snapshot records their settings; a calibrated consumer must
explicitly define which transformations apply and must not apply them twice.
Stopping the capture leaves analysis/input running. Existing FFT reset behavior
remains separate: skipping analysis during an average reset does not skip the
raw capture attachment.

The source owns the producer lifetime; a consumer may retain its shared handle
and drain already queued originals after stop. Gain, offset, channel, polarity,
input-filter or calibration changes terminate the attachment as `SourceChanged`,
as do input replacement, format notification, input errors, deactivation and
source destruction. A new attachment requires a new snapshot; ended handles
cannot silently restart. Queue overflow remains explicit through sample indices,
rejection flags and loss counters. Malformed/partial-frame input terminates
capture rather than pretending it contains complete frames.

One Measurement may now have multiple independent capture attachments through
`SourceCaptureGroup`. Its **single existing packet observer** distributes the
same unchanged multichannel bytes and timing to each bounded SPSC queue.
Each attachment has its own sample origin, capacity, loss counters and one
archive-consumer claim; a slow or misconfigured subscriber cannot consume another
job's samples or make its loss disappear. A later subscriber starts at its first
delivered packet, not at another subscriber's frame zero.
`endSourceCapture(handle)` stops only the matching attachment, without stopping
analysis or other subscriptions. A foreign/null handle fails explicitly.
The no-argument method stops all current attachments. Source/configuration
changes invalidate all current attachments and retain queued data for final drain.
Abandoned handles are weakly registered and do not leave orphan queues alive.
The source capture mutex serializes registration, stop and packet distribution;
each consumer still runs separately. Registration can allocate; distribution does
not grow the attachment list. This is not a realtime or bounded-fan-out guarantee:
each additional subscriber requires its own queue memory and callback copy.
The eight-subscriber synthetic test is not the planned eight-point/30-day
hardware acceptance test.

Byte-only QIODevice writes still have no native timestamp flags. CoreAudio now
delivers optional native timing through the same endpoint (see below); the
archive continues to flag clock uncertainty when UTC is missing.
The source path still uses synchronization; this is not a
lock-free/native-callback realtime certification. The attachment is currently a
C++ integration API. The new session recorder instead attaches these same capture
and consumer components directly to the shared worker-owned native registry, so
durable recording does not depend on desktop observer/UI delivery.

Tests pass the existing `InputDevice` byte callback through the attachment and
channel/archive consumer, checking unchanged analysis bytes, channel energy,
gain non-application, unaligned buffers, overflow accounting, immutable source
identity, closure/drain behavior and concurrent production/consumption. These
tests use synthetic bytes, not a physical Measurement/driver fixture.
The native Metal app was also launched with the existing Measurement source:
Numeric A/C/Leq displays continued updating and the sound-level workspace stayed
disconnected. Normal application shutdown completed. This smoke check does not
exercise a running source-capture attachment or certify native capture lifetime.

### Captured field-check observation foundation

The existing source/archive consumer optionally observes a pre- or post-check
on its **same selected raw channel**, using `FieldCheckAccumulator` and the
existing `EnergyAccumulator`. It opens no device, consumes no second queue and
does not alter the original analysis. Pressure scaling comes only from the
archive format; the declared reference level affects deviation, not the input
gain or calibration. Source snapshot, session/point IDs, scaling and check phase
accompany the runtime result. Each consumer starts a fresh observation; there is
no daily or cross-session reuse.

Before consuming any queued block, a requested check's phase, reference level
and nominal frequency are committed with the source start (schema 2). They
cannot be changed or removed when recording the result. Ordinary starts remain
schema 1; both schemas and earlier check results remain readable.
`fieldCheckState()` distinguishes `NotRequested`, `Pending` and `Recorded`.
Interrupted capture, a crash between source closure and check-result commit,
or a missing requested result remains explicitly `Pending` after recovery.
Technical `inputComplete()` does not mean that a requested check exists or
passed. A pending observation is never reconstructed from another session.

Stability is the max-minus-min of complete, sample-counted **one-second Z-energy
windows**, not the range of arbitrary audio packets or GUI timer readings.
At least two complete windows are needed to report that range. A partial final
window is separately counted and excluded from the range, but included in total
energy and duration. Silence, non-finite values, clipping and discontinuities
cannot produce an apparently stable check. Gaps/native position jumps invalidate
continuity. Failed archive writes retain their retry semantics without
integrating the same check samples twice. `archiveComplete` remains false during
capture, after a failed final commit, and for incomplete terminal input, including
a loss at the end with no subsequent packet.

After the source closure commits, the consumer atomically writes
`field-check.ofmfc`: a schema-1 machine-observation summary (compact JSON plus
SHA-256), bounded to 1 MiB including the digest. It binds the individual session/point,
exact source-start payload digest and source-closure digest, and records the
phase/reference, raw energy/peak/counters and fixed-window extrema/counts.
Recovery validates the strict shape, checksum, bindings, count/duration
relationships, derived levels and raw energy/peak/clipping against the committed
chunks. A result cannot be replaced; an exact repeat is idempotent.
Missing or damaged prerequisite evidence is rejected. Ordinary archives without
a captured check remain readable and do not acquire an invented check.
Failed check-result commits are explicit and retryable; the consumer cannot
claim finished until both source closure and requested observation are committed.
Failed acoustic observations (silence, clipping, invalid input) are retained,
not silently discarded. `persisted` is separate from technical input coverage.

This is a **C++ observation API**, not yet an operator-confirmed calibration
protocol. The stored fixed-window summary is recovered, not recomputed from
original waveforms; individual window energies and audio are not stored by this
feature. Checksums are not signatures or external proof of authenticity, and
deleting all related evidence cannot be detected without the planned journal.
Deleting only a requested result leaves the source-start request visibly pending.
The nominal frequency is declared, not measured/verified. There is no acceptance
tolerance, warm-up selection, automatic adjustment, weighting/class validation
or normative minimum-duration claim. The guided UI, operator/calibrator evidence
and normative pre/post-session lifecycle remain pending. Existing manual external
observations remain clearly separate. Both kinds remain **unassessed**.

### Native timing on the existing macOS input

`audio::InputTiming` is the shared audio-side metadata type; the queue's existing
`SampleTiming` name is an alias, not a second representation. `InputDevice`
accepts packet metadata in addition to its legacy byte-only writes. Its packet
observer runs before the unchanged analysis callback, once per delivered packet.
Byte-only writes supply empty timing every time; they cannot reuse the previous
packet's position or timestamp. Callbacks are configured before input starts.

The CoreAudio input callback now respects `AudioTimeStamp` validity flags:
valid nonnegative integral sample positions below 2^53 are copied; valid host
time is converted using `AudioConvertHostTimeToNanos` into the native monotonic
clock domain when representable by signed 64-bit nanoseconds. Invalid supplied
fields set `TimestampError`, not invented positions. Missing flags remain
unavailable. The adapter does **not** substitute callback arrival time, claim
UTC, or turn the host clock into a wall clock.

The raw capture queue preserves this timing. The existing channel writer uses
native positions to detect device jumps independently of queue overflow,
invalidates continuous time response on discontinuity, and persists the
monotonic start and quality flags. Absolute native sample positions themselves
are not added to the current interval schema. With no trustworthy UTC mapping,
`ClockUncertain` remains set even when native monotonic timing is available.
`inputComplete` is still only technical input coverage, not verified clock
accuracy or calibration.

CoreAudio's initial input buffers are now **only enqueued**, rather than passed
through the input callback as if their allocated contents were recorded audio.
Failure of initial enqueue disposes the queue and reports the native error.
Only actual input callbacks deliver data to the existing endpoint. Output
buffer priming is unchanged.

Synthetic tests verify packet/legacy byte equality, timing reset on byte-only
writes, queue-loss flag composition, native-position discontinuity and binary
archive timing readback. macOS tests also exercise the real host-time conversion
and native validity/position boundaries. They do not establish device latency,
physical input continuity, timestamp accuracy or long-duration performance.
ASIO/iOS timing transport and complete backend error provenance remain
pending; their byte-only paths continue to report timing as unavailable. ALSA
timing is described in "Native backend robustness" below.

### Native timing and silent packets on Windows

The existing WASAPI input now requests device position and QPC position from
`IAudioCaptureClient::GetBuffer`. QPC is already expressed in 100-nanosecond
units by this API, not raw counter ticks; conversion to signed nanoseconds is
range-checked. `TIMESTAMP_ERROR` leaves both position outputs unavailable and
sets the error flag. `DATA_DISCONTINUITY` is forwarded independently. No UTC
mapping is claimed.

Every available packet is drained before the next event wait. A native
`SILENT` packet delivers the actual number of zero-valued Float32 frames to
the same input/analysis endpoint instead of silently omitting that time.
The zero buffer is allocated once, bounded by the negotiated capture-buffer
size, not allocated per packet. Invalid packet size/missing non-silent data
and native get/release errors are logged and stop the input loop; cleanup
destroys the source stream rather than silently continuing after an error.

Portable tests cover 100-nanosecond conversion and its exact overflow boundary,
timestamp-error/discontinuity flags, and synthetic timed silence through the
existing input, analysis callback and archive readback. The Windows-specific
capture loop additionally requires hosted compilation and physical-device
validation; a successful CI build is not a hardware continuity test.
API semantics: [Microsoft GetBuffer documentation](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudiocaptureclient-getbuffer).

### Native backend robustness

The inherited native backends were audited and corrected without adding a
parallel engine; every backend still delivers through the existing `Stream`,
shared input registry and `InputTiming` contract. A lost device ends its stream
through the existing `Stream::close()` path, so consumers observe explicit
source loss instead of a silently stalled input.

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
covered by `tst_sourcecapture`. Linux, Windows and iOS backends still require
hosted compilation and physical-device validation; CoreAudio is exercised by
the optional BlackHole smoke test in `tests/README.md`.

### Draining an attached source to its archive

`SourceArchiveConsumer` connects an existing `SourceCapture` handle to the
per-channel energy/time-response writer. It opens no audio devices, changes no
source settings and never closes the analysis input. The caller must provide
an open, empty archive with the same sample rate and an explicitly determined
Pa/full-scale factor; source gain is not silently interpreted as acoustic
calibration. A fresh zero-based source cannot append to an old archive and
pretend continuity. The source attachment permits one archive-consumer claim.
Do not also call `tryPop` from another consumer.

Construction commits the immutable source configuration before any queued
block is consumed. Storage failure throws explicitly, releases the consumer
claim and leaves queued input available for retry. An existing start record
cannot be rebound to a new capture, even if no chunks were committed: a new
capture is a new segment, not proven continuity after interruption.

Each `drain()` accepts a bounded number of blocks (1-65536). If an automatic
flush fails after a block was popped, the consumer retains that exact block
for retry before popping anything else. `flush()` can commit buffered intervals
without claiming the source ended. When the source publishes a terminal state,
drain verifies the queue is empty, explicitly flushes the final buffer and
commits the source closure before reporting `finished`. Publication is acquired before the empty-queue
check, so concurrent final input cannot be skipped. Source producer calls and
closure must still be serialized by the existing attachment mutex.

`inputComplete` is a narrow technical result: deliberate source stop, at least
one sample, all observed frames committed, no dropped/rejected input or
counter overflow, and finite selected-channel samples. Configuration changes,
malformed input, invalid samples and input loss are never normal completion.
The status retains source end reason, total input/loss counters, committed
frontier and trailing missing frames. In particular, a final overflow cannot
disappear merely because there is no later interval to carry `GapBefore`.
`finished` means final drain/flush finished, **not** that input was complete.
Neither property establishes acoustic calibration, trustworthy timestamps,
norm compliance or power-loss durability.

The source closure is now persisted and checked on archive recovery (see below).
Re-reading only the chunks still cannot establish whether trailing data was
lost or a normal stop occurred. Destruction before finalization warns rather
than implicitly flushing or claiming success.
The consumer runs on a caller-owned non-callback thread. Session recording now
owns and drains it on the worker event loop; guided check scheduling remains pending.

Synthetic tests cover existing `InputDevice` -> source capture -> bounded
consumer -> archive, exact-once retry after write failure, failed final flush,
end-of-input overflow, invalid samples, source changes, single-consumer ownership,
archive mismatch/recovery rejection, and concurrent producer closure.

### Persistent source closure

After final interval commit, `source-closure.ofmsc` stores the source UUID,
unchanged configuration snapshot, native channel count/selected channel, end
reason, observed frame count, dropped frames, rejected blocks and counter
overflow state. It binds these to session/point IDs, sample rate, pressure
scaling, chunk count, final chunk SHA-256, committed sample frontier, known gaps
and invalid-sample total. It is not a session signoff or calibration certificate.

The closure is a compact UTF-8 JSON object followed by its 32-byte
SHA-256 checksum. All 64-bit counters use decimal strings, not lossy JSON
numbers. Reads and writes are bounded to 1 MiB including the checksum; unknown
fields, unsupported versions, malformed counters and inconsistent accounting
are rejected. Known gaps plus trailing missing frames must equal dropped frames;
after counter overflow only lower-bound consistency is possible and completion
is always false. A present but invalid, unreadable or linked closure fails
archive opening explicitly rather than falling back to an unfinished archive.

Writing uses the existing archive writer lock and `QSaveFile` without direct
write fallback. An existing closure is never overwritten; repeating the exact
same finalization is idempotent. Finalized archives reject further appends,
including after reopening. Failure to commit the closure leaves the consumer
unfinished and retryable without rewriting already committed chunks.

Old/aborted archives without a closure remain readable but do not establish
normal completion. Deleting a final chunk while retaining the closure causes
recovery to fail. The checksum is **not a signature**: deletion of the closure
or coordinated rewriting of the entire archive cannot be proven without an
external trusted manifest. Atomic replacement is not a tested power-loss or
filesystem/hardware durability guarantee. Worker session manifests now provide
start/stop/crash classification, but completed measurement review, external
backup and signoff remain pending.

### Source configuration before the first archived sample

`source-start.ofmss` records schema 1 (ordinary source) or schema 2 (requested
field check), session/point IDs, sample rate, pressure
scaling, source UUID/snapshot and physical channel selection. It uses the same
bounded checksummed JSON reader and atomic writer as source closures. The
archive writer lock covers both records. A source start can only be introduced
before the first chunk; repeating identical configuration is idempotent and
changes/overwrites are rejected. This records the consumer's attachment
configuration, not a native capture timestamp or completed calibration.

After an interrupted consumer, recovery retains the source start and committed
chunks without claiming normal completion. Missing start records on legacy
archives remain supported. Present but malformed, mismatched, unreadable or
linked start records fail opening explicitly.

New closures for started archives use schema 2 and include the exact SHA-256
of the start record's payload. Both channel/source configuration and this
digest must match on finalization/recovery. Removing or changing the start
record while retaining a schema-2 closure therefore fails recovery. Legacy
schema-1 closures without starts remain readable and are not rewritten.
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

A non-finite sample or explicit capture discontinuity makes all time responses
and their maxima unavailable for the rest of that segment. Valid samples later
in the segment do not silently restore validity. Raw-energy diagnostics continue
to count the supplied positions, without inventing missing samples or duration.
`reset()` starts a new analysis segment; a future acquisition caller must retain
the gap/invalid interval in the archive and must not present reset as continuous
recovery. Result validity denotes technical sample continuity only, never
calibration acceptance, regulatory suitability or instrument-class validation.

Analytic tests cover step rise/decay at 8, 44.1, 48, 96 and 192 kHz, impulse
maxima, exact block partition invariance, pressure calibration, silence/empty
inputs, discontinuities, invalid inputs/count overflow and extreme finite
values. They also pass with address/undefined sanitizers.
The detector is connected to the shared hardware/synthetic channel consumer,
archive, imported evidence, reports and live UI.
Spectra, true-peak estimation, personal-exposure procedures and full
metrological/reference validation remain pending. Analysis and recording use
the same corrected frequency-weighting core described below.

### Shared frequency weighting

The shared A/B/C filter uses matched low-frequency poles and two identical
first-order sections fitted to the analogue high-frequency roll-off. The latter
match the analogue response at the reference and at 64% and 96% of
`min(20 kHz, 0.44 * sample rate)`; the final digital response is normalized
against the analogue curve at 1 kHz for rates of at least 4 kHz. At lower
rates, an in-band reference at one quarter of the sample rate retains the
analogue 1 kHz normalization. Filter state and coefficients use double
precision.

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
imported rates outside 4 kHz–1.536 MHz. This lower limit is not a full-band
qualification: low sample rates cannot represent frequencies above Nyquist.
These cases do not establish accuracy near Nyquist, for all transients, or for a
complete IEC-certified instrument.
Event times describe filtered samples and are not compensated for filter delay.

### Recording A/C and configuring comparisons

The existing recorder now retains A/C/Z Leq and sampled peaks, plus A/C
exponential Fast/Slow endpoints and maxima. Live committed values, reopened
archives, imported evidence and DE/EN PDF/JSON reports share the archive's
statistics. Unsupported development archive schemas are rejected explicitly;
silence is `"-inf"`, never a substitute for missing data.

In **New job**, choose **Custom / long-term monitoring** to enter optional
Leq(A) and sampled-peak(C) thresholds with a required rationale/source.
Leaving both blank means monitoring without threshold assessment.
The profile and rules are frozen with the job/preparation; create a new job
for different thresholds. Imported evidence freezes the diagnostic result too,
so session views and reports use the same result after reopening.

Custom LAE and LEX,8h metrics use only the recorded sample duration; they do
not establish personal occupational exposure or extrapolate a whole shift.
Unsupported environmental and occupational procedures remain not assessable;
the supported occupational references are described below.
Missing evidence, discontinuities, clipping and unsupported revisions cannot
yield an under-limit result. These comparisons do not prove an IEC instrument
class. Event-triggered audio capture exists in the in-progress backend but is
not yet available through the normal recording workflow.

### Time-series chunk foundation

The shared `TimeSeriesArchive` stores raw Z and filtered A/C energy intervals,
not audio samples. One writer holds a process lock
per archive directory. Files named `00000000000000000000.ofmts`, etc. are committed
using `QSaveFile` without direct-write fallback; existing chunks are never
overwritten by the archive API. Encoding, hashing, locking and storage belong on
the worker/consumer side, never in the realtime audio callback.

New chunks use schema 10 with little-endian fixed-width integers and IEEE-754 binary64 values
(Qt data stream version 6.8, double precision):

| Section | Fields | Bytes |
| --- | --- | --- |
| Header | `OFMSLTS` plus NUL; uint16 schema 10; uint32 sample rate; float64 Pa/full-scale; session UUID and session-point UUID as 16 RFC-4122 bytes each; uint64 chunk sequence; previous SHA-256 (32 zero bytes for the first chunk); uint32 interval count | 98 |
| Interval base | uint64 first sample, sample count, invalid count, clipped count; float64 sum of squared raw full-scale samples and absolute sampled peak; int64 UTC start (ms since Unix epoch), monotonic start (ns); uint32 quality flags | 68 each |
| Interval Z extension | uint32 availability flags (bit 0 only); float64 Fast mean square, Slow mean square, Fast maximum mean square, Slow maximum mean square, all in squared full-scale units | 36 each |
| Interval A extension, then C extension | uint32 availability flags (bit 0: weighted values, bit 1: interpolated peak); float64 energy sum, sampled absolute peak, Fast mean square, Slow mean square, Fast maximum mean square, Slow maximum mean square, interpolated peak | 60 each per curve |
| Short Leq extension | uint32 window seconds, uint32 availability flags (current and maximum), float64 current and historical maximum A-weighted levels | 24 each |
| Dose extension | uint32 availability (bit 0); three float64 interval dose percentages: NIOSH REL, OSHA PEL, OSHA HCA | 28 each |
| Trailer | SHA-256 of header and all interval bytes | 32 |

Each schema-10 interval is 276 bytes. The detector stores time-response
state at the interval's exclusive sample end, with Fast/Slow maxima over the
entire uninterrupted detector segment. Interpolated peaks in schema 10 are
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

The reader explicitly rejects other schema versions without modifying their files.
Development schema 8 used the previous frequency weighting and is not silently
treated as equivalent; schemas 5/6 also stored cumulative rather than
interval-local interpolated peaks. A/C display requires complete weighted
coverage, not just the latest available interval.
The shared Weighting filter runs once per curve; the same weighted samples
feed the existing energy accumulator and Fast/Slow meters. ADC clipping counts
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
append. It reports known missing samples and uncertain intervals; it never
inserts zero samples to conceal a gap. A writer-process exit without cleanup,
corruption/truncation, locked archives and failed writes are regression-tested.

The committed frontier contains only successfully finalized chunks. Buffers not
committed before a crash cannot be recovered or claimed as recorded. This is not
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

The producer returns an explicit acceptance/full/invalid/overflow result.
Known frame positions advance even when a block is rejected, so a later
successful block cannot conceal lost samples. Rejected blocks and frame losses
are counted, the next successful block carries a rejection flag, and counters
saturate/fail rather than wrapping. Explicit silence consists of actual zero
samples with real duration, not a skipped packet. A queue statistics read is a
diagnostic snapshot, not an atomic recording frontier.

`BlockEnergyWriter` consumes queue blocks outside the callback, extracts a fixed
input channel, and uses the same compensated accumulator as the analytic DSP
tests. It buffers bounded per-block energy intervals and writes chunks only on
an explicit `flush()` or before accepting a new block into a full buffer.
`bufferBlock()` success means **buffered, not recorded**. A failed flush retains
the old buffer and does not consume the new block. Unflushed destruction warns
explicitly and never claims a commit.

The consumer also runs the sample-continuous Z Fast/Slow detector on that same
selected channel. `bufferedInputLevels()` summarizes all accepted inputs in this
writer lifetime; `committedInputLevels()` advances only after their energy
intervals were successfully committed. Both include an exclusive input-frame
frontier. Failed writes and invalid new blocks do not advance either summary;
a successful retry processes a new block exactly once. Automatic chunk flushes
do not reset detector history. These are **in-memory summaries of inputs**, not
a claim that schema-1 chunks store Fast/Slow values or allow reconstructing them
from aggregate energy. The consumer now also stores the corresponding
per-interval detector states/maxima and A/C energy in new schema-10 chunks. Runtime cumulative
energy summaries are not reconstructed automatically when reopening an archive.

Queue gaps, native discontinuities, rejected input and recovered-archive
continuation invalidate the time response for this writer lifetime, while
raw-energy diagnostics continue. Missing wall/monotonic timestamps alone flag
archive clock uncertainty without inventing a sample gap. Technical sample
validity does not imply reliable wall-clock timing, committed completeness,
per-measurement calibration acceptance or regulatory validity. Reopening an
archive exposes its original committed sample frontier but no reconstructed
historical detector state.

Missing timestamp validity or a backend timestamp error becomes clock
uncertainty. A known queue gap is stored as missing sample coverage; a native
device-position jump or input rejection becomes a discontinuity. A recovered
archive's first new interval is always discontinuous/uncertain because archive
readability does not prove runtime continuity. Raw device positions are currently
used for continuity detection, not stored as a separate original backend trace;
that richer provenance still needs acquisition/journal integration.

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
These four suites also pass the existing address/undefined sanitizer build.
This is not a realtime performance, hardware-capture, thread-sanitizer or
30-day endurance certification. Supported desktop inputs use the shared worker;
physical-hardware capture and every backend/platform combination are not certified.

### Headless companion transport

The same application binary supports an internal `--soundlevel-worker` entry
point that creates a `QCoreApplication` without loading QML, creating windows,
selecting a graphics backend or opening audio devices at startup. Audio plugins
are initialized lazily on the first authenticated input request. On Windows the
headless entry point initializes COM for the existing backends. The sound-level
workspace can explicitly connect to or start this companion; desktop input opens
also attach/start it. Session commands, login autostart and scheduling remain pending.

The worker holds an exclusive process lock under `soundlevel/worker` in the
application data directory. A duplicate process exits with code 2 and must not
remove the active owner's endpoint or replace its key. A restart after process
loss acquires the stale lock and rotates the key. It does not claim that any
measurement survived or recovered continuously.

The local endpoint name is `ofm-soundlevel-` plus the first 24 hexadecimal
SHA-256 characters of the canonical worker directory path. Qt provides a
current-user local socket; it is not an HTTP endpoint. Browser access is outside
the current plan. A fresh 256-bit random startup key is written
atomically to `worker.key` after the endpoint is listening and before dispatching
requests, restricted to its owner
and never logged. Clients
must read that key locally and authenticate within five seconds. Local
administrators or code running as the same user remain outside this trust boundary.
Windows ACL/deployment behavior still needs native validation.

Protocol 1 uses newline-delimited UTF-8 JSON objects, at most 65536 bytes per
request, with `protocol: 1`, a nonempty string `id` (at most 128 characters),
and a string `method`. The first method is `authenticate` with the hex key in
`token`. Replies echo `protocol` and `id` and contain either `result` or an
explicit `error` object with `code` and `message`. Unsupported versions/methods,
malformed JSON, oversized frames and authentication failures are rejected;
there is no permissive fallback. Active connections are capped at 32 and
queued replies at 256 KiB per connection.

Authenticated methods are `status`, idle `shutdown`, `input-open` (above),
`session-start`, `session-status` and `session-stop`. Status reports `idle`,
`observing` or `recording`, unique active device IDs, active session IDs/count,
`inputBridgeAvailable` and `sessionRecordingAvailable`. The old generic
`captureAvailable: false` field remains for protocol compatibility; use the
explicit session capability, not that legacy field. Session command rejections
retain the authenticated connection and display an error. Shutdown refuses active
input subscriptions and recording sessions; stop them explicitly first.

Independent-process tests cover authentication, ownership, client reconnect
without worker replacement, key rotation after process loss, malformed and
fragmented requests, pipelined IDs, connection deadlines and slow-reader
backpressure. They pass with address/undefined sanitizers. The actual macOS app
binary was also launched headlessly and checked through authentication,
truthful idle status and graceful shutdown; the temporary process was stopped.

### Desktop companion connection

All desktop measurement windows share one client. **Connect / start companion**
first attempts to attach to the existing owner and launches at most one detached
process per connection attempt if needed. The launch uses the current application
executable and does not create an unbounded append-only diagnostic file: worker
diagnostics use standard error, not an evidence archive. A detached launch is not
proof that initialization succeeded; only authenticated, matching-instance
status enables the connected controls. Launch, authentication, protocol and
deadline errors are shown in the workspace.

The client has a ten-second connection/reconnection budget, five-second request
deadline and two-second status heartbeat. A lost connection immediately clears
all displayed status and timestamps before retrying. Repeated authentication
disconnects do not extend the budget. The status timestamp denotes a control
reply, **not an audio sample or durable recording frontier**.

**Disconnect UI** and UI destruction do not stop the companion. Reconnection
attaches to the same worker instance while it remains alive. **Stop idle
companion** requires explicit confirmation, refreshes idle status and waits for
the shutdown acknowledgement. If that acknowledgement is lost, the outcome is
reported as unknown; the stop intent is not replayed against a replacement
worker. The control client now accepts truthful idle/observing status and disables
idle shutdown while inputs are active. The recording UI separately requires
explicit start/stop and does not infer a stopped recording from UI destruction.
This is not proof of recording surviving worker or process failure.

Automated client tests cover attachment, heartbeat, UI destruction, owner
replacement, stale-status removal, failed launch, invalid keys/replies/status,
unknown shutdown outcomes, reentrant disconnects and bounded connection/request
deadlines. Shared QML controls are exercised in light and dark themes, including
confirmation and reconnection without a replacement worker.

The native Metal application was also checked at the minimum workspace size:
light/dark rendering, two synchronized windows, disconnect/reconnect, cancellation
of shutdown, detached startup, normal desktop exit while the idle worker stayed
responsive, attachment after desktop restart to that same instance, and explicit
confirmed shutdown. The temporary desktop and companion processes were stopped;
the companion removed its key and process lock. This does not substitute for
Windows testing or active-recording recovery tests.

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

Distribute `build-metal/deploy/OpenForkMeasure-macOS.zip`. The archive contains the required Qt 6 frameworks, platform plug-ins, and QML modules, including Qt Quick Effects. A public release still requires Developer ID signing and Apple notarization to avoid Gatekeeper warnings; see [Signing and distribution](SIGNING.md#macos-developer-id-and-notarization).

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

`soundlevel::Assessment::profileCatalog()` supplies six workspace profiles:
two audience procedures, three occupational references and custom thresholds.
`Assessment::evaluate(profile, points)` is a pure JSON assessment of the immutable
session profile, not a standards/conformity engine. Profile revision 2 adds saved
`assessmentRules`; revision 1 and unknown revisions are not assessable rather than
silently reinterpreted. Supported built-in procedures use revision 3 and must
match the embedded catalog exactly. Site-specific German immission procedures
are not implemented.

NIOSH REL (85 dB(A), 8 h, 3 dB exchange, 80 dB(A) threshold) and OSHA PEL
(90 dB(A), 8 h, 5 dB exchange, 90 dB(A) threshold) / HCA (80 dB(A) threshold)
integrate calibrated A-weighted SLOW levels **at every sample** in the existing
`LevelDetector`. Dose is `100 * sum(dt / T(L))`, with
`T(L) = 8 h / 2^((L - criterion)/exchange)`. No overall-Leq approximation,
block-end sampling or level quantization is used. The shared archive persists
interval contributions, recovers their compensated sums and supplies the same
values to live displays and reports. NIOSH TWA is `85 + 10 log10(D/100)`;
OSHA TWA is `90 + 16.61 log10(D/100)`. Decisions compare dose directly:
NIOSH flags 100%, OSHA PEL allows 100%, HCA flags 50% as an action warning.
This avoids rounding the HCA boundary through the approximate 16.61 coefficient.
Values above the tabulated range continue to add dose, not disappear from it;
the NIOSH ceiling and OSHA impulsive peak advice are documented, not automatically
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
  not action values. The reproduction is not updated for EU amendments after
  2020; the live EUR-Lex text was unavailable to the retrieval tool.

The six EU rules remain distinct, retaining source, article, rule revision and
original pressure thresholds. C-peak reference dB values are computed as
`20 log10(pressurePa / 0.00002)` directly from the pressure threshold, not the directive's explanatory
135/137/140 dB footnotes. Action reference comparisons flag equality; exposure
limit reference comparisons allow equality. These are diagnostic comparisons
only: fixed measurement points cannot establish a worker's personal exposure,
and sampled C peaks are not certified instantaneous peaks. National
implementation, measurement uncertainty, protector attenuation, weekly exposure
and normative instrument/procedure validation are outside this core. Accordingly
no occupational profile returns a regulatory pass. `under-limit` means only
below the reference in the recorded data. EU exposure-limit comparisons are
explicitly before hearing-protector attenuation; action values produce warnings.
Audience transfer corrections are never applied to occupational rules.

Per-point `laeDb = leqADb + 10 log10(durationSeconds / 1 second)` and
`lex8hDb = leqADb + 10 log10(durationSeconds / 28800 seconds)` use only actual
recorded sample duration. The latter is the measured recording's normalized
contribution, **not an established daily personal exposure**. Points are never
summed, missing time is never filled, and a short recording is never extrapolated
to a complete shift. No new sample processing or DSP accumulation occurs here.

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

Save this whole object before session preparation; evaluation never looks up
replacement custom thresholds. Rule IDs must be unique, limits finite JSON
numbers, and the metric one of `leqADb`, `leqCDb`, `leqZDb`,
`sampledPeakCDb`, `fastMaximumADb`, `slowMaximumADb`, `impulseMaximumADb`,
`laeDb`, or `lex8hDb`. Custom `under-limit`/`over-limit` describes only these saved
operator thresholds, not legal compliance.

Each input point requires boolean `inputComplete: true`, positive finite numeric
`durationSeconds`, and string-integer `clippedSamples`, `invalidSamples`,
`missingSamples` all exactly `"0"`. Metrics must be finite JSON numbers or the
valid-silence string `"-inf"`; null, missing, other strings and invalid evidence
never become zero or pass. Assessment output retains the original profile,
individual rule thresholds and per-point metrics/results. Any unassessable point
or rule makes the overall result `not-assessable`, including when another point
exceeds a threshold. The focused validation target is `tst_assessment` / CTest
`assessment`.
