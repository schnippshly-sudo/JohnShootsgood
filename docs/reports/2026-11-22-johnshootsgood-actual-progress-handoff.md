# JohnShootsgood Bog B Work: Actual Progress and Technical Handoff

**Audit date:** 2026-11-22 (America/Phoenix)  
**Scope:** Read-only audit of existing source, candidate artifacts, retained logs/reports, and the already-running isolated Bog B session. No game was launched, no build was run, and no gameplay/source files were changed for this report.

## 1. Executive summary

The prior goal's “complete” flag did not mean the eight gameplay requirements were all complete. The actual status is mixed:

- The active isolated candidate uses KisakCOD Miles **7.2e**, reaches Bog B gameplay, and reports successful sound initialization. The warning `WARNING: no alias prefix defined, using default` is still visible.
- The user has accepted the NPC animation tweening and settled corpse appearance visually in Bog B. The client animation tree now advances on the render-frame path; corpse tree/model/trajectory preservation fixes are present. The required full state, transition, cleanup, frame-rate, and performance matrices were not completed.
- The user has most recently confirmed a **green** crosshair and friendly name on Bog B friendlies, and a **red** crosshair on enemies. Current source contains one MP targeting path for actor and player snapshots. This is not evidence of the requested human-player behavior in ordinary MP, mixed human/NPC play, or every game mode. The current retained console only records world hits, not a targeted friendly/enemy diagnostic sample.
- The dynamic actor field-copy fix is present and compiled. A current Bog B actor dump found Griggs (`actor_ally_hero_mark_desert`) at 100,000,000 health, while ordinary Marines in the same dump had 150 health. The retail `magic_bullet_shield` also restores the shield health on pain. The provided prior diagnostic summary reports controlled-damage recovery and ordinary Marines remaining damageable. Survival through the complete opening firefight after the fix has not been demonstrated.
- A vehicle-team replication correction is present: `setvehicleteam` now updates the low team bits consumed by the MP compass, preserving owner bits. It has **not** been visually verified against a hostile helicopter. Helicopters spawning is user-confirmed; troop unloading and departure remain unverified and unproven.
- The Abrams spawns and moves off-screen early by user observation. Turret tracking, machine-gun combat, and the authored tank/car crush remain broken or unverified; no acceptance run proves them.
- The teammate-kill / waiting-screen incident was not proven to be friendly fire. In the retained incident, the server remained running while the client was inactive, with no mission-failure or friendly-fire log before recovery. `EXE_ERR_RELIABLE_CYCLED_OUT` occurred after issuing `map_restart` to that inactive session. The separate checkpoint gap is real: campaign save returns failure because the MP route has no complete world image.

The most useful next engineering work is: (1) finish a targeted actor/player crosshair matrix in ordinary MP and Bog B, with collision hit and HUD state recorded together; (2) run a controlled Griggs opening-firefight survival check after field-copy; (3) instrument the existing helicopter unload notify barrier; and (4) separately instrument the MP client reliable-command sequence when it leaves `CA_ACTIVE`. None should be conflated with the incomplete checkpoint implementation.

## 2. Verified accomplishments

### 2.1 Bog B startup and actual player state

The latest isolated session is PID **28976**, running the candidate executable from `C:\CODmashup\Build\JohnShootsgood\unified\war-pig\app\Release`. At audit time the existing process reported MP mode, `mapName=bog_b`, active client, running server, and an available D3D device. It was not launched or restarted for this investigation.

The current session's `jsg_actor_dump` after a prior same-map restart listed live actor entities, including Griggs and ordinary Marines. For example:

```text
JSG actor ent=1849 hp=100000000 team=2 class='actor_ally_hero_mark_desert' ... model='body_complete_sp_usmc_mark'
JSG actor ent=1850 hp=100000000 team=2 class='actor_ally_hero_vasquez_desert' ... model='body_complete_sp_usmc_vasquez'
JSG actor ent=1032 hp=150 team=2 class='actor_ally_marine_AR_m16grenadier' ...
```

That is direct server actor state, not a name inferred from a rendered model. The player HUD and nearby soldiers are visible in the game backbuffer captured in the same isolated session at frame 26,535. The user has separately confirmed player movement/combat and NPC-versus-NPC kills in Bog B. This establishes a working Bog B gameplay loop for those behaviors, not a completed campaign mission, checkpoint restore, or all-mode regression pass.

Evidence: `Build/JohnShootsgood/mcp-sessions/2633ae9e-2daf-4b6c-9fbb-598f57d4af8a/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` and `.../artifacts/capture_000005_frame_00026535.png`.

### 2.2 Miles 7.2e and audio diagnostics

