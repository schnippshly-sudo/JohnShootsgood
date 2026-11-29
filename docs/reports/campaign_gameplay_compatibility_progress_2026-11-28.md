# JohnShootsgood Campaign Gameplay Compatibility Progress

Updated: 2026-11-28

## Working tree and authoritative runtime

- Source root: `C:\CODmashup\Sources\JohnShootsgood`
- Branch base: `e947df84e21b823300a7f7ea1497c18a0517ba88`; the worktree already contained extensive unrelated and in-progress changes before this goal. Preserve them.
- Unified Release: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release\`
- Experimental actor runtime: enabled in the existing CMake cache.
- Current foreground test session: `545426ca-05e0-4e10-919b-c597a565b143`, PID 12256, `bog_b`; the user tested the latest tank fix in this interactive build.
- Current runtime DLL SHA-256: `2CA306F14993D110BA617E58EC3F0E00EA945E84AAD38EEB7585C5D2BA4B852D`.
- Current executable SHA-256: `8AF7F8902B9C1888BAEBF3E546C9C6404A82C17E77F3FF0CC33631F2D1E44716`.
- Earlier verified crosshair capture: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\f63335f1-1099-4910-a6f4-70f3cc81129b\artifacts\capture_000055_frame_00002881.png`.
- Latest successful build log: `C:\CODmashup\Build\JohnShootsgood\unified\campaign-camera-crosshair-build.log`.
- Stable checkpoint: `C:\CODmashup\Backups\JohnShootsgood\campaign_gameplay_collision_checkpoint_20261128\` (runtime binaries/PDBs, tracked diff, all 108 untracked files, staged campaign and Bot Warfare mod assets, manifest).

## Implemented and checked

### Third-person reticle and ADS camera

- `CG_DrawCrosshair` now permits the normal HUD/flashbang/weapon/death gates during the campaign third-person dvar, including fully ADS states. Campaign weapons without a center reticle draw a small outlined fixed cross from the loaded HUD white material.
- The fallback is campaign third person only; ordinary first-person behavior and MP cheat-protected third person remain on the existing paths.
- The campaign camera uses the existing `cg_thirdPersonAngle` calculation. It sets the non-ADS angle to 0 and blends to a 15-degree offset using `fWeaponPosFrac`; no archived dvar is overwritten.
- A fresh `bog_b` capture showed the third-person body, one `bot0`, and a centered visible crosshair. Switching back to first person restored the viewmodel. ADS transition and offset direction remain unverified because the foreground test did not exercise ADS.

### Actor `maxhealth` script field

- The fresh runtime reproduced `animscripts/pain.gsc` line 182 with damage taken `91` and `maxhealth` undefined. This isolated the bad operand to `maxhealth`.
- MP client field registration overwrote the campaign actor field with the same class-map name. The actor `maxhealth` field is now re-registered after client fields, and non-actor player writes/reads route back through the MP client field setter/getter.
- The subsequent fresh `bog_b` run did not emit the earlier `pain.gsc` undefined/maxhealth exception during its sampled interval. A controlled damage event and visible pain animation have not yet been verified; do not count pain behavior as complete.

### Player trace masks

- Source inspection found missing braces in both client prediction and server PMove trace-mask setup. The `else` bound to the T4-only test, so an IW3 campaign player received `MASK_DEADSOLID` and never added `CONTENTS_ACTOR`.
- Alive campaign movement now adds `CONTENTS_ACTOR` on both prediction and server traces while retaining the native dead-player and ordinary MP masks.
- The user personally tested the new foreground build and reported that contact with campaign NPCs now works. This confirms the NPC side at gameplay level; sustained jitter and actor variants still need systematic measurement.
- `iw3_campaignPlayerCollisionDiagnostics` is an opt-in, rate-limited trace record for actor/vehicle/player contacts. It is rate-limited and opt-in; it was enabled during the earlier test session, but diagnostic contact lines were not captured. It is off in the latest foreground handoff.

## Tank collision update

The first test after the alive-player mask fix confirmed NPC collision but still found the Abrams pass-through and jitter. Source comparison then identified the specific missing path:

- Retail `bog_b` spawns vehicle groups with `_vehicle.gsc::vehicle_spawn`, which calls the `spawnVehicle` builtin.
- The unified runtime maps that builtin to `IW3Campaign_SpawnVehicle` in `g_scr_main_mp.cpp`.
- The wrapper called `SpawnVehicle` but did not attach the authored `script_vehicle_collmap`. A newly spawned land vehicle therefore retained `MASK_WEAPONCLIP` (`0x2080`) rather than the vehicle collision contents.
- The initial `G_VehiclesSetupSpawnedEnts` pass did not cover vehicles created later by the retail scripted spawn system.

I added campaign-only `SetupCollisionMap` calls after the `SpawnVehicle` builtin and in the post-initialization `G_VehSpawner` fallback. This uses the original CoD4 collision map for the tank rather than adding a substitute hull. The unified Release rebuilt successfully. On the resulting foreground build, the user reported: “yes collision with the tank seems perfect now.” Treat dynamic Abrams collision as user-validated for this build. No controlled startsolid/fraction log or timed jitter measurement was captured.

The `iw3_campaignPlayerCollisionDiagnostics` dvar logs actor, vehicle, and player PMove hits, and vehicle-map setup details when enabled. It was enabled in the earlier foreground test for a requested retest, but the current successful tank report followed the rebuilt runtime and did not include captured diagnostic records.
## Still outstanding

- Quantitative sustained contact and jitter measurements for NPCs and stationary/moving Abrams; the user reports the current build stops reliably against the tank.
- Native NPC melee animation and legitimate hit damage.
- A real actor damage event confirming pain fields and animation recovery.
- Companion path traversal around corners and obstacles; only existing open-area following/combat is confirmed.
- Ordinary NPC navigation and representative repeated path failure causes.
- ADS camera offset/transition visual verification.
- Actor allocation and ColorNumber investigation.
- Remaining gameplay errors: attachment tags, turret animation setup, static-model capacity, configstrings, vehicle deletion, sentient rank, local ping, bot lifecycle, and other log categories.
- `mp_crash` startup regression and any relevant shared-runtime regression checks after these changes.
- Final stable checkpoint, exact scripts/assets/runtime package, and fresh foreground handoff once the remaining requested work is verified.

## Fresh background runtime audit

The separate MCP-owned `bog_b` background session (PID 26084, session `c3ac083d-8356-4d7b-a08a-617335bd2ef3`) remained live during this audit; the user's foreground session was not touched. The game diagnostics currently report no recent engine or script errors. A read-only `jsg_actor_dump` reported eight live actors and five corpses; the sampled actors and corpse pool entries had valid DObjs and animation trees. This does not establish melee or pain behavior.

The session log contains two path failures for entity 1035 from `(5917.0, 1050.7, 30.0)` toward the same authored ally goal `(4715.5, 1839.0, -8.5)`, with nearest node 560. The current failure line does not identify the A* rejection reason, and the actor was not present in the later eight-actor dump. Further investigation needs an exact route/node connectivity sample before changing path selection.

The actor pool remains 32 slots. `Actor_Alloc` returns null when full; `SP_actor` only calls `Actor_FreeExpendable` and retries for entities with the authored force-spawn flag, then frees other failed actor entities. The current background log has no `Actor allocation failed` line, so the historical 17 failures still need a correlated allocation/spawn log and pool occupancy trace before concluding they represent exhaustion or changing pool policy.

## Melee and pain source trace

The human actor animation table loads the retail `animscripts/combat` and `animscripts/pain` scripts. `Actor_AnimCombat` selects the species combat script; the retail combat script dispatches `animscripts/melee::MeleeCombat`, whose `melee_1` animation calls the registered `melee` actor method at its `fire` notetrack. That method maps to `ActorCmd_Melee` and `Actor_Melee`; human actors use the native 64-unit `Weapon_Melee` trace. This confirms the intended native route is present in source, but does not prove the actor selects or completes it at runtime.

The native pain callback records damage amount, direction, hit location, weapon and means of death, then pushes `AIS_PAIN` when pain is enabled and a synchronized melee is not active. `Actor_Pain_Start` clears the path and assigns the human pain animscript. The actor class map contains both camel-case and lowercase `maxHealth` aliases; the lowercase entry is re-added after MP client-field registration. A current background check has no recent script errors, but a controlled nonlethal hit and visible pain/recovery sequence are still unverified. A brief background firing attempt did not change the sampled hostile actor's 150 health and is not counted as a pain test.

## Changed source files in this progress step

`src/bgame/bg_pmove.cpp`, `src/cgame/cg_draw_reticles.cpp`, `src/cgame/cg_world.cpp`, `src/cgame_mp/cg_main_mp.cpp`, `src/cgame_mp/cg_predict_mp.cpp`, `src/cgame_mp/cg_view_mp.cpp`, `src/game_mp/actor_runtime/game/actor_fields.cpp`, `src/game_mp/actor_runtime/game/actor_fields.h`, `src/game_mp/g_active_mp.cpp`, `src/game_mp/g_main_mp.cpp`, `src/game_mp/g_scr_main_mp.cpp`, `src/game_mp/g_spawn_mp.cpp`, and `src/game_mp/g_vehicles_mp.cpp`.

The current goal remains active. Preserve the running foreground session and all pre-existing worktree changes.

## Dynamic campaign vehicle setup finding (built; manual result positive)

Original CoD4 `bog_b_scriptgen.gsc` registers the M1A1 and T-72 vehicle types. Retail `_vehicle.gsc::vehicle_spawn` creates later vehicle groups with the `spawnVehicle` builtin. In this runtime that builtin resolves to `IW3Campaign_SpawnVehicle` in `g_scr_main_mp.cpp`, which calls `SpawnVehicle` but had no collision-map setup. `SpawnVehicle` initializes the new vehicle with `MASK_WEAPONCLIP` (`0x2080`). The existing `G_VehiclesSetupSpawnedEnts` pass covers entities present during map parsing, but not the later scripted spawn path. This is a strong candidate for the Abrams symptom: the human client predicts an `ET_VEHICLE` hull while the server entity still exposes weapon-only clip contents.

I added campaign-only `SetupCollisionMap` calls to both `IW3Campaign_SpawnVehicle` and the post-initialization `G_VehSpawner` path, plus opt-in vehicle-link diagnostics. The source is built into the current unified Release. The user manually confirmed the Abrams now stops them in the foreground test. Runtime separation of authored and dynamic vehicle instances, and repeated front/side/sustained contacts, remain unrecorded.







