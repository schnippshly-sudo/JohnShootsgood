# JohnShootsgood Bog B Gameplay Engineering Report

**Updated:** 2026-11-22  
**Scope:** Ongoing work against the isolated unified candidate. The 2026-11-21 Miles 7.0w audit is retained below as historical evidence; the current candidate has been restored to KisakCOD Miles 7.2e.

## Current status

- **Miles 7.2e is restored.** The isolated candidate stages the KisakCOD-bundled `mss32.dll` and its matching Miles providers. The candidate initialized audio and completed Bog B startup. Audio diagnostics remain enabled; the run still reports `WARNING: no alias prefix defined, using default`.
- **Bog B is active in the current candidate.** PID 20532 was launched directly with `--coopmap bog_b` from `Build/JohnShootsgood/unified/war-pig/app/Release`, using isolated home `Build/JohnShootsgood/mcp-sessions/bog-b-recovery-20261122`. The process-local bridge reports MP, `mapName=bog_b`, active client, running server, and available D3D device; a current CUA capture shows the first-person HUD and Bog B scene. Candidate MP DLL SHA-256 is `5EC582F5449A9E2A5E9390CE38CC076D8F5E3607B2000E42275625F460649561`; candidate executable SHA-256 is `702E13FAB378D30F6AC70D3CA01376FC7C27C69B1A167E53655CE659FA938322`. Steam is closed. The protected `actor-release` EXE and MP DLL hashes remain `035E7A4C6968E4464FAE3584E1E5D0FB8CCF624839A71B3ACC4235F03DE0589F` and `5D0CF7CE10F16CC37052D74F202CB3A2FA3089FAF15D15C1F64CB75165B2B23E`.
- **Player control and NPC-versus-NPC kills are user-confirmed and must be preserved.** The user explicitly reconfirmed that NPCs definitely kill one another. Do not retest that working behavior or frame it as a defect. The current screenshot also shows an active first-person player, but it does not independently verify movement controls. Earlier `viewpos` telemetry belongs to an older PID and is not evidence for this run.
- **Animation state continues on the client, but the stop-motion complaint is not accepted as fixed.** MP was cloning the authoritative server tree whenever actor DObjs were prepared, resetting client clip time to the latest server tick. The candidate keeps a separate client tree, clones on DObj rebuild, transfers state on new snapshots, and advances client DObjs in the render-frame update. A follow-up source trace found that `DObjTransfer` was also advancing a full frame immediately before the render update advanced that same frame; the candidate now transfers with zero residual time so MP's per-render update owns the full frame delta. In the current run, entity 1904 transitioned from `exposed_pain_back` to `casual_stand_idle_trans_in`; the idle clip advanced from 0.17 to 0.18 across 500 ms of snapshot time, with 11 ms render-frame deltas. This proves an active client clip transition and time progression after the timing correction. It does not prove smooth visible walking/running, natural blends, frame-rate independence, or negligible performance cost. Those remain open.
- **Additional current client animation sample:** `jsg_client_actor_anim_list` at snapshot 579850 found 14 actor/corpse entities; every listed entity had a client DObj and animation tree. Live entity 1904 remained at approximately `(5180, 1329, -11)`. Its `casual_crouch_idle_in` sample at snapshot 668550 showed normalized time `0.34 -> 0.34` with an 11 ms frame delta; the later sample at 701600 showed `0.07 -> 0.07`, also with an 11 ms frame delta. The 33.05-second snapshot interval is too long to distinguish an authored clip restart from a synchronization problem. This reinforces that animation advancement is present but does not qualify smoothness. The gameplay camera was pointed skyward during the console diagnostics; no visual motion claim is based on those frames.
- **SP/MP update-path comparison:** MP `CG_UpdateEntInfo` calls the actor snapshot synchronizer and then updates each client DObj using the current render `frametime`; SP also updates client DObjs once in its per-frame `CG_UpdateEntInfo`, while its snapshot transfer accounts for the later `animFrametime` split. MP actor entity positions still pass through `CG_CalcEntityLerpPositions` from `CG_AddPacketEntity`; the source does not show a missing positional-interpolation call. This comparison supports the zero-residual transfer correction, but source-path similarity cannot replace visible walk/run verification.
- **Corpse presentation is partially verified in a fresh Bog B run; transition quality and one short-lived body remain unresolved.** A one-shot debug camera now accepts the freshest valid corpse or an explicit entity, supports four cardinal sides, and has a paired restore command. The player was returned to the original spawn/view after inspection. In `evidence/shot0002.tga`, two grounded bodies are visible with heads and limbs present; `evidence/shot0003.tga`, captured 18 seconds later, still shows a body while a live Marine walks into the view. The live dump found five mature corpses with DObj/tree matches, two or three models, one or two attachments, zero hidden parts, and stationary trajectories; some ages exceeded four minutes. This is direct settled-corpse evidence, not a captured death-animation/ragdoll transition. A newer corpse appears in `shot0000.tga` but is absent in `shot0001.tga` 61 seconds later, with smoke at that location; whether it was gibbed, expired, or replaced is not established. Do not claim all corpse lifetimes or cleanup behavior is correct. NPC-versus-NPC kills remain user-confirmed working behavior and were not retested.
- **Remaining gameplay priorities are open:** friendly/enemy crosshair colors and ally names; Griggs protection; enemy helicopter hostility/deployment/departure; Abrams turret aiming/firing; tank-over-car sequence. Helicopter and tank work remains behind the earlier priorities.
- **Checkpoint restore and the earlier friendly-fire crash remain unresolved.** The runtime still reports that a complete campaign world image is unavailable for checkpoint restore.
- **An in-place `map_restart` hung PID 16996 during `Game Initialization` / `G_SetupWeaponDef`.** Windows marked it not responding and it consumed about one CPU core for at least five seconds with no further console-log writes. It was closed; PID 8640 was then launched directly into Bog B in a new isolated home and is responsive. This repeated restart hang is separate from user-confirmed NPC combat.
- **A scoped-view renderer warning was observed and remains unresolved.** During a brief Dragunov scope observation, the game printed `Too many visible static models - not drawing static model` twice. It was not seen in the immediately following unscoped frame; its source and gameplay impact have not been established. No warning was hidden or filtered.
- **Protected Release remains unchanged** and its hashes are recorded below. No Steam process was used for the current Bog B test. The source tree already contains extensive uncommitted integration work; this report does not attribute all existing changes to this task.

