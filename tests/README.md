# Tests

The suite covers DSP, measurement, recording, remote and UI behavior with
synthetic data. `ctest` runs 26 suites; on Unix with Bash and Python 3 it also
tests the QML report. Build `OpenForkMeasureTests` first.

Suites that use settings, autosave or remote state call
`testisolation::isolateAppData()` (`testisolation.h`). It redirects the
application data folder to Qt's test location (`~/.qttest`) under a unique name
and removes it on exit, so tests never touch the real user folders.

Covered behavior:

- Leq constant-level and energetic averaging
- FIFO float/complex averaging excludes NaN and infinity on insertion and
  eviction; transfer magnitude and phase recover after a silent reference
  without resetting the average
- Z-weighting pass-through
- Log (LTW) transform bit-identical to the original accumulation across
  windows, norms, alignments, denominators and buffer wrap; `logBenchmark`
  times one transform
- A- and C-weighting response points at 48 kHz
- RMS, peak, and rolling-window metering
- LCpeak − LC for the IEC 61672-1 one-cycle and half-cycle tone bursts at
  44.1, 48 and 96 kHz with sub-sample burst offsets
- Weighting and meter name mappings
- Calibration CSV/TSV parsing, sorting, clamping, and interpolation
- Remote TCP frame headers, fragmented input and bounded payload handling
- Qt metatype normalization for standard and custom remote values
- Shared dropdown selection visibility and text contrast in light/dark themes,
  with string and named-role models and real mouse selection after rendering
- Keyboard shortcut defaults without collisions in overlapping scopes,
  rejection of reserved and unmodified keys, reassignment, reset and
  persistence of overrides
- Menu toggles naming their target mode/appearance

QML is additionally checked by the `all_qmllint` target, which must report no
findings (see [docs/DEVELOPMENT.md](../docs/DEVELOPMENT.md)).
The report regression checks that stale AOT artifacts are excluded and that
missing statistics or a failed AOT target are reported as errors.

These checks are regression baselines, not a statement of DIN or IEC certification.

Analysis view tests exercise split/rearrange and preset persistence, trace
management and averaging, and restoration across processes. The QML tests also
check numeric-grid resizing without a window resize and close properties when
their meter or chart is removed. A properties-bar test collapses and expands the
bar in a split view and checks that the open panel and previous height return.
Both sidebars are collapsed and expanded through their chevron tab and must
return to their previous width. A chart-move test checks that rebuilt layouts
take retained charts out of the old split views before those are destroyed. A
normal window-close/restart test checks that later edits, split sizes, trace
selections and numeric meter sources survive without overwriting the selected
preset. Worker lifecycle tests use temporary directories and synthetic inputs
to check exit confirmation, active-capture protection and other clients keeping
the worker alive, including recording while all clients are disconnected.
They also check that a failed archive-state write blocks shutdown and can be
retried without discarding the recording.
Header tests distinguish recordings, guided checks, live input and unknown or
outdated status. A trace-group test checks that the closed group's color indicators
follow child reorder, removal and color edits. Trace drag tests hover into and
out of groups, drop on a chart and use the new-group menu items; unit tests
cover grouping selected traces, move refusals for remote and equalizer lists,
and charts unrolling dropped groups. The tests use isolated settings
and synthetic data.

Measurement regressions cover frozen incomplete/complete half-hour values,
the LCpeak metric (not a Slow sampled peak), silent versus missing
levels, viewport stability on source updates, and profile-scoped presets that
fill their grid and do not retain per-window source IDs. Meter tests check that
a tile matching a rule is marked and uses its limit without overwriting the
tile's own threshold, that Max/Interpolated/LE/LEX read the archive or recorder
values with location corrections applied once, and that Leq statistics since a
reset keep the running windows. Numeric-to-Timeline switches retain the
measurement viewport, corrections and limit; fixed-source properties hide
dashboard-managed time controls without removing Analysis controls. Initial
observation skips stored traces and preserves explicit deselection on source
list changes. Remote point editing/removal is disabled in QML and explicitly
denied by the workspace proxy. Event tests click the actual timeline
markers inside the shared split layout.

