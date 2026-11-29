# JohnShootsgood Project Instructions

## Project identity and source of truth

- The official project name is **JohnShootsgood**.
- The authoritative maintained source is `C:\CODmashup\Sources\JohnShootsgood`.
- The prior `C:\CODmashup\Git Sources\KisakCOD-master` tree is a frozen rollback copy. Do not continue development there unless explicitly rolling back.
- The original KisakCOD engine is the source base. Keep upstream engine identifiers and target names unless a separately reviewed change authorizes renaming.
- Preserve existing working features and unfinished work. Before broad implementation, inspect the owning source, logs and current behavior, then report the root cause and bounded change.

## Build and runtime policy

- Keep generated files outside the Git repository. Use `C:\CODmashup\Build\JohnShootsgood\unified` for the unified CMake build and `C:\CODmashup\Build\JohnShootsgood\legacy` for the legacy CMake build. Do not reuse historical build caches.
- The unified host loads its SP or MP runtime DLL from the host executable's directory. Keep `KisakCOD-Unified.exe`, both runtime DLLs and required support files from one build together; report the build directory and hashes when identifying a tested runtime.
- Preserve the unified SP/MP architecture. The active World at War Zombies route is `nazi_zombie_prototype` through the unified executable's MP runtime. Do not switch to a separate SP executable to solve Zombies presentation or HUD behavior.
- Normal executable startup and MCP `game_launch` must produce a visible, foreground, input-active game window ready to play, including direct map launches. Background, minimized, unfocused, or noninteractive behavior is opt-in for automated testing only; MCP callers must explicitly set `background_automation=true` when they need it. Do not add recurring manual focus workarounds.
- Default CoD4 content root: `D:\SteamLibrary\steamapps\common\Call of Duty 4`.
- Default retail World at War runtime asset root: `D:\SteamLibrary\steamapps\common\Call of Duty World at War`.
- World at War Mod Tools at `D:\SteamLibrary\steamapps\common\Call of Duty World at War MOD TOOLS` is a raw-file/development reference only. Never substitute it for the retail runtime asset root.
- Do not copy full game installations into the repository or modify either retail installation.

## Dependencies and references

- OpenAssetTools is a build dependency and remains a separate repository. The intended location is `C:\CODmashup\Sources\References\OpenAssetTools`; its path must remain configurable through `OPENASSETTOOLS_ROOT`.
- During the source migration, the existing OpenAssetTools checkout is still at `C:\CODmashup\Git Sources\OpenAssetTools`; use an explicit local CMake cache value until that reference is moved in a later, reviewed step.
- Keep third-party reference projects outside this repository and preserve their own Git histories. Do not edit the pristine engine reference or automatically merge reference code.
- Review licenses and redistribution terms before tracking or publishing bundled dependencies. Never publish proprietary retail assets, extracted game data, credentials or local profiles.

## Development and verification

- Diagnose and report root causes before major implementation changes.
- Verify actual gameplay when changing runtime behavior; compilation alone does not establish gameplay correctness.
- Do not proliferate numbered build/runtime folders. Use the designated output root and label retained historical builds with their purpose and evidence.
- Report the actual source commit, working-tree state, build configuration, executable/DLL paths and hashes for verified results. Distinguish build success from runtime validation.
- Do not push to GitHub or configure a remote without authorization. Publication of this derivative source remains subject to rights review because the original KisakCOD repository was removed following a DMCA complaint.
