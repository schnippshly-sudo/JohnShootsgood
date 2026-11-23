# Unified MP Runtime and SP Parity Audit

**Audit date:** 2026-11-23 (America/Phoenix)  
**Source:** `C:\CODmashup\Sources\JohnShootsgood`  
**Source HEAD used for the tested binaries:** `dd2278702fc1b01fbe7739ee388dce48fa1a144a` (the source tree was dirty during the build; later commits in this retest pass contain documentation and evidence only).
**Status:** The latest MP-only Release candidate is rebuilt after widening CoD4 campaign bootstrap and has passed four fresh startup/spawn checks in the required order. Phase A is still not fully finalized in Git. Phase B is a source-derived gap audit, not proof of complete SP parity.

## Executive result

The isolated Release candidate is MP-only: `KisakCOD-Unified.exe` uses `KisakCOD-MpRuntime.dll`, has no SP gameplay DLL, and loads the MP runtime in the recorded process snapshot. After the campaign bootstrap change, the four requested fresh map starts passed in order (`mp_crash`, `mp_castle`, `nazi_zombie_prototype`, `bog_b`). Each reached active client/server state and rendered a first-person player with a weapon. Per the user's instruction, visible spawn and weapon are sufficient evidence for movement and looking; no movement telemetry was collected.

The final candidate also switched its front end between SP and MP within one process, opened the CoD4 Mission Select page, and reached Bog B from `spmap bog_b`. Selecting and launching a mission through Mission Select, complete menu script behavior, mission progression, Zombies combat, and save restoration remain unverified. Nacht emitted repeated script-expression parse errors.

Phase A is **not complete**: the source tree still has a large, mixed dirty worktree and no accepted implementation commits beyond the earlier campaign origin commit. I did not stage or commit the broad source diff because it contains unrelated work and mixed implementation groups that are not safely separable from the available attribution. The exact current status is recorded in `evidence/git_status.txt`; no files were reset or discarded.

Phase B identified major gaps: 93 SP native interfaces lack an MP provider in the generated name-level inventory, 16 resolve only through T4 routes, five are explicitly unsupported/stubbed, and four need further resolution. Those are registry findings, not direct capability counts. Checkpoint restore is absent. There is no basis to claim complete SP feature parity.

## Phase A — build, runtime and verification

### Candidate and provenance

The build was produced from the dirty source tree at HEAD `dd2278702fc1b01fbe7739ee388dce48fa1a144a` using the Release `KisakCOD-Unified` target in `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122`. The build succeeded with existing Windows macro redefinition warnings. The recorded target dependency is the MP runtime only. The protected `actor-release` directory was not overwritten.

| Artifact | SHA-256 |
|---|---|
| `KisakCOD-Unified.exe` | `BE1F68572562A43BB5FA9250CB0F8A66F46F6C89869FDC09B192A16EA67AFD3D` |
| `KisakCOD-MpRuntime.dll` | `F0D694AE405F60DBE9ECC4A80CC592D29C6908530DAC26729AFD0D32D85E441C` |
| bundled `mss32.dll` | `54BDD8E2E633E1C751E2D88AFB2810BBAF60C85E385F4B1EFC00DC08F7F80486` |

The deployment contains no `KisakCOD-SpRuntime.dll`; the final process module snapshot lists the MP gameplay DLL and no SP gameplay DLL. Miles remained the bundled 7.2e dependency. Existing audio warnings were retained. Build configuration, candidate listing, module snapshot and hashes are in `evidence/final_build_configuration.txt`, `evidence/final_candidate_listing.txt`, `evidence/final_rebuilt_runtime_module_snapshot.txt` and `evidence/final_candidate_hashes.txt`.

### Four ordered map starts

All used the same final candidate, each in a fresh process and separate home, in the required order:

| Order | Map | Result | Evidence |
|---:|---|---|---|
| 1 | `mp_crash` | MP server/client active; first-person M16 and HUD visible. | PID 18800; capture `final_retest_mp_crash_20261123.png`; isolated home `campaign-route-checks-20261123\\01-mp-crash`. |
| 2 | `mp_castle` | MP server/client active; first-person M16 and HUD visible. | PID 11620; capture `final_retest_mp_castle_20261123.png`; isolated home `campaign-route-checks-20261123\\02-mp-castle`. |
| 3 | `nazi_zombie_prototype` | MP server/client active; first-person pistol and Zombies world visible. The T4 actor lethal path ran, but `zombie_head_gib` sound lookup and `_challenges_coop.gsc:206` kill/headshot state both threw script errors; repeated expression-parser errors remain. This is not a successful combat/corpse validation. | PID 2512; capture `final_retest_nazi_zombie_prototype_20261123.png`; isolated home `campaign-route-checks-20261123\\03-nazi-zombie-prototype`. |
| 4 | `bog_b` | MP server/client active; outdoor Bog B and first-person weapon visible. | PID 12904; capture `final_retest_bog_b_20261123.png`; isolated home `campaign-route-checks-20261123\\04-bog-b`, launched with `--coopmap bog_b`. |

The fresh retest observations and current binary hashes are in `evidence/final_candidate_retest_2026-11-23.txt`. These checks establish initialization, active client/server, and visible player/weapon. Crash and Castle team/class selection and HUD were observed. They do not establish full mission behavior. No actor combat, vehicle combat, Zombies rounds, mission completion, or checkpoint restoration was tested in this pass.

### Shared capabilities and profile reachability

The current MP source includes shared actor, animation, corpse, script-field, team/targeting, damage, vehicle, and network snapshot paths. The accepted Bog B changes include generic spawned-actor metadata handling, actor/render animation progression, corpse/ragdoll presentation, faction-aware friendly/enemy targeting, actor damage/hero metadata, and campaign snapshot map-center initialization. The final candidate's additional source changes increase the unified front-end image capacity and unload resident front-end zones before campaign map replacement.

Availability and verification are different claims. Bog B has the strongest demonstrated behavior for human campaign actors and targeting. The Zombies check proves map startup and player spawn, and the log shows a T4 actor lethal callback was reached; its missing `zombie_head_gib` alias and `_challenges_coop.gsc:206` undefined `kills`/`headshots` state threw script exceptions. Dismemberment and successful corpse presentation were not visually validated. Standard MP was shown to retain player/HUD behavior on Crash and Castle, but ordinary multi-client, FFA, and mixed NPC/player targeting were not tested. WaW campaign maps were not run. CoD4 campaign vehicle behavior beyond visible opening-world startup was not tested.

### Front end and campaign route

On the final candidate, SP → MP → SP front-end switches worked in one process. The CoD4 SP Mission Select page opened, but selecting and launching a mission from that page remains unverified. `spmap bog_b` reached active MP campaign gameplay. The frontend still reports the absent CoD4 `ui/code.txt` dependency and unsupported menu-script names; this is incomplete menu behavior, not a reason to restore the SP DLL.

The earlier Bog B-only bootstrap gate is removed. `IsIW3CampaignMapName` now recognizes the CoD4 campaign mission roots in the unified host and runtime; `--coopmap` and campaign transitions use that shared predicate. The fresh `--coopmap bog_b` route passed after this change. A fresh `--coopmap coup` launch selected the `coup` map but stopped before an active client/server: retail `maps/_drone.gsc:73` calls unknown native `setlookattext`. This confirms the broadened route reaches mission script startup, while showing that non-Bog-B campaign gameplay still needs native/script compatibility work. The route allowlist does not establish successful gameplay on every mission.

For WaW, `T4ClassifyRetailMap`/`wawmap` can identify installed retail map zones and the MP target selects T4 campaign/Zombies profiles. This establishes a code route, not per-map asset closure or gameplay. The installed WaW zone contains campaign, MP and four Zombies map fastfiles; only Castle MP and `nazi_zombie_prototype` Zombies were smoke-started here. Explicit unsupported actor queries and incomplete navigation/vehicle routes remain in `g_scr_main_mp.cpp`.

### Globalization review and profile guards

Shared behavior is the default where code supports it: the unified MP game target contains the shared actor runtime, campaign behavior is selected through the map session profile, and actor model/animation support is capability-gated rather than tied solely to `bog_b`. The source also retains genuine profile guards for T4 asset layouts, actor species and animation data, CoD4 campaign script semantics, network snapshot widths, and gametype/team policy. Those are valid adapters, not evidence of interchangeable content.