## Bog B behavior matrix (current evidence)

| Behavior | Status | Evidence boundary |
|---|---|---|
| Candidate launches directly into Bog B | Verified on the current candidate | Current isolated log records `Map startup complete: bog_b (sv_cheats=0)`; the live player view and active actor list were captured. The game-control transport is unavailable, so no bridge status is claimed. |
| Player active and controllable | User-confirmed; active client also observed | Player HUD and view weapon in `bog-b-live.png`; the user's gameplay report confirms movement and combat. No current position telemetry. |
| Soldiers spawn | Visually verified | `bog-b-live.png` and `bog-b-live-500ms-later.png` show soldiers in the encounter. |
| Actor animation update path | Targeted correction present; live cadence partially verified | Prior MP actor DObj preparation cloned the server tree each render. Current path clones on DObj rebuild and advances the client tree in the per-frame entity update. Entity 1107's reload clip advanced across snapshots; visual smoothness is not yet accepted. |
| Soldiers move / change pose | Partial; smoothness not accepted | A roughly 2.4-second live capture at about 49–60 FPS showed a nearby crouched Marine aiming and changing pose subtly. It did not show a clear walking/running gait. The clip-time samples prove animation advances, not that the visible result is smooth. |
| Render-rate behavior | Render loop responds to the cap; animation cadence not qualified | Earlier capped runs measured 73.5 FPS at cap 85 and 34 FPS at cap 30; the current live overlay ranged about 49–60 FPS. No matched visual animation A/B across frame caps has been recorded. |
| Animation CPU/GPU overhead | Unverified | One current process sample reported 2.812 CPU seconds over 2 wall seconds; no pre-change baseline, actor-only attribution, or GPU timing is available. |
| Smooth walking, idle, aiming, firing, transitions, and frame-rate independence | Not verified | A close standing/weapon-ready pose was viewed, but no readable walk/run sequence or controlled aim/fire transition was captured. The isolated session was returned to the normal spawn after camera work; an in-place restart then hung and was replaced by a fresh direct Bog B launch. |
| Client animation tree contents/time | Verified with one-shot diagnostics; presentation still partial | Current client entity 1107 had `exposed_crouch_reload`; normalized time advanced 0.38→0.54 across samples 450 ms apart, with 22 ms and 11 ms render-frame deltas. No clear walking/running cycle was captured. |
| NPCs fire at and kill one another | User-confirmed working behavior | User explicitly reconfirmed: NPCs definitely can kill each other. Preserve it; no kill retest was performed. Console corpse entities corroborate deaths but do not prove which actor caused them. |
| Corpse entities and pooled animation-tree binding | Verified by live entity diagnostic | `jsg_actor_dump` found five corpse entities, each with a DObj, the pooled tree bound, two models, and one attached model. |
| Death animation, head visibility, rendered corpse pose | Partial | Current candidate frame `bog-b-corpse-pose-20261122.jpg` and six 100 ms-spaced frames show one fallen soldier with head/body visible and a stable pose. A Marine was seen crouched and aiming immediately beforehand, but the hit and killer were not captured. This does not establish death-animation quality, ragdoll initialization, or cleanup. |
| Abrams spawns and moves | User-confirmed from prior Bog B gameplay | The user reports it appears and moves off-screen early. Turret combat remains unverified. |
| Mission objectives and completion | Not verified | No end-to-end mission completion result. |
| Scoped-view static-model warning | Observed; cause unknown | The Dragunov scope view printed `Too many visible static models - not drawing static model` twice. Not yet established whether the warning is limited to the scoped pass. |
| Checkpoint save/restore and friendly-fire recovery | Not verified; known gap | Earlier log says no complete campaign world image is available; prior player friendly-fire crash has no established root cause. |

## Historical Miles 7.0w investigation (2026-11-21)

This section records the rejected Miles 7.0w experiment and does not describe the current 7.2e candidate.

The runtime does not have a general inability to load Miles 7.0w. The direct Bog B MP log at `Build/JohnShootsgood/mcp-sessions/a8db8b30-62a6-4591-a8b0-daf1c2654b68/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log` records:

1. `Miles compatibility API: 7.0w.`
2. `sound system successfully initialized`
3. `Map startup complete: bog_b (sv_cheats=0)`

That run proves 7.0w loaded in the MP runtime and was sufficient for that Bog B startup path. It does not prove every other runtime path has compatible imports.

The later direct `mp_crash` attempt used the isolated candidate at `Build/JohnShootsgood/unified/war-pig/app/Release` with the same retail CoD4 7.0w DLL. The DLL loaded and MP engine initialization completed, then the runtime logger reported:

`Delay-load procedure not found: mss32.dll!_AIL_init_sample@8`

The installed 7.0w binary is version 7.0w, SHA-256 `94040E19177580544E78AA37BF5BBA6A28350D258B590CB7445DA5CCCA0D34A1`. Static string inspection found `_AIL_init_sample@12` and not `_AIL_init_sample@8`. The source compatibility code in `src/sound/snd_mss.cpp` dynamically selects 7.2e versus 7.0w forms for several wrapped sound calls, including sample initialization. That only helps callers that go through those wrappers. A direct delay-load for `_AIL_init_sample@8` bypasses those wrappers; the current vectored exception probe logs the missing procedure and continues exception search. It is diagnostic, not a delay-load resolver.

Both the SP and MP runtime DLLs import a library named `mss32.dll` into one unified process. Windows resolves one module of that name for the process, so simply staging 7.0w globally exposes both runtimes to the same export table. This is why a compatibility change that works on one content path can still fail on another. The exact binary call site that generated the `@8` request has not been attributed from current evidence, and it is not established whether that request is reached only through `mp_crash` startup or through a shared initialization ordering difference.

