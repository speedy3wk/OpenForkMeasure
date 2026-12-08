<div align="center">

<img src="icons/openforkmeasure.svg" alt="OpenForkMeasure logo" width="120" height="120">

# OpenForkMeasure

**Cross-platform sound-system measurement and sound-level monitoring**

Real-time analysis for tuning PA systems, plus a documented workflow for
sound-level measurements — from calibration to PDF report.

[![Build](https://github.com/speedy3wk/OpenForkMeasure/actions/workflows/build.yml/badge.svg)](https://github.com/speedy3wk/OpenForkMeasure/actions/workflows/build.yml) [![License: GPL v3+](https://img.shields.io/badge/license-GPL--3.0--or--later-blue.svg)](LICENSE) [![Qt 6.12+](https://img.shields.io/badge/Qt-6.12%2B-41CD52?logo=qt&logoColor=white)](https://www.qt.io/) [![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus&logoColor=white)](https://en.cppreference.com/w/cpp/17) [![CMake](https://img.shields.io/badge/build-CMake-064F8C?logo=cmake&logoColor=white)](https://cmake.org/)
<br>
![macOS](https://img.shields.io/badge/macOS-000000?logo=apple&logoColor=white) ![Windows](https://img.shields.io/badge/Windows-0078D6?logo=windows&logoColor=white) ![Linux](https://img.shields.io/badge/Linux-FCC624?logo=linux&logoColor=black) ![iOS](https://img.shields.io/badge/iOS%2FiPadOS-18%2B-000000?logo=apple&logoColor=white) ![Android](https://img.shields.io/badge/Android-10%2B-3DDC84?logo=android&logoColor=white) ![Status](https://img.shields.io/badge/status-pre--release-orange)

[Features](#features) • [Platforms](#platforms) • [Build](#build-from-source) • [Documentation](#documentation) • [Contributing](#contributing) • [License](#credits-and-license)

</div>

---

OpenForkMeasure is an independent fork of
[Open Sound Meter](https://github.com/psmokotnin/osm) by Pavel Smokotnin.
It keeps the dual-channel FFT analyzer and extends the same audio and DSP
pipeline with jobs, guided calibration checks, background recording, live
monitoring against legal limits, event review and verifiable reports.

> [!NOTE]
> OpenForkMeasure is under active development.
> [Download the development preview](https://github.com/speedy3wk/OpenForkMeasure/releases/tag/v0.1.0-dev.1), 
> [build it from source](#build-from-source).

<div align="center">

<table>
<tr>
<td align="center" width="50%">
<a href="docs/images/analysis.png">
  <img src="docs/images/analysis.png" alt="OpenForkMeasure analysis view with spectrum, spectrogram, level history and piano keyboard" width="460">
</a>
<br>
<sub>Analysis: spectrum with piano keyboard, spectrogram, level history and live meters.</sub>
</td>
<td align="center" width="50%">
<a href="docs/images/measurement.png">
  <img src="docs/images/measurement.png" alt="OpenForkMeasure measurements view with recorded levels, numeric meters and timeline" width="460">
</a>
<br>
<sub>Measurements: recorded levels, numeric meters and timeline with limits.</sub>
</td>
</tr>
</table>

<sub>Click an image to enlarge.</sub>

</div>

## Features

<table>
<tr>
<td width="50%" valign="top">

### 🎛️ Analysis — tune sound systems

- **Dual-channel FFT**: spectrum/RTA, transfer magnitude and phase, impulse
  and step response, coherence, group and phase delay, crest factor, Nyquist,
  spectrogram and level
- **Layouts**: split, drag and resize charts; save, update and rename view
  presets
- **Traces**: stored traces, vector/linear/dB/power averages, filters,
  equalizers, windowing, groups and reference lines; favorites and protection
- **Generator**: pink, white, brown, music and burst noise, sine, sweep, sine
  burst and MLS+; octave steps, multi-channel routing with even-channel
  polarity inversion
- **Auto Shot**: level check, transfer capture, delay finder, top/sub
  alignment, delay speaker, spatial average and EQ proposal
- **Calibration**: microphone response file, 94/114 dB quick alignment, guided
  calibrator check and system input volume tracking
- Target trace with EQ points, piano keyboard with historical temperaments,
  frequency/period/wavelength calculator

</td>
<td width="50%" valign="top">

### 📋 Measurements — document sound levels

- **Jobs, points and frozen recordings**: each preparation keeps its own
  profile and point snapshot
- **21 built-in profiles**: audience limits (DIN 15905-5, Vienna, WHO,
  Switzerland, France, Flanders, Netherlands, UK, Italy, Sweden) and
  occupational limits (NIOSH, OSHA, EU 2003/10/EC, Brazil, Chile, Argentina),
  plus custom templates and threshold-free recording
- **Live A/C/Z levels**: Fast/Slow, Leq, rolling windows, clock-aligned
  raster with budget forecast, peak and LCpeak, LEX,8h, LAE, dose/TWA
- **Guided checks**: pre/post calibrator checks, third-octave location
  correction for every weighting curve, gain adjustment with repeated check
- **Recording**: background capture into checksummed archives with a
  per-measurement audio budget, automatic verification and import
- **Live/History layouts**: Timeline and Numeric panels with the same meters
  as Analysis, profile values first, a standard layout per profile, separate
  windows per measurement
- **Events**: opt-in clips around limit exceedances, operator notes, verified
  local playback on a confirmed headphone output and event-audio export
- **Reports**: PDF in English, German, Dutch, French, Italian, Swedish, Spanish
  and Portuguese, with JSON evidence and a SHA-256 manifest

</td>
</tr>
<tr>
<td colspan="2" valign="top">

### 🌐 Everywhere

**Remote control** between computers over TLS with persistent pairing and
separately granted permissions, also as a **headless server** (`--headless`) ·
**light and dark mode** · **platform-native menus** with **configurable
keyboard shortcuts** (*Help → Keyboard Shortcuts*) ·
opens Open Fork Measure `.ofm` and Open Sound Meter `.osm` projects · imports transfer and impulse data
(TXT, CAL, CSV, FRD, WAV, OSM)

</td>
</tr>
</table>

## Planned Features
- **Web Remote**
- **Planned Measurements**
- **Optimize tablet/touch performance**
- **Theme Designer**
- **Report Designer**
- **More Chart types**
- **Export FIR Filter**
- **Linux PipeWire support**


## Platforms

| Platform | Audio | Graphics |
| --- | --- | --- |
| macOS | CoreAudio | Metal (default), OpenGL |
| Windows | WASAPI, optional ASIO | OpenGL |
| Linux | ALSA | OpenGL |
| iOS / iPadOS 18+ | AudioSession | Metal |
| Android 10+ (landscape) | Oboe / AAudio | OpenGL |

macOS on Apple Silicon is validated regularly. The other platforms are
supported by the build system; real Android devices and most audio interfaces
are untested.
All platforms share one QML interface, laid out for tablet and desktop
screens; on mobile devices it honors the safe-area insets.

## Build from source

**Requirements:** CMake 3.24+, Ninja, a C++17 compiler, Qt 6.12+ (Quick,
Quick Controls, Quick Effects, Linguist tools) and OpenSSL 3.5+.

```sh
# macOS (Homebrew)
brew install cmake ninja qtbase qtdeclarative qttools openssl

# macOS or Linux: build for this computer
./build.sh

# Optional platform builds
./build.sh macos opengl   # macOS OpenGL instead of the default Metal
./build.sh ios            # macOS only; unsigned iOS app and IPA
./build.sh android        # macOS or Linux x86_64; arm64 APK
./build.sh test
./build.sh deploy         # packages for this computer (macOS ZIP; Linux AppImage and Flatpak)

# Native Ubuntu setup (one time)
scripts/setup-linux.sh
scripts/setup-linux.sh --doctor
./build.sh linux
./build.sh deploy

# Windows Command Prompt (one-time bootstrap)
build.bat setup
build.bat doctor
build.bat
build.bat deploy
```

The iOS build requires Xcode. `scripts/setup-cross.sh` installs the Qt kits,
Android SDK/NDK and OpenSSL builds for the macOS, iOS and Android builds on
macOS, and for the Android build on Linux x86_64; `build.sh` checks for them
before building. See the [developer guide](docs/DEVELOPMENT.md)
for setup and Windows, Linux, iOS, Android and OpenSSL details.

## Standards

The sound level processing meets the class 1 requirements of IEC 61672-1:2013
for frequency and time weighting, Leq, SEL, maxima and LCpeak. Every build
verifies this with the [IEC conformance tests](docs/IEC_CONFORMANCE.md).

## Documentation

| Document | Contents |
| --- | --- |
| [User documentation](docs/README.md) | Features, measurement profiles and their limits |
| [Developer guide](docs/DEVELOPMENT.md) | Build, tests, architecture and conventions |
| [Build matrix and performance](docs/BUILD_AND_PERFORMANCE.md) | Platforms, CI and performance notes |
| [Signing and distribution](docs/SIGNING.md) | Code signing, notarization and release packages per platform |
| [Test coverage](tests/README.md) | What the regression suite verifies |

## Contributing

Issues and pull requests are welcome. Please read [CONTRIBUTING](CONTRIBUTING)
and the [developer guide](docs/DEVELOPMENT.md) first. The build must stay free
of compiler and QML lint warnings.

## Credits and license

OpenForkMeasure builds on [Open Sound Meter](https://github.com/psmokotnin/osm)
by **Pavel Smokotnin**. Fork maintained by **[speedy3wk](https://github.com/speedy3wk)**.

Licensed under [GPL-3.0-or-later](LICENSE). Original copyright notices are
retained in the source files.
