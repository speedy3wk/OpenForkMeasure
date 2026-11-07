# Tests

The current suite freezes existing, standards-independent DSP behavior before the standards and logging work begins.

Covered behavior:

- Leq constant-level and energetic averaging
- Z-weighting pass-through
- A- and C-weighting response points at 48 kHz
- RMS, peak, and rolling-window metering
- Weighting and meter name mappings
- Calibration CSV/TSV parsing, sorting, clamping, and interpolation
- Remote TCP frame headers
- Qt metatype normalization for standard and custom remote values
- Shared dropdown selection visibility and text contrast in light/dark themes,
  with string and named-role models and real mouse selection after rendering

These checks are regression baselines, not a statement of DIN or IEC certification.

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
