# OpenForkMeasure documentation

This directory contains technical documentation maintained for the fork. It is not a website copy of the original Open Sound Meter project.

## Current documents

- [Build and performance baseline](BUILD_AND_PERFORMANCE.md)

Future standards, logging, automation, OSC, and release documentation belongs here as those features are implemented.

## Measurement profiles

The selectable procedures are defined in
[`src/measurement/profiles/catalog.json`](../src/measurement/profiles/catalog.json)
and embedded in the application, not read from the build directory or external
XML files. The catalog currently offers:

- Germany: DIN 15905-5:2022-07 audience monitoring, 99 dB(A) in clock-aligned
  half-hour blocks and a 135 dB(C) peak reference.
- Austria, **Vienna only**: Wiener Veranstaltungsgesetz section 23,
  100 dB(A) / 118 dB(C) equivalent levels in half-hour intervals. This profile
  uses clock-aligned blocks; the law itself specifies half-hour intervals.
- Custom: editable operator-defined thresholds, or recording without thresholds.

Each built-in includes its source, scope, operator instructions and limits.
It is a usable numerical monitoring procedure, not equipment certification or
automatic confirmation that all event duties have been fulfilled. The C peak
is the existing interpolated estimate. Unsuitable or missing input is not a
successful assessment. Partial start/end blocks use observed samples only:
their comparisons do not establish coverage of unrecorded event time.

**Procedure & limits...** updates the job for future preparations. Existing sessions
retain their original profile and point snapshots. Custom thresholds can be
edited in that dialog; additional saved rules not represented by the two form
fields are preserved. Built-in procedures are versioned definitions: add a new
revision rather than editing a released revision, retaining older definitions
so saved measurements remain evaluable.

**Profile library** manages reusable named custom templates. A template's version
is separate from the measurement procedure revision. Editing or deleting a
template never rewrites job or measurement snapshots; explicitly applying a
template updates only the job's future preparations. Built-in procedures remain
read-only. Recording without thresholds is supported by leaving both limits and
their rationale empty. Libraries belong to the measurement host's Workspace.

Jobs, microphone locations and measurement preparations are created in place,
without modal creation dialogs. A location has one name; equipment identification
is reused from existing points on the same source when available.

**Determine location correction** guides two 20-second A/C measurements:
monitoring location, then target location, with unchanged broadband pink noise
and PA/input gains. Noise must be started explicitly; the existing generator can
be controlled in place. Its settings/revision are checked between captures.
For external PA noise, unchanged settings are an operator confirmation, not an
automatically verified signal match. Incomplete, clipped or unstable captures
are rejected. Return the microphone to its monitoring location before applying.
Signed corrections are `target level - monitoring level`, separately for A/C.

The correction is a separate shared Measurement source setting, not the
reference-channel **Offset** used for transfer functions. It affects A/C SPL
meters, level plots and profile comparisons exactly once, but not dBFS, transfer
plots or archived raw microphone samples. **Use measured location correction**
enables/disables the measured correction without entering offsets manually.
Each recording freezes its settings; earlier measurements stay unchanged.
Applying or toggling correction creates a fresh preparation and requires its
own calibration checks.

Live and imported profile comparisons use the existing shared recording/archive
pipeline, including the same local-clock half-hour energy calculations. Missing
pre/post function checks remain explicitly missing in the protocol.

On CoreAudio, native sample host timestamps are correlated with system UTC once
per input stream. Archives label this as `host-clock-mapped-system-utc`, not an
independently verified clock. Missing host timestamps or detected wall-clock
discontinuities invalidate clock-based evidence; restarting the stream establishes
a new correlation. Archive schema 6 records this provenance and still reads older
schemas without inventing UTC for historical recordings.

### Guided calibrator checks

Use **Guided calibration / pre-check** before recording and **Guided post-check**
after archive review. The same inline assistant is available from Analysis
Measurement settings. Stop PA noise, fit and switch on the documented calibrator,
select its known reference (94/114 dB or another specified reference) and start
the timed capture. Reference level/frequency cannot be inferred from amplitude;
an applied calibration retains the selected reference for subsequent checks.
The existing pipeline measures level and stability and stops automatically.
Operator/equipment identification is taken from the preparation and capture time
from the worker, not re-entered in a dialog. Worker time is not independent clock
verification, and the nominal calibrator frequency is not a measured frequency.
Archive import retains explicit external documentation; manual external
instrument declarations are collapsed separately in the measurement history.

