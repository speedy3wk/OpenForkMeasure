# OpenForkMeasure documentation

This document describes the behavior of OpenForkMeasure: features,
measurement contracts and limits.

Desktop, iOS/iPadOS and Android use the same QML interface. It is laid out for
tablet and desktop screens, reads left to right and applies the platform's
safe-area insets on mobile devices.

## Current documents

- This file: feature behavior, measurement contracts and limits
- [Developer guide](DEVELOPMENT.md): build, tests, QML conventions and engineering rules
- [Build and performance baseline](BUILD_AND_PERFORMANCE.md): build matrix, CI and platform notes
- [Signing and distribution](SIGNING.md): code signing, notarization and release packages per platform
- [Test coverage](../tests/README.md)

## Menus and keyboard shortcuts

Non-native menus size to their widest entry, including keyboard shortcuts,
checkmarks and submenu arrows, and update when labels or entries change.
Native macOS menus retain system sizing. An ellipsis at the end of a command
that opens a dialog is intentional, not a truncated label.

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

## Measurement capabilities

The Measurements workflow combines jobs, measurement points, preparation,
live recording, history, reports and local event review. Opt-in event audio,
verification, playback, annotations and event-audio export use the same
recording and archive owners. The tests verify the software's processing; the
user's measurement chain is documented in each report.

### Capabilities and owners

| Capability | Owner and UI entry | Behavior | Regression coverage |
| --- | --- | --- | --- |
| Job creation, profile selection, points, equipment, draft archival | [Workspace](../src/workspace/workspace.cpp), [Preparation](../qml/Measurements/SetupPane.qml) | Inline setup. Measurement points are named job points. Editing or removing existing points is host-local; remote point creation is available. | [Workspace tests](../tests/tst_workspace.cpp), [UI tests](../tests/tst_measurementui.cpp) |
| Individual preparation, rename, cancellation, frozen point/profile snapshots | [Measurement persistence](../src/workspace/workspace_measurements.cpp), [Measurements](../qml/Measurements/MeasurementList.qml) | Independent measurements under a job with immutable evidence. | Workspace / UI tests |
| Built-in profiles and custom template save/edit/delete | [Assessment](../src/assessment/assessment.cpp), [catalog](../src/assessment/profiles/catalog.json), [Profile library](../qml/Measurements/ProfileLibrary.qml) | Template edits do not rewrite existing preparations or their profile snapshots. | [Assessment tests](../tests/tst_assessment.cpp), Workspace / UI tests |
| Custom metric editing and availability | Assessment, [Profile form](../qml/Measurements/ProfileForm.qml) | The editor uses the shared metric catalog for available recording metrics and comparison operators. Unavailable saved metrics stay listed and are not shown as available measurements. | Assessment / UI tests |
| Guided pre/post checks and app-wide source calibration | [Host checks](../src/control/commands_checks.cpp), [Check persistence](../src/workspace/workspace_capturedchecks.cpp), [Captured check](../qml/Checks/CapturedCheck.qml) | Local, Remote and headless capture use one Commands flow for confirmation, worker readiness, observation, fresh completion and capture limits. Workspace validates and persists evidence; source calibration remains local-only. | Workspace / UI / [Remote tests](../tests/tst_remote.cpp) |
| Guided acoustic checks and gain adjustment with repeated pre-check | Host checks, Check persistence, shared [Calibration](../src/math/calibration.h), Captured check | Guarded gain change, rollback and fresh preparation. Remote `recordCapturedCheck` can apply its captured gain; recording then requires a fresh pre-check. Calibration and location correction sheets fit their current step and scroll with the actions in view. | Workspace / [field-check tests](../tests/tst_fieldcheckaccumulator.cpp) / UI tests |
| A/C location comparison, application and enable/disable | Host checks, Check persistence, [Input source](../src/source/inputsource.cpp), [Location check](../qml/Checks/LocationCheck.qml) | One source correction, applied once. Local, Remote and headless captures share the bounded Commands lifecycle; Workspace keeps location-specific evidence and correction rules. Location checks are made through New measurement and its guided checks. | Workspace / [chart tests](../tests/tst_meterplot.cpp) / UI tests |
| Source binding, capture and bounded concurrent recording | [Input registry](../src/audio/inputstreamregistry.cpp), [Recording](../src/worker/recording.cpp), [SourceArchiveConsumer](../src/audio/capture/sourcearchiveconsumer.cpp) | Uses the input registry and a single queue consumer. The worker-wide limit is four measurements / eight points. | [Input tests](../tests/tst_workerinput.cpp), [source tests](../tests/tst_sourcecapture.cpp), [registry tests](../tests/tst_inputstreamregistry.cpp) |
| Recording preparation, confirmed start/stop, reconnect, retry and archive review | [`control::Host` and `control::Commands`](../src/control/commands_recording.cpp), [Workspace recording evidence](../src/workspace/workspace_recording.cpp), [WorkerClient](../src/worker/workerclient.cpp), [Recording dialog](../qml/Measurements/Recording.qml) | Local UI, Remote control and headless operation share the Host → Commands path. Commands automatically starts one asynchronous verification from a fresh ended Recording, without depending on a window or connected Remote client. Workspace freezes the request, scans archive evidence off-thread and journals the verbatim result; status and failures reach every view through typed snapshots. Retry uses the same command. | UI / [client tests](../tests/tst_workerclient.cpp) / [worker tests](../tests/tst_measurementworker.cpp) / [Remote tests](../tests/tst_remote.cpp) |
| Observation without recording | Input source, [Dashboard](../qml/Measurements/Dashboard.qml) | Bounded display-only history, no archive or new input. It is not recorded evidence. | UI / chart tests |
| Recorded Live, profile preview and independent measurement windows | WorkerClient measurement subscriptions, Dashboard / [Measurements view](../qml/MeasurementsView.qml) | Selected-measurement freshness and targeted Stop. Overview cards refresh live assessments only while visible, at most once per second. Display-profile overrides do not edit the frozen recording. Closing a view releases its subscription, not capture. | UI / chart / client tests |
| Finalized archive import, assessment, history and bounded timelines | Recording persistence, [TimeSeriesArchive](../src/storage/timeseriesarchive.cpp), Assessment, [TimelinePlot](../src/chart/timelineplot.cpp) | Digest verification; coverage and quality are reported. Committed Live and finalized History are separate. | [Archive tests](../tests/tst_timeseriesarchive.cpp), Workspace / UI tests |
| Measurement report: PDF, JSON and manifest export | [Report persistence](../src/workspace/workspace_reports.cpp), [report view model](../src/report/measurementreport.cpp), [report templates](../src/report/templates), Measurements | One frozen snapshot/export pipeline with rollback and archive re-verification. Archive reads, rendering and hashing run on a worker thread; the UI thread only prepares the request and publishes the result. | [Report tests](../tests/tst_measurementreport.cpp), Workspace tests |
| Measurement/job/archive deletion and recovery | Measurement persistence, local Measurements / Preparation actions | Host-local only, with identity/path/lock guards and staged cleanup. The same transaction covers owned event clips and refuses changed or unowned evidence. | Workspace / Remote tests |
| Remote discovery, pairing, roles, commands and multi-measurement status | [Remote server](../src/remote/server.cpp), [remote client](../src/remote/remoteclient.cpp), shared workspace views | Persistent trust, revocation, command deduplication and pending/unknown states. No Remote deletion or clip retrieval/playback. | Remote / client / worker tests |
| Event-triggered audio, event review and human annotations | [SourceArchiveConsumer](../src/audio/capture/sourcearchiveconsumer.cpp), [EventAudioArchive](../src/storage/eventaudioarchive.cpp), [EventAudioPlayer](../src/audio/eventaudioplayer.cpp), [Event review](../qml/Measurements/EventReview.qml), workspace/report owners above | Opt-in capture, local review and event-audio export (selected clips, or all clips with the report). Event audio uses the shared capture, DSP and WAV code. | [Event-audio tests](../tests/tst_eventaudio.cpp), source / worker / UI tests |

