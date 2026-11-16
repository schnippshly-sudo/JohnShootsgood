# JohnShootsgood build instructions

## Unified runtime

The unified build produces `KisakCOD-Unified.exe`, `KisakCOD-SpRuntime.dll`,
and `KisakCOD-MpRuntime.dll`. Keep that host and its runtime DLLs together in
the same configuration output folder.

This checkout's local OpenAssetTools source is currently at
`C:\CODmashup\Git Sources\OpenAssetTools`. The intended reference layout is
`C:\CODmashup\Sources\References\OpenAssetTools`; until that separate
repository is moved, pass `OPENASSETTOOLS_ROOT` explicitly. The local external
build root is `C:\CODmashup\Build\JohnShootsgood\unified`.

In PowerShell, configure and build Debug with:

```powershell
$source = 'C:\CODmashup\Sources\JohnShootsgood'
$cmake = 'C:\CODmashup\BuildTools\cmake-3.31.12-windows-x86_64\bin\cmake.exe'
$openAssetTools = 'C:\CODmashup\Git Sources\OpenAssetTools'
$directX = 'C:\CODmashup\BuildTools\DirectXSDK'
& $cmake -S "$source\scripts\unified" -B 'C:\CODmashup\Build\JohnShootsgood\unified' `
    -G 'Visual Studio 17 2022' -A Win32 `
    "-DOPENASSETTOOLS_ROOT=$openAssetTools" "-DDXSDK_DIR=$directX"
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed.' }
& $cmake --build 'C:\CODmashup\Build\JohnShootsgood\unified' --config Debug --target KisakCOD-Unified
if ($LASTEXITCODE -ne 0) { throw 'Unified build failed.' }
```

The host and runtime DLLs are emitted to
`C:\CODmashup\Build\JohnShootsgood\unified\app\Debug`. CMake caches and
generated build-number headers remain under the external build root.

`DXSDK_DIR` must include `include` and `lib\x86`; the unified targets use the
32-bit MSVC toolchain. OpenAssetTools must provide its source headers and
`build\lib\Release_x86` libraries. The `deps` directory is currently a local,
ignored dependency set. Review its licenses and choose a documented acquisition
method before including any of it in a public repository.

## Legacy standalone targets

`build-win.bat [Debug|Release]` configures and builds the legacy MP and
dedicated targets under `C:\CODmashup\Build\JohnShootsgood\legacy`. You can
set `JOHNSHOOTSGOOD_BUILD_ROOT` to another external output root. Do not configure
these targets with a build directory inside the source checkout.

The optional Miles EQ helper uses `MILES_SDK_ROOT` and writes its output under
`C:\CODmashup\Build\JohnShootsgood\milesEq`; run it only from an x86 Visual
Studio Developer Command Prompt. Its redistribution status still needs review.