A saved pre-check can propose an adjustment of the existing Measurement source
gain through **Apply calibration and measure again**. Stable captures (range at
most 0.5 dB) are required. This applies source gain and starts a repeated check on
a fresh preparation; prior observations are retained. Set location correction
before the final pre-check, since applying it creates a new preparation.
Sources with active or unconfirmed captures cannot be calibrated or moved for
comparison; unrelated stages can continue recording. Post-checks
do not change gain. Captured observations are not automatically accepted as a
calibration pass or an equipment certification.

## PDF measurement protocols

The PDF starts with event, operator, procedure, recording times, per-point
results/limits and missing checks. The first available point's level chart is
included in this overview. Subsequent pages document equipment, independent
A/C audience corrections, pre/post calibrator readings and comparable
post-minus-pre deviation (without automatic drift acceptance), input quality,
and readable time-history tables. German and English use localized numbers.

Charts and tables are derived from the existing finalized energy archives:
energy-weighted Leq and maximum interpolated C peak, grouped into at least
10-second overview bins (at most about 720 bins per point). Whole archived
intervals are retained rather than inventing sample-level precision.
These overview bins are not normative profile windows. Invalid bins and gaps
are not connected in charts. Audience-profile charts apply the declared A/C
corrections once; raw microphone results remain explicitly separate.

Export re-verifies the archive digest chain against the frozen recording before
including a timeline in the JSON snapshot. A damaged or changed available archive
fails export explicitly. If the original archive is no longer available, the
PDF explicitly omits the detailed history while retaining the frozen results;
it never fabricates a plot from aggregate values.

Complete source configuration, numerical evidence, check history and event
payloads remain in `snapshot.json`, not as raw JSON pages in the PDF.
`manifest.json` binds the PDF and snapshot bytes with SHA-256. Original audio and
archives are not part of this bundle, and hashes are not digital signatures.

## Live sound-level metering

The main window switches between **Analysis** and **Measurements** without
stopping or resetting acquisition. Measurements provides an overview and
**Live / Preparation / History** for the selected measurement. The existing
analysis charts, source sidebar and properties layout are retained. Both areas
share the same semantic palette and restrained controls.
Ordinary product labels use OpenForkMeasure; About retains upstream attribution
and the compatible `.osm` format remains supported.

The default dashboard prioritizes at most three profile or microphone values.
Additional Fast/Slow values, maxima and profile details are available on demand.
Recorded values and live timelines use committed blocks from the existing
recording pipeline, not another input or independently calibrated live engine.
Status and targeted Stop remain outside the scrolling content. Missing values
are `--`; stale or disconnected data is not presented as live.

**Observe without recording** reads an existing active Measurement's exponential
Fast/Slow and sample-energy Leq. Its bounded A/C display history is retained in
memory only, with no recording request, archive or additional input. It is not
substituted for archived evidence or a validated recording peak detector.
**Observe / Stop observing** explicitly starts and stops that view's observation.
The button and status show whether it is observing or waiting for current input.
Stopping observation clears its display and leaves the underlying Analysis
source and all recordings running. Leaving the Live view stops observation.

**Live display profile** selects temporary display references from the profile
library, independently in each view. The measurement's profile remains the
default for recorded sessions. Switching display references never edits a job,
recording request or archived assessment. Only available current metrics are
compared; source-only LAeq is explicitly labelled as a one-minute value.
Missing peak, duration, profile-window or location-correction data is not
substituted or inferred, and display comparisons are not report assessments.

**History** shows only verified recordings: whole-recording levels, recorded
maxima and a navigable archive timeline. It does not offer source observation or
display-profile overrides. With no verified recording selected, it explains how
to reach History rather than showing another Live dashboard.

