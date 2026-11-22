<div align="center">

<img src="icons/openforkmeasure.svg" alt="OpenForkMeasure logo" width="120" height="120">

# OpenForkMeasure

**Cross-platform sound-system measurement and sound-level monitoring**

Real-time analysis for tuning PA systems, plus a documented workflow for
sound-level measurements — from calibration to PDF report.

[![Build](https://github.com/speedy3wk/OpenForkMeasure/actions/workflows/build.yml/badge.svg)](https://github.com/speedy3wk/OpenForkMeasure/actions/workflows/build.yml) [![License: GPL v3+](https://img.shields.io/badge/license-GPL--3.0--or--later-blue.svg)](LICENSE) [![Qt 6.8+](https://img.shields.io/badge/Qt-6.8%2B-41CD52?logo=qt&logoColor=white)](https://www.qt.io/) [![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus&logoColor=white)](https://en.cppreference.com/w/cpp/17) [![CMake](https://img.shields.io/badge/build-CMake-064F8C?logo=cmake&logoColor=white)](https://cmake.org/)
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
> OpenForkMeasure is under active development. There are no binary releases
> yet — [build it from source](#build-from-source).

<div align="center">

<a href="docs/images/analysis.png">
  <img src="docs/images/analysis.png" alt="OpenForkMeasure analysis view with spectrum, spectrogram, level history and piano keyboard" width="620">
</a>

<sub>Analysis view: spectrum with piano keyboard, spectrogram, level history and live meters. Click to enlarge.</sub>

</div>

## Features

<table>
<tr>
<td width="50%" valign="top">

### 🎛️ Analysis — tune sound systems

- Real-time **dual-channel FFT**: spectrum/RTA, transfer magnitude and phase,
  impulse and step response, coherence, group and phase delay, spectrogram,
  crest factor, Nyquist and level
- **Flexible layouts**: split, drag and resize charts; save view presets
- **Sources**: stored traces, vector/power/dB averages, filters, equalizers,
  windowing, groups (drag & drop, also onto charts and meters) and reference lines
- **Generator**: pink, white and brown noise, sine, sweeps, bursts, MLS and more;
  octave steps for sine frequency
- **Auto Shot** assistants: level check, transfer capture, delay finder,
  top/sub alignment, delay speakers, spatial averaging, EQ proposals
- **Calibration** with microphone response files and 94/114 dB calibrators
- Apply the detected delay with one click; reset it to zero beside the delay field
- Piano keyboard overlay for musical frequency reference, with historical temperaments

</td>
<td width="50%" valign="top">

### 📋 Measurements — document sound levels

- **Jobs, points and frozen recordings** for traceable measurements
- **Built-in procedures**: audience limits of Germany (DIN 15905-5), Vienna,
  WHO, Switzerland, France, Flanders, the Netherlands, the UK, Italy and Sweden
  (with children's variants) and occupational limits of NIOSH, OSHA, EU
  2003/10/EC, Brazil, Chile and Argentina — plus custom templates
- **Live A/C/Z levels**: Fast/Slow, Leq, peak and half-hour budget forecast
- **Guided calibrator checks** before and after, plus location correction;
  a calibration applies app-wide while the input chain is unchanged, and
  changes of the system input volume are documented in the report
- **Background recording** into checksummed, verified archives
- A shared header status shows live input and recordings; an unused worker
  closes after a confirmed application exit
- **Live/History layouts**: arrange Timeline and Numeric panels with the same
  level meters as Analysis (Live also offers Spectrum and Spectrogram of the
  measured source); profile values are offered first and marked `●`,
  everything stays configurable; practical factory layouts per profile,
  auto-saved like Analysis and resettable; profile values in a compact strip;
  History shows frozen archive readouts. Silence is `-inf`; interrupted
  timeline buckets are not presented as valid levels; the timeline shows the
  profile's curves (LAeq 30 min with block bounds and remaining budget, LEX,
  LAE, TWA, maxima, LCpeak, LC−LA; Analysis and Live without recording show the
  running values since start/reset, including dose/TWA) with their
  limits, a clickable legend, cursor
  readout, hatched gaps and optional exceedance highlighting
- **Event clips** around limit exceedances and timestamped operator notes
- **PDF reports** (English/German) with JSON evidence and SHA-256 manifest
- Separate windows per measurement and collapsible sidebars for large readings

</td>
</tr>
<tr>
<td colspan="2" valign="top">

### 🌐 Everywhere

**Remote control** between computers over TLS with persistent pairing and
separately granted permissions, also as a **headless server** (`--headless`) ·
**light and dark mode** · **platform-native menus** with **configurable
keyboard shortcuts** (*Help → Keyboard Shortcuts*) ·
opens Open Fork Meter `.ofm` projects · imports transfer and impulse data
(TXT, CSV, WAV)

</td>
</tr>
</table>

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
have not been tested yet.

## Build from source

**Requirements:** CMake 3.24+, Ninja, a C++17 compiler, Qt 6.8+ (Quick,
Quick Controls, Quick Effects) and OpenSSL 3.5+.

```sh
# macOS (Homebrew)
brew install cmake ninja qtbase qtdeclarative openssl

# macOS or Linux: build for this computer
./build.sh

# Optional platform builds
./build.sh macos opengl   # macOS OpenGL instead of the default Metal
./build.sh ios            # macOS only; unsigned iOS app
./build.sh android        # macOS or Linux; arm64 APK
./build.sh test

# Windows Command Prompt
build.bat
```

The iOS build requires Xcode. iOS and Android cross-builds also require their
preinstalled Qt kits, SDKs and OpenSSL libraries; the scripts check for them
but do not download toolchains. See the [developer guide](docs/DEVELOPMENT.md)
for setup and Windows, Linux, iOS, Android and OpenSSL details.

## Limitations

> [!IMPORTANT]
> OpenForkMeasure aims to process measurements correctly and reproducibly, and
> its tests check that processing. It does **not** certify your microphone,
> audio interface or measurement chain, and it is not a certified IEC 61672
> sound level meter. Reports list the equipment used and the limits of each
> procedure.

## Documentation

| Document | Contents |
| --- | --- |
| [User documentation](docs/README.md) | Features, measurement procedures and their limits |
| [Developer guide](docs/DEVELOPMENT.md) | Build, tests, architecture and conventions |
| [Build matrix and performance](docs/BUILD_AND_PERFORMANCE.md) | Platforms, CI and performance notes |
| [Signing and distribution](docs/SIGNING.md) | Code signing, notarization and release packages per platform |
| [Test coverage](tests/README.md) | What the regression suite verifies |

## Contributing

Issues and pull requests are welcome. Please read [CONTRIBUTING](CONTRIBUTING)
and the [developer guide](docs/DEVELOPMENT.md) first — the build must stay free
of compiler and QML lint warnings.

## Credits and license

OpenForkMeasure builds on [Open Sound Meter](https://github.com/psmokotnin/osm)
by **Pavel Smokotnin**. Fork maintained by **[speedy3wk](https://github.com/speedy3wk)**.

Licensed under [GPL-3.0-or-later](LICENSE). Original copyright notices are
retained in the source files.