The source tree contains an experimental CMake change selecting the CoD4-installed 7.0w DLL and its matching Miles providers. This makes the staging choice explicit but does not resolve the missing import. Recommended next investigation, when implementation resumes: inventory delay imports and direct sound calls across both runtime DLLs, route every version-variable call through one verified adapter or retain a common provider satisfying all imports, and add a non-game startup check that confirms the full import surface before staging. Do not mark the current 7.0w swap as a fix.

### What the local installations establish about version provenance

- CoD4 retail root and its `bin` copy: Miles 7.0w, same SHA-256 as above.
- WaW retail and WaW mod-tools roots: no standalone `mss32.dll` found by the bounded file search.
- Local Black Ops retail roots searched: no standalone `mss32.dll` found.
- KisakCOD dependency copies: Miles 7.2e, SHA-256 `54BDD8E2E633E1C751E2D88AFB2810BBAF60C85E385F4B1EFC00DC08F7F80486`.

This establishes that the available 7.0w binary is from the installed CoD4 tree and that the checked KisakCOD dependency is 7.2e. It does not establish which Miles release WaW or Black Ops shipped with; those games may statically link, package, or otherwise provide audio differently.

## Bog B gameplay status

| Behavior | Status | Evidence boundary |
|---|---|---|
| Bog B starts in the isolated MP candidate | Verified in earlier candidate run | Candidate log records MP sound initialization and `Map startup complete: bog_b`. This is not the latest `war-pig` candidate after the later Miles staging change. |
| Player is active and controllable | User-confirmed | The user reports firing and killing a teammate. The earlier screenshots also show player HUD and weapon. This proves gameplay interaction, not full movement parity. |
| Player movement such as walking/strafe | Not established by retained telemetry | One earlier W tap was explicitly inconclusive; no player position trace was saved for it. Do not infer movement from scene differences across distant frames. |
| Soldiers spawn near the player | Visually verified in earlier isolated runs | The direct-run images show player HUD/weapon and nearby soldiers; the server was reported active on `bog_b`. |
| NPCs aim/fire and kill one another | User-confirmed | The user corrected the record: NPCs definitely can kill one another and generally fire weapons at each other. Treat this as real observed gameplay, not an inference from a rendered image. |
| NPC navigation beyond combat positioning | Partial / not fully characterized | Combat and kills are confirmed; no measured path following, cover selection, or squad navigation trace was captured. |
| Abrams tank spawns and moves | User-confirmed | The user says the tank is present and moves off-screen early. It was also visible at the edge of an earlier run 6 view. Movement/combat behavior was not otherwise qualified. |
| Mission objectives/progression | Not verified | No end-to-end objective or mission completion result is recorded. |
| Checkpoint save/restore and friendly-fire recovery | Not verified; reported crash remains unresolved | A user-reported friendly-fire crash exists. A separate `MT_RemoveMemoryNode` diagnostic has not been causally connected to that crash. The source still warns that full campaign world-image save/restore is not implemented. |

So Bog B was not merely a rendered scene: the user observed and performed combat interactions. The retained evidence does not support calling the mission fully qualified or claiming all controls, navigation, progression, or recovery work.

## Candidate and protected build identities

### Current isolated `war-pig` candidate (2026-11-22)

Path: `C:\CODmashup\Build\JohnShootsgood\unified\war-pig\app\Release`

| File | SHA-256 / version | Current result |
|---|---|---|
| `KisakCOD-Unified.exe` | `702E13FAB378D30F6AC70D3CA01376FC7C27C69B1A167E53655CE659FA938322` | Launched the MP runtime and Bog B. |
| `KisakCOD-MpRuntime.dll` | `3598524A28855C8F1526F26D622D082A84286CA3B71AEC25CA829C0E37FC66A2` | Rebuilt successfully on 2026-11-22; includes MP corpse presentation changes, client actor XAnim dump/list diagnostics, and the zero-residual MP snapshot transfer timing correction. |
| `KisakCOD-SpRuntime.dll` | `6CC18BE0FDDB70FF9535534F017C939098DA8A872AD69C6F1D7C097DC43925F4` | Present in candidate; no new SP gameplay check for this build. |
| `mss32.dll` | 7.2e; `54BDD8E2E633E1C751E2D88AFB2810BBAF60C85E385F4B1EFC00DC08F7F80486` | KisakCOD-bundled dependency restored. |

The current client-animation run uses PID 20044 and home `Build/JohnShootsgood/mcp-sessions/bog-b-animation-timing-candidate-20261122`. Its console confirms Miles/audio initialization, MP runtime startup, and `bog_b` map completion. The client actor list found active actor/corpse entities with client DObjs and trees. After the snapshot timing correction, entity 1904 showed a pain-to-idle transition; `casual_stand_idle_trans_in` advanced from normalized time 0.17 to 0.18 across samples 500 ms apart, with 11 ms render-frame deltas. The screenshot shows the live player view and a nearby soldier, but this is not smooth walking/running acceptance or correct corpse-presentation acceptance.

The client XAnim dump/list diagnostic and transfer-timing MP runtime rebuild completed successfully; the build log retains the compiler and MSBuild warnings, none filtered or suppressed. This is a build result, not gameplay acceptance. The protected `actor-release` MP DLL hash remains `5D0CF7CE10F16CC37052D74F202CB3A2FA3089FAF15D15C1F64CB75165B2B23E`; it was rechecked after the candidate build and not overwritten. Candidate PID 20044 is on Bog B with the first-person view live. The prior frame-cap test used only the isolated candidate's config; `com_maxfps` was restored to 85. The measured process cost is not comparable to a pre-change baseline.

The failed direct test was launched without Steam, selected `mp_crash`, and exited in about eight seconds. Its isolated log is `Build/JohnShootsgood/mcp-sessions/manual-miles70w-mpcrash-b5236376-b60c-4be8-a0d8-842ad36b0ae3/home/unified_runtime.log`. Windows Error Reporting recorded `KERNELBASE.dll`, exception `c06d007f`, consistent with the missing delay-load procedure. No map-start completion is recorded.

### Earlier isolated `war-pig-combat` candidate

Path: `C:\CODmashup\Build\JohnShootsgood\unified\war-pig-combat\app\Release`

