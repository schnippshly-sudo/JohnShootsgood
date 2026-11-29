# Current implementation follow-up — autonomous War Pig companion

**Date:** 2026-11-27  
**Status:** Autonomy is enabled by default when a campaign Bot Warfare bot is requested. The integration builds and the runtime confirms player spawn, leader binding, live pathgraph route generation, and correct companion appearance. End-to-end movement through the mission and weapon damage attribution remain unverified.

## Changes in this follow-up

- Wired the campaign client lifecycle into the imported upstream IW3 Bot Warfare modules and enabled the autonomous companion controller behind `iw3_campaign_bot_warfare_autonomy` (default `1`). `iw3_campaign_bot_warfare_count` remains default `0`; the manager now waits briefly for asynchronous client connection before reconciling the count.
- The campaign controller follows `level.player` (the primary human) while preserving the human's identity. It replans over the live campaign path graph every 750 ms, uses a trailing destination nearby and the human destination for catch-up, stops inside a 150-unit radius, and uses upstream `botSetMoveTo()` / `doBotMovement_loop()` for ordinary player movement.
- Added `campaignpathfind` and `campaignenemy` player methods. Route queries use `Path_Begin` / `Path_FindPath` with `TEAM_ALLIES`, operate on private `path_t` state, and do not claim authored pathnodes or modify actor navigation state. Enemy selection uses actor/sentient team hostility and excludes invalid/dead/ignored actors. Script LOS traces ignore only the intended enemy, so allied blockers prevent firing.
- The campaign target is adapted into upstream `aim_loop` at an upper-body point with target-velocity prediction. The skill profile comes from the installed upstream IW3 Bot Warfare skill-4 configuration; initial and ongoing reaction timing (600 ms and 400 ms) are retained. The controller stops fire when no unobstructed hostile target is available.

## Current-build validation

- Authoritative Release build succeeded with MSBuild target `KisakCOD-Unified`. The rebuilt DLL SHA-256 is `CE1614F8769081D6D82D4AAFC146C79D3E6B77E9DAE0101CBDE5E518F53BFB7F`; the executable SHA-256 is `A95A98FA9014D89AC79ECCC682CB24658AA55B0FD7A191B5802B4302AC369654`.
- Fresh `bog_b` run with `set iw3_campaign_bot_warfare_count 1`: bot slot 1 connected and spawned as an Allies player with 100 health, the campaign USMC/M4-grenadier loadout, and the autonomous controller. The captured first-person scene shows the companion Marine standing nearby with rifle raised. The log confirms binding to the primary human.
- The startup route check on the live `bog_b` graph reported `nodes=2236`, nearest start and goal nodes found, `route=yes`, `points=2`, `authored_link_nodes=2236`, and `active_links=21896`. This verifies graph access and route generation at the spawn area; it does **not** verify traversal around mission obstacles or dynamic link changes during movement.
- A fresh `bog_b` run without a bot request initialized with requested count `0` and allocated no Bot Warfare test client.
- A fresh `mp_crash` run reached the normal CoD4 “Choose Team” menu (OpFor, Marines, Auto-Assign). Game Control reported no recent engine or script errors for that session.
- A bounded `nazi_zombie_prototype` startup reached an active client in the same unified MP runtime. Its log reported existing T4 script parse errors; no bot was requested in this check. Retail WaW assets were not modified.
- All Game Control launches used background automation. Foreground window, cursor and clip state remained unchanged. No retail CoD4 executable was launched through Steam.

## Remaining gameplay verification

Game Control provides console commands, logs and image captures for this setup, but no human movement input or authoritative per-player combat/damage telemetry. Therefore the following parts of the requested playable milestone are still unverified: following the human through corners/doorways and War Pig's scripted sections; stuck recovery and dynamic path-link changes; autonomous shots producing legitimate NPC damage/kills credited to the companion; target switching across multiple actors; bot death and respawn; and trigger/vehicle/dialogue interactions. The run produced recurring pre-existing campaign actor `animscripts/pain.gsc` exceptions for undefined `maxHealth`/`damageTaken`; they were not caused or repaired by the companion controller. Treat this as an enabled implementation with bounded runtime proof, not a fully validated mission playthrough.

## How to launch

Use the authoritative unified MP-only Release and load `bog_b`. In its campaign console, run:

```text
set iw3_campaign_bot_warfare_count 1
```

The dvar remains `0` by default for ordinary no-bot campaign sessions. Autonomy is enabled by default for any requested campaign Bot Warfare companion and can be paused with `set iw3_campaign_bot_warfare_autonomy 0`.

---
# Final continuation — upstream IW3 Bot Warfare campaign integration