The current candidate `mss32.dll` is product version **7.2e**, SHA-256 `54BDD8E2E633E1C751E2D88AFB2810BBAF60C85E385F4B1EFC00DC08F7F80486`. The protected `actor-release` copy has the same version/hash. The active candidate log says `sound system successfully initialized`; the warning `WARNING: no alias prefix defined, using default` remains. The earlier 7.0w test is historical and is not the current staged dependency. The active unified CMake staging rule takes Miles from the KisakCOD dependency tree and stages the provider files; no active-source 7.0w staging path was found in the current build rule. The earlier provider audit found the matching eight `.asi`/`.flt` providers byte-identical to KisakCOD upstream.

No audio warning suppression was found or introduced by this audit. Successful initialization is a bounded startup result, not a full audio quality test.

### 2.3 NPC animation tweening

The earlier MP problem was that snapshot/DObj synchronization could replace client actor animation state with the current server state, repeatedly resetting the client clip phase at the lower simulation cadence. The current MP path keeps a client actor tree, clones/rebuilds it when the client DObj changes, transfers new snapshot state, and then advances the client DObj in `CG_UpdateEntInfo` with render-frame time. `CG_T4ActorSyncAnimTree` now calls `DObjTransfer(serverObj, clientObj, 0.0f)`; zero residual time prevents that transfer from consuming a second delta before MP's render update.

The user has accepted the Bog B animation appearance as smooth. The retained technical samples also showed client clip transitions and normalized-time progression, but did not record a complete controlled walk/run, idle, aim/fire, blend, and multiple-refresh-rate matrix. No matched before/after CPU or GPU measurement exists. Treat visible tweening as accepted for the observed Bog B conditions; do not extend that acceptance to every actor state or performance condition.

Key functions: `CG_T4ActorSyncAnimTree` and `CG_UpdateEntInfo` in `src/cgame_mp/cg_ents_mp.cpp`; actor client tree setup/update in `src/game_mp/actor_runtime/game_mp/actor_mp.cpp`. The previous status audit contains the sampled clip/time values and capture references.

### 2.4 Corpse presentation

The user has accepted the corpse appearance. Retained Bog B captures show settled bodies with heads and limbs visible, and a later frame still contains a body while a Marine enters view. The actor dump also found corpse entities with a matching corpse-pool slot, DObj, and pooled animation tree.

Three specific MP/SP parity changes are present in the current source:

1. `G_DObjUpdate` selects the actor-corpse pool animation tree for `ET_T4_ACTOR_CORPSE`, matching the SP pool-tree path.
2. The actor-to-corpse clone preserves attached model/tag data, attachment collision flags, hide-part bits, and actor payload.
3. The MP ragdoll conversion records the source trajectory type before assigning the ordinary corpse trajectory. Previously the initial `TR_ACCELERATE` assignment could erase the active ragdoll trajectory before the preservation branch saw it.

These identify concrete state-loss paths addressed by the fixes; the old headless/T-pose symptom was not isolated to one unique line. Visual acceptance is for settled bodies. No captured sequence qualifies every death transition, multiple rapid deaths, intentional gibbing/expiry, or long-term cleanup.

Evidence and further source mapping are in `docs/reports/2026-11-21-johnshootsgood-runtime-status-audit.md` under the corpse sections, and the captured Bog B corpse views under `Build/JohnShootsgood/mcp-sessions/bog-b-corpse-camera-sides-20261122/`.

### 2.5 Campaign origin/snapshot correction

Commit `dd2278702fc1b01fbe7739ee388dce48fa1a144a` is the current `HEAD`. Its `G_InitGame` change sets the MP server map center to `[0,0,0]` for CoD4 campaign co-op maps before snapshots are sent. Before the fix the server retained a center from the prior MP map while the client reset its center on the new gamestate; relative-coordinate decoding displaced actors/vehicles by thousands of units. The retained before/after evidence shows server and client entity origins returning to the same world region after the correction.

The current source still includes the commit's `SV_SetMapCenter` call, the current MP runtime was built after that commit, and the latest Bog B candidate is active. No later source file is newer than the candidate MP runtime build timestamp. Preserve the fix. A new cross-map transition regression was not run during this audit.

## 3. Current unverified or incomplete features

- **Crosshair:** Bog B NPC green/name and red behavior have recent user visual confirmation. Human player targets, FFA behavior, spectators, ordinary `mp_crash` targeting after this build, mixed player/NPC targets, and the other supported MP modes are unverified.
- **Animation:** user visual acceptance is recorded, but complete state/refresh-rate/performance acceptance is open.
- **Corpses:** settled-body appearance is accepted; death transitions, pool reuse under stress, intentional removals, and cleanup remain incomplete.
- **Griggs:** field-copy and active shield state are present; a full opening-firefight survival result after the fix is not retained.
- **Helicopters:** spawn is user-confirmed. Radar hostility, authored passenger unloading, and departure are unverified. `jsg_vehicle_dump` saw only the Abrams at its observed post-restart time; that does not prove the intro helicopters never spawn.
- **Abrams:** spawn and early movement are user-confirmed. Turret tracking and machine-gun engagement remain broken/unverified. The car crush sequence is still reported as skipped/teleported and has no correction.
- **Checkpoint:** full CoD4 SP save/restore is absent on the MP-hosted campaign route. A few checkpoint serializer/archive files exist, but the running script API explicitly reports no complete world image.
- **Cross-mode regression:** no exact-current-DLL gameplay pass exists for `mp_crash`, Castle, or Nacht/Zombies. Older tests of those modes predate the latest MP runtime DLL.
- **Performance:** GPU and server tick time are unavailable from this build; no matched pre/post performance baseline exists.

