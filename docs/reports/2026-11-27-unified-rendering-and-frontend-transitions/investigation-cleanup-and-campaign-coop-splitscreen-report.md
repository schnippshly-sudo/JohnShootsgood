# Rendering Cleanup, Campaign Co-op Bots, and Split-Screen Feasibility

**Date:** 2026-11-27  
**Source:** `C:\CODmashup\Sources\JohnShootsgood` at `e947df84e21b823300a7f7ea1497c18a0517ba88`, with a pre-existing dirty worktree.  
**Runtime:** unified MP-only Release, `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release`.

## 1. Rendering investigation cleanup and handoff

The checkerboard investigation is suspended. The temporary code that could change or destabilize the normal renderer has been removed:

- Removed world-material suppression and BSP draw interception/batching experiments.
- Removed one-shot material and BSP submission writers, vertex-buffer readback probes, and sampler, shader bytecode, constant-register, and texture readback tracing.
- Removed renderer-only asset census functions, collision inventory logging, temporary material-sort logs, and the diagnostic console commands that bypassed normal cheat protection.
- Kept ordinary screenshot/Game Control capture, the actual D3D adapter report, the NVIDIA high-performance process exports, and production renderer behavior.

The frontend/database work was reviewed by function. The rules that keep retained frontend assets from outranking gameplay assets, that mark retained menu assets through override chains, and that clear their marks during asset release remain. The scoped zone-unload helper remains because the unified frontend switch calls it during normal lifecycle cleanup. These changes support frontend retention and switching and do not intercept world draws. The extra collision and asset census reports were removed. These frontend/database changes were not isolated into their own experiment during this task, so the report does not claim they independently fix the checkerboard.

The working tree still contains extensive pre-existing engine, actor, campaign, client, and Game Control changes. No repository reset or broad revert was performed. All temporary renderer symbols listed above are absent from the cleaned source.

### Reproduction and observations

The preserved evidence distinguishes a working fresh launch from a failing post-`airplane` transition:

1. Start a fresh unified MP runtime and load `bog_b`. Its world renders correctly.
2. In the investigation route that first loaded `airplane`, return through the frontend and load `bog_b` again in the same process. The world becomes a checkerboard. Captures are named `bog_b-fresh-*`, `bog_b-transition-*`, and `bog_b-after-airplane-*` in `evidence/`.
3. The exact console/UI command order for the prior `airplane` to frontend transition was not captured in the retained evidence, so this describes the reproduced state sequence but not a fully scripted minimal reproduction.

The retained captures show that changing fullbright, lightmap/color-map display, and the debug shader did not restore the transition-loaded world. Disabling world drawing removed the world as expected. The tests do not identify whether stale asset selection, zone lifetime, world/material pointers, sort state, or another transition state is responsible. The numerous D3D readback experiments were diagnostic only and yielded no validated cause; their invasive hooks are removed.

**Resume direction:** first reconstruct and record a deterministic same-process route, then compare a working fresh-launch trace against the failing transition using historical revisions around frontend asset precedence, zone lifetime, and world/material registration. Add read-only diagnostics at asset-selection and transition boundaries before considering renderer instrumentation. Existing screenshots and logs remain in this evidence directory and in their original Game Control session homes.

## 2. Release build and smoke run

The cleaned unified Release built successfully with the existing generated Visual Studio solution and Visual Studio 2022 MSBuild. The deployment is the requested `app\Release` directory; no new build tree was created. The initial shell had no `cmake` command on PATH; building its generated solution with the installed Visual Studio 2022 toolset completed successfully. The compiler emitted existing macro and actor-runtime warnings.

The MCP-owned run used the normal persistent home and did not activate or take focus from the desktop:

| Check | Result |
|---|---|
| Home | `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\home` reported by Game Control |
| D3D adapter | `NVIDIA GeForce RTX 2060`, vendor `0x10DE`, device ID `0x1F11`; read from the actual initialized D3D9 device |
| Fresh `bog_b` | World, weapon, and HUD rendered correctly; capture `evidence/smoke-fresh-bog_b.png` |
| Campaign exit / SP frontend | `kisak_frontend sp` shut down the campaign server and displayed the original SP menu; capture `evidence/smoke-campaign-return-sp-frontend.png` |
| MP frontend | Original MP menu rendered; capture `evidence/smoke-mp-frontend.png` |
| `mp_crash` | Active client reached the visible **CHOOSE TEAM** screen; capture `evidence/smoke-mp_crash-choose-team.png` |

The `mp_crash` screen and both frontend menus were inspected from Game Control backbuffer captures. The manual pause-menu Exit click path was not exercised because the smoke sequence used the in-game frontend-switch command. Fresh `bog_b` is a pass. The known post-`airplane` transition checkerboard remains unresolved and was not retried as a fix attempt. The campaign log still contains pre-existing `animscripts/pain.gsc` exceptions involving missing `maxHealth`/damage fields; they did not prevent the captured first-person scene from rendering.

Build artifacts:

- `KisakCOD-Unified.exe` SHA-256: `90DFD54785BE0E0E255704B11C287AD9CC9A5E1468B8AC371F72A083E5826418`
- `KisakCOD-MpRuntime.dll` SHA-256: `A87A2274F41FB917DE13C219726B5F5D7CE73D323D897BA147D5C97BFD463CE7`
- Smoke session `13f112c2-d6d6-4845-9286-5285e3a9a9aa` shut down gracefully after the test.

## 3. Existing Bot Warfare player-bot path

Two related but distinct implementations are present in the local references:

1. The general CoD4 Bot Warfare mod is under `ThirdParty/References/iw3_bot_warfare`. Its `_bot.gsc`, `_bot_internal.gsc`, and `_bot_script.gsc` create test clients and provide the larger movement, aiming, combat, follow, and waypoint-driven behavior. Its waypoint readme describes A* over Bot Warfare CSV waypoint graphs.
2. The prior `nazi_zombie_prototype` test used a small T4SP adaptation staged in the old `actor-release` test home under `mods/t4sp_bot_warfare_kisak/scripts/sp/`. `bots_adapter_pt4.gsc` binds bot controls to the Kisak script built-ins; `bots.gsc` adds test clients, gives the WaW Zombies loadout, chooses the nearest zombie, aims at it, and sends movement/fire/melee/reload actions. The prior `goal-validation-20261118` console log records compilation and startup on `nazi_zombie_prototype`.

This T4SP Zombies behavior creates a genuine server player bot. It does not reuse the full IW3 Bot Warfare navigation stack: the retained T4SP combat loop uses direct chase steering toward the nearest zombie. It does not demonstrate campaign movement, objective interaction, checkpoint support, or CoD4 AI engagement.

The engine plumbing to reuse is already in the MP runtime:

- GSC `addtestclient` calls `SV_AddTestClient` (`src/game_mp/g_scr_main_mp.cpp`, `GScr_AddTestClient`). The server allocates the first free `sv_maxclients` slot, creates a `NA_BOT` direct connection, marks `bIsTestClient`, delivers gamestate, enters the client into the world, and returns its entity (`src/server_mp/sv_client_mp.cpp`, `SV_AddTestClient`). This is a real player entity/client slot, distinct from authored campaign actors.
- Player script commands `botaction`, `botmovement`, and `isbot` write fake-client controls (`src/game_mp/g_client_script_cmd_mp.cpp`, `PlayerCmd_botaction`, `PlayerCmd_botmovement`). `setplayerangles` controls aim. The server builds a `usercmd` for each active test client and routes it through `SV_ClientThink` in `SV_BotUserMove` (`src/server_mp/sv_main_mp.cpp`). Weapon buttons, movement axes, and weapon selection therefore use the ordinary player movement/combat path.
- General Bot Warfare’s `add_bot()` in `ThirdParty/References/iw3_bot_warfare/maps/mp/bots/_bot.gsc` sets its bot markers and starts its routines. Its generic player behavior is separable from gametype-specific objectives and teams, but its native calls, script assumptions, and waypoint assets must be checked against Kisak’s T4 adapter and this campaign profile.

