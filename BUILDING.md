# Building JohnShootsgood

## Supported unified Release build

The unified executable uses one gameplay module: `KisakCOD-Unified.exe` loads
`KisakCOD-MpRuntime.dll`. This MP-derived runtime hosts the active CoD4
single-player/campaign route, CoD4 multiplayer, World at War multiplayer, and
Zombies route. The unified build does not create or require
`KisakCOD-SpRuntime.dll`. Legacy SP source and the standalone SP executable
remain separate maintained targets.

The build requires the Win32 MSVC toolchain, CMake 3.20 or newer, the DirectX
SDK headers/x86 libraries, the local `deps/` inputs, and OpenAssetTools source
plus its `Release_x86` libraries. See [DEPENDENCIES.md](docs/DEPENDENCIES.md)
for external prerequisites, local versus distributable dependencies, and
licensing status. Do not copy game installations or extracted assets into this
repository.

The following PowerShell uses the existing development build location on this
PC by default. Set the environment variables to use another installation or
output root:

- `JOHNSHOOTSGOOD_BUILD_ROOT` (default: sibling `Build/JohnShootsgood`)
- `JOHNSHOOTSGOOD_UNIFIED_BUILD_ROOT` (default: `unified/mp-only-20261122` below the build root)
- `OPENASSETTOOLS_ROOT` (default: `../References/OpenAssetTools`, with this PC's `../../Git Sources/OpenAssetTools` as a fallback)
- `DXSDK_DIR` (must point to a DirectX SDK containing `include/` and `lib/x86/`)
- `CMAKE_COMMAND` (optional full path when CMake is not on PATH)

```powershell
$source = (Get-Location).Path
if (!(Test-Path (Join-Path $source 'scripts\unified\CMakeLists.txt'))) {
    throw 'Run this block from the JohnShootsgood repository root.'
}
$buildRoot = $env:JOHNSHOOTSGOOD_BUILD_ROOT
if (!$buildRoot) { $buildRoot = [IO.Path]::GetFullPath((Join-Path $source '..\..\Build\JohnShootsgood')) }
$build = $env:JOHNSHOOTSGOOD_UNIFIED_BUILD_ROOT
if (!$build) { $build = Join-Path $buildRoot 'unified\mp-only-20261122' }
$cmake = $env:CMAKE_COMMAND
if (!$cmake) {
    $cmake = 'cmake'
    if (!(Get-Command cmake -ErrorAction SilentlyContinue) -and
        (Test-Path 'C:\CODmashup\BuildTools\cmake-3.31.12-windows-x86_64\bin\cmake.exe')) {
        $cmake = 'C:\CODmashup\BuildTools\cmake-3.31.12-windows-x86_64\bin\cmake.exe'
    }
}
$oat = $env:OPENASSETTOOLS_ROOT
if (!$oat) {
    $candidates = @(
        [IO.Path]::GetFullPath((Join-Path $source '..\References\OpenAssetTools')),
        [IO.Path]::GetFullPath((Join-Path $source '..\..\Git Sources\OpenAssetTools'))
    )
    $oat = $candidates | Where-Object { Test-Path (Join-Path $_ 'src\ZoneLoading\ZoneLoading.h') } | Select-Object -First 1
}
$directX = $env:DXSDK_DIR
if (!$directX -and (Test-Path 'C:\CODmashup\BuildTools\DirectXSDK\include')) {
    $directX = 'C:\CODmashup\BuildTools\DirectXSDK'
}
if (!$oat) { throw 'Set OPENASSETTOOLS_ROOT to a built OpenAssetTools checkout.' }
if (!$directX) { throw 'Set DXSDK_DIR to the DirectX SDK root.' }
if (!(Test-Path (Join-Path $oat 'build\lib\Release_x86\ZoneLoading.lib'))) {
    throw 'OpenAssetTools Release_x86 libraries are missing; build the pinned dependency first.'
}

& $cmake -S (Join-Path $source 'scripts\unified') -B $build `
    -G 'Visual Studio 17 2022' -A Win32 `
    "-DOPENASSETTOOLS_ROOT=$oat" "-DDXSDK_DIR=$directX"
if ($LASTEXITCODE -ne 0) { throw 'Unified CMake configuration failed.' }
& $cmake --build $build --config Release --target KisakCOD-Unified
if ($LASTEXITCODE -ne 0) { throw 'Unified Release build failed.' }
```

The host, MP runtime DLL, and staged runtime support files are emitted beneath
`$build\app\Release`. Keep generated CMake state and build output outside the
Git checkout. The three optional CoD4 campaign support fastfiles are copied
from `KISAK_CAMPAIGN_SUPPORT_ZONE_DIR` when present; their absence warns but
does not prevent compilation.

## Legacy engine targets

The root CMake project retains `KisakCOD-mp`, `KisakCOD-sp`,
`KisakCOD-dedi`, and `KisakCOD-Radiant`. The `build-win.bat [Debug|Release]`
wrapper builds the legacy MP and dedicated targets under the external
`legacy/` build root. Set `JOHNSHOOTSGOOD_BUILD_ROOT` to relocate that root.
Standalone SP and Radiant can be built explicitly from a configured root
CMake build; Radiant additionally requires the Visual Studio MFC component.

The optional `SessionRosterTest` target is enabled with
`-DKISAK_BUILD_SESSION_ROSTER_TESTS=ON`. `tests/checkpoint_archive_test.cpp`
and checkpoint archive/probe source are retained as WIP and are not currently
registered as a CMake test or part of the unified runtime.

## Game Control MCP helper

The maintained helper targets .NET 10 and restores its pinned NuGet packages.
From the repository root:

```powershell
dotnet build tools\game_control\JohnShootsgood.GameControl.csproj -c Release
```

Outputs go to the same external `game-control/` directory as the native build.
Set `JOHNSHOOTSGOOD_BUILD_ROOT` if that output root should differ. Building the
helper does not register or launch the MCP server.

## Miles EQ helper

`milesEq/` contains maintained source. Its optional build requires the licensed
Miles SDK through `MILES_SDK_ROOT` and an x86 Visual Studio Developer Command
Prompt. See [DEPENDENCIES.md](docs/DEPENDENCIES.md) before obtaining or
redistributing any Miles files.

## Current incomplete work

The MP actor/campaign integration and World at War route remain active work.
Checkpoint/archive/probe code is scaffolding, not a complete world save/restore
backend. Actor-turret support is preserved but is not in the unified source
manifest. These files remain in the source repository as WIP and must not be
mistaken for completed runtime features.
