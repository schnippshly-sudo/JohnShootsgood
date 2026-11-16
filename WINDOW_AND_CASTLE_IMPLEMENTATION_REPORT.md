# Windows Window Controls and Castle Compatibility Report

**Date:** November 9, 2026  
**Result:** Task 1 is implemented and runtime-verified. Task 2 remains incomplete; Castle is still a rendering preview, not a playable multiplayer map.

## Summary

The CoD4 window now uses native resizable Win32 window styles and the existing D3D9 lost-device/reset path. Maximize remains a normal work-area maximize with its title bar and taskbar; it does not toggle `r_fullscreen`. Resizing also refreshes the CoD4 multiplayer view dimensions, which fixed the live-game viewport staying at 1024×768 after a backbuffer resize.

The T4 work loads and inspects Castle's collision and entity data and continues to render the original map preview. It does **not** adapt that collision into the CoD4 `CM_*` world, start a Castle server/client game, or spawn a CoD4 player. The data below describes decoded assets, not gameplay integration.

## Task 1 — Windows window behavior

### Changes

| File | Change |
|---|---|
| `src/gfx_d3d/r_init.cpp` | `R_CreateWindow` adds native Minimize, Maximize/Restore, Close, and resize styles for ordinary windowed mode. The separate `r_noborder` option remains available. `R_ResizeGameWindow` stores the actual client dimensions and schedules a reset through the renderer's existing lost-device recovery path. Device reset releases T4 preview D3D state before rebuilding it. |
| `src/gfx_d3d/r_init.h` | Declares `R_ResizeGameWindow`. |
| `src/win32/win_wndproc.cpp` | Handles `WM_SIZE`, `WM_ENTERSIZEMOVE`, and `WM_EXITSIZEMOVE`; Alt+Tab, Alt+Space, and Alt+F4 use native Windows handling. Alt+Enter remains a separate `vid_restart` fullscreen toggle. |
| `src/win32/win_input.cpp`, `src/win32/win_input.h` | Tracks interactive resizing and suspends mouse capture while the user drags the window. |
| `src/client_mp/cl_main_mp.cpp`, `src/client_mp/client_mp.h` | `CL_UpdateWindowSize` refreshes screen-space UI and console dimensions. It now also calls `CG_InitViewDimensions(0)` for an initialized cgame, updating the cached camera viewport and aspect ratio after the D3D reset. |

### Runtime results

- The application opened as a captioned, resizable window with Minimize, Maximize, and Close controls.
- In live `mp_crash`, native maximize, restore, minimize, Alt+Tab, and a manual horizontal resize were exercised. The first-person M16A4 view and HUD continued to fill the client area; no top-left 1024×768 image or black remainder remained after the cgame viewport fix.
- A manual width resize changed the window from about 1024 to about 1234 pixels. Maximize/restore exercised both dimensions; an independent manual vertical-edge drag was not recorded.
- The Castle preview was also opened visibly, maximized, and restored. Castle geometry remained visible and rendered across both states.
- Windows reported `IsZoomed = True`. The monitor was 1920×1080; its work area was 1920×1032. DWM's visible frame bounds were exactly `(0,0)–(1920,1032)`, leaving the bottom 48 pixels outside the application for the Windows taskbar. The native title bar remained visible. The raw outer `GetWindowRect` included the expected frame/shadow overhang; the visible DWM bounds matched the work area.
- True fullscreen was separately toggled on and off with Alt+Enter at the main menu. It removed/restored the title bar as expected. In an active listen-server match, the existing `vid_restart` path reports “Listen server cannot video restart.”, so fullscreen switching was not available during that live listen-server session.
- No D3D resource corruption or loss of rendering was observed during the tested resize, maximize, restore, minimize, or Alt+Tab transitions. Mouse capture is suppressed during interactive sizing and restored when sizing ends.

**Task 1 acceptance:** native window controls, work-area maximize with taskbar reserved, restore, D3D viewport correction, preview rendering, and separate fullscreen behavior were verified. The listen-server `vid_restart` restriction and the unrecorded manual vertical-edge drag remain limitations.

