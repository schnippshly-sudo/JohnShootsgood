# Campaign split-screen Build 142: secondary frame lifecycle repair

Follow-up: [Build 143 per-client world animation sync](campaign_splitscreen_build143_per_client_animation_sync_2026-11-28.md).

**Result:** the frozen secondary CGame clock is corrected. Bog B now renders the autonomous Bot Warfare client from its advancing player state in the lower first-person view. Full local campaign co-op acceptance remains open: intermittent upper-view twitching, broader NPC/world-animation coherence, and independent per-player HUD/ammo behavior still need validation.

## Cause and repair

The multiplayer `Com_Frame` loop called `CL_Frame(0)` only. Observer client 1 could decode and store snapshots, but never ran its ordinary client frame. Consequently its `CL_SetCGameTime(1)` did not advance its own `serverTime`; `CG_DrawActiveFrame(1, ...)` repeatedly received the old time, so `CG_ProcessSnapshots` did not transition to later snapshots and prediction/camera construction stayed at spawn.

`Com_Frame` now runs `CL_Frame(1)` while the campaign split-screen is enabled and client 1's UI context is running. Client 1 uses its own connection time delta, snapshot queue, CGame snapshot transitions, player state, prediction, and camera. Client 0's clock and player state remain independent. This is not a copied or forced `cg.time` value.

The Abrams client diagnostics had looked up vehicle models through `index.xmodel`. IW3 vehicle snapshots use `un2.hintString` as their `gameModels`/configstring index. The client filters now use that field, so the trace identifies the real runtime `abrams` / `vehicle_m1a1_abrams` entity. The trace is throttled to one sample per second per recipient/client; diagnostics remain off by default.

## Bog B evidence

Build 142 was run from the authoritative unified MP-only Release at 1280x720. The observer was enabled after the primary client reached `CA_ACTIVE`, then the existing Bot Warfare client was requested. Build 141 and 142 focused input samples, plus the final Build 142 movement sample, showed:

- Observer snapshots advanced from message 2 / server time 50,700 to message 453 / server time 73,950. The secondary CGame trace advanced from processed snapshot 2 to 453, with `cg.time` moving from 50,700 to 73,967.
- The lower camera origin matched client 1's consumed/predicted player origin. During movement it reached `[4749.54, 1386.60, -21.85]`; Player 1 independently reached `[4138.32, 1374.29, -18.84]`.
- The live Bot Warfare player moved toward Player 1 while retaining its own camera. A brief Player 1 turn produced yaw `-51.81°` while the bot camera remained near `-180°`.
- The server identified the Abrams by runtime targetname/model, included it in both recipients' snapshots, and reported `[4444.035, 690.861, 1.133]`. Client 1 decoded and transitioned entity 1827 and submitted `[4444.000, 691.000, 1.000]`, the expected snapshot quantization of the same pose.
- A Player 1 in-window trigger press produced a visible upper-view firing/effect response while the lower camera kept its separate direction. The Build 141 turn sample showed Player 1 yaw `-51.81°` while client 1 remained at `-180°`. Exact per-player ammo-counter deltas were not established.
- Both viewports showed first-person weapons and HUDs. Captures showed no static-model allocation warnings or engine/script errors in this run. These spaced captures do not establish that intermittent twitching or NPC disappearance is gone.
- Eight upper-view captures across about seven seconds showed no obvious gross geometry pop; the sample spacing and changing effects cannot clear a brief twitch.

The server remains the single campaign simulation. No shared `cg_entities` table rewrite was made: the two local CGame snapshot stores now consume the same server world updates independently. The MW2 Enhanced reference uses a shared entity table because its player context swaps could leave per-context copies stale; it also deduplicates animation stepping and skips the second vehicle update when that update owns shared sounds/vehicle state. Those exact fixes should only be ported if IW3 traces show corresponding duplicated or stale state. The current Abrams trace is coherent, but NPC animations, doors, corpses, and scripted movers were not exhaustively checked.

## Renderer and crash status

The established two-renderer-frame composition, synchronization before shared scene reuse, final single presentation, 4,096-entry static-model lighting cache, and per-client weapon viewmodels remain in place. The limited Build 142 captures showed complete sky/world geometry; the earlier upper-view twitch was not decisively reproduced or cleared.

The prior DPVS access violation remains unresolved. The saved Build 133 stack is `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\c3ae4992-5bf6-4b8c-b91f-49b6f735ded4\logs\crash-32416-20261129-025530-496.stack.txt`: worker thread `R_AddCellSceneEntSurfacesInFrustumCmd` at `r_dpvs_sceneent.cpp:193` faulted in `R_DpvsPlaneMaxSignedDistToBox` at `r_dpvs.cpp:3665`. Build 142 did not reproduce it, which is not proof of a fix. The MP event-name array still uses `EV_MAX_EVENTS` (`0x90`) and includes the valid custom event names through 138; no snapshot-event or animation-tree error appeared in the final run.

## Build and handoff

- Final build: **142**, `Release|Win32`, unified MP-only; executable and DLL remain in `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release`.
- Executable SHA-256: `C1580DF2DB091FB6E18B5C993FEF7D444E961F59B30ABD2FE47F6CA52EC89F56`.
- Runtime DLL SHA-256: `46596ADA3ED61BBB1DB6EF74D444195C1A81F5271B6B326337BBACCC440A332F`.
- Relevant source changes in this continuation:
  - `src/qcommon/common.cpp`: run the secondary local client frame only for the active campaign split-screen context.
  - `src/client_mp/cl_parse_mp.cpp`, `src/cgame_mp/cg_snapshot_mp.cpp`, `src/cgame_mp/cg_ents_mp.cpp`: resolve vehicle models through `un2.hintString`, trace the secondary snapshot transition/submission, and remove the stale entity-number DObj probe.
  - `src/server_mp/sv_snapshot_mp.cpp`: identify the active Abrams by its live vehicle targetname/model and rate-limit recipient traces; include the missing vehicle-model helper declaration.
  - Existing worktree changes in `src/client_mp/cl_scrn_mp.cpp`, `src/gfx_d3d/*`, `src/cgame/cg_weapons.cpp`, and `src/bgame/bg_public.h` were preserved, including the separate renderer-frame composition, static-model lighting capacity, and MP event-name table.
- Final split-screen capture: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\ff96d688-73ed-4e7b-bf87-1fe0b478cdb6\artifacts\capture_000254_frame_00034578.png`.
- Short trace log: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\ff96d688-73ed-4e7b-bf87-1fe0b478cdb6\home\mp\mods\iw3_bot_warfare_kisak\console_mp.log`.
- Build 141 single-view regression returned to one full-height view, ran for five seconds, accepted movement, and reported no engine/script errors; that validation process shut down cleanly. Build 142's only subsequent code change was diagnostic throttling. A fresh Build 142 Bog B splitscreen session is left open in the foreground; temporary diagnostic/probe dvars were turned off after initialization.

For a fresh Bog B run, wait until the primary client is active, then enter these commands in order:

```text
set iw3_campaign_splitScreenProbe 1
set iw3_campaign_splitScreenCGameProbe 1
set iw3_campaign_splitScreen 1
set iw3_campaign_bot_warfare_count 1
```

To return to ordinary single-view play:

```text
set iw3_campaign_splitScreen 0
set iw3_campaign_splitScreenProbe 0
set iw3_campaign_splitScreenCGameProbe 0
```

Keep `iw3_campaign_splitScreenDiagnostics` at its default `0` for normal play. This report records a substantial repair and runtime milestone, not completion of the full acceptance criteria.
