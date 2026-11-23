# SP-to-MP Gameplay Runtime Unification Investigation

**Audit date:** 2026-11-22 (America/Phoenix)  
**Source:** `C:\CODmashup\Sources\JohnShootsgood`, `HEAD=dd22787` (`Fix CoD4 campaign snapshot origin center`) plus a large, pre-existing dirty working tree.  
**Purpose:** read-only architectural investigation; this report is the only file written for this investigation. No source, build rules, binaries, retail assets, or deployment files were changed. No build or game session was started for this investigation.

## Executive summary

The desired end state is feasible: the MP-derived runtime can own CoD4 campaign, conventional CoD4 MP, co-op, and the existing WaW routes. The current executable does **not** have that architecture yet. It hosts two full, independently compiled game runtimes and chooses between them. A special `coopmap bog_b` path boots an experimental CoD4 campaign session in MP; the normal Singleplayer frontend and campaign menu still belong to the SP runtime.

The MP runtime now contains substantial campaign-capable code: a session descriptor and gameplay capabilities; an IW3 campaign script dialect; actor, sentient, navigation, animation, corpse, vehicle-path and turret adapters; campaign map/entity loading; and player, snapshot, HUD and script compatibility work. The most concrete gameplay evidence is still one partial Bog B route. The latest handoff records active player control/combat and NPC kills, user-confirmed ally/enemy crosshair colors and names, user-accepted actor animation/corpse presentation, and a campaign origin/snapshot fix. The same handoff says mission completion, campaign transitions, a genuine save/restore, tank combat/crush, helicopter deployment, and exact-current-build CoD4 MP/WaW regressions remain open. It does not claim a completed mission.

The largest blockers are not DLL naming or build mechanics. They are: incomplete script semantics and receiver coverage; campaign player damage/view/cutscene/session behavior; human actor and vehicle interaction; mission progression beyond the one-map experimental entry; full save/checkpoint capture and restore; and the normal SP menu still dispatching into the SP runtime. Removing the SP DLL now would make the normal default launch fail at runtime initialization; an MP-only campaign boot can be started with the special `--coopmap bog_b` route, but that is not the normal campaign UI or complete campaign functionality.

**Recommendation:** keep the MP server/client/snapshot lifecycle as the eventual gameplay owner. Keep one common VM implementation and state in that runtime, but define explicit campaign, conventional MP, and T4 capability registrars/policies instead of copying the SP registry wholesale or accumulating map-name shims. Move SP behavior as cohesive capabilities with explicit adapters for the MP entity/client/wire contracts. Migrate menu dispatch only after campaign lifecycle, progression, persistence, and regressions pass. Preserve the SP target and fallback until those gates pass.

## Evidence labels and limits

- **Source fact** means directly visible in current source/build configuration, including uncommitted changes.
- **Observed behavior** means supported by retained game logs/captures or explicit user confirmation recorded in the 2026-11-22 progress handoff. Those observations may belong to a candidate binary rather than every current source edit.
- **Unverified** means code exists or startup reached a state, but the end-to-end behavior has not been demonstrated.
- **Proposal** means future work, not present capability.

There is a material source/binary boundary: `HEAD` is `dd22787`, but the working tree contains many modified and untracked engine files. A retained spawn-fix handoff records a tested MP candidate DLL SHA-256 of `0DFA761801F27FAF3D8F796FA47290EB2AC01F12E95027D9335DB4BFC65760EF`. The later Nov. 22 handoff describes a candidate session and says it was not rebuilt during that audit. No source manifest ties every current dirty file to that DLL. Therefore this report treats current code presence, candidate integration, and behavior as separate evidence columns; it does not assert that every dirty source edit is in the tested binary.

## 1. Current executable and DLL architecture

```text
KisakCOD-Unified.exe (small Win32 host; window/input/settings/dispatch)
  ├─ LoadRuntime(SP) ─ LoadLibrary("KisakCOD-SpRuntime.dll")
  │    └─ KisakUnifiedGetRuntimeApi → SP-specific Com_Init / Com_Frame / Com_Shutdown
  │         ├─ SP server + local client + SP cgame/UI
  │         ├─ SP game state, entity/client layouts, script registrars
  │         └─ SP save/checkpoint and mission lifecycle
  └─ LoadRuntime(MP) ─ LoadLibrary("KisakCOD-MpRuntime.dll")
       └─ KisakUnifiedGetRuntimeApi → MP-specific Com_Init / Com_Frame / Com_Shutdown
            ├─ MP server + network/local client + MP cgame/UI
            ├─ MP game state, entity/client layouts, script registrars
            └─ MP snapshots, gametypes, actor runtime, T4/OAT adapters

Host frames only the selected runtime. Both HMODULEs may remain loaded in the
same process; each DLL owns its own statics/globals and engine allocations.
The host API transfers host-level controls, not a world, VM, entities, or save.
```

| Question | Current answer and evidence |
|---|---|
| What does the executable own? | `unified_host.cpp` owns runtime module handles, selection, top-level frame loop, shared window/input handoff, shared settings, and host callbacks. It does not own gameplay entities or script state. `unified_runtime_api.h` exposes lifecycle/frame/window/audio/settings/map/console/diagnostic calls, not a game-world interface. |
| What do the DLLs own? | Each module contains a full engine build from common files plus one SP or MP manifest, including independent client/server/game/renderer/sound/database/script globals. The runtime API enters that module's engine. |
| Are source files shared? | Many source files are in `common_files.cmake` and compiled into **both** DLLs. That means duplicated machine code with per-module static state, not shared runtime state. The compiler/VM source is common, but each module has separate `scrVmPub`, `scrVarPub`, pools, registrars, and script objects. |
| Can both DLLs be loaded? | Yes. The host loads each on demand, caches its handle/API, parks the old runtime and frames the selected one. The modules are not a single engine; they can retain independent state. The host eventually calls its module cleanup at process exit. |
| Which runtime owns active systems? | In SP mode, SP owns the SP server, local client, renderer, sound, VM, and game world. In MP mode, MP owns the MP server/client, renderer, sound, VM, and game world. The host controls which receives frames. No entity or VM transfer occurs during a switch. |
| Which code chooses the runtime? | `unified_host.cpp:336-355,793-819,1388-1460,1531-1618` handles initial map classification, `LoadLibraryA`, API validation, startup, and destination switching. `unified_runtime.cpp:479-581` wraps map routing inside each runtime. |

The unified CMake target calls `add_kisak_unified_runtime(SP)` and `(MP)`, compiles the common source lists twice, adds exactly one mode define (`KISAK_SP` or `KISAK_MP`) per DLL, emits both DLLs, and makes the executable depend on both targets (`scripts/unified/CMakeLists.txt:45-85,154-164,216`). These are x86 modules. The executable itself dynamically loads a sibling runtime; its direct CMake link set is only `shell32` and `advapi32` (`:163`). Runtime dependencies such as Miles, Bink, Steam, DirectX, OAT libraries, and Windows multimedia libraries are separate from the SP gameplay DLL question.

The API export used by the host is `KisakUnifiedGetRuntimeApi`; the host checks `abiVersion` and `mode` (`unified_host.cpp:793-819`). The API's function table is in `unified_runtime_api.h`. Removing SP from the final build requires changing both target/deployment dependencies and the host's SP selection paths, but Miles or other third-party dependencies are a separate decision and are not implied to be statically merged.

### Initialization and ownership sequence

```text
WinMain
  → ParseArguments / IsSupportedMap
  → RuntimeForMode
  → LoadRuntime (DLL + API version/mode check)
  → InitializeRuntime (runtime-specific home path and engine command line)
  → runtime.initialize → mode-specific engine initialization
  → selected API.frame → that runtime's Com_Frame / server + client frame

runtime map command
  → Unified_Map_f / RouteMap
  → current-mode command OR host KISAK_UNIFIED_REQUEST_SWITCH callback
  → park previous runtime; disable input; initialize/reuse destination
  → activate audio/window/input; queue map; frame destination
```

