# Campaign splitscreen: focused repair and final status

Date: 2026-11-28 (local project date; final session manifests cross into 2026-11-29 UTC)  
Source commit: `e947df84e21b823300a7f7ea1497c18a0517ba88`  
Final build: unified MP-only Release Build 130, `Release|Win32`  
Final deployment: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release`

## Overall result

The final focused repair **did not correct the first-view world corruption**. The dual-camera renderer and most of the supporting client ownership fixes are now real and observable, but the required visual acceptance criterion still fails: in the normal P1-top/P2-bottom configuration, the upper view has missing sky and malformed geometry while the lower view is substantially intact. This is not playable splitscreen and is not a completed implementation.

| Requirement | Result | Evidence and limit |
|---|---|---|
| Second local CGame initialization | **Verified** | Fresh Build 130 Bog B opt-in run reached observer state 9, client number 1, advancing snapshots, and `cgameInitialized=1`. No animation-index error appeared. |
| Two cameras submitted and drawn in one presented frame | **Verified** | Build 130 logs show local clients 0 and 1 submitted at `[0,0 1280x360]` and `[0,360 1280x360]`; the captured game window contains both. |
| Correct world rendering in both viewports | **Unresolved; acceptance failed** | Final Build 130 capture 182 has a missing/black sky region and visibly malformed upper geometry. The lower scene is much more correct. |
| Independent first-person weapon rendering | **Partially verified** | Both viewmodel paths appear in the dual capture. Independent animation changes and weapon firing were not measured. |
| Independent functional HUDs and ammunition | **Partially verified** | Per-client screen composition ran for both views and HUD elements were visible. Per-player ammo independence and all HUD placement were not tested. |
| Player 2 Bot Warfare autonomy | **Partially verified** | Slot 1 reached an in-world spawn; the Bot Warfare controller bound to P1 and logged a native route. Independent movement/combat after observer shutdown was not measured. |
| Player 1 movement/look/shoot and world-model interaction | **Unresolved** | No input-driven dual gameplay test was run after the renderer failed visual acceptance. |
| Ordinary single-view compatibility | **Verified** | Build 128 dual-to-single transition returned to one first-person view. Build 130 fresh default startup remained single-view, ran for five minutes, and shut down cleanly. No `BG_GetAnimationForIndex` or unknown-tree error appeared. |
| Live re-enable after disabling splitscreen | **Failed in the tested session** | Re-enabling the observer after a dual-to-single reset produced stale/illegible packets and did not restore the second view. Fresh opt-in startup did work. |
| Stable playable splitscreen | **Unresolved** | No five-minute dual-view run, movement/combat acceptance, or correct two-half image exists for the final build. |

## Established root causes and fixes

| Defect | Finding and disposition |
|---|---|
| Animation-tree lookup ownership | The original second CGame shared the primary client animation lookup row and failed loading `standsawgunner_aim`. Client lookups now use separate rows (client 0 and client 1) while server lookup ownership remains separate. A fresh dual CGame initialized in Build 128 without that error. |
| Stale global animation-script pointer | After secondary CGame teardown, `BG_GetAnimationForIndex` could use `globalScriptData` left pointing into the cleared context. It now resolves from the currently bound `bgs` first and falls back to the legacy global only when no BGS is bound. Build 128 dual-to-single and Build 130 single-view runtime showed no animation-index error. |
| PMove storage | `cg_pmove` is now per local client. Build 128 traces show distinct P1/P2 `pmove` and `playerState` addresses reaching mantle/prediction code. |
| Client initialization re-entry | Shared initialization is guarded and per-view CGame storage is kept separate. Shared FX initialization no longer reinitializes the engine-wide effects/marks pools when client 1 starts. The second CGame passed fresh initialization. |
| AimTarget and AimAssist out-of-bounds writes | Their storage and lookup paths now cover two local clients; per-client bounds checks and DObj lookups use the local-client owner. These fixes remain in source. |
| Mantle/prediction pointer corruption | The secondary prediction path now receives its own PMove and playerstate storage. Both clients reached `Mantle_Check` in Build 128 with separate PMove pointers and no pointer fault in that run. This does not establish long-run dual stability. |
| DObj handle-map ownership | Client DObj handle ownership/mapping was corrected so the second client can create and resolve its own viewmodel/entity DObjs while keeping the static global-client limit at one. |
| `FX_FreeMarkTriGroups` hang | Live Build 106/107 dumps showed the main thread cycling a stale/cyclic tri-group free list after secondary initialization reset the shared FX system. Shared marks/FX storage is now initialized once and simulation remains shared; the old loop did not recur in the later bounded runs. |
| Collision-world overwrite | A live Build 104 data watch caught `CG_ClearEntityCollWorld(1)` clearing beyond the one-row collision arrays and overwriting adjacent night-vision dvar pointers. Collision-world storage now has local-client capacity and bounds checks. |
| Missing backend multi-view loop | The screen path now collects both local views before backend execution, and `RB_Draw3D` iterates each collected `GfxViewInfo` in P1-then-P2 order. This fixed the prior one-view-only backend submission. |
| First-view scene corruption | **Still unresolved.** See the ownership comparison below. |

Earlier hang evidence remains available at `C:\CODmashup\Temp\splitscreen-build106-live-hang.dmp` with `splitscreen-build106-live-hang.txt`, `splitscreen-build106-live-hang-second.txt`, and `splitscreen-build107-live-hang.dmp` / `.txt`. The Build 104 overwrite watch is `C:\CODmashup\Temp\splitscreen-vision-dvar-write-watch.dmp` and `.txt`.

## Renderer ownership investigation

### What the ordering experiments established

The defect follows the first camera constructed in the frontend, even when the backend order is changed. Rebinding the backend scene-local-client selector did not repair it. Skipping post-processing alone did not repair the normal-order result. A reverse-backend plus skipped-post-processing diagnostic could display both views in one earlier experiment, but it did not meet the normal-order/post-processing acceptance requirement. Changes to viewport clears, D3D9 clear scoping, sun effects, and shellshock blend also failed to correct the normal image.

The reverse-submit and reverse-backend controls were removed from the source in Build 130 after their results were captured. The normal P1-then-P2 submission and backend order are the only remaining path. The half-view D3D9 clear scoping remains as a renderer correctness fix; it did not fix this corruption, and the final single-view capture showed no visible regression at 1280x720.

### Data ownership and comparison

The source audit found a single global `GfxScene` scratch object. `R_ClearScene(1)` clears and reuses its DObj/model/brush arrays and DPVS visibility state before the second camera is collected. `GfxViewInfo[0]` and `[1]` are distinct records inside the frame's `GfxBackEndData`. Each record copies its scene definition, view parameters, viewports, and shadowable-light values. Its lit/decal/emissive draw lists point into ranges of the shared frame `drawSurfs` array. Dynamic skinned surfaces and entity metadata are backed by shared frame buffers with allocation cursors.

For one diagnostic frame, Build 128 captured the first view after its frontend construction and compared it after constructing view two. The temporary hash probe measured:

- The first `GfxViewInfo` hash was unchanged.
- The first view's three draw-list pointers/counts and draw-list contents were unchanged.
- The first draw-surface prefix, skinned-surface buffer prefix, and `gfxEnts` prefix were unchanged.
- Shared scene scratch and DPVS visibility scratch changed, as expected from the second `R_ClearScene`/scene build.
- The shared cursors grew: draw surfaces `1836 -> 5108`, skinned-surface bytes `59200 -> 139560`, and entity metadata `7 -> 13`; scene counts were DObjs `164 -> 164`, models `71 -> 70`, brushes `225 -> 225`.

The comparison log is in `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\27fecd2d-561b-4378-8c42-4d4c83384454\home\mp\mods\iw3_bot_warfare_kisak\console_mp.log`. The diagnostic code was removed before the final build. This evidence rules out mutation of the captured first-view record and backing prefixes, but it does not prove every pointer target is isolated. Shared render-target/backend state, uncaptured per-view allocation data, world visibility inputs, or another order-sensitive renderer operation remain hypotheses; the exact overwrite was not found.

The strongest remaining source locations are `R_ClearScene` and `R_GenerateSortedDrawSurfs` in `src/gfx_d3d/r_scene.cpp`, the two-view screen loop in `src/client_mp/cl_scrn_mp.cpp`, and `RB_Draw3D` in `src/gfx_d3d/rb_backend.cpp`. No scene/world duplication or permanent render-before-build-second workaround was added.

## Gameplay and lifecycle validation

### Dual view and client state — Build 130

Fresh Build 130 Bog B startup followed by the correctly ordered opt-in settings initialized the Bot Warfare server client in slot 1 and parsed its gamestate/snapshots into observer client 1. Logs show `clientNum=1`, advancing `serverMessage`/snapshot values, and `cgameInitialized=1`. Both frontend calls used the same shared campaign world and separate camera positions: P1 around `[6008.0, 1311.9, 75.2]`, P2 around `[6007.9, 1239.9, 72.3]`. Both had non-empty world-surface lists. The camera origins are independent; this sample's forward vectors and FOV were equal, so independent aim was not demonstrated.

Both weapon viewmodels appeared in the captured dual frame. The upper viewport, however, visibly failed world rendering. No P1 input, per-player ammo consumption, independent HUD-state change, or combat test was run after that failure. Build 130 ran dual mode long enough to collect repeated snapshots and view submissions, then transitioned to a single view; it was not a five-minute dual stability test.

The attempted same-process re-enable after the successful disable transition did not recover the second view. Observer logs returned to invalid/stale packet state (`CA_CONNECTED`, `clientNum=-1`, zero snapshot, `cgameInitialized=0`). A fresh launch plus correctly ordered opt-in commands did initialize the second CGame, so live re-enable is the failing case.

### Single view, Bot Warfare, and campaign lifecycle — Build 130

Fresh Build 130 started on `bog_b` with `iw3_campaign_splitScreen` at `0`, one full-height P1 view, first-person weapon and HUD, and no split probes. The campaign startup log counted 192 actor-spawner begins and 192 completions/returns, plus four T4 co-op actor-spawn attempts and four spawns. The recent campaign NPC lifecycle changes therefore remained active on Bog B.

After requesting one Bot Warfare companion, slot 1 reached an in-world spawn at approximately `[6007.89, 1239.88, 12.27]`, health 100. With the observer probe temporarily enabled but splitscreen/CGame disabled, the campaign controller logged that it bound to P1, activated native route following, and registered slot 1 with the M4-grenadier loadout. The observer probe was then turned off and the single-view stability run continued. The run did not independently measure bot movement or combat after the probe reset, so continued autonomy in that final period remains partially verified.

Build 130 completed a five-minute normal single-view run with an active server/client, advancing frames, no recent engine/script errors, and graceful shutdown (exit code 0). The dual-to-single transition also succeeded in Build 128 and showed the P1 weapon view in one full-height viewport. No animation-index error appeared in either validation.

## Performance

All available samples used Bog B at 1280x720 in Release. FPS is estimated from host frame-counter advances. GPU, present, draw-call, and server-tick timing are unavailable.

| Build and mode | Sample | FPS | CPU, one logical processor | Working set | Notes |
|---|---:|---:|---:|---:|---|
| Build 102, single view | 5.076 s | 60.29 | 74.50% | ~864 MB | Earlier companion baseline. |
| Build 120, dual view | 10.188 s | 60.07 | 73.46% | ~870 MB | Historical only; **not a final-build result** and not a controlled comparison. |
| Build 130, single view | 10.008 s | 59.95 | 70.72% of one core; 5.89% of 12-processor machine capacity | 833,552,384 bytes | Collected after the five-minute normal-mode run with the Bot Warfare lifecycle active. No dual-view performance sample exists for the final build. |

## Source and evidence

### Relevant source paths

- `src/client_mp/cl_main_mp.cpp`: `CL_IsCampaignSplitScreenEnabled`, `CL_IsCampaignBotViewActive`, observer packet/reset lifecycle, and the non-archived default-off `iw3_campaign_splitScreen` dvar.
- `src/client_mp/cl_scrn_mp.cpp`: `SCR_UpdateFrame`, viewport composition, per-client CGame/HUD submissions.
- `src/gfx_d3d/r_scene.cpp`: `R_ClearScene`, `R_RenderScene`, `R_GenerateSortedDrawSurfs`, and per-view collection.
- `src/gfx_d3d/rb_backend.cpp`: `RB_Draw3D` loop for the collected views. Temporary reverse-order code has been removed.
- `src/cgame_mp/cg_predict_mp.cpp`: per-local-client PMove storage.
- `src/bgame/bg_animation_mp.cpp`: `BG_GetAnimationForIndex` resolution from the currently bound BGS.
- `src/aim_assist/aim_target_mp.cpp`, `src/aim_assist/aim_assist.cpp`: per-local-client targeting state.
- `src/qcommon/dobj_management.cpp`: client DObj handle ownership/map.
- `src/EffectsCore/fx_system.cpp`, `src/EffectsCore/fx_update.cpp`, `src/EffectsCore/fx_marks.h`: shared FX pool/marks ownership.
- `src/cgame/cg_colltree.cpp`, `src/cgame_mp/cg_view_mp.cpp`: collision-world bounds and local-client ownership.
- `src/game_mp/g_client_mp.cpp`, `src/server_mp/sv_snapshot_mp.cpp`, `src/qcommon/net_chan_mp.cpp`: campaign bot lifecycle and observer snapshot transport.

### Final deployed runtime

- Executable: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release\KisakCOD-Unified.exe`  
  SHA-256: `C1580DF2DB091FB6E18B5C993FEF7D444E961F59B30ABD2FE47F6CA52EC89F56`