## 4. Current build/source state

### 4.1 Latest tested process and candidate files

The latest inspected tested process is PID 28976 (the already-running isolated test session). Its loaded game modules and candidate files are under `C:\CODmashup\Build\JohnShootsgood\unified\war-pig\app\Release`:

| File | SHA-256 | Observed modified time | Meaning |
|---|---|---|---|
| `KisakCOD-Unified.exe` | `702E13FAB378D30F6AC70D3CA01376FC7C27C69B1A167E53655CE659FA938322` | Nov 21, 20:03 | Launcher loaded by PID 28976 |
| `KisakCOD-MpRuntime.dll` | `E52108D7380E08FE75643E58CF9EF3437E8757B9FB397ADB276023CD66A1C506` | Nov 22, 13:21:14 | MP runtime loaded by PID 28976; latest tested runtime |
| `KisakCOD-SpRuntime.dll` | `27AB58AD39D9E5235745A8E6C66CBDB26FDB9F02569821FC2D6DCBF2F05297DF` | Nov 22, 13:17:39 | SP runtime present in candidate |
| `mss32.dll` | `54BDD8E2E633E1C751E2D88AFB2810BBAF60C85E385F4B1EFC00DC08F7F80486` (7.2e) | Nov 21, 23:04 | Miles dependency |

The protected established Release remains separate at `C:\CODmashup\Build\JohnShootsgood\actor-release\app\Release`. Its MP DLL SHA-256 is `5D0CF7CE10F16CC37052D74F202CB3A2FA3089FAF15D15C1F64CB75165B2B23E`, EXE `035E7A4C6968E4464FAE3584E1E5D0FB8CCF624839A71B3ACC4235F03DE0589F`, and `mss32.dll` is the same 7.2e hash. It was not overwritten.

### 4.2 Source state and source-to-binary relationship

The authoritative tree is on branch `codex/waw-zombies-hud`, with `HEAD=dd2278702fc1b01fbe7739ee388dce48fa1a144a`. Before this report was created, `git status --short --untracked-files=all` contained 198 dirty paths: 147 tracked modifications and 51 untracked paths. This large working tree includes unrelated unified/WaW effects, script VM, checkpoint, session, rendering, and actor-runtime work; those changes are not attributed to the Bog B task here. No source file (`.cpp`, `.h`, `.cmake`, or `CMakeLists.txt`) was modified after the MP DLL's 13:21:14 build timestamp. PID 28976 loaded the DLL from this candidate directory and is active on Bog B.

This is timestamp and loaded-path evidence that the current candidate corresponds to the audited source state. There is no deterministic source manifest embedded in the DLL, so exact byte-for-byte source-to-binary provenance cannot be proven from the artifacts inspected. The current executable/runtime was not rebuilt as part of this read-only audit.

### 4.3 Current retained console evidence

Current log: `Build/JohnShootsgood/mcp-sessions/2633ae9e-2daf-4b6c-9fbb-598f57d4af8a/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log`.

It records successful sound initialization, repeated Bog B startup, and a checkpoint refusal. Present warnings include `WARNING: no alias prefix defined, using default`, `dvar 'ai_showFriendlyChains' doesn't exist`, repeated `Warning: abandoning const config string model slot for string ...`, and campaign `getent` misses for `introchopper1`/`introchopper2`. The user confirms the helicopters do spawn, so those early target lookup misses are not evidence of total spawn failure; Bog B falls back to `maps\\_vehicle::waittill_vehiclespawn`. The current diagnostics returned no recent engine or script errors. The current log search found no `EXE_ERR_RELIABLE_CYCLED_OUT`, script compile error, unknown method, or unknown function.

An older run's missing `maps/mp/bog_b_fx.gsc`, invalid `SSgt.` rank, unknown entity-type 252, and scoped `Too many visible static models` warning are recorded in the previous audit. They were not found in this active log sweep and should be treated as historical/uncorroborated on the latest run, not silently promoted to current defects.

## 5. Recent code-change audit

The only committed change in the reviewed recent history is the origin fix commit above. The changes described below are still uncommitted in the working tree. Because they were not committed independently, the Git history cannot reliably reconstruct every temporary edit that was later removed. Current diffs and retained reports establish what remains; they do not prove the details of every discarded intermediate version.

### `src/game_mp/g_spawn_mp.cpp`

