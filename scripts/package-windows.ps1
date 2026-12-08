[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$BuildDir,
    [Parameter(Mandatory)][string]$OutputDir,
    [Parameter(Mandatory)][ValidateSet("x64", "arm64")][string]$Arch,
    [string]$Version
)

# Creates the portable ZIP and the Inno Setup installer from one windeployqt
# folder. Used by `build.bat deploy` and the CI workflow. Signs the executable
# and installer when WINDOWS_CERTIFICATE_PFX (base64 .pfx) is set.

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

$Repo = Split-Path -Parent $PSScriptRoot
$BuildDir = [IO.Path]::GetFullPath($BuildDir)
$OutputDir = [IO.Path]::GetFullPath($OutputDir)

function Invoke-Native {
    param([string]$FilePath, [string[]]$ArgumentList)
    & $FilePath @ArgumentList
    if ($LASTEXITCODE -ne 0) {
        throw "$FilePath exited with code $LASTEXITCODE."
    }
}

function Find-InnoSetupCompiler {
    $candidates = @(
        $env:OFM_ISCC,
        (Get-Command "ISCC.exe" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source -First 1),
        (Join-Path ${env:ProgramFiles(x86)} "Inno Setup 6\ISCC.exe"),
        (Join-Path $env:ProgramFiles "Inno Setup 6\ISCC.exe"),
        (Join-Path $env:LOCALAPPDATA "Programs\Inno Setup 6\ISCC.exe")
    )
    foreach ($candidate in $candidates) {
        if ($candidate -and (Test-Path $candidate)) {
            return $candidate
        }
    }
    throw "Inno Setup 6 (ISCC.exe) was not found. Run 'build.bat setup' or set OFM_ISCC."
}

function Invoke-Sign {
    param([string[]]$Files)
    if (-not $env:WINDOWS_CERTIFICATE_PFX) {
        return
    }
    $pfx = Join-Path ([IO.Path]::GetTempPath()) "ofm-codesign-$PID.pfx"
    [IO.File]::WriteAllBytes($pfx, [Convert]::FromBase64String($env:WINDOWS_CERTIFICATE_PFX))
    try {
        Invoke-Native "signtool" (@(
            "sign", "/fd", "SHA256", "/td", "SHA256",
            "/tr", "http://timestamp.digicert.com",
            "/f", $pfx, "/p", $env:WINDOWS_CERTIFICATE_PASSWORD
        ) + $Files)
    } finally {
        Remove-Item -Force $pfx
    }
}

$executable = Join-Path $BuildDir "OpenForkMeasure.exe"
if (-not (Test-Path $executable)) {
    throw "Windows application not found at $executable. Build it first."
}
$numericVersion = (Select-String -Path (Join-Path $Repo "CMakeLists.txt") `
    -Pattern '^project\(OpenForkMeasure VERSION ([0-9.]+)').Matches[0].Groups[1].Value
if (-not $Version) {
    $Version = if ($env:OFM_PACKAGE_VERSION) { $env:OFM_PACKAGE_VERSION } else { $numericVersion }
}
if (-not $env:VCToolsRedistDir) {
    throw "VCToolsRedistDir is not set. Run from a Visual Studio developer environment."
}
if (-not $env:OPENSSL_ROOT_DIR) {
    throw "OPENSSL_ROOT_DIR is not set."
}
$iscc = Find-InnoSetupCompiler
$crtDirectories = @(Get-ChildItem -LiteralPath (Join-Path $env:VCToolsRedistDir $Arch) `
    -Directory -Filter "Microsoft.VC*.CRT")
if ($crtDirectories.Count -ne 1) {
    throw "Expected one MSVC CRT directory for $Arch under $env:VCToolsRedistDir; found $($crtDirectories.Count)."
}
$crtDirectory = $crtDirectories[0].FullName
foreach ($name in @("msvcp140.dll", "vcruntime140.dll")) {
    if (-not (Test-Path -LiteralPath (Join-Path $crtDirectory $name))) {
        throw "MSVC runtime library is missing: $crtDirectory\$name"
    }
}

$baseName = "OpenForkMeasure-$Version-windows-$Arch"
$app = Join-Path $OutputDir "OpenForkMeasure"
New-Item -ItemType Directory -Force $OutputDir | Out-Null
if (Test-Path $app) {
    Remove-Item -Recurse -Force $app
}
New-Item -ItemType Directory -Force $app | Out-Null

Copy-Item $executable $app
Invoke-Native "windeployqt" @(
    "--release", "--no-compiler-runtime",
    "--qmldir", (Join-Path $Repo "qml"),
    (Join-Path $app "OpenForkMeasure.exe")
)
# App-local MSVC runtime, so no separate VC++ redistributable install is needed.
Copy-Item (Join-Path $crtDirectory "*.dll") $app
foreach ($name in @("libssl-3-$Arch.dll", "libcrypto-3-$Arch.dll")) {
    Copy-Item (Join-Path $env:OPENSSL_ROOT_DIR "bin\$name") $app
}
$license = (Select-String -Path (Join-Path $BuildDir "CMakeCache.txt") `
    -Pattern '^OPENFORKMEASURE_OPENSSL_LICENSE:FILEPATH=(.+)$').Matches[0].Groups[1].Value
New-Item -ItemType Directory -Force (Join-Path $app "licenses\OpenSSL") | Out-Null
Copy-Item $license (Join-Path $app "licenses\OpenSSL\")

if ($env:WINDOWS_CERTIFICATE_PFX) {
    Invoke-Sign @((Join-Path $app "OpenForkMeasure.exe"))
} else {
    Write-Host "Not Authenticode-signed (WINDOWS_CERTIFICATE_PFX is not set); SmartScreen will warn. See docs/SIGNING.md."
}

$zip = Join-Path $OutputDir "$baseName.zip"
Remove-Item -Force -ErrorAction SilentlyContinue $zip
Compress-Archive -Path $app -DestinationPath $zip

Invoke-Native $iscc @(
    "/Q",
    "/DAppVersion=$Version",
    "/DNumericVersion=$numericVersion",
    "/DArch=$Arch",
    "/DAppSource=$app",
    "/DOutputDir=$OutputDir",
    "/DOutputBaseFilename=$baseName-setup",
    (Join-Path $Repo "windows\OpenForkMeasure.iss")
)
$installer = Join-Path $OutputDir "$baseName-setup.exe"
Invoke-Sign @($installer)

Remove-Item -Recurse -Force $app
Write-Host "Windows ZIP: $zip"
Write-Host "Windows installer: $installer"