Capture is connected within the recording and check workflows; authenticated
idle shutdown and disconnect semantics are handled by WorkerClient and covered
by its tests.

### Metric and shared-core boundaries

| Data family | Current capability / limitation | Integration contract |
| --- | --- | --- |
| Recording energy | A/C/Z whole-recording Leq, LAE and eight-hour-normalized contribution | Sample-energy integration with declared pressure scale; gaps are not filled, shifts are not extrapolated, points are not summed, and the result is not a personal-exposure value. |
| Time response and peak | A/C/Z Fast/Slow and maxima; sampled peak and LCpeak | Uses Weighting/Meter/LevelDetector. LCpeak refines the largest C-weighted sample by parabolic interpolation and is tested against the IEC 61672-1 tone-burst reference differences at 44.1, 48 and 96 kHz; lifetime maxima are not trigger signals. |
| Rolling Leq | Sliding A- and C-Leq over 1/5/10/15/30/60/120 minutes | One shared window over whole closed intervals (`RollingLeqSet`): the archive keeps all 14 windows and the event recorder the windows of its rules. A window is exact when the intervals cover its length and enclosing when the oldest interval sticks out; the maximum is taken over full valid windows only and comes from exact windows when there are any. The recorder ends every interval at whole-second sample boundaries (besides half-hour boundaries), so windows of whole seconds are exact for any device block size. Whole-recording, rolling-window and maximum values are distinct metrics. |
| Audience windows | Clock-aligned 30-minute A/C profile levels, including observed/complete coverage | Timezone/UTC provenance and energy grouping; plot bins are not profile windows. The observed energy of an incomplete window can establish an exceedance; compliance requires the complete window. |
| Custom rules | A/C/Z Leq, sampled C-Peak, A Fast/Slow/Impulse maxima, LAE, LEX8h are accepted rule keys | A rule whose metric the Recording does not provide, such as the A Impulse maximum, is not assessable. |
| Observation / analysis | Exponential Fast/Slow and sample-energy Leq; other analysis averaging modes also exist | Signal, time response and window are labelled. Source-only observation lacks recording peak/profile-window evidence and is not a report assessment. |

Raw capture precedes analysis gain/polarity, reference offset, FFT filters and
frequency/phase calibration. Analysis metering uses gain and its selected notch
filter. The recorder uses raw samples and
`Pa/fullscale = 20e-6 * 10^((140 + gainDb) / 20)` once. The location correction
is separate from gain, FFT calibration and transfer-reference offset and does
not alter raw archive/audio bytes. Two surfaces are comparable only when their
declared signal chains, windows and correction reference match.

The shared A/B/C weighting uses sample-rate-dependent digital filters normalized
against the analogue reference at 1 kHz. Independent tone tests and 64-point
frequency sweeps cover representative rates from 4 kHz to 1.536 MHz, up to
`min(20 kHz, 0.44 * sample rate)`. Selected C pulses and bursts are compared
against an independent analogue reference. Measurement recording and captured
checks reject rates outside 4 kHz–1.536 MHz; low rates necessarily omit signal
content above Nyquist. Near-Nyquist behavior, hardware, acoustic calibration and
complete IEC instrument-class performance are not qualified. Peak timestamps
refer to the filtered samples; filter latency is not corrected.

Storage formats are versioned. On start, a workspace database with a different
schema version is recreated empty, which discards its jobs, measurements and
checks; time-series archives with a different schema version are not read.

Spectrum, transfer magnitude/phase, impulse/step, coherence/delay, spectrogram,
stored traces, source combinations, windowing, filters/equalizers and the
generator remain analysis tools. Derived traces are not physical recording
inputs. Source UUID/configuration guards must survive deletion/replacement,
project load and calibration; frozen evidence is never rebound by display name.
Analysis averaging resets and FFT mode changes preserve live level/Leq history
and raw capture; only the relevant analysis state is reset. Actual input
reconfiguration or discontinuity resets/invalidates level history.
Reference-channel offset changes leave the live level meters untouched. A
calibration gain change rescales the linear weighting/filter state and the
meter energies exactly as if the new gain had applied to the whole history; it
starts a new Leq interval and ends source captures.

The shared WAV helper supports bounded streaming mono Float32, write/commit
error handling and full header/sample-digest verification. Event clips use this
helper through the archive consumer. Impulse import shifts time zero to the
largest sample; timestamped clip review does not. The generator/output API is
shared, and event playback does not change generator settings.

### Event-audio backend contract

- Clips are opt-in local additions to active **measurement recording**. They
  are not continuous ambient recordings and are not captured during
  calibrator or location checks. Event rules and settings are frozen with the
  preparation/recording snapshot.
- Trigger families: sampled/parabolic C-Peak, the sliding A/C-Leq windows, and
  completed clock-aligned 30-minute A/C Leq. Each rule keeps its weighting,
  source channel, correction reference and comparison operator. `less-than`
  crosses at `>= limit`; `less-or-equal` at `> limit`. Peak and sliding rules
  re-arm only after a valid non-exceeding value; invalid input cannot clear an
  event or satisfy a numerical threshold. Each completed clock window is a
  separate instantaneous decision. Unsupported metrics are rejected. Additional
  profiles extend the same catalog.