`T4CoopEntityScriptFields` stores `script_linkname`, `script_noteworthy`, and a generic custom-field string map outside the ordinary script VM entity object. `G_DuplicateScriptFields` first calls `Scr_CopyEntityNum`, then calls `T4Coop_DuplicateEntityScriptFieldStorage`, which copies the sidecar storage for the source and destination entity numbers. `src/game_mp/actor_runtime/game/actor_spawner.cpp` calls `G_DuplicateScriptFields` when creating the actor from its spawner. This is the Griggs fix: the old copy moved VM fields but omitted campaign custom metadata, so `isHero()` could see no `script_noteworthy == "hero"` on the dynamic actor and skip the authored shield startup.

The fix applies to dynamic actor copies that use this shared `G_DuplicateScriptFields` path, including generic custom string fields. It is not proof that every independently-created/script-mutated actor path uses the same copy routine. See the next section for other metadata consumers.

### `src/game_mp/actor_runtime/game_mp/actor_mp.cpp`

This file contains the broad SP-derived actor service, not only the Griggs correction. Relevant current code includes client actor animation support, corpse/death integration, actor team replication, and the new crosshair-name publisher. `Actor_UpdateCrosshairName` samples each live actor no more often than every 250 ms, reads a script `name` string when present and otherwise uses the entity targetname, and updates a configstring only when the name changes. `Actor_Free` clears the name slot. `Actor_UpdateActorInfo` places the actor's sentient team into `entityState.lerp.u.actor.team` for snapshots.

`Actor_BeginPrediction`/`Actor_EndPrediction` save and restore animation tree, actor orientation/physics, and entity pose around a script prediction window. They are present in source, but the retained gameplay evidence does not establish which authored Bog B behavior calls them or qualify all rollback cases. The actor file also contains diagnostics/instrumentation added during the wider actor integration. The name sampling is bounded and configstring writes are change-driven; no overhead benchmark was made.

### `src/game/g_scr_vehicle.cpp`

This file contains several broader MP/WaW integration changes, not a single Bog B fix: six wheel-tag slots (including tank middle contacts), campaign vehicle sound-blend entities, WaW vehicle-definition loading, campaign `VEH_UpdatePath` sharing, and sound updates. The most recent helicopter-specific change is in `CMD_VEH_SetVehicleTeam`: after assigning `scr_vehicle_s::team`, it writes that value into the low two bits of the replicated `teamAndOwnerIndex` while preserving the upper owner index. This is necessary because the MP compass reads the packed snapshot field, whereas `setvehicleteam` previously changed only the server-side `scr_vehicle_s::team`.

The existing `G_SpawnHelicopter` initialization starts unowned scripted aircraft with packed team 0 (neutral), with a comment that authored `script_team` remains on the vehicle. The later script setter is therefore the required server-to-compass handoff. The code correction is built into the candidate, but hostile radar color has not been visually tested. The six-slot wheel table fixes the tank path's six-contact table access; it does not invent missing helicopter wheel tags.

### `src/game_mp/g_main_mp.cpp`

This file already has substantial actor/co-op initialization and authored campaign support. The last targeted addition immediately before the latest build is the on-demand `jsg_vehicle_dump [targetname]` command, registered beside `jsg_actor_dump` when the actor runtime is active. It prints current live server vehicle identity, packed compass team/owner, script team, path state, speed, target entity, origin, and model. It is read-only and invoked on demand; it adds no per-frame work. The current run used it and found one live `abrams` entity with `packedTeam=2`, `scriptTeam=2`, and speed 0 at the observed restart-time frame. It did not capture either intro helicopter in that dump.

`G_InitGame` also still contains the committed map-center reset from `dd22787`. That is the necessary origin correction; it is not a new last-minute change. No recent change to `g_main_mp.cpp` reverted it.

### Changes superseded or not reconstructable

The 7.0w staging experiment was superseded: candidate and protected builds now carry 7.2e, and active CMake stages from KisakCOD's dependency bundle. No active-source 7.0w stage path was found. The 7.0w failure log remains historical evidence. Other temporary source edits removed before this snapshot cannot be reconstructed from Git because the task changes remain uncommitted and no complete edit journal was present. The prior runtime report is stale about crosshair and Griggs status; later user confirmations and current actor dumps supersede those status bullets.

## 6. Complete original-goal acceptance matrix

