@echo off
setlocal EnableDelayedExpansion

:: Default to the external JohnShootsgood build tree. An optional external
:: generated directory may be supplied as the first argument.
set "BUILD_DIR=%~1"
if "%BUILD_DIR%"=="" set "BUILD_DIR=%~dp0..\..\..\Build\JohnShootsgood\generated"
set "BUILD_DIR=%BUILD_DIR:/=\%"
for %%I in ("%BUILD_DIR%") do set "BUILD_DIR=%%~fI"
if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"

:: Ensure paths are properly quoted
set "BUILD_FILE=%BUILD_DIR%\buildnumber.txt"
set "HEADER_FILE=%BUILD_DIR%\buildnumber.h"

if "%~2"=="" (
    set "BUILD_NUMBER=0"
    :: Check if file exists
    if exist "%BUILD_FILE%" (
        set /p BUILD_NUMBER=<"%BUILD_FILE%"
    )
    :: Increment
    set /a BUILD_NUMBER+=1
) else (
    set "BUILD_NUMBER=%~2"
)

:: Write new number
echo %BUILD_NUMBER% > "%BUILD_FILE%"

:: Generate header
(
    echo #pragma once
    echo #define BUILD_NUMBER %BUILD_NUMBER%
    echo:
    echo char ^*__cdecl getBuildNumber^(^)^;
    echo int getBuildNumberAsInt^(^)^;
) > "%HEADER_FILE%"

echo Updated build number to %BUILD_NUMBER%
endlocal