Switching can be visually quick after a runtime/frontend is already initialized, but it is **runtime switching**, not one shared live session. It parks/shuts down some engine services and selects another independent world. Both runtimes may remain resident. Current code must demonstrate safe repeated SP↔MP initialization, resource release, and callback/thread quiescence before any claim of near-instant, state-preserving switching. `unified_runtime.cpp:646-799` guards initialization and parks via `Com_Shutdown`; host `unified_host.cpp:1537-1618` handles handoff. Existing timing logs measure transitions, not correctness or shared state.

## 2. Runtime selection and Singleplayer menu dispatch

| User action | Current dispatch |
|---|---|
| Launch with no map | Starts in SP mode by default. The host then attempts to preload MP frontend (`unified_host.cpp:1388-1423`). The visible default menu is the SP frontend. |
| Select Singleplayer from MP UI | MP UI invokes `startSingleplayer` (`ui_mp/ui_main_mp.cpp:2900,3017`); `CL_startSingleplayer_f` in unified builds requests host switch to SP (`client_mp/cl_main_mp.cpp:2368-2374`). Host loads/activates `KisakCOD-SpRuntime.dll` if needed. |
| Select Multiplayer from SP UI | SP UI queues `startMultiplayer` (`ui/ui_main.cpp:2420-2422`); `CL_startMultiplayer_f` requests MP through the host. The host loads/activates `KisakCOD-MpRuntime.dll`. |
| Start/select campaign mission in normal SP UI | SP mission UI and SP game/server path issue `spmap`/`spdevmap`, `loadgame`, and `loadgame_continue`. The map route is SP-owned (`ui_main.cpp:2264,2368-2375`; `g_main.cpp:1364-1420`; `sv_ccmds.cpp:1145-1169`). No menu action redirects this campaign into the MP campaign descriptor. |
| Console `map bog_b` / `map bog_a` | Host classifier routes these known maps to SP by default (`unified_host.cpp:336-355`). Within an active MP campaign descriptor, MP `ModeForMap` can retain a campaign map in MP, but that descriptor is only established by the experimental campaign route. |
| Experimental CoD4 campaign launch | `--coopmap bog_b` selects MP at host startup and queues `coopmap bog_b`; MP command requires this boot map when no campaign is active (`unified_host.cpp:604-657,1388-1450`; `unified_runtime.cpp:597-628`). It bypasses the SP frontend/menu. |
| Standard MP map | `mp_crash` selects MP; the unified `map`/`devmap` wrappers dispatch the authoritative MP server command. |
| WaW map/campaign content | Current unified host classifies recognized T4 retail maps into MP (`unified_host.cpp:336-355`). `--waw` also starts MP. T4 world parsing and asset access use the OAT-backed T4 provider, with gameplay/session adapters. This establishes routing and code presence, not complete WaW campaign behavior. |
| Return to menu | Host request parks the source runtime and activates the destination runtime's main menu (`unified_host.cpp:1537-1618`). It does not transfer campaign progress or game state. |
| Load existing campaign save | Normal `loadgame`/`loadgame_continue` are SP server commands and use SP save memory. MP's campaign compatibility handlers do not implement import/restore. |

**What prevents Singleplayer menu exclusivity today:** the host's default frontend is SP; the SP UI and SP `spmap`/save commands own campaign selection; `startSingleplayer` explicitly switches to SP; the campaign session is a separate MP-only `coopmap bog_b` route; the MP route has not implemented the complete SP lifecycle, mission set, or persistence. This is a routing and behavior gap, not a limitation in the host ABI that makes a future MP-only route impossible.

## 3. SP versus MP subsystem ownership matrix

| Subsystem | SP implementation | MP implementation | State and retirement assessment |
|---|---|---|---|
| Entity/client/world | SP `game/g_main.cpp`, SP manifests, SP entity/client definitions. | `game_mp/g_main_mp.cpp`, `server_mp`, MP `gentity_s`/`gclient_s` and snapshot pipeline. | Distinct layouts and allocators. Keep MP canonical; adapt SP semantics by components/serialized fields. Do not memcpy SP layouts into MP. |
| Frame/init/session | SP `Com`/SP server-client startup, local player, SP map/save lifecycle. | MP `SV_SpawnServer`, MP client/network connect and gametype startup. New `MapSessionDescriptor` selects content/rules/script/wire/capabilities. | MP has the needed network authority; campaign rules and local one-player activation are incomplete. One session state machine is needed. |
| Scripting | SP and MP gamecode registrars differ; SP includes sentient and campaign registrars. | MP `g_scr_main_mp.cpp` includes MP/T4 and scoped campaign adapters. | Same compiler/VM implementation source, separately compiled runtime state. Keep one MP VM, consolidate registrar metadata and semantics. |
| Actors/AI | SP actor/sentient state, AI, scheduler, nav, combat, animation, corpse and script helpers. | Large MP `actor_runtime` with actor/sentient/pathnode/AI plus T4 actor path, currently gated by `KISAK_ENABLE_EXPERIMENTAL_ACTOR_RUNTIME` (`mp_files.cmake:90-92`) and campaign/profile conditions. | Much capability is present in MP, but many paths are adaptations and several rely on T4-derived assumptions. Campaign behavior is partial; ordinary MP actor scenario has an opt-in dvar. |
| Vehicles/turrets | SP `g_scr_vehicle.cpp`, `g_vehicle_path.cpp`, SP methods/state for authored vehicles, player links, turret AI. | Native MP helicopter and vehicle code; campaign path adapter and shared path source are added; turret adapter is in MP actor/script code. | Shared file inclusion does not make SP method table/layout available. Motion controller, damage, target, ownership, player link, and replication need unified components and tests. |
| VM, compiler, objects | Shared `src/script/*` implementation; SP-specific persistence functions in `scr_readwrite.cpp`. | Same source implementation; MP server owns a separate VM/global state. | VM behavior source is shared; native set, callback setup, loaded scripts, save integration differ. VM graph capture scaffolding is not restore. |
| Snapshot/network | SP local entity/client path; no MP wire protocol requirements. | MP `sv_snapshot_mp`, MP message writers/client parser/cgame; campaign profile has extended entity IDs and origin-center handling. | MP transport is the desired owner. Campaign entity index width, actor payload, PVS, baselines, archive, and remote-client presentation must stay protocol-consistent. |
| Renderer/audio/assets | Each runtime contains renderer/sound; SP assets loaded through IW3 engine database. | Separate renderer/sound instance; MP also has OAT-backed T4 world/asset provider. | No shared live renderer/audio state across DLLs. Keep one renderer/audio owner after unification and retain separate asset decoders/adapters for IW3/T4 formats. |
| HUD/UI | SP campaign menus/HUD/objective and cinematic commands. | MP UI/HUD, snapshots, compass/crosshair and T4 HUD adapters. | Campaign UI can remain original content but needs MP presentation/state mapping; ordinary MP rules must stay unaffected. |
| Persistence | `g_save.cpp`, `savememory.cpp`, `scr_readwrite.cpp`, SP save commands and campaign progression. | MP snapshot/demo archives; new checkpoint archive envelope and script graph capture probe, no full world restore. | SP serializer is a semantic/reference source, not a drop-in writer because structure/layout and server lifecycle differ. MP lacks complete checkpoint persistence. |

## 4. SP-to-MP capability gap inventory

“Present” below means a code path exists, not that SP-equivalent behavior is proved. Most MP column changes are in the dirty current tree; campaign behavior evidence is limited to the handoff described above.