**Open in own window** adds an independent view of the selected measurement.
Multiple views share session-specific snapshots, errors and freshness. Closing
a view releases only its observation subscription; it does not stop recording.
Stop addresses the explicitly selected session. App exit retains the existing
active/unconfirmed-recording protection.
**Focus** hides navigation and enlarges the primary values in the same view;
Stop remains reachable and **Leave focus** restores navigation.
Drag the Measurements sidebar divider to resize it; the main-window width is
remembered. The sidebar lists all measurements. Job selection belongs to
Preparation and defines sources and the profile for future preparations, not a
filter or a change to existing measurements.
Preparation separates **Job setup** (procedure, limits and measurement points)
from **This measurement** (its frozen procedure, checks and recording actions).
Only the selected measurement is shown there; previous measurements stay in
Overview and the sidebar. Job setup is collapsed while reviewing a measurement
and can be disclosed explicitly for future preparations. Recording/live access
is the primary action above the compact per-point checks; equipment and detailed
check evidence are disclosed on demand.
When no measurements are listed, navigation stays grouped at the top while
input status and methods remain at the bottom.

**Delete** permanently removes a measurement and its level-data archives,
including associated guided-check archives in the managed worker directory.
It requires confirmation and rejects active or unconfirmed captures. Existing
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
pending preparations must first be cancelled.

After a confirmed stop, the archive is verified and imported automatically.
Failed verification remains visible with an explicit retry. Post-checks and
report export follow; the export dialog requires only language and destination,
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
enclose its peak, as identified in the returned metadata. The PDF's existing
whole-interval overview aggregation remains unchanged.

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

The Measurement level option changes **Fast/Slow time weighting**, not FFT
windowing or FFT averaging. **Moving average** weights all samples within the last
125 ms (Fast) or 1 s (Slow) equally. **Exponential Fast / Slow** progressively reduces
older samples' contribution, with time constants of 125 ms and 1 s. Its Leq uses
sample energy in the existing Leq integration.

Numeric **RMS** displays the time-weighted level: select C and Fast for LCF.
**Peak** displays the weighted sample peak within the last 125 ms (Fast) or
1 s (Slow), including with exponential RMS time weighting. It is not a
since-start maximum or a validated true-peak detector. The separate **Peak hold**
switch holds the highest displayed value until reset and adds `max` to the title.
Recorded Fast/Slow maxima and recording peak estimates retain their independent
whole-recording scope.

Remote level packets carry Fast/Slow peaks separately from RMS. If a packet
omits peaks, Numeric Peak/Crest is unavailable instead of substituting RMS.
Numeric THD+N below 1% uses permille units (0.1% = 1.0 permille); invalid input is
unavailable, not a green clearance.

Live Leq is displayed from the first samples, marked provisional until the selected
integration window is covered. Recorded full-window metrics retain their stricter
coverage requirements.

The Numeric **Leq** option is a rolling average over the selected duration, without
a clock-aligned forecast. **Leq Raster** separately displays the energy average
within the current local-clock half-hour (`:00` to `:30`, then `:30` to `:00`),
using the same accumulated sample energy. It requires exponential Fast / Slow.
When started mid-window, its value covers only the observed portion; earlier
exposure remains explicitly unknown. Raster does not support peak hold.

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

Select a connected host as the Measurements context, then a session in its
sidebar. Shared Live, Preparation and History views operate on that host's
Workspace, including preparation and guided/manual check flows.
Additional windows retain both host and selected session instead of following
another selection in the main window. Connection loss, revocation or closing a
remote view does not stop host recording.
Commands expose pending/error/completion state rather than treating a queued
request as a completed operation.

Report export transfers the original host-generated bundle to a client-selected
destination, using bounded chunks and verified file hashes. Server archive paths
are not interpreted as client-local paths, and the client does not regenerate the
measurement evidence.

Analysis controls use host-advertised capabilities and typed property/command
allowlists. Unsupported controls are unavailable rather than sent through a
generic reflective interface. Calibration and archive file operations remain
host-local. Bounded host-graph validation permits acyclic derived-source chains
but rejects self-links and indirect cycles without changing the existing link.
Supported source types include Measurement, Stored, Filter, Union, Windowing,
Standard and Equalizer. Measurement settings cover gain/polarity/delay,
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

Phase Delay, Crest Factor and Nyquist are now offered in the standard chart menu.
The experimental-features menu switch has been removed; no chart was removed.
