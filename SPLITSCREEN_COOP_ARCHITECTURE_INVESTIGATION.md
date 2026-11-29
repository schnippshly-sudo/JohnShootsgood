# CoD4, WaW Zombies, Split-Screen, and Co-op Runtime Investigation

**Date:** 2026-11-17  
**Scope:** Read-only source and local-reference investigation. No implementation, builds, game launches, gameplay tests, downloads, or changes to current runtime artifacts.

## Executive finding

The project already has most of the *server-side shape* needed for cooperative play in its MP runtime: network client slots, per-client player entities and player state, user-command intake, server-authoritative game frames, and per-client entity snapshots. Its actor runtime is also executed on the MP server. These are meaningful reuse points for WaW Zombies and a possible future cooperative campaign.

It does **not** currently have a functioning split-screen path. JSG's MP compile sets `MAX_LOCAL_CLIENTS` and `STATIC_MAX_LOCAL_CLIENTS` to one, allocates one local cgame/client context, and builds only one view. The BO1 checkout's `client/splitscreen.cpp` is a one-client stub. `localClientNum` parameters in input, renderer, HUD, and UI code are interfaces and indexing patterns; they do not establish a second local player.

The SP/MP DLL split remains justified for now. The unified host chooses between separately compiled SP and MP implementations; it does not merge their player/server models. MP should be the future *authoritative co-op session foundation* because real LAN/online play and local participants both need multiple server player slots. Campaign compatibility should be a separate, incremental effort to bring SP mission semantics into that host, not a binary consolidation project.

**Recommendation:** retain the two runtime DLLs, share well-defined low-level code where it is safe, and grow a multiplayer-authoritative cooperative game mode in the MP runtime. First future implementation milestone: support two independently controlled local MP clients, each mapped to a real server player slot, with two separately rendered views on a simple existing MP map. Verify movement, firing, damage, and mutual visibility before applying the same client/session plumbing to Nacht. This isolates the hardest shared foundation—local-client to player-slot routing—without conflating it with campaign script conversion.

## Evidence labels and limits

- **Verified source:** directly present in the checked-in source or local reference listed below. This proves code structure, not that the code has been built or works at runtime.
- **Inference:** architectural implication from the code paths and data ownership.
- **Not established:** behavior for which the checked-in source is missing, stubbed, conditional, or not runtime-validated.

The BO1 Zombies checkout describes itself as decompiled engine code, but the checkout is not a complete runnable engine/source release: core connection files such as `src/server_mp/sv_client_mp.cpp` are absent, and original retail Zombies scripts are not included as a complete source set. Its MP server frame/snapshot and actor implementations are useful evidence; the exact session/lobby transition, authentication service behavior, and game-specific join/reconnect rules cannot all be reconstructed from this checkout alone. WaW Mod Tools raw scripts provide direct evidence of script expectations, not of current JSG runtime behavior.

## 1. Existing capabilities

### 1.1 Local clients and split-screen