| Capability requested | SP source/reference | Current MP path | Gap / disposition |
|---|---|---|---|
| Actor create/spawn/destroy; sentient/team | SP actor, `sentient.cpp`, `g_spawn` and actor methods. | MP actor pool/spawners, sidecar custom fields, team/sentient/path node setup; campaign-aware spawn in `g_spawn_mp.cpp`. | Foundation present; actor creation routes and pool teardown need all-map lifecycle qualification. MP cap/state differs. |
| Enemy perception/targeting, AI state/scheduler | SP actor states, senses, threat, navigation/negotiation, AI events. | MP `actor_runtime/game/{actor_state,actor_senses,actor_threat,actor_navigation,pathnode,...}` and MP think scheduling. | Broad code present; actor hostility has campaign conditional and not all MP actor-vs-human/vehicle scenarios are proved. Nav graph formats/profile ownership need qualification. |
| Animation/skeletal evaluation, scripted movement | SP actor animation, XAnim tree, `scripted` movement, `animscripted`. | MP actor tree/snapshot/render interpolation plus `g_animscripted_mp.cpp` and actor animation adapters. | Recent Bog B visible tween/corpse acceptance. State breadth, actor-pose remote replication, vehicle link/animation synchronization, cleanup and performance remain open. |
| Damage/health/death/corpse/ragdoll/dismemberment | SP `g_combat`, actor death/corpse, ragdoll. | MP `g_combat_mp`, actor pain/death/corpse and MP ragdoll; campaign metadata transfer and corpse-tree fixes. | Bog B NPC combat/kills and corpse appearance have bounded evidence. Full transitions, player damage, hero shielding, dismemberment, pool reuse and mixed-target cases unverified. |
| Roles/custom fields/hero/friendly identification | SP script entity fields, actor roles, names/ranks, `isHero` behavior. | MP campaign custom-field sidecar and generic actor duplicate copy; snapshot teams/names/crosshair. | Current evidence includes Griggs high health and user-confirmed friendly/enemy reticle/name. This is not all spawners, identities or maps. Entity-specific data must survive duplication/destruction for each path. |
| Player creation, input, local activation, damage, view | SP has one SP player and campaign view/inventory lifecycle. | MP uses `gclient` plus server connect/client simulation; campaign startup has spawnpoint/init adapters. | Bog B active player/input/combat observed. Campaign `Scr_PlayerDamage` callback is nulled and MP damage path needs a campaign health/death implementation; view/link/clamp/camera behavior differs. Co-op participant rules/join/reconnect not complete. |
| Script VM/compiler/bytecode | `scr_compiler2`, VM, variable pools, parser; SP globals/method registrations and SP script loading. | Same compiler/VM source in MP; own `Scr_GetFunction`/`Scr_GetMethod`, campaign/T4 branches. | Bytecode/compiler convention is common source; each runtime has independent state. Current MP native names include explicit unsupported functions and semantics can differ. See section 5. |
| Threads/waits/notifies/callbacks | SP server executes campaign threads and callbacks, saves live VM state. | MP uses same VM engine but MP callback schedule, client notifications and native semantics; command notify queue exists. | Script compile/start reached on Bog B; complete scheduling/save-state parity not demonstrated. Notifications must be ordered with snapshot/frame and survive pause/restore exactly once. |
| Triggers/events/entity types | SP spawn table, campaign entities, mover/vehicle/animated prop logic. | MP `g_spawn_mp` has campaign classes, special script_struct/pathnode handling, missing class skip behavior and capability checks. | Many entity adapters are code-present; unsupported spawn types may be skipped or represented differently. Audit every authored entity class in representative maps. |
| Vehicles/turrets/scripted paths | SP script vehicle table/path physics, tank/turret AI and player links. | MP native helicopter/competitive vehicle; MP campaign vehicle adapters, `g_vehicle_path.cpp`, turret actor code. | Vehicle is a major gap. Bog B Abrams moves; turret/fire/crush not working/verified; helicopters spawn but unload/departure/radar remain unresolved. Must generalize controller and damage/ownership, not map hacks. |
| Cinematics/camera/mission objectives/HUD | SP objective and HUD code, camera, mission success/fail, cutscenes. | MP client/cgame/HUD plus campaign methods and command notifications. | Individual HUD natives exist; SP player/camera and mission semantics are incomplete. Need campaign presentation adapter and multi-participant policy. |
| Mission completion/transition/progression | SP `missionSuccess`, `changelevel`, persistent dvars, next-map/save progression. | MP `IW3Campaign_MissionSuccess`/`ChangeLevel` and `coopmap`; current map guard/boot route supports `bog_b`. | Critical gap: only `bog_b` is the experimental boot map; current handler rejects next map outside its supported/current descriptor; `airlift` and full mission sequence are not integrated. |
| Failure/retry/checkpoint/savegame | SP pending save queue, world and script serialization, loadgame and recent-load state. | MP save adapter returns `-1`; mission failure schedules same-map `fast_restart`; script graph capture and archive scaffolding exist. | True checkpoint restore/persistent saves absent. `fast_restart` rebuilds map and loses checkpoint-time world/VM state. |
| Collision/traces/physics/moving entities | SP world/clipmap and physics calls, campaign collision masks. | Shared BG queries with MP server world; T4 OAT collision/map provider, campaign map center and extended entity ID profile. | Shared API/code is present, but world providers/layouts differ. The origin-center fix has candidate evidence on Bog B; cross-map/profile and collision parity unverified. |
| Effects/light/sound/environment/destructibles/props | SP authored GSC/assets and engine asset facilities. | MP shared renderer/sound sources, campaign asset zones, T4 asset/material/effect adapters, MP script methods. | Keep content format adapters. Campaign asset/model/shock zones and script effects can be loaded; full authored effect/audio/destructible parity is unverified. |
| Menus/loading/pause/audio/dialogue | SP menu and pause/save/cinematic/audio experience. | MP UI and T4 frontend/HUD, host menu switching. | Menu switch exists across DLLs; SP campaign launch/save path still uses SP. A single MP runtime needs original campaign UI assets plus correct frontend/session state and music/voice behavior. |

### Detailed category inventory

This second matrix expands the broad ownership table into the requested engine-level categories. “Partial” and “code present” do not imply behavioral parity.

