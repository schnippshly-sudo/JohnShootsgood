# JohnShootsgood campaign companion — final playtest and technical handoff

Date: 2026-11-28  
Elapsed goal span: approximately **6 hours 24 minutes wall-clock** from the recorded goal start (06:51 UTC) to handoff (about 13:15 UTC). This is elapsed time, not measured active coding time.

## Handoff state

The requested personal playtest is running in the foreground. It is the unified MP-only Release on `bog_b`, with one autonomous Bot Warfare companion, the campaign observer and CGame probes off, and the human’s campaign third-person view enabled. The human and companion are both visible in the captured scene. The game has normal keyboard and mouse control; no movement or firing sequence was automated.

Current process/session: PID `11960`, session `872234c8-76e7-4dd1-a01e-88f29509ddcd`.  
Capture: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\872234c8-76e7-4dd1-a01e-88f29509ddcd\artifacts\capture_000040_frame_00012365.png`  
Console log: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\872234c8-76e7-4dd1-a01e-88f29509ddcd\home\mp\mods\iw3_bot_warfare_kisak\console_mp.log`

Game Control confirmed the process is online, D3D9 is active, `mapName` is `bog_b`, and the foreground window belongs to the game. The final launch log confirms human client 0 received the converted Zach model and exactly one test client (slot 1, `bot0`) registered with Bot Warfare. The latest diagnostic read reports no engine error; the known campaign pain-script errors can still occur.

The latest Release files are:

- Executable: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release\KisakCOD-Unified.exe` — SHA-256 `A29474EE09D462943D85803F177CC5A3754585E9AFC0692C716331B17074A84D`.
- Runtime: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release\KisakCOD-MpRuntime.dll` — SHA-256 `3F0E05E8191DD9534794944182C206FD3BB8D037F05A987C3276E4C7AE7E5101`.
- Exact handoff checkpoint: `C:\CODmashup\Backups\JohnShootsgood\foreground_handoff_20261128\`, including both files and the changed campaign GSC files.

The original development goal is **not complete**. Split-screen is not rendered. The current build includes experimental observer/CGame code, but both opt-in dvars are false in the handoff session. The foreground build’s ordinary P1-plus-bot path was observed working before the user-facing handoff.

## Companion combat

The companion is a real server test client using slot 1 in the final session. Bot Warfare supplies its skill-4 behavior, aiming and weapon actions; the campaign adapter supplies campaign hostility/actor selection, obstruction checks, movement/pathfinding and the M4-grenadier loadout.

Two causes of unreliable combat were corrected:

1. Campaign target selection used a fixed 1,800-unit limit even though the skill-4 profile’s `dist_max` is 5,000. `campaignenemy(dist_max)` now receives the upstream profile range and retains its hostility, alive/ignore, line-of-sight, readiness, reaction, aim and obstruction gates. Runtime scans found hostile campaign actors beyond 1,800 units eligible for selection.
2. The follow-idle controller called `botstop()` every 50 ms. That cleared the whole `BotUsercmdState`, including ADS and fire. The idle follow path now calls `botmovement(0, 0)`, stopping only movement axes.

The actor-target path also used Bot Warfare’s player-only `target getvelocity()` for campaign NPCs. That emitted `entity … is not a player` errors during actor engagement. Campaign actors now use the ordinary non-player `bot_lookat(aimpos, aimspeed)` path without velocity prediction. A clean `bog_b` run after this change recorded zero such errors. This deliberately omits prediction for actors; it does not grant perfect accuracy.

Authoritative firing/damage evidence predates these finalization changes and remains in session `a2ae7674-6e43-4483-ba22-86503b003457`. The bot’s ADS reached normal usercmd/PMove processing, its M4 clip fell from 30, and server `G_Damage` logged client 1 with weapon 16 (`m4_grenadier`) damaging hostile actor 1034/team 1 for 76 and 164, followed by a lethal 159 (`healthBefore=1`, `healthAfter=-158`). This verifies bot-attributed lethal damage through the normal weapon path. It does not independently verify killfeed presentation or post-combat follow behavior.

Friendly/obstruction behavior is enforced by the campaign selector and line-of-fire trace. Runtime diagnostics withheld fire when a world surface or script model 1102 blocked the trace. A dedicated acceptance test for friendlies deliberately crossing the shot line, friendly-fire outcomes, and explicit “never acquire ally” cases is not documented. The final playtest session did not run scripted combat inputs.

Relevant implementation and evidence:

- `C:\CODmashup\Sources\JohnShootsgood\scripts\iw3_campaign_bot_warfare.gsc` — campaign adapter, target range, follow controller, count management, character assignment and diagnostics.
- `C:\CODmashup\Sources\JohnShootsgood\scripts\iw3_bot_warfare\maps\mp\bots\_bot_internal.gsc` — actor-safe Bot Warfare aim path.
- `C:\CODmashup\Sources\JohnShootsgood\src\game_mp\g_combat_mp.cpp` — opt-in bot-attributed actor damage logging.
- Combat log: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\a2ae7674-6e43-4483-ba22-86503b003457\home\mp\mods\iw3_bot_warfare_kisak\console_mp.log`.

