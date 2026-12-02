@echo off
setlocal
cd /d "%~dp0"

set "mode=%~1"
if not defined mode set "mode=local"

if /i "%mode%"=="help" goto help
if /i "%mode%"=="-h" goto help
if /i "%mode%"=="--help" goto help
if /i "%mode%"=="clean" goto clean
if /i "%mode%"=="local" goto build
if /i "%mode%"=="windows" goto build
if /i "%mode%"=="test" goto test

echo Unsupported command: %mode% 1>&2
goto help_error

:build
where cmake >nul 2>nul
if errorlevel 1 (
    echo CMake was not found. Install CMake 3.24 or newer and add it to PATH. 1>&2
    exit /b 1
)
if defined OFM_QT_PREFIX (
    if defined CMAKE_PREFIX_PATH (
        set "CMAKE_PREFIX_PATH=%OFM_QT_PREFIX%;%CMAKE_PREFIX_PATH%"
    ) else (
        set "CMAKE_PREFIX_PATH=%OFM_QT_PREFIX%"
    )
)
cmake --preset windows
if errorlevel 1 exit /b %errorlevel%
cmake --build --preset windows --target OpenForkMeasure --parallel
exit /b %errorlevel%

:test
where cmake >nul 2>nul
if errorlevel 1 (
    echo CMake was not found. Install CMake 3.24 or newer and add it to PATH. 1>&2
    exit /b 1
)
if defined OFM_QT_PREFIX (
    if defined CMAKE_PREFIX_PATH (
        set "CMAKE_PREFIX_PATH=%OFM_QT_PREFIX%;%CMAKE_PREFIX_PATH%"
    ) else (
        set "CMAKE_PREFIX_PATH=%OFM_QT_PREFIX%"
    )
)
cmake --preset windows
if errorlevel 1 exit /b %errorlevel%
cmake --build --preset windows --target OpenForkMeasureTests --parallel
if errorlevel 1 exit /b %errorlevel%
ctest --preset windows
exit /b %errorlevel%

:clean
for %%D in (build build-windows build-deploy build-opengl) do (
    if exist "%%D" rmdir /s /q "%%D"
)
exit /b 0

:help
echo Usage: build.bat [local^|windows^|test^|clean^|help]
echo.
echo Commands:
echo   local, windows  Build the Windows app (default)
echo   test            Build and run Windows tests
echo   clean           Remove local CMake build directories only
echo   help            Show this help
echo.
echo Requires CMake 3.24+, Visual Studio 2022 C++ tools, Qt 6.12+ and OpenSSL 3.5+.
echo Set OFM_QT_PREFIX and OPENSSL_ROOT_DIR if CMake cannot find those installations.
exit /b 0

:help_error
echo Usage: build.bat [local^|windows^|test^|clean^|help] 1>&2
exit /b 1