The remaining bootstrap gate for `bog_b` is a temporary compatibility restriction, not a demonstrated format requirement. `T4Coop_*` versus IW3 adapters are legitimate where they read different asset layouts or script contracts; their current reachability and behavior still need profile-specific verification. The source audit did not find grounds to remove those guards safely.

### Git preservation and unfinished Phase A items

The only pre-existing focused commit on the branch is `dd2278702fc1b01fbe7739ee388dce48fa1a144a` (`Fix CoD4 campaign snapshot origin center`). Its early campaign `SV_SetMapCenter({0,0,0})` correction is documented in the Bog B handoff and retained in the final build. No new implementation commit was made for this finalization run. The worktree contains extensive modified and untracked files, including runtime consolidation, actor, script, rendering, audio, checkpoint-probe, roster, test, and documentation changes. The full inventory is `evidence/git_status.txt`.

Unmet Phase A requirements:

1. Safely divide the existing accepted implementation from unrelated or incomplete experiments and preserve those units in focused reproducible commits.
2. Verify the Mission Select launch path and complete front-end navigation/script behavior.
3. Four old scratch home directories remain under the candidate Release and are explicitly accounted for here: `final-ordered-audit-20261123`, `final-ordered-audit-bogb-20261123`, `final-ordered-audit-castle-20261123`, and `final-ordered-audit-zombies-20261123`. Their recursive cleanup was rejected by automatic review; they were left intact. The four new required test runs used homes outside Release.
4. The Game Control source and registered MCP command now target the rebuilt MP-only validator DLL. The active MCP transport still holds the stale process and closed when it was stopped for reload, so this turn used the game's local pipe for status/capture and direct launches. Tool-mediated reload remains unverified.
5. Qualify broader profile behavior, including ordinary MP team modes, Zombies actors/combat, WaW campaign actors, and CoD4 campaign maps beyond Bog B.

## Phase B — source-derived capability and script audit

### Scope and method

`evidence/final_source_native_audit_2026-11-23.json` and `.md` were regenerated from the current source with `tools/iw3_campaign_coop_audit.mjs`. The scanner compares SP global/method registration tables, MP providers, campaign/T4 dispatch gates, compile guards, implementation names, source line locations, Bog B script call candidates, and literal GSC include/namespace dependencies. Its exact source hash and dirty-tree record are in the JSON.

The generated Bog B closure contains 109 retail GSC files and no missing required files. It extracts 621 SP native interfaces: 269 globals and 352 methods. Current MP provider counts in the scan are 303 globals and 461 method/provider names. The script marks 503 interfaces as resolving through generic/campaign MP providers, 16 as T4-only, 93 as missing an MP provider, five as explicitly unsupported/stubbed, and four as requiring further resolution. A resolver hit is not an A-equivalent parity finding. These buckets identify review targets only; they are not numbers of fully implemented features or proven script blockers.

The CSV `evidence/sp_mp_script_native_inventory_2026-11-23.csv` has one row for every SP registration, with SP/MP provider and handler references, source line, campaign route, extracted Bog B callsites, and explicit “not statically inferred” values for argument/return/side-effect contracts. Argument types, receiver semantics, control flow and implementation equivalence require handler-level review; those details are not safely inferred by the regex inventory. The tool caps callsite examples and has parser/receiver limitations documented in its report. Do not treat it as complete semantic classification.

To make handler review concrete, `tools/sp_mp_native_contract_audit.mjs` lexically inspected the provider implementations named by those registration rows. Its JSON/CSV (`evidence/sp_mp_native_handler_contracts_2026-11-23.json` and `.csv`) record 1,209 provider implementation references, with 1,110 bodies located and 99 not located by the lexical definition matcher. For located bodies it records the C++ parameter list, direct `Scr_Get*` argument indices, direct `Scr_Add*` return pushes, selected error calls, likely subsystem calls, and common receiver/state field names. For example, `abs` reads float argument 0 and pushes a float in both source providers; that is evidence for the simple native contract, but does not establish that more complex helpers preserve SP behavior. The matcher is lexical, may pick the first overload, does not follow helper call graphs, and cannot prove branches, side effects, or equivalence. Unlocated handlers are preserved as unresolved rows rather than silently counted as working.