Bot count changes now reconcile downward: a `1 → 0 → 1` test kicked only an adapter-owned bot, notified its script threads first, then spawned one replacement without removed-entity errors. A separate map-reload case remains: script reinitialization reset the adapter list while a prior test client persisted, causing an extra bot. The final playtest starts fresh and has exactly one companion.

## Animation and character

Retail CoD4 fastfile exports made through OAT at `C:\CODmashup\Research\WeaponAnimType\source_data\` showed SP `m4_grenadier.playerAnimType=none`, while MP `m4_mp.playerAnimType=autorifle`. The shared MP animation system therefore received no usable rifle classification for the campaign weapon. The campaign-only mapping in `src\bgame\bg_animation_mp.cpp` converts SP weapon classes to the MP animation taxonomy in both server playerstate and client entity conditions, while preserving authored non-`none` values.

Runtime logging for companion client 1 showed `animType=4/autorifle`; sampled locomotion clips included `pb_combatrun_forward_loop`, `pb_combatrun_back_loop`, and `pb_combatrun_right_loop`. ADS selected `pb_stand_ads` and `pt_stand_shoot_ads`. These samples establish that the M4 was no longer classified as a handgun/grenade for those states. Reload, crouch/prone, all weapon families, and parity across every human/remote state were not exhaustively checked.

The human player now receives `setmodel("body_complete_sp_usmc_zach_as_mp_hitbox")` only when the campaign `level.player` entity is client slot 0; otherwise the adapter searches live, non-bot entries in `level.players`. The companion uses the same model string. The final log says `IW3 campaign human client 0 assigned…`; the fresh bot registers the same converted model. The final capture shows both bodies in the world. This confirms both script paths and visual presence; exact DObj model-name equality was not separately queried at runtime.

The converter-produced Zach body remains a distinct SP/MP rig. [The compatibility investigation](C:\CODmashup\Sources\JohnShootsgood\docs\reports\iw3_sp_mp_character_model_compatibility_2026-11-27\IW3_SP_MP_Character_Model_Compatibility_Investigation.md) records missing MP controller bones, skeleton/name mapping constraints, attachments, and classification/collision metadata concerns. The final playtest does not prove full pose, hand/tag, ragdoll, collision or reload/fire parity. The converted Zach was preserved; it was not replaced with a native MP Marine.

## Third person

The MP DLL already contained `CG_OffsetThirdPersonView` and `CG_CalcViewValues`; `cg_thirdPerson` is cheat-protected in ordinary MP. The campaign-only archived dvar `iw3_campaign_thirdPerson` routes through that existing camera while preserving normal MP cheat protection. `1` enables the campaign third-person camera and `0` restores first person. The final foreground session was launched with `iw3_campaign_thirdPerson=1`; the capture shows the human player’s world body, with the companion separately labeled `bot0`. A prior session verified returning to first person and restoring the M4 viewmodel.

Third-person accuracy, crosshair alignment, shooting posture, camera collision in every map area, and model persistence through death/respawn are not claimed. The current handoff is a visible, switchable gameplay perspective.

## Split-screen research and implementation

### Existing infrastructure and references

The original PC client route is built around one active local player. Before the observer changes, `STATIC_MAX_LOCAL_CLIENTS` and `MAX_LOCAL_CLIENTS` were 1, client/CGame arrays were single-context, `CL_GetLocalClientActiveCount()` returned 1, `common.cpp` dispatched one `CL_Frame`, and `SCR_UpdateFrame` submitted `CL_CGameRendering(0)` once per `R_BeginFrame`/`R_EndFrame`. `SetupGfxConfig` was initially one view. The renderer already has `GFX_MAX_CLIENT_VIEWS=4`, double-buffered `g_viewInfo[2][4]`, and derives viewport/scissor rectangles from refdef `x/y/width/height`; this is capacity, not complete local-client support. `splitscreen` was only a declared, unused dvar pointer.

References inspected and findings recorded in the progress report:

- [MW2 Enhanced native split-screen study](https://github.com/stxlvn/mw2_enhanced/blob/main/docs/native-splitscreen-360.md) and [implementation](https://github.com/stxlvn/mw2_enhanced/blob/main/src/native.c): console local-client ownership covers CGame, listener, effects, FOV and viewport. Its PC route is incomplete; alternating views by frame caused jitter/shared-state problems, so the intended approach is both views within one render frame. IW4 binary offsets are not portable to this IW3 source.
- [CoD4 Recomp](https://github.com/yassinsolim/cod4-recomp): reports a two-controller Windows TDM test but does not publish generated game source to port.
- [BO1 Recomp](https://github.com/LucioXerus/bo1-recomp): reports local Zombies/MP split-screen, but the checked BO1 Zombies Decompiled and KisakBlack PC client files still have active-client count 1 and a local-index assertion below 1.
- [BO3 local split-screen project](https://github.com/LocalPlayer123/BO3-4-Player-Local-Splitscreen-on-PC): emphasizes auditing arrays and callsites before widening them.
- [Spearmint client structures](https://github.com/clover-moe/spearmint/blob/master/code/client/client.h): one connection can carry multiple playerstates and per-player command/view state, but CoD4’s current snapshot has one playerstate. This is architectural reference only; no GPL code was ported.
- WaW Mod Tools scripts use `isSplitScreen()` and `level.splitscreen` for script-level HUD/dialogue/gametype behavior; these branches do not establish engine-level PC split-screen.

### Selected architecture and verified milestone

The selected path is an observer local connection consuming the actual Bot Warfare server-client downlink. When `iw3_campaign_splitScreenProbe=1`, `NA_BOT` packets are routed to reserved queue `NS_PACKET`, with per-bot source-port separation. `CL_CampaignObserverProcessPacket` sets up a client receive Netchan and calls `CL_PacketEvent(1, …)`. The second `clientConnection_t`, `clientActive_t`, and UI-active slot hold their own gamestate and snapshots. The parser skips CGame initialization unless the separate development-only `iw3_campaign_splitScreenCGameProbe` is enabled. It sends no usercmds; Bot Warfare’s server `BotUsercmdState` remains the sole Player 2 input owner.

Session `df2089c8-bd07-4a0e-a2d5-925b3812776d` parsed continuing snapshots with `serverClient=1`, `psClient=1`, weapon 16 and roughly 600 entities. The same log record independently reports P1 client 0 at `[6007.9, 1311.9, 15.2]` and P2 at `[6007.9, 1239.9, 12.3]`. Turning the observer dvar off reset the observer context; no engine errors were reported in that test. This proves independent network playerstate/snapshot storage on the same server stream. It is not a rendered second view.

The MP CGame core arrays now have two storage rows for `cg`, `cgs`, entities, weapons, entity origins, HUD menu context, vehicle effects, compass markers, overhead fades, center prints and local entities. `cg_activeLocalClientNum` redirects legacy shared CGame accesses that use `[0]` to the currently executing context; explicit local-client functions index their own backing row. `CG_Init` and `CG_DrawActiveFrame` select the active context. This serial alias is a risk: an asynchronous callback that reads these legacy globals after the active index changes could observe the other view. No two-view frame has tested this yet. The original 809 `[0]` references and 212 zero-client assertions were audited; the alias covers core array access, while remaining state ownership and local-client guards still need work.

### Failed second-CGame experiments

1. **Startup access violation after globally increasing static local-client capacity.** Test session `5b300238-ddf4-4fcb-8787-0b57299f3e06`, process 3432, exited with `0xC0000005` before `mp_crash` startup. Native stack: `MT_Free` (`src/script/scr_memorytree.cpp:348`) → `DObjUnarchive` (`src/xanim/dobj.cpp:549`) → `DB_LoadDObjs` (`src/database/db_load.cpp:7415`) → `DB_LoadXAssets` (`src/database/db_registry.cpp:2493`) → `SV_SpawnServer` (`src/server_mp/sv_init_mp.cpp:738`). The test had changed `STATIC_MAX_LOCAL_CLIENTS` globally from 1 to 2. The crash happened in DObj unarchive while loading the server map. A mismatch between the expanded local-client iteration and DObj archive/allocator state is a plausible explanation, but it was not proven. The global static limit was restored to 1; explicit two-slot observer and CGame stores remain.
2. **Second CGame initialization failed on an animation tree.** With `iw3_campaign_splitScreenCGameProbe=1`, observer gamestate parsing called `CL_InitCGame(1)` after P1 and the companion had started. Session `515ae297-d670-483e-9001-5d1e820149c9`, process 4536, logged `Could not load rawfile "animtrees/standsawgunner_aim.atr"` then `Com_Error: unknown anim tree 'standsawgunner_aim'` during `CG_Init`/`BG_LoadAnim`; the server then shut down. This was a controlled opt-in CGame initialization failure, not the separate DObj access violation. The current shared startup guard calls `CGScr_LoadAnimTrees()` only for the first CGame context, then the second context’s `BG_LoadAnim()` could not resolve that tree. This is a strong lead, not a confirmed root cause. The CGame probe remains registered but defaults off.

### Remaining implementation requirements

The second CGame is not yet initialized in the playable handoff. Shared startup/shutdown functions still need deliberate once-per-world versus per-view ownership. In particular, `CG_Init` calls ragdoll/physics, anim-tree, collision-map, FX and audio setup; `CG_Shutdown` must not tear down shared world state while another CGame is alive. The failed `standsawgunner_aim` path must be resolved before enabling slot 1.

After that, work remains on independent CGame server-command processing, local-view mapping, P1-only keyboard/mouse and bot-owned P2 controls, two `CG_DrawActiveFrame` calls inside one renderer frame, split viewports/aspect/projection, separate HUDs, first/third-person viewmodels and body visibility, per-camera culling/DPVS/shadows/FX, audio listener policy, once-only world simulation, and performance/stability measurement. `scrPlaceView` is now provisioned for two contexts and `gfxCfg.maxClientViews` is 2, but it is currently used for only the primary view. No two-view screenshot, separate HUD or per-camera culling test exists.

## Regression tests and current limitations

- Current foreground final handoff: `bog_b`, one companion, human third person, normal input; exact current capture and log are listed above.
- Current-build one-view startup: the foreground `bog_b` session proves map/CGame startup, human model, companion slot and visible third-person body. It reported no engine error; the known campaign pain script can still throw `maxHealth`/`damageTaken` errors.
- MP baseline: session `178fab14-093c-4461-9d71-defe3543e633`, same `3F0E…` runtime, reached native `mp_crash` Choose Team with no engine/script errors; capture `capture_000039_frame_00001386.png`.
- Observer parser: session `df2089c8-bd07-4a0e-a2d5-925b3812776d` verified separate P1/P2 snapshot state; observer was disabled afterward.
- Bot-count `1 → 0 → 1` test passed in `dcb16cf9-be9e-47ec-a638-610187bf5df0`; a map-reload duplication issue remains.
- No split-screen GPU/CPU performance sample, two-view render, friendly-crossing firing test, reload/prone animation matrix, or full campaign playthrough was done.

## Project locations and resume pointers

- Source: `C:\CODmashup\Sources\JohnShootsgood`.
- Latest authoritative Release: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release\`.
- Campaign compatibility scripts: `C:\CODmashup\Sources\JohnShootsgood\scripts\iw3_campaign_bot_warfare.gsc` and `C:\CODmashup\Sources\JohnShootsgood\scripts\iw3_bot_warfare\maps\mp\bots\_bot_internal.gsc`.
- Latest exact foreground checkpoint: `C:\CODmashup\Backups\JohnShootsgood\foreground_handoff_20261128\`.
- Earlier checkpoints: `pre_split_screen_transport_20261128`, `post_actor_aim_guard_20261128`, `post_bot_count_reconcile_20261128`, `post_bot_snapshot_observer_20261128`, and `post_cgame_context_alias_20261128` under `C:\CODmashup\Backups\JohnShootsgood\`.
- OAT weapon animation exports: `C:\CODmashup\Research\WeaponAnimType\source_data\`.
- Progress record: `C:\CODmashup\Sources\JohnShootsgood\docs\reports\campaign_companion_thirdperson_splitscreen_progress_2026-11-28.md`.
- Character investigation: `C:\CODmashup\Sources\JohnShootsgood\docs\reports\iw3_sp_mp_character_model_compatibility_2026-11-27\IW3_SP_MP_Character_Model_Compatibility_Investigation.md`.
- DObj startup AV report: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\5b300238-ddf4-4fcb-8787-0b57299f3e06\logs\crash-3432-20261128-125333-789.json`, stack text and minidump are adjacent in that directory.
- Second-CGame animation-tree error log: `C:\CODmashup\Build\JohnShootsgood\mcp-sessions\515ae297-d670-483e-9001-5d1e820149c9\home\mp\mods\iw3_bot_warfare_kisak\console_mp.log`.

## Manual playtest commands

The foreground session is already running with one companion and third person enabled. From the game console:

```text
set iw3_campaign_thirdPerson 0
set iw3_campaign_thirdPerson 1
set iw3_campaign_bot_warfare_count 1
set iw3_campaign_bot_warfare_autonomy 1
```

The first command restores first person; the second enables the native campaign third-person camera. Keep both `iw3_campaign_splitScreenProbe` and `iw3_campaign_splitScreenCGameProbe` at `0` for this stable playtest. The latter can trigger the documented second-CGame animation-tree error.

This report distinguishes implemented and runtime-verified work from incomplete split-screen functionality. The original goal was cleared at the user’s request for a final handoff; no goal-completion claim is made.