- Clips are written from the single SourceArchiveConsumer/BlockEnergyWriter
  drain. A bounded mono raw Float32 ring retains **10 seconds** before the
  trigger; clips are written at the native recording sample rate, with
  **10 seconds** after the last active trigger and a **60-second** maximum per
  clip. Overlapping rules on the same point share a clip with all trigger
  references; different points remain separately identifiable. An active event
  extends the clip and produces linked contiguous successors at the duration
  limit, without copied overlap. At startup the pre-roll can be shorter; the
  actual coverage is reported.
- Peak decisions are timestamped at the end of the evaluated block, with
  `resolutionFrames` and the interpolation look-ahead declared; Leq crossings
  use declared block/window resolution and exact frame bounds. Crossings come
  from current/per-block outputs, never from cumulative maxima or five-second
  display buckets. Sliding triggers require full valid window coverage and are
  evaluated at every closed interval, like fixed triggers. Short clips around
  long-Leq triggers are context at the decision time, not necessarily the
  entire cause.
- Sample/device/monotonic time and mapped UTC provenance are kept. Gaps,
  clipping, invalid samples, clock discontinuities, missing pre-roll and stop
  before post-roll completion are reported. Missing data is not filled with
  silence, and a clipped reading is not claimed as a valid measured peak.
- Allocations and disk work happen outside the input callback. The default
  audio budget is **1 GiB per measurement**, configurable before start. The
  budget counts WAV headers and sample bytes. Event metadata has a
  separate shared **64 MiB per measurement** limit and a 1 MiB per-clip cap;
  space for finalization is reserved before each clip is created. Atomic
  metadata replacement also needs temporary filesystem headroom.
  Live review polling does not rescan committed evidence on the UI thread: the
  clipping list is read through an incremental, checksum-verified cursor on a
  pool thread, so a growing recording cannot stall the application.
  Clips are kept until local deletion; earlier evidence is never deleted to
  make space. Space including metadata is reserved and checked, and the clip is
  finalized on budget/disk/write failure. Audio failure is shown separately
  from valid level evidence and is not reported as a successful audio
  recording.
- Each event/clip links to measurement, point/source/channel, profile/rule
  snapshot, pressure/correction context, trigger value/window, frame/time
  bounds, quality, coverage and digest, using the existing versioned schemas,
  manifests, frozen snapshots and recovery. Only finalized verified clips are
  published; interrupted partial files stay marked partial/recoverable.
  Recordings without audio are not empty successful clips. Unsupported schemas
  and requests are rejected without changing existing files.
- Identity-checked local deletion/staging/rollback covers clip files and
  metadata. Standard PDF/JSON export is audio-free. Two **local** exports add
  reverified clips with hashes and event references through the one export
  pipeline: the report with all event clips of the recording, and an
  event-audio bundle of the clips selected in Events, without a report. Remote snapshots may contain event
  metadata, but there is no Remote clip download or playback API.
- Local playback during measurement is allowed **only through a headphone
  output that the operator selected and confirmed**. Output names cannot prove
  physical isolation: PA/default output is never auto-selected and no automatic
  feedback prevention is claimed. Playback has a separate volume and explicit
  output ownership; conflicting output/check operations are refused, and
  playback stops before guided sound checks. Playback never changes
  measurement gain or generator settings. The backend permits CoreAudio and
  WASAPI output; other output backends are blocked, and WASAPI refuses a
  mismatched opened sample rate and does not resample. Physical output
  isolation is the operator's responsibility, confirmed before playback.
- Optional categories plus free text are timestamped, human-authored operator
  assessments, separate from measurements and audio. There is no automatic
  attribution, and the app does not claim that applause, a shout or the PA was
  responsible.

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
The Spectrogram's source picker selects one trace from that chart's sources,
including traces inside groups.
In a chart's multi-source picker, use the arrow keys to highlight a trace,
Space or Enter to toggle it, and Escape to close the list.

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
If a chart's selection in the current view cannot be read, the app logs the
problem and saves the chart's default selection instead. The rest of the
layout remains unchanged, and the view can still be saved or closed.

In live measurement properties, clicking the delay-finder value (or using
**Apply estimated delay**) applies it to the source's signal processing.
The delay field stays synchronized when switching sources; the small reset
button immediately to its right sets the source delay to zero.
Chart trace selectors and generator channel selectors also follow changes
made elsewhere, including while their menus are open.

Use **Select** and the trace **⋯** menu for group-local selection, favorites,
protection, grouping, storing and averaging. **Create group from selection**
moves the selected traces into a new group within the current list. Group
navigation stays inside the sidebar. Favorites and protection are saved with the
project or its autosave, not in the source's measurement snapshot; remote
trace flags cannot be saved locally. Protected traces, or groups containing
them, cannot be deleted from the trace list. Bulk deletion also refuses live
and remote measurements. Opening or creating a different project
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
note, so a pure major third reads 0 c. Equal temperament is the default.
In Spectrum, colored strips show every visible active trace: RMS is the sum
of available FFT-bin mean-square values in each semitone band, and the peak
marker is the largest stored bin peak in that band. Both use the Spectrum's
display scale and range. Hover a key for individual values and availability.
These are spectral indicators, not detected fundamentals, chords, calibrated
band RMS or time-domain true peaks. The sum is not corrected for window
equivalent noise bandwidth; LTW bins can overlap. Windowing, FFT resolution and
partial frequency coverage affect the result. Bands without bins or usable
source values are marked unavailable, not treated as silence.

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
is created. It uses the worker acquisition, unweighted field-check
accumulator and archive inspection. Choose the actual calibrator reference
(94 dB, 114 dB or another level/frequency), measure, inspect level and stability,
then apply the correction. Applying the shared source gain starts a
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
local generator's actual frequency. The frequency
field stays synchronized with later generator changes.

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
  measured again at that gain. The SNR is judged 3 s after the ramp, once the
  slow meter has settled, and the background noise is read only after the
  fast meter has decayed from the previous noise (up to 2 s muted). Clipping uses the raw input peak before analysis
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
restored afterwards. A run that completes keeps the delay it found (the result
says so); a stopped or failed run restores the previous delay. The input
settings are locked while the automation runs. Changes to the input, generator level,
type, enable state or routing, missing data, invalid levels, clipping, a lost
reference or SNR below 10 dB stop the run and mute the generator. Completed
captures remain in the source list. Remote generators are excluded.

The ramp, input window, SNR, crossover band, positions, coherence and EQ
limits are this application's defaults, not values from a standard.

## Measurement profiles

The selectable profiles are defined in
[`src/assessment/profiles/catalog.json`](../src/assessment/profiles/catalog.json)
and embedded in the application. The catalog offers:

- Germany: DIN 15905-5:2022-07 audience monitoring, 99 dB(A) in clock-aligned
  half-hour blocks and a 135 dB(C) peak reference.
- Austria, **Vienna only**: Wiener Veranstaltungsgesetz section 23,
  100 dB(A) / 118 dB(C) equivalent levels in half-hour intervals. This profile
  uses clock-aligned blocks; the law itself specifies half-hour intervals.