| Category | SP behavior/source owner | MP state | Gap / evidence grade |
|---|---|---|---|
| Actor creation, spawning, destruction | SP actor factory, spawn handlers, pool teardown. | MP actor pool/spawner/handler, campaign custom-field sidecar and generic duplicate path. | **Partial; Bog B spawn observed.** Qualify each authored spawn type and every free/reuse/corpse path. |
| Sentients/team relationships | SP sentient pools, faction and hostility. | MP sentient pool and campaign alliance logic. | **Partial.** Campaign hostility still has campaign conditions; ordinary MP FFA/team and mixed actor-human policy unverified. |
| Enemy perception/targeting | SP senses, target validity and combat awareness. | MP actor threat/senses/aim and actor/player snapshot teams. | **Partial.** Actor/NPC combat observed in Bog B; no full actor-vs-human/vehicle behavior matrix. |
| AI state machines/scheduling | SP actor state table and scheduler integrated into SP frame. | MP actor state table and handler on MP server think scheduling. | **Code present; order differs.** Tick cadence, event ordering, and all states not proven equivalent. |
| Navigation/pathfinding/negotiation | SP pathnodes, claims, badplaces, negotiation links. | MP actor pathnode/navigation/negotiation code; T4 OAT path source for T4 sessions. | **Partial.** Graph format/provider and campaign claim/release/restart paths require multi-map proof. |
| Animation/skeleton evaluation | SP server actor XAnim and SP client evaluation. | MP server actor trees plus snapshot and render-frame client trees. | **Bog B visual acceptance** for observed motion/corpses. Remote client pose parity, all states, refresh rates and cleanup remain unverified. |
| Scripted AI movement/combat | SP actor script methods, cover/stance/fire and animscript. | MP actor methods and new `g_animscripted_mp` plus campaign/T4 registrars. | **Partial.** Name resolution does not prove equivalent method semantics. |
| Actor damage/health/death/corpses | SP damage, hero policy, death transitions and corpse pool. | MP damage/actor handlers/corpse pool/ragdoll and field-copy. | **Partial; selected Bog B kills/corpse visuals confirmed.** Griggs complete firefight, all death/reuse/dismemberment cases open. |
| Actor roles/custom fields/hero protection | SP actor role fields and authored `script_noteworthy` checks. | MP campaign script sidecar and actor duplicate-copy path. | **Code and selected live values present.** Verify every spawner route and avoid per-character C++ logic. |
| Friendly NPC/player interaction | SP player/actor target and damage rules. | MP crosshair, target snapshot team/name, campaign damage branches. | **Bog B NPC reticle/name confirmed.** Human teammates/enemies and MP rules unverified; player damage callback remains a known seam. |
| VM/compiler/bytecode | Common VM/compiler source, SP registrars. | Same VM/compiler source, MP registrars and independent VM storage. | **Implementation source shared; runtime state duplicated.** Campaign compile closure and behavioral semantics incomplete. |
| SP and MP native registrations | SP global and actor/sentient/player/entity/vehicle/HUD method tables. | MP/T4/campaign globals and methods, with explicit unsupported handlers. | **Not complete.** Current registry inventory is stale; compare signatures, receiver types, outputs, side effects and errors. |
| Entity methods and global functions | SP adds sentient and script-vehicle providers. | MP has player/entity/HUD/helicopter providers plus campaign/T4 and actor fallbacks. | **Partial/adapted.** Same-name functions may have different receiver/return semantics; some methods are unsupported. |
| Script threads/waits/notifies | SP server scheduling and save/load serialization. | MP VM scheduling, `Scr_ExecThread`, MP callbacks, campaign command-notify queue. | **Core primitives shared; lifecycle differs.** Thread roots and wait/notify restore are not implemented end-to-end. |
| Script events/triggers/callbacks | SP entity callbacks and campaign mission triggers. | MP handler table and trigger callbacks plus campaign/T4 callback paths. | **Partial.** Frame ordering and notify guarantees differ; full authored progression unverified. |
| Campaign entity types | SP entity spawn table and campaign field semantics. | MP campaign spawn map, path/script_struct special handling and unknown-type skip. | **Partial.** Unsupported classes may be skipped; enumerate required entity types per content profile. |
| Cutscenes/scripted camera | SP view links, camera lock/clamp, cinematic script methods and movies. | MP client view/prediction and a subset of campaign link/camera adapters. | **Major gap.** Player link adapters do not cover all SP angle/eye/view semantics; no full cinematic sequence proof. |
| Mission objectives/HUD/indicators | SP objective state and campaign HUD. | MP HUD element and campaign command adapters; T4 HUD profile. | **Partial.** UI/script registration exists; complete objective progression and multi-player display policy unverified. |
| Mission completion/failure | SP success/failure and checkpoint-driven retry. | MP campaign native methods, next-map queue and timed same-map restart. | **Incomplete.** Retry is not restore; next mission route is restricted and mission ending not demonstrated. |
| Level transitions/progression | SP next-map/save-persistent campaign flow. | MP session map load and campaign `coopmap` for current map. | **Incomplete.** No complete campaign sequence, persistent inventory/progress or menu mission selection through MP. |
| SP and MP session lifecycle | SP local-server lifecycle. | MP server/client/network lifecycle and session descriptor. | **Different owners.** The MP lifecycle can be the eventual owner, but needs a campaign policy and one reset/shutdown contract. |
| Local client/player creation | SP client 0/player initialization. | MP network client path; campaign special spawn initialization. | **Bog B active player observed.** Full offline local connect, co-op peers, reconnect/join, inventory and failure policy not qualified. |
| Map startup/shutdown | SP save/map setup and SP `G_InitGame`/shutdown. | MP `SV_SpawnServer`, session/resource descriptor and map init. | **Partial.** Profile asset reset and cross-provider switching/re-entry not proved. |
| Client/server synchronization | SP is local SP client-server integration. | MP reliable commands, configstrings, delta snapshots, baseline/archive and prediction. | **MP supplies needed network foundation.** Campaign extended entity ID profile and actor/vehicle payload are specialized and need remote validation. |
| Reliable commands/configstrings | SP local server command and configstring handling. | MP bounded reliable history and replicated actor name/configstrings. | **Partial.** A recent inactive-client incident and subsequent cycle-out are not causally diagnosed; restore epoch and overflow tests remain. |
| `fast_restart` / same-map retry | SP map restart can combine with committed save load. | MP `fast_restart`/`map_restart`; campaign currently schedules map retry. | **Not checkpoint parity.** Restart rebuilds current map state rather than restoring a checkpoint image. |
| Collision and traces | SP map clipmap and campaign masks. | MP common trace interface; T4 native collision provider and IW3 campaign world. | **Code present; profile-sensitive.** Bog B origin/snapshot fix observed; collision/trace parity across content providers unverified. |
| Physics/moving entities | SP actor/vehicle/mover/physics order. | MP movers, vehicle simulation, actor physics and same shared lower-level facilities. | **Partial.** Parent links, trajectory updates and animation-physics interactions need campaign scenario tests. |
| Vehicles/turrets/scripted paths | SP path graph controller, turret scripting/AI and player control. | MP native heli and vehicle systems; campaign path and turret adapters. | **Major incomplete area.** Abrams moves; tank gun/crush, helicopter unload/departure and actor/vehicle interaction unresolved. |
| Animated/destructible props/attachments | SP script models, destructibles, attachment and debris behavior. | MP entity handlers and campaign spawn/animation adapters. | **Not broadly qualified.** Keep authored prop state and physics in explicit components and verify entity lifetime/replication. |
| Effects, lighting, sound, environment | SP GSC and IW3 asset systems. | MP renderer/audio plus T4/OAT asset adapters and campaign sound/effect methods. | **Code present; parity unverified.** Keep format-specific loading and test authored event, voice, alias, lighting and FX behavior. |
| Map-specific data/fastfiles | SP IW3 campaign zone path. | MP can load original IW3 campaign zone plus MP support zones; T4 through OAT. | **Partial.** Campaign zone loading observed on Bog B; full dependency closure and source provenance for all levels not qualified. |
| Singleplayer HUD vs multiplayer HUD | SP reticle, names/ranks, objectives and campaign HUD. | MP reticle/crosshair/name path and T4 HUD. | **Selected Bog B NPC case confirmed.** Human players, other MP modes and full campaign objective UI remain unverified. |
| Friendly names/ranks/objectives | SP authored fields and HUD natives. | MP actor name configstring and player clientinfo; campaign HUD adapters. | **Partial.** Actor friend-name sample seen; ranks/objective state across maps not qualified. |
| Menus/loading/pause | SP campaign menu, load screen, pause, save/load. | MP multiplayer menus and runtime host switching. | **Current campaign remains SP-owned.** Preserve campaign frontend but change dispatch only after commands and saves exist in MP. |
| Audio/dialogue | SP channel/alias/dialogue scene usage. | MP Miles/audio system and T4 audio asset adapters. | **Startup works in retained Bog B candidate.** Full dialogue, vehicle and cinematic audio parity not tested. |

## 5. Script VM/native compatibility assessment

### VM and compiler

`src/script/*` is included by `scripts/common_files.cmake` for both runtime builds. The active compiler is `scr_compiler2.cpp`; compiler/parser/VM/variable and notify/thread code are the same implementation lineage. Each DLL links its own copy and owns independent globals and memory. Therefore the answer to “same VM?” is: **same implementation source and bytecode conventions, separate live VM instances**. A single final runtime needs only one VM instance; it does not need to merge two live heaps.

SP globals resolve through `Scr_GetFunction → Sentient_GetFunction → BuiltIn_GetFunction`; SP methods use actor → sentient → player → entity → script vehicle → HUD → builtin (`game/g_scr_main.cpp:10767,11202`). MP has its own dispatcher in `game_mp/g_scr_main_mp.cpp:12557,13855`; it invokes MP/T4/campaign tables and selected actor fallbacks, not the SP chain wholesale. `ScriptVehicle_GetMethod` is SP-specific behind compile guards despite `g_scr_vehicle.cpp` being included in the common source list; the shared translation unit does not make its SP registrar/semantics automatically available in MP.

