# Castle Native Collision Integration Report

**Date:** November 9, 2026  
**Map:** World at War `mp_castle`  
**Result:** Castle's original decoded brush and terrain data now runs through KisakCOD's native CoD4 collision query functions in a development-only diagnostic. Native floor, wall, open-air, player-sized, point-contents, and static-model checks produced expected hits and misses. The diagnostic restores the prior CoD4 collision globals after each run; it does not start a server or spawn a player.

## Implementation

`wawcolltest mp_castle` loads the original WaW fastfile through the existing `fs_wawpath` and OpenAssetTools adapter. `NativeT4CollisionStorage` fieldwise converts the T4 clip map into owned IW3 `clipMap_t` arrays. T4 and IW3 layouts are not cross-cast. Plane pointers, brush-side spans, per-node brush lists, BSP references, terrain partitions, AABB children, materials, and static-model XModel surfaces are checked as they are converted.

For the diagnostic only, `ScopedNativeClipMap` refuses to replace an active CoD4 map, saves global `cm` and the current `TraceThreadInfo`, installs Castle's converted map and owned terrain-partition stamps, and restores both on scope exit. Converted buffers are freed only after the native calls return. The OpenAssetTools Zone remains owned by the existing adapter until unload or renderer shutdown. Normal IW3 map loading was not changed.

The harness calls the existing functions in `src/qcommon/cm_trace.cpp`, `src/qcommon/cm_test.cpp`, `src/qcommon/cm_mesh.cpp`, and `src/qcommon/cm_staticmodel.cpp`:

- `CM_BoxTrace` / `CM_Trace` for point and swept-box traces, including `CM_TraceThroughTree`, `CM_TraceThroughLeafBrushNode_r`, and `CM_TraceThroughAabbTree` for brush and terrain traversal.
- `CM_PointContents` / `CM_PointContentsLeafBrushNode_r` for native brush-volume contents.
- `CM_TraceStaticModel` / `XModelTraceLine` for native XModel collision surfaces.

No native `cm_*` implementation was modified. This proves Castle data is consumed by the same CoD4 trace functions while the temporary Castle map is installed; it does not make Castle a running CoD4 server map.

## Adapted data and known source anomaly

| Structure | Source count | Native adapter count / handling |
|---|---:|---|
| Collision planes | 17,793 | 17,793 |
| Materials | 467 | 467; T4 surface and content flags translated/preserved |
| Brushes | 7,964 | 7,964 source brushes plus one empty safety sentinel |
| Brush sides | 22,219 | 22,219 |
| BSP nodes / leaves | 4,975 / 5,051 | 4,975 / 5,051 |
| Leaf-brush nodes | 13,337 | 13,337 |
| Leaf-brush references | 27,609 top-level; 27,704 across node-owned lists | 55,313 owned entries, preserving both arrays |
| Terrain vertices / triangles | 36,645 / 55,127 | 36,645 / 55,127 |
| Terrain borders / partitions / AABB nodes | 10,766 / 10,962 / 30,982 | 10,766 / 10,962 / 30,982 |
| Submodels | 75 | 75 |
| Static-model placements | 1,868 | 1,845 with native XModel collision surfaces; 23 have no collision data |

One leaf-brush entry references brush index `7964`, one past the 7,964 source brushes. It is the only out-of-range entry. Its node (`13336`) has zero contents and no world leaves reference it. The adapter records the anomaly and maps that index to an explicitly empty native brush; it fabricates no shape. The source has 64,570 brush winding vertices, which remain owned by the OAT Zone and are not consumed by CoD4's plane-based brush traces. T4 `nuinds` metadata (71,785 entries) is also retained by OAT but not used by IW3 CM.

T4 `PLAYER` and `TALL_GRASS` surface types have explicit translations to CoD4 flesh and foliage. Castle's 467 decoded materials did not use either extended type, so the run reported zero actual type translations. Contents use the same noncolliding/translucent clear mask applied by the native IW3 clip-map loader (`0xDFFFFFFB`).

## Native trace evidence

The final collision run used CoD4's multiplayer player hull `[-15, -15, 0]..[15, 15, 70]` for floor support, standing space, headroom, and surrounding sweeps. It tested 12 original `mp_tdm_spawn` / `mp_dm_spawn` origins and angles parsed from Castle's `MapEnts`.

| Check | Native result |
|---|---|
| Selected original TDM floor, player hull | `[3494, -2317, -36]` to `[3494, -2317, -356]`: fraction `0.547453`, hit `[3494, -2317, -211.18]`, normal `[-0.0057, 0.0301, 0.9995]`, contents `0x00000001`, `berlin_floors_rock_cobble3`, walkable. |
| Second terrain elevation, player hull | `[1096, -384, -268]` to `[1096, -384, -588]`: fraction `0.539446`, hit Z `-440.62`, normal `[-0.0220, -0.0528, 0.9984]`, solid contents, `okinawa_terrain_rock_mossy01_blend`, walkable. |
| Sloped terrain, player hull | `[570, -2020, -24]` to `[570, -2020, -344]`: fraction `0.561710`, hit Z `-203.75`, normal `[0.1614, 0.0012, 0.9869]`, solid contents, walkable. |
| Architectural wall, point trace | `[1096, -384, -360]` to `[1352, -384, -360]`: fraction `0.370881`, hit `[1190.95, -384, -360]`, normal `[-0.9907, -0.1061, 0.0851]`, contents `0x00002080`, `okinawa_walls_wood_tunnel4`. Two additional wall/clip traces also hit at fractions `0.487793` and `0.155762`. |
| Player-sized obstruction | `[1096, -384, -396]` to `[1064, -384, -396]`: fraction `0.817646`, hit `[1069.84, -384, -396]`, normal `[1, 0, 0]`, contents `0x08010000`, `clip_player`. |
| Open-air point ray | `[3494, -2317, 28]` to `[3494, -2317, 156]`: fraction `1.0`, no hit, no contents or surface. |
| Bullet-style ground ray | `[3494, -2317, 156]` to `[3494, -2317, -292]`: fraction `0.819904`, hit Z `-211.32`, normal `[-0.0057, 0.0301, 0.9995]`, solid contents, `berlin_floors_rock_cobble3`, walkable. |
| Static-model line trace | `static_okinawa_pagodalantern_b_main`, `[2021.33, -2439.69, -160.51]` to `[1847.77, -2439.69, -160.51]`: fraction `0.366163`, hit `[1957.78, -2439.69, -160.51]`, normal `[0.7653, 0.6421, 0.0454]`, solid contents. Two more axes also hit; all three attempted lines hit. |