- MP runtime: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release\KisakCOD-MpRuntime.dll`  
  SHA-256: `C668FB206B97945AF9171A812390862EF677612B7CE4627115EC44EDA9A03FBF`
- Matching PDB: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release\KisakCOD-MpRuntime.pdb`  
  SHA-256: `5F70B216D6A0CDF1C75938D2A7AE73A2752E12FCAA755FADA690E10642F1EFD0`
- Build 130 log: `C:\CODmashup\Temp\splitscreen-final-focused-build-20261128.log`
- Final normal-mode console log: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\1cf89c48-eff5-42ab-929d-019de89eeffa\home\mp\mods\iw3_bot_warfare_kisak\console_mp.log`
- Final session manifest/exit report: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\1cf89c48-eff5-42ab-929d-019de89eeffa\session_manifest.json` and `exit_report.json`.
- Build 130 dual opt-in log: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\844a83a5-b9f0-47e1-b99b-e75db1913ec7\home\mp\mods\iw3_bot_warfare_kisak\console_mp.log`.
- Final Build 130 dual-view frame, failed upper viewport: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\844a83a5-b9f0-47e1-b99b-e75db1913ec7\artifacts\capture_000182_frame_00003441.png`.
- Final Build 130 single-view transition: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\844a83a5-b9f0-47e1-b99b-e75db1913ec7\artifacts\capture_000183_frame_00006091.png`.
- Build 128 ownership-comparison log (temporary hash probe; code removed): `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\27fecd2d-561b-4378-8c42-4d4c83384454\home\mp\mods\iw3_bot_warfare_kisak\console_mp.log`.
- Final Build 130 single-view frame after stability run: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\1cf89c48-eff5-42ab-929d-019de89eeffa\artifacts\capture_000180_frame_00026658.png`.
- Prior Build 120 normal-order capture with the cleared/white upper viewport: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\64ce4c0e-8168-4c36-9f93-3403fc574cae\artifacts\capture_000149_frame_00003144.png`.
- Earlier pre-fix animation error screenshot: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\95e756e5-237a-4e3c-a229-3fd736cbe314\artifacts\capture_000167_frame_00027525.png`.