The current T4SP loader is explicitly gated by `DB_IsT4CoopSession()` in `GScr_LoadScripts` (`src/game_mp/g_scr_main_mp.cpp`). The CoD4 campaign branch loads the CoD4 map scripts and human animation scripts, but it does not load or start the T4SP bot adapter. Thus a second campaign bot has **not** already been shown to work by the existence of `addtestclient`; the script-side integration and campaign lifecycle still need adaptation. No bot was spawned in this smoke run.

### Campaign adaptations and hazards

- Route the player-bot script provider into the IW3 campaign session while retaining the T4 Zombies route and its separate WaW loadout/target policy.
- Establish team and hostility policy so the bot is friendly to the human and authored Marines, hostile to enemy soldiers, and valid to campaign actor threat selection. Give it a retail-compatible body, weapon loadout, spawn, damage, death, reconnect, and cleanup lifecycle.
- Campaign uses a singular `level.player` in many scripts and authored triggers. Retail references include `raw/animscripts/battlechatter.gsc`, `combat.gsc`, and `combat_utility.gsc`. A co-op session needs an explicit “lead player” policy plus a participant collection for triggers, combat targeting, scripted scenes, objective ownership, and campaign failure. Do not replace authored Marines or enemies with bot clients.
- The prior Zombies T4SP demo's direct-to-zombie movement is not campaign navigation. General Bot Warfare uses its own CSV waypoint graphs. CoD4 campaign `bog_b` loads an authored 2,236-node pathnode graph for the actor runtime, but player-bot pathing does not consume that graph today. A narrow first bot can use direct pursuit for a bounded test; robust following around campaign geometry needs a route planner adapted to the campaign pathnode graph or another explicitly validated path source.
- Bot Warfare’s standard maps use team/class, score, and gametype callback assumptions. The campaign branch intentionally bypasses those competitive callbacks; campaign objectives and mission scripts must be kept separate from that startup path.

## 4. Local split-screen architecture

Server multiplayer capacity and local-view capacity are separate. The server has many `svs.clients` slots, snapshots are per server participant, and a test bot can use one of those slots. The maintained client still defines `STATIC_MAX_LOCAL_CLIENTS` and `MAX_LOCAL_CLIENTS` as `1` in `src/cgame_mp/cg_local_mp.h` and `STATIC_MAX_LOCAL_CLIENTS` as `1` in `src/bgame/bg_local.h`. `clientConnections`, `clientUIActives`, and `clients` are allocated from those maxima. The input, `CL_Frame`, cgame view, viewport, and HUD APIs carry `localClientNum`, but the one-client arrays and loops mean they are scaffolding, not an active second local client.

For two locally rendered human/bot perspectives, each local client needs its own connection and server-slot mapping, command history, prediction state, snapshots, cgame globals, camera, viewmodel, HUD layout/clipping, and input ownership. The server simulation, map/clipmap, asset database and GPU resources can be shared. The renderer must submit the shared world from each view and then draw each client’s viewmodel/HUD in a half-height viewport; audio listener, post-processing, vision, and frontend/pause ownership also need an explicit policy. Expect duplicate per-view visibility/culling and scene submission. Pixel cost is not necessarily two full screens because each viewport is half-height, but CPU scene work and draw submissions will increase; measure it only after both views are correct.

References reviewed:

- Maintained CoD4 MP source and its upstream mirror: `client_mp/cl_main_mp.cpp`, `cl_input.cpp`, `cgame_mp/cg_view_mp.cpp`, `client/screen_placement.cpp`, and `client_mp/client_mp.h`; both retain one local client.
- CoD4 SP and MP remain separate runtime/game paths. The SP code is a useful mission/player-semantics reference, not a multi-client renderer implementation.
- The local WaW Mod Tools checkout supplies scripts and raw behavior, not WaW engine source for PC split-screen architecture.
- `ThirdParty/References/KisakBlack/src/cgame_mp/cg_local_mp.h` also has `MAX_LOCAL_CLIENTS 1`; its split-screen-aware functions are not proof of a second active local view in this checkout.
- `ThirdParty/References/bo1-zombies-decompiled/src/client/splitscreen.cpp` returns active count `1`, bounds client indices to zero, and maps local active index to zero. It is a stub, not a reusable two-view implementation.

No examined local reference provides a drop-in two-local-client IW3 implementation. The present engine has useful per-view function signatures and a multi-player server, but it has no active local-client manager or second renderer/view loop.

## 5. Smallest path, effort, and first task

| Stage | Work and exit test | Complexity / risk |
|---|---|---|
| A. One campaign test client | Route the existing T4SP bot bridge into IW3 campaign, create one `NA_BOT` player in a free server slot, verify player state/team/spawn and that normal `ClientThink`, weapon, and damage paths run. Start with a controlled spawn and one bot behavior loop. | Medium; campaign `level.player`, team/actor hostility, spawn lifecycle can make the bot unsafe or invisible. |
| B. Follow and fight on `bog_b` | Reuse the proven bot user-command path; adapt pathing to the authored campaign graph, target authored enemies, and test ordinary death/respawn and friendly fire policy. | High; navigating large authored geometry and interaction/trigger coverage. |
| C. Two local contexts on `mp_crash` | Raise local-client capacity only after mapping all arrays, frame loops, allocation, loopback connection IDs, independent input controllers, cgame state, and per-view draw calls. Validate two human clients first with movement, firing, mutual visibility, HUD and sound. | Very high; broad client, networking, and renderer ownership changes. |
| D. Bot-controlled lower view | Connect the bot to a real server participant and render its own player state through client 2’s full cgame context; use an equal horizontal split and separate HUD/viewmodel. | High; depends on Stage C. A direct extra-camera pass can be a temporary visual probe, but it would not provide independent prediction, HUD, or local client state. |
| E. Campaign two-player rules / two humans | Migrate mission player assumptions, objectives, scripted scenes, failure/checkpoint rules and join/disconnect behavior to a player collection; then test two human clients in campaign. | Very high, multi-week to multi-month content/runtime effort. |

**Recommended first implementation task:** add a reversible `bog_b` campaign-session entry that loads the existing T4SP player-bot script bridge behind an explicit campaign bot flag, then attempt to create exactly one test client. First acceptance is an allocated, friendly `NA_BOT` player with a real server slot and normal player state. Keep it stationary or use minimal steering until that passes. Then verify team classification and campaign AI targeting before adding the follow/combat loop. This tests the server/player reuse without beginning the renderer rewrite.

The required final split-screen prototype should still use two fully independent local client contexts and one shared server/world. A bot-only second viewport is a useful later milestone only when it advances the same per-client ownership, snapshot, cgame, and viewport design.

## 6. Remaining limitations

- Transition-triggered `bog_b` checkerboard is unresolved; the exact command transcript for the prior transition was missing from retained evidence.
- The smoke confirms a console-triggered campaign exit/front-end restore, not the physical pause-menu action.
- No campaign Bot Warfare test client was spawned, and no second local client or split-screen view exists yet.
- The historical Zombies Bot Warfare test proves script startup and uses test-client/native input controls; it does not establish pathfinding, mission interaction, or campaign co-op behavior.
- Current source has a dirty worktree with many unrelated/pre-existing implementation changes; this task preserved them and did not certify every one.
- Campaign `animscripts/pain.gsc` runtime exceptions remain in the bog_b log.