| Area | Source evidence | Assessment |
|---|---|---|
| JSG MP local-client capacity | `src/cgame_mp/cg_local_mp.h:22-23` defines both local-client maxima as `1`; `src/bgame/bg_local.h:31` also defines the static maximum as `1`. `src/client_mp/client_mp.h:765-767` sizes client connection, UI, and active-state arrays from that limit. | **Missing for split-screen.** Changing the constant alone is unsafe: many allocations, indexes, static arrays, assertions, frame loops, and renderer/UI paths inherit it. |
| JSG MP client initialization | `src/client_mp/cl_main_mp.cpp:129-137` declares per-local-client arrays; `CL_AllocatePerLocalClientMemory` and `AllocatePerLocalClientMemory` allocate client, cgame, and FX memory in the `maxLocalClients` dimension (around lines 2571-2633). `CL_Init` is around line 4634; `CL_Frame` around 3184. | **Partially parameterized, capacity remains one.** This is useful scaffolding, not an active second client. |
| Input and controller path | `src/client_mp/cl_input_mp.cpp:435` `CL_SendCmd`, `:587` `CL_CreateCmd`, `:722` `CL_GamepadMove`, and `:1545` `CL_Input` accept `localClientNum`; controller lookup uses that number. The MP client allocator and max remain one. | **Partially reusable.** There is a local-client argument through input creation, but no second local client/controller assignment that can reach a second server player. |
| Views and viewport | `src/cgame_mp/cg_view_mp.cpp:589` `CG_CalcViewValues` and `:1921` `CG_InitView` accept a local-client number; `src/client/screen_placement.cpp:267` `ScrPlace_SetupViewport` accepts viewport parameters. | **Per-view building blocks, not proof of two active views.** The maximum remains one and no second active frame is driven. |
| HUD, menu, audio | UI code frequently accepts local-client/context indexes, and cgame uses per-client arrays, but MP's `MAX_LOCAL_CLIENTS` is one. Some rendering and HUD decisions explicitly test active-client count. | **Partially parameterized.** Must audit singleton/global UI, HUD, and sound-listener state after a second context exists. |
| JSG split-screen module | There is no `src/client/splitscreen.cpp` in the maintained JSG tree. | **No active split-screen manager.** The primary source has no hidden implementation re-enabled by a compile flag. |
| BO1 named split-screen functions | `ThirdParty/References/bo1-zombies-decompiled/src/client/splitscreen.cpp`: `CL_LocalClient_GetActiveCount` returns `1` (line 8); `CL_LocalClient_IsActive` asserts only `localClientNum == 0` and returns true (around lines 13-27); active-state scans loop only over index zero; `CL_LocalActiveIndexFromClientNum` returns zero (around line 94). | **Stub/one-client implementation.** Valuable as interface history, not reusable split-screen behavior. |
| BO1 view/input path | BO1 `src/cgame_mp/cg_local_mp.h:16` defines `MAX_LOCAL_CLIENTS 1`; other client/cgame functions carry `localClientNum` but are bounded by this. | **Console-derived local-client names do not establish active split-screen support in this checkout.** |

No local evidence showed a PC compile flag that merely excludes an otherwise complete two-player implementation. In both maintained JSG and the BO1 checkout, the explicit local-client capacity is one. The source contains some `active count > 1` branches (for example HUD/audio code), but the corresponding count function in BO1 returns one and JSG lacks the split-screen module. Classify these as **partially implemented/dead at current capacity**, not enabled features.

### 1.2 Networked MP architecture in JSG

The MP runtime contains a conventional client/server loop and a multi-client server model:

1. `server_mp/sv_main_mp.cpp:790` dispatches a received connection to `SV_DirectConnect`; `server_mp/sv_client_mp.cpp:581` implements that path and associates a connection with a slot in `svs.clients`.
2. `game_mp/g_client_mp.cpp:254` `ClientConnect`, `:350` `ClientBegin`, and `:517` `ClientDisconnect` perform game-side player lifecycle work for a server slot.
3. Incoming movement reaches `server_mp/sv_client_mp.cpp:1337` `SV_UserMove`, then `:1309` `SV_ClientThink`; the game calls `ClientThink` for the corresponding client number. Client-generated commands are formed by `client_mp/cl_input_mp.cpp:587` `CL_CreateCmd` and sent by `:435` `CL_SendCmd`.
4. The authoritative server frame runs through `server_mp/sv_main_mp.cpp:1014` `SV_RunFrame` and invokes game `G_RunFrame`; the game frame is `game_mp/g_main_mp.cpp:1413`.
5. Per-client snapshots are built by `server_mp/sv_snapshot_mp.cpp:991` `SV_BuildClientSnapshot` and transmitted from `:1896` `SV_SendClientMessages`. Client snapshot parsing/render state is handled in `cgame_mp/cg_snapshot_mp.cpp` and `cg_view_mp.cpp`.

`svs.clients` and client-number loops support multiple **remote** network clients. That is independent of local split-screen: one local client can connect to a server containing many remote players, while this source still allocates one local view/input/HUD context. This distinction is central.

The source includes a normal connection challenge/direct-connect path, netchannels, userinfo, reliable commands, client gamestate delivery, snapshots, and server-side game lifecycle. The project also contains listen/LAN/internet server mode labels and server discovery/network code. These are strong low-level reuse points for LAN sessions. They do not establish that today's legacy online authentication/master services still function, nor do they demonstrate reliable reconnect, host migration, late joining during Zombies, or a tested Internet co-op session. **LAN/direct-IP and Internet service readiness remain runtime questions.**

### 1.3 Existing actor runtime and what “networked actor” means here

