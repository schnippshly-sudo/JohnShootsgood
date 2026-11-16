@echo off
setlocal

if "%~1"=="" (
    set "BUILD_TYPE=Debug"
) else (
    set "BUILD_TYPE=%~1"
)

set "REPO_ROOT=%~dp0.."
for %%I in ("%REPO_ROOT%") do set "REPO_ROOT=%%~fI"
if defined JOHNSHOOTSGOOD_BUILD_ROOT (
    set "BUILD_DIR=%JOHNSHOOTSGOOD_BUILD_ROOT%\legacy"
) else (
    set "BUILD_DIR=%REPO_ROOT%\..\..\Build\JohnShootsgood\legacy"
)
for %%I in ("%BUILD_DIR%") do set "BUILD_DIR=%%~fI"

if not exist "%REPO_ROOT%\CMakeLists.txt" (
    echo Could not find the JohnShootsgood CMakeLists.txt at "%REPO_ROOT%"
    exit /b 1
)

cmake -S "%REPO_ROOT%" -B "%BUILD_DIR%" -G "Visual Studio 17 2022" -A Win32 -DCMAKE_BUILD_TYPE=%BUILD_TYPE%
if errorlevel 1 (
    echo CMake configuration failed.
    exit /b 1
)
echo Build files: "%BUILD_DIR%"
endlocal