The source-manifest comparison `evidence/sp_mp_source_manifest_comparison_2026-11-23.json` extracts paths from `common_files.cmake`, `sp_files.cmake`, and `mp_files.cmake`, and lists unified-target additions. It reports 704 SP-manifest paths and 708 MP-manifest paths, including 526 in both; 178 are SP-only and 182 MP-only. These are manifest entries, including headers and conditionally selected files, not compiled-object counts. The generated MP-only Release project is the authoritative build configuration; this static path set does not account for preprocessor guards or prove individual symbols linked.

The field inventory `evidence/sp_mp_script_field_inventory_2026-11-23.csv` extracts 207 literal SP/MP entity, actor, sentient, client/player, HUD and pathnode field-table entries with initializer evidence and registration source locations. The main registration paths are `GScr_AddFieldsForEntity` in `src/game/g_spawn.cpp:355` and `src/game_mp/g_spawn_mp.cpp:495`, SP script initialization in `src/game/g_scr_main.cpp:938`, and MP initialization in `src/game_mp/g_scr_main_mp.cpp:5692`. It does not expand data-dependent WaW custom entity field names: `G_T4Coop_AddEntityCustomScriptFields` registers those after map-entity parsing (`src/game_mp/g_spawn_mp.cpp:475`). `evidence/script_notification_callsite_inventory_2026-11-23.csv` contains 185 direct `Scr_Notify*` source callsites in game/VM code. This is a callsite inventory, not a complete listener registration or callback lifecycle audit.

### Capability matrix