| Compatibility dimension | Current evidence | Finding |
|---|---|---|
| Same compiler implementation? | Common CMake `SCRIPT` sources; common `scr_compiler2.cpp`, `scr_vm.cpp`, `scr_variable.cpp`, parser. | Yes, source-level. Separate DLL static state. |
| Same bytecode convention? | Both use the same compiler/VM implementation and native index conventions. | Likely compatible when compiled by the same build/content; campaign scripts still may fail on missing names or profile-specific semantics. This is not proof all stock content compiles in MP. |
| Native completeness? | Current MP tables include campaign-specific global/method adapters; current code explicitly contains `T4Coop_Unsupported*`, `IW3Campaign_SaveGameNoCommit`, unsupported player links, and explicit errors such as missing vehicle-path registry. | Incomplete by inspection. A resolved symbol can throw, return a placeholder, no-op, or write fields with no runtime consumer. |
| Entity methods/fields? | Separate SP/MP registrars and `gentity_s`/client layouts; MP has actor script sidecars and campaign field readers. | Mapping is selective. Script field/object lifetime across clone/reuse/free must be validated for every creation route. |
| Thread/wait/notify? | Same core VM, MP frame callbacks and campaign notification queues differ; SP `Scr_SavePre/Post` save flow absent from MP restore. | Execution semantics partly shared; callback cadence, object roots, and persistence differ. |
| Counts? | The checked-in JSON/script audit is generated from revision `a3f7e2d` (Nov. 21), while current `HEAD` is `dd22787` and the tree is dirty. | Historical counts (e.g. 621 SP names and 503 name-resolved) are stale and must not be represented as current compatibility. Re-run a source-derived inventory against a clean/current snapshot before relying on counts. |

**Recommendation:** keep one VM engine/heap in the MP-derived runtime, with explicit profile registrars (IW3 campaign, IW3 MP, T4 Zombies, and any T4 campaign profile), plus capability checks owned by a session descriptor. A single canonical entry per semantic should record spelling/aliases, function vs method, arity/result, legal receiver, profile, and implementation status. Share handlers only where receiver/return/side effects match. Use adapters where layouts or mode policy differ. Do not copy the entire SP registry into MP, and do not preserve two full runtimes behind a new DLL name.

## 6. Campaign gameplay completeness and readiness

| End-to-end requirement | Status from current code/evidence |
|---|---|
| Load a CoD4 campaign map | **Partially integrated.** `coopmap bog_b` path and campaign fastfile/entity/session setup exist. Normal menu map selection routes to SP. |
| Initialize campaign scripts | **Partially integrated.** MP campaign script dialect and loaders/native adapters exist. Existing source audit is stale; no proof every required map closure compiles and runs. |
| Create player and allow control | **Observed on Bog B** in the retained current candidate/session handoff; not proof of all campaign player/view semantics or co-op. |
| Spawn authored NPCs | **Observed on Bog B**; named/hero fields and selected actor pool paths have source fixes. Full authored class coverage is not proved. |
| Scripted mission events | **Partial.** Initial Bog B actors/vehicle/mission script activity appears; authored movement/tank/turret/event sequence still incomplete or unverified. |
| AI combat/navigation | **Partial.** Bog B player combat and NPC kills were confirmed; wider AI states, vehicle threats, navigation and map/profile coverage remain unqualified. |
| Vehicles and cinematics | **Incomplete.** Abrams motion and helicopter spawn observed; turret firing, authored crush, unload/departure, campaign view links and complete cinematic control not established. |
| Objectives and campaign HUD | **Partial/unverified.** MP HUD and script commands exist; original mission objectives/progression parity not established. |
| Mission ending / next mission | **Not established.** Current adapter is bounded to experimental Bog B and rejects unsupported next map names; full mission progression is absent. |
| Checkpoint save and restore | **Not implemented end-to-end.** Script save request returns failure and no restore. |
| Death/failure/retry | **Degraded substitute.** Current MP adapter schedules same-map `fast_restart` after mission failure, not restore from SP checkpoint. |
| Normal SP menus, pause and save flow | **Still SP-owned.** Menu command and normal save commands route to the SP runtime. |

**Readiness statement:** CoD4 SP functionality present in MP ranges from shared foundational services to partial Bog B behavior; it is not complete campaign support. The strongest credible conclusion is “a playable but incomplete one-map MP-hosted campaign slice, with several observed actor/player behaviors.” The required end condition is not map load or first-person gameplay; it is a fresh MP-only session through mission success, next mission, save/restore, and failure/retry, plus campaign regressions and normal MP/WaW qualification.

## 7. Map-specific engine workaround inventory

The current session model is an improvement over a map-name-only design, but the adoption is mixed: some generic paths ask `DB_HasGameplayCapability`, while many callers still ask `Com_IsIW3CampaignCoopMap` or compare `mapname`. Map/content selection is legitimate; using a specific map name to enable a reusable engine capability is temporary compatibility logic and should move to session capabilities once the profile is stable.

| Special case | Current reason / classification | Long-term replacement |
|---|---|---|
| `bog_a` / `bog_b` in host `IsSupportedMap` and `ModeForMap` | **Temporary compatibility and legacy SP fallback.** Direct named campaign launches still choose SP; active MP campaign descriptor can keep a campaign map in MP. | Content/session profile should decide runtime once MP campaign qualification is complete. Keep explicit boot allowlist only as a safety policy until campaign mission set is represented. |
| `kIW3CampaignCoopBootMap="bog_b"`; `--coopmap` rejects other initial maps | **Temporary experiment bound to the only tested slice.** Correctly prevents pretending the campaign is generally supported. | A campaign session descriptor and retail mission progression table, not an engine capability test by hardcoded name. |
| `Com_IsIW3CampaignCoopMap` widely used across spawning, player lifecycle, damage/AI, script dispatch, HUD, entity bits, and snapshot setup | **Mixed.** Map-scoped routing is legitimate for the currently selected content profile; using the function as a surrogate for every campaign capability is a capability gap. | Central descriptor predicates (`ruleSet`, `scriptDialect`, wire profile, capability bits), with map checks only for authored content decisions. |
| `maps/_debug.gsc` skip in `db_t4_oat_adapter.cpp` for `pel1a` | **Temporary content compatibility.** Avoids unsupported developer debug path in current T4 campaign route; not a general engine feature. | Implement exact debug natives or declare that retail developer-only include optional by script profile, with compile/mission test. |
| Campaign spawn parser skips unknown entities and special-cases `script_struct`, node/path fields | **Likely compatibility logic; may be legitimate when SP skips/handles these specially.** | Generic content-class dispatch and safe unsupported-class policy; prove entity counts and script object links for each level. |
| Extended 12-bit entity index for IW3 campaign and T4 Zombies | **Legitimate protocol profile difference, but currently selected by session/map setup.** | Explicit negotiated/profile wire schema; no client/server width disagreement and no stock MP protocol regression. |
| Player damage callback cleared for campaign, special startup/team/class bypass, campaign player spawn origin | **Campaign-specific policy is legitimate; missing generic campaign player service is not.** | A campaign participant adapter to MP clients and explicit damage/death/camera rules. |
| `Com_IsIW3CampaignCoopMap` conditions around vehicle link and actor targeting | **Temporary/general capability implemented behind a one-map predicate.** | Capability-based actor/vehicle/player interaction services with faction policy. |
| Individual actor metadata such as Griggs/hero checks in authored GSC | **Legitimate content-driven identity.** | Preserve data through generic actor copy/serialization; do not hardcode actor names/health in engine. |
| T4 `pel1a` loading bypasses CoD4 gameplay zone | **Legitimate asset-provenance boundary.** Avoids loading unrelated CoD4 campaign assets into WaW mission. | Keep separate T4 format/content adapter selected by profile, not a second full runtime. |

No code should be removed as part of this investigation. The main rule is: use mission-specific names in authored content, mission tables, and temporary launch allowlists; do not use individual maps or actors as permanent engine switches for generic AI, damage, animation, vehicle, checkpoint, or scripting services.

## 8. Checkpoint and savegame architecture

SP's `g_save.cpp` and `savememory.cpp` save/load the SP game image and coordinate script pre/post serialization in `scr_readwrite.cpp`. They handle layout-specific world, entity, client, actor/sentient, vehicle/turret, dynamic entity, presentation and script state. This is a valuable semantic reference but not a binary-compatible MP save format: MP structures, client slots, network snapshots, entity numbers, wire epochs, and actor components differ.

The MP scaffolding consists of:

- `src/script/scr_checkpoint.cpp`: pointer-free capture of reachable VM objects/values/threads; requires a quiescent boundary. Public interface exposes `Capture`, not a corresponding restore API.
- `src/server_mp/checkpoint_archive.h/.cpp`: versioned envelope with identity (map/profile/collision/script/content digests) and six required sections: World, ScriptVm, Participants, Actors, VehiclesAndTurrets, Presentation. `Store` supports pending/staged/committed transactions.
- `src/server_mp/checkpoint_probe_mp.cpp`: debug command captures script VM state and reports counts/bytes; it passes no native roots and does not serialize world sections or perform restoration.
- `g_scr_main_mp.cpp`: campaign `saveGame`/`saveGameNoCommit` returns `-1` and logs “no complete world image”; mission failure queues a same-map restart; `isSaveRecentlyLoaded` returns false.

The existing archive is a framing/transaction scaffold, not a checkpoint system. The live campaign code does not create all six payloads, store a committed world image through normal script requests, apply decoded state, or restore a fresh baseline. The SP serializer can guide field coverage and script lifecycle but should not be directly applied to MP struct memory. The recommended design is a versioned MP-owned serializer with subsystem-owned record formats, stable entity/participant references, and a strict restore order. Import SP saves only through a versioned adapter if preserving old saves is a requirement; do not reinterpret SP bytes as MP structs.

| Operation | What it does | Current status |
|---|---|---|
| `fast_restart` | Recreates/reinitializes same map using fast server path; no saved checkpoint-time world/VM image. | Observed as a successful map restart. Not equivalent to a save. |
| Same-map retry | Failure policy chooses to restart the current map, often at initial state. | Campaign adapter uses this as a temporary fallback after delay. It loses checkpoint state. |
| True checkpoint restore | Restores a coherent captured world, participants, actors, vehicles, VM graph/threads/waits, mission state and presentation, then sends new client snapshots/baselines. | Missing end-to-end. |
| Persistent campaign save/load | Durable device/file save with content/script compatibility checks and cold process load. | SP has a system; MP campaign adapter does not. |

Required records include player inventory/health/weapon/ammo/position/view and campaign participation; actor identity/class/team/custom fields/health/AI state/target/nav claims/script ownership; vehicles/path progress/seats/turrets/damage/targets; entity/link/physics/animation/destructible/dynamic-world state; VM roots, objects, strings, code offsets, active threads, wait conditions, notifies and callbacks; objectives, dvars, progression, RNG/time; and server/client epoch, reliable-command and snapshot baseline reset. Co-op needs per-participant records plus session-wide world/scripts, disconnect/reconnect policy, and a defined rule for one player dying while others continue. Capture must occur at a server frame boundary where no partially mutated state is visible; restore must not rerun level `main` or fire entry notifications twice.

## 9. Build/load dependency audit and “remove SP DLL today” answer

**Build dependency:** unified CMake builds both targets and declares `add_dependencies(KisakCOD-Unified KisakCOD-SpRuntime KisakCOD-MpRuntime)` (`scripts/unified/CMakeLists.txt:154-164,216`). SP target comes from common sources plus `scripts/sp/sp_files.cmake`; MP target from common plus MP manifest and actor/T4 additions (`:45-85`).

**Runtime dependency:** `unified_host.cpp:793-819` constructs a DLL filename from selected mode, calls `LoadLibraryA`, resolves `KisakUnifiedGetRuntimeApi`, validates API version and mode. The executable does not statically import the SP runtime, but its runtime selection logic does require the file when SP mode is requested. SP-specific `spmap`, `spdevmap`, `loadgame`, and `loadgame_continue` command handlers are compiled in SP server (`server/sv_ccmds.cpp:1145-1169`); `startSingleplayer` requests SP. The MP path does not depend on SP DLL symbols or load it as a gameplay backend.

**If `KisakCOD-SpRuntime.dll` is unavailable today:** the default no-argument launch selects SP and `InitializeRuntime` fails before menu startup; the host reports selected runtime failure. `--coopmap bog_b` or `--waw` can select MP without immediate SP load, but opening Singleplayer requests SP and fails; direct `bog_a`/`bog_b` classified launch and SP save/load/menu flows also fail. This is why “no SP DLL” cannot be tested by deleting the file now; it should first be tested in an isolated candidate with host selection changed only after all prerequisite capabilities.

To prove no runtime dependency at retirement: make campaign/default launch select MP; remove all paths that choose SP; make campaign UI map/save commands available through the MP API; assert startup and every supported route without SP file present; instrument `LoadLibrary` or host module registry to verify no attempted SP filename; inspect PE imports (no static SP import expected today); exercise transitions/menus/save/load; then remove SP build/staging dependency in a separate deployment change. Keep third-party/platform DLL policy separate.

Representative current source excerpts:

```cpp
// unified_host.cpp:798-819
const char *dllName = mode == KISAK_UNIFIED_MODE_SP
    ? "KisakCOD-SpRuntime.dll" : "KisakCOD-MpRuntime.dll";
runtime.module = LoadLibraryA(dllPath.string().c_str());
auto getApi = reinterpret_cast<GetApiFn>(
    GetProcAddress(runtime.module, "KisakUnifiedGetRuntimeApi"));
```

```cpp
// client_mp/cl_main_mp.cpp:2368-2373
#ifdef KISAK_UNIFIED_RUNTIME
    Unified_RequestMenuSwitch(KISAK_UNIFIED_MODE_SP);
    return;
#endif
```

```cpp
// game_mp/g_scr_main_mp.cpp:4597-4608 (condensed)
Com_PrintWarning(..., "... no complete world image yet.\\n");
Scr_AddInt(-1); // SP script contract: save failed
```

These excerpts show why today’s host dependency is immediate while the campaign-save name is only a compatibility adapter, not an implemented save path.

## 10. Cross-game and compatibility boundaries

| Boundary | Shareable owner | Must remain profile-specific |
|---|---|---|
| VM mechanics, entity handle algorithms, collision query interfaces, frame services | Common implementation where data/semantics match. | Script native names/meaning, callback sets, source namespaces, entity class maps. |
| World/asset loading | One DB/session owner with adapters and typed views. | T4 OAT-decoded T4 assets/world versus retail IW3 fastfiles, BSP/clipmap, XModel/XAnim/material/weapon/sound representation. T4 structs must not be cast to IW3 asset structs. |
| Actor service | Common actor lifecycle, threat/damage interfaces, component model and scheduler. | Human campaign vs Zombie species data, anim trees, AI state policy, nav source, spawn rules. |
| Player/client/network | MP authority/snapshot/client transport as final owner; offline solo can be a local one-player MP session. | SP campaign life/death/checkpoint, co-op participant policy, competitive scoring/respawn/class selection. |
| Wire and snapshot | Common serializer/control flow. | Stock IW3 10-bit entity IDs versus extended session profile, T4 actor payload requirements, compatible field widths/baselines. Negotiate/profile before gamestate. |
| Vehicles/turrets | Controller interfaces, damage, ownership, target and component lifetime. | SP authored path motion and player-link behavior versus native MP helicopter/driver behavior; data formats and gametype rewards. |
| Startup/rules | One session lifecycle, map transitions and service reset. | Content source, game rules, script dialect, campaign objective/failure policy, Zombies rounds, competitive gametype. |

The current architecture already demonstrates that a T4 world provider can feed the MP-derived gameplay runtime, so a second full WaW engine is not justified by these boundaries. The correct split is one gameplay/session owner with explicit world/content decoders and mode adapters. Compatibility must be behaviorally qualified; successful compile or asset decode does not establish animation, script, trace, or network parity.

## 11. Reconciliation with earlier architectural research

The Nov. 17 consolidation research recommended one authoritative lifecycle with explicit mode/content profiles, keeping both DLLs during migration and validating CoD4 MP, campaign, Castle and Nacht. That remains directionally sound. Its staged target renaming and host consolidation are premature until gameplay and menu parity pass.

