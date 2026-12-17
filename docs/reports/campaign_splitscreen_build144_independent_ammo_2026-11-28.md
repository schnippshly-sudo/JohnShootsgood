# Campaign split-screen Build 144: per-player ammo validation

**Result:** Build 144 adds low-rate clip/reserve values to the per-client snapshot trace and verifies a Player 1 firing action changes only Player 1's ammo state. The secondary frame clock and per-client actor/script-model animation-sync changes remain active. The complete goal remains open for upper-view twitch resolution, DPVS crash correction, and sustained NPC/combat parity.

## Evidence

The test used Bog B, the unified MP-only Release, one existing Bot Warfare client, and the normal in-window trigger. Before firing, snapshots reported:

- Client 0: M4 clip 30, reserve 390.
- Client 1: M4 clip 30, reserve 420.

After one Player 1 shot, snapshots reported client 0 at clip 29 / reserve 390 while client 1 remained at clip 30 / reserve 420. A second single shot moved only client 0 to clip 28; client 1 remained at clip 30. Player 1's camera turned to yaw `163.39°`; client 1 remained at `-180°`. The corresponding captures show separate first-person views and per-view HUDs.

On the same Build 144 run, client 1 continued to consume advancing snapshots and follow its own player state during the movement sample. Actor entity 72 and script-model entity 80 continued to transfer from the same authoritative server DObj into separate client DObjs for both local clients. No engine or script errors were reported. Diagnostics and initialization probes were disabled after testing; the final Bog B splitscreen session remains open in the foreground.

The optional Bot Warfare combat diagnostic reported `no_hostile_target` throughout the short movement sample. It did not demonstrate a bot shot or kill, so companion combat and NPC combat parity remain unverified.

## Build and remaining work

- Build: **144**, `Release|Win32`, unified MP-only.
- Executable SHA-256: `C1580DF2DB091FB6E18B5C993FEF7D444E961F59B30ABD2FE47F6CA52EC89F56`.
- Runtime DLL SHA-256: `6571F85A3C39C08289F27950B40C05BB870477CAA0772F3B8FC581BA1F9E7C72`.
- Final foreground capture: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\a8c3173e-dd09-4117-b57c-3355db1e868e\artifacts\capture_000269_frame_01867280.png`.
- Trace log: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\a8c3173e-dd09-4117-b57c-3355db1e868e\home\mp\mods\iw3_bot_warfare_kisak\console_mp.log`.

The upper-view twitch was not decisively cleared. The prior DPVS worker access violation was not fixed or reproduced. Long-run NPC animation, doors/corpses, combat parity, and all remaining acceptance criteria still require testing. Earlier reports: [Build 142 clock repair](campaign_splitscreen_build142_secondary_clock_repair_2026-11-28.md) and [Build 143 animation sync](campaign_splitscreen_build143_per_client_animation_sync_2026-11-28.md).
