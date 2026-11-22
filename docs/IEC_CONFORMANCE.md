# IEC conformance tests

`tst_iec` (`tests/tst_iec.cpp`, CTest name `iec`) verifies the sound level
pipeline against the requirements of IEC 61672-1:2013 that software can meet, and
against independent reference data. It runs in about ten seconds.

**What this is not.** The test covers the signal processing from calibrated
samples to levels. It does not cover microphone, preamplifier, converter,
acoustic or environmental requirements, and it replaces neither pattern
evaluation (IEC 61672-2) nor periodic verification (IEC 61672-3) of an
instrument. The application makes no class or type-approval claim; the test
shows that a measurement chain with a suitable microphone *could* be verified,
and it guards the numerical accuracy of the software against regressions.

## What is tested

| Requirement | Test | Reference | Limit used |
|---|---|---|---|
| A, C and Z frequency weighting at the 34 nominal frequencies 10 Hz-20 kHz, at 16 to 192 kHz (below 44.1 kHz up to 0.44 of the rate, otherwise below Nyquist) | `frequencyWeightingMeetsClass1` | Table 3 design goals and class 1 limits, tested at the exact 1/3-octave frequencies | Class 1 and class 2 limits without subtracting a measurement uncertainty; Z within 0.01 dB; additionally within 0.05 dB of the exact analogue response up to 64 kHz and 0.02 dB above |
| Analytic weighting magnitude used to derive location corrections, against the digital filter at the Table 3 frequencies, 48 kHz | `analyticWeightingMatchesTheDigitalFilter` | Table 3 analogue responses for A and C; the same analogue definition for B, which has no Table 3 row | 1e-9 dB against the analogue response, 0.06 dB against the digital filter |
| 1 kHz calibration and level linearity (-6 to -120 dBFS rms) of Leq, LAF and LAS | `steadyLevelIsLinearAndCalibrated` | 20 uPa reference, 94 dB at 1 Pa | 0.02 dB |
| F and S time constants and decay rates | `timeWeightingDecaysAtTheTimeConstantRate` | 10 log10(e) / tau | 0.05 dB/s (F), 0.01 dB/s (S) |
| Toneburst response: LAFmax - LA, LASmax - LA and LAE - LA of 4 kHz bursts of 1000 ms to 0.25 ms (F and E: 12 durations, S: 9), A, C and Z weighting, 44.1, 48 and 96 kHz, 8 sub-sample burst positions | `toneburstResponseMeetsClass1Limits` | Table 4 reference responses and class 1 limits | Class 1 and class 2 limits; the worst case uses 12 % of its class 1 limit |
| Toneburst maxima and Leq of Z-weighted bursts against an independent exponential-averaging reference | `toneBurstResponseMatchesReference` | Computed independently; closed form 10 log10(1 - exp(-T/tau)) for bursts of 200 ms and longer | 0.002 dB (LFmax, LSmax), 0.001 dB (Leq) |
| C and Z against A, and S and time-averaged level against F, at 1 kHz | `weightingsAndTimeWeightingsAgreeAtOneKilohertz` | Limits 0.2 dB and 0.1 dB of the standard | Same limits |
| Leq, SEL, LFmax, LSmax and the final F and S levels of a modulated multi-tone signal in the detector (recording), the live Meter and Leq engines, and the archive written by the block energy writer | `complexSignalMatchesReferenceInEveryEngine` | Independent computation on bit-identical float32 samples | 0.0005 dB (Leq, SEL), 0.002 dB (time weighting); recorded A and C levels equal the single detector run to 1e-6 dB |
| 1-minute and 5-minute rolling A-Leq: current value and full-window maximum | `rollingLeqMatchesDirectWindowSums` | Brute-force window sums over the A-weighted samples; windows end at whole seconds | 1e-6 dB, maximum from exact windows |
| NIOSH, OSHA PEL, OSHA HCA and NR-15 dose of a steady 1 kHz tone through A weighting and the Slow response | `occupationalDosesMatchReference` | The definitions of [NORMS.md](NORMS.md) integrated over an independent Slow-weighted level | 0.6 % (the A filter is within 0.02 dB at 1 kHz) |

Covered by other suites, not repeated here:

- LCpeak for one-cycle and half-cycle tone bursts against the Table 5 reference
  differences and class 1 limits at 44.1, 48 and 96 kHz (`tst_zleveldetector`);
  the values there agree with Table 5 of the reference package.
- Dose, TWA and Lex,8h formulas and the OSHA table (`tst_dosecalculator`),
  partitioning, resets, gaps and recovery (`tst_zleveldetector`,
  `tst_blockenergywriter`, `tst_timeseriesarchive`).

## Not covered

- Impulse (I) time weighting is not provided.
- The moving-average level response (`Meter::RollingWindow`) is not an IEC time
  weighting and is excluded; the default is the exponential response.
- Repeated tonebursts and the decay-rate limits of the standard: the reference
  package holds no tolerance for them; the decay rate is checked against its
  exact value.
- The level-linearity limit of the standard (0.8 dB, class 1) is far wider than
  the 0.02 dB used here.
- Level range, self-noise, overload indication at instrument level, stability,
  environmental and electromagnetic requirements depend on the hardware.
- Octave and third-octave band filters (IEC 61260-1): the spectrum is an FFT,
  there is no filter bank.

## Reference data and its limits

[`tests/iecreference.h`](../tests/iecreference.h) is generated by
[`tests/tools/iec_reference.py`](../tests/tools/iec_reference.py) and checked in;
the build needs neither Python nor the packages.

- Tables 3, 4 and 5 and the 1 kHz limits come from the Python package
  `phonometry` (version 4), whose conformance report checks them against the
  printed standard (BS EN 61672-1:2013) in its own CI. We rely on that
  transcription and did not compare it with the standard text ourselves. Two
  independent confirmations exist: the Table 5 values equal those our LCpeak
  test took from the standard earlier, and the Table 3 design goals agree with
  the closed formulas of IEC 61672-1 Annex E within 0.06 dB (asserted by the
  generator).
- Time weighting, Leq and SEL references come from `phonometry` / `PyOctaveBand`
  (exponential averaging of the squared signal, 10 log10 of the mean square).
  Neither package is certified; they serve as an independent implementation.
- The dose reference uses the criterion level, criterion duration, exchange
  rate and threshold of each profile from [NORMS.md](NORMS.md), not the table in
  `src/math/dose.h`.

Regenerate after changing the signals or the data:

```sh
python3 -m venv /tmp/iecv && /tmp/iecv/bin/pip install "phonometry>=4" numpy
/tmp/iecv/bin/python tests/tools/iec_reference.py > tests/iecreference.h
```

The signals are defined twice, in the generator and in `tst_iec.cpp`; change
both together (the burst length is rounded half up in both).

## Findings

- All Table 3 frequencies pass the class 1 limits (and so class 2, whose limits
  contain class 1) for A, C and Z at 44.1 to 192 kHz; the generator asserts the
  containment. At 16, 22.05 and 32 kHz the frequencies up to 0.44 of the rate
  pass as well.
- The deviation from the exact analogue response is at most 0.034 dB at
  44.1 kHz, 0.035 dB at 48 kHz and below 0.01 dB from 96 kHz. Before the
  low-pass refit (two identical sections, matched at three points) it was 0.34 dB
  at 44.1 kHz and 0.16 dB at 48 kHz; see
  [BUILD_AND_PERFORMANCE.md](BUILD_AND_PERFORMANCE.md#shared-frequency-weighting).
