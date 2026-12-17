# Campaign split-screen Build 143: per-client animation synchronization

**Result:** Build 143 fixes a second identified client-state coupling after the frozen secondary clock repair. Actor and campaign script-model animation transfer guards now track each local CGame independently. The clock, bot-camera, and Abrams snapshot path remain verified. Full acceptance remains open for NPC combat parity, complete animation/door/corpse coherence, per-player ammo/HUD independence, upper-view twitch, and the prior DPVS worker crash.

## Cause and change

`CG_T4ActorDObj`, `CG_T4ActorSyncAnimTree`, and `CG_CampaignScriptModelDObj` used one static server-snapshot timestamp/validity flag per entity number. Each local client has its own client DObj and animation tree, but the first view to copy a server snapshot could mark the entity synchronized before the other view's DObj received that same update. This was especially relevant to the lower Bot Warfare camera observing the shared campaign world.

The timestamps and validity flags are now indexed by local client and entity. `CG_Init` resets only the initializing client's row. The server DObj remains the authoritative source; each view receives its own client-tree transfer. Low-rate optional traces show the entity number, snapshot time, server DObj, and client DObj for actor and script-model updates.

## Build 143 validation

Bog B was started through the unified MP-only Release. The primary client reached `CA_ACTIVE` before observer and Bot Warfare initialization. During a 12-second movement segment:

- Client 1 consumed advancing observer snapshots and rendered the bot at `[4733.56, 1386.25, -16.98]`; Player 1 independently rendered at `[4138.31, 1374.70, -18.86]`.
- Actor entity 72 transferred from the same server DObj into distinct client DObjs for clients 0 and 1. Samples were within roughly 100 ms of each other (for example, snapshot times 103,250 and 103,150).
- Script-model entity 80 also transferred from one server DObj into distinct client DObjs for both views.
- Abrams entity 1827 continued to appear in both recipient snapshots; client 1 decoded and submitted the same quantized `[4444, 691, 1]` world pose.
- No unknown animation-tree errors, illegible observer messages, invalid-frame delta errors, engine/script errors, or native crash appeared during the checked run.
- A Build 143 single-view regression returned to one full-height view and ran five seconds without engine/script errors. The validation session shut down cleanly.

These traces verify that both client DObjs receive authoritative animation transfers. They do not measure rendered joint transforms over time or prove all NPCs, corpses, movers, and doors remain visually coherent through combat. The DPVS access violation and intermittent upper-view twitch are still unresolved; no DPVS crash occurred in this run.

## Final build and session

- Build: **143**, `Release|Win32`, unified MP-only.
- Executable SHA-256: `C1580DF2DB091FB6E18B5C993FEF7D444E961F59B30ABD2FE47F6CA52EC89F56`.
- Runtime DLL SHA-256: `CF2F5A926D3E3045D3BEFA5DF1924C207EF333C2B0041B1B3ED5468E4193A509`.
- Authoritative output: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release`.
- Fresh foreground Bog B splitscreen session remains open with one autonomous Bot Warfare companion. Temporary diagnostics and initialization probes are off after successful CGame initialization.
- Current split-screen capture: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\3f351ec2-4fd6-43d3-b3af-af7bfc90d8c3\artifacts\capture_000259_frame_00026124.png`.
- Diagnostic log: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\abc872aa-b5b9-4bbd-ab8d-c11c9abe6f6e\home\mp\mods\iw3_bot_warfare_kisak\console_mp.log`.

The Build 142 secondary-clock report remains at `docs/reports/campaign_splitscreen_build142_secondary_clock_repair_2026-11-28.md`.