Its MP runtime hash was `43E03F9266001225CD83F48C1B53495D972FFD614CAD6BE6380CC89FB9A8EB2A`; its staged Miles DLL was the same retail 7.0w hash. The earlier Bog B session proves audio/map startup for that candidate and path. It is an earlier build identity, so that result does not certify the later `war-pig` binaries.

### Protected Release

Path: `C:\CODmashup\Build\JohnShootsgood\actor-release\app\Release`

| File | SHA-256 / version |
|---|---|
| `KisakCOD-Unified.exe` | `035E7A4C6968E4464FAE3584E1E5D0FB8CCF624839A71B3ACC4235F03DE0589F` |
| `KisakCOD-MpRuntime.dll` | `5D0CF7CE10F16CC37052D74F202CB3A2FA3089FAF15D15C1F64CB75165B2B23E` |
| `KisakCOD-SpRuntime.dll` | `4E5D360501A9395F6297CAFD7FC5821908A65EF0167D25478D0A067BFFD57E0E` |
| `mss32.dll` | 7.2e; `54BDD8E2E633E1C751E2D88AFB2810BBAF60C85E385F4B1EFC00DC08F7F80486` |

These hashes were rechecked during the read-only audit and match the preserved Release record. The protected build was not overwritten.

## Crash and startup evidence, kept separate

| Observation | What is established | What remains unknown |
|---|---|---|
| Latest 7.0w `mp_crash` failure | Missing delay import `_AIL_init_sample@8`; WER exception `c06d007f`; no map start | Exact importing call site and whether the triggering path is map- or initialization-specific. |
| Earlier 7.2e MP launch | Reached MP team-selection UI; logs showed client loading to active and participant entity creation | No verified team spawn, controlled movement, or full match from that screen. |
| Earlier `R_BeginSharedCmdList` crash | WER offset mapped to a write through `frontEndDataOut` in `r_rendercmds.cpp`; a renderer-start guard was later added to `SCR_UpdateFrame` | The invalid pointer/call ordering was not proven from a dump. Later UI reach is correlation, not a complete renderer regression pass. |
| Earlier Miles `AIL_open_digital_driver` crash | A separate WER offset matched that Miles call; the same 44 kHz/16-bit configuration initialized successfully on a later Bog B run | Why the earlier run failed and whether audio device/provider state differed. |
| Earlier team-menu command exit | Process disappeared after menu commands and control transport closed | Exit cause was not established; do not attribute it to the command or Miles. |
| User-reported friendly-fire crash | User reports a crash after killing a teammate | Root cause remains unknown; the separate memory-tree probe is not proven causal. |

## Earlier Bog B warnings and current log observations

The entries below from 2026-11-21 are historical. The 2026-11-22 console still shows model-config-string abandonment warnings and `WARNING: no alias prefix defined, using default`; it also records successful sound initialization and map startup. None of these warnings were suppressed. Current console log: `Build/JohnShootsgood/mcp-sessions/bog-b-corpse-state-20261122/mp/mods/iw3_bot_warfare_kisak/console_mp.log`.

| Message / issue | Status and impact |
|---|---|
| Invalid rank `SSgt.` | Logged during successful map startup; unresolved content/native rank mapping. |
| Missing target names `introchopper1` and `introchopper2` | Logged as campaign target lookup misses; helicopters can spawn, per the user. The user asked that helicopter tag concerns not take priority. |
| Missing `maps/mp/bog_b_fx.gsc` and missing shock assets | Present in an earlier Bog B log, not confirmed in the latest Bog B log excerpt; historical content-registration issues. |
| Unknown entity type 252 during bullet-impact drawing | Historical warning in an earlier run; no verified user-facing failure tied to it. |
| Many AI color-node warnings | Observed in a Bog B startup log; exact gameplay impact not measured. |
| Checkpoint reports no complete world image | Known implementation gap; no real campaign checkpoint restore is established. |
| `introchopper1` wheel-tag error | User later confirmed helicopters spawn successfully and directed attention away from helicopter tags. Do not prioritize it over the Miles and gameplay issues. |

The historical 7.0w `mp_crash` delay-import failure does not describe the current 7.2e startup.

## Map coverage status

The 2026-11-21 map regressions followed Miles 7.2e restoration but preceded the 2026-11-22 corpse-only MP change. The newest MP DLL has so far been exercised on Bog B only; do not treat earlier map checks as acceptance of this exact DLL.

| Map/content | Most defensible status |
|---|---|
| `mp_crash` | Passed the Miles 7.2e smoke before the latest corpse-only MP change; rerun remains required for this exact DLL. |
| `bog_b` | Current candidate loads to active client/server; soldiers are visible and change pose across captures. User confirms player combat and NPC kills. Corpse appearance and smooth-animation acceptance remain open. |
| CoD4 `bog_a` | No current candidate gameplay verification recorded. |
| WaW `mp_castle` | Latest recorded run reached in-game player HUD and weapon after team/class selection before the corpse-only MP change; rerun remains required for the exact current DLL. |
| WaW Nacht / `nazi_zombie_prototype` | Latest recorded MP-route run reached first-person gameplay and cleared two script errors before the corpse-only MP change; rerun remains required for the exact current DLL. |
| War Pig (`pel1a` / campaign content) | Bog B has partial gameplay proof above; mission completion, full progression, saves, and recovery are not qualified. |

## Source changes and preservation

Repository: `C:\CODmashup\Sources\JohnShootsgood`  
HEAD: `dd2278702fc1b01fbe7739ee388dce48fa1a144a` (`Fix CoD4 campaign snapshot origin center`, 2026-11-21 11:47 local)

At the start of this audit, `git status --short --untracked-files=all` contained 195 expanded dirty paths: 144 tracked modifications and 51 untracked paths. The new audit report adds one untracked path. This includes a large pre-existing integration; the status count does not attribute those changes to the Bog B work. The prior 183-path snapshot at `docs/reports/bog_b_spawn_fix/evidence/source_tree_status_snapshot.txt` predates additional generated evidence and this session's edits, so it is not the current count. No source changes were reverted or committed.