| Subsystem | SP reference | MP-derived state | Finding |
|---|---|---|---|
| Host/runtime ownership | `scripts/sp/CMakeLists.txt`, `src/unified/unified_host.cpp` | Unified executable loads the MP runtime only; SP front page and Mission Select render in that process. | **D for the duplicate SP runtime host**, because the single host fulfills the observed menu/runtime ownership route. This does not imply complete SP menu behavior. |
| Player movement/view/damage | `src/game/g_active.cpp`, `src/game/g_client.cpp`, shared `bgame` and `cgame` | MP has complete conventional network-player path; campaign and T4 profiles adapt player state. Visible player/weapon on four maps. | **B by profile**: baseline spawn/render demonstrated, but broad campaign inputs, damage semantics, co-op synchronization and mode-specific behavior are not audited end-to-end. |
| Script compiler/VM/threads/waits/notifies | `src/script/scr_compiler.cpp`, `scr_vm.cpp`, `scr_variable.cpp`; MP registrations in `src/game_mp/g_scr_main_mp.cpp` | Shared VM and compiler; campaign dispatch adapters. Nacht expression parse errors; native inventory exposes unresolved registrations. | **B**: core VM exists, profile bootstrap and native contract parity are incomplete. No evidence supports replacing the VM or restoring SP DLL. |
| Actor/sentient spawn and lifecycle | `src/game/actor*.cpp`, `sentient*.cpp`; MP actor runtime in `src/game_mp/actor_runtime` | Shared MP actor capability is present; campaign fields/spawner metadata work in Bog B. WaW includes explicit unsupported actor query and spawn routes. | **B** for human campaign; **C** for specific T4 actor operations with explicit unsupported handlers; zombie-specific lifecycle not tested. |
| AI navigation, sensing, behavior | SP `actor_navigation`, `actor_senses`, pathnode and actor-state implementations; MP counterparts in actor runtime | Human actor framework exists; T4 path-node support is partial; `findpath` and some actor queries error as unsupported. | **B/C**: species/profile behavior, navigation parity and WaW co-op AI remain incomplete. |
| Animation/XAnim/anim trees | SP actor animation and XAnim; MP `actor_animapi.cpp`, `bg_animation_mp.cpp`, `cg_animtree_mp.cpp` | Corrected shared animation progression is available to human actors and T4 profile adapters. Bog B visual behavior accepted; zombies spawn only. | **B**: authored trees/formats differ; cross-profile animation state parity and transition/cleanup matrices unverified. |
| Death, corpse, ragdoll | SP actor corpse and ragdoll sources; MP `actor_corpse.cpp`, `g_player_corpse_mp.cpp`, `ragdoll/*` | Bog B corpse presentation and trajectory corrections accepted; T4-specific corpse/dismemberment constraints exist. | **B**: human campaign path has visual evidence; zombie dismemberment and full pool/reuse/restore parity unverified. |
| Team, target, crosshair, identity | SP sentient/team handlers; MP player/actor snapshot and `cg_compassfriendlies_mp.cpp` | Bog B friendly green/name and enemy red targeting were user-confirmed; regular MP player path remains. | **B**: not verified for ordinary human opponents, FFA, neutral actors, co-op peers, or all faction mappings. |
| Damage, hero protection, combat | SP damage/combat and script metadata; MP `g_combat_mp.cpp`, actor damage and campaign adapters | Bog B NPC combat and authored hero protection fixes are intended generic mechanisms. | **B**: limited accepted Bog B observation; damage matrix and non-Bog profiles unverified. |
| Vehicles/turrets/scripted motion | SP `g_scr_vehicle.cpp`, `g_vehicle_path.cpp`, `turret.cpp`; MP `g_vehicles_mp.cpp`, campaign adapters | Creation/ownership/path events and vehicle snapshots exist; missing tank turret combat, car crushing, helicopter unload/departure remain acknowledged gaps. | **B/C**: general foundations present; named mission behaviors absent/incomplete and not to be implemented in this phase. |
| Entity layouts, snapshots, map origin | SP/MP game entity layouts, `msg_mp.cpp`, `sv_snapshot_mp.cpp`, `cg_snapshot_mp.cpp` | Campaign map center correction committed; format/profile widths differ and have explicit adapters. | **A** for recorded Bog B origin synchronization and conventional MP smoke; **B** for full actor/vehicle fields, other campaign maps and mixed-profile replication. |
| Collision, movement, physics, movers | SP `cm_load.cpp`, game mover/physics and `g_scr_mover.cpp`; MP shared collision and `g_scr_mover.cpp` | Core MP collision/movement exists; campaign/T4 providers have different map/collision representations. | **B**: no systematic parity audit or broad runtime tests; mover/campaign object interactions incomplete. |
| HUD/UI/objectives/cinematics | SP `ui`, HUD elements, objective scripts and cinematic code; MP `ui_mp`, shared `cgame` HUD | MP frontends switch; Mission Select renders; CoD4 menu scripts/code zone missing. HUD targeting works in Bog B. | **B**: UI script call surface, objective lifecycle, cinematic synchronization and mission launch remain incomplete/unverified. |
| Audio, FX, vision/assets | Shared render/audio/effects source plus T4 asset adapters | Miles 7.2e retained. MP support zones and T4 OAT adapters load the tested content; warnings and Nacht parse errors remain. | **B**: per-map asset closure, script-driven FX/audio parity and WaW campaign asset coverage unverified. |
| Mission lifecycle and progression | SP `_load`, `_endmission`, `_autosave`, mission dvars and change-level | Campaign changelevel/retry adapters exist; `missionFailed` retries same map after delay rather than restoring checkpoint. Bog B only startup/transition checked. | **B/C**: progression parity absent; retry semantics are a fallback, not SP parity. |
| Save/checkpoint/persistent state | SP savegame/checkpoint code in `src/game`, `src/client`, save-related script callbacks | MP `IW3Campaign_SaveGameNoCommit` returns `-1`; T4 `SaveGame` warns and continues. Probe/archive pieces do not serialize/restore complete gameplay world. | **C** major gap: no working checkpoint restore or persistent campaign save. See architecture findings below. |
| Frontend/runtime reset/shutdown | SP host lifecycle; unified host, runtime and DB zone reset | SP/MP menu switching and Bog B map reload worked in final candidate. Shared session profiles clear selected T4 state on transitions. | **B**: only exercised routes proven; clean shutdown/reset and arbitrary mission switching are not. |

These are subsystem findings from the source and recorded evidence, not an exhaustive function-by-function semantic proof. The machine-readable script-native inventory is exhaustive for names found in the current SP registration tables; the profile matrix in `evidence/feature_profile_matrix_2026-11-23.json` records implementation/reachability/verification separately.

### Checkpoint and save architecture gap

CoD4 SP save callbacks and state restore cover more than a player blob: player/client state, entity and sentient state, script VM object graph and running threads, objectives and campaign dvars, vehicles/turrets, mission progression, and restore ordering across the server/client. The current MP script-VM graph encoder and `checkpoint_archive` format are probe scaffolding. There is no matching full world capture/restore pipeline, ownership protocol, or load ordering. `IW3Campaign_IsSaveRecentlyLoaded` returns false; save request returns `-1`; mission failure retries the current map. WaW `SaveGame` likewise has no backend. MP demo snapshot archives are rewind/spectator history, not persistent savegames.