Input-volume tests cover the worker documenting a changed system volume
without stopping the capture, its import into recording evidence, the report
listing changes or confirming an unchanged volume, rejection of a source
calibration captured across a change and the stored volume after applying it.
App-wide calibration tests keep a guided source calibration valid for later
preparations while the chain is unchanged, invalidate it after gain, sample
rate or input volume changes, ignore unstable or deviating captures, and store
it as pre-check with its original capture time when recording is requested.
Workspace, report and UI tests document pre-checks through `capturedcheck.h`,
which writes a short synthetic calibrator capture and confirms it like a guided
check; checks are never entered manually.
The common timeline codec is checked through a JSON text round trip with sample
positions above JavaScript's exact integer range, bit-identical linear energy,
silent C energy, exact invalid counts, gaps, unavailable weightings,
malformed-input rejection and retained immutable snapshots. A gap before a
valid interval remains drawable, while an interrupted bucket does not.
The timeline readout reports corrected interval levels and no values in gaps;
its legend data, reset to the home range or automatic range, and persisted
exceedance highlighting are covered in the meter plot tests. Profile rules
select the default curves and their limits; a changed selection persists per
profile and resets; running curves break at clock block bounds and the curve
JSON round trip is bit-identical. The archive test checks that the last
timeline bucket's running values (including LEX,8h and LAE) equal the
recording's level metrics, dose
and clock windows bit for bit. A live Measurement's running values equal its
LEX, LAE, LAS/LAF maxima, LCpeak and 30-minute clock window statistics, restart
after a statistics reset without changing earlier entries, carry no dose and
reach the live observation JSON unchanged; the picker offers only curves a
source delivers.
Native snapshots also cover a reset followed by different energy at identical
sample positions and clearing the timeline when switching to rolling meters.
Deactivation and input-error notifications expose an already-cleared timeline,
allow synchronous level reads, and do not mutate retained snapshots.
Timeline source, Remote and independent-window tests consume the same retained
immutable snapshots as rendering; there is no separate copying Source API.
In recording mode the timeline source keeps levels, time weighting and
clock-window values of the recording point and reads only peaks and live Leq
meters from the recorded source. A configuration guard blocks device, channel,
input filter, level response and microphone-response changes of a recorded
Measurement.
Live input timing and sample-based levels survive analysis-average resets and
FFT mode changes. Recording tests attach the shared capture components directly
to input-registry subscriptions, not to a separate desktop Measurement tap.

Delay-control tests check that the finder button and shortcut apply positive
and negative delays to the existing processing pipeline, reset returns it to
zero, and the editor stays synchronized after source switches and manual edits.
The controls also apply and reset delays on remote measurement sources.
Generator octave-button tests check local and remote frequency changes,
continued synchronization after external changes, and the upper frequency limit.
Trace and generator-channel selector tests verify external changes are reflected
in both their labels and open menus, and subsequent clicks use the current state.
The session UI tests exercise localized SpinBox formatting and input, measured
location corrections, worker errors, offline setup/history and observation
subscription cleanup using synthetic recordings and temporary workspaces.
They also check guided-check warnings when hosts reuse a recording ID, and
warning visibility and dismissal in the measurement window.

Piano-keyboard tests cover equal-tempered note/cents conversion and tuning,
semitone-bin aggregation, unavailable data, multiple selected traces and group
visibility, stored-trace gain, chart-type changes, and settings/preset restoration.
Temperament tests check that every table closes the circle of fifths on 8400
cents, that A4 stays on the reference pitch, that just and Pythagorean intervals
land on their published cent values, that note/frequency round-trips hold for
every note in every temperament, and that band edges follow the tuning. A
geometry test checks that all white keys of an octave are the same width and
that each key is centred on its note frequency, and that every key covers its
semitone band exactly for every note in every temperament. Layout tests check
that the Piano layout draws shorter black keys, that a highlighted white key
covers its full visible width, and that the black key drawn on top keeps the
highlight from bleeding into its upper part.
The opt-in native analysis rendering test also feeds synthetic tones through the
existing Measurement and can capture light/dark screenshots. No audio device is
opened.