The current task's source changes, alongside the large pre-existing dirty integration, include:

1. `scripts/unified/CMakeLists.txt` and `src/unified/unified_host.cpp`: the candidate stages KisakCOD's bundled 7.2e DLL and matching provider files. The former retail 7.0w experiment is no longer the default.
2. `src/cgame_mp/cg_ents_mp.cpp`, `src/cgame_mp/cg_local_mp.h`, and `src/cgame_mp/cg_view_mp.cpp`: client actor animation trees are cloned on DObj rebuild and synchronized on new snapshots before render-frame advancement. Full visual acceptance remains pending.
3. `src/game_mp/g_utils_mp.cpp`: `G_DObjUpdate` selects the actor-corpse pool tree for `ET_T4_ACTOR_CORPSE`, matching SP's use of `G_GetActorCorpseAnimTree`.
4. `src/game_mp/actor_runtime/game/actor_corpse.cpp`: MP corpse clones preserve the actor's attached model names/tags, attachment collision flags, hide-part bits, and actor payload before setting the pool index.
5. `src/cgame_mp/cg_consolecmds_mp.cpp`: adds one-shot `jsg_client_actor_anim_dump <entity>` and `jsg_client_actor_anim_list` diagnostics. They inspect current client XAnim state and the current client actor snapshot without per-frame logging or cheat dvar changes.

Other broad actor, script VM, map, checkpoint, sound, snapshot, and session changes were already dirty before the final stop request. The audit did not alter them. The workspace architecture report calls for one shared actor service with profile policies, a content-driven startup boundary, a shared compiler/VM with profile-owned native registrars, and ordered acceptance gates. Its specified gates include Crash, Castle, and Nacht regression before relying on shared actor behavior, plus separate proof of actor damage/death and full campaign session/checkpoint behavior. The implementation has not cleared those gates.

## Remaining work in the requested priority order

| Priority | Investigation / fix direction | Reason |
|---|---|---|
| 1 | Keep Miles 7.2e and its matching providers as the candidate default; keep audio warnings visible. | Done for the candidate; Bog B sound/startup smoke passed. |
| 2 | Verify smooth movement, idle, aiming, firing, blending, frame-rate behavior, and cost. | Partial: two captures show pose/placement change at about 90 FPS. No smoothness signoff or reliable GPU timing. |
| 3 | Verify death animation, body parts, corpse pose, ragdoll, and cleanup with actual Bog B kills. | Partial code fix built; post-death appearance remains unverified. |
| 4 | Restore campaign crosshair classification and ally names without changing ordinary MP. | Not started. |
| 5 | Restore Griggs's authored protection while leaving ordinary allies damageable. | Not started; controlled test must avoid incomplete checkpoint restore. |
| 6 | Fix hostile helicopter radar, authored troop deployment, departure, and relevant tag failures. | Not started; preserve the user's instruction to prioritize other errors over the earlier wheel-tag warning. |
| 7 | Restore Abrams turret tracking and machine-gun combat. | Not started. |
| 8 | Restore the scripted tank-over-car sequence without teleporting or hiding the car. | Not started. |

Cross-cutting: rerun `mp_crash`, Castle, and Nacht on the exact current MP DLL; keep Zombies on `nazi_zombie_prototype` through MP. Diagnose the teammate-kill crash separately from incomplete checkpoint restore.

## Evidence references

- Bog B spawn and runtime handoff: `docs/reports/bog_b_spawn_fix/Bog_B_Spawn_Origin_Fix_Handoff.md`
- Prior Bog B actor-list run: `Build/JohnShootsgood/mcp-sessions/bog-b-animation-list-followup-20261122/` (PID 10096; direct Bog B launch; retained earlier actor reload timing and player-view evidence).
- Current Bog B animation-transfer timing run: `Build/JohnShootsgood/mcp-sessions/bog-b-animation-timing-candidate-20261122/` (PID 20044; direct Bog B launch; current MP DLL hash shown above; retained client pain-to-idle clip diagnostics and the live player view).
- Current rendered corpse evidence: `Build/JohnShootsgood/mcp-sessions/bog-b-animation-timing-candidate-20261122/evidence/bog-b-corpse-pose-20261122.jpg` (single Bog B frame; head and body parts visible, without a controlled transition test).
- Short Bog B actor/corpse capture: `Build/JohnShootsgood/mcp-sessions/bog-b-animation-timing-candidate-20261122/evidence/actor-motion-01-20261122.jpg` through `actor-motion-06-20261122.jpg` (six frames about 100 ms apart; the saved sequence begins after the nearby Marine had already become a corpse, so it does not qualify live animation smoothness).
- Earlier close-view diagnostic run: `Build/JohnShootsgood/mcp-sessions/bog-b-clear-actor-view-20261122/` (PID 16996; closed after `map_restart` hung).
- Earlier direct Bog B logs, screenshots, and hashes: `docs/reports/bog_b_spawn_fix/evidence/`
- Architecture investigation: `docs/SP_MP_Unification_Architecture_Investigation.md` (actor ownership/behavior, VM and native boundaries, ordered packages and gates)
- Unified runtime consolidation research: `archive/UNIFIED_RUNTIME_CONSOLIDATION_RESEARCH_2026-11-17.md`
- Latest failed Miles 7.0w runtime log: `Build/JohnShootsgood/mcp-sessions/manual-miles70w-mpcrash-b5236376-b60c-4be8-a0d8-842ad36b0ae3/home/unified_runtime.log`
- Earlier Bog B 7.0w MP console: `Build/JohnShootsgood/mcp-sessions/a8db8b30-62a6-4591-a8b0-daf1c2654b68/home/mp/mods/iw3_bot_warfare_kisak/console_mp.log`
- Earlier team-selection attempt and Bog B observations: session records listed in `docs/reports/bog_b_spawn_fix/evidence/`

## Operational note

One brief relaunch attempt used PowerShell's reserved `$HOME` variable and therefore selected `C:\Users\Pregga` instead of the intended isolated home. That process was closed immediately. `C:\Users\Pregga\shared_settings.cfg`, `C:\Users\Pregga\unified_runtime.log`, and `C:\Users\Pregga\mp\servercache.dat` have 2026-11-22 12:31 AM timestamps. Their pre-launch contents were not backed up, so they were not rewritten from an assumed copy. All later tests used the isolated candidate home listed above.

