@echo off
setlocal
cd /d "%~dp0"

set "mode=%~1"
if not defined mode set "mode=local"
set "OFM_RELEASE="

if /i "%mode%"=="help" goto help
if /i "%mode%"=="-h" goto help
if /i "%mode%"=="--help" goto help
if /i "%mode%"=="clean" goto clean
if /i "%mode%"=="setup" goto setup
if /i "%mode%"=="doctor" goto doctor
if /i "%mode%"=="local" goto build_command
if /i "%mode%"=="windows" goto build_command
if /i "%mode%"=="test" goto test
if /i "%mode%"=="deploy" goto deploy

echo Unsupported command: %mode% 1>&2
goto help_error

:prepare
call :setpaths
if errorlevel 1 exit /b %errorlevel%

set "VS_INSTALL="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires %OFM_VS_COMPONENT% -property installationPath`) do set "VS_INSTALL=%%I"
)
if not defined VS_INSTALL (
    echo Visual Studio 2022 C++ Build Tools were not found. 1>&2
    echo Run "build.bat setup" or install the Desktop development with C++ workload. 1>&2
    exit /b 1
)
call "%VS_INSTALL%\Common7\Tools\VsDevCmd.bat" -no_logo -arch=%OFM_VS_TARGET_ARCH% -host_arch=%OFM_VS_HOST_ARCH% >nul
if errorlevel 1 (
    echo Could not initialize the Visual Studio developer environment. 1>&2
    exit /b 1
)
exit /b 0

:setpaths
if not defined OFM_WINDOWS_ROOT set "OFM_WINDOWS_ROOT=%USERPROFILE%\ofm-windows"
if not defined OFM_QT_VERSION set "OFM_QT_VERSION=6.12.0"
if not defined OFM_WINDOWS_ARCH (
    if /i "%PROCESSOR_ARCHITEW6432%"=="ARM64" (
        set "OFM_WINDOWS_ARCH=arm64"
    ) else if /i "%PROCESSOR_ARCHITECTURE%"=="ARM64" (
        set "OFM_WINDOWS_ARCH=arm64"
    ) else (
        set "OFM_WINDOWS_ARCH=x64"
    )
)
if /i "%OFM_WINDOWS_ARCH%"=="arm64" (
    set "OFM_QT_DIRECTORY=msvc2022_arm64"
    set "OFM_VCPKG_TRIPLET=arm64-windows"
    set "OFM_OPENSSL_RUNTIME=libcrypto-3-arm64.dll"
    set "OFM_CMAKE_PRESET=windows-arm64"
    if not defined OFM_QT_HOST_ROOT set "OFM_QT_HOST_ROOT=%OFM_WINDOWS_ROOT%\Qt\%OFM_QT_VERSION%\msvc2022_64"
    set "OFM_VS_COMPONENT=Microsoft.VisualStudio.Component.VC.Tools.ARM64"
    set "OFM_VS_TARGET_ARCH=arm64"
) else if /i "%OFM_WINDOWS_ARCH%"=="x64" (
    set "OFM_QT_DIRECTORY=msvc2022_64"
    set "OFM_VCPKG_TRIPLET=x64-windows"
    set "OFM_OPENSSL_RUNTIME=libcrypto-3-x64.dll"
    set "OFM_CMAKE_PRESET=windows-x64"
    set "OFM_VS_COMPONENT=Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
    set "OFM_VS_TARGET_ARCH=x64"
) else (
    echo OFM_WINDOWS_ARCH must be x64 or arm64. 1>&2
    exit /b 1
)
if defined OFM_RELEASE set "OFM_CMAKE_PRESET=%OFM_CMAKE_PRESET%-deploy"
if /i "%PROCESSOR_ARCHITEW6432%"=="ARM64" (
    set "OFM_VS_HOST_ARCH=arm64"
) else if /i "%PROCESSOR_ARCHITECTURE%"=="ARM64" (
    set "OFM_VS_HOST_ARCH=arm64"
) else (
    set "OFM_VS_HOST_ARCH=x64"
)
if not defined OFM_QT_PREFIX set "OFM_QT_PREFIX=%OFM_WINDOWS_ROOT%\Qt\%OFM_QT_VERSION%\%OFM_QT_DIRECTORY%"
if /i "%OFM_WINDOWS_ARCH%"=="x64" if not defined OFM_QT_HOST_ROOT set "OFM_QT_HOST_ROOT=%OFM_QT_PREFIX%"
if defined VCPKG_ROOT (
    set "OFM_VCPKG_OPENSSL_ROOT=%VCPKG_ROOT%\installed\%OFM_VCPKG_TRIPLET%"
) else if defined VCPKG_INSTALLATION_ROOT (
    set "VCPKG_ROOT=%VCPKG_INSTALLATION_ROOT%"
    set "OFM_VCPKG_OPENSSL_ROOT=%VCPKG_ROOT%\installed\%OFM_VCPKG_TRIPLET%"
) else (
    set "VCPKG_ROOT=%OFM_WINDOWS_ROOT%\vcpkg"
    set "OFM_VCPKG_OPENSSL_ROOT=%VCPKG_ROOT%\installed\%OFM_VCPKG_TRIPLET%"
)
if not defined OPENSSL_ROOT_DIR set "OPENSSL_ROOT_DIR=%OFM_VCPKG_OPENSSL_ROOT%"
if defined OPENSSL_ROOT_DIR if not exist "%OPENSSL_ROOT_DIR%\bin\%OFM_OPENSSL_RUNTIME%" set "OPENSSL_ROOT_DIR=%OFM_VCPKG_OPENSSL_ROOT%"

set "PATH=%OFM_QT_PREFIX%\bin;%OPENSSL_ROOT_DIR%\bin;%LOCALAPPDATA%\Microsoft\WinGet\Links;%ProgramFiles%\CMake\bin;%PATH%"
if defined CMAKE_PREFIX_PATH (
    set "CMAKE_PREFIX_PATH=%OFM_QT_PREFIX%;%CMAKE_PREFIX_PATH%"
) else (
    set "CMAKE_PREFIX_PATH=%OFM_QT_PREFIX%"
)
set "QT_HOST_PATH=%OFM_QT_HOST_ROOT%"
exit /b 0

:setup
powershell -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\setup-windows.ps1"
exit /b %errorlevel%

:doctor
call :setpaths
if errorlevel 1 exit /b %errorlevel%
powershell -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\setup-windows.ps1" -Doctor
exit /b %errorlevel%

:build_command
if /i "%~2"=="--release" (
    set "OFM_RELEASE=1"
    if not "%~3"=="" goto help_error
) else if not "%~2"=="" (
    goto help_error
)
call :build
exit /b %errorlevel%

:build
call :prepare
if errorlevel 1 exit /b %errorlevel%
where cmake >nul 2>nul
if errorlevel 1 (
    echo CMake was not found. Run "build.bat setup". 1>&2
    exit /b 1
)
where ninja >nul 2>nul
if errorlevel 1 (
    echo Ninja was not found. Run "build.bat setup". 1>&2
    exit /b 1
)
cmake --preset %OFM_CMAKE_PRESET%
if errorlevel 1 exit /b %errorlevel%
cmake --build --preset %OFM_CMAKE_PRESET% --target OpenForkMeasure --parallel
exit /b %errorlevel%

:test
rem "test [--release] [args]": the remaining arguments are passed to CTest.
set "OFM_CTEST_ARGS="
shift
if /i "%~1"=="--release" (
    set "OFM_RELEASE=1"
    shift
)
:test_args
if "%~1"=="" goto test_run
set OFM_CTEST_ARGS=%OFM_CTEST_ARGS% "%~1"
shift
goto test_args
:test_run
call :prepare
if errorlevel 1 exit /b %errorlevel%
where cmake >nul 2>nul
if errorlevel 1 (
    echo CMake was not found. Run "build.bat setup". 1>&2
    exit /b 1
)
where ninja >nul 2>nul
if errorlevel 1 (
    echo Ninja was not found. Run "build.bat setup". 1>&2
    exit /b 1
)
cmake --preset %OFM_CMAKE_PRESET%
if errorlevel 1 exit /b %errorlevel%
cmake --build --preset %OFM_CMAKE_PRESET% --target OpenForkMeasureTests --parallel
if errorlevel 1 exit /b %errorlevel%
ctest --preset %OFM_CMAKE_PRESET% %OFM_CTEST_ARGS%
exit /b %errorlevel%

:deploy
if not "%~2"=="" goto help_error
set "OFM_RELEASE=1"
call :build
if errorlevel 1 exit /b %errorlevel%
for %%P in ("%CD%\build-windows-%OFM_WINDOWS_ARCH%-deploy") do set "OFM_DEPLOY_BUILD=%%~fP"
powershell -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\package-windows.ps1" -BuildDir "%OFM_DEPLOY_BUILD%" -OutputDir "%OFM_DEPLOY_BUILD%\deploy" -Arch %OFM_WINDOWS_ARCH%
exit /b %errorlevel%

:clean
for %%D in (build-windows-x64 build-windows-x64-deploy build-windows-arm64 build-windows-arm64-deploy) do (
    if exist "%%D" rmdir /s /q "%%D"
)
exit /b 0

:help
echo Usage: build.bat [setup^|doctor^|local^|windows^|test^|deploy^|clean^|help] [--release]
echo.
echo Commands:
echo   setup              Install CMake, Ninja, Python, Git, VS C++ tools, Inno Setup, Qt and OpenSSL
echo   doctor             Check the native Windows build prerequisites
echo   local, windows [--release]
echo                      Build the Windows app (default); RelWithDebInfo, or Release with --release
echo   test [--release] [args]
echo                      Build and run Windows tests; extra arguments go to CTest
echo   deploy             Build the Release ZIP and installer in build-windows-^<arch^>-deploy\deploy
echo   clean              Remove local CMake build directories only
echo   help               Show this help
echo.
echo The setup command detects x64 or arm64 and stores tools under OFM_WINDOWS_ROOT.
echo OFM_WINDOWS_ROOT defaults to %%USERPROFILE%%\ofm-windows; OFM_WINDOWS_ARCH overrides detection.
echo Set OFM_QT_PREFIX, OFM_QT_HOST_ROOT, VCPKG_ROOT and OPENSSL_ROOT_DIR to use existing installations.
echo OFM_PACKAGE_VERSION overrides the package version in deploy file names.
echo Requires Windows 10/11, Visual Studio 2022 Build Tools, Qt 6.12+ and OpenSSL 3.5+.
exit /b 0

:help_error
echo Usage: build.bat [setup^|doctor^|local^|windows^|test^|deploy^|clean^|help] [--release] 1>&2
exit /b 1