JSG's MP game initialization calls `G_InitActors` in `game_mp/g_main_mp.cpp` around line 302; the authoritative `G_RunFrame` is around line 1413; the actor entity handler calls server `Actor_Think` in `game_mp/actor_runtime/game_mp/actor_mp.cpp:1365`; actor damage/death handlers are in that file and wired through the game handler table in `g_public_mp.h`. Actor update, pathfinding, sensing, threat selection, animation, and corpse code are in the imported `game_mp/actor_runtime` tree. `game_mp/g_combat_mp.cpp` contains actor-aware damage handling; `game_mp/g_spawn_mp.cpp` maps WaW actor entity spawns into actor setup.

The MP server's snapshots carry entity state per client. Thus an actor may be simulated by server-side AI and represented to each client as a networked entity. This is the proper authority split: server decides actor state; each client receives renderable state. It does **not** mean every AI field/decision is replicated or that movement, animation, damage credit, targeting, and death have been validated in multi-human play. JSG's current actor code is a substantial AI implementation, but JSG's recent single-player-like Zombies baseline and HUD/FX progress do not prove co-op correctness.

Actor target/threat code (for example `actor_runtime/game/actor_threat.cpp:171-235, 372`) iterates sentients on enemy teams and computes threat; that is a promising basis for multiple human targets. It is not enough to establish how WaW Zombie targeting, co-op player balancing, last-stand states, or disconnect cleanup behave when two actual network player slots are present. Those need a later controlled code audit and runtime test.

## 2. BO1 Zombies cooperative architecture

### What the available evidence supports

BO1 Zombies uses the ordinary multiplayer game architecture underneath Zombies rules. In the BO1 checkout, the MP server frame `src/server_mp/sv_main_mp.cpp:1142` runs `G_RunFrame` (`:1162`) and sends client messages/snapshots. `src/server_mp/sv_snapshot_mp.cpp:2124` builds a snapshot for a specific `client_t`; its send path calls `SV_BuildClientSnapshot` for clients and then sends each snapshot. The actor implementation is `src/game_mp/actor_mp.cpp:1580` `Actor_Think`; the shared game frame and server-owned entities provide the simulation side. This is evidence for standard server authority and per-client state replication, not for a special Zombies-only network stack.

Retail-style Zombies gameplay is primarily expressed in GSC: a shared level state owns round progression and zombie counts; player entities own score, inventory, damage/down state, and per-player HUD; scripts enumerate the current players and spawn/steer zombie actors. The WaW source provides clearer direct script evidence for these contracts than the incomplete BO1 script set. BO1's exact GSC files and engine connection handlers are not all present in this local decompilation, so details unique to BO1 are not asserted from inference.

### WaW script contracts that directly matter to JSG

In the local WaW Mod Tools reference:

- `raw/maps/nazi_zombie_prototype.gsc:17` delegates to `_zombiemode_prototype::main`; map scripts iterate `get_players()` (for example lines 42-49) and attach per-player threads. The map waits on each player’s `disconnect` event in several player routines.
- `raw/maps/_zombiemode.gsc:122` starts `onPlayerConnect`; `:961-1003` defines connect/disconnect handling; `:1483-1501` scales zombie counts with `get_players().size`; `:1433` onward handles round spawning.
- `raw/maps/_laststand.gsc:51-71` counts downed players; `:118` only fails when all players are in last stand; `:466` onward scans the player list for revivers; `:751-778` performs revive and restores player-specific state.
- Zombie scoring is credited to the individual attacker/player entity in `raw/maps/_zombiemode_spawner.gsc` around lines 1945, 2667, and 2767 and delegated through `_zombiemode_score.gsc`.

These are concrete proofs that the shipped script design expects an array of players, per-player inventory/score, connect/disconnect notifications, and co-op revive/down rules. Underlying MP engine services must provide valid player entities, `get_players`, player lifecycle callbacks, synchronized entity variables/HUD elements, weapon/ammo state per client, server script execution, damage attribution, and consistent trigger/use/input processing. JSG has an MP GSC VM and player lifecycle but lacks split-screen local-client service. Whether every WaW-specific script builtin and per-client HUD operation is available is a separate compatibility audit; successful map startup is not proof of it.

### BO1 source limits and exact answer to “what is Zombies-specific?”

**Verified:** the available BO1 source contains a normal MP network server/snapshot loop and server actors. The available WaW scripts demonstrate that waves, revive, score, and Zombies rules are scripted around multiplayer player entities.