At the time of this earlier update, candidate PID 20044 was running in Bog B without Steam. That session has since closed; see the current follow-up below. NPC-versus-NPC kills remain user-confirmed working behavior and were not retested.

## Bog B actor-animation follow-up (2026-11-22)

The Miles 7.2e candidate was relaunched directly into `bog_b` for a short actor capture. The current process is PID 26824 using `Build/JohnShootsgood/unified/war-pig/app/Release/KisakCOD-Unified.exe`, with isolated home `Build/JohnShootsgood/mcp-sessions/bog-b-animation-rapid-capture-20261122`. The game window shows the live Bog B first-person scene and a nearby friendly actor; the console log records successful sound initialization and `Map startup complete: bog_b (sv_cheats=0)`. No Steam process was running. The candidate MP DLL remains SHA-256 `3598524A28855C8F1526F26D622D082A84286CA3B71AEC25CA829C0E37FC66A2`; protected Release remains `5D0CF7CE10F16CC37052D74F202CB3A2FA3089FAF15D15C1F64CB75165B2B23E`.

Six consecutive rendered-window samples were saved under `Build/JohnShootsgood/mcp-sessions/bog-b-animation-rapid-capture-20261122/evidence/live-actor-01-20261122.jpg` through `live-actor-06-20261122.jpg`. The on-screen frame counter was roughly 70 FPS. The short sequence catches soldiers moving around the foreground vehicle, but the actor is partly occluded and sample timestamps were not recorded. It does not establish smooth walking, aiming, or idle motion, so animation acceptance remains open.

A preceding direct Bog B session, PID 27400, used isolated home `Build/JohnShootsgood/mcp-sessions/bog-b-live-animation-fresh-20261122`. Its one-shot `jsg_client_actor_anim_list` recorded 17 actor/corpse entities, each with a client DObj and animation tree. Several queried actor-type entities had completed death clips at normalized time 1.00 (`run_death_fallonback`, `run_death_facedown`, and `exposed_death_firing_02`). Those queries happened after the actors had already died; they do not qualify live locomotion or death-transition behavior. The repeated observation that NPCs kill each other remains user-confirmed and was not retested.

The game-control MCP transport was closed during these sessions, so the animation commands were run through the visible in-game console and the resulting console log was read from the isolated home. The live visual evidence and logs establish Bog B startup and actor-tree availability, not smooth animation or corpse correctness. Renderer output also repeated `Too many visible static models - not drawing static model` while scoped; its impact beyond that view is unknown.

One failed launch attempt briefly started candidate PID 3712 with PowerShell's reserved `$HOME` value still pointing at `C:\Users\Pregga`. PID 3712 was stopped immediately after the path error. The known profile files `C:\Users\Pregga\shared_settings.cfg`, `C:\Users\Pregga\unified_runtime.log`, and `C:\Users\Pregga\mp\servercache.dat` show writes at 5:22:30–5:22:32 AM on 2026-11-22. Their pre-launch contents are unavailable, so they were not overwritten from guessed copies. The subsequent test launches used unique isolated home paths under `Build/JohnShootsgood/mcp-sessions`.

At this report update, exactly one isolated candidate process is running: PID 26824, directly launched into Bog B, with Steam closed. The protected Release build remains unchanged.

## Bog B animation capture confirmation (2026-11-22, latest)

The current isolated candidate session supersedes the earlier PID 26824/rapid-capture status above. PID 26904 is running `Build/JohnShootsgood/unified/war-pig/app/Release/KisakCOD-Unified.exe`, launched directly into `bog_b` with home `Build/JohnShootsgood/mcp-sessions/bog-b-animation-startup60-20261122`. Exactly one candidate process is open; Steam is closed. Candidate MP DLL SHA-256 is `3598524A28855C8F1526F26D622D082A84286CA3B71AEC25CA829C0E37FC66A2`; protected Release remains `5D0CF7CE10F16CC37052D74F202CB3A2FA3089FAF15D15C1F64CB75165B2B23E`.

The isolated run generated 1,265 sequential 1280x720 TGA frames in `Build/JohnShootsgood/mcp-sessions/bog-b-animation-startup60-20261122/mp/mods/iw3_campaign_coop/screenshots/`. A close crop of frames 60-71 shows the nearby soldier changing leg placement, torso, and rifle pose incrementally while moving around the foreground car. This is direct evidence that a live actor's pose advances across consecutive frames in this startup segment. It supports smooth animation for this observed movement, but does not qualify all locomotion, transitions, aim/fire, death, or long-duration behavior. The earlier claim that smooth animation remained wholly unverified is superseded by this narrow result.

NPC-versus-NPC kills are user-confirmed working behavior and remain out of the defect list; they were not retested. Corpse appearance/settling remains a separate unqualified item. The game log ends with the `cl_avidemo 0` command; no source change was made in this capture pass. Review artifacts, including the 12-frame contact sheet, are under `Build/JohnShootsgood/mcp-sessions/bog-b-animation-startup60-20261122/mp/mods/iw3_campaign_coop/animation-review/`.

## Bog B corpse-view follow-up (2026-11-22)

The user reconfirmed that NPCs can kill one another. Treat NPC-versus-NPC kills as working behavior; this is not a defect and needs no extra validation for the current investigation. Keep that separate from player kills and corpse presentation.

The newest candidate MP runtime DLL SHA-256 is `17967E0DC3704CF5C399FD90D98A839ADA7620F2A4722BB1C8B53E012A333E75`; the protected `actor-release` DLL remains `5D0CF7CE10F16CC37052D74F202CB3A2FA3089FAF15D15C1F64CB75165B2B23E`. Direct launch into `bog_b` reached MP runtime initialization and began initializing campaign actors in isolated home `Build/JohnShootsgood/mcp-sessions/bog-b-corpse-visual-20261122` (PID 18968). The console contains repeated successful actor-animation initialization and ally/axis threat-group assignment. Its current visible warnings include abandoned model config-string slots and `no alias prefix defined`; no script/engine `ERROR` or failed actor-init entry was found in the scanned portion. The game-control MCP transport remains closed, so no fresh visual corpse inspection or live `jsg_actor_dump` was obtained in this run. Corpse appearance/settling therefore remains unqualified.