- International and European audience limits (values, positions and sources in
  [Norms and regulations](NORMS.md)): WHO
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
  in the capture pipeline, not estimated from overall Leq. Live tiles
  and reports show the same persisted dose percentages. OSHA also fails the PEL
  when LAS max exceeds 115 dB(A), where Table G-16 ends. EU uses LEX,8h and
  C-peak (no EU dose). These are microphone-position contributions
  over the recorded period, not proof of personal full-shift exposure. EU
  action values are compared to unattenuated levels; its exposure limit values
  are not assessed without hearing-protector attenuation data.

Each built-in includes its source, scope, operator instructions and limits.
[Norms and regulations](NORMS.md) documents the sources used by built-in
Profiles and additional regulatory material.
[IEC conformance tests](IEC_CONFORMANCE.md) describes the software checks of the weighting,
time response, Leq and dose chain against IEC 61672-1 and independent references.
It is a numerical monitoring procedure; it does not certify equipment or
confirm that all event duties are fulfilled. The C peak is the interpolated
estimate. Unsuitable or missing input is not assessable. A partial start/end
block never yields a "below limit"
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
The profile-level data separates the latest valid complete half-hour from the
historical maximum.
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
A window that is cut at the start or end of a recording counts: the Raster
maximum shows the highest level over the observed time of a partial window when it
is higher than every complete window, labelled as partial; it does not establish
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
unavailable rules stay listed. Built-in Profiles are versioned definitions; a
Profile snapshot must match its supported catalog entry exactly.

**Profile library** manages reusable named custom templates. A template's version
is separate from the profile revision. Editing or deleting a
template never rewrites job or measurement snapshots; applying a
template updates only the job's future preparations. Built-in profiles remain
read-only. Recording without thresholds is supported by leaving all limits and
their rationale empty. Libraries belong to the measurement host's Workspace.

Jobs, measurement points and preparations are created in place, without modal
creation dialogs. A point has one name; equipment identification is reused from
existing points on the same source when available. A point can be edited or
deleted while its job is a draft. A point no measurement ever used is removed
at once; otherwise it is only hidden while cancelled or recorded measurements
still reference it, and is removed with the last of them. Those measurements
keep their own frozen snapshot of it. Only a preparation
that is not recorded yet holds its points: cancel it or finish its recording
first.

A point stores the id of the input that captures it. A point never switches to
another input by itself. When that input no longer exists, the point row in the
setup shows "Input unavailable. Choose a new one." beside its Equipment row.
The point cards of a measurement in preparation on the Summary tab flag the same,
with a **Choose input…** button that opens the point's setup sheet; recorded and
cancelled measurements keep their frozen snapshot and show nothing.
Preparing a measurement for such a point stops with a message naming the point.
Choosing another input moves the preparations that have not requested recording
to it, marks their earlier pre-checks outdated and journals the change.
Recorded measurements keep their own frozen snapshot and are unaffected.

A failed action shows its error once, in one notice at the top of the
measurements page (or inside the dialog that was open), and the notice leaves
when the page changes or the operator dismisses it.

**Determine location correction** guides two 20-second measurements:
monitoring location, then target location, with unchanged broadband pink noise
and PA/input gains. Noise is started by the operator; the generator can
be controlled in place. Its settings/revision are checked between captures.
For external PA noise, unchanged settings are an operator confirmation, not an
automatically verified signal match. Incomplete, clipped or unstable captures
are rejected. Return the microphone to its monitoring location before applying.

Each capture is reduced to a Welch-averaged (Hann, 50 % overlap) third-octave
spectrum from 20 Hz to 20 kHz. Band edges follow the base-ten bands of
IEC 61260-1; a band whose upper edge lies above the Nyquist frequency (for
example 20 kHz at 44.1 kHz) is not reported, because it would read too low. The transfer is the band difference `target - monitoring`, and the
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
(limit 1.5 dB) are a separate precision check. The segments of one-frame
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

Live and imported profile comparisons use the shared recording/archive
pipeline, including the same local-clock half-hour energy calculations. Missing
pre/post function checks are listed as missing in the protocol.

On CoreAudio, native sample host timestamps are correlated with system UTC once
per input stream. Archives label this as `host-clock-mapped-system-utc`, not an
independently verified clock. Missing host timestamps or detected wall-clock
discontinuities invalidate clock-based evidence; restarting the stream establishes
a new correlation. Archives record this provenance; unsupported schemas are
rejected without modifying their files.

### Guided calibrator checks

Use **Guided calibration / pre-check** before recording and **Guided post-check**
after archive review. The same inline assistant is available from Analysis
input settings. Stop PA noise, fit and switch on the documented calibrator,
select its known reference (94/114 dB or another specified reference) and start
the timed capture. Reference level/frequency cannot be inferred from amplitude;
an applied calibration retains the selected reference for subsequent checks.
The pipeline measures level and stability and stops automatically.
If a guided check is stopped before its selected duration, the guided workflow
requires a repeat instead of saving it or adjusting the source gain.
A clipped input is shown as a lower bound (≥ level) with a warning; clipped
captures must be repeated with less input gain and do not adjust the gain.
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

A calibration has no expiry time; only a change of the chain ends it. Its age
is shown for information.

In Measurements, only a guided calibration capture that was complete, unclipped,
stable (range at most 0.5 dB) and within 0.1 dB of the calibrator counts as
pre-check, whether it was made in Measurements or with **Guided…** in Analysis.
The quick 94 dB/114 dB alignment in Analysis records the chain but is no
captured evidence and does not count. While the chain of a guided calibration
matches the current one, the point shows **Calibrated** with its age. Otherwise
the point, **Set Up Recording…** and the dashboard show, in red with
**Calibrate…**:

| Status | Meaning |
| --- | --- |
| **Calibrated** | A guided calibration or pre-check matches the current chain. |
| **Calibration outdated** | There was one, but the chain changed; the text names the changes (e.g. `Gain 0.00 → 6.04 dB`). |
| **Not calibrated** | There is none. A note says when only a quick alignment exists. |

The report uses another wording because it describes evidence, not the live
state: **Pre-check** and **Post-check** are *documented* or *missing* (with
*n of m documented* for several points); a documented pre-check from the source
is labelled "Calibration of the source; measurement chain unchanged until
recording".

Locally, **Calibrate…** opens the source calibration, so the result also
applies in Analysis; remote controllers record a pre-check for the point. When
recording is requested, the source
calibration is stored as the point's pre-check with its original capture time;
the report names it as a source calibration made before the preparation.
Recording without a pre-check is possible.