**Inference:** connection negotiation, remote player movement, generic entity replication, and most player weapon state use ordinary MP services; Zombies GSC selects the AI target, spawns zombies, applies game rules, awards score, tracks rounds, and coordinates down/revive. Actor AI itself is engine-side/server-side; scripts configure and direct it.

**Not established by this checkout:** BO1's exact lobby-to-game transition, original Zombies join-in-progress policy, host migration, consumer authentication/session backend, and complete per-field actor replication behavior. We should not treat the BO1 decompilation or GSC references as a fully runnable implementation.

## 3. SP-versus-MP gap: why MP cannot just load `bog_a`

JSG compiles distinct source manifests with distinct compile definitions. `scripts/unified/CMakeLists.txt:44-85` selects `sp/sp_files.cmake` plus `KISAK_SP` or `mp/mp_files.cmake` plus `KISAK_MP`, then builds two separate shared libraries. The SP manifest includes `game_sp` behavior; the MP manifest includes `game_mp`, client/server MP and networking behavior. Their common C/C++ files are compiled separately under different mode definitions. This is meaningful code reuse at source level, but **not a single shared game implementation or shared runtime state**.

`src/unified/unified_host.cpp:268` classifies `bog_a` and `bog_b` as SP maps; `:600-624` loads the corresponding `KisakCOD-SpRuntime.dll` or `KisakCOD-MpRuntime.dll` from the executable directory, obtains the versioned runtime API, and checks mode. Each runtime exports the same host API via `unified/unified_runtime.cpp:575, 641`. The host switches which runtime is active and shares a limited settings contract; it does not transfer game entities, script threads, save state, player state, or AI between the DLLs. Both DLLs are deliberately kept loaded for process lifetime (host comment around line 704).

CoD4 SP and MP are separate game logic paths even where they share lower-level engine code:

| System | SP-specific implementation | MP-specific implementation | Co-op consequence |
|---|---|---|---|
| Game/server frames | `game/g_main.cpp` `G_InitGame` / `G_RunFrame`; `server/sv_main.cpp` and `sv_client.cpp` use the single-player local loop. `server/sv_client.cpp` connects, enters, and thinks client slot 0. | `game_mp/g_main_mp.cpp` `G_InitGame` / `G_RunFrame`; `server_mp/sv_main_mp.cpp`, `sv_client_mp.cpp`, `sv_snapshot_mp.cpp` process multiple clients. | SP's frame doesn't become network authoritative by selecting its DLL; MP's frame does not include SP-specific simulation just by loading SP assets. |
| Player count and ownership | Native SP client/server helpers repeatedly operate on `svs.clients[0]`, `ClientConnect(0)`, `ClientThink(0)`; `SV_InitGameVM` connects that local player. | MP stores clients by slot; `ClientConnect/Begin/Disconnect(clientNum)` and `SV_ClientThink(client, cmd)` accept client numbers. | SP is inherently single-player in this source. A co-op campaign needs multiple game player slots plus script compatibility, not two cameras alone. |
| Actors / AI | CoD4 SP has its own actor, sentient, navigation, and scripted mission systems under `game/`. | JSG has integrated a substantial actor runtime under `game_mp/actor_runtime` for T4/WaW behavior and wires it to MP entities/frame/damage. | Reuse is promising but not equivalent to the full SP mission runtime. Spawn, AI, and rendering success do not certify campaign actor schedules or AI replication. |
| Scripts and objectives | SP builtins, script callbacks, level bootstrap, checkpoint/save path, scripted camera/movie operations, and mission failure/progression are defined in SP game/server sources and campaign GSC. | MP has its own MP GSC builtins, callbacks, client lifecycle, game types, entity ownership, and reliable client commands. | Campaign scripts assume a canonical player (`level.player`/`self`), one camera, SP-only builtins and mission-wide fail/save behavior. Each use must be reviewed/adapted for a player set and a server-owned mission. |
| Movement/combat | SP player state, health, inventory, and special damage/checkpoint behavior. | MP player state, prediction/usercmd path, server damage validation, respawn/team/spectate model. | Co-op needs an explicit policy for life/death, checkpoint reset, inventory, and objectives. MP respawn/deathmatch assumptions would violate the request to preserve campaign behavior. |
| Map/asset path | SP campaign zones, script packages, collision, cinematics, and save data. | MP game types and network snapshots; JSG's T4 asset bridge specifically targets WaW MP retail maps and assets. | A map being known by the host is not evidence the MP game DLL can parse and run all SP map entities and asset/script references. |

