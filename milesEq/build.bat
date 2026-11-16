@echo off
setlocal
if "%MILES_SDK_ROOT%"=="" (
   echo Set MILES_SDK_ROOT to the Miles SDK folder before building this optional helper.
   exit /b 1
)
set "OUT_DIR=%~dp0..\..\Build\JohnShootsgood\milesEq"
for %%I in ("%OUT_DIR%") do set "OUT_DIR=%%~fI"
if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"
where cl.exe >nul 2>nul
if errorlevel 1 (
   echo Run this script from an x86 Visual Studio Developer Command Prompt.
   exit /b 1
)
pushd "%OUT_DIR%"
cl /nologo /LD /O2 /MT /DUSE_MSS /DNDEBUG ^
   /I "%MILES_SDK_ROOT%\src\sdk" /I "%MILES_SDK_ROOT%\include" ^
   "%~dp0milesEq.cpp" "%MILES_SDK_ROOT%\src\sdk\ribdll.c" ^
   /link /OUT:"%OUT_DIR%\milesEq.flt" "%MILES_SDK_ROOT%\lib\mss32.lib"
echo EXITCODE=%ERRORLEVEL%
popd
endlocal