Across the 12 spawn candidates, native full-world player-hull floor traces hit 6/12; terrain-only traces hit 7/12 at varied elevations; standing hulls were clear 12/12; headroom was clear 9/12; and 6/12 met the harness's floor-support, no-start-solid-floor, standing-space, and headroom criteria. It also ran 48 surrounding player-hull sweeps; 11 hit nearby geometry.

**Validated candidates:** index 41 `mp_tdm_spawn` `[3494, -2317, -164]`; index 5 `mp_dm_spawn` `[1096, -384, -396]`; index 11 `[1208, -800, -376]`; index 12 `[1044, -2078, -156]`; index 14 `[374.8, -2826.9, -164]`; and index 15 `[570, -2020, -152]`. Candidate 41 had a clear headroom test and all four nearby sweeps clear. Some other validated candidates had nearby directional obstructions, which are reported separately and were not treated as a spawn-volume overlap.

**Rejected by these checks:** index 6 `[1336, -460, -396]`, 7 `[1360, -1324, -396]`, and 8 `[1424, -1392, -396]` began their player-hull floor traces inside collision; indices 9 `[1164, -1148, -380]` and 10 `[1060, -1296, -380]` had blocked headroom and floor traces starting solid; index 13 `[36, -2860, -152]` started solid and had blocked headroom. These are original positions and were not relocated.

The same run found three solid brush-center `CM_PointContents` samples. At the spawn origins, the native query returned `0x10000000` (`CONTENTS_STRUCTURAL`); that bit is not part of CoD4's `MASK_PLAYERSOLID`. Terrain itself is queried by `CM_BoxTrace`; CoD4's native `CM_PointContents` path is brush-only and does not test terrain triangles.

## Preview, regression, lifecycle, and remaining limits

- Castle preview was exercised once with the permanent executable path. It uploaded 334,409 vertices and 726,135 indices, drew 148,797 world triangles plus 98,218 static-model triangles, submitted 202 successful indexed draws over the observed frame interval, and exited with code 0 after a normal window close. This visual run preceded build 70; the later build change only expanded collision diagnostic spawn sweeps, with no renderer source changes.
- Final build 70 succeeded incrementally to `C:\CODmashup\Build\KisakCOD-sp\Debug\KisakCOD-mp.exe` (20,070,912 bytes). MSBuild emitted one `C4806` warning in `src/client/cl_console.cpp:1483`; the target linked successfully.
- The final `mp_crash` regression passed: `Map startup complete: mp_crash (sv_cheats=0)`, normal `+quit`, exit code 0.
- The final Castle collision run passed and exited with code 0 after a bounded observation and normal window close. Earlier runs that queued `+quit` immediately after `wawcolltest` faulted during `R_ShutdownRenderCommands` (access violation at module offset `0x0032e3c6`). The final runner avoids that immediate-quit sequence; the cause of that timing-sensitive path has not been root-caused. Windows automatically created crash dumps under the user's CrashDumps folder during those failed attempts; those files were left untouched.
- Static model data is converted and validated with native `CM_TraceStaticModel`, but the diagnostic does not build CoD4's `cm_world` sector links or test static models as part of the combined server movement/weapon trace path. No server, player, weapon, bot, or gameplay map selection was started.
- No dedicated step-up movement sequence or real player movement was tested. The evidence covers actual floor slopes, player-sized wall sweeps, standing/headroom, and open space.

## Changed source and supporting evidence

Changed files:

- `src/database/db_t4_collision.cpp` — owned converter, lifetime guard, and native-query diagnostics.
- `src/database/db_t4_collision.h` — diagnostic entry-point declaration.
- `src/database/db_t4.cpp` — developer command `wawcolltest <map>` using the existing T4 Zone loader.
- `scripts/mp/CMakeLists.txt` — compiles the new adapter source.
- `scripts/mp/Test-MpStartup.ps1` — collision/render test cases, explicit paths, logging, and clean-exit assertion.

Supporting logs:

- `C:\CODmashup\Build\KisakCOD-parser-probe\b32-crash\castle_native_collision_build70.log`
- `C:\CODmashup\Build\KisakCOD-parser-probe\b32-crash\mp_crash_regression_build70.log`

Other relevant sources inspected: `src/database/db_t4_oat_adapter.cpp`, `src/database/db_t4_oat_adapter.h`, `src/qcommon/cm_load.cpp`, `src/qcommon/cm_trace.cpp`, `src/qcommon/cm_test.cpp`, `src/qcommon/cm_mesh.cpp`, `src/qcommon/cm_staticmodel.cpp`, `src/qcommon/cm_world.cpp`, `src/qcommon/qcommon.h`, and `src/bgame/bg_local.h`.
