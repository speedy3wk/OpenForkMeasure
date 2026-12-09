# Signing and distribution

OpenForkMeasure builds on every platform without any signing credentials. The
resulting packages run, but operating systems warn about or refuse unsigned
software. Per platform, this guide covers what signing changes, what you need,
and how to configure it locally and in the GitHub Actions workflow.

Never commit certificates, keystores or passwords. Store them only in a
password manager and as [repository secrets](https://docs.github.com/actions/security-for-github-actions/security-guides/using-secrets-in-github-actions).

## Overview

| Platform | Without signing | With signing | Account / cost |
| --- | --- | --- | --- |
| macOS | Ad-hoc signed zip; Gatekeeper blocks the first launch (*Open Anyway* in System Settings → Privacy & Security) | Developer ID signed and notarized; opens normally | Apple Developer Program (yearly fee) |
| Windows | Runs; SmartScreen shows *Windows protected your PC* until the file gains reputation | Authenticode signature with publisher name | Code-signing certificate or Azure Trusted Signing |
| Android | Unsigned APK **cannot be installed** | Signed APK installs (sideloading) | None — a self-created keystore |
| iOS/iPadOS | Not installable | Ad hoc, TestFlight or App Store | Apple Developer Program |
| Linux | AppImage/Flatpak runs (no signature mechanism required here) | Optional detached GPG signature | None |

## How the CI workflow uses secrets

[`.github/workflows/build.yml`](../.github/workflows/build.yml) packages on a
tag `v*` (and then creates a **draft** GitHub release with `SHA256SUMS`) or on
a manual run with *package* enabled (workflow artifacts only). Each signing
step runs only if its secrets exist; otherwise the job adds a notice to the run
summary and continues with the unsigned package. The tag must match the
`project(... VERSION x.y.z)` in `CMakeLists.txt`, e.g. `v0.1.0`.

| Secret | Platform | Content |
| --- | --- | --- |
| `MACOS_CERTIFICATE_P12` | macOS | base64 of the exported *Developer ID Application* certificate with private key (`.p12`) |
| `MACOS_CERTIFICATE_PASSWORD` | macOS | password of that `.p12` |
| `MACOS_SIGNING_IDENTITY` | macOS | e.g. `Developer ID Application: Jane Doe (TEAMID1234)` |
| `APPLE_ID` | macOS | Apple ID e-mail used for notarization |
| `APPLE_TEAM_ID` | macOS | 10-character team ID |
| `APPLE_APP_PASSWORD` | macOS | app-specific password from [account.apple.com](https://account.apple.com) |
| `WINDOWS_CERTIFICATE_PFX` | Windows | base64 of the code-signing certificate with private key (`.pfx`) |
| `WINDOWS_CERTIFICATE_PASSWORD` | Windows | password of that `.pfx` |
| `ANDROID_KEYSTORE_BASE64` | Android | base64 of the release keystore |
| `ANDROID_KEYSTORE_ALIAS` | Android | key alias inside the keystore |
| `ANDROID_KEYSTORE_PASSWORD` | Android | keystore (store) password |
| `ANDROID_KEY_PASSWORD` | Android | key password (often the same) |

Encode files without line breaks: `base64 -i file.p12 | pbcopy` (macOS) or
`base64 -w0 file.p12` (Linux). Add them under *Settings → Secrets and
variables → Actions*, or with the GitHub CLI: `gh secret set
ANDROID_KEYSTORE_BASE64 < keystore.b64`.

## macOS: Developer ID and notarization

1. Join the Apple Developer Program. In Xcode → *Settings → Accounts →
   Manage Certificates* create a **Developer ID Application** certificate.
2. Export it from *Keychain Access* (certificate + private key) as `.p12`
   with a password.
3. Create an app-specific password for your Apple ID.

Local signing of the bundle produced by `cmake --build build --target
OpenForkMeasureDeploy` (nested code first, entitlements only on the app):

```sh
app=build/deploy/OpenForkMeasure.app
id="Developer ID Application: Jane Doe (TEAMID1234)"
find "$app/Contents" -type f \( -name '*.dylib' -o -name '*.so' \) -print0 \
  | xargs -0 codesign --force --options runtime --timestamp --sign "$id"
find "$app/Contents/Frameworks" -maxdepth 1 -name '*.framework' -print0 \
  | xargs -0 codesign --force --options runtime --timestamp --sign "$id"
codesign --force --options runtime --timestamp --entitlements info.entitlements --sign "$id" "$app"
ditto -c -k --keepParent "$app" notarize.zip
xcrun notarytool submit notarize.zip --apple-id you@example.com --team-id TEAMID1234 \
  --password app-specific-password --wait
xcrun stapler staple "$app"
spctl --assess --type execute --verbose "$app"
```

[`info.entitlements`](../info.entitlements) grants microphone access and
`com.apple.security.cs.allow-jit` for the QML engine under the hardened
runtime that notarization requires. Re-zip with `ditto -c -k --sequesterRsrc
--keepParent` after stapling.

Without an account, users open the ad-hoc signed app once via right-click →
*Open*, or System Settings → Privacy & Security → *Open Anyway*.

## Windows: Authenticode

Options, from simplest to most involved:

- **Azure Trusted Signing**: Microsoft-managed certificates, low monthly fee,
  no hardware token; requires identity validation. Use Microsoft's
  `azure/trusted-signing-action` instead of the `signtool` call in the
  workflow.
- **OV/EV certificate** from a certificate authority. Since 2023 new
  certificates are issued on hardware tokens or cloud HSMs, so an exportable
  `.pfx` (as used by the workflow secret) is only available from some
  cloud-signing providers. EV certificates get SmartScreen reputation
  immediately; OV certificates build it over time.

Local signing with a `.pfx` from a *Developer Command Prompt*:

```bat
signtool sign /fd SHA256 /td SHA256 /tr http://timestamp.digicert.com /f codesign.pfx /p PASSWORD OpenForkMeasure.exe
signtool verify /pa /v OpenForkMeasure.exe
```

The CI packages contain `OpenForkMeasure.exe`, Qt (via `windeployqt`), the
app-local MSVC runtime and OpenSSL, so no separate installation is needed. The
portable ZIP and the Inno Setup installer are built from the same folder by
`scripts/package-windows.ps1` (also `build.bat deploy`); with the secrets
present it signs both the executable and the installer.

## Android: release keystore

Create the keystore once (JDK 17 `keytool`):

```sh
keytool -genkeypair -v -keystore openforkmeasure-release.jks -alias openforkmeasure \
  -keyalg RSA -keysize 4096 -validity 10000
```

> [!CAUTION]
> Back up the keystore and both passwords. Android only accepts updates signed
> with the same key; losing it means users must uninstall to update.

Local signed build: configure with `-DQT_ANDROID_SIGN_APK=ON` and set these
environment variables for the `apk` build (read by `androiddeployqt`):

```sh
export QT_ANDROID_KEYSTORE_PATH=$PWD/openforkmeasure-release.jks
export QT_ANDROID_KEYSTORE_ALIAS=openforkmeasure
export QT_ANDROID_KEYSTORE_STORE_PASS=...
export QT_ANDROID_KEYSTORE_KEY_PASS=...
cmake --build build-android --target apk
```

Or sign an existing unsigned APK:

```sh
zipalign -p -f 4 app-unsigned.apk app-aligned.apk
apksigner sign --ks openforkmeasure-release.jks --out OpenForkMeasure.apk app-aligned.apk
apksigner verify --print-certs OpenForkMeasure.apk
```

Google Play distribution requires an Android App Bundle (`.aab`) and Play App
Signing; this project distributes APKs for sideloading only.

## iOS/iPadOS

iOS apps run only when signed with an Apple-issued certificate and a
provisioning profile, so CI only compiles (`CODE_SIGNING_ALLOWED=NO`).

1. Join the Apple Developer Program and register the bundle ID
   `io.github.speedy3wk.OpenForkMeasure` (or override it via `OFM_IOS_BUNDLE_ID`
   when testing with a personal Apple ID).
2. Configure (and optionally open or build) the Xcode project with automatic
   signing using `./build.sh`:

   ```sh
   ./build.sh ios --xcode TEAMID1234     # configure and open in Xcode
   ./build.sh ios TEAMID1234             # configure, build signed app and IPA
   # or set OFM_IOS_TEAM_ID=TEAMID1234 (and optionally OFM_IOS_BUNDLE_ID=...)
   ```

3. In `build-ios/OpenForkMeasure.xcodeproj`, run directly on a connected
   iPhone/iPad (**⌘R**), or choose *Product → Archive*, then *Distribute App*:
   **Development/Ad Hoc** for registered devices, or **TestFlight & App Store**
   for testers and the App Store.

A free Apple ID can run the app on your own device for seven days via Xcode,
without distribution.

## Linux

AppImages need no signature. To let users verify downloads, publish the
`SHA256SUMS` from the release (created automatically) and optionally sign it:

```sh
gpg --armor --detach-sign SHA256SUMS
gpg --verify SHA256SUMS.asc SHA256SUMS
```

Independently of signing, CI attaches build-provenance attestations to every
package once the repository is public; `gh attestation verify <file> -R
speedy3wk/OpenForkMeasure` checks them (see
[Build and performance](BUILD_AND_PERFORMANCE.md)).

The AppImage is built on Ubuntu 24.04 in CI and needs a Linux distribution
with at least that glibc version (2.39).