The most consequential incompatibilities are not only struct layouts; they are **behavioral ownership assumptions**. A campaign script can move or attach the sole player, set a global camera, fail the mission on that player's death, save a checkpoint with player inventory, or gate progression on a scripted position. Co-op needs a defined rule for whether these actions apply to all players, the current actor, the host player, or the session. In a remote-authoritative design, scripts must run once on the server and address the correct player/entity; each client must receive the resulting world and per-player state.

### Actor reuse boundary

The current MP actor code is a viable common AI foundation where entity types, behavior, navigation, script fields, animation data, and damage interfaces align. It is better than replacing working Zombies actors. Reuse requires multiple human sentients to be included in threat/target selection, per-player damage/kill credit, revive and player-down callbacks, disconnect cleanup, and network state to be tested. SP-specific actor code may rely on local-only state or richer campaign callback services absent from MP. Port only missing adapters after establishing a source-level diff and behavior map; do not presume wholesale compatibility.

## 4. Should SP and MP DLLs remain separate?

**Yes, for the near and medium term.** Separate modules preserve clear mode boundaries and reduce regression risk while the game interfaces and save/script models differ. The existing host intentionally compiles mode-specific manifests and checks a runtime ABI/mode before use. A single DLL would reduce loader switching and could share static/global state accidentally, but those are not sufficient reasons to unify game rules. It would not create a second player, port an SP builtin, or convert a checkpoint model.

| Approach | Effort / code change | CoD4 regression and script risk | Zombies / split-screen / networking | Assessment |
|---|---|---|---|---|
| **A. Preserve separate SP and MP DLLs** | Low to begin; new co-op stays in MP and leaves SP untouched. | Lowest immediate risk; duplicated adapters can grow. SP campaign coop remains difficult if wholly implemented in SP. | Best for maintaining existing behavior; MP remains foundation for LAN and local clients. | Sensible short-term boundary; insufficient if duplicated systems proliferate. |
| **B. Share common systems, retain separate DLLs** | Medium, targeted extraction/contracts and compile-mode audits. | Moderate risk localized to genuinely common systems. SP/MP mission/player rules stay distinct. | Actor, physics/path, serialization, and asset helpers may share when structs/authority match. MP networking remains the co-op host. | **Recommended evolution.** Share implementation with explicit interfaces, not by accidental global unification. |
| **C. One binary/DLL containing both runtimes** | High integration effort; all mode-specific compile definitions and symbols/globals need redesign or namespace/isolation. | High risk to initialization, state lifetime, link conflicts, save/script compatibility. | Makes packaging/switching simpler but does not provide split screen, networking, or shared gameplay semantics by itself. | Not justified by current evidence; revisit only when a measured maintenance problem calls for it. |
| **D. MP-authoritative unified co-op runtime** | Highest gameplay conversion cost: scripts, builtins, player semantics, checkpointing, mission progression. | Highest risk if it replaces SP; manageable if introduced as a separate opt-in co-op game mode while native SP remains. | Strongest common foundation for Zombies LAN and local splitscreen; campaign can later run through it after SP mission adapters. | Best long-term destination for cooperative sessions, but not synonymous with one DLL and should be staged. |

The practical direction is **B now, D as a separately gated game mode later, A as protection for native single-player and ordinary MP, and no C project until shared code demonstrably requires it**. This preserves the mainline while establishing a defensible route toward co-op.

## 5. CoD4 campaign split-screen feasibility (`bog_a` / `bog_b`)

### Two controllable players: the smallest vertical slice

The most promising host is a listen-server MP session with two local clients. Each local client needs its own controller assignment, command history, predicted player state, client connection/UI globals, cgame state, viewmodel/HUD state, `refdef`, and viewport. Each must map to a different real server player slot. The server then sees two actual player entities and runs the common world/AI once. Each view renders the shared world from its own camera and receives its own player state and HUD. This architecture also works for mixed local and remote players if local clients are merely two participants attached to the same server session.

Two views on one PC require two scene submissions/render passes, with likely substantial rendering cost and reduced resolution. View-frustum/lighting/FX work may be shared in parts, but camera culling, visibility, viewmodel, HUD, post-processing, and audio listener state may need per-view treatment. A renderer's existing `localClientNum` argument is a starting point, not proof these systems support two simultaneously active cameras.

### A full campaign is a larger content/system project

