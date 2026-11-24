# OpenForkMeasure documentation

This directory contains technical documentation maintained for the fork.

## Current documents

- This file: feature behavior, measurement contracts and limits
- [Developer guide](DEVELOPMENT.md): build, tests, QML conventions and engineering rules
- [Build and performance baseline](BUILD_AND_PERFORMANCE.md): build matrix, CI and platform notes
- [Signing and distribution](SIGNING.md): code signing, notarization and release packages per platform
- [Test coverage](../tests/README.md)

## Menus and keyboard shortcuts

**View** switches between **Analysis** and **Measurements** and between dark
and light mode; each entry names the target state. Full screen is offered only
where the platform supports it. Every command has one entry in the shortcut
registry with platform-native defaults (⌘ on macOS, Ctrl elsewhere).
**Help → Keyboard Shortcuts…** lists, searches and reassigns them; system
shortcuts are refused and conflicts must be confirmed. Analysis shortcuts work
only in Analysis and Measurements shortcuts only in Measurements; starting or
stopping a recording always asks for confirmation. Overrides are saved in the
application settings.

**Analysis → New Analysis Window** (default **Ctrl+Shift+N** in Analysis, as the
Measurements entry in Measurements) opens another window with its own charts and
properties bar on the same sources. It starts as a copy of the current chart
layout and chart settings, has no source sidebar and is not kept: its settings
are removed when it is closed, and its traces cannot be changed there.

## Measurement capability inventory and modernization contracts

This inventory distinguishes active functionality from work in progress.
The Measurements workflow combines jobs, measurement points, preparation,
live recording, history, reports and local event review. Opt-in event audio,
verification, playback, annotations and selected-clip export use the same
recording and archive owners. The tests verify the software's processing;
qualifying a user's measurement chain is outside the project scope.

### Capability ownership and disposition

| Capability | Existing owner and UI entry | Status / disposition | Regression coverage |
| --- | --- | --- | --- |
| Job creation, profile selection, points, equipment, draft archival | [Workspace](../src/workspace/workspace.cpp), [Preparation](../qml/Measurements/PreparationPane.qml) | Active; inline setup. Measurement points are named job points, not a second location database. Editing or removing existing points is host-local; remote point creation remains available. | [Workspace tests](../tests/tst_workspace.cpp), [UI tests](../tests/tst_measurementui.cpp) |
| Individual preparation, rename, cancellation, frozen point/profile snapshots | [Measurement persistence](../src/workspace/workspace_measurements.cpp), [Measurements](../qml/Measurements/MeasurementList.qml) | Active; retain independent measurements under a job and immutable evidence. | Workspace / UI tests |
| Built-in profiles and custom template save/edit/delete | [Assessment](../src/assessment/assessment.cpp), [catalog](../src/assessment/profiles/catalog.json), [Profile library](../qml/Measurements/ProfileLibrary.qml) | Active. Template edits do not rewrite existing preparations or their profile snapshots. | [Assessment tests](../tests/tst_assessment.cpp), Workspace / UI tests |
| Custom metric editing and availability | Assessment, [Profile form](../qml/Measurements/ProfileForm.qml) | The editor uses the shared metric catalog for available recording metrics and comparison operators. Unavailable saved metrics remain visible and are not represented as available measurements. | Assessment / UI tests |
| Guided pre/post checks and the app-wide source calibration as pre-check | [Check persistence](../src/workspace/workspace_capturedchecks.cpp), [Captured check](../qml/Measurements/CapturedCheck.qml) | Active; checks are captured evidence only. `recordGuidedCheck` has local and Remote callers; `confirmSourceCalibration` is local only. | Workspace / UI / [Remote tests](../tests/tst_remote.cpp) |
| Guided acoustic checks and gain adjustment with repeated pre-check | Check persistence, shared [Calibration](../src/math/calibration.h), Captured check | Active; preserve guarded gain change, rollback and fresh preparation. No automatic equipment certification. | Workspace / [field-check tests](../tests/tst_fieldcheckaccumulator.cpp) / UI tests |
| A/C location comparison, application and enable/disable | Check persistence, [Input source](../src/source/inputsource.cpp), [Location check](../qml/Measurements/LocationCheck.qml) | Active; one source correction, applied once. Remove misleading per-location setup action: use New measurement, then its real guided checks. | Workspace / [chart tests](../tests/tst_meterplot.cpp) / UI tests |
| Source binding, capture and bounded concurrent recording | [Input registry](../src/audio/inputstreamregistry.cpp), [Recording](../src/worker/recording.cpp), [SourceArchiveConsumer](../src/audio/capture/sourcearchiveconsumer.cpp) | Active; reuse input registry and sole queue consumer. Four measurements/eight points is the current worker-wide limit, not unlimited capture. | [Input tests](../tests/tst_workerinput.cpp), [source tests](../tests/tst_sourcecapture.cpp), [registry tests](../tests/tst_inputstreamregistry.cpp) |
| Recording setup, frozen start request, stop, reconnect, retry and archive review | [Recording persistence](../src/workspace/workspace_recording.cpp), [WorkerClient](../src/worker/workerclient.cpp), [Recording dialog](../qml/Measurements/Recording.qml) | Active. Keep failure/recovery controls: a rejected start can leave the dialog in monitoring state. Raw diagnostics show readings/coverage, not fixed 99/135 dB comparisons independent of the selected profile. | UI / [client tests](../tests/tst_workerclient.cpp) / [worker tests](../tests/tst_measurementworker.cpp) |
| Observation without recording | Input source, [Dashboard](../qml/Measurements/Dashboard.qml) | Active; bounded display-only history, no archive or new input. Do not substitute it for recorded evidence. | UI / chart tests |
| Recorded Live, profile preview and independent measurement windows | WorkerClient measurement subscriptions, Dashboard / [Measurements view](../qml/Measurements/MeasurementsView.qml) | Active; selected-measurement freshness and targeted Stop. Display-profile overrides never edit the frozen recording. Closing a view releases its subscription, not capture. | UI / chart / client tests |
| Finalized archive import, assessment, history and bounded timelines | Recording persistence, [TimeSeriesArchive](../src/storage/timeseriesarchive.cpp), Assessment, [TimelinePlot](../src/chart/timelineplot.cpp) | Active; digest verification and explicit coverage/quality. Keep committed Live separate from finalized History. | [Archive tests](../tests/tst_timeseriesarchive.cpp), Workspace / UI tests |
| Measurement report: PDF, JSON and manifest export | [Report persistence](../src/workspace/workspace_reports.cpp), [report renderer](../src/report/measurementreport.cpp), Measurements | Active; one frozen snapshot/export pipeline. Preserve rollback and archive re-verification; synchronous export is a performance watchpoint. | [Report tests](../tests/tst_measurementreport.cpp), Workspace tests |
| Measurement/job/archive deletion and recovery | Measurement persistence, local Measurements / Preparation actions | Active; host-local only, identity/path/lock guards and staged cleanup. The same transaction includes owned event clips and refuses changed or unowned evidence. | Workspace / Remote tests |
| Remote discovery, pairing, roles, commands and multi-measurement status | [Remote server](../src/remote/server.cpp), [remote client](../src/remote/remoteclient.cpp), shared workspace views | Active; keep persistent trust, explicit revocation, command deduplication and pending/unknown states. No Remote deletion or clip retrieval/playback. | Remote / client / worker tests |
| Event-triggered audio, event review and human annotations | [SourceArchiveConsumer](../src/audio/capture/sourcearchiveconsumer.cpp), [EventAudioArchive](../src/storage/eventaudioarchive.cpp), [EventAudioPlayer](../src/audio/eventaudioplayer.cpp), [Event review](../qml/Measurements/EventReview.qml), workspace/report owners above | Opt-in capture, local review and selected-clip export are integrated. Hardware validation remains. No second capture, DSP or WAV implementation. | [Event-audio tests](../tests/tst_eventaudio.cpp), source / worker / UI tests |

The unused standalone connection panel and its artificial two-panel UI harness
were removed together with their resource entry. Connecting capture remains in
the active recording/check workflows; authenticated idle shutdown and disconnect
semantics remain in WorkerClient and its tests. Removing the panel does not
remove the background recording worker.

### Metric and shared-core boundaries

