# Build dependencies and distribution status

This manifest records the inputs used by the maintained CMake targets. The
local `deps/` directory is intentionally preserved and remains ignored by Git
until per-component redistribution decisions are complete. Do not copy it into
a public repository wholesale.

## Native unified and legacy builds

| Input | Current evidence and use | How another developer obtains it | Git/publication disposition |
|---|---|---|---|
| MSVC / Visual Studio 2022 | Win32/x86 C++ compiler and linker; Radiant additionally requires the MFC component. | Install Visual Studio 2022 with Desktop development with C++, Win32/x86 tools, and Windows SDK; add MFC for Radiant. | Toolchain prerequisite; not stored in Git. |
| CMake | Unified CMake project requires 3.20+; root/legacy project declares 3.16. Local machine has CMake 3.31.12 outside PATH. | Install CMake from Kitware or another trusted package source; put it on PATH or set `CMAKE_COMMAND`. | Tool prerequisite; not stored in Git. |
| DirectX SDK | Unified target needs SDK headers and x86 libraries under `DXSDK_DIR/include` and `DXSDK_DIR/lib/x86`. Legacy CI uses NuGet `Microsoft.DXSDK.D3DX` 9.29.952.8. | Install a compatible DirectX SDK 2010 distribution or use the pinned CI NuGet package where supported; set `DXSDK_DIR`. Verify redistributable runtime terms separately. | External SDK; do not commit SDK files. |
| OpenAssetTools | Local checkout is exactly `2826174cf74dd6a94bcc0a1b96c1967aa3d8d760` (v0.34.0-25-g2826174), GPLv3. Unified target needs source headers plus `build/lib/Release_x86/*.lib`. | Obtain the OpenAssetTools source from its official repository, check out the exact commit, and build its x86 Release libraries using its own instructions. Configure with `OPENASSETTOOLS_ROOT`. | Keep as a pinned external source dependency or a reviewed submodule. Do not check in generated libraries. Preserve GPLv3 notices and provide corresponding source/license access as required. |
| `deps/zlib` | Local headers/source identify zlib 1.1.4. Engine compression code uses this source. | No pinned acquisition recipe is currently recorded. The compatible source must be obtained with its complete license notice before considering vendoring. | License terms are stated in zlib source; include full required notices if distributed. Version is old and should not be upgraded during repository cleanup. |
| `deps/ode` | Local ODE headers are used by physics integration. Headers refer to `LICENSE.TXT` and `LICENSE-BSD.TXT`, but those license files are absent from the local directory. | Obtain the matching modified ODE package and its license files from an authorized source; record the exact source revision. | Do not publish these files until the missing license/attribution material and selected LGPL/BSD terms are resolved. |
| `deps/speex` | Local Speex headers support group-voice integration; the directory does not identify an unambiguous release or include a standalone license file. | Obtain the exact compatible Speex release and license text from its official distribution; record version and checksums. | External until version and license attribution are verified. |
| `deps/dr_libs` | `dr_wav.h` reports 0.14.6; `dr_mp3.h` reports 0.7.0. The headers include public-domain/MIT-0 notices. | These current source files are already present locally. If retained in Git, preserve their embedded notices and verify the full selected notice in each header. | Source is generally suitable for inclusion with its embedded notices; recheck the exact file license before publication. |
| `deps/steamsdk` | Local Steamworks headers and x86 `steam_api.lib`/`steam_api.dll`; SDK package version and acquisition record are not present. | Obtain through the authorized Steamworks SDK distribution and record its version. | Valve SDK license/redistribution terms apply. Keep SDK binaries and bulk headers out of Git unless explicitly permitted. |
| `deps/binklib` | Local headers identify Bink 1.9i; x86 import library and `binkw32.dll` are used/staged by the build. | Obtain through RAD Game Tools under an applicable development license. | Proprietary. Do not publish headers, libraries, or runtime DLLs without explicit redistribution rights. |
| `deps/msslib` | Local Miles/MSS header identifies version 7.2e; x86 `mss32.lib`, runtime DLLs, and `.asi`/`.flt` providers are staged. | Obtain the matching licensed Miles SDK/runtime package from RAD Game Tools; the optional `milesEq/` helper uses `MILES_SDK_ROOT`. | Proprietary. Do not publish SDK or runtime binaries without explicit redistribution rights. |
| Tracy (optional legacy profiling) | `scripts/extern/tracy.cmake` fetches Tracy `v0.12.2` at configure time when used. | CMake FetchContent downloads the pinned tag; an offline mirror/cache is needed for offline builds. | Third-party source is not checked in. Preserve its upstream license and review before mirroring. |
| OpenAL Soft (optional legacy audio backend) | `scripts/extern/openal.cmake` fetches OpenAL Soft `1.25.2` when `KISAK_OPENAL=ON`; the default backend is Miles. | CMake FetchContent downloads the pinned tag; an offline mirror/cache is needed for offline builds. | Third-party source is not checked in. Preserve upstream notices; optional target is not part of the unified default build. |

The local `deps/` directory contains about 137 files (10 MB) and is ignored by
the current `.gitignore`. That includes some cross-platform Steam SDK files
that the Windows targets do not use. Keep the directory intact locally. A
future bootstrap should restore only the target-required files, pin source
versions/checksums, include required notices, and refuse downloads whose
license/source cannot be established. No complete dependency bootstrap is
claimed today.

## Game Control and developer utilities

| Input | Version/use | Acquisition and status |
|---|---|---|
| .NET SDK | Game Control targets `net10.0`; local SDK is 10.0.201. | Install the .NET 10 SDK. Build with `dotnet build tools/game_control/JohnShootsgood.GameControl.csproj -c Release`; NuGet restore uses the project-pinned `ModelContextProtocol` 2.4.0 and `Microsoft.Extensions.Hosting` 10.0.0 packages. The package license notices remain in the NuGet package metadata. |
| Game Control source | Maintained MCP helper under `tools/game_control/`. It controls only a local unified game process through a user-local named pipe. | Source stays in Git; built output is external and is not registered by the build command. |
| Node.js | `tools/*.mjs` are source-audit and inventory utilities. | Install a supported Node.js runtime to regenerate these outputs; version is not currently pinned in repository metadata and should be recorded before claiming reproducibility for the generators. |
| Miles EQ SDK | Optional source under `milesEq/`. | Licensed external SDK required through `MILES_SDK_ROOT`; exact version and redistribution terms are unresolved. |

## Runtime-only local prerequisites

- Retail CoD4 installation at the user's selected `com_basepath`.
- Retail World at War installation for WaW MP/Zombies data. The Mod Tools
  installation is a reference only; do not substitute it for retail runtime
  assets.
- Optional CoD4 campaign support fastfiles are copied from
  `KISAK_CAMPAIGN_SUPPORT_ZONE_DIR` when present. They are not source and are
  not required to compile the executable.

Game files and extracted assets must remain outside this repository and must
not be included in an archive intended for GitHub.

## Remaining reproducibility and rights work

The external build target can compile only after each dependency above is
provided. A clean clone does not restore the ignored local `deps/` tree or
OpenAssetTools libraries. Before publication, confirm ODE/Speex license files,
Steamworks/Miles/Bink redistribution rules, the exact compatible dependency
versions, and any source-ownership restrictions inherited from KisakCOD. Until
then, provide instructions for obtaining licensed external inputs instead of
committing local SDK artifacts.