The Nov. 20 investigation recommended MP-centered ownership, a common actor service, profile-specific rules, explicit wire/asset contracts, and staged campaign acceptance. These remain relevant. The current tree has implemented portions of its session descriptor, campaign actor/script adapters, entity-ID profile, player/session helpers, vehicle-path work, checkpoint envelope, and more complete Bog B evidence. Therefore its earlier “only bootstrap/no player or actors verified” evidence is superseded by the Nov. 22 Bog B handoff, which reports actual player/NPC behavior and accepted animation/corpse visuals. Conversely, the earlier recommendation to treat all MP actors as hidden behind one T4 compile gate needs refinement: the gate still exists, but capability-profile paths and ordinary MP opt-in now exist; actor runtime availability is not a binary all-or-nothing state.

The current work also falsifies the assumption that campaign issues are only compile/missing-native issues: Bog B is past initial player/actor startup, with remaining defects in authored vehicle events, mission progression, crosshair mode coverage, checkpoint state, and session recovery. It does **not** falsify the broader claim that the MP runtime lacks much of the complete SP behavior. The uncommitted nature of the integration and lack of exact-current-binary regressions mean code presence cannot be promoted to general readiness.

The split-screen report appropriately notes MP currently has one local view and that multiple network slots do not equal local split-screen. A future one-player private MP campaign is feasible from the current architecture; local couch co-op remains a separate viewport/input/client requirement and must not be assumed as an automatic consequence of campaign networking.

## 12. Map/content and engine workaround classification rules

Use four categories when auditing special cases:

1. **Legitimate content/mode behavior:** authored actor identity, mission sequence, T4 asset profile, competitive scoring, Zombies round rules, different script spelling when stock content requires it.
2. **Necessary temporary compatibility:** one-map `coopmap bog_b` allowlist, profile-specific debug script workaround, transitional team/class bypass while campaign player lifecycle is incomplete.
3. **Inappropriate map workaround:** a hardcoded Bog B-only C++ actor fix, actor-name health exception, or map-name-only vehicle physics behavior intended to replace a global SP capability.
4. **General capability awaiting consolidation:** actor metadata copy, target hostility, animation replication, corpse state, player links/damage, vehicle path controller, script thread checkpointing. Implement once behind explicit components/policies.

Current clear positive examples are the generic actor sidecar copy and client actor animation update path; current clear temporary boundaries are the one-map campaign launch and many `Com_IsIW3CampaignCoopMap` checks. Individual actor roles in GSC remain content-driven and should stay there. A full per-suspicious-callsite audit should be maintained as a compatibility inventory; the stale Nov. 21 JSON should not be treated as a current exhaustive inventory.

## 13. Staged engineering milestones and acceptance gates

Milestones 2 and 3 can proceed in parallel once the session descriptor/API contract is agreed. Actor, vehicle, player, script, persistence, and UI retirement must converge before campaign routing becomes the default. The existing SP route remains the rollback until the last gate.

| Milestone | Purpose, reusable code and required integration | Acceptance criteria / regression gates | SP dependency retired? |
|---|---|---|---|
| 0. Source/build baseline and ownership | Capture exact source hashes, target manifests, runtime module traces, menu commands, script registries, assets, and behavior for `mp_crash`, `bog_b`, Castle, Nacht, and WaW campaign. Reconcile stale JSON/old reports with current tree. | Clean evidence matrix distinguishes source, candidate binary, observed behavior, and gaps; current native compatibility inventory records no-op/stub/semantic differences. No behavioral change. | No. |
| 1. Session/init/frame contract | Generalize `MapSessionDescriptor` into a first-class campaign/MP/T4 session; one map transition/reset owner; campaign one-player local client startup; retire map-name predicates where profile capability suffices. Source: `db_t4_oat_adapter.*`, `sv_init_mp.cpp`, `unified_*`, `g_main_mp.cpp`, client lifecycle. | Repeated MP↔campaign-profile↔T4 transitions, clean shutdown/restart, no stale world/VM/assets/audio/window state; same process, one active runtime identity; MP stays one-local-view until deliberately extended. | Not yet. |
| 2. Script dialect/native completeness | Build canonical registrar inventory and profile tables; implement full behavior (not name-only stubs), receiver/arity/notify semantics, campaign script dependency closure, and stable script object/entity lifetime. Reuse SP handlers where layout-safe; adapter otherwise. Source: `g_scr_main.cpp`, `g_scr_main_mp.cpp`, `g_scr_vehicle.cpp`, actor/sentient methods, `scr_compiler2`, `scr_vm`. | Compile untouched retail script closures for multiple campaigns; test representative globals/methods by receiver and side effect; waits/notifies and callbacks exactly once; no unsupported placeholder in required closure. Ordinary MP/Zombies native behavior unchanged. | Native-specific dependencies only after each family passes. |
| 3. Campaign actor/player gameplay | Make actor/session components and MP player semantics general: spawn/despawn, sentient/team, perception, nav, animation, damage/death/corpse, hero metadata, player damage/inventory/view and co-op roster policy. Reuse SP algorithms by behavior, not struct layout. Source: `actor_runtime`, `g_spawn_mp.cpp`, `g_main_mp.cpp`, `g_combat_mp.cpp`, `g_client_mp.cpp`, `bg_public.h`. | Bog B plus a distinct campaign with different spawners; actor-human and actor-actor targeting/damage; all spawns retain custom fields; NPC animation/death/cleanup and remote-client pose; player health/death/retry; no actor-specific engine name checks. Regression `mp_crash`, Nacht. | Actor/sentient behavior may retire; overall SP DLL remains. |
| 4. Vehicles, turrets, paths, scripted events | Integrate SP path vehicles, motion/physics, player links/camera, turret AI/script targets, destruction and notification ordering with native MP vehicles/helicopter through components. Reuse MP heli controller and SP authored path behavior. Source: `g_vehicle_path.cpp`, `g_scr_vehicle.cpp`, `g_vehicles_mp.cpp`, `g_scr_helicopter.cpp`, `g_misc_mp.cpp`, actor turret and snapshots. | Tank route/waits/obstacle/crush; turret target/rotation/fire/damage; helicopter unload/departure/hostility; player/AI boarding/link/exit; actor↔vehicle damage and remote state; stock MP heli still works. Test two campaign maps, `mp_crash`, Nacht. | Vehicle method/path dependencies may retire. |
| 5. Campaign lifecycle/objectives/progression/UI | Make campaign session, objectives, mission success/fail, persistent dvars, pause/menus/loading/cinematics and next mission operate in MP. Preserve original SP menu assets and behavior while changing runtime target. Source: `ui/`, `client_mp`, `g_scr_main_mp.cpp`, `g_main_mp.cpp`, unified host dispatch. | Start new campaign, select multiple missions, continue, objectives, fail/retry, finish mission and transition through actual campaign sequence with no SP load; no competitive class/team menu; standard MP menus/gametypes intact. | Menu's gameplay route can retire only after milestone 6. |
| 6. Checkpoints and persistent saves | Implement a complete versioned MP world/VM/session serializer, restore ordering, content compatibility, durable save UI commands, failure checkpoint recovery and co-op participant policy. Use SP serializer as field/semantic oracle; do not use SP memory layout as MP format. | Capture at actual authored checkpoint; restore in-process and cold process; verify player/actors/threads/waits/vehicles/objectives match; mission failure returns to that image; next mission progression/persistent inventory correct; co-op one-player-death/disconnect cases explicit. | SP save/load route can retire only if existing-save policy is satisfied. |
| 7. Route menu and retire runtime load | Change default frontend/campaign command routing to one MP-derived runtime, normalize load/map commands and host API; keep rollback package during soak. Rename DLL only if it communicates a genuinely single gameplay module, not as a substitute for consolidation. | Start default SP menu and multiplayer menu, switch repeatedly in-process, all supported paths use one runtime module; module trace shows no SP load attempt; test absent SP DLL only in isolated deployment; all scenarios above pass. | Yes, normal runtime reliance; retain target during rollback window. |
| 8. Cross-game qualification and SP target deprecation | Run complete CoD4 campaign regression and conventional MP plus Castle, Nacht and WaW campaign through the same gameplay owner. Audit third-party/platform dependencies separately. Remove obsolete SP target/staging only after signoff. | Cold start, map restart, mission transition, save/reload, session switching, long play, remote client, rollback, audio/UI/assets and x86 memory/resource lifecycle. No regression on protected Release; publish exact hashes and module trace. | Yes; source references may remain. |

