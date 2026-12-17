# Campaign split-screen current handoff: Build 144

**Status: incomplete.** Build 144 fixes the frozen secondary presentation clock and per-client actor/script-model animation-transfer coupling, and verifies independent clip ammo after Player 1 shots. Upper-view twitch, DPVS worker crash, sustained NPC/world-animation parity, and combat parity are not cleared.

## Cause and fixes

The MP `Com_Frame` loop only ran `CL_Frame(0)`. Observer client 1 decoded newer snapshots but did not run its own `CL_SetCGameTime(1)`, so its `serverTime` and `cg.time` stayed at the first snapshot. `Com_Frame` now runs `CL_Frame(1)` while the campaign split-screen is enabled and its client UI context is running. Client 1 then advances its own connection clock, consumes snapshots, updates its player state, predicts, and builds its own camera. [Source: `common.cpp`](/C:/CODmashup/Sources/JohnShootsgood/src/qcommon/common.cpp:2384)

Actor and script-model animation sync guards were also keyed only by entity number, allowing Player 1's server-tree transfer to suppress the same snapshot's transfer to Player 2's separate client DObj. They are now keyed by local client and entity, and reset when that client CGame initializes. [Source: `cg_ents_mp.cpp`](/C:/CODmashup/Sources/JohnShootsgood/src/cgame_mp/cg_ents_mp.cpp:50) · [CGame reset](/C:/CODmashup/Sources/JohnShootsgood/src/cgame_mp/cg_main_mp.cpp:1812)

## Build 144 Bog B evidence

- A 10-second movement run advanced client 1's snapshots and camera. Earlier traces show its camera following its own replicated player state while Player 1 occupied a separate position.
- The live Abrams was resolved by targetname `abrams` and model `vehicle_m1a1_abrams`; server recipient snapshots and client 1's decoded, transitioned, and submitted pose matched within snapshot quantization. The vehicle model index is read from `un2.hintString`, which is the vehicle configstring field.
- Actor entity 72 and script-model entity 80 transferred from the same authoritative server DObj into distinct client DObjs for both local clients. Transfer logs show their updates at closely spaced server snapshot times. This verifies the data-transfer path, not every rendered joint pose.
- Before firing, the consumed snapshots showed P1 clip 30/reserve 390 and P2 clip 30/reserve 420. After one shot, P1 was clip 29/reserve 390 while P2 remained clip 30/reserve 420. A later snapshot after a second P1 shot showed P1 clip 28 and P2 still clip 30; both then reported reserve 420. P1's camera turned to yaw 163.39° while the lower camera remained at -180°.
- Both views remained first-person with separate HUDs. No engine/script errors or native exception appeared in the sampled Build 144 run. The final session is open on Bog B with diagnostics and initialization probes off.
- Bot Warfare's opt-in combat trace reported `no_hostile_target` throughout the short movement segment. It did not establish an autonomous bot shot or kill.

## Still unresolved

- The short captures did not decisively clear the intermittent upper-view twitch or disappearing geometry.
- The saved Build 133 DPVS crash remains unresolved: the worker stack enters `R_AddCellSceneEntSurfacesInFrustumCmd` at `r_dpvs_sceneent.cpp:193`, then faults in `R_DpvsPlaneMaxSignedDistToBox` at `r_dpvs.cpp:3665`. It did not reproduce in this Build 144 sample.
- NPC combat, broader actor/corpse/door/mover animation coherence, sustained gameplay stability, autonomous bot firing, and longer clean startup/shutdown validation remain open.

The MW2 Enhanced investigation found stale per-context `cg_entities` copies and added a shared live entity table, animation step deduplication, and a guarded second vehicle update. IW3 now independently consumes the same authoritative server snapshots and transfers server actor/script-model animation into each client's own DObj, so no shared-table rewrite was made without evidence that IW3 needs it. [MW2 investigation](https://github.com/stxlvn/mw2_enhanced/blob/main/docs/native-splitscreen-360.md) · [context-swap/entity ownership](https://raw.githubusercontent.com/stxlvn/mw2_enhanced/main/src/native.c#L4581-L4627) · [animation stepping](https://raw.githubusercontent.com/stxlvn/mw2_enhanced/main/src/native.c#L2544-L2573) · [vehicle update](https://raw.githubusercontent.com/stxlvn/mw2_enhanced/main/src/native.c#L9496-L9524)

## Build and test references

- Build **144**, `Release|Win32`, unified MP-only; output remains `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release`.
- Executable SHA-256: `C1580DF2DB091FB6E18B5C993FEF7D444E961F59B30ABD2FE47F6CA52EC89F56`.
- Runtime DLL SHA-256: `6571F85A3C39C08289F27950B40C05BB870477CAA0772F3B8FC581BA1F9E7C72`.
- Current split-screen capture: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\a8c3173e-dd09-4117-b57c-3355db1e868e\artifacts\capture_000269_frame_01867280.png`.
- Current trace log: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\a8c3173e-dd09-4117-b57c-3355db1e868e\home\mp\mods\iw3_bot_warfare_kisak\console_mp.log`.
- Prior DPVS stack: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\c3ae4992-5bf6-4b8c-b91f-49b6f735ded4\logs\crash-32416-20261129-025530-496.stack.txt`.

For a fresh run, wait for the primary client to become active, then set `iw3_campaign_splitScreenProbe 1`, `iw3_campaign_splitScreenCGameProbe 1`, `iw3_campaign_splitScreen 1`, and `iw3_campaign_bot_warfare_count 1`, in that order. Keep `iw3_campaign_splitScreenDiagnostics` at `0` for normal play. To return to single view, set the split-screen, transport-probe, and CGame-probe dvars to `0`.