**Result:** The requested reusable upstream IW3 Bot Warfare script foundation is integrated into the CoD4 campaign compatibility layer. Autonomous decisions remain off. Runtime proved upstream module loading, bot registration, and an upstream movement entry point controlling the campaign bot. The standing bot was captured from the human player’s first-person view.

## Integrated modules and adaptations

- Staged the upstream IW3 `_bot.gsc`, `_bot_script.gsc`, and `_bot_utility.gsc`, plus the existing Kisak IW3 `_bot_internal.gsc` compatibility adaptation, under `scripts/iw3_bot_warfare/maps/mp/bots/`. `_bot_chat.gsc` is included as a required source dependency. The waypoint module `_custom_map.gsc` is staged as the expected map hook.
- `_bot.gsc` now exposes campaign init/connect/disconnect lifecycle hooks and routes per-bot script setup into the upstream modules. `_bot_script.gsc` initializes and releases upstream per-client state without starting competitive controller threads.
- `_bot_internal.gsc` retains its upstream BotBuiltin callback interface and controlled movement functions. Campaign lifecycle supplies the existing engine callback bridge. The campaign test calls upstream `botSetMoveTo()` and `doBotMovement_loop()`, then stops movement and returns the bot to stand.
- Competitive initialization, team/class/respawn watchers, gametype-specific objective and score logic, chat behavior, and automatic aiming, target selection, grenades, and autonomous movement are excluded. These are coupled to competitive multiplayer assumptions or explicitly beyond this milestone. Waypoint navigation and autonomous following/combat are not enabled. Split-screen is excluded.
- The existing campaign spawn, primary human identity, bot player construction, USMC `body_complete_sp_usmc_zach` model, M4-grenadier loadout, and native input bridge were preserved.
- The new script strings required raising `STRINGLIST_SIZE` to 40000; its hash table was resized to match. The authoritative Release rebuilt successfully after that correction.

## Runtime evidence