A fallback launch attempt briefly used PowerShell's reserved `$HOME` variable and selected `C:\Users\Pregga` as its home path. That process (PID 13024) was stopped immediately; its `C:\Users\Pregga\unified_runtime.log` was updated, and no attempt was made to reconstruct or overwrite prior profile state. The subsequent Bog B process uses the isolated path above. At report time PID 18968 is the sole KisakCOD process, and Steam is not running.

## Bog B corpse ragdoll trajectory follow-up (2026-11-22)

The user reconfirmed that NPCs can kill one another. Preserve this as working behavior; it is not a defect and was not retested in this corpse investigation.

The isolated candidate is PID 26860, running `Build/JohnShootsgood/unified/war-pig/app/Release/KisakCOD-Unified.exe` and loading `KisakCOD-MpRuntime.dll` from the same candidate directory. Steam is closed. The candidate executable SHA-256 is `702E13FAB378D30F6AC70D3CA01376FC7C27C69B1A167E53655CE659FA938322`; candidate MP runtime DLL SHA-256 is `432C13CA604B83851D0E1DFB3B8DFAC735E38DB9E1B4EA54493F8AB8551C431F`. The protected `actor-release` MP runtime DLL remains `5D0CF7CE10F16CC37052D74F202CB3A2FA3089FAF15D15C1F64CB75165B2B23E`.

In `src/game_mp/actor_runtime/game/actor_corpse.cpp`, MP previously assigned `TR_ACCELERATE` to the corpse clone before checking whether the source actor had an active ragdoll trajectory. That erased the input to the later preservation path. The current candidate captures the source trajectory type and ragdoll predicate before cloning, then keeps the source type when ragdoll is active; non-ragdoll corpses continue through the existing accelerated setup path. The correction is at lines 629-646. This mirrors the SP ordering and preserves the existing actor-to-corpse integration.

The Bog B runtime log contains 79 `JSG actor corpse trajectory` transitions. For the first four and the tail entries inspected, source type is 11, `sourceRagdoll=1`, and the clone type remains 11. The MP process has the candidate DLL loaded. Earlier live diagnostics in this same isolated session reported corpse DObjs and animation trees present, with model parts not hidden. Mature corpses later settling to stationary trajectory is expected; this does not establish that the rendered death transition or settled body is visually correct.

The game-control connector returned `Transport closed` when status/log calls were refreshed. The isolated runtime log confirms MP initialization, the Bog B map was queued as the first gameplay map, and the local pipe was opened. The prior live status query for PID 26860 reported `mode=MP`, server running, active client, and `mapName=bog_b`. The current CUA view used in this follow-up is partly blocked by nearby geometry and does not show a clean post-death body, so visual corpse/T-pose acceptance remains open. Do not claim corpse presentation is fixed from trajectory telemetry alone. The newest build has not yet had mp_crash, Castle, or Nacht regression rerun.

## Bog B current candidate audit (2026-11-22, continuation)

A fresh read-only query through PID 26860's existing local game-control pipe reports MP, `mapName=bog_b`, `serverRunning=true`, `clientActive=true`, and an available D3D device. The MCP bridge itself still reports `Transport closed`; the process-local pipe remained available. Steam is closed. The running candidate continues to load the MP DLL from `Build/JohnShootsgood/unified/war-pig/app/Release`; the protected `actor-release` executable and DLL were not changed.

The candidate Miles runtime was checked against both file version and loaded modules: `mss32.dll` is version `7.2e` (SHA-256 `54BDD8E2E633E1C751E2D88AFB2810BBAF60C85E385F4B1EFC00DC08F7F80486`) and is loaded from the isolated candidate app directory. Matching candidate providers `mssmp3.asi`, `mssvoice.asi`, `milesEq.flt`, `mssdolby.flt`, `mssds3d.flt`, `mssdsp.flt`, `msseax.flt`, and `msssrs.flt` are also loaded from that build's `miles` directory. The runtime log reports initial MP audio activation ready. No audio warnings were suppressed; the scanned console still reports `no alias prefix defined` among other existing warnings. This is the bounded startup smoke required for the current candidate, not a broader audio qualification.

A new `jsg_actor_dump` on this same run found five mature corpses and seven live actor entities. All five corpses had a matching pool slot, DObj, bound pooled animation tree, two models, one attachment, zero hide/part bits, and stationary trajectory after 8.6 to 48.2 seconds. The trajectory trace count in the active console reached 136; the sampled source-to-clone transitions retained type 11 with `sourceRagdoll=1`. This verifies MP state and ownership data after deaths, but not the visible death transition or final body pose. The current captured player view points toward the bus/sky and does not include a clean corpse; no new visual corpse acceptance is claimed. NPC-versus-NPC kills remain user-confirmed working behavior and were not retested.

A bounded five-second read-only sample on the active Bog B process measured about 89.9 host frames per second, 5.6% process CPU across 12 logical processors, and 985.4 MB private memory. GPU timing and server-tick timing are not exposed by this build. There is no matched pre-change baseline, so these figures describe the candidate session and do not prove that the animation change has no CPU/GPU cost.

Current evidence does not close the full stop-motion report: the MP client updates DObjs with render-frame `frametime` in `CG_UpdateEntInfo`, and saved 60-FPS captures from the immediately preceding candidate show incremental changes in a moving actor's pose. But idle, aim/fire transitions, multiple frame rates, and matched cost comparisons remain unqualified. The exact candidate MP DLL SHA-256 is `432C13CA604B83851D0E1DFB3B8DFAC735E38DB9E1B4EA54493F8AB8551C431F`; candidate executable SHA-256 is `702E13FAB378D30F6AC70D3CA01376FC7C27C69B1A167E53655CE659FA938322`.

## Reversible corpse-view test (2026-11-22, latest)