### Dumps and stacks

- Build 106 FX free-list hang: `C:\CODmashup\Temp\splitscreen-build106-live-hang.dmp`, `splitscreen-build106-live-hang.txt`, and `splitscreen-build106-live-hang-second.txt`.
- Build 107 FX free-list hang: `C:\CODmashup\Temp\splitscreen-build107-live-hang.dmp` and `splitscreen-build107-live-hang.txt`.
- Build 104 collision-world/dvar overwrite: `C:\CODmashup\Temp\splitscreen-vision-dvar-write-watch.dmp` and `.txt`.
- A later Build 127 diagnostic session crashed with `0xC0000005` in worker-thread `FX_ToggleVisBlockerFrame+0x40` from `FX_GenerateVerts` (`fx_update_util.cpp:438` / `fx_draw.cpp:1801`). Dump and stack: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\cfcbf835-a9cb-4383-87d8-142c680cf231\logs\crash-19756-20261129-002606-162.dmp` and `.stack.txt`. This crash was not reproduced in the final Build 130 single-view run; its relation to the first-view corruption remains unknown.

The repository HEAD remains `e947df84e21b823300a7f7ea1497c18a0517ba88`. The worktree had 225 changed paths when this report was written; pre-existing user changes were preserved and no broad cleanup was performed.

## Splitscreen activation and deactivation

Build 130 keeps splitscreen off by default. In the in-game console, after starting Bog B and requesting the existing Bot Warfare companion, the current experimental opt-in requires these settings:

```text
set iw3_campaign_splitScreenProbe 1
set iw3_campaign_splitScreenCGameProbe 1
set iw3_campaign_splitScreen 1
set iw3_campaign_bot_warfare_count 1
```

Start the observer before creating the test client so it receives the complete fragmented gamestate. Creating slot 1 first and enabling the observer afterwards missed those initial fragments in the first Build 130 attempt and left the stream unreadable.

To return to single view and tear down the observer context:

```text
set iw3_campaign_splitScreen 0
set iw3_campaign_splitScreenProbe 0
set iw3_campaign_splitScreenCGameProbe 0
```

The reverse-order diagnostic dvars and branches were removed in Build 130. The split/observer/CGame settings remain non-archived and default off. Fresh opt-in initialization worked; live re-enable after a teardown did not. Because the upper viewport still fails, these commands are investigation controls, not a supported playable feature.

## Unmet requirements and next step

- **The upper viewport still fails visual acceptance** with missing sky and malformed geometry. Do not call the renderer corrected because two cameras draw.
- The exact shared renderer state or allocation that produces the first-view corruption remains unresolved. The saved comparison narrowed the issue but did not show the captured first-view record or its measured backing prefixes changing.
- Correct fog/lighting and world geometry across both halves, independent HUD/ammo state, independently animated weapon models, P1 controls, P2 aim/movement/combat, mutual world-model visibility, and five-minute dual stability remain unverified.
- Live re-enable after disabling splitscreen produced stale observer packets. Use a fresh Bog B start for another opt-in renderer experiment.
- Build 130's five-minute stability result is for ordinary single view; it is not evidence of stable playable splitscreen.

The focused repair effort is concluded with the multi-view and single-view infrastructure preserved, diagnostic reversal branches removed, splitscreen default-off, and the first-view rendering defect explicitly unresolved.