For an actual `bog_a` mission, add all campaign requirements:

- Convert SP player script references, `self` ownership and `level.player` assumptions into a session player collection while preserving special authored sequences.
- Define how scripted camera, forced movement, vehicle/turret possession, dialogs, and cutscenes behave for both players. Some sequences can be shared; others need a second-player staging policy.
- Keep objective progression authoritative and single-run while assigning per-player interactions and inventory. Make objective/UI state understandable in both viewports.
- Define checkpoint and failure rules: one player dies while the other survives, both become incapacitated, a disconnect occurs, or a player misses a trigger. Save/reload must restore all player states and script state coherently.
- Port missing SP script builtins and event hooks into the co-op server, including serialization and safe client presentation. Audit every campaign script for hard-coded player identity, global camera, checkpoint, or single-player timing assumptions.
- Rework campaign enemy AI and mission triggers to consider both players. Existing actor threat loops are reusable but combat behavior must be validated with two competing targets.
- Validate two viewports, different gamepads, keyboard/controller combinations if desired, UI focus, sound listeners, voice/dialog, and acceptable frame time.

Therefore, “two players can move/shoot/take damage on a campaign map” is a proof of player plumbing, not co-op campaign completion. Native SP's single-client server loop makes direct SP split-screen a more awkward route. MP authority is the better foundation for networked/mixed/local players, while SP scripts and mission behavior should be brought over selectively and tested level by level.

## 6. LAN and Internet co-op feasibility

### Reusable pieces

The MP networking implementation already contains UDP/netchannel transports, challenge/direct-connect flow, userinfo/reliable commands, per-client server slots, user-command reception, client lifecycle callbacks, per-client snapshot construction/transmission, server-controlled actor/game frames, and client prediction/interpolation. These are the hardest generic foundations. Existing listen-server/dedicated server concepts and LAN discovery are additional starting points.

For a LAN Zombies session, each remote participant can be a separate client slot; the server owns zombie script threads, actor updates, round count, world score/damage events, and authoritative player inventory. Client snapshots and reliable commands carry visible state/events. Local co-op clients should eventually be represented as multiple client contexts/slots, not as fake extra cameras on one player.

### Work still required

| Capability | Current status from source | Missing/uncertain work |
|---|---|---|
| Listen/LAN server | MP server and multi-client connection/snapshot paths exist. | Verify current listen-server lifecycle, local loopback behavior, NAT-free LAN, discovery, direct-IP, server limits and map-script startup. |
| Internet sessions | Network protocol and legacy auth/challenge hooks exist. | External master/session/auth services may be unavailable or incompatible; current successful Internet admission is **not established**. Design a maintained session/auth flow only after protocol audit. |
| Player authority/prediction | MP player commands, server think, player state, and snapshots exist. | Validate concurrent players, authoritative damage, ammo/weapon state, packet loss and latency behavior in Zombies. |
| AI authority | Actor AI and game script execution are on the MP game/server frame. | Test target selection across all human slots, AI/player collision, damage credit, down/revive and actor update bandwidth. |
| HUD/score | Multiplayer HUD elements and reliable server/client command channels exist. WaW scripts are per-player. | Ensure each player's score/HUD elements are client-scoped, and global round state is consistent. Script-facing T4 APIs remain a compatibility surface. |
| Join/leave/reconnect | MP connect/disconnect callbacks exist. WaW scripts react to connect/disconnect. | Define join-in-progress for Zombies, round state reconstruction, reconnect identity/persistence, dropped player cleanup and session failover. Host migration was not found in evidence. |
| Dedicated server | Source exposes server modes and MP server frame. | Existing actor/T4 asset/database support and dedicated packaging path are unverified; service and headless asset dependencies need an audit. |
| Local participants online | No functional split-screen local client. | Need multiple local net sources, each with input/controller ownership, unique usercmd stream and individual server slot. Current client is capped at one. |

For campaign co-op, the same MP transport and player model can eventually host a co-op campaign, but it will not make the original SP script set network-safe automatically. The missing piece is primarily a **gameplay/script compatibility layer and mission rules**, not a replacement for the transport.

## 7. Development paths