| Data family | Current capability / limitation | Integration contract |
| --- | --- | --- |
| Recording energy | A/C/Z whole-recording Leq, LAE and eight-hour-normalized contribution | Sample-energy integration with declared pressure scale; no gap filling, shift extrapolation, point summation or personal-exposure claim. |
| Time response and peak | A/C/Z Fast/Slow and maxima; sampled peak and LCpeak | Reuse Weighting/Meter/LevelDetector. LCpeak refines the largest C-weighted sample by parabolic interpolation and is tested against the IEC 61672-1 tone-burst reference differences at 44.1, 48 and 96 kHz; lifetime maxima are not current trigger signals. |
| Rolling Leq | Sliding A- and C-Leq over 1/5/10/15/30/60/120 minutes | One shared window over whole closed intervals (`RollingLeqSet`): the archive keeps all 14 windows and the event recorder the windows of its rules. A window is exact when the intervals cover its length and enclosing when the oldest interval sticks out; the maximum is taken over full valid windows only and comes from exact windows when there are any. The recorder ends every interval at whole-second sample boundaries (besides half-hour boundaries), so windows of whole seconds are exact for any device block size. Do not silently reinterpret whole-recording, rolling-window or maximum values as one another. |
| Audience windows | Clock-aligned 30-minute A/C profile levels, including explicit observed/complete coverage | Existing timezone/UTC provenance and energy grouping; plot bins are not profile windows. An incomplete window is not a completed interval. |
| Custom rules | A/C/Z Leq, sampled C-Peak, A Fast/Slow/Impulse maxima, LAE, LEX8h are accepted rule keys | Accepted key does not guarantee available input. In particular, Impulse is not supplied by the current recording detector; remain unavailable until correctly implemented. |
| Observation / analysis | Existing exponential Fast/Slow and sample-energy Leq; other analysis averaging modes also exist | Label signal, time response and window honestly. Source-only observation lacks recording peak/profile-window evidence and is not a report assessment. |

Raw capture precedes analysis gain/polarity, reference offset, FFT filters and
frequency/phase calibration. Analysis metering uses gain and its selected notch
filter. The recorder uses raw samples and
`Pa/fullscale = 20e-6 * 10^((140 + gainDb) / 20)` once. The location correction
is separate from gain, FFT calibration and transfer-reference offset; do not
alter raw archive/audio bytes with it. Only compare surfaces as equal when
their declared signal chains, windows and correction reference match.

The shared A/B/C weighting uses sample-rate-dependent digital filters normalized
against the analogue reference at 1 kHz. Independent tone tests and 64-point
frequency sweeps cover representative rates from 4 kHz to 1.536 MHz, up to
`min(20 kHz, 0.44 * sample rate)`. Selected C pulses and bursts are compared
against an independent analogue reference. Measurement recording and captured
checks reject rates outside 4 kHz–1.536 MHz; low rates necessarily omit signal
content above Nyquist. Near-Nyquist behavior, hardware, acoustic calibration and
complete IEC instrument-class performance are not qualified. Peak timestamps
refer to the filtered samples; filter latency is not corrected.

There is no released storage format yet: a workspace database with a different
schema is recreated empty on start, and time-series archives with a different
schema are not read.

Spectrum, transfer magnitude/phase, impulse/step, coherence/delay, spectrogram,
stored traces, source combinations, windowing, filters/equalizers and the
generator remain analysis tools. Derived traces are not physical recording
inputs. Source UUID/configuration guards must survive deletion/replacement,
project load and calibration; do not rebind frozen evidence by display name.
Analysis averaging resets and FFT mode changes preserve live level/Leq history
and raw capture; only the relevant analysis state is reset. Actual input
reconfiguration or discontinuity still resets/invalidates level history.
Reference-channel offset changes leave the live level meters untouched. A
calibration gain change rescales the linear weighting/filter state and the
meter energies exactly as if the new gain had applied to the whole history; it
starts a new Leq interval and ends source captures.

The shared WAV helper supports bounded streaming mono Float32, explicit
write/commit error handling and full header/sample-digest verification.
Event clips use this helper through the existing archive consumer.
Impulse import's shift of time zero to the largest sample is intentional and
must not be reused for timestamped clip review. The existing generator/output
API is shared infrastructure, not permission to hijack generator settings.

### Event-audio backend contract

- Clips are opt-in local additions to active **measurement recording**, not
  continuous ambient recordings or pre/post calibrator/location-check capture.
  Freeze event rules/settings with the existing preparation/recording snapshot.
- First trigger families: current sampled/parabolic C-Peak, the existing
  sliding A/C-Leq windows, and completed clock-aligned 30-minute A/C Leq.
  Preserve weighting, source channel, correction reference and comparison
  operator. `less-than` crosses at `>= limit`; `less-or-equal` at `> limit`.
  Peak and sliding rules re-arm only after a valid non-exceeding value; invalid
  input cannot clear an event or satisfy a numerical threshold. Each completed
  clock window is a separate instantaneous decision. Unsupported metrics are
  rejected, not silently remapped. Additional profiles extend the same catalog.
- Extend the sole SourceArchiveConsumer/BlockEnergyWriter drain. A bounded
  mono raw Float32 ring retains **10 seconds** before the trigger; write at the
  native recording sample rate, with **10 seconds** after the last active
  trigger and a **60-second** maximum per clip. Overlapping rules on the same
  point share a clip with all trigger references; different points remain
  separately identifiable. A still-active event extends the clip and produces
  linked contiguous successors at the duration limit, without copied overlap.
  Startup can provide less pre-roll; report actual coverage.
- Peak decisions are timestamped at the end of the evaluated block, with
  `resolutionFrames` and the interpolation look-ahead declared; Leq crossings
  use declared block/window resolution and exact frame bounds. Extend current/per-block outputs,
  never derive crossings from cumulative maxima or five-second display buckets.
  Sliding triggers require full valid window coverage and are evaluated at
  every closed interval, like fixed triggers. Short clips around long-Leq triggers are
  context at the decision time, not necessarily the entire cause.
- Preserve sample/device/monotonic time and mapped UTC provenance. Gaps,
  clipping, invalid samples, clock discontinuities, missing pre-roll and stop
  before post-roll completion remain explicit. Do not synthesize silence over
  missing data or claim a clipped reading is a valid measured peak.
- Bound allocations and disk work outside the input callback. The default
  audio budget is **1 GiB per measurement**, configurable before start. The
  current budget counts WAV headers and sample bytes. Event metadata has a
  separate shared **64 MiB per measurement** limit and a 1 MiB per-clip cap;
  space for finalization is reserved before each clip is created. Atomic
  metadata replacement also needs temporary filesystem headroom.
  Live review polling never rescans committed evidence on the UI thread: the
  clipping list is read through an incremental, checksum-verified cursor on a
  pool thread, so a growing recording cannot stall the application.
  Keep clips until explicit local deletion; never delete earlier evidence to
  make space. Reserve/check space including metadata and finalize explicitly
  on budget/disk/write failure. Audio failure must be visible separately from
  valid level evidence, not silently reported as successful audio recording.
- Link each event/clip to measurement, point/source/channel, profile/rule snapshot,
  pressure/correction context, trigger value/window, frame/time bounds, quality,
  coverage and digest. Extend existing versioned schemas, manifests, frozen
  snapshots and recovery. Publish only finalized verified clips; interrupted
  partial files remain explicitly partial/recoverable. Recordings without
  audio are not empty successful clips. Reject unsupported schemas and requests
  explicitly without changing existing files.
- Extend identity-checked local deletion/staging/rollback to clip files and
  metadata. Existing standard PDF/JSON export stays audio-free. An optional
  **local** evidence export can include selected, reverified clips with hashes
  and event references through the existing export pipeline. Remote snapshots
  may contain event metadata, but there is no Remote clip download or playback API.
- Local playback is allowed during measurement **only through an explicitly
  selected, operator-confirmed headphone output**. Output names cannot prove
  physical isolation: never auto-select PA/default output or claim automatic
  feedback prevention. Use separate playback volume and explicit output
  ownership, refuse conflicting output/check operations, and stop playback
  before guided sound checks. Never change measurement gain or generator
  settings. The current backend permits CoreAudio and WASAPI output; other
  output backends are blocked, and WASAPI refuses a mismatched opened sample
  rate rather than resampling. Physical output isolation is the operator's
  responsibility, confirmed explicitly before playback.
- Optional categories plus free text are timestamped, human-authored operator
  assessments, separate from measurements and audio. No automatic attribution
  or claim that applause, a shout or the PA has been proven responsible.

## Analysis views and traces

Each analysis chart's **⋯** menu adds a chart to its right or below, or removes
the chart. Drag its handle to another chart: drop in the center to swap them,
or at an edge to move it into a new split. Splitters resize neighboring charts;
where a horizontal and a vertical splitter cross, the crossing resizes both
directions at once (the cursor changes there, nothing is drawn). The canvas
scrolls if the layout needs more space. By default Ctrl+1/2/3 (⌘ on macOS)
select a quick one-, two- or three-chart layout, and Ctrl+4 redistributes split
sizes.

On first start Analysis opens the **Standard** layout: Spectrum above a
Spectrogram, a Numeric panel (RMS A Slow, Peak C Fast with 135 dB threshold,
LAeq Raster 30 min) beside them and a Timeline below. The window opens at 80 %
of the available screen, at most 1600×1000, until its size has been saved.

The Analysis sidebar opens wide enough to keep the generator switch and level
on one row; when narrowed toward its 200 px minimum, the level moves below the
switch.

