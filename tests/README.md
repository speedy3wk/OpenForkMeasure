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

These checks are regression baselines, not a statement of DIN or IEC certification.

Build and run through the main CMake project:

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