A recording's pressure factor (Pa/FS) is never entered separately: it is frozen
from the prepared source gain, or from the captured calibration after an
acoustic gain adjustment. **Set factor manually** in **Set Up Recording…**
converts a known sensitivity into the source gain, exactly like the gain spinner
in Analysis; pre-checks made with a different gain become outdated.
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

The PDF starts with a **banner**: the state of the whole assessment (limit
exceeded, warning level reached, below limits in the recorded data, assessment
unavailable) and the value that decides it - the worst violation, the tightest
margin or, when nothing can be assessed, the highest observed value. The state is
carried by symbol, frame style and colour (red solid, amber solid, blue solid,
grey dotted), so a black-and-white print stays unambiguous; there is no filled
alarm area. An **evidence bar** below it is computed on its own and never hidden:
it is complete (blue) only when every point has a pre-check and a post-check,
at least one clock window is complete (a recording rarely starts and ends on the
clock, so partial edge windows are listed but do not count against it), the
input volume never changed and nothing clipped; in every other case it is
incomplete (amber, dashed) and names the missing part. A strip with event, measurement, operator, start, end and duration
follows. With one point the report has no separate overview: the point follows
directly, starting with its **Result** table. With several points the first
page is the **overview**: one row per point (tightest margin, LCpeak, checks,
result) and one chart with the LAeq of every point, each in its own colour,
against the limits of the A-weighted rules. Every point then has its own page,
in the order of the job's points, and its **Result** table lists every rule of
the point with its basis (whole recording, maximum of
the recording, loudest clock-aligned 30-minute window, sliding window, dose), assessed
value, limit, the **margin to the limit** as a bar and as "x dB under/over
limit", the **time** of that value and the status. The time
is the instant of a peak or maximum (LCpeak, LAFmax, LASmax) or the window that
holds the maximum (clock-aligned and sliding windows), in the time zone of the
recording and with the date when the recording runs over midnight. A time the
recording did not capture (for example with an uncertain clock) is printed
as "Time not recorded". The status always comes from the unrounded level; when
a level and its limit are equal at one decimal, both are shown with more
decimals. All times are local times of the measurement's time zone (the footer names it);
a recording without a captured zone is printed in UTC. The chart's x axis is the
local clock; time that was not recorded is hatched, the 30-minute windows are
separated and captioned with their level and coverage, and the loudest peak is
marked. A point shows its location and correction, the Result table, the levels of
the whole recording at the microphone (before location corrections), the chart,
the clock-aligned windows with a coverage bar, the measurement chain with the check
state, the calibrator readings, input quality and the **level table** in the annex.
The header of every page names the section: Overview, Point, Level table or
Measurement profile & responsibilities. The level table has a Note column only
when an interval has a note. The report language is chosen per report,
independent of the GUI language; its texts come from the Linguist catalogs in
`translations/` (English is the source text, `report_<language>.ts` the
translation of one language; the texts of the built-in profiles are translated
in `profile_<language>.ts`) and numbers use the language's locale. A language
is shipped when all its messages are translated. The text of a custom
profile is shown as stored. The export sheet lists
English and every shipped language by its native name; a remote host is asked
for a language of this application and rejects one it lacks.

Sections of at most half a page that a page boundary would cut start on the next
page instead, and a heading is never left alone at the bottom of a page; longer
sections continue on the following page.

A report layout chooses which sections the report contains, in which order, and
which parts of each point it shows (measurement chain, calibrator checks, results,
input volume, recording quality, level history, overloads, clock-aligned
windows). The metadata, overview and export sections and the point results are
always part of a report. The default order is metadata, summary, points, events,
annex, profile and integrity. The **annex** holds the level table of every point;
a layout without it keeps the table at the point. The **profile** section lists
scope, legal status, source, the notes of the profile, the warning levels of the
rules with the highest value compared against them, and the method; the
**integrity** section the traceability and, with the layout option `signature`,
the confirmation block. The built-in layout **Default** is the standard report.
Further layouts are saved in the Workspace database next to the saved profiles,
independent of Measurements and Jobs, and are changed or deleted on the
measurement computer only. The export sheet shows a **Layout** choice for a
report when more than one layout exists; a remote host renders the layout chosen
from its own list. The layout used is recorded in `manifest.json`.