- Game Control session `7540951d-250a-4d06-80ad-271169119474` loaded `bog_b` with `iw3_campaign_bot_warfare_count 1`. The log records source loading/compilation for `_bot.gsc`, `_bot_internal.gsc`, `_bot_script.gsc`, `_bot_utility.gsc`, and the campaign map hook, then reports upstream campaign initialization and bot slot 1 registration. The human remained client 0; the additional bot was a separate player with USMC/M4-grenadier configuration.
- With `iw3_campaign_bot_warfare_control_test 1`, the adapter called the upstream movement functions. The log records slot 1 moving about 63.5 units toward the controlled goal, then movement stop with zero velocity and `normal stance stand`.
- Current first-person capture showing the standing Marine in `bog_b`: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\7540951d-250a-4d06-80ad-271169119474\artifacts\capture_000028_frame_00003208.png`.
- `mp_crash` loaded to the retail CoD4 team-selection screen with OpFor, Marines, and Auto-Assign. The session also produced a separate shutdown exception in DirectSound/voice teardown; the map transition itself completed and reported no recent script or engine errors.
- Zombies reproduction on the same Release, map `nazi_zombie_prototype`, exited with `0xC0000005` after reaching active client rendering. The native stack is `Material_GetTechnique` → `R_AddXModelSurfaces` → shadow scene/render → `CG_DrawActive`; this points to scene-material rendering. `bots_manage_add 1` was accepted by Game Control but never consumed, and this run does not show bot registration. The console contains repeated T4 script parse errors and a missing `zombie_head_gib` alias. Since the crash was in render-material lookup and the campaign bot GSC path was not active for this map, available evidence does not connect it to the campaign bot changes; it cannot establish full independence from the shared executable. This bounded run reproduces the prior crash, without expanding into a Zombies renderer investigation.

## Authoritative build

- `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release\KisakCOD-Unified.exe`
- `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release\KisakCOD-MpRuntime.dll`
- SHA-256 executable: `134A02E0B853C91376BCD3EEF089CA0D6328E3C42FE357138FC8BF9F83B62617`
- SHA-256 runtime DLL: `41AB010B789090CBF5944C17D0A4030B8431D0BF368F41213847C4AC16F1EFB0`
- This rebuilt artifact identifies itself as Build 58 (Nov 27, 2026 18:21:50), despite earlier Build 72 notes. The paths above are the authoritative unified Release tested here.

## Temporary-file cleanup

The prior report’s three confirmed task-created paths remain: `C:\Users\Pregga\mp\autoexec_dev_mp.cfg` (51 bytes), `C:\Users\Pregga\mp\mods\t4sp_bot_warfare_kisak\scripts\sp\bots.gsc` (5338 bytes), and `C:\Users\Pregga\mp\mods\t4sp_bot_warfare_kisak\scripts\sp\bots_adapter_pt4.gsc` (635 bytes). Their recorded sizes and timestamps matched the prior report, but deletion attempts were blocked by automatic approval review. No files were removed by this continuation.

---
# CoD4 Campaign Bot Warfare: War Pig Runtime Report

**Date:** 2026-11-27  
**Scope:** Unified KisakCOD MP runtime, CoD4 campaign `bog_b`; one intentionally idle additional player.

## Earlier continuation status: Build 72 (historical; superseded by the final continuation at the top)

This continuation extends and supersedes the runtime claims below where noted. The campaign Bot Warfare control smoke test passed, the no-bot `bog_b` and `mp_crash` team-selection checks passed, and a T4SP Zombies test client now registered, spawned, received the Zombies loadout, and moved. The overall request remains **partially verified**: no post-fix third-person screenshot proves the CoD4 bot is standing, no T4 screenshot shows the spawned bot, and the T4 test process later exited with `0xC0000005` without a native dump.

### Changes and verification

- Build 72 succeeds in the authoritative unified Release tree. The optional `kisak_t4_bot_warfare` dvar now registers during early MP dvar initialization, before startup configs, and script loading looks it up rather than registering it late.
- `src/game_mp/g_client_mp.cpp` clears the native test client's initial unmanaged command and crouch/prone flags. The controlled campaign script test logged the bot starting at stand, changing to crouch, returning to stand, turning 45 degrees, moving forward and laterally, and firing two rounds. It ended with the bot's movement stopped and stance reported as stand. Log: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\home\mp\mods\iw3_bot_warfare_kisak\console_mp.log` (campaign smoke run `ecbef3e1-2c62-4aaa-adfe-b4cd830b2fd9`).
- Campaign smoke values: M4-grenadier clip started at 30 and ended at 28; health/max-health were 100/100. The prior third-person capture shows the correct USMC character and M4, but was captured before the stance correction and shows a crouch. No camera or third-person override was added to obtain a new view. Collision response, attachments, idle/movement animation clip, independent health state under damage, and friendliness toward all authored actors remain unverified.
- `bog_b` without bots reached active gameplay with no Bot Warfare client allocated. `mp_crash` reached the visible retail team-selection menu (OpFor, Marines, Auto-Assign). These were completed in fresh sessions and gracefully shut down.
- `nazi_zombie_prototype`: after enabling the dvar, restarting the map, and setting `bots_manage_add 1`, the console log recorded T4SP adapter/entry compilation and startup, `bot0` test-client connection and `ClientBegin`, in-world player spawn with 100 health, `zombie_colt` loadout (clip 8, stock 32), and two movement segments (delta 231.21 and 244.85 units). The bot's in-world spawn was logged at team 0, `pm_type 0`; it was no longer the neutral spectator state from the earlier failed initialization. No screenshot shows the bot itself, and no log independently confirms successful shots or zombie damage. The process later exited abnormally with `0xC0000005`; Game Control collected no native report or minidump. This makes the earlier empty test an initialization/configuration failure, while the post-fix run establishes bot spawn and movement but not a stable full Zombies session.
- The first cold launch still read `kisak_t4_bot_warfare` as 0. Applying it in the console and restarting the map loaded the staged scripts; the bot request was then issued separately. Thus the early dvar registration fix makes the switch available to startup configuration, but the test did not establish that the custom config was actually read on cold launch.
- The campaign Bot Warfare source adapts upstream IW3 `_bot_internal` per-bot skill/behavior state and reset lifecycle, and routes native `botaction`, `botmovement`, `botangles`, and `isbot`. It does not integrate the complete upstream `_bot.gsc`, `_bot_internal.gsc`, `_bot_script.gsc`, utility, or autonomous decision stack as reusable modules; autonomous campaign behavior remains intentionally inactive.

### Build 72 fingerprints and captures

