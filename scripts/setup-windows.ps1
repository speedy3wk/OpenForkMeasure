[CmdletBinding()]
param(
    [switch]$Doctor,
    [switch]$DryRun,
    [switch]$Force
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

$QtVersion = if ($env:OFM_QT_VERSION) { $env:OFM_QT_VERSION } else { "6.12.0" }
$ProcessorArchitecture = if ($env:PROCESSOR_ARCHITEW6432) {
    $env:PROCESSOR_ARCHITEW6432
} else {
    $env:PROCESSOR_ARCHITECTURE
}
$WindowsArch = if ($env:OFM_WINDOWS_ARCH) {
    $env:OFM_WINDOWS_ARCH.ToLowerInvariant()
} elseif ($ProcessorArchitecture -eq "ARM64") {
    "arm64"
} else {
    "x64"
}
if ($WindowsArch -notin @("x64", "arm64")) {
    throw "OFM_WINDOWS_ARCH must be 'x64' or 'arm64'; found '$WindowsArch'."
}
$Architectures = @{
    x64 = @{
        AqtHost = "windows"
        Aqt = "win64_msvc2022_64"
        QtDirectory = "msvc2022_64"
        Triplet = "x64-windows"
        OpenSslSuffix = "x64"
        VsComponent = "Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
    }
    arm64 = @{
        AqtHost = "windows_arm64"
        Aqt = "win64_msvc2022_arm64"
        QtDirectory = "msvc2022_arm64"
        Triplet = "arm64-windows"
        OpenSslSuffix = "arm64"
        VsComponent = "Microsoft.VisualStudio.Component.VC.Tools.ARM64"
    }
}
$Architecture = $Architectures[$WindowsArch]
$AqtSource = if ($env:OFM_AQT_SOURCE) {
    $env:OFM_AQT_SOURCE
} else {
    "git+https://github.com/miurahr/aqtinstall.git@5a49f2b391ae8ee1d3c0dd87f8b33c1d49a4deb7"
}
$WindowsRoot = if ($env:OFM_WINDOWS_ROOT) {
    [IO.Path]::GetFullPath($env:OFM_WINDOWS_ROOT)
} else {
    Join-Path $HOME "ofm-windows"
}
$QtRoot = Join-Path $WindowsRoot "Qt"
$QtPrefix = if ($env:OFM_QT_PREFIX) {
    [IO.Path]::GetFullPath($env:OFM_QT_PREFIX)
} else {
    Join-Path $QtRoot "$QtVersion\$($Architecture.QtDirectory)"
}
$QtHostPrefix = if ($env:OFM_QT_HOST_ROOT) {
    [IO.Path]::GetFullPath($env:OFM_QT_HOST_ROOT)
} elseif ($WindowsArch -eq "arm64") {
    Join-Path $QtRoot "$QtVersion\msvc2022_64"
} else {
    $QtPrefix
}
$VcpkgRoot = if ($env:VCPKG_ROOT) {
    [IO.Path]::GetFullPath($env:VCPKG_ROOT)
} elseif ($env:VCPKG_INSTALLATION_ROOT) {
    [IO.Path]::GetFullPath($env:VCPKG_INSTALLATION_ROOT)
} else {
    Join-Path $WindowsRoot "vcpkg"
}
$OpenSslRuntimeName = "libcrypto-3-$($Architecture.OpenSslSuffix).dll"
$VcpkgOpenSslRoot = Join-Path $VcpkgRoot "installed\$($Architecture.Triplet)"
$OpenSslRoot = if (
    $env:OPENSSL_ROOT_DIR -and
    (Test-Path (Join-Path $env:OPENSSL_ROOT_DIR "bin\$OpenSslRuntimeName"))
) {
    [IO.Path]::GetFullPath($env:OPENSSL_ROOT_DIR)
} else {
    $VcpkgOpenSslRoot
}
$AqtVenv = Join-Path $WindowsRoot "aqt-venv"
$AqtExecutable = Join-Path $AqtVenv "Scripts\aqt.exe"
$VcpkgExecutable = Join-Path $VcpkgRoot "vcpkg.exe"

function Write-Step {
    param([string]$Message)
    Write-Host "==> $Message" -ForegroundColor Cyan
}

function Invoke-Native {
    param(
        [string]$FilePath,
        [string[]]$ArgumentList
    )

    if ($DryRun) {
        Write-Host "+ $FilePath $($ArgumentList -join ' ')"
        return
    }

    & $FilePath @ArgumentList
    $exitCode = $LASTEXITCODE
    if ($exitCode -ne 0) {
        throw "$FilePath exited with code $exitCode."
    }
}

function Refresh-Path {
    $machinePath = [Environment]::GetEnvironmentVariable("Path", "Machine")
    $userPath = [Environment]::GetEnvironmentVariable("Path", "User")
    $paths = @($machinePath, $userPath, $env:Path) |
        Where-Object { $_ } |
        ForEach-Object { $_ -split ";" } |
        Where-Object { $_ }
    $env:Path = (($paths | Select-Object -Unique) -join ";")
}

function Get-CommandPath {
    param([string]$Name)
    $command = Get-Command $Name -ErrorAction SilentlyContinue
    if ($command) {
        return $command.Source
    }
    return $null
}

function Get-VsWhere {
    $candidate = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $candidate) {
        return $candidate
    }
    return Get-CommandPath "vswhere.exe"
}