The sidebar view selector and **⋯** menu save, update, rename and delete
analysis view presets. A preset contains only the layout, chart settings and
trace selections, including numeric meter configuration. It does not change
sources, audio routing, calibration or Measurements. Changes to a selected
preset are not written back until **Update Selected View** is chosen. If a
referenced trace is unavailable, applying the preset leaves the current view
unchanged and reports the missing reference. The current view and source
autosave are restored after a normal close and restart, including changes made
after selecting a preset; those changes do not overwrite the preset.

In live measurement properties, clicking the delay-finder value (or using
**Apply estimated delay**) applies it to the source's signal processing.
The delay field stays synchronized when switching sources; the small reset
button immediately to its right sets the source delay to zero.
Chart trace selectors and generator channel selectors also follow changes
made elsewhere, including while their menus are open.

Use **Select** and the trace **⋯** menu for group-local selection, favorites,
protection, storing and averaging. Favorites and protection are saved with the
project or its autosave, not in the source's measurement snapshot; remote
trace flags cannot be saved locally. Protected traces, or groups containing
them, cannot be deleted from the trace list. Bulk deletion also refuses live
and remote measurements. Opening or creating a different project still
replaces the current source list; save the project separately when needed.
Stored results are added to their source group.

Double-click a local group to open it. Its colored header identifies the current
group; click the header to edit its name and color, or double-click it to
return to the parent list. Press and hold a trace, then drag it onto a local
group to move it inside, or onto the open group's header to move it to the
parent. Holding a dragged trace for 1.5 s over a group opens that group, and
over the header returns to the parent list, so traces can be dropped at any
depth. Remote traces cannot be moved locally, and nothing can be moved into an
equalizer or remote group. The **⋯** menu's **New group** adds an empty group; in
selection mode it becomes **Create group from selection** and moves the
selected traces into a new group at the position of the first one. Dropping a trace or group on an Analysis chart shows it there
(groups contribute all their traces; a spectrogram uses only the first), and
dropping a trace on a non-time Numeric meter tile makes it that tile's source.

**Average selected…** creates a live Union source without changing its inputs.
Vector averaging is coherent; the other options use linear magnitude, dB
(geometric magnitude), or power (RMS magnitude), with circular phase averaging.
All inputs must have matching sample rates and frequency axes; vector averaging
also requires matching impulse time axes. If live inputs later become
incompatible, the average is disabled and an error is shown. Non-vector
averages do not provide an impulse response. Peak and crest information cannot
be reconstructed from the input traces' separate histories and remains
unavailable for these averages.

The chart's "..." menu can show a piano keyboard above or below a frequency plot.
The keyboard follows the logarithmic frequency axis. Every key, white and black,
covers exactly its own semitone band, so all white keys are the same width, each
key is centred on its note frequency, and a key highlight covers exactly the bins
that feed its level. The cursor shows the nearest note and its cent offset.

The **Piano layout** option changes only how the keys are drawn, not where they
are: the black keys become shorter and the white keys extend to the middle of the
neighbouring black key, so the keyboard reads like an acoustic one. The black
keys are drawn on top, so a highlighted white key shows through only below them.
It is on by default. With the option off, every key is a full-height band and the
gap between two white keys is where the black key of the semitone between them
sits. A4 is adjustable per chart (440 Hz by default), and these settings are
included in view presets.

The **Temperament** option places the keys by tuning system instead of equal
temperament: Equal (12-TET), Just, Pythagorean, Meantone (1/4 comma),
Werckmeister III, Kirnberger III and Young. A4 always stays on the reference
pitch, so the other notes move by up to about 34 cents and the keys become
visibly uneven. The cent readout then means the deviation from the tempered
note, so a pure major third reads 0 c. Equal temperament is the default and
keeps the previous note, cent and band values unchanged.
In Spectrum, colored strips show every visible active trace: RMS is the sum
of available FFT-bin mean-square values in each semitone band, and the peak
marker is the largest stored bin peak in that band. Both use the Spectrum's
display scale and range. Hover a key for individual values and availability.
These are spectral indicators, not detected fundamentals, chords, calibrated
band RMS or time-domain true peaks. The sum is not corrected for window
equivalent noise bandwidth; LTW bins can overlap. Windowing, FFT resolution and
partial frequency coverage affect the result. Bands without bins or usable
source values are marked unavailable rather than treated as silence.

## Calibration in Analysis

The Input properties distinguish three independent settings:

- **Microphone response file** corrects the frequency-domain microphone response
  (spectrum/transfer function). It does not establish absolute SPL calibration.
- **SPL calibration** uses one gain for the input, including absolute
  level readings and transfer magnitude. Edit that gain directly, or use **94 dB**
  and **114 dB** with a fitted, running calibrator to calculate and set it from
  the unweighted raw-input Slow level, before analysis filters and independently
  of the response file.
  Wait for the input to settle (at least 1 s with moving average, 5 s with
  exponential response). Missing/stale input, non-finite levels and peaks at or
  above −1 dBFS are rejected. This shortcut does not check stability or document
  a recording's calibration evidence.
- **Reference channel offset** changes only the reference input and therefore
  the transfer ratio. It is neither microphone SPL calibration nor location
  correction.

**Guided…** opens the same calibrator assistant used by Measurements, directly
for the selected local analysis source; no job, point or measurement preparation
is created. It uses the existing worker acquisition, unweighted field-check
accumulator and archive inspection. Choose the actual calibrator reference
(94 dB, 114 dB or another level/frequency), measure, inspect level and stability,
then explicitly apply the correction. Applying the shared source gain starts a
fresh verification capture. The nominal frequency is declared, not measured.
Moving-average Analysis sources do not need to switch to exponential response
for this unweighted calibration.

Active or unconfirmed recordings and generator automation block gain changes.
Recording snapshots are not rewritten. Preparations that have not started
recording follow their source; each update is journaled. Post-checks,
preparation selection and measured location corrections belong in
**Measurements**, not in the Analysis source properties.

## Generator automation

For sine signals, **Octave Down** and **Octave Up** halve or double the
selected generator's actual frequency, locally or remotely. The frequency
field remains synchronized with later generator changes.

The generator properties automate the usual system-tuning routines with the
local pink-noise generator and the selected local input, so test noise
plays only as long as needed. The **Auto Shot** controls are grouped at the
bottom of the local generator properties. Every run starts muted, measures the background
noise, then ramps the noise up from 30 dB below the test level at 15 dB/s.
The persistent generator switch and its shortcut (default **Ctrl+G**) act as Stop while automation is
busy; both remain available if the properties panel is scrolled or changed.
Live readings, the next instruction and results appear in the shared modal
assistant sheet, with Stop and step actions outside its scrolling body.
Closing the assistant (including Escape) stops automation and mutes the noise.
**Stop noise** mutes immediately. Speakers and microphones are switched by the
operator when prompted; the app never changes processor settings.

- **Level check** (first, once per session): shows microphone and reference
  RMS/peak in dBFS, background noise and signal-to-noise ratio while you set
  the test level. It requires at least 10 dB SNR and a reference above −60 dBFS;
  microphone and reference need not match in dBFS, and a low absolute input
  level is not an error while SNR is sufficient. Digital gain after the
  converter scales signal and noise alike and cannot improve SNR. Inputs above
  −12 dBFS get a headroom warning. The
  level can be lowered (immediately) or raised (ramped); use **Recheck
  background noise** after changing the input gain; the test signal is then
  measured again at that gain. Clipping uses the raw input peak before analysis
  filtering (peak ≥ −1 dBFS), mutes and lowers the level by 6 dB. The accepted
  level is kept for this session only. dBFS is a digital reference, not a
  measurement of acoustic SPL or safe exposure.
- **Transfer capture**: waits until the average contains fresh noise data only,
  then stores the transfer function.
- **Find delay**: three stable delay-finder readings (±2 samples), then apply
  and verify (two readings within ±2 samples) or keep the current delay. The
  delay finder is reliable up to about 455 ms at 48 kHz and 228 ms at 96 kHz.
- **Top/sub alignment**: finds and applies the delay with the top alone,
  captures top and sub separately, suggests a relative delay (±10 ms) and
  polarity with the best modeled vector sum in the crossover band (default
  60–150 Hz), and creates the appropriately delayed "Top (suggested)" or
  "Sub (suggested)" plus a predicted vector sum. The 0 dB reference is the
  ideal in-phase sum at the measured magnitudes. Optionally measure the real
  sum after applying the suggestion. Check the phase traces: in a narrow band,
  delays one period apart can sum similarly.
- **Delay speaker**: measures the arrival of the main system and of the delay
  speaker at the same position and reports the delay change for the delay
  speaker.
- **Spatial average**: captures 2–12 positions (default 5) and creates their
  power average.