| # | Requirement | Status | Evidence and unmet criteria |
|---:|---|---|---|
| 1 | Restore KisakCOD Miles 7.2e and matching providers | **Verified complete** for staging/startup | Candidate and protected `mss32.dll` are version 7.2e with the same KisakCOD hash; active Bog B log reports sound initialization. Full sound quality was not evaluated. |
| 2 | Smooth NPC animation tweening | **Partially complete** | User accepts the Bog B appearance; client-tree transfer/update path is in source and diagnostics show clip progress. All walk/run, idle, aim/fire, blend, frame-rate, and matched-cost conditions were not tested. |
| 3 | Correct NPC death/corpse presentation | **Partially complete** | User accepts corpses; captures and actor dump show intact settled bodies with pooled tree/DObj. Every death transition, ragdoll behavior, multi-death pool reuse, gib/expiry, and cleanup remain untested. |
| 4 | Crosshair identification and names for NPCs and human players across MP | **Partially complete** | User confirms green friendly/name and red enemy in Bog B NPC gameplay. Human players, ordinary `mp_crash` target behavior on this exact DLL, mixed scenes, FFA/spectator/alliance rules, and other modes remain unverified. |
| 5 | Restore Griggs protection while ordinary allies remain damageable | **Partially complete** | Dynamic custom-field transfer is present; live Griggs dump shows 100M health while ordinary Marines show 150. The supplied prior diagnostic summary reports controlled damage recovery. Complete opening-firefight survival after the change is not proven. |
| 6 | Hostile helicopter radar, troop deployment, departure | **Partially complete** | User confirms helicopters spawn. The packed team handoff correction is present but not visually verified. Passenger unload and departure remain unresolved/unverified; tag warning is not a spawn blocker per user observation. |
| 7 | Abrams turret aim and machine-gun combat | **Partially complete** | Abrams spawn/movement is user-confirmed and authored turret methods/path are present. Actual aiming, target acquisition, and firing are still reported missing; no live combat acceptance evidence. |
| 8 | Tank/car crush | **Not implemented as a working MP behavior** | Retail GSC uses authored `tank_crush` node/animation sequence, but current gameplay is reported to skip/teleport past the car. No fix or successful visual test is present. |

None of the eight failures should be relabeled “complete” from compilation or entity presence alone.

## 7. Remaining gameplay defects

### A. Green friendly crosshair and friendly name display

**Status:** Bog B NPC behavior has user visual confirmation; system-wide behavior remains unverified.

The MP scan is `CG_ScanForCrosshairEntity` in `src/cgame_mp/cg_draw_mp.cpp`. It traces `MASK_PLAYER_VISIBILITY | CONTENTS_ACTOR`, resolves the hit with `Trace_GetEntityHitId`, accepts both `ET_PLAYER` and `ET_T4_ACTOR`, rejects dead player/actor snapshots, and reads teams from player `clientinfo` or the actor snapshot. Campaign co-op maps the local player and `TEAM_FREE` co-op players to Allies; actors carry replicated sentient team metadata.

The scan sets weapon flag `0x8` for friendly targets and `0x10` for hostile targets. `CG_CalcCrosshairColor` in `src/cgame/cg_draw_reticles.cpp` turns those flags into green/red RGB values; `CG_DrawCrosshairNames` displays a friendly actor's configstring name or a friendly player's client name. The server samples actor `name`/targetname on a 250-ms interval and sends only changes through `CS_T4_ACTOR_NAMES_BASE`.

**Plausible remaining boundary:** the current FFA branch treats two `TEAM_FREE` human entities as same-team/friendly. That needs validation against the intended free-for-all rules, not automatic acceptance. Actors are only classified as Axis/Allies when that is their replicated team; actors in a free-team-only mode stay neutral in this path. These are source-derived risks, not observed failures. The current retained console's trace sample was a world hit (`hit 2174`, `type -1`, default white) and contains no actor-name diagnostic; it is not a test of an aimed-at combatant. The user's later Bog B visual confirmation is still valid for that test condition.

**Smallest next validation:** record one controlled aim on a friendly NPC, enemy NPC, human teammate, enemy human, and neutral/world entity in Bog B plus an ordinary `mp_crash` match. Capture the actual hit entity/type/team, weapon flags, config/client name, and rendered RGB in the same samples. Do not change team rules until the player/NPC matrix identifies a real wrong branch.

### B. Actor metadata and other named/scripted NPCs

The field-copy defect was structural: the campaign custom entity fields are in the `T4CoopEntityScriptFields` sidecar, not all stored in the VM entity object. Copying only via `Scr_CopyEntityNum` omitted the sidecar. This could drop `script_noteworthy`, `script_friendname`, and other dynamic string keys when an actor was instantiated from a spawner.

The retail Bog B `isHero()` checks `self.script_noteworthy == "hero"`; `spawn_starting_friendlies` tests the newly spawned friend and starts `magic_bullet_shield` only when that is true. Retail `_names.gsc` maps `script_friendname` to `self.name` and resolves the rank. Thus the same lost spawner fields could suppress the shield and personalized name/rank. The generic MP actor-spawner duplicate now copies the full field sidecar. It should cover actors using that creation path in other maps; actors created through a different path, or whose field is assigned only after spawn, need separate inspection.

Concrete source examples worth checking next are Bog B's Griggs/Mark (`script_noteworthy=hero` and friendly naming), the Bog B hero helper and script-noteworthy role spawners (for example RPG/tank roles), and `village_assault_code.gsc` / `village_defend.gsc` where Gaz and Price use hero-list logic. This is a targeted risk list, not evidence that all of those characters currently fail.

