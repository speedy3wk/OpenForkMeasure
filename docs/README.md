# OpenForkMeasure documentation

This directory contains technical documentation maintained for the fork. It is not a website copy of the original Open Sound Meter project.

## Current documents

- [Build and performance baseline](BUILD_AND_PERFORMANCE.md)

Future standards, logging, automation, OSC, and release documentation belongs here as those features are implemented.

## Live sound-level metering

The Measurement level option changes **Fast/Slow time weighting**, not FFT
windowing or FFT averaging. **Moving average** weights all samples within the last
125 ms (Fast) or 1 s (Slow) equally. **Exponential Fast / Slow** progressively reduces
older samples' contribution, with time constants of 125 ms and 1 s. Its Leq uses
sample energy in the existing Leq integration.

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