### Required acceptance suite

- **CoD4 MP:** `mp_crash` host/local/network client, team/class, weapon, damage, respawn, helicopter, stock snapshots and map restart.
- **CoD4 campaign:** Bog B plus a distinct mission; initial script closure, player, actors, vehicle/turret, objective/failure/success, next map, save/restore, and clean retry.
- **Mixed mode:** ordinary MP rules with human actors; campaign rules with human player(s), authored actors, and MP helicopter; prove no cross-faction assumptions leak.
- **WaW MP:** `mp_castle`, retail WaW asset root and unchanged CoD4 player/model interpretation.
- **WaW Zombies:** `nazi_zombie_prototype`, player, zombie spawn/navigation/animation/damage/death/round/HUD/audio.
- **WaW campaign:** representative campaign map including `pel1a`; verify T4 format/provider and mission script/transition paths.
- **Switch/lifetime:** SP-to-MP-to-T4-to-campaign repeated, same-map restart, failed load, asset teardown, thread/callback shutdown, and return-to-menu.
- **Persistence:** cold load, checkpoint retry, content mismatch rejection, active script waits, two-player restore policy where co-op is supported.

These are proposed future tests, not tests run for this report.

## 14. Naming decision

Keep `KisakCOD-MpRuntime.dll` during migration. It accurately identifies the existing implementation owner and preserves deployment/diagnostic assumptions. After there is one authoritative module, renaming it to `KisakCOD-GameRuntime.dll` may better represent multiple profiles, but only in a focused packaging change after source, host, launcher, test, and deployment references are migrated. Name change is neither prerequisite nor evidence of unification.

## 15. Five direct answers

1. **How much CoD4 SP functionality is already in MP?** A substantial foundational subset and a partial Bog B gameplay slice are present: common VM/compiler implementation, campaign script adapters, actor/sentient/AI/navigation/animation/corpse systems, selected vehicle/turret/path systems, MP client/snapshot/HUD integration, and campaign startup. The full SP mission/session/save/UI feature set is not present or behavior-qualified. Avoid a percentage: exact native counts are stale, and code registration does not equal semantic equivalence.
2. **Biggest obstacles to running the whole campaign through MP?** Native/script semantic gaps and stubs; player damage, view/link and campaign participant lifecycle; all-map actor/vehicle/turret behavior and replicated animation; mission completion/next-map progression; full checkpoint/save restoration; and regressions across conventional MP, Zombies, Castle and WaW campaign. Current route is an experimental one-map bootstrap.
3. **What prevents Singleplayer menu from using MP exclusively?** Current host default and `IsSupportedMap(bog_a/bog_b)` choose SP; `startSingleplayer` asks host to load SP; SP UI emits `spmap`/`loadgame`; the MP campaign path is only `--coopmap bog_b` with separate MP script/session setup and incomplete campaign lifecycle. Menu content can be preserved, but its command routing and required capabilities are not migrated.
4. **What happens if SP DLL loading stops today?** Default launch fails before the normal menu because it selects SP and `LoadRuntime` cannot load the selected module. MP-only routes such as `--waw` or `--coopmap bog_b` can boot, but Singleplayer menu switch, direct SP-classified map launch, and SP save/load commands fail. Build also currently requires the SP target as a dependency.
5. **Recommended implementation order?** Establish clean source/build/runtime baselines; formalize one session/init owner; complete script VM/native semantics; finish general actor/player and vehicle/turret systems; implement campaign objectives/progression/UI; implement real checkpoint/persistent save restore; route campaign menu to MP; qualify CoD4 MP, full campaign, Castle, Nacht, and WaW campaign; only then remove SP runtime loading/staging/target in staged changes.

## 16. Remaining uncertainty

- Exact latest source-to-candidate DLL mapping is incomplete because the source tree is heavily dirty and there is no complete build manifest in the handoff.
- Current native compatibility JSON is stale relative to `dd22787`; the current native-table inventory needs regeneration and semantic review.
- Safe repeated module park/re-entry, thread quiescence, resource reset, and “near-instant” transition correctness are not proved by timing logs.
- Bog B user-confirmed behavior does not establish all campaign map behaviors; `bog_a` has no current candidate qualification.
- T4 campaign classification/routing and asset profile exist, but full WaW campaign progression is not established.
- Human-player crosshair behavior on ordinary MP, full friendly-fire/player damage semantics, exact helicopter/tank failures, and cold checkpoint restore remain unverified.
- A final single DLL still depends on non-gameplay platform libraries and may have different offline dependency requirements; that audit is separate from retiring the SP gameplay DLL.

## Source index (current source line anchors)

- Build/manifests: `scripts/unified/CMakeLists.txt:45-85,154-164,216`; `scripts/common_files.cmake`; `scripts/sp/sp_files.cmake`; `scripts/mp/mp_files.cmake:52-128,219-238`.
- Host/API/routing: `src/unified/unified_host.cpp:336-355,604-657,793-819,824-853,1388-1460,1531-1618`; `src/unified/unified_runtime_api.h`; `src/unified/unified_runtime.cpp:479-581,597-628,646-799,938`.
- Menu/client: `src/ui/ui_main.cpp:2264,2368-2422`; `src/ui_mp/ui_main_mp.cpp:2900,3017`; `src/client_mp/cl_main_mp.cpp:2368-2374`; `src/client/cl_main.cpp:1096`.
- Session/profile: `src/database/db_t4_oat_adapter.h:335-365,458-463`; `src/database/db_t4_oat_adapter.cpp:3096-3228`; `src/server_mp/sv_init_mp.cpp:422-490,621-740`; `src/universal/com_files.cpp:2200-2210,2264`.
- SP/MP VM/native: `src/game/g_scr_main.cpp:10767,11202`; `src/game_mp/g_scr_main_mp.cpp:12557,13855,14121-14229`; `src/script/scr_compiler2.cpp`; `src/script/scr_vm.cpp`; `src/game/g_scr_vehicle.cpp:5470`.
- Actors/player/vehicles: `src/game_mp/g_spawn_mp.cpp`; `src/game_mp/g_main_mp.cpp`; `src/game_mp/g_client_mp.cpp`; `src/game_mp/g_combat_mp.cpp`; `src/game_mp/actor_runtime/`; `src/game_mp/g_animscripted_mp.cpp`; `src/game/g_vehicle_path.cpp`; `src/game_mp/g_vehicles_mp.cpp`; `src/game_mp/g_scr_helicopter.cpp`.
- Persistence: `src/game/g_save.cpp:1905-2720`; `src/script/scr_readwrite.cpp`; `src/server/sv_ccmds.cpp:365-682,965-1025`; `src/script/scr_checkpoint.cpp`; `src/server_mp/checkpoint_archive.h/.cpp`; `src/server_mp/checkpoint_probe_mp.cpp`; `src/game_mp/g_scr_main_mp.cpp:4588-4765,4851-4892`.
- Current retained behavior evidence: `docs/reports/2026-11-22-johnshootsgood-actual-progress-handoff.md`; `docs/reports/2026-11-21-johnshootsgood-runtime-status-audit.md`; `docs/reports/bog_b_spawn_fix/Bog_B_Spawn_Origin_Fix_Handoff.md`.
- Prior architectural research compared: `docs/SP_MP_Unification_Architecture_Investigation.md`; `docs/reports/archive/UNIFIED_RUNTIME_CONSOLIDATION_RESEARCH_2026-11-17.md`; `docs/UNIFIED_GAMEPLAY_ARCHITECTURE_DIRECTION_2026-11-20.md`; `docs/reports/archive/SPLITSCREEN_COOP_ARCHITECTURE_INVESTIGATION.md`.

The prior reports are evidence sources, not substitutes for this assessment; this document restates current architecture, gaps, caveats, and the proposed sequence so it can be reviewed independently.