| Path | What it proves | Strengths | Weaknesses / verdict |
|---|---|---|---|
| **1. Split-screen Nacht first** | Multiple local client contexts, controllers, viewports, HUDs and true player entities, using existing Zombies scripts/actors. | Uses a small and already co-op-authored ruleset; exercises couch multiplayer and script expectations quickly. | Current MP local client cap is one. If implemented as a second isolated camera/player hack, it will not help LAN. Make the work use the same connection/client-slot model intended for networking. **Good early product slice after shared local-client plumbing.** |
| **2. LAN Zombies first** | Real remote admission, authoritative AI/rounds, multi-player state, disconnect/revive and replicated gameplay. | Strongest proof of server authority; uses authored GSC co-op rules; most directly reusable for future online campaign. | Does not test two viewports or controller multiplexing; existing single-player local view remains. Auth/master services can impede Internet testing, so begin with LAN. **Strong game/network validation, but should follow or accompany client plumbing.** |
| **3. CoD4 campaign split-screen first** | Directly attacks the final feature. | Fastest feedback on SP mission-specific behaviors. | Highest scope and risk; SP server/player loops are single-player; campaign scripts, saves, cameras and objectives are deeply single-player. Solves local rendering/input and large mission conversion simultaneously. **Not the first implementation path.** |

**Best sequence:** build a shared multi-local-client MP session foundation; prove it in a minimal MP map; bring up local split-screen Nacht; then test two-machine LAN Nacht using the same server/client session; only after those pass, implement a co-op campaign mode with one representative mission and explicit SP script adapters. This is not three separate architectures: local players and remote players should become ordinary MP server player slots with distinct client contexts and controller ownership.

## 8. Recommended architecture and phases

1. **Foundation:** retain SP and MP DLL boundaries. Define local participant identity, client slot identity, server entity identity, and viewport identity as separate concepts. Build second local MP client/input routing to a distinct listen-server slot. Make two per-client views and basic HUD contexts work on a simple MP map.
2. **Nacht local co-op:** add player two through that same local-client path. Audit all WaW Zombies script APIs and per-client HUD behavior. Confirm both players can move, fire, take damage, buy/interact, receive independent ammo/score, and trigger correct all-down/revive conditions with actors targeting both.
3. **Nacht LAN co-op:** reuse the same MP server/client slots across two machines. Validate game state authority, snapshots, actor movement/death, player damage/weapon state, join/leave/disconnect and round progression. Keep Internet authentication as a later transport/session concern after LAN is stable.
4. **Campaign co-op mode:** retain native CoD4 SP unchanged. Add an opt-in MP-authoritative campaign mode with SP map assets plus a compatibility layer for SP script builtins, checkpoints, objectives and camera/cutscene semantics. Start with one bounded slice of `bog_a` and port only necessary systems. Increase campaign coverage after each mission's rules are explicit and validated.
5. **Sharing:** when both SP and MP require the same actor/animation/navigation service, extract a tested, mode-neutral API with a data conversion boundary. Keep mode-specific player, save, and script policy outside the shared layer. Consider DLL consolidation only if actual duplicate maintenance remains a demonstrated cost after this.

### First small milestone for a future assignment

On a simple existing MP map, join two local clients to one listen server from two controllers; route each controller to an independent `usercmd` stream and a different server player slot; display two viewports; and verify each can move, fire, take damage, and see the other. Limit the scope to connection/input/player/view ownership and basic per-view HUD; do not add Zombies rules or campaign scripts in this milestone. It directly tests the single biggest shared blocker and gives a reusable pass/fail result before spending effort on game-mode work.

## 9. Evidence and remaining questions

### Primary source locations

All paths below are relative to `C:\CODmashup\Sources\JohnShootsgood` unless a different root is named.