- Release executable SHA-256: `CDB8FE3298E0326573B35F92F386A58C7F58BBA61CF3D8E448A658D07E4E72EC`.
- MP runtime DLL SHA-256: `9EC09B5EE75C0D1FFEACF34B6EBD4BB10EE26F9B34A44D2A2AB30BFA50A1DFC6`.
- Zombies map capture after restart (map state only; bot not visible): `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\efe54de0-e940-40f1-99a5-5149a460cf9d\artifacts\capture_000027_frame_00014138.png`.
- Earlier team-selection capture: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\315eec92-a3e7-45e2-b068-ddb8c5209a43\artifacts\capture_000023_frame_00003184.png`.
- Earlier crouched CoD4 bot capture (not proof of corrected standing stance): `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\bfcebdab-0120-4105-8345-54979d48dbff\artifacts\capture_000011_frame_00006618.png`.

### Cleanup note

The two task-created T4 test files and `autoexec_dev_mp.cfg` under the persistent build home, plus the accidental `C:\Users\Pregga\mp\autoexec_dev_mp.cfg` and two T4 GSC staging files, could not be removed: automatic approval review blocked both exact cleanup attempts. The accidental files are outside the workspace at the exact paths `C:\Users\Pregga\mp\autoexec_dev_mp.cfg`, `C:\Users\Pregga\mp\mods\t4sp_bot_warfare_kisak\scripts\sp\bots.gsc`, and `C:\Users\Pregga\mp\mods\t4sp_bot_warfare_kisak\scripts\sp\bots_adapter_pt4.gsc`. They should be removed manually if no longer wanted. No retail game files were changed.

## Result

A native IW3 campaign test client now enters `bog_b` through the campaign player-spawn path, is placed on the Allies team near the human, receives the War Pig loadout, is tracked by a campaign Bot Warfare registry, and renders as a visible USMC player with an M4. Runtime logs identify the human as slot 0 and the bot as slot 1. The second-player render and lifecycle worked in the current Release build without a crash.

This is a first player-lifecycle foundation, not a full port of the upstream multiplayer Bot Warfare modules. Autonomous behavior is deliberately deferred as requested. Some player-system checks listed below remain open; this report does not claim every completion criterion is verified.

## References inspected

- Upstream IW3 Bot Warfare: https://github.com/ineedbots/iw3_bot_warfare
- Upstream T4 Bot Warfare: https://github.com/ineedbots/t4_bot_warfare
- Upstream T4SP Bot Warfare: https://github.com/JezuzLizard/t4sp_bot_warfare
- Local IW3 reference: `C:\CODmashup\ThirdParty\References\iw3_bot_warfare`
- Local T4 reference: `C:\CODmashup\ThirdParty\References\t4_bot_warfare`
- Complete T4SP reference: `C:\CODmashup\ThirdParty\Integration\t4sp_bot_warfare`
- Prior Kisak-specific Zombies adaptation: `C:\CODmashup\ThirdParty\Integration\t4sp_bot_warfare_kisak`
- CoD4 retail campaign scripts/assets: `D:\SteamLibrary\steamapps\common\Call of Duty 4`

The campaign code follows the IW3 player/test-client model and the T4SP lesson to avoid competitive initialization in a co-op session. This implementation does not copy or compile the full IW3 `_bot.gsc`, `_bot_internal.gsc`, `_bot_script.gsc`, and utility stack; the current campaign module is a smaller IW3-specific lifecycle adapter with the existing native control calls. Future behavior work should integrate those shared modules incrementally behind the campaign compatibility layer.

## Implementation

- `src/script/scr_parser.cpp` loads the campaign adapter from the isolated `mods/iw3_campaign_coop/scripts/sp` home directory using an exact script-name route.
- `src/game_mp/g_scr_main_mp.cpp` registers campaign callbacks and `iw3_campaign_bot_warfare_count` (default `0`, bounded by the dvar to 64; the manager caps actual requests at 32).
- `src/game_mp/g_client_mp.cpp` initializes only native test-client slots as Allies, keeps the human as the campaign's primary player, spawns the bot 72 horizontal units from the human entity origin, and calls the adapter's connect/disconnect hooks. The entity origin is used rather than potentially stale playerstate data during map restart.
- The bot registry stores live players and persistent per-bot skill/behavior state, marks the player as Bot Warfare owned, and exposes `botaction`, `botmovement`, `botstop`, `botangles`, and `isbot` through the existing engine script commands. AI loops remain off.
- `src/unified/unified_host.cpp` and `scripts/unified/CMakeLists.txt` stage the adapter into the isolated campaign home on launch/build.

The native compass/player selection path skips test clients so it does not treat the bot as the local observer. This was added after an initial runtime crash in that path.

## Character and loadout

- **Model:** `body_complete_sp_usmc_zach`, an authored CoD4 USMC campaign body; the campaign map precaches it and the player model path builds the visible body. The runtime screenshot shows the Marine in third person.
- **Weapons/equipment:** `Beretta`, `m4_grenadier`, `fraggrenade`, and `flash_grenade`; the bot switches to `m4_grenadier`. The selection follows the War Pig player mission's M4-grenadier loadout and uses CoD4 definitions/assets.
- The M4 world model was reported by the player DObj diagnostics in the initial bot run. No WaW character or weapon assets were used.

## How to request a bot

In a CoD4 campaign map running in the unified MP runtime:

```text
set iw3_campaign_bot_warfare_count 1
```

The default is zero. The manager checks the requested count every half second and creates additional native test clients until the requested count is reached. Validate this milestone with one bot. A reduced count does not currently remove already connected clients; leave/restart the campaign to clear them.

## Runtime evidence

- Built the authoritative Release target at `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\KisakCODUnified.sln` with MSBuild target `KisakCOD-Unified`; build exited successfully. Only pre-existing macro redefinition and empty-statement warnings appeared.
- Runtime executable: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release\KisakCOD-Unified.exe`.
- Runtime DLL: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release\KisakCOD-MpRuntime.dll`.
- CoD4 and WaW roots were the retail locations documented in `AGENTS.md`. Game Control reported the expected MP runtime loaded. Sessions ran with background automation; focus, cursor, and clip state remained unchanged. No retail executable was launched through Steam.
- Bot run used a fresh `bog_b` session. The log records human player client 0 and test-client slot 1; the bot reached `ClientBegin`, spawned linked with `pm_type 0`, Allies team, health 100, and origin approximately `[6008, 1240, 12]`. The adapter registered it as an idle Bot Warfare player with the M4 campaign loadout. The third-person capture shows the additional Marine next to the human.
- Fresh no-bot `bog_b` session: campaign startup completed with requested count 0; human client 0 initialized with team Allies, `pm_type 0`, health 100, and origin `[6008, 1312, 56.7]`. No Bot Warfare test client was allocated. The normal campaign view rendered.
- `mp_crash`: the map loaded and the retail `team_marinesopfor` menu opened visibly with OpFor, Marines, and Auto-Assign.
- WaW regression: `nazi_zombie_prototype` loaded, the T4SP adapter and entry scripts compiled from the existing local adaptation, and a test client connected in slot 1. However, its logged state was team 0 / `pm_type 4` and the capture was a spectator-style view; this did not establish a visible active friendly bot or validate its Zombies loadout. The first attempt also exposed that the isolated test home needed the existing two T4SP GSC files staged; these were copied only into that disposable MCP session home before retrying. No retail WaW files were changed.
- Campaign disconnect/map teardown freed bot script client state in the earlier runtime pass without a crash. The final campaign run was also gracefully shut down with exit code 0.
- Game Control's diagnostics did not expose authoritative per-client health maximum, ammo totals, collision contacts, player animation state, or server simulation time.

### Captures

- Campaign bot, third-person view: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\bfcebdab-0120-4105-8345-54979d48dbff\artifacts\capture_000011_frame_00006618.png`
- `mp_crash` team menu: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\7f51ff32-1056-4ca9-ab81-4e9150c8b662\artifacts\capture_000013_frame_00005915.png`
- Fresh campaign without bot: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\eb4d3ae3-7e03-4882-a85c-7fcbab2f0b69\artifacts\capture_000017_frame_00004066.png`
- Zombies regression capture (spectator-style; not proof of a visible bot): `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\7f51ff32-1056-4ca9-ab81-4e9150c8b662\artifacts\capture_000015_frame_00015288.png`