A diagnostic-only extension to `src/game_mp/g_main_mp.cpp` makes corpse inspection repeatable without leaving the player teleported. `jsg_debug_view_actor <entity|latest_corpse> [player|north|east|south|west]` resolves the freshest valid pool entry at execution time and supports a chosen view side. On its first use, it saves the active player's position and angles. `jsg_debug_restore_view` calls the same `TeleportPlayer` path to restore that saved state; a new level clears the snapshot. Runtime testing confirmed the tool selected live corpse entities, and the restore output returned player 0 to `(6007.9, 1311.9, 14.2)`, yaw `-180`. The post-restore CUA frame matched the original spawn view. The helper adds no per-frame work.

The isolated `war-pig` candidate was rebuilt successfully with this change and launched directly into Bog B as PID 26848, no Steam. The process-local status reports MP, active client, server running, D3D available, and `mapName=bog_b`. Candidate MP DLL SHA-256: `5EC582F5449A9E2A5E9390CE38CC076D8F5E3607B2000E42275625F460649561`. Candidate EXE SHA-256 remains `702E13FAB378D30F6AC70D3CA01376FC7C27C69B1A167E53655CE659FA938322`. Protected Release remains unchanged: EXE `035E7A4C6968E4464FAE3584E1E5D0FB8CCF624839A71B3ACC4235F03DE0589F`; MP DLL `5D0CF7CE10F16CC37052D74F202CB3A2FA3089FAF15D15C1F64CB75165B2B23E`.

The engine saved four actual Bog B views in `Build/JohnShootsgood/mcp-sessions/bog-b-corpse-camera-sides-20261122/mp/mods/iw3_campaign_coop/screenshots/`:

- `shot0000.tga` shows a recently created grounded body. `shot0001.tga`, captured 61 seconds later, shows smoke at that location but no same visible body. The cause may be a scripted/explosive effect, expiry, or pool replacement; current evidence cannot distinguish these.
- `shot0002.tga` shows two grounded bodies with heads and limbs visible beside the tank. `shot0003.tga`, captured 18 seconds later, still shows a corpse while a live Marine enters the view. This supports stable settled-body presentation for the observed corpses; it does not qualify the death animation or initial ragdoll transition.

The same runtime's `jsg_actor_dump` found five mature corpses with matching pool slots, server DObjs and pooled animation trees, two or three models, one or two attachments, zero hidden/part bits, and stationary trajectories. The later dump includes corpse ages from about 70 to 256 seconds. The selected long-lived Marine corpse model remained present across the visual captures. The console had 51 ragdoll trajectory-copy events with `sourceRagdoll=1` and matching source/clone type 11. A bounded search found no script compile, unknown-method/function, or fatal errors; the three matches for `error` were only `Adding channel: error` registration messages.

The current camera is restored to Bog B's original spawn view and the game remains available for continued testing. The corpse integration is now visually verified for intact, settled bodies across two views, but multiple-death transitions, intentional gibbing/cleanup, death-animation quality, and corpse stability across long play remain open. NPC-versus-NPC kills remain user-confirmed working behavior and were not retested.

## Bog B client drop after reported enemy kill (2026-11-22)

The user reported that after killing an enemy the level appeared to restart as if friendly fire had occurred. At inspection, candidate PID 26848 still had `mapName=bog_b`, `serverRunning=true`, and a moving frame counter, but `clientActive=false` (`CL_GetLocalClientConnectionState(0) != CA_ACTIVE`). A CUA screenshot showed the `COOP / bog_b / Waiting for other players...` connection screen. A bounded 10-second wait did not restore an active client. Before any recovery command, the console log contained only the original Bog B server initialization and original ClientBegin; searches found no `CoD4 campaign co-op mission failed`, `T4 co-op mission failed`, or `failed mission: Friendly fire` entry. Therefore the evidence does not establish that the reported enemy kill caused a friendly-fire failure or that the server had restarted; the client had fallen out of CA_ACTIVE while the original server remained up.

Retail CoD4 `raw/maps/_friendlyfire.gsc` compares the damaged entity's team with `level.player.team`; a nonmatching team grants enemy-kill participation points and returns, while matching-team damage applies the friendly penalty. The current runtime log did not expose the damaged entity's team or a friendly-fire notification, so the classification of the reported target remains unverified.

For recovery, a `map_restart` command was issued to the already inactive client/server session. This caused a second server initialization, after which the client hit `CL_CGameNeedsServerCommand: EXE_ERR_RELIABLE_CYCLED_OUT`, the window went black, and PID 26848 became unresponsive. That restart failure followed the recovery command and is not evidence about the original enemy kill. PID 26848 was closed before another game was launched. A first recovery launch was immediately closed when its home-path variable resolved incorrectly; it loaded the candidate MP DLL but was not used for gameplay. PID 20532 was then launched directly with `--coopmap bog_b`, the candidate MP runtime, no Steam, and the isolated home listed above. After load completion it reached `clientActive=true`, `serverRunning=true`, `mapName=bog_b`; the current diagnostics show no engine or script errors. Actual player movement after recovery has not been tested.

## Bog B corpse visual acceptance and current live state (2026-11-22)

The user visually confirmed that the Bog B corpses look good. This aligns with the retained candidate screenshots documented in `Bog B corpse-view follow-up`: intact grounded bodies remained visible across the two inspected views, including a later view 18 seconds after the first. No corpse rendering change was made in this follow-up. A fresh server actor dump on candidate PID 20532 found five mature corpses with matching pool slots, DObjs and pooled animation trees; all had zero hidden/part bits and stationary trajectories, alongside eight live actors. The game-control backbuffer capture is unavailable for this manually launched process, so this follow-up adds no new screenshot. The diagnostic camera was restored with `jsg_debug_restore_view`; status afterward remained MP `bog_b`, server running, client active, D3D available. Death-transition timing and long-play expiry remain separate from the visually accepted settled-body presentation. NPC-versus-NPC kills remain user-confirmed and were not retested.

The user also accepted the observed animation tweening. Together with the earlier recorded motion clips and current log samples showing frame-time animation advancement, this accepts the observed blend/motion quality; it does not qualify every animation state or matched performance cost.