Cancellation tests cover cancelling a preparation without a reason and keeping
its rows for the report.

Measurement-point tests cover editing a point's name, source and equipment,
rejecting an incomplete chain, deleting a point, refusing to delete a point that
a prepared measurement references, rebinding a point whose analysis source was
recreated, and the explicit error when no source matches.

The analysis recovery test runs Off, low-pass and FIFO averaging through the
existing Measurement with synthetic input. Silence retains the existing zero
transfer-magnitude fallback; undefined phase samples cannot poison the FIFO
running sum. These cases do not open native audio devices. The same finite-value
guards are compiled on every platform, including Windows.

Spectrogram tests exercise the shared OpenGL/Metal history and mesh with
1/4/60-second windows at different update rates, bounded retention, covered
time boundaries without invented startup data, valid triangle-strip indices,
linear-power aggregation, recoloring, pause/resume and frequency-grid changes.
Chart settings and the real QML controls cover history/floor persistence,
editing and the optional view range. These checks do not replace native GPU
rendering tests.
The opt-in `spectrogramNativeRendering` case checks actual chart pixels with
synthetic spectra, a continuously filled history edge, pause, a 60-second view
and recoloring after floor changes:
run `OPENFORKMEASURE_TEST_GPU=1 ./build/tests/tst_meterplot spectrogramNativeRendering`
on a native display (without the offscreen platform). A Metal test executable
must run inside an app bundle with the generated `lib.metallib` in Resources.
It opens no physical audio device.

The app test targets copy `lib.metallib` next to the executable at build time.
Without it the Metal renderer reports a renderer error for every chart, and the
modal error popup swallows the synthetic mouse events the UI tests drive the
interface with, so those tests fail for reasons unrelated to what they check.

## Remote integration

The `remote` suite uses temporary identities/workspaces and loopback endpoints.
It checks private persistent identities, certificate pins and pairing secrets,
observer/deletion denial, separate generator permission and pending results,
unavailable/silent live Leq, remote sample-rate-based delay, recording continuity
across network loss, and rejection of corrupt or oversized report chunks.
It does not open physical audio inputs or modify normal application settings.
Additional coverage checks persistent pairing/revocation, compressed-frame
rejection without expansion, the shared remote preparation/check workflow,
and actual main-window permissions/navigation. Multi-host tests reuse IDs and
check independent host/session windows, pending-command handling on host
switches, and nonempty recorded history.

```sh
cmake --build build --target tst_remote
ctest --test-dir build -R '^(remote|math|meterplot|sessionui)$' --output-on-failure
```

The full regression suite and the remote suite linked against bootstrapped
OpenSSL 3.5 LTS were validated locally on macOS. This does not
replace hosted cross-platform CI or a real multi-computer LAN test.

Build and run through the main CMake project:

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## Real macOS audio input

The default suite uses synthetic inputs and does not prove that a hardware device
can be opened. For an explicit CoreAudio smoke test, select an available input by
its exact device name:

```sh
OPENFORKMEASURE_TEST_AUDIO_DEVICE='BlackHole 2ch' \
  ./build/tests/tst_workerinput nativeCoreAudioInput
```

This opens the selected device through the worker in a separate process, checks
continuous sample delivery, and records a temporary measurement while the live
input remains active. Use a virtual loopback device to avoid capturing microphone
audio. The test is skipped unless the environment variable is set.

Native audio packets are split in the shared input registry into at most 4096
frames, preserving frame positions and timestamp offsets. CoreAudio device UIDs,
not process-local numeric AudioObjectIDs, identify devices across processes.
Existing local device selections and generator settings retain their original IDs.
