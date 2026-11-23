# JohnShootsgood MP Runtime Consolidation

**Date:** 2026-11-23 (America/Phoenix)  
**Result:** The unified build/deployment is MP-only. The final candidate passed all four required fresh-start checks in order. CoD4 SP/MP front-end switching now works repeatedly in one MP process; the SP Mission Select page renders, and `spmap bog_b` reaches active campaign gameplay through the MP runtime. Overall acceptance remains **partial**: Mission Select reaches Prologue → F.N.G. → Recruit but Killhouse fails compiling on the missing MP `getCommandFromKey` provider, and Nacht script-expression errors remain. The route audit now covers 21 playable CoD4 campaign roots and all 22 retail CoD4 MP roots; static GSC closure for all campaign roots found no missing script paths, but native candidates and mission behavior remain unverified.  
**Source:** `C:\CODmashup\Sources\JohnShootsgood`, branch `codex/waw-zombies-hud`. The final candidate was built from dirty source HEAD `27040607404287ea28e013a48663e763d36804e7`; its route classifier and MP-only host/frontend/campaign-routing source are preserved in `55f4e12` and `55fe251`. The separately built MP-only Game Control validator is preserved in `11c3483`. The BGS/DObj context fix already present in the candidate is preserved in `6476111`; reusable map-session capability and wire profiles are in `bc2be89`; actor attachment and ragdoll state preservation during corpse cloning is in `1a5a4d8`; campaign use of the shared scripted actor animation tree is in `d259ef1`; CoD4 actor field aliases and cache reset are in `6005e92`; campaign entity script metadata parse/copy support is in `80df73c`; vehicle script-team replication is in `1c2e307`; six-wheel tank tag validation is in `6af013c`. `aa8ae57` commits actor crosshair/name replication and map-transition cache reset; `ab2539f` completes extended entity storage and the T4 render-frame animation sync hook. The source-current SP/MP native registry and lexical handler inventory is refreshed in `4ab9441`; its joined view preserves all provider traces in `80524fd`, with report documentation in `2f69d0a`. Rebuild after source finalization; the T4 animation path remains unverified in gameplay. Other implementation groups remain dirty.

## Result summary

The normal unified Release target builds and deploys `KisakCOD-MpRuntime.dll` as its only gameplay runtime. The isolated app has no `KisakCOD-SpRuntime.dll`; a module snapshot from the rebuilt candidate showed the MP runtime loaded. Final linker map instrumentation is disabled.

From the MP front end, the CoD4 **Single Player** entry prompted for a switch. Confirming it opened the CoD4 SP main menu in the same process. Selecting **Mission Select** displayed the missions list and preview page. Captures from the original menu qualification are `evidence/cod4_sp_frontend_mp_runtime_final.png` and `evidence/cod4_sp_mission_select_mp_runtime.png`; after the final rebuild, `evidence/final_rebuilt_sp_frontend.png` reconfirmed the CoD4 SP front page in an MP-runtime process.

The SP menu is only partially qualified. Runtime output reports that `ui/code.txt` could not load because the MP process does not load the CoD4 `code_post_gfx` zone; unsupported UI script names have also been reported. The main page and Mission Select render, and same-process SP → MP → SP switching succeeds repeatedly. A bounded Mission Select attempt selected Prologue → F.N.G. and Recruit, but the Killhouse script failed to compile at `maps/killhouse_code.gsc:1913` because MP has no `getCommandFromKey` provider. The server shut down before active mission gameplay; back navigation and resume behavior remain unchecked.

The rebuilt candidate reached active MP client and server states in the requested order: `mp_crash`, `mp_castle` (WaW MP), `nazi_zombie_prototype`, then fresh `--coopmap bog_b`. A supplementary CoD4 `mp_backlot` check also spawned with a visible M16. Fresh final-candidate captures show first-person player, weapon and HUD on all four ordered maps; the Nacht capture shows a first-person pistol in the Zombies world. Nacht continues to log script-expression parser errors. A separate same-process `spmap bog_b` from the SP front page also reached active MP campaign gameplay. The frontend asset pool was expanded for unified sessions and campaign map replacement now releases the resident frontend zones; this resolves the image-pool overflow and 14 MB allocation failure found during testing.

## Acceptance results