Charts and tables are derived from the existing finalized energy archives:
energy-weighted Leq and maximum interpolated C peak, grouped into overview bins
of at least the layout's `historySeconds` (default 10 s; 0 lets the archive
choose; never below 10 s or beyond about 2,160 bins per point; a short recording
keeps about 120 bins). A bin holds the whole archived intervals that start in the
same bucket of the wall clock, so its rows begin at multiples of its length (the
first one is shorter); an interval with an uncertain clock continues from the last
trustworthy time. A bin also ends at a 30-minute clock window boundary of the
measurement time zone, so no bin belongs to two windows. There is no sample-level
resolution. The **level table**
lists one row per bin: LAeq, LCeq, LZeq and the LCpeak of the bin, and, for a
profile with a clock-aligned rule, the running LAeq of the window up to the end of
the bin with its margin to the limit. The archive supplies this running value with
the same window state as the window result, so the last row of a window shows the
window's observed LAeq; a window with a gap, a clock discontinuity or invalid
samples shows no running value (–). Each window starts
with a heading and ends with its assessed result; a gap is a row of its own and
is never interpolated. A bin whose LCpeak is above the peak limit is marked, a
bin whose LAeq is above the window limit is noted for information only.
The clock-aligned 30-minute windows are recorded and printed only for a profile
with a clock-aligned rule. Each window shows the LAeq with its margin to the limit,
the LCeq when the profile has an LCeq rule, the LCpeak of the window with its time,
the time the input was overloaded, the coverage (100 % for a complete window) and
its state (complete, exceeded or partial). The warning level of a rule is not a
separate verdict: it is the banner state "warning level reached" and a line of the
profile section.
The level history charts show the profile's limits as dashed lines. Operator
annotations of a point are listed with their time and author, the chain section
shows the age of the calibration and a measurement range note when the
profile's range was not covered, and the end of the report carries a signature
line and an end marker (layout option `signature`, default on). The **events**
section is printed only when there is more than the start and end of the
recording (they are in the metadata strip); it lists, in time order, input
overloads (at most ten per point; their time is the offset after the start when
the clock of the point was uncertain), documented pre- and post-checks, input
gain changes and applied location corrections. The export sheet preselects the
language last chosen for a report, else the system language.
A job can carry an optional **venue** and **client** (Job Details in the job menu,
draft jobs only; the remote command is `updateJobDetails`). They are printed in
the report when given. The date of the event is the start of the recording. A
reason for a missing check is written as an operator note and printed with the
notes of the point.
These overview bins are not normative profile windows. The current schema stores
peaks by the sample at which they are determined: interpolation uses one
subsequent sample, so the estimated peak can be up to 1.5 samples before its
decision sample and may belong to the preceding interval.
The recorded LCpeak is printed with the local time of the one-second interval
that holds the maximum (`lcpeakPeakUtc`, derived from the archive's intervals
when it is opened; omitted when that interval's clock is uncertain). The level-history table shows
the local start time of each bin next to its seconds since start.
Unsupported archive schemas are rejected and left unchanged.
Invalid bins and gaps are not connected in charts. Audience-profile
charts apply the declared A/C corrections once; raw microphone results are
shown separately.

Export re-verifies the archive digest chain against the frozen recording before
including a timeline in the JSON snapshot. A damaged or changed available archive
fails the export. If the original archive is missing, the
PDF omits the detailed history and keeps the frozen results; no plot is drawn
from aggregate values.

Complete source configuration, numerical evidence, check history and event
payloads remain in the snapshot JSON (`<base>.json`, see the export folder layout), not as raw JSON pages in the PDF.
`manifest.json` binds the PDF and snapshot bytes with SHA-256 and records how the
PDF was rendered: `rendering.templateSet` (the built-in HTML template set),
`rendering.templateSha256` (SHA-256 of its template files), `rendering.language` and
`rendering.catalogSha256` (SHA-256 of the compiled report and profile catalogs of that
language; empty for English), `rendering.layoutId`, `rendering.layoutSha256` and
the layout itself (`rendering.layout`).
The standard
bundle excludes original audio and archives. The optional local
**Include all event audio** switch adds every exportable, reverified clip of the
recording; the separate event-audio export contains only the clips selected in
Events and no report. Hashes are not digital signatures.

## Live sound-level metering

The main window switches between **Analysis** and **Measurements** without
stopping or resetting acquisition. Measurements provides a job overview and
**Summary / Live / Events / History** for the selected measurement (the Summary tab
is the preparation view: status, the recording's timespan, then checks, points and
report export); on wide
windows these tabs sit centred in the title row between the measurement name and
its actions menu, on narrow windows below it. A measurement with several points
shows one point choice in the title row, left of the actions menu, for Live,
Events and History alike; each entry names the point and its assessment status.
Each point card in the Summary tab folds its calibration, location correction,
equipment history and, for a recorded measurement, the recorded facts of that
point (input, data quality, 30-minute window coverage and input clock) away
behind a chevron left of the point name; a point being prepared shows them, a
finished one folds them away until asked. The recording's timespan covers every
point, so the measurement card states it once.
Each Overview card shows the measurement's assessment status beside its name and
its recording time and duration below; the points with the profile values of Live
and History are folded away behind a chevron for finished measurements and open
for a running one, whose card has a red frame. A running measurement
is stopped from Live or from its Summary, under the Open Live button.
Measurements uses the Analysis charts, source sidebar and properties layout. Both areas share the
same semantic palette. The chevron tab at the
top edge of either properties bar collapses it to a thin strip and gives the
height to the charts; clicking the strip restores the previous height with the
opened panel unchanged. Each area collapses independently; Analysis remembers
the state across restarts. Selecting a chart or meter while collapsed does not
expand the bar (it would disturb resizing and drag and drop); selecting an item
in the Analysis sidebar (source, group, generator, target trace, remote) does. The Analysis and Measurements sidebars have the same chevron tab
on their inner edge; collapsed, the thin strip restores the previous width.
Both remember their state across restarts.
Product labels use OpenForkMeasure; About names the upstream project, and
project files use the `.ofm` format. Analysis also opens and imports Open Sound
Meter `.osm` projects and exported `.osm` sources (`stored`, `Equalizer`)
together with `.txt`, `.cal`, `.csv`, `.frd` and `.wav` data.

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
below. The profile of the measurement is shown in the page header next to its
name. Chart properties open in a bottom bar as in Analysis. Their chart
selector offers Timeline and Numeric everywhere. Local Live views also offer
Spectrum and Spectrogram; these draw the observed or recorded input
itself, the same source as in Analysis, and are display only. History and
remote views stay level-only because archives and worker snapshots carry level
intervals, not spectra. In Live the time-range selector keeps its choice while
the recording grows.
The Timeline labels its time axis with the wall clock of the measurement
computer (`HH:mm:ss`, whole minutes `HH:mm`, a tick at midnight with its date),
placed on whole clock minutes or hours of its time zone. A recording uses the
zone stored with it, a remote view the zone of the host. **Time axis** in the
Timeline properties offers automatic, clock time and elapsed time: automatic
shows the clock time, except for a visible span below three minutes of a live
input, which stays elapsed time. The cursor readout and the History navigator
show the clock time with the elapsed time beside it. The clock origin is taken
from the first interval whose clock is trustworthy; without one, or when the
shown sources do not share a clock, the axis shows elapsed time. Live inputs
share one time axis: an input switched on later starts at its own clock offset
from the earliest shown live input instead of at 0. Only the
labels change: archive, assessment and reports are untouched.
Numeric tiles are the same level meters as in Analysis. The type selector lists the profile's rule values first (`● `),
then a divider and all level meters (RMS, Peak, Crest, Leq, Leq Raster, LE,
LEX,8h, THD+N). Live, the meters run on the observed or recorded source; in
History they read the frozen archive values. Every tile stays freely
configurable, for example a 5-minute raster as a preview next to the profile's
30-minute raster. A tile whose configuration equals a rule value is marked `● `
and uses the rule's limit; its own threshold returns when it is changed. The
profile button in the properties shows the profile's name and switches a tile
to the nearest rule value. Changing a tile never changes the recording or its
assessment. A compact strip next to the title lists the profile's rule values
with their current state; it is the authoritative display.
The rolling Leq window is part of the profile rule, not a recording option; the
archive holds every supported window.
Numerics read recording and assessment summaries and do not recalculate profile
windows from display buckets. Assessment correction provenance prevents applying
the measurement-location correction twice.
Recorded values and live timelines use committed blocks from the recording
pipeline.
Status and targeted Stop remain outside the scrolling content. Missing values
are `--`; stale or disconnected data is not presented as live.

**Observe without recording** reads an existing active input's exponential
Fast/Slow and sample-energy Leq. Its bounded A/C display history is retained in
memory only, with no recording request, archive or additional input. It is not archived
evidence and has no validated recording peak detector.
It is opened from **Live Observation** in the sidebar below Setup (or the
overview in compact windows) and shows no measurement tabs.
The Live view shows the selected input source directly, without a start
or stop button. The source selector preselects the first Input source, so
stored or calculated traces at the start of the list do not block observation.
A chosen source is kept when the source list changes. Choosing another source
switches the view immediately. The status line shows whether the source is delivering current
input. Leaving the Live view stops the display and leaves the underlying
Analysis source and all recordings running.
Deactivation or an input error clears the source's published live timeline
before state-change notifications; retained snapshots remain immutable.

The recording **Live** tab offers the same meters. Levels, their time weighting
and all profile values come from the recording itself. Peaks and the rolling
Leq/Leq Raster meters read the recorded local Input source, which receives
the same input samples; if that source is inactive, these meters are marked
*source inactive*. While a source records, its
device, channel, input filter, level response, gain, microphone response and
location correction are locked, so displayed meters cannot diverge from the
recorded chain.

**Live display profile** is offered only in Live Observation. It selects
temporary display references from the profile library; the job's profile is the
default reference, so its profile values appear next to the status line. The
measurement tabs never offer it: they always show the measurement's own profile. Switching display references never edits a job,
recording request or archived assessment. Only available current metrics are
compared; source-only LAeq is labelled as a one-minute value.
Missing peak, duration, profile-window or location-correction data is shown as
unavailable, and display comparisons are not report assessments.

**History** shows only verified recordings: whole-recording levels, recorded
maxima and a navigable archive timeline. An incomplete half-hour is labelled
observed-only, not displayed as a completed 30-minute window. History values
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
the archive's running curves at the timeline bucket the cursor falls in, not
recalculated profile windows; the archive's timeline rows carry the
time-weighted levels and every supported rolling Leq window for A and C for
this. If a display bucket ends before the next recorded audio interval ends,
the cursor uses the last recorded running value and its actual time. Explicitly
unavailable values and clock gaps are not filled; missing raster values say
"No valid recorded value", never wait for live audio.
Other meters (other raster windows, C or Z maxima, Z weighting) keep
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
to reach History. Local recording
setup and verified history remain accessible while the worker is disconnected;
capture commands still require the worker.

**Open in own window** adds an independent view of the selected measurement.
Multiple views share measurement-specific snapshots, errors and freshness. Closing
a view releases only its observation subscription; it does not stop recording.
Stop addresses the selected measurement. App exit is protected while a
recording is active or unconfirmed. The header combines worker status and
the number of recordings in one button that opens Measurements. Guided checks
are shown as checks rather than counted as recordings; an unconfirmed state
or an outdated worker status is not displayed as idle or as a current count.

On confirmed application exit, the worker verifies that no capture is active
or has an uncommitted state, then exits once all input and control connections
are gone. Other clients can keep it running. A client that disappears without
any protocol goodbye (crash or forced quit) does not take the recording
worker down: the worker ignores SIGPIPE so a write to a vanished peer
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
and can be expanded for future preparations. Recording/live access
is the primary action above the compact per-point checks; equipment and detailed
check evidence are disclosed on demand.
The profile is chosen from a list in the New job and Profile & Limits dialogs,
the same style as the profile library: each entry shows its scope or, for saved
profiles, its limits.
When no measurements are listed, navigation stays grouped at the top while
input status and methods remain at the bottom.

**Events** shows local, paginated clip metadata for the selected measurement
point and the measurement's operator notes labelled by point. The clip list
loads automatically once the running recording is confirmed, including when
returning to a measurement. Event clips are
captured only if enabled in recording setup and at least one supported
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
are human assessments, and clips give context around a threshold decision,
not proof of its cause. For a local completed recording,
select clips in Events and choose **Export Event Audio…** to export only those
clips, without a report; the report export from Summary adds all clips of the
recording only when **Include all event audio** is switched on and stays
audio-free otherwise. Remote clients can neither retrieve nor play clips.

**Delete** permanently removes a measurement and its level-data archives,
including associated guided-check archives in the managed worker directory.
It requires confirmation and rejects active or unconfirmed captures. Deletion
verifies the checksum-protected ownership header independently of the interval
schema, so archives whose schema is unreadable can still be deleted.
Guided-check archives are matched to their capture UUID, not the measurement UUID.
Foreign, damaged, symbolic or locked archives block deletion. Existing
exports, external protocols and unrelated files are preserved. Raw files are
staged before the database transaction and restored if the transaction fails;
filesystem cleanup errors are reported. The job journal retains the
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
Failed verification remains visible with a retry action. Post-checks and
the measurement report (*Messbericht*) follow. Each export creates a new
readable folder (see the export folder layout). One export sheet serves both
entries: **Export Report…** (Summary, also before recording) asks for the report
language, layout (when several exist) and destination and, for a verified local recording with event clips, offers
**Include all event audio** with the clip count (at most 4096 clips; more
clips need a selection in Events); **Export Event Audio…** (Events) asks only for
the destination. General limitations live under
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
while a missing peak is unavailable. The PDF uses whole-interval
overview aggregation.

### Export folder layout

An export publishes one folder `<job>_<measurement>_<yyyyMMdd-HHmm>Z` in the
chosen directory. Job and Measurement display names are reduced to a name that
is valid on every platform: Unicode letters and digits (umlauts included),
`-`, `_` and inner dots are kept, whitespace and other characters become `-`,
leading/trailing dots and dashes are removed, Windows device names such as
`CON` get a `_`, each part is limited to 80 UTF-8 bytes, and an empty name
becomes `report` or `measurement`. The timestamp is the export's creation time
in UTC. If the folder exists, `-2`, `-3` … is appended; an existing folder is
never overwritten. An event-audio export appends `_events` to the name.

```text
<job>_<measurement>_20261124-1155Z/
    <job>_<measurement>_20261124-1155Z.pdf     the report
    <job>_<measurement>_20261124-1155Z.json    the frozen snapshot
    manifest.json                              names, sizes and SHA-256 of all files, rendering template set, language and layout
    event-audio/<point ID>/event-<clip ID>.wav and .ofmea   (only with event audio)
```

An event-audio export has no PDF and no snapshot:

```text
<job>_<measurement>_20261124-1155Z_events/
    manifest.json                              kind, Measurement ID, clips, names, sizes and SHA-256
    event-audio/<point ID>/event-<clip ID>.wav and .ofmea
```

The file names keep the base name without the collision suffix. The report ID
stays in the snapshot, the manifest and the Job journal; an event-audio export
journals its manifest under `measurement-event-audio-exported`. On macOS and Linux the
folder and its subfolders are 0755 and the files 0644; the modes are set
before the folder is published, so it is never visible with other modes.

The export is built in a hidden staging folder in the chosen directory and
published by one rename; the report and the event-audio bundle use the same
three phases and the same clip verification and hashing. Export runs in three
phases: the UI thread validates
the request and reads the snapshot from SQLite (an event-audio export reads
only the Measurement); a worker thread reads and verifies the archives, writes
and hashes the files, renders the PDF (reports only) and copies the verified
clips; the UI thread then checks that the Measurement did not
change, renames the folder and writes the journal entry. A Measurement that
changes in between fails the export with a retry message. Only one export runs
at a time. The measurement host serves a remote client with the report export
through the same asynchronous export: the client starts it, polls its state and
then downloads the finished bundle, while the host keeps answering its other
requests (see the remote report protocol in
[BUILD_AND_PERFORMANCE.md](BUILD_AND_PERFORMANCE.md#remote-report-protocol));
the event-audio export is local only. The worker phase of every export runs on one
low-priority thread, so Recording and capture are not slowed down by rendering.

### Shared design components

Analysis grids render behind measurement traces. Axis labels and cursor guides
remain in the foreground, including after palette changes.

[`qml/Design/Theme.qml`](../qml/Design/Theme.qml) is the central source of semantic
light/dark colors. Shared Basic-based controls consume these tokens while the
application's global Qt style remains unchanged. New themes are added at this
palette boundary. The Appearance dark-mode preference controls both Analysis
and Measurements; there is no other theme setting.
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
separated.

The Input level option changes **Fast/Slow time weighting**, not FFT
windowing or FFT averaging. **Moving average** weights all samples within the last
125 ms (Fast) or 1 s (Slow) equally. **Exponential Fast / Slow** progressively reduces
older samples' contribution, with time constants of 125 ms and 1 s. Its Leq uses
sample energy in the Leq integration. Measurements use exponential Fast / Slow.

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
omits peaks, Numeric Peak/Crest is unavailable.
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
exposure is unknown.

The A-weighted Raster option also shows a half-hour forecast.
It extrapolates the last minute's mean-square
energy; during the first minute it uses the available duration:

- Green: forecast below the tile's threshold (normally 99 dB), with known window history.
- Yellow: budget remains, but continuing at this level would reach/exceed the threshold.
- Red: measured energy has already reached the whole half-hour budget, even if the
  remainder were silent.
- Grey: earlier exposure or continuous input is unknown. Starting mid-window gives
  no green clearance for an unobserved part of the window.

The displayed limit and budget indication both use the Numeric tile's adjustable
warning threshold, including immediate updates when it changes. Measurement job
assessments use their saved profile rules; Numeric tile settings do
not override those rules.

The budget uses energy, not an arithmetic average of decibels. The preview shares
the Leq's per-second energy accumulation. It is an operational estimate,
not an archived DIN/IEC assessment or an alarm. Where device UTC timestamps are
unavailable, the live preview uses local packet-receipt time; archive timing quality
is not upgraded by this estimate.

The Level chart and Numeric Leq use the same source live-energy result in
exponential mode. Moving-average sources use the Fast-level
snapshot integration, normalized to the observed duration during startup.
This snapshot estimate is not a sample-continuous Leq for varying signals.

## Remote host workflow

The measurement host owns its Workspace, WorkerClient, physical inputs,
recordings and archives. Remote clients display the host's live values and
recording status and can control those same services when granted access.
Each Recording is processed and stored by the measurement host.

Only the current OpenForkMeasure protocol is accepted. UDP is discovery metadata
only; source values, workspace snapshots, commands and reports use TLS with a
pinned host certificate and a pairing secret. Plaintext connections and the
Open Sound Meter protocol are not supported.
Transport frames are bounded and uncompressed; compressed frames are rejected,
so a forged compression-size prefix cannot trigger unbounded decompression.

Start the server in Remote settings, enter its address/port on the client and
paste its pairing code. The host separately grants Measurements and generator
control; these grants apply to every paired peer. Read-only peers can observe and
export reports but cannot start/stop recordings or change generator settings.
Pairing is retained across restarts in private application storage. **Forget**
removes a client's saved pairing; the host can revoke all clients.
Changed certificates require re-pairing.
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
instance exits with code 3 instead of locking or corrupting them. Use either
the windowed application's Remote settings or the headless server for a data
directory, not both.

Select a connected host as the Measurements context, then a measurement in its
sidebar or, in compact layouts, the overview. Shared Live, Summary and
History views operate on that host's
Workspace, including preparation and guided/manual check flows.
Event-audio review and operator notes remain local to the measurement host.
Additional windows keep their host and selected measurement independent of the
main window. Connection loss, revocation or closing a
remote view does not stop host recording.
Recording start/stop requests keep their pending or unknown status across
view changes and windows. An unknown result blocks another request until an
updated worker status is available and the operator reviews it in
Live. Reviewing does not itself start or stop recording; retrying requires a
separate confirmation. A queued request is not presented as completed.
Waiting for start/stop confirmation uses the neutral progress display, not the
error label; actual failures and unknown outcomes remain visible. New captures
are queued for start before the host begins polling their recording status.
If the selected host changes before a command is confirmed, its result is
unknown: a warning remains in that measurement window until dismissed. A
guided check that may still be running also warns on a host change; check the
original host before retrying. Local archive verification
continues independently while the main window displays a remote host.
Recording and guided-check freshness uses elapsed times from the host and the
client, including the snapshot request duration, so their clocks need not agree. Missing or outdated status is not treated as current.
Stopping an active guided check stays pending until the host
worker confirms its state.

Report export transfers the original host-generated bundle, with the host's
file and folder names, to a client-selected destination, using bounded chunks
and verified file hashes. The host renders the report in the background while
the export sheet shows the exporting state; the host stays responsive, refuses a
second export while one runs with a message that it is busy and removes its copy
when the transfer ends or expires. A remote export can be cancelled from the sheet;
the host completes and journals it on its own. A name that already exists gets a
numeric suffix. Server archive paths
are not interpreted as client-local paths, and the client does not regenerate the
measurement evidence. Reports use the bundled Roboto font, so a host without
system fonts renders them like any other.

Analysis controls use host-advertised capabilities and typed property/command
allowlists. Unsupported controls are unavailable; there is no generic reflective
interface. Calibration and archive file operations remain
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
Spectrogram pause is temporary: a newly opened plot starts active.
Spectrogram history is selectable from 1 to 60 seconds (default 4 seconds).
OpenGL and Metal share timestamp-based retention, a maximum of 512 spectral
rows and the same color/mesh calculation. Longer windows group updates into
time bins using their mean linear spectral power, not a mean of dB values;
this is display-only downsampling, not recorded Leq or an archive.
Increasing the window preserves and re-bins available history; it cannot
recover already expired data. Reducing the window trims old rows.
One real row before the retention boundary is kept to interpolate the edge
without a jumping blank strip; unavailable startup history is not added.
The history control is always shown. Optional "View range" controls select
an interval within that history without changing its duration.
Pause freezes history without counting paused time on resume.
The floor is independently adjustable from -200 dB up to below the blue
color point (default -140 dB); values at or below it are transparent.
Floor and color changes recolor retained data immediately. History duration,
floor, color points and the visible axis range are saved with chart settings.

Phase Delay, Crest Factor and Nyquist are in the standard chart menu.