- **EQ proposal**: proposes bounded peaking filters against the visible target
  trace, or flat, as an Equalizer source: at most 8 filters in the selected
  range (default 40 Hz–16 kHz), boosts up to 3 dB (Q ≤ 2), cuts up to 12 dB
  (Q ≤ 8), tolerance ±1 dB or half the target width. Shape deviations are
  evaluated on 1/6-octave-smoothed coherent bands after excluding broadband
  level offset. Incoherent bands (coherence below 0.8), narrow dips and the
  broadband level are not equalized.
  A selected stored trace is analysed directly without playing noise.
  No eligible filter is distinguished from a response within tolerance.

With **Recommended settings** the input uses FFT 16 for top/sub and LTW
otherwise, Hann window and FIFO 8 during the run; the previous settings are
restored afterwards (an applied delay stays). The input settings are
locked while the automation runs. Changes to the measurement, generator level,
type, enable state or routing, missing data, invalid levels, clipping, a lost
reference or SNR below 10 dB stop the run and mute the generator. Completed
captures remain in the source list. Remote generators are excluded.

The ramp, input window, SNR, crossover band, positions, coherence and EQ
limits are this application's defaults, not values from a standard.

## Measurement profiles

The selectable profiles are defined in
[`src/assessment/profiles/catalog.json`](../src/assessment/profiles/catalog.json)
and embedded in the application, not read from the build directory or external
XML files. The catalog currently offers:

- Germany: DIN 15905-5:2022-07 audience monitoring, 99 dB(A) in clock-aligned
  half-hour blocks and a 135 dB(C) peak reference.
- Austria, **Vienna only**: Wiener Veranstaltungsgesetz section 23,
  100 dB(A) / 118 dB(C) equivalent levels in half-hour intervals. This profile
  uses clock-aligned blocks; the law itself specifies half-hour intervals.
- International and European audience limits, each verified in its primary text
  (values, positions and sources in [Norms and regulations](NORMS.md)): WHO
  Safe Listening (15-minute LAeq, LCpeak; children), Switzerland V-NISSG
  (LAeq,1h and LAFmax; under 16), France R.1336-1 (15-minute LAeq and LCeq;
  children up to six), Flanders VLAREM II (LAeq,60min; non-classified events),
  the Netherlands convenant (15-minute LAeq; quoted from a government report),
  UK HSE guidance (whole-event LAeq and LCpeak), Italy DPCM 215/1999 (LAeq over the
  operating time and LASmax; fixed venues) and Sweden FoHMFS 2014:15 (two
  tables). Binding law, voluntary agreements and guidance are named in each
  profile's legal status. Audience rules may use the rolling A/C windows, the
  whole-recording LAeq, LAFmax and LASmax, in addition to the clock windows and
  LCpeak. The profile selector lists audience profiles first and occupational
  profiles second, each group by country.
- Custom: editable operator-defined thresholds, or recording without thresholds.
- Occupational references: NIOSH REL, OSHA PEL / HCA, EU 2003/10/EC, Brazil
  NR-15 Anexo 1 (85 dB(A) / 8 h / 5 dB, with the 115 dB(A) ceiling), Chile
  DS 594/1999 and Argentina Res. 295/2003 (both 85 dB(A) / 8 h / 3 dB, periods
  from 80 dB(A), plus their peak ceiling; they read the NIOSH dose).
  NIOSH/OSHA dose is integrated from calibrated A-weighted SLOW at every sample
  in the existing capture pipeline, not estimated from overall Leq. Live tiles
  and reports show the same persisted dose percentages. OSHA also fails the PEL
  when LAS max exceeds 115 dB(A), where Table G-16 ends. EU uses LEX,8h and
  C-peak, not an invented EU dose. These are microphone-position contributions
  over the recorded period, not proof of personal full-shift exposure. EU
  action values are compared to unattenuated levels; its exposure limit values
  are not assessed without hearing-protector attenuation data.

Each built-in includes its source, scope, operator instructions and limits.
[Norms and regulations](NORMS.md) lists the values and primary sources of every
norm, including norms researched but not yet in the catalog.
[IEC conformance tests](IEC_CONFORMANCE.md) describes the software checks of the weighting,
time response, Leq and dose chain against IEC 61672-1 and independent references.
It is a usable numerical monitoring procedure, not equipment certification or
automatic confirmation that all event duties have been fulfilled. The C peak
is the existing interpolated estimate. Unsuitable or missing input is not a
successful assessment. A partial start/end block never yields a "below limit"
result or coverage of unrecorded time, but energy already observed in a
30-minute window, spread over the whole window, is a certain lower bound of its
level (shown as "≥ level"): if that bound exceeds the limit, the window is over
the limit before it completes. A running window is otherwise provisional: only
a completed window establishes "below limit", so until then it stays not
assessable unless it is at risk. Its traffic light matches the Leq Raster forecast: yellow when the remaining
budget (the average level the rest of the window may still reach) is below the
last minute's LAeq/LCeq, or when the warning threshold is reached. The strip
and report show the observed minutes, the certain lower bound and the remaining
budget. The Leq Raster tile and the archive share this lower-bound computation.
The profile-level data distinguishes the latest valid complete half-hour from
the historical maximum, so a new window is not confused with an earlier peak.
Rules may also use these clock windows, rolling A or C Leq windows and LCpeak.
The available rolling windows (1, 5, 10, 15, 30, 60 and 120 minutes) come from
the same Leq catalog used by capture and validation; every rule has its own
window and a profile may combine several. A rolling rule assesses the maximum
of the full valid windows over the recording, labelled "Max LAeq,T (sliding)" or
"Max LCeq,T (sliding)"; the profile strip shows its current value. A window that
the whole intervals cover exactly is assessed as "full window", otherwise as
"enclosing window". Report rule tables label the compared value "Assessed value".
The most recent valid, complete 30-minute A/C windows retain their UTC and
sample-frame boundaries separately from each metric's historical maximum.
Live meters, capture and the archive share one clock-window implementation.
A clock window is complete when it is observed from its boundary to its end
without gaps or invalid samples. Device clocks run slightly off their nominal
rate, so the sample count may differ from the nominal count by up to 0.1 %;
the end is judged by the UTC end of the last interval, not by an exact count.
A window that is cut at the start or end of a recording still counts: the Raster
maximum shows the highest level over the observed time of a partial window when it
is higher than every complete window, labelled as partial; it never establishes
"below limit". The report lists a partial window with its observed level.
In History the Raster tile offers only 30 minutes, the clock window the archive keeps.
Importing a stopped recording reads its whole archive; that runs off the UI thread and
the views show "Verifying the recording archive…" meanwhile.
The recording states how fast its input clock runs against the system clock
(ppm, effective sample rate, from the longest run with sound timing, at least
5 minutes). The Summary tab shows it in orange above 200 ppm; the report includes
it with the recording data.
A gap or clock discontinuity inside a window yields no value for that window;
invalid samples keep the value but mark the window invalid.

**Profile & limits...** updates the job for future preparations. Existing
measurements retain their original profile and point snapshots. Custom thresholds
and their inclusive/exclusive comparisons can be edited in that dialog.
Additional rules use the shared catalog of available recording metrics; saved
unavailable rules remain identifiable rather than being silently dropped.
Built-in profiles are versioned definitions; unsupported development
revisions are rejected rather than silently reinterpreted.

**Profile library** manages reusable named custom templates. A template's version
is separate from the profile revision. Editing or deleting a
template never rewrites job or measurement snapshots; explicitly applying a
template updates only the job's future preparations. Built-in profiles remain
read-only. Recording without thresholds is supported by leaving all limits and
their rationale empty. Libraries belong to the measurement host's Workspace.

Jobs, measurement points and preparations are created in place, without modal
creation dialogs. A point has one name; equipment identification is reused from
existing points on the same source when available. A point can be edited or
deleted while its job is a draft; a point that a prepared measurement already
references cannot be deleted until that preparation is cancelled.

A point stores the id of the analysis source that captures it. That id is only a
convenience pointer, not measurement evidence: deleting the analysis source and
creating it again leaves the point usable. When the stored id no longer resolves,
preparing the measurement rebinds the point to a source with the same documented
device name and refreshes its snapshot. If no source matches, preparation stops
with a message asking for a source instead of failing silently. Recorded
measurements keep their own frozen snapshot and are never affected.

**Determine location correction** guides two 20-second measurements:
monitoring location, then target location, with unchanged broadband pink noise
and PA/input gains. Noise must be started explicitly; the existing generator can
be controlled in place. Its settings/revision are checked between captures.
For external PA noise, unchanged settings are an operator confirmation, not an
automatically verified signal match. Incomplete, clipped or unstable captures
are rejected. Return the microphone to its monitoring location before applying.

Each capture is reduced to a Welch-averaged (Hann, 50 % overlap) third-octave
spectrum from 20 Hz to 20 kHz. Band edges follow the base-ten bands of
IEC 61260-1; a band whose upper edge lies above the Nyquist frequency (for
example 20 kHz at 44.1 kHz) is not reported instead of reading too low. The transfer is the band difference `target - monitoring`, and the
correction of a weighting curve is that transfer weighted by the monitoring
spectrum and the curve:

$$K_W = 10\log_{10}\frac{\sum_b P_{\text{mon},b}\,10^{H_b/10}\,|W_b|^2}{\sum_b P_{\text{mon},b}\,|W_b|^2}$$

`|W_b|` is the analytic weighting response at the exact base-ten midband
frequency, the same curve the meters use; the level of $|W_b|^2$ in dB equals
the curve's dB response, so the weighting enters the sums once. A flat transfer therefore yields the same correction for every
curve, and a low-frequency-only difference is weighted differently by A, C and
Z. The measurement is exact for the calibration signal and an approximation for
a later signal with a different spectrum; pink noise excites every band, which
keeps the approximation small. The two positions are captured one after the
other, so the transfer is only as good as the stationarity of the noise between
the captures; use the same stationary noise at an unchanged level.

Every captured band is checked for drift: the Welch band powers are grouped into
10 to 32 equal time segments and counted for reverse arrangements (Bendat &
Piersol, Section 10.3, Table A.6; normal approximation, which reproduces the 5 %
region 64 < A <= 125 at 20 segments). All bands within 30 dB of the loudest one
are tested, with a Bonferroni correction so that steady noise is rejected in at
most 5 % of captures. A drifting or too short capture is rejected and has to be
repeated. The archive keeps, per band, the independent estimates behind the
level (random error 4.34 / sqrt(n) dB), the segment count and the reverse
arrangements as evidence. Before applying, the guided dialog shows the correction each of A, C and Z
receives from the measured transfer, the largest random error of a band
transfer and the number of bands. The 1 s windows of the A/C level spread check
(limit 1.5 dB) remain as a separate precision check. The segments of one-frame
length overlap by half a frame, which makes neighbouring segments slightly
correlated; the test is therefore marginally conservative.

The correction is a separate shared Input source setting, not the
reference-channel **Offset** used for transfer functions. It affects every
weighted SPL meter, the A-weighted exposure levels LAE and LEX,8h, level plots
and profile comparisons exactly once, for A, B, C and Z alike, but not dBFS,
transfer plots or archived raw microphone samples. **Use measured location
correction** enables/disables the measured correction without entering offsets
manually. Each recording freezes its settings; earlier measurements stay
unchanged. Applying or toggling correction creates a fresh preparation and
requires its own calibration checks.

Live and imported profile comparisons use the existing shared recording/archive
pipeline, including the same local-clock half-hour energy calculations. Missing
pre/post function checks remain explicitly missing in the protocol.

On CoreAudio, native sample host timestamps are correlated with system UTC once
per input stream. Archives label this as `host-clock-mapped-system-utc`, not an
independently verified clock. Missing host timestamps or detected wall-clock
discontinuities invalidate clock-based evidence; restarting the stream establishes
a new correlation. Current archives record this provenance; unsupported older
development schemas are rejected without modifying their files.

### Guided calibrator checks

Use **Guided calibration / pre-check** before recording and **Guided post-check**
after archive review. The same inline assistant is available from Analysis
input settings. Stop PA noise, fit and switch on the documented calibrator,
select its known reference (94/114 dB or another specified reference) and start
the timed capture. Reference level/frequency cannot be inferred from amplitude;
an applied calibration retains the selected reference for subsequent checks.
The existing pipeline measures level and stability and stops automatically.
If a guided check is stopped before its selected duration, the guided workflow
requires a repeat instead of saving it or adjusting the source gain.
A clipped input is shown as a lower bound (≥ level) with a warning; clipped
captures must be repeated with less input gain and never adjust the gain.
Before applying, the result shows the input clip level after calibration and its
headroom above the calibrator. In Measurement the measurement profile's
measurement-range check is shown there as well; this derived range is not stored
with the observation.
Operator/equipment identification is taken from the preparation and capture time
from the worker, not re-entered in a dialog. Worker time is not independent clock
verification, and the nominal calibrator frequency is not a measured frequency.

### App-wide calibration

A calibration belongs to the Input source and applies everywhere in the
app, regardless of where it was made. It stays valid while the calibration
chain is unchanged: device, channel, sample rate, system input volume, source
gain and microphone correction file. Any calibrator alignment (94 dB/114 dB or
**Guided…**) records the chain. When the chain differs, Analysis shows the
changes in orange below **SPL calibration**, e.g. `Gain 0.00 → 6.04 dB`.

In Measurements, only a guided calibration capture that was complete, unclipped,
stable (range at most 0.5 dB) and within 0.1 dB of the calibrator counts as
pre-check. While its chain matches the current one, the point shows it as
calibrated; otherwise the point, **Set Up Recording…** and the dashboard show
**Not calibrated** in red with **Calibrate…**. Locally, **Calibrate…** opens the
source calibration, so the result also applies in Analysis; remote controllers
record a pre-check for the point. When recording is requested, the source
calibration is stored as the point's pre-check with its original capture time;
the report names it as a source calibration made before the preparation.
Recording without a pre-check remains possible.

A recording's pressure factor (Pa/FS) is never entered separately: it is frozen
from the prepared source gain, or from the captured calibration after an
acoustic gain adjustment. **Set factor manually** in **Set Up Recording…**
converts a known sensitivity into the source gain, exactly like the gain spinner
in Analysis; pre-checks made with the old gain become outdated.
A saved pre-check can propose an adjustment of the existing Input source
gain through **Apply calibration and measure again**. Stable captures (range at
most 0.5 dB) are required. This applies source gain and starts a repeated check on
a fresh preparation; prior observations are retained. Set location correction
before the final pre-check, since applying it creates a new preparation.
Sources with active or unconfirmed captures cannot be calibrated or moved for
comparison; unrelated stages can continue recording. A post-check is a guided
calibration after the recording; the measurement report states whether one was
made. Post-checks do not change gain. Captured observations are not automatically accepted as a
calibration pass or an equipment certification.

### System input volume