| Requirement | Observed result | Status | Evidence |
|---|---|---|---|
| One normal gameplay runtime | Unified Release target depends on MP runtime only; isolated app directory has no SP DLL | Pass | `evidence/final_build_configuration.txt`, `evidence/final_candidate_listing.txt` |
| Runtime module ownership | Rebuilt candidate process loaded `KisakCOD-MpRuntime.dll`; no SP runtime appeared in module snapshot | Pass | `evidence/final_rebuilt_runtime_module_snapshot.txt` |
| CoD4 SP front page in MP | MP menu's Single Player action switched to CoD4 SP front page in the same process | Pass for front-page entry and `startSingleplayer` return | `evidence/cod4_sp_frontend_mp_runtime_final.png`; `evidence/final_runtime_consolidation_2026-11-23.txt` |
| CoD4 Mission Select | Page navigation and Prologue → F.N.G. selection reached difficulty; Recruit launch loaded Killhouse then failed script compilation on missing MP `getCommandFromKey` | Page navigation pass; mission launch failed before active gameplay | `evidence/mission_select_attempt_2026-11-23.txt`; copied logs `evidence/mission_select_console_mp_2026-11-23.log` and `evidence/mission_select_games_mp_2026-11-23.log` |
| Full SP menu behavior | `ui/code.txt` missing from runtime; unsupported menu scripts observed. Mission launch and full navigation were not tested | Partial | SP captures above; rebuilt UI logs at `evidence/final_rebuilt_sp_frontend_unified_runtime.log` and `evidence/final_rebuilt_sp_frontend_console_mp.log` |
| Repeated SP/MP switch | SP → MP → SP succeeds repeatedly in one process, including return from Mission Select | Pass | `evidence/final_runtime_consolidation_2026-11-23.txt`; captures 111, 115 |
| Requested ordered map checks | Each fresh isolated launch reached `mode=MP`, `serverRunning=true`, `clientActive=true` in the exact required order; visible player/weapon was confirmed in the captures | Pass for startup and spawn gate | `evidence/final_runtime_consolidation_2026-11-23.txt`; isolated logs listed there |
| Direct campaign startup | Fresh `--coopmap bog_b` reached active MP gameplay and rendered the Bog B world | Pass | `evidence/final_runtime_consolidation_2026-11-23.txt`, capture 114 |
| Nacht to Bog B transition | `map bog_b` completes from active Nacht; rebuilt capture shows the Bog B outdoor scene without the former clipping | Pass on rebuilt candidate | `evidence/final_nacht_to_bog_b_transition_fixed.png`, `evidence/final_nacht_to_bog_b_transition_fixed_unified_runtime.log`, `evidence/final_nacht_to_bog_b_transition_fixed_console_mp.log` |
| Campaign aliases/save behavior | `spmap bog_b` from the SP front page reached active MP campaign gameplay. `spdevmap` was not exercised; checkpoint loads remain unfinished | Pass for `spmap bog_b`; remaining aliases/save behavior unverified | `evidence/final_runtime_consolidation_2026-11-23.txt`; `evidence/consolidation_source_diff.txt` |
| Zombies gameplay depth | Nacht reached active client/server state, but repeated script expression parse errors remain. Rounds, actor combat, and damage were not tested; visible spawn with a weapon is accepted as movement/look evidence per user instruction | Partial | Rebuilt Nacht capture and logs |
| Player input and campaign progression | Active Crash and Castle team/class selection and first-person player/world/weapon render; movement/look are accepted from visible spawn per user guidance. Mission start, checkpoints, mission completion, and Bog B vehicle/combat behaviors remain unverified | Partial | `evidence/final_runtime_consolidation_2026-11-23.txt` |

## Ordered validation

The same final isolated Release candidate was used for four fresh starts in this exact order. Each run used its own isolated home.

| Order | Map | PID | Active state | Capture and logs |
|---:|---|---:|---|---|
| 1 | `mp_crash` | 17680 | MP; server and client active; first-person M249 and HUD captured | `final_rebuilt_retest_mp_crash_20261123.png`; isolated home `campaign-route-checks-20261123\07-final-mp-crash` |
| 2 | `mp_castle` | 29292 | MP; server and client active; first-person M249 and HUD captured | `final_rebuilt_retest_mp_castle_20261123.png`; isolated home `campaign-route-checks-20261123\08-final-mp-castle` |
| 3 | `nazi_zombie_prototype` | 26872 | MP; server and client active; first-person pistol captured | `final_rebuilt_retest_nazi_zombie_prototype_20261123.png`; isolated home `campaign-route-checks-20261123\09-final-nazi-zombie-prototype` |
| 4 | `bog_b` | 14492 | MP; server and client active; started with `--coopmap bog_b`; first-person weapon captured | `final_rebuilt_retest_bog_b_20261123.png`; isolated home `campaign-route-checks-20261123\10-final-bog-b` |