**Smallest next validation:** compare a few live actors from the initial opening spawner list against their spawner fields: Griggs, one `script_friendname` Marine, one role/script_noteworthy actor. Record source spawner entity number, dynamic actor entity number, retained custom-field values, shield state/health, and eventual name. Do not expand this into an all-map metadata audit unless one sampled field fails.

### C. Bog B mission progression, friendly fire, and checkpoint/restart

The retained incident report says the client was on `bog_b`, server running, but `clientActive=false`, and displayed `COOP — bog_b — Waiting for other players...`. Before recovery, the console had no CoD4/T4 mission-failed or friendly-fire message. That means a teamkill was not established and the server had not been shown to restart.

The later recovery `map_restart` caused a new server initialization and `CL_CGameNeedsServerCommand: EXE_ERR_RELIABLE_CYCLED_OUT`; that client function errors when a requested reliable command number has fallen more than the 128-command history window behind `serverCommandSequence`. The error proves stale/overrun reliable command history at that time. It does not show that the original enemy kill caused the inactive client. The two failures are sequentially associated, not causally linked.

Separately, `IW3Campaign_SaveGameNoCommit` returns `-1` and logs that the unified checkpoint has no complete world image. `IW3Campaign_MissionFailed` schedules a same-map `fast_restart` after three seconds because SP checkpoint restore is not integrated. The checkpoint scaffolding in the tree does not establish an end-to-end campaign restore.

**Most useful next diagnostic:** on a single controlled reproduction, log damaged target entity/team, attacker/client/team, damage MOD, and the actual friendly-fire script notification; at the same time record client connection-state transitions and the server reliable sequence/ack values immediately before leaving `CA_ACTIVE`. Preserve the log before recovery. This distinguishes target misclassification, an authored mission-failure path, client disconnect/state drop, and reliable-command overrun without guessing. Do not test checkpoint recovery in the same run.

### D. Enemy helicopters

Retail `_vehicle.gsc` calls `vehicle setvehicleteam(vehicle.script_team)` after the aircraft spawns. `G_SpawnHelicopter` initializes the packed snapshot field from its owner or neutral when it has no owner. The MP compass reads the packed low two bits; previously the script setter updated only `scr_vehicle_s::team`. The current change writes the script team to those low bits while preserving upper owner bits, which is the right code boundary for the green/friendly radar symptom.

Bog B's `ignored_till_fastrope` waits on the vehicle's `"unload"` notify. Retail `_vehicle.gsc::unload_node` sends `"unload"` and, when passengers are unloadable, waits for `"unloaded"` before resuming the path. This is a concrete synchronization barrier for deployment/departure: a missing or mismatched passenger unload completion would hold the authored path. The current logs show lookup misses for `introchopper1`/`introchopper2`, but the script has the `waittill_vehiclespawn` fallback and the user confirms the helicopters spawn. The current run does not log passenger-count/notify completion, so it cannot establish which side of that barrier is failing.

The historical `Script vehicle [introchopper1] needs [tag_wheel_front_left]` warning should not be treated as proof the aircraft cannot spawn. The user explicitly confirmed successful helicopter spawning and asked to leave tag concerns aside. No tags were invented. Next, inspect the vehicle's authored `script_team`, packed snapshot bits, path node, riders, and `unload`/`unloaded` notifications in a single timed event trace; then visually verify red/hostile radar and departure.

### E. Abrams turret and car crushing

The user has observed that the Abrams spawns and moves off-screen early. The current vehicle dump in the isolated session found the `abrams` script vehicle and matching team values, but it was stationary at the moment of that dump. This was not a turret or crush test.

Retail `bog_b.gsc` explicitly uses `setturrettargetent`, waits for `turret_rotate_stopped`, and runs `maps\\_vehicle::tank_crush` against authored crush nodes/animations. `g_scr_vehicle.cpp` has registered turret target/fire methods and the campaign path controller; no missing-method failure is present in the latest log. The remaining likely boundaries are target/tag resolution, turret orientation/snapshot update, turret-fire notification/weapon execution, and path/animation synchronization. These are candidates, not a proven root cause.

For the tank gun, the next efficient probe is a single scripted target sequence logging `targetEnt`, `tag_aim`/turret angles, rotation-stop notification, `fireTime`, firing notify, weapon/damage event, and snapshot state. For the crush, record the authored approach node, every server path origin/time through the crush node, `tank_crush` animation start/end, truck origin/animation, and the corresponding client snapshots. Fix the first divergence; do not teleport or replace the car and do not invent generic autonomous AI.

### F. Other current and historical runtime issues

Current active-session messages:

- `WARNING: no alias prefix defined, using default` — audio diagnostic remains visible; not a startup failure.
- `dvar 'ai_showFriendlyChains' doesn't exist` — a script/debug dvar expectation is unmet; gameplay impact has not been measured.
- repeated `Warning: abandoning const config string model slot for string ...` for vehicle damage parts and other model strings — current and unresolved; the log alone does not prove which model slots are dropped or the effect on these vehicles.
- `Campaign getent targetname miss ... introchopper1/2` — current timing misses; content later uses a spawn-wait fallback, and the user sees helicopters spawn.
- `IW3 campaign save request refused: the unified checkpoint has no complete world image yet.` — current and a genuine save/restore implementation gap.

Older missing FX, invalid rank, and unsupported entity-type warnings are recorded in the previous status report but were not present in the active log search. Do not suppress them; reclassify only after they reappear in an exact-current-build run.

## 8. Lightweight technical root-cause findings

### 8.1 What is known versus inferred

**Known:** MP crosshair trace and HUD code accepts both players and actor snapshots; actor team is replicated; actor names are sent by configstring; the user sees correct Bog B NPC colors/name. **Unknown:** ordinary human-player behavior and mode-specific alliance behavior. The code's FFA same-team condition is the first narrow place to test.

**Known:** dynamic actor metadata is stored in a sidecar and now copied with the actor spawner's generic duplicate operation; current Griggs has the hero actor class and 100M health. **Inferred:** the pre-fix omitted sidecar caused the initial shield check to miss Griggs because `isHero()` saw no `script_noteworthy`. That matches source structure and prior diagnostics. **Still unproven:** every relevant spawn route uses this helper and Griggs survives the whole opening fight after the fix.

**Known:** the waiting screen corresponded to client-inactive/server-running state; no mission-failure log preceded recovery. Reliable-cycle-out was raised by the client after `map_restart`, when the requested server command had aged out of its 128-entry history. **Unknown:** why the client first left active gameplay and whether an incorrect damage-team classification occurred. The error should not be attributed to the enemy kill without the damage and reliable-sequence trace.

### 8.2 Shared SP/MP boundary

Several defects share a broad integration shape: CoD4 SP scripts assume per-entity custom fields, an SP client animation update cadence, SP vehicle path/notify ordering, and full checkpoint state. MP uses separate snapshot/team/command buffers and separate render-frame updates. Existing fixes bridge individual boundaries (field sidecar copy, actor snapshot team/name, zero-residual animation transfer, packed vehicle team, origin center). The remaining tests should continue to target these boundaries directly rather than add unrelated method stubs or map-only visual workarounds.

## 9. Recommended next development priorities

1. **Crosshair qualification:** run the small friendly/enemy/world matrix with NPCs and humans in Bog B and `mp_crash`. Record trace hit, entity type, resolved team, name source, `weapFlags`, and pixel/RGB result. Decide only from that evidence whether the remaining problem is FFA/team logic, snapshot metadata, or HUD display.
2. **Griggs and nearby actor fields:** verify Griggs through the actual opening firefight after this compiled field-copy fix; in the same bounded run check one named Marine and one script-noteworthy actor. Confirm ordinary Marine damage remains normal.
3. **Client drop diagnosis:** keep friendly-fire classification and reliable-command state capture in one reproduction; do not conflate the reliable restart error with campaign checkpoint restore.
4. **Helicopter event trace:** after priorities 1–3, inspect packed hostile team plus vehicle path/rider/unload notify sequence. Preserve user confirmation that the helicopter models spawn; do not revisit wheel tags without new evidence.
5. **Tank sequence:** last, instrument the authored turret target/fire and `tank_crush` node/animation/snapshot sequence. No generic AI, teleport, or instant replacement.
6. **Cross-mode regression:** only after shared code changes, check ordinary `mp_crash`, WaW Castle, and `nazi_zombie_prototype` on the exact candidate build. Keep the protected Release unchanged.

## 10. Test strategies and regression risks

- **Do not trust old-build passes for the latest DLL.** The active MP runtime was rebuilt Nov 22; older `mp_crash`, Castle, and Nacht checks predate it.
- **Keep the origin reset.** The campaign center must be set before first campaign snapshot on both same-map and MP-to-campaign transitions.
- **Preserve ordinary MP behavior.** Crosshair change tests must include player-vs-player teams and FFA, and actor traces should remain gated to the actor capability where feasible only if that does not undo the user's all-MP requirement.
- **Preserve metadata semantics.** Actor sidecar fields should be cleared when entity slots are reused, copied at actor creation, and not leaked from recycled spawners. Test both `script_friendname` and `script_noteworthy`; ordinary actor fields must not be overwritten by the sidecar.
- **Avoid changing reliable/checkpoint behavior in one patch.** The current client overrun error and absent checkpoint world image are separate subsystems.
- **For vehicle fixes, preserve authored sequence.** Test team packed bits, passenger attach/detach, path node reach, turret rotations, fire events, and car animation separately; a spawned vehicle is not proof the authored interaction runs.
- **Performance claim limit:** crosshair trace is in the render scan; actor name lookup is throttled to 250 ms per actor with configstring writes only on value changes; vehicle dump is on demand. No GPU or server-tick cost was measured.