## Task 2 — Castle gameplay

### What loads and what does not

The existing OpenAssetTools T4 loader reads Castle's original `mp_castle.ff` directly from the World at War installation and keeps its decoded T4 assets in memory. The renderer shows the Castle geometry, textures, foliage, and placed XModels. No files were extracted from either original game installation.

The current `+wawmap mp_castle` path remains a preview path. It does not produce a CoD4 `Server: mp_castle`/`Map startup complete` state, does not initialize a Castle multiplayer server or connected client, and does not create a CoD4 player entity. The automated Wawmap test intentionally checks the T4 zone-load marker; that pass is not evidence of a running game world.

Diagnostic-only source changes are in `src/database/db_t4_oat_adapter.h/.cpp` and `src/database/db_t4.cpp`. `BuildMapProviderView` gathers T4 collision counts and the original `MapEnts`; `ParseT4SpawnPoints` parses candidate spawn records and selects a deterministic preview candidate. The `wawmap` diagnostics print those records and perform only a root-bounds containment check. This data view is not converted or registered with the CoD4 collision world.

### Decoded Castle collision data

The retained T4 `ClipMapPvs`/`clipMap_t` asset reports:

| T4 collision data | Decoded count | Integrated into CoD4 collision? |
|---|---:|---|
| Planes | 17,793 | No |
| Brushes | 7,964 | No |
| Brush sides | 22,219 | No |
| Collision BSP nodes | 4,975 | No |
| Leaves | 5,051 | No |
| Leaf-brush nodes | 13,337 | No |
| Leaf brushes | 27,609 | No |
| Terrain vertices | 36,645 | No |
| Terrain brush vertices | 64,570 | No |
| Terrain triangle indices | 71,785 | No |
| Terrain triangles | 55,127 | No |
| Terrain borders / partitions / AABB trees | 10,766 / 10,962 / 30,982 | No |
| Submodels | 75 | No |
| Static-model placements in the collision asset | 1,868 | No |

These counts are inspection results only. None of these structures are registered with CoD4 `CM_*`, used by player movement, or queried by weapon traces. The preview's visual XModel adapter separately handles 4,364 visual placements; its bounds comparison found 574 within one unit and 3,790 mismatches, with a maximum axis error of 180.682. Those visual placements are not player colliders.

### Original spawn entities

The Castle `MapEnts` string contains 204,261 characters. The diagnostic parser found 727 entities whose class names contain `spawn`, across 21 classes:

| Class | Count | Class | Count |
|---|---:|---|---:|
| `mp_ctf_spawn_allies` | 42 | `mp_ctf_spawn_allies_start` | 10 |
| `mp_ctf_spawn_axis` | 29 | `mp_ctf_spawn_axis_start` | 9 |
| `mp_dm_spawn` | 104 | `mp_dom_spawn` | 110 |
| `mp_dom_spawn_allies_start` | 12 | `mp_dom_spawn_axis_start` | 12 |
| `mp_sab_spawn_allies` | 56 | `mp_sab_spawn_allies_start` | 10 |
| `mp_sab_spawn_axis` | 53 | `mp_sab_spawn_axis_start` | 9 |
| `mp_sd_spawn_attacker` | 9 | `mp_sd_spawn_defender` | 9 |
| `mp_tdm_spawn` | 104 | `mp_tdm_spawn_allies_start` | 10 |
| `mp_tdm_spawn_axis_start` | 12 | `mp_twar_spawn` | 85 |
| `mp_twar_spawn_allies_start` | 16 | `mp_twar_spawn_axis_start` | 16 |
| `mp_uspawn_influencer` | 10 |  |  |

The deterministic diagnostic candidate is vector index 41, class `mp_tdm_spawn`, origin `[3494, -2317, -164]`, angles `[0, 90, 0]`. Its `team` and `gametype` fields are empty. The only validation performed was that this point lies inside the root collision-model bounds `[-11777, -13889, -2005.983]..[12353, 9866.408, 1665]`. It was **not** floor-traced, checked for headroom, or used as a player spawn.