Where the audio backend exposes it, the system input volume of the device and
channel is shown below **SPL calibration** in the
Analysis source settings. A calibration with the calibrator (94 dB/114 dB or
**Guided…**) stores the volume read at that moment with the source; the SPL
calibration is only valid for that volume. Typing a gain is not a calibration
and keeps the stored volume. A later difference is shown in the source settings
and in the calibration result. A different volume invalidates the calibration
(see [App-wide calibration](#app-wide-calibration)).

The worker reads the volume when a capture starts, about once per second while it
runs and when it stops. Calibrator checks, post-checks and location captures
are rejected if the volume changed during the capture; they are short and are
repeated. Recordings are never stopped or rejected because of a volume change.
The report shows, directly below the point's results, the volume at the start,
each change with UTC time (up to 100, further changes counted) and a difference
from the calibration. Recorded levels are not corrected. Inputs without a
readable volume are unaffected.

Readable volumes: CoreAudio (channel or master volume in dB), WASAPI (endpoint
channel or master volume in dB) and ALSA hardware devices (`hw:`/`plughw:` with
exactly one capture volume control). Not available: ALSA devices of a sound
server (`default`, PulseAudio, PipeWire), whose volume lives in the server; iOS,
which reports only an unscaled 0–1 gain; Android; ASIO, which has no standard
volume interface.

## PDF measurement protocols

The PDF starts with event, operator, profile, recording times, per-point
results/limits and missing checks. The first available point's level chart is
included in this overview. Subsequent pages document equipment, independent
A/C audience corrections, pre/post calibrator readings and comparable
post-minus-pre deviation (without automatic drift acceptance), input quality,
and readable time-history tables. German and English use localized numbers.

Charts and tables are derived from the existing finalized energy archives:
energy-weighted Leq and maximum interpolated C peak, grouped into at least
10-second overview bins (at most about 720 bins per point). Whole archived
intervals are retained rather than inventing sample-level precision.
These overview bins are not normative profile windows. The current schema stores
peaks by the sample at which they are determined: interpolation uses one
subsequent sample, so the estimated peak can be up to 1.5 samples before its
decision sample and may belong to the preceding interval.
Older development archive schemas are rejected explicitly and left unchanged.
Invalid bins and gaps are not connected in charts. Audience-profile
charts apply the declared A/C corrections once; raw microphone results remain
explicitly separate.

Export re-verifies the archive digest chain against the frozen recording before
including a timeline in the JSON snapshot. A damaged or changed available archive
fails export explicitly. If the original archive is no longer available, the
PDF explicitly omits the detailed history while retaining the frozen results;
it never fabricates a plot from aggregate values.

Complete source configuration, numerical evidence, check history and event
payloads remain in `snapshot.json`, not as raw JSON pages in the PDF.
`manifest.json` binds the PDF and snapshot bytes with SHA-256. The standard
bundle excludes original audio and archives. The optional local event-audio
export includes only explicitly selected, reverified clips; hashes are not
digital signatures.

## Live sound-level metering

The main window switches between **Analysis** and **Measurements** without
stopping or resetting acquisition. Measurements provides a job overview and
**Summary / Live / Events / History** for the selected measurement (the Summary tab
is the preparation view: status, a Recording list with times, input, data quality, 30-minute window coverage and input clock, then checks, points and report export); on wide
windows these tabs sit centred in the title row between the measurement name and
its actions menu, on narrow windows below it. The existing
analysis charts, source sidebar and properties layout are retained. Both areas
share the same semantic palette and restrained controls. The chevron tab at the
top edge of either properties bar collapses it to a thin strip and gives the
height to the charts; clicking the strip restores the previous height with the
opened panel unchanged. Each area collapses independently; Analysis remembers
the state across restarts. Selecting a chart or trace while collapsed does not
expand the bar. The Analysis and Measurements sidebars have the same chevron tab
on their inner edge; collapsed, the thin strip restores the previous width.
Both remember their state across restarts.
Ordinary product labels use OpenForkMeasure; About retains upstream attribution
and the compatible `.ofm` format remains supported.

A fresh workspace creates a persistent, renameable **General** job with a
neutral profile and no assumed limits, measurement points or equipment. A job
collects the profile and points used for future preparations. Select a job
to see its measurements, or create further jobs as needed. Removing or
archiving jobs does not recreate the default.

Live and History use the same split, drag/resize and preset layout editor as
Analysis, with independent profile-scoped layouts. The layout selector sits in
the header next to job and profile. Like Analysis, the current arrangement is
saved automatically when leaving the view; until something is changed, each
profile starts with one **Standard** factory layout for Live and one for
History, and **View → Reset Layout** returns to it. The Live layout shows the
profile's recorded maxima (for example the highest 30-minute window and the
peak) and the current level and peak in a 2×2 grid; beside it one large tile
shows the profile's leading rule (its running window with forecast, the total
Leq, or LEX,8h for occupational profiles) at the height of the grid, and the
timeline is below. The History layout is one row of the profile's recorded
values, the window rules once more at the cursor next to their recorded
maximum, padded to at least three tiles with level meters that depend on the
kind of the profile (audience, occupational or custom), and the timeline
below. DIN 15905-5 additionally shows the sliding two-hour LAeq, the longer averaging
time the guideline allows. It is a display value, not a
rule. The profile of the measurement is shown in the page header next to its
name. Chart properties open in a bottom bar as in Analysis. Their chart
selector offers Timeline and Numeric everywhere. Local Live views also offer
Spectrum and Spectrogram; these draw the observed or recorded input
itself, the same source as in Analysis, and are display only. History and
remote views stay level-only because archives and worker snapshots carry level
intervals, not spectra. In Live the time-range selector keeps its choice while
the recording grows.
Numeric tiles are the same level meters as in Analysis; there is no separate
catalog tile. The type selector lists the profile's rule values first (`● `),
then a divider and all level meters (RMS, Peak, Crest, Leq, Leq Raster, LE,
LEX,8h, THD+N). Live, the meters run on the observed or recorded source; in
History they read the frozen archive values. Every tile stays freely
configurable, for example a 5-minute raster as a preview next to the profile's
30-minute raster. A tile whose configuration equals a rule value is marked `● `
and uses the rule's limit; its own threshold returns when it is changed. The
profile button in the properties shows the profile's name and switches a tile
to the nearest rule value. Changing a tile never changes the recording or its
assessment. A compact strip next to the title lists the profile's rule values
with their current state; it remains the authoritative display.
The rolling Leq window is part of the profile rule, not a recording option; the
archive holds every supported window.
Numerics read recording and assessment summaries, never recalculating profile
windows from display buckets. Assessment correction provenance prevents applying
the measurement-location correction twice.
Recorded values and live timelines use committed blocks from the existing
recording pipeline, not another input or independently calibrated live engine.
Status and targeted Stop remain outside the scrolling content. Missing values
are `--`; stale or disconnected data is not presented as live.

**Observe without recording** reads an existing active input's exponential
Fast/Slow and sample-energy Leq. Its bounded A/C display history is retained in
memory only, with no recording request, archive or additional input. It is not
substituted for archived evidence or a validated recording peak detector.
It is opened from **Live Observation** in the sidebar below Setup (or the
overview in compact windows) and shows no measurement tabs.
The Live view shows the selected input source directly, without a start
or stop button. The source selector preselects the first Input source, so
stored or calculated traces at the start of the list do not block observation.
An explicit source choice is not overridden when the source list changes.
The view is useful as soon as it opens; choosing another source switches the
view immediately. The status line shows whether the source is delivering current
input. Leaving the Live view stops the display and leaves the underlying
Analysis source and all recordings running.
Deactivation or an input error clears the source's published live timeline
before state-change notifications; retained snapshots remain immutable.

The recording **Live** tab offers the same meters. Levels, their time weighting
and all profile values come from the recording itself. Peaks and the rolling
Leq/Leq Raster meters read the recorded local Input source, which receives
the same input samples; if that source is inactive, these meters are marked
*source inactive* instead of being substituted. While a source records, its
device, channel, input filter, level response, gain, microphone response and
location correction are locked, so displayed meters cannot diverge from the
recorded chain.

**Live display profile** selects temporary display references from the profile
library, independently in each view. The measurement's profile remains the
default for recorded measurements; Live Observation, which has no measurement, uses the
job's profile as its default reference, so its profile values appear next to
the status line. Switching display references never edits a job,
recording request or archived assessment. Only available current metrics are
compared; source-only LAeq is explicitly labelled as a one-minute value.
Missing peak, duration, profile-window or location-correction data is not
substituted or inferred, and display comparisons are not report assessments.

**History** shows only verified recordings: whole-recording levels, recorded
maxima and a navigable archive timeline. An incomplete half-hour is labelled
observed-only, never displayed as a completed 30-minute window. History values
and durations remain frozen and independent of the visible timeline range.
The History navigator above the timeline shows the whole recording as an
overview of its interval levels (levels below the quietest 2 % of the
intervals are clamped and levels above the loudest 2 % are compressed, so single
events do not flatten a long recording); its block is the range the timeline shows.
Drag the block to move it, drag its grips to resize it, click the track to
center it there, or use the arrow keys (+/- zoom, Home/End jump). Panning or
zooming the timeline moves the block, and the timeline's axis reset returns to
the whole recording. The overview is loaded once per recording and point and
is never reloaded while navigating. Drag the grip below the navigator to change
its height; the height is saved with the layout and its presets.
The mouse position on the navigator or on a timeline is a linked cursor: both
show it at the same time, and it disappears when the mouse leaves them.
While the cursor is on, the Numeric tiles of History replay the archive at that
time instead of showing the whole recording: RMS is the time-weighted level
(A or C, Fast or Slow) at the end of the cursor's bucket; Max (Fast/Slow, A)
and the interpolated C peak are the highest value so far; the rolling Leq is the
full window of its length ending there, its maximum the highest such window so
far; Leq since start, LE and LEX,8h are the energy average since the start; and
the 30-minute Leq Raster is the clock window the cursor lies in (its maximum the
highest window so far, complete windows first), marked as observed until the
window is complete. History offers only meters a recording can answer: no clock
or crest meter, the peak only as a recorded maximum, and level meters (RMS,
rolling Leq, the current raster window) show "—" until the cursor selects a
time. Their status line reads "At m s · …" and they lose the profile marker `● `,
because a replayed value is not the profile's assessment. Values are those of
the archive's running curves at the timeline bucket the cursor falls in, never
recalculated profile windows; the archive's timeline rows carry the
time-weighted levels and every supported rolling Leq window for A and C for
this. Other meters (other raster windows, C or Z maxima, Z weighting) keep
their whole-recording value and caption. When the
mouse leaves, every tile shows the whole recording again. Timeline properties
select the visible curves and control automatic ranges and manual axes.