## 11. Source paths, excerpts, logs, and evidence references

### Crosshair data path

```cpp
// src/cgame_mp/cg_draw_mp.cpp: around CG_ScanForCrosshairEntity
traceMask = MASK_PLAYER_VISIBILITY | CONTENTS_ACTOR;
CG_TraceCapsule(..., traceMask);
// ET_PLAYER team comes from clientinfo; ET_T4_ACTOR team from actor snapshot.
```

```cpp
// src/cgame_mp/cg_ents_mp.cpp: CG_T4ActorSyncAnimTree
DObjTransfer(serverObj, clientObj, 0.0f);
```

```cpp
// src/game_mp/g_spawn_mp.cpp: G_DuplicateScriptFields
T4Actor_DuplicateScriptFieldsImpl(dest, source); // Scr_CopyEntityNum
T4Coop_DuplicateEntityScriptFieldStorage(dest->s.number, source->s.number);
```

```cpp
// src/game_mp/g_scr_main_mp.cpp: IW3Campaign_MissionFailed
s_iw3CampaignMissionFailureTime = level.time + 3000;
Com_PrintWarning(... "retrying the current map in 3 seconds; SP checkpoint restore is not integrated.");
```

### Key source locations

- `src/cgame_mp/cg_draw_mp.cpp:346` — MP trace/team classification; `:1419` — friendly name presentation.
- `src/cgame/cg_draw_reticles.cpp:483` — weapon flags to red/green/default crosshair color.
- `src/cgame_mp/cg_ents_mp.cpp:1512` — actor/corpse snapshot animation transfer; current `DObjTransfer(..., 0.0f)` at `:1545`.
- `src/game_mp/actor_runtime/game_mp/actor_mp.cpp:104` — actor name sampling/configstring; `:1614` — call from actor think; `:2057` — actor snapshot information/team.
- `src/game_mp/g_spawn_mp.cpp:292-340` — campaign sidecar and dynamic actor field duplication; `:429-475` — generic custom field storage/registration.
- `src/game_mp/g_main_mp.cpp:517-556` — on-demand vehicle dump; `:559` onward — actor/corpse dump; `:652-685` — command registration; `G_InitGame` retains the committed origin reset.
- `src/game/g_scr_vehicle.cpp:2293-2333` — `CMD_VEH_SetVehicleTeam` and packed compass-team update; `:3895` onward — shared vehicle path update.
- `src/game_mp/g_scr_helicopter.cpp:729-735` — owner/neutral initial packed team.
- `src/game_mp/g_scr_main_mp.cpp:4597-4615` — campaign save failure; `:4747` onward — mission-failure retry.
- `src/client_mp/cl_cgame_mp.cpp:231-261` — client reliable command range check and `EXE_ERR_RELIABLE_CYCLED_OUT`.
- `D:\SteamLibrary\steamapps\common\Call of Duty 4\raw\maps\bog_b.gsc:405` onward — initial friendly spawners; `:452` — fast-rope unload wait; `:1944-1964` — second tank/car crush sequence.
- `D:\SteamLibrary\steamapps\common\Call of Duty 4\raw\maps\_vehicle.gsc:829, 1729, 4116-4148, 4510` — authored vehicle path, team, unload barrier, and tank-crush helper.
- `D:\SteamLibrary\steamapps\common\Call of Duty 4\raw\maps\_names.gsc:289-293` — `script_friendname` to actor name/rank.
- `D:\SteamLibrary\steamapps\common\Call of Duty 4\raw\maps\_utility.gsc:1415-1480` — retail `magic_bullet_shield`, including the default 100,000,000 health and pain loop.
- `docs/reports/2026-11-21-johnshootsgood-runtime-status-audit.md` — dated prior animation, corpse, crash, audio, and build evidence; several status bullets were superseded by later user confirmation.
- `docs/reports/bog_b_spawn_fix/Bog_B_Spawn_Origin_Fix_Handoff.md` and its `evidence/` folder — before/after origin values and direct Bog B startup evidence.
- Current isolated console: `Build/JohnShootsgood/mcp-sessions/2633ae9e-2daf-4b6c-9fbb-598f57d4af8a/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log`.
- Current-session player view: `Build/JohnShootsgood/mcp-sessions/2633ae9e-2daf-4b6c-9fbb-598f57d4af8a/artifacts/capture_000005_frame_00026535.png`.

**Audit conclusion:** useful work exists and multiple Bog B behaviors are visibly accepted, but the previous goal's all-eight completion claim is not supported. The system-wide MP crosshair matrix, post-fix Griggs survival through the opening fight, helicopter deployment/departure, tank turret combat, and tank/car crush remain incomplete or unverified. Keep work isolated in the candidate and leave the protected Release untouched.