## Unverified or incomplete

- Per-client DObj part/attachment inventory and explicit head/gear attachment state were not queried; the visible composed body screenshot is the available evidence.
- Runtime does not independently verify the bot's max-health value, ammunition totals, collision response, or exact idle animation clip. It was linked and visible; a screenshot alone cannot certify those subsystems.
- The native input interface was initialized and given neutral movement/stop calls. A nonzero controlled movement/action was not issued, so functional movement beyond initialization remains unverified.
- Existing campaign actors were visible and the retail map main reached its normal yield. The run also logged pre-existing `animscripts/pain.gsc` exceptions for undefined actor health fields; these are outside the bot adapter and were not repaired here.
- The T4 Zombies bot did not pass the active-player regression described above; keep the Zombies route and investigate its test-client transition separately.
- No autonomous bot behavior, navigation, team hostility handling, death/respawn, checkpoint restoration, or mission-exit policy is implemented. The current cleanup is disconnect/map teardown.
- The complete upstream IW3 bot decision modules are not yet integrated. This campaign adapter is persistent infrastructure for that follow-up, but should not be presented as the full upstream Bot Warfare implementation.

## Build fingerprints

SHA-256 (Release executable): `0AA59CDBD3B180ED4364910801005562E15886F54DFDA8A19F77676B80B534F0`  
SHA-256 (MP runtime DLL): `1AA05F6F36E751FAEA5954EE69C59652EE1065C0607CD1204D8F935470B68EF5`
