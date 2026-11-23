# JohnShootsgood

JohnShootsgood is the maintained project extending KisakCOD engine source with
a unified MP-derived runtime, CoD4 campaign support, World at War integration,
Zombies support, and development tooling. The authoritative source tree is
`C:\CODmashup\Sources\JohnShootsgood` on the current development PC.

## Runtime and build targets

The normal unified build produces `KisakCOD-Unified.exe` and
`KisakCOD-MpRuntime.dll`. The MP runtime hosts the unified CoD4 SP/campaign,
CoD4 MP, WaW MP, and Zombies routes. It does not depend on
`KisakCOD-SpRuntime.dll`. The standalone `KisakCOD-sp` target and its source
remain available separately, along with `KisakCOD-mp`, `KisakCOD-dedi`, and
`KisakCOD-Radiant`.

Game Control MCP, the optional Miles EQ helper, source generators, and
maintained tests are also part of this project. The unified CMake build
requires Windows, Visual Studio 2022 with the Win32 C++ toolchain, CMake 3.20+,
the DirectX SDK, and OpenAssetTools. Game Control requires .NET 10. See
[BUILDING.md](BUILDING.md) for commands and
[docs/DEPENDENCIES.md](docs/DEPENDENCIES.md) for dependency versions,
acquisition, and license review status.

Generated build files belong outside the source checkout. The normal output
root is a sibling `Build/JohnShootsgood` directory and can be changed with
`JOHNSHOOTSGOOD_BUILD_ROOT`. Keep retail CoD4 and WaW data in their installed
game folders. Do not commit retail game assets, extracted content, runtime
profiles, or unreviewed third-party binaries.

## Project and rights notes

This project is distributed under GPLv3 where applicable; see [LICENSE](LICENSE)
and [OPENASSETTOOLS-NOTICE.md](OPENASSETTOOLS-NOTICE.md). Third-party SDK files
in the local ignored `deps/` directory have separate terms. Do not publish
them until their redistribution rights and required notices have been
verified. The repository also contains source derived from the KisakCOD
project; publication remains subject to ownership and legal review described
in the project history.

![GPLv3](GPLv3_Logo.png)

## Current limits

The MP actor/campaign and WaW/Zombies paths continue to receive development.
Checkpoint archive/probe source is scaffolding, not a complete save/restore
system; actor-turret source is retained but is not currently compiled into the
unified target. These unfinished systems are documented in
[BUILDING.md](BUILDING.md) and should be treated as work in progress.

## References

- Development blog: <https://lwss.github.io/Duty-Of-Kisak/>
- Upstream source project: <https://github.com/SwagSoftware/KisakCOD>
- CoD4 runtime prerequisite: <https://store.steampowered.com/app/7940/Call_of_Duty_4_Modern_Warfare_2007/>
- Retail WaW runtime assets are loaded from the user's local game installation; the Mod Tools installation is a development reference only.