The Timeline chart (Analysis and Measurements) draws selectable curves. Every
source offers the interval LAeq, LCeq and LC−LA. Recorded archives also carry
running values computed by the archive's own recovery, dose and profile steps,
so each bucket shows the value of the recording up to its end and the last one
equals the recording's assessment values: LAeq 30 min and LCeq 30 min (the
current clock block, broken at block bounds, which are drawn dotted), LCpeak,
LAS/LAF max, LEX,8h, LAE and the NIOSH/OSHA TWA (readout adds the dose). Live
Input sources (Analysis, unrecorded Measurements and remote sources)
carry the same running values from their live statistics since the start or
the last statistics reset, the values the numerics show: LAeq/LCeq 30 min,
LCpeak, LAS/LAF max, LEX,8h, LAE and the occupational doses and TWA, integrated
from the A-weighted Slow level at every sample like the recorder. The Leq
maxima of the numerics are the block values of the 30-minute curve. The picker only
offers curves a shown source delivers, and limits follow the drawn curves. By default
a timeline shows LAeq and every curve its profile assesses (LAeq and LCeq
without a profile); a changed selection is stored per profile curve set, and
"profile curves" returns to the default. Each shown curve draws its profile
limits (warning and action values dotted) in its own colour and can fill
intervals above its lowest limit (on by default, colour selectable; it follows
the theme's limit colour until changed). A shown provisional 30-minute clock
rule adds a box with the minutes left in the block and the level the rest may
reach. The legend names the interval, each available curve (clicking toggles
it), the limits and the applied correction; with several sources it lists
their colours. The crosshair readout adds the time and each source's values of
the shown curves, or "gap". Gaps and interrupted intervals are hatched.
Event markers widen on hover and show their kind and time. Reset in the
properties or a double-click returns to the measurement range (or follows the
timeline in Analysis) with automatic level scaling.
In Measurements, the dashboard controls the time viewport, so chart properties
hide the competing follow/start/end controls; weighting and level-range
properties remain available. Switching a tile back from Numeric to Timeline
immediately restores its measurement viewport, corrections and profile rules.
History does not offer source observation or
display-profile overrides. With no verified recording selected, it explains how
to reach History rather than showing another Live dashboard. Local recording
setup and verified history remain accessible while the worker is disconnected;
capture commands still require the worker.

**Open in own window** adds an independent view of the selected measurement.
Multiple views share measurement-specific snapshots, errors and freshness. Closing
a view releases only its observation subscription; it does not stop recording.
Stop addresses the explicitly selected measurement. App exit retains the existing
active/unconfirmed-recording protection. The header combines worker status and
the number of recordings in one button that opens Measurements. Guided checks
are shown as checks rather than counted as recordings; an unconfirmed state
or an outdated worker status is not displayed as idle or as a current count.

On confirmed application exit, the worker verifies that no capture is active
or has an uncommitted state, then exits once all input and control connections
are gone. Other clients can keep it running. A client that disappears without
any protocol goodbye (crash or forced quit) must never take the recording
worker down with it: the worker ignores SIGPIPE so a write to a vanished peer
surfaces as an ordinary socket error, and an active recording continues until
it is stopped locally. If the worker cannot confirm this
request, the application stays open and shows the error. After an archive-state
write fails, restore storage availability and use Stop again to retry saving.
Drag the Measurements sidebar divider to resize it, or collapse it with its
chevron tab to give the readings more room; the main-window width is
remembered. The sidebar lists the selected job's measurements, and remote
measurements are identified separately. Changing jobs filters this navigation; it
does not change existing measurements or their frozen profiles and points.
Preparation separates **Job setup** (profile, limits and measurement points)
from **This measurement** (its frozen profile, checks and recording actions).
Only the selected measurement is shown there; previous measurements stay in
Overview and the sidebar. Job setup is collapsed while reviewing a measurement
and can be disclosed explicitly for future preparations. Recording/live access
is the primary action above the compact per-point checks; equipment and detailed
check evidence are disclosed on demand.
The profile is chosen from a list in the New job and Profile & Limits dialogs,
the same style as the profile library: each entry shows its scope or, for saved
profiles, its limits.
When no measurements are listed, navigation stays grouped at the top while
input status and methods remain at the bottom.

**Events** shows local, paginated clip metadata for the selected measurement
point and the measurement's operator notes labelled by point. Event clips are
captured only if explicitly enabled in recording setup and at least one supported
profile trigger exists. The recording setup exposes the per-measurement audio
budget. Notes can be recorded independently of event audio, at a verified
committed sample-frame position. The timeline shows markers for the selected
point from the currently loaded clip and note pages, not an exhaustive event
inventory; browse further pages in Events.

Selecting a clip verifies it asynchronously before playback. The operator must
select the output and channel(s) and confirm their physical headphone routing;
device names alone cannot prove isolation. The confirmed route stays in place while
further clips of the same measurement are inspected and is cleared as soon as the
output or a channel changes. On wide windows the event list and the selected clip
sit side by side. Playback has a separate level and
can be stopped after navigating away without stopping the measurement. Notes
are explicitly human assessments, and clips provide context around a threshold
decision rather than proof of its cause. For a local completed recording,
select clips in Events and export them with the report; the ordinary export
remains audio-free. Remote clients can neither retrieve nor play clips.

**Delete** permanently removes a measurement and its level-data archives,
including associated guided-check archives in the managed worker directory.
It requires confirmation and rejects active or unconfirmed captures. Existing
archive schemas do not have to be readable for analysis: deletion verifies the
checksum-protected ownership header independently of the interval schema.
Guided-check archives are matched to their capture UUID, not the measurement UUID.
Foreign, damaged, symbolic or locked archives still block deletion. Existing
exports, external protocols and unrelated files are preserved. Raw files are
staged before the database transaction and restored if the transaction fails;
filesystem cleanup errors are reported explicitly. The job journal retains the
deletion audit; this is not a secure-erasure operation.
Managed archive directories retain a small UUID-only deletion marker so worker
recovery can distinguish intentional deletion from damaged recording manifests,
without moving or deleting exports retained in those directories.

**Delete job...** in the job actions menu offers archiving as a non-destructive
alternative. Permanent deletion removes all of that job's measurements, points
and associated recording/check archives together. It uses the same capture
guards, exact-path validation, staging and recovery markers as measurement
deletion. A failed database transaction restores every staged archive, including
those of measurements processed earlier in the batch. Exports, external
protocols and Analysis sources are retained. The job identity and its journal
remain in the database for audit, but are excluded from planning and discovery.
Deletion of jobs and measurement archives is available only locally on the host,
never through Remote control.
Archiving retains data and disables future setup changes and preparations;
pending preparations must first be cancelled. Cancelling a preparation keeps it
in the list as cancelled, together with its checks, and its measurement report
stays exportable. The cancellation reason is optional: a preparation that
never recorded needs no justification, and a reason that is entered appears in
the report.

After a confirmed stop, the archive is verified and imported automatically.
Failed verification remains visible with an explicit retry. Post-checks and
the measurement report (*Messbericht*) follow. Each export creates a new
`ofm-report-<report UUID>` folder; the export dialog requires only language and destination,
not a repeated liability acknowledgement. General limitations live under
**Measurement methods & limits**, while missing checks and input problems remain
visible where relevant.

Measurement display names can be changed independently of original preparation
names, source snapshots and frozen requests. Display-name changes are journaled;
already exported evidence is never rewritten.

Interactive history queries are bounded to at most 720 energy-weighted buckets;
the UI requests 360. They retain gap/quality flags and are bound to the verified
recording digest. A/C interval Leq is distinct from rolling and raster metrics.
Range edges may apportion energy within an archived interval and conservatively
enclose its peak, as identified in the returned metadata. Quality counters at
partial edges retain the whole source interval's counts rather than estimating
counts for the selected fraction. An interrupted or unavailable bucket is not
drawn as a valid level and is not reported as entirely invalid samples merely
because it contains a gap. Source-only observation counts invalid A-weighted
samples; it is not raw recording evidence. A silent sampled peak is `-inf`,
while a missing peak is unavailable. The PDF's existing whole-interval
overview aggregation remains unchanged.

### Shared design components

Analysis grids render behind measurement traces. Axis labels and cursor guides
remain in the foreground, including after palette changes.

[`qml/Design/Theme.qml`](../qml/Design/Theme.qml) is the central source of semantic
light/dark colors. Shared Basic-based controls consume these tokens while the
application's global Qt style remains unchanged. New themes can be added at this
palette boundary rather than copying controls or hardcoding colors across pages.
There is no additional theme selection setting yet; the existing Appearance
dark-mode preference controls both Analysis and Measurements.
Dropdown popups use the shared foreground and selection colors in both themes,
including the highlighted entry and models with named display roles.

Charts read their own tokens from the same file: `chartBackground`, `chartGrid`,
`chartCenterLine`, `chartText`, `chartCursor` and `chartAxisFontSize` are pushed
into the plot palette by `Chart.qml`, and
`pianoWhiteKey`/`pianoBlackKey`/`pianoKeyBorder`/`pianoKeyLabel`/
`pianoKeyLabelFontSize` into the piano keyboard. Axis and note labels derive
their text boxes from the configured size, so a theme change cannot clip them.
The cursor crosshair uses the accent color, and the cursor readout sits on a
`raised` plate so the values stay legible over traces.
The light palette keeps a soft off-white page (`background`) so that `raised`
reads as a layer above it and `surface`, `hover` and `border` stay visibly
separated instead of collapsing into near-white.

The Input level option changes **Fast/Slow time weighting**, not FFT
windowing or FFT averaging. **Moving average** weights all samples within the last
125 ms (Fast) or 1 s (Slow) equally. **Exponential Fast / Slow** progressively reduces
older samples' contribution, with time constants of 125 ms and 1 s. Its Leq uses
sample energy in the existing Leq integration. New measurements use exponential
Fast / Slow.

Numeric **RMS** displays the time-weighted level: select C and Fast for LCF.
**Peak** displays the weighted sample peak within the last 125 ms (Fast) or
1 s (Slow), including with exponential RMS time weighting. It is not a
since-start maximum or a validated true-peak detector.

**Max** shows the highest value since the start (Live, resettable while
observing) or of the whole recording (History), taken from every sample, not
from the displayed values: Fast/Slow maxima, sampled peak, the highest full
rolling Leq window and the highest clock-aligned Raster window (complete
windows take precedence; otherwise the observed part is a lower bound and
marked so). **Interpolated** shows the interpolated C peak estimate the
recording assesses. Leq *since start* is the energy average since the start or
the last reset; **LE** and **LEX,8h** derive from it and its duration. While
recording, these values come from the recorder, not from the GUI input.

Remote level packets carry Fast/Slow peaks separately from RMS. If a packet
omits peaks, Numeric Peak/Crest is unavailable instead of substituting RMS.
Numeric THD+N below 1% uses permille units (0.1% = 1.0 permille); invalid input is
unavailable, not a green clearance.

Live Leq is displayed from the first samples, marked provisional until the selected
integration window is covered. A rolling window's maximum shows the level so far, labelled
"highest observed", until the first full window exists. Recorded full-window metrics retain their stricter
coverage requirements.

The Numeric **Leq** option is a rolling average over the selected duration, without
a clock-aligned forecast. **Leq Raster** separately displays the energy average
within the current local-clock half-hour (`:00` to `:30`, then `:30` to `:00`),
using the same accumulated sample energy. It requires exponential Fast / Slow.
When started mid-window, its value covers only the observed portion; earlier
exposure remains explicitly unknown.

The A-weighted Raster option also shows a half-hour forecast.
It extrapolates the last minute's mean-square
energy; during the first minute it uses the available duration:

- Green: forecast below the tile's threshold (normally 99 dB), with known window history.
- Yellow: budget remains, but continuing at this level would reach/exceed the threshold.
- Red: measured energy has already reached the whole half-hour budget, even if the
  remainder were silent.
- Grey: earlier exposure or continuous input is unknown. Starting mid-window must
  not produce a green clearance for an unobserved part of that window.

The displayed limit and budget indication both use the Numeric tile's adjustable
warning threshold, including immediate updates when it changes. Measurement job
assessments continue to use their saved profile rules; Numeric tile settings do
not override those rules.

The budget uses energy, not an arithmetic average of decibels. The preview shares
the Leq's existing per-second energy accumulation. It is an operational estimate,
not an archived DIN/IEC assessment or an alarm. Where device UTC timestamps are
unavailable, the live preview uses local packet-receipt time; archive timing quality
is not upgraded by this estimate.

The Level chart and Numeric Leq use the same source live-energy result in
exponential mode. Moving-average sources retain the existing Fast-level
snapshot integration, normalized to the observed duration during startup.
This snapshot estimate is not a sample-continuous Leq for varying signals.

## Remote host workflow

The measurement host owns its existing Workspace, WorkerClient, physical inputs,
recordings and archives. Remote clients are additional views and, with an explicit
host grant, controllers of those same services. Received network samples are not
used to create a second recording or measurement engine.

Only the current OpenForkMeasure protocol is accepted. UDP is discovery metadata
only; source values, workspace snapshots, commands and reports use TLS with a
pinned host certificate and a pairing secret. There is no plaintext or legacy
Open Sound Meter protocol fallback.
Transport frames are bounded and uncompressed; compressed frames are rejected,
so a forged compression-size prefix cannot trigger unbounded decompression.

Start the server in Remote settings, enter its address/port on the client and
paste its pairing code. The host separately grants Measurements and generator
control; these grants apply to every paired peer. Read-only peers can observe and
export reports but cannot start/stop recordings or change generator settings.
Pairing is retained across restarts in private application storage. **Forget**
removes a client's saved pairing; the host can explicitly revoke all clients.
Changed certificates require deliberate re-pairing, not silent trust.
Deleting measurements or archives is never available remotely, including for
controllers.

The port is set in Remote settings and remembered; it can only change while the
server is stopped. The same server also runs without a window:

```sh
OpenForkMeasure --headless --remote-port 49007 --remote-control --print-pairing-code
```

`--headless` starts no window and no QML, so it needs no display; Qt falls back
to the offscreen platform unless `QT_QPA_PLATFORM` is set. `--remote-control`
grants measurement control and `--remote-generator` additionally grants
generator control. `--print-pairing-code` writes the code to standard output so
a remote client can pair without reading the window. These three options only
apply to the headless server; without `--headless` they are rejected instead of
being ignored, because the window starts the server from Remote settings. Qt
accepts `-headless` like `--headless`, and so does the start-up check that
skips the display. `--data-dir` overrides the
application data directory for settings, workspace, worker and remote identity.

One instance runs per data directory: the windowed application and the headless
server share the same workspace, worker and pairing identity, so a second
instance exits with code 3 instead of locking or corrupting them. Start the
server from Remote settings in the windowed application, or run the headless
server instead — never both for the same data directory.

Select a connected host as the Measurements context, then a measurement in its
sidebar or, in compact layouts, the overview. Shared Live, Summary and
History views operate on that host's
Workspace, including preparation and guided/manual check flows.
Event-audio review and operator notes remain local to the measurement host.
Additional windows retain both host and selected measurement instead of following
another selection in the main window. Connection loss, revocation or closing a
remote view does not stop host recording.
Recording start/stop requests keep their pending or unknown status across
view changes and windows. An unknown result blocks another request until an
updated worker status is available and the operator explicitly reviews it in
Live. Reviewing does not itself start or stop recording; retrying requires a
separate confirmation. A queued request is not presented as completed.
If the selected host changes before a command is confirmed, its result is
unknown: a warning remains in that measurement window until dismissed. A
guided check that may still be running also warns on a host change; check the
original host before retrying. Local archive verification
continues independently while the main window displays a remote host.
Recording and guided-check freshness uses elapsed times from the host and the
client, including the snapshot request duration, rather than assuming their
clocks agree. Missing or outdated status is not treated as current.
Stopping an active guided check is explicit and remains pending until the host
worker confirms its state.

Report export transfers the original host-generated bundle to a client-selected
destination, using bounded chunks and verified file hashes. Server archive paths
are not interpreted as client-local paths, and the client does not regenerate the
measurement evidence.

Analysis controls use host-advertised capabilities and typed property/command
allowlists. Unsupported controls are unavailable rather than sent through a
generic reflective interface. Calibration and archive file operations remain
host-local. Bounded host-graph validation permits acyclic derived-source chains
but rejects self-links and indirect cycles without changing the existing link.
Supported source types include Input, Stored, Filter, Union, Windowing,
Standard and Equalizer. Input settings cover gain/polarity/delay,
FFT/averaging/windows/filters and host device/input/reference channels.
`calibration` enables an already host-loaded calibration; it does not upload a
client file. Source changes are blocked during capture or frozen preparation.

Generator control includes enable, gain, signal, frequency, sweep, duration,
polarity and host device/output-channel routing. Device choices come from the
host, not the client's audio devices; channel indices are zero-based and validated
on the host.
Host descriptors are `{id: string, name: string, channels: string[]}`, where the
channel strings are labels. Routing selects an advertised `deviceId` and an array
of distinct integer `channels` indices within that device.

Phase range is limited to 1-360 degrees. A normalized silent impulse remains zero
in linear mode; logarithmic silence is drawn at the chart's lower display limit.
Magnitude inversion, Coherence threshold visibility, Crest Factor/Nyquist
resolution and Level RMS/Leq selection are restored with chart settings.
Spectrogram pause remains temporary: a newly opened plot starts active.
Spectrogram history is selectable from 1 to 60 seconds (default 4 seconds).
OpenGL and Metal share timestamp-based retention, a maximum of 512 spectral
rows and the same color/mesh calculation. Longer windows group updates into
time bins using their mean linear spectral power, not a mean of dB values;
this is display-only downsampling, not recorded Leq or an archive.
Increasing the window preserves and re-bins available history; it cannot
recover already expired data. Reducing the window trims old rows.
One real row before the retention boundary is kept to interpolate the edge
without a jumping blank strip; no unavailable startup history is invented.
The history control is always shown. Optional "View range" controls select
an interval within that history without changing its duration.
Pause freezes history without counting paused time on resume.
The floor is independently adjustable from -200 dB up to below the blue
color point (default -140 dB); values at or below it are transparent.
Floor and color changes recolor retained data immediately. History duration,
floor, color points and the visible axis range are saved with chart settings.

Phase Delay, Crest Factor and Nyquist are now offered in the standard chart menu.
The experimental-features menu switch has been removed; no chart was removed.