The four ordered checks establish map initialization, active client/server state, and first-person player/weapon rendering. Per the user's guidance, visible player and weapon are sufficient to assume movement/look work; no position telemetry is claimed. Exact full command lines were not captured for the three default-map launches; Bog B's recorded argument was `--coopmap bog_b`. On the final candidate, same-process frontend switching passed, Mission Select rendered, and `spmap bog_b` from the SP front page reached active campaign gameplay. Nacht continues to emit script-expression parser errors, and mission progression/completion was not tested. Detailed hashes and run observations are in `evidence/final_candidate_retest_2026-11-23.txt`.

## Implementation notes

- `src/unified/unified_host.cpp` resolves SP and MP front-end identities to one MP runtime record, starts MP by default, and loads only `KisakCOD-MpRuntime.dll`. Campaign support fastfiles are staged into isolated homes from the configured build output.
- `src/unified/unified_runtime.cpp` adds the `kisak_frontend <sp|mp>` switch, routes the supported Bog B campaign entry through MP, accepts campaign aliases, and reports save/load as unfinished. When `coopmap` leaves a T4 session, it shuts down the server, synchronizes the render thread, shuts down the T4 preview, releases native T4 collision, and clears the T4 OAT session before loading IW3 campaign content.
- `src/ui_mp/ui_main_mp.cpp` uses CoD4 SP menu assets while SP front-end mode is selected. `ui_sp_unlock` is registered in MP UI. Returning to MP reuses the resident UI menu zone instead of loading it twice.
- `src/cgame/cg_hudelem.cpp` guards transparent HUD material elements against the observed fatal alpha assertion.
- `src/database/db_registry.cpp` and `src/qcommon/cm_load.cpp` use the MP ClipMapPvs asset path needed by the supported Bog B route. The unified asset pools retain both frontend menu definitions during switches; campaign replacement frees resident frontend zones before reloading the campaign BSP.
- `scripts/unified/CMakeLists.txt` builds/stages the MP runtime for the unified executable, removes the SP runtime dependency from the normal unified target, and stages the configured campaign support fastfiles.

Attempts to dynamically load the missing CoD4 UI code zone caused a database-worker fatal assertion and were reverted. The current main page and Mission Select work without that zone; related UI script behavior remains incomplete.

## Candidate and build evidence

- Build tree: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122`
- Release binaries: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release`
- Campaign support zones: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\zone\english`
- Executable: `KisakCOD-Unified.exe`
- Sole gameplay DLL: `KisakCOD-MpRuntime.dll`
- SP runtime DLL: absent
- Build configuration and listing: `evidence/final_build_configuration.txt`, `evidence/final_candidate_listing.txt`
- Final SHA-256 values: `evidence/final_candidate_hashes.txt`
  - `KisakCOD-Unified.exe`: `00A653B7C2D1B0F19C2C4E94120F22A691A15C0BC86F3B92CB1EA83158CC54DA`
  - `KisakCOD-MpRuntime.dll`: `80B55C67069F52E2DA5DFF46952EE06DC47051DE19AB4B46D11C5D6A8F8C8A9E`
  - `mss32.dll`: `54BDD8E2E633E1C751E2D88AFB2810BBAF60C85E385F4B1EFC00DC08F7F80486`
- Ordered state record: `evidence/final_ordered_test_observations.txt`
- Source HEAD and dirty worktree record: `evidence/git_head.txt`, `evidence/git_status.txt`

The final source was built from a dirty worktree with extensive pre-existing changes. The MP-only host/frontend/campaign-routing unit and the CoD4 route classifier were committed after the build from those same tested source bytes; actor/script/snapshot and other broader implementation groups remain dirty. The registered Game Control source now validates an MP-only deployment and no longer treats `bog_*` as requiring SP; its project built with zero warnings and errors. Its MCP transport was closed during the retest, so the updated connector could not be reloaded or used for these launches. Ordered checks used explicitly launched background test processes and the existing local game-control pipe/runtime commands for status and captures. The app Release directory has no SP runtime, but four scratch profile directories from earlier tests remain in it; the earlier recursive removal attempt was rejected by automatic review. The final acceptance runs used home directories outside app Release.

## Remaining acceptance work

1. Resolve missing MP `getCommandFromKey` on the F.N.G./Killhouse path and verify active mission launch, then qualify full back/resume behavior and remaining CoD4 UI code-zone/script dependencies.
2. Verify Nacht rounds/combat, Bog B progression, and checkpoint behavior where implemented.
3. Update and reload the registered game-control connector's runtime validation so it accepts the MP-only deployment and sends `bog_*` through MP.

## Operational note

During candidate validation, one accidental launch used the default user profile as its home directory and updated `C:\Users\Pregga\shared_settings.cfg` and `C:\Users\Pregga\unified_runtime.log`. The game process was stopped immediately. No exact recovery copy was identified, and access to Windows shadow-copy recovery was denied; those files were left as found after the update and were not edited further.


