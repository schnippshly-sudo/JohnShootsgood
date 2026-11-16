@echo off
setlocal
set "BUILD_TYPE=%~1"
if "%BUILD_TYPE%"=="" set "BUILD_TYPE=Debug"
set "REPO_ROOT=%~dp0"
for %%I in ("%REPO_ROOT%") do set "REPO_ROOT=%%~fI"
if defined JOHNSHOOTSGOOD_BUILD_ROOT (
    set "BUILD_DIR=%JOHNSHOOTSGOOD_BUILD_ROOT%\legacy"
) else (
    set "BUILD_DIR=%REPO_ROOT%\..\..\Build\JohnShootsgood\legacy"
)
for %%I in ("%BUILD_DIR%") do set "BUILD_DIR=%%~fI"

call "%REPO_ROOT%\scripts\mksln.bat" "%BUILD_TYPE%"
if errorlevel 1 exit /b 1
cmake --build "%BUILD_DIR%" --config "%BUILD_TYPE%" --target KisakCOD-mp
if errorlevel 1 exit /b 1
cmake --build "%BUILD_DIR%" --config "%BUILD_TYPE%" --target KisakCOD-dedi
if errorlevel 1 exit /b 1
echo Build output: "%BUILD_DIR%"
endlocal