Recommended future architecture: an MP-owned versioned checkpoint coordinator with server-authoritative capture phases, stable entity identity remapping, serializers for player/actors/vehicles/world-script state/objectives, script thread and wait restoration, client rejoin/synchronization, content/profile validation, atomic durable commit, and ordered restore before script threads resume. Keep CoD4 SP checkpoint policy separate from WaW Zombies and co-op policy while sharing serializers. Do not serialize raw pointers or assume MP demo snapshots equal a restorable world image.

### Campaign/profile inventory

`evidence/campaign_map_compatibility_inventory_2026-11-23.json` enumerates map fastfiles present in the installed CoD4/WaW English zones for CoD4 SP, CoD4 MP, WaW campaign, WaW MP, and Zombies. It distinguishes installed zone presence, recognized route, static dependencies, current blockers, and the last actual gameplay evidence. Installed fastfile presence does not prove every asset dependency is available to the unified loader.

The six profile-family assessment is:

| Profile | Compiled/reachable | Correct profile/data evidence | Gameplay evidence | Main missing work |
|---|---|---|---|---|
| CoD4 SP campaign | MP runtime contains shared campaign adapters; bootstrap recognizes the retail campaign mission allowlist. | CoD4 assets/scripts use IW3 campaign descriptor. | Bog B spawn; SP front-end route; `spmap bog_b`; fresh `--coopmap bog_b`. No other mission gameplay. | Per-map script/native/asset closure, mission lifecycle and checkpoint parity. |
| CoD4 conventional MP | Native MP profile and mode are retained. | Crash/Castle assets and MP snapshot path used. | Crash/Castle fresh start, player/weapon/HUD. | FFA/team matrix, network peers, bots, complete regression evidence. |
| CoD4 co-op campaign | Campaign co-op MP adapters and snapshot profile compiled. | Bog B session/profile and map center path exercised. | One-player Bog B startup; no multi-client co-op evidence. | Multiplayer synchronization, all mission bootstrap, complete combat/progression/save. |
| WaW SP campaign | T4 content provider/adapters route through MP on campaign descriptors. | T4 asset format adapter present; map-by-map requirements not evaluated. | None in this audit. | Actor/script/navigation/vehicle contracts and mission-by-mission profile coverage. |
| WaW MP | T4 map path and MP profile exist. | Castle fastfile/map path used. | Castle startup only. | Full ordinary MP regression and content-specific modes. |
| WaW Zombies | MP T4 co-op-capable runtime and zombie profile reachable. | Prototype zone loaded; zombie script-expression errors remain. | Prototype spawn only. | Zombie rounds, actor AI, damage/dismemberment, corpses, restart/save policy. |

### Ordered implementation roadmap

The sequence below is for future work; this audit did not implement these gaps.