- Runtime selection / separate DLLs: `src/unified/unified_host.cpp` (`IsSupportedMap` line 268; `LoadRuntime` line 600; DLL name and `LoadLibraryA` line 605-607; API lookup lines 615-624; lifetime comment line 704), `scripts/unified/CMakeLists.txt` (`add_kisak_unified_runtime` lines 44-85; SP/MP manifests/defines lines 55-64; shared-library targets line 82; both targets lines 151-152), `src/unified/unified_runtime_api.h`.
- Local client caps and allocations: `src/cgame_mp/cg_local_mp.h:22-23`, `src/bgame/bg_local.h:31`, `src/client_mp/client_mp.h:765-767`, `src/client_mp/cl_main_mp.cpp:129-156,2571-2633,3184,4634`, `src/client_mp/cl_input_mp.cpp:435,587,722,1545`, `src/cgame_mp/cg_view_mp.cpp:589,1921`, `src/client/screen_placement.cpp:267`.
- MP connection/input/server/snapshot lifecycle: `src/server_mp/sv_main_mp.cpp:790,1014`, `src/server_mp/sv_client_mp.cpp:581,1309,1337`, `src/game_mp/g_client_mp.cpp:254,350,517`, `src/game_mp/g_main_mp.cpp:1413`, `src/server_mp/sv_snapshot_mp.cpp:991,1896`.
- Actor integration: `src/game_mp/g_main_mp.cpp:302,1413,1434`, `src/game_mp/actor_runtime/game_mp/actor_mp.cpp:1365,1916,2018`, `src/game_mp/g_combat_mp.cpp` actor damage path, `src/game_mp/g_spawn_mp.cpp:1169-1193`, `src/game_mp/actor_runtime/game/actor_threat.cpp:171-235,372`.
- SP single-client loop: `src/server/sv_client.cpp:10-100`, `src/server/sv_game.cpp:559-600`, `src/game/g_client.cpp:499,732`, `src/game/g_main.cpp:1059,2293`.

BO1 paths are relative to `C:\CODmashup\ThirdParty\References\bo1-zombies-decompiled`; WaW Mod Tools paths are relative to `D:\SteamLibrary\steamapps\common\Call of Duty World at War MOD Tools`.

- BO1 split-screen stub: `src/client/splitscreen.cpp:8-100`; local-client cap: `src/cgame_mp/cg_local_mp.h:16`.
- BO1 server frame/snapshot/actor evidence: `src/server_mp/sv_main_mp.cpp:1142-1162,1364`, `src/server_mp/sv_snapshot_mp.cpp:2124,3402-3430`, `src/game_mp/g_main_mp.cpp:3219`, `src/game_mp/actor_mp.cpp:1580`.
- WaW player, connect/disconnect and revive rules: `raw/maps/nazi_zombie_prototype.gsc:17,42-49`; `raw/maps/_zombiemode.gsc:122,961-1003,1483-1501,1433+`; `raw/maps/_laststand.gsc:51-71,118,466+,751-778`; scoring: `raw/maps/_zombiemode_spawner.gsc` and `raw/maps/_zombiemode_score.gsc`.

### Questions that remain for a later read-only deep dive

1. Full call graph for challenge/authorization, listen-server startup, LAN discovery, direct-IP and current Internet service dependencies in JSG's PC target.
2. Every `MAX_LOCAL_CLIENTS` singleton assumption in allocation, renderer, input, UI/HUD, sound listeners and platform gamepad code; which arrays are genuinely indexed by local participant versus remote player slot.
3. Exact WaW Zombies script builtin/API gaps in JSG, including player lifecycle callbacks, per-client HUD, score persistence and join-in-progress semantics.
4. Actor network state fields and ownership, especially animation, zombie goals/targets, damage attacker attribution, actor death/corpse lifetime and server bandwidth with two or more players.
5. `bog_a` script inventory: per-mission SP-only builtins, camera scripts, save/checkpoint paths, mission objectives, player globals and AI targeting assumptions.
6. Dedicated MP/T4 runtime requirements and host migration/session support; neither is established by source existence alone.

## 10. Preservation verification

At inspection start, the maintained repository was on branch `codex/waw-zombies-hud`, commit `2a9ca097cbd370be977a0c90c532c99b7aca1c07`, with pre-existing modifications in these files: `src/EffectsCore/fx_archive.cpp`, `fx_draw.cpp`, `fx_marks.cpp`, `fx_system.cpp`, `fx_system.h`, `fx_update.cpp`, `src/bgame/bg_weapons.cpp`, `src/cgame/cg_event.cpp`, `src/database/db_t4_oat_adapter.cpp`, `db_t4_oat_adapter.h`, `src/game/g_hudelem.cpp`, `g_scr_main.cpp`, `game_public.h`, `src/game_mp/g_scr_main_mp.cpp`, and `src/gfx_d3d/r_t4_preview.cpp`.

No source files, build configuration, retail installation, or runtime files were edited, reverted, or deleted during this investigation. No build or game process was started. The current actor-enabled Release directory was only listed for metadata; its DLL/executable timestamps were present as of inspection. The only permitted repository change is this new report at `C:\CODmashup\Research\CoD4_WaW_Coop_SplitScreen_Runtime_Investigation_2026-11-17.md`; it does not overwrite an existing file.