function Get-VisualStudio {
    $vswhere = Get-VsWhere
    if (-not $vswhere) {
        return $null
    }
    $installation = & $vswhere `
        -latest `
        -products * `
        -version "[18.0,)" `
        -requires $Architecture.VsComponent `
        -property installationPath 2>$null
    if ($LASTEXITCODE -eq 0 -and $installation) {
        return $installation.Trim()
    }
    return $null
}

function Test-Administrator {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object -TypeName Security.Principal.WindowsPrincipal -ArgumentList $identity
    return $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Test-Windows {
    return $env:OS -eq "Windows_NT"
}

function Install-WingetPackage {
    param(
        [string]$Id,
        [string]$CommandName
    )

    if ($CommandName -eq "python.exe") {
        if (Get-Python) {
            return
        }
    } elseif (Get-CommandPath $CommandName) {
        return
    }
    $winget = Get-CommandPath "winget.exe"
    if (-not $winget) {
        throw "winget is required to install $Id. Install App Installer from Microsoft Store, then rerun this script."
    }
    Write-Step "Installing $Id"
    Invoke-Native $winget @(
        "install",
        "--id", $Id,
        "--exact",
        "--source", "winget",
        "--accept-package-agreements",
        "--accept-source-agreements",
        "--silent"
    )
    Refresh-Path
}

function Get-InnoSetupCompiler {
    $candidates = @(
        $env:OFM_ISCC,
        (Get-CommandPath "ISCC.exe"),
        (Join-Path ${env:ProgramFiles(x86)} "Inno Setup 6\ISCC.exe"),
        (Join-Path $env:ProgramFiles "Inno Setup 6\ISCC.exe"),
        (Join-Path $env:LOCALAPPDATA "Programs\Inno Setup 6\ISCC.exe")
    )
    foreach ($candidate in $candidates) {
        if ($candidate -and (Test-Path $candidate)) {
            return $candidate
        }
    }
    return $null
}

function Install-VisualStudio {
    if (Get-VisualStudio) {
        return
    }
    if (-not (Test-Administrator) -and -not $DryRun) {
        throw "Visual Studio Build Tools are missing. Re-run PowerShell as Administrator once to install the C++ workload."
    }

    $installer = Join-Path $env:TEMP "vs_BuildTools_18.exe"
    if (-not (Test-Path $installer) -or $Force) {
        Write-Step "Downloading Visual Studio 2026 Build Tools"
        if (-not $DryRun) {
            Invoke-WebRequest "https://aka.ms/vs/stable/vs_buildtools.exe" `
                -OutFile $installer `
                -UseBasicParsing
        } else {
            Write-Host "+ Invoke-WebRequest https://aka.ms/vs/stable/vs_buildtools.exe"
        }
    }

    Write-Step "Installing Visual Studio C++ Build Tools"
    $arguments = @(
        "--quiet",
        "--wait",
        "--norestart",
        "--nocache",
        "--add", "Microsoft.VisualStudio.Workload.VCTools",
        "--add", $Architecture.VsComponent,
        "--includeRecommended"
    )
    if ($DryRun) {
        Write-Host "+ $installer $($arguments -join ' ')"
        return
    }
    Write-Host "+ $installer $($arguments -join ' ')"
    Wait-VisualStudioInstaller
    if (Get-VisualStudio) {
        return
    }
    $started = Get-Date
    $process = Start-Process -FilePath $installer -ArgumentList $arguments -Wait -PassThru
    # The bootstrapper may return while the Visual Studio Installer still works.
    Wait-VisualStudioInstaller
    $minutes = [math]::Round(((Get-Date) - $started).TotalMinutes, 1)
    Write-Host "Installer exit code $($process.ExitCode) after $minutes min"
    # 3010: installed, restart required.
    if (($process.ExitCode -ne 0 -and $process.ExitCode -ne 3010) -or -not (Get-VisualStudio)) {
        Write-VisualStudioDiagnostics $started
        throw "Visual Studio 2026 Build Tools with $($Architecture.VsComponent) were not installed (exit code $($process.ExitCode))."
    }
}

function Get-VisualStudioInstallerProcess {
    Get-Process -ErrorAction SilentlyContinue | Where-Object {
        $_.ProcessName -in @("vs_installer", "vs_installershell", "vs_setup_bootstrapper") -or
        $_.ProcessName -like "vs_BuildTools*" -or
        ($_.ProcessName -eq "setup" -and $_.Path -like "*\Microsoft Visual Studio\Installer\*")
    }
}

function Wait-VisualStudioInstaller {
    $started = Get-Date
    while (Get-VisualStudioInstallerProcess) {
        $minutes = [math]::Round(((Get-Date) - $started).TotalMinutes, 1)
        Write-Host "Visual Studio Installer is running; waiting ($minutes min)"
        Start-Sleep -Seconds 10
    }
}

function Write-VisualStudioDiagnostics([datetime]$Since) {
    $vswhere = Get-VsWhere
    if ($vswhere) {
        Write-Host "Visual Studio installations:"
        # Windows PowerShell 5.1 emits a JSON array as one object; assign first to enumerate it.
        $instances = & $vswhere -all -prerelease -products * -format json | Out-String | ConvertFrom-Json
        foreach ($instance in $instances) {
            Write-Host "  $($instance.productId) $($instance.installationVersion) complete=$($instance.isComplete) $($instance.installationPath)"
        }
    }
    $logs = Get-ChildItem (Join-Path $env:TEMP "dd_*.log") -ErrorAction SilentlyContinue |
        Where-Object { $_.LastWriteTime -ge $Since } |
        Sort-Object LastWriteTime
    if (-not $logs) {
        Write-Host "No Visual Studio installer logs in $env:TEMP since $Since."
    }
    foreach ($log in $logs) {
        Write-Host "== $($log.FullName)"
        Get-Content $log.FullName -Tail 30 | ForEach-Object { Write-Host "  $_" }
    }
}

function Get-Python {
    $pythonCommands = Get-Command "python.exe" -All -ErrorAction SilentlyContinue
    foreach ($pythonCommand in $pythonCommands) {
        if ($pythonCommand.Source -like "*\Microsoft\WindowsApps\python.exe") {
            continue
        }
        try {
            $version = & $pythonCommand.Source --version 2>$null
            if ($LASTEXITCODE -eq 0 -and "$version" -match "^Python 3\.") {
                return $pythonCommand.Source
            }
        } catch {
        }
    }
    $launcher = Get-Command "py.exe" -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($launcher) {
        try {
            $version = & $launcher.Source -3 --version 2>$null
            if ($LASTEXITCODE -eq 0 -and "$version" -match "^Python 3\.") {
                return $launcher.Source
            }
        } catch {
        }
    }
    return $null
}

function Invoke-Python {
    param([string[]]$ArgumentList)
    $python = Get-Python
    if (-not $python) {
        throw "Python was not found."
    }
    if ([IO.Path]::GetFileName($python).ToLowerInvariant() -eq "py.exe") {
        Invoke-Native $python (@("-3") + $ArgumentList)
    } else {
        Invoke-Native $python $ArgumentList
    }
}

function Install-Qt {
    $qtMarker = Join-Path $QtPrefix "lib\cmake\Qt6\Qt6Config.cmake"
    $hostMarker = Join-Path $QtHostPrefix "lib\cmake\Qt6\Qt6Config.cmake"
    if ((Test-Path $qtMarker) -and (Test-Path $hostMarker) -and -not $Force) {
        return
    }

    if (-not (Test-Path (Join-Path $AqtVenv "Scripts\python.exe"))) {
        Write-Step "Creating aqt virtual environment"
        if (-not $DryRun) {
            New-Item -ItemType Directory -Force $WindowsRoot | Out-Null
        }
        Invoke-Python @("-m", "venv", $AqtVenv)
    }
    $venvPython = Join-Path $AqtVenv "Scripts\python.exe"
    Write-Step "Installing pinned aqtinstall revision"
    Invoke-Native $venvPython @("-m", "pip", "install", "--upgrade", $AqtSource)
    if ($WindowsArch -eq "arm64" -and (-not (Test-Path $hostMarker) -or $Force)) {
        Write-Step "Installing Qt $QtVersion MSVC 2022 x64 host tools"
        Invoke-Native $AqtExecutable @(
            "install-qt",
            "windows",
            "desktop",
            $QtVersion,
            "win64_msvc2022_64",
            "--outputdir", $QtRoot
        )
    }
    Write-Step "Installing Qt $QtVersion MSVC 2022 $WindowsArch"
    Invoke-Native $AqtExecutable @(
        "install-qt",
        $Architecture.AqtHost,
        "desktop",
        $QtVersion,
        $Architecture.Aqt,
        "--outputdir", $QtRoot
    )
}

function Install-Vcpkg {
    if (Test-Path (Join-Path $VcpkgRoot ".git")) {
        if (-not (Get-CommandPath "git.exe")) {
            throw "Git is required for the existing vcpkg checkout at $VcpkgRoot."
        }
    } elseif (-not (Test-Path $VcpkgRoot)) {
        Write-Step "Cloning vcpkg"
        Invoke-Native (Get-CommandPath "git.exe") @("clone", "https://github.com/microsoft/vcpkg.git", $VcpkgRoot)
    } elseif (-not (Test-Path $VcpkgExecutable)) {
        throw "$VcpkgRoot exists but is not a vcpkg checkout. Set VCPKG_ROOT to a valid checkout or remove that directory."
    }

    if (-not (Test-Path $VcpkgExecutable)) {
        Write-Step "Bootstrapping vcpkg"
        Invoke-Native (Join-Path $VcpkgRoot "bootstrap-vcpkg.bat") @("-disableMetrics")
    }

    $cryptoDll = Join-Path $OpenSslRoot "bin\$OpenSslRuntimeName"
    if ((Test-Path $cryptoDll) -and -not $Force) {
        return
    }
    Write-Step "Installing OpenSSL for $WindowsArch Windows"
    Invoke-Native $VcpkgExecutable @("install", "openssl:$($Architecture.Triplet)")
}

function Get-OpenSslVersion {
    $header = Join-Path $OpenSslRoot "include\openssl\opensslv.h"
    if (-not (Test-Path $header)) {
        return $null
    }
    $match = Select-String -Path $header -Pattern '^#\s*define OPENSSL_VERSION_TEXT.*OpenSSL\s+([0-9.]+)' |
        Select-Object -First 1
    if ($match) {
        return $match.Matches[0].Groups[1].Value
    }
    return $null
}

function Test-Version {
    param(
        [string]$Actual,
        [version]$Minimum
    )
    try {
        return ([version]$Actual) -ge $Minimum
    } catch {
        return $false
    }
}

function Invoke-Doctor {
    $failed = $false
    Write-Host "Windows toolchain check" -ForegroundColor Cyan
    Write-Host "Root: $WindowsRoot"
    Write-Host "Architecture: $WindowsArch"

    if (-not (Test-Windows)) {
        throw "This script must run on Windows."
    }

    $cmake = Get-CommandPath "cmake.exe"
    if ($cmake) {
        $cmakeVersion = (& $cmake --version | Select-Object -First 1).Replace("cmake version ", "")
        $ok = Test-Version $cmakeVersion ([version]"3.24")
        Write-Host ("[{0}] CMake: {1}" -f $(if ($ok) { "ok" } else { "fail" }), $cmakeVersion)
        $failed = $failed -or -not $ok
    } else {
        Write-Host "[fail] CMake: not found"
        $failed = $true
    }

    $ninja = Get-CommandPath "ninja.exe"
    Write-Host ("[{0}] Ninja: {1}" -f $(if ($ninja) { "ok" } else { "fail" }), $(if ($ninja) { $ninja } else { "not found" }))
    $failed = $failed -or -not $ninja

    $python = Get-Python
    Write-Host ("[{0}] Python 3: {1}" -f $(if ($python) { "ok" } else { "fail" }), $(if ($python) { $python } else { "not found" }))
    $failed = $failed -or -not $python

    $vs = Get-VisualStudio
    Write-Host ("[{0}] Visual Studio C++ tools: {1}" -f $(if ($vs) { "ok" } else { "fail" }), $(if ($vs) { $vs } else { "not found" }))
    $failed = $failed -or -not $vs

    $qtMarker = Join-Path $QtPrefix "lib\cmake\Qt6\Qt6Config.cmake"
    $qtOk = Test-Path $qtMarker
    Write-Host ("[{0}] Qt {1} MSVC {2}: {3}" -f $(if ($qtOk) { "ok" } else { "fail" }), $QtVersion, $WindowsArch, $QtPrefix)
    $failed = $failed -or -not $qtOk

    if ($WindowsArch -eq "arm64") {
        $qtHostMarker = Join-Path $QtHostPrefix "lib\cmake\Qt6\Qt6Config.cmake"
        $qtHostOk = Test-Path $qtHostMarker
        Write-Host ("[{0}] Qt {1} MSVC x64 host tools: {2}" -f $(if ($qtHostOk) { "ok" } else { "fail" }), $QtVersion, $QtHostPrefix)
        $failed = $failed -or -not $qtHostOk
    }

    $openSslVersion = Get-OpenSslVersion
    $openSslOk = $openSslVersion -and (Test-Version $openSslVersion ([version]"3.5"))
    Write-Host ("[{0}] OpenSSL 3.5+: {1}" -f $(if ($openSslOk) { "ok" } else { "fail" }), $(if ($openSslVersion) { "$openSslVersion at $OpenSslRoot" } else { "not found at $OpenSslRoot" }))
    $failed = $failed -or -not $openSslOk

    $cryptoDll = Join-Path $OpenSslRoot "bin\$OpenSslRuntimeName"
    $sslDll = Join-Path $OpenSslRoot "bin\libssl-3-$($Architecture.OpenSslSuffix).dll"
    $dllsOk = (Test-Path $cryptoDll) -and (Test-Path $sslDll)
    Write-Host ("[{0}] OpenSSL runtime DLLs: {1}" -f $(if ($dllsOk) { "ok" } else { "fail" }), $(if ($dllsOk) { "found" } else { "missing" }))
    $failed = $failed -or -not $dllsOk

    $iscc = Get-InnoSetupCompiler
    Write-Host ("[{0}] Inno Setup 6 (deploy only): {1}" -f $(if ($iscc) { "ok" } else { "warn" }), $(if ($iscc) { $iscc } else { "not found" }))

    if ($failed) {
        throw "The Windows build environment is incomplete. Run 'build.bat setup' or set OFM_QT_PREFIX, VCPKG_ROOT and OPENSSL_ROOT_DIR."
    }
    Write-Host "The Windows build environment is ready." -ForegroundColor Green
}

if ($Doctor) {
    Refresh-Path
    Invoke-Doctor
    exit 0
}

if (-not (Test-Windows)) {
    throw "This script installs a native Windows build environment and must run on Windows."
}

Write-Step "Preparing native Windows MSVC $WindowsArch environment"
if ($DryRun) {
    Write-Host "Root: $WindowsRoot"
    Write-Host "Qt: $QtPrefix"
    if ($WindowsArch -eq "arm64") {
        Write-Host "Qt host tools: $QtHostPrefix"
    }
    Write-Host "OpenSSL: $OpenSslRoot"
}

Install-WingetPackage "Kitware.CMake" "cmake.exe"
Install-WingetPackage "Ninja-build.Ninja" "ninja.exe"
Install-WingetPackage "Python.Python.3.12" "python.exe"
Install-WingetPackage "Git.Git" "git.exe"
if (-not (Get-InnoSetupCompiler)) {
    Install-WingetPackage "JRSoftware.InnoSetup" "ISCC.exe"
}
Install-VisualStudio
Install-Qt
Install-Vcpkg
Refresh-Path
if (-not $DryRun) {
    Invoke-Doctor
}

Write-Host ""
Write-Host "Next steps:" -ForegroundColor Green
Write-Host "  build.bat"
Write-Host "  build.bat test"