| Milestone | Capability and source reference | Profiles / dependencies | Complexity and risks | Acceptance criteria |
|---:|---|---|---|---|
| 1 | Safe focused commits and clean source provenance for accepted dirty Phase A groups (`git status`, source diff, this report). | All; precedes further work. | High, because the worktree mixes unrelated and dependent changes; partial staging can break buildability. | Reviewed file/hunk manifest; focused commits; builds reproduce current MP-only candidate hash lineage; unrelated files remain untouched. |
| 2 | General CoD4 campaign bootstrap, using `IsIW3CampaignMapName` in `unified_host.cpp` / `unified_runtime.cpp`. | CoD4 SP and co-op; depends on per-map profile selection and session cleanup. | Medium; wrong asset/profile selection can corrupt map loading or route SP menu commands incorrectly. | Representative non-Bog-B early/mid/late map starts through MP host; no SP DLL; command transitions and snapshots initialized correctly. |
| 3 | SP native compatibility closure: audit handlers from `game/g_scr_main.cpp` against `game_mp/g_scr_main_mp.cpp`, starting explicit stubs/missing table entries. | CoD4 campaign, WaW campaign/Zombies; depends on stable receiver/profile adapters. | High; signature/side-effect mismatches can compile then corrupt VM or gameplay state. | Per-native contract rows include args, returns, receiver, side effects; script compile plus reachable path tests pass across profiles. |
| 4 | WaW actor query/spawn/navigation and species adapters (`T4Coop_UnsupportedActorQuery`, unsupported `findpath`/spawn routes in `g_scr_main_mp.cpp`). | WaW campaign and Zombies; depends on T4 path/entity schemas and shared actor lifecycle. | High; species policy, navigation graph and entity layouts differ from CoD4 humans. | Retail script fixtures enumerate/query/spawn species, navigate and target; zombie-specific attacks/death remain correct. |
| 5 | Mission lifecycle, UI scripts, objectives, cinematic synchronization and map transitions (`IW3Campaign_*`, `ui_mp`, SP UI handlers). | CoD4 campaign first; then T4 profile adapters. Depends on milestones 2–4. | High; lifecycle/thread ordering and frontend DB zones are sensitive. | Mission Select launches a real mission, objectives update, changelevel completes, cancellation/back/resume works without missing-native logs. |
| 6 | Checkpoint capture/restore and persistent campaign state (`src/script/scr_checkpoint.cpp`, `src/server_mp/checkpoint_archive.cpp`, SP save refs). | CoD4 SP policy; separate WaW/Zombies policy. Depends on stable entity lifecycle, script VM, mission flow. | Very high; incomplete restore can strand threads, duplicate entities, or desynchronize clients. | Save/load at checkpoint restores player, actors, vehicles, entities, VM threads, objectives and campaign dvars across process restart; failure/retry policy verified; no SP DLL. |
| 7 | Profile-by-profile content coverage and regressions across CoD4 MP, campaign, WaW MP, campaign and Zombies. | All six profiles. Depends on each subsystem milestone. | High test cost; differences in wire widths, species, assets and gametype rules. | Fixed representative map/scenario matrix with explicit gameplay behavior checks and no profile-specific regressions. |

## Evidence index and limitations

- Runtime consolidation and acceptance report: this file.
- Current source-derived native audit: `evidence/final_source_native_audit_2026-11-23.md` and `.json`.
- Per-native CSV: `evidence/sp_mp_script_native_inventory_2026-11-23.csv`.
- Handler-contract extraction tool and outputs: `tools/sp_mp_native_contract_audit.mjs`, `evidence/sp_mp_native_handler_contracts_2026-11-23.json`, and `.csv`.
- SP/MP source-manifest comparison: `evidence/sp_mp_source_manifest_comparison_2026-11-23.json`.
- Script field table inventory: `evidence/sp_mp_script_field_inventory_2026-11-23.csv`.
- Direct script notification callsites: `evidence/script_notification_callsite_inventory_2026-11-23.csv`.
- Installed-map inventory: `evidence/campaign_map_compatibility_inventory_2026-11-23.json`.
- Profile matrix: `evidence/feature_profile_matrix_2026-11-23.json`.
- Candidate build and runtime evidence: `evidence/final_runtime_consolidation_2026-11-23.txt`, `evidence/final_ordered_test_observations.txt`, `evidence/final_candidate_hashes.txt`, `evidence/final_rebuilt_runtime_module_snapshot.txt`.
- Fresh ordered retest and screenshots: `evidence/final_candidate_retest_2026-11-23.txt`, plus `evidence/final_retest_*_20261123.png`.
- Non-Bog B campaign bootstrap diagnostic: `evidence/final_retest_coup_script_error_20261123.png`; isolated console log under `campaign-route-checks-20261123\05-coup-bootstrap`.
- Source-to-build state: `evidence/git_head.txt`, `evidence/git_status.txt`.
- Earlier focused origin fix and limitations: `docs/reports/bog_b_spawn_fix/Bog_B_Spawn_Origin_Fix_Handoff.md`.

The script-native audit is generated from current source and installed CoD4 retail GSC files. It is not a whole-repository symbolic execution, exhaustive per-map script closure, native argument/signature extractor, or runtime semantic equivalence proof. WaW map inventory uses installed fastfile names; raw WaW script references are used only as development references, and no per-map WaW script closure was generated. No test was run for the six-profile full gameplay matrix. Accordingly, this report is a substantial, evidence-indexed gap audit, but **not a claim that every meaningful SP feature has already been exhaustively semantically classified**.