### Gameplay checks not completed

- No CoD4 multiplayer player, character, HUD, or CoD4 weapon was initialized in Castle.
- The M16A4 was visible during ordinary CoD4 `mp_crash` gameplay only. ADS, firing, reload, ammo consumption, weapon switching, and bullet impacts were not verified in Castle.
- WASD movement, mouse-look, jump, crouch, falling, landing, wall collision, and static-model collision were not tested in Castle because there is no Castle player simulation.
- No Castle bullet traces against walls, terrain, static models, or open space were run.
- Castle preview load and clean process shutdown passed. A hybrid map restart/leave-and-restart cycle cannot be tested until Castle has a server map and player lifecycle.
- The existing image is a render-only Castle preview, not a player-in-Castle gameplay capture. No Castle gameplay screenshot exists.

### Precise integration blocker

The T4 collision asset is not binary-compatible with the IW3 collision structures consumed by CoD4's existing `CM_*` traces and server/player movement. No direct cast was made. A real playable integration still needs an explicit provider adapter that converts T4 brush/plane/BSP and terrain collision structures, material/surface data, submodels, and static-model collision into a representation the CoD4 trace and movement systems can query. It then needs to feed the verified original spawn data into the normal CoD4 server/client/player lifecycle and weapon trace path. The current bounds-only spawn check and visual XModel adapter do not satisfy those requirements.

## Build and regression results

- **Executable:** `C:\CODmashup\Build\KisakCOD-sp\Debug\KisakCOD-mp.exe` (build 57, Debug; 19:00:21 on November 9, 2026). The SP executable was preserved.
- **Build:** incremental CMake/Visual Studio target `KisakCOD-mp` completed successfully with no errors. One compiler warning remains at `cl_console.cpp(1483)` (`C4806`).
- **Ordinary map regression:** `Test-MpStartup.ps1 -Test Map -MapTimeoutSeconds 60` passed after build 57; `mp_crash` reached the normal startup marker and exited with code 0.
- **Castle preview startup:** `Test-MpStartup.ps1 -Test Wawmap -MapTimeoutSeconds 120` passed after build 57 in 6.75 seconds; it loaded 1,640 T4 registered assets and exited cleanly with code 0, without a forced stop.
- **Manual GUI checks:** `mp_crash` live view resize/maximize/restore/minimize/Alt+Tab and visible Castle preview maximize/restore were observed. The Castle preview was not treated as gameplay.
- Tests used the permanent executable, working directory `C:\CODmashup\Build\KisakCOD-sp\Debug`, stable home `C:\CODmashup\Build\KisakCOD-parser-probe\b32-crash`, and explicit `fs_basepath`, `fs_homepath`, and `fs_wawpath` values. The original installs were not modified.

## Evidence paths

- Current Castle asset/collision/spawn diagnostics: `C:\CODmashup\Build\KisakCOD-parser-probe\b32-crash\main\console_mp.log`
- Castle render-only preview image: `C:\CODmashup\Build\KisakCOD-parser-probe\b32-crash\main\castle_xmodels_alpha_final.png`
- Earlier Castle render diagnostics: `C:\CODmashup\Build\KisakCOD-parser-probe\b32-crash\main\castle_xmodels_alpha_final.log`
- Startup test runner: `C:\CODmashup\Git Sources\KisakCOD-master\scripts\mp\Test-MpStartup.ps1`

![Castle rendering-only preview; this is not a playable-player screenshot](C:/CODmashup/Build/KisakCOD-parser-probe/b32-crash/main/castle_xmodels_alpha_final.png)

## Final status

Task 1 is complete against the requested native window behavior, with the listen-server fullscreen restart limitation noted above. Task 2 is **not** complete: collision data is decoded and inspected, but no collision adapter, Castle server/client/player, movement, weapon firing, or Castle traces are implemented or verified. The combined objective must remain open until those gameplay requirements pass in the actual application.
