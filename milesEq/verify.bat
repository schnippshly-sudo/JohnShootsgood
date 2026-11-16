@echo off
setlocal
set "OUT_DIR=%~dp0..\..\Build\JohnShootsgood\milesEq"
for %%I in ("%OUT_DIR%") do set "OUT_DIR=%%~fI"
if not exist "%OUT_DIR%\milesEq.flt" (
    echo Build output is missing: "%OUT_DIR%\milesEq.flt"
    exit /b 1
)
where dumpbin.exe >nul 2>nul
if errorlevel 1 (
    echo Run this script from a Visual Studio Developer Command Prompt.
    exit /b 1
)
pushd "%OUT_DIR%"
echo === FILE ===
dir milesEq.flt | findstr milesEq.flt
echo === EXPORTS ===
dumpbin /nologo /exports milesEq.flt
echo === HEADERS (machine) ===
dumpbin /nologo /headers milesEq.flt | findstr /C:"machine" /C:"DLL"
echo === IMPORTS (mss32) ===
dumpbin /nologo /dependents milesEq.flt | findstr /I "mss32"
popd
endlocal
