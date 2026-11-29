# Unified Runtime DLL Consolidation Research

**Date:** 2026-11-17  
**Scope:** Read-only source and existing-artifact investigation. No code changes, builds, game launches, or asset downloads were performed for this report.  
**Target:** One genuinely unified runtime DLL preserving CoD4 SP/MP, WaW MP, and the active nazi_zombie_prototype route.

## Executive summary

The current unified host coordinates two separately compiled engines. KisakCOD-SpRuntime.dll and KisakCOD-MpRuntime.dll export the same host API, but each contains its own copy of common engine sources compiled under different KISAK_SP or KISAK_MP definitions. The host can keep both modules loaded and initialized, frame only the selected one, and switch between them. Combining both source manifests would not safely produce one runtime: there are competing engine globals, different startup/shutdown behavior, and intentionally divergent gameplay systems.

The recommended destination is one process-wide runtime and one authoritative session/frame lifecycle, with shared low-level engine services and explicit profile adapters for campaign, multiplayer, and T4 Zombies. Real SP campaign rules and MP networking rules should remain distinct where needed; they can share lifecycle, identity, map/session setup, script VM services, frame orchestration, and persistence routing. This is genuine unification even when separate mode algorithms remain behind runtime-selected interfaces. It is not a facade that loads one old engine DLL from another.

Existing logs show that a CoD4 SP frontend path can initialize SP and then preload a complete MP engine. Samples record about 1.67–1.80 seconds for SP engine initialization and 1.51–1.64 seconds for MP, with another 0.46–0.51 seconds when MP audio is enabled. These are old samples, not fresh benchmarks. DLL virtual image sizes differ substantially, but they are not resident memory measurements. Both are x86 and prefer the same image base, so actual VA pressure, relocation, and memory benefit remain to be measured.

**Recommendation:** Start with a new KisakCOD-GameRuntime.dll migration slice for the existing MP implementation and a profile/session API, route one controlled MP map through it, and keep both legacy DLLs as rollback. Then migrate campaign behavior through explicit adapters and shared lifecycle contracts. Do not retire either old DLL until all map, save, network, and transition acceptance checks pass.

## 1. Current build and binary inventory

scripts/unified/CMakeLists.txt defines add_kisak_unified_runtime(mode) at line 44. It uses scripts/common_files.cmake plus one mode manifest and compile definition:

| Current target | Mode manifest | Definition | Role |
|---|---|---|---|
| KisakCOD-SpRuntime | scripts/sp/sp_files.cmake | KISAK_SP | CoD4/WaW single-player runtime |
| KisakCOD-MpRuntime | scripts/mp/mp_files.cmake | KISAK_MP | CoD4/WaW multiplayer runtime |

Both targets also receive src/unified/unified_runtime.cpp and T4/OAT adapters, and each is a SHARED library (CMake lines 82, 151–152). Manifest parsing found 325 distinct common .cpp units, 98 SP-specific units, and 102 MP-specific units. Only one exact source path is shared between the two mode-specific manifests. Each target compiles roughly 423–427 translation units plus small unified/T4 additions, so about 325 common units are built twice. That is duplicated compilation and duplicated module state, not proof of identical generated code: common sources such as src/qcommon/common.cpp, src/win32/win_main.cpp, and src/bgame/bg_local.h contain many KISAK_SP/KISAK_MP branches.

The source lists reflect real boundaries: common rendering, database, physics, qcommon, script VM, sound, universal/platform systems; SP cgame/client/game/server code; and MP cgame_mp/client_mp/game_mp/server_mp plus networking, voice, and actor runtime.

The similarly named gameplay sources have diverged. The 12 matched src/game/g_*.cpp and src/game_mp/*_mp.cpp pairs checked were all different. The 24 matched SP actor/MP actor-runtime pairs checked were also all different. These should be treated as related mode implementations, not duplicate files suitable for mechanical deduplication.

Existing Release outputs inspected read-only in C:\CODmashup\Build\JohnShootsgood\actor-release\app\Release:

| Artifact | File size | PE | SizeOfImage |
|---|---:|---|---:|
| KisakCOD-SpRuntime.dll | 5,613,056 bytes | x86 | 0x03817000, about 56.1 MiB |
| KisakCOD-MpRuntime.dll | 6,299,136 bytes | x86 | 0x0DD94000, about 221.5 MiB |
| Unified.exe | 323,584 bytes | x86 | — |

SP .data virtual size is about 0x032CCD45 with about 0x12E00 raw bytes; MP .data virtual size is about 0x0D7AD60D with about 0x1E600 raw bytes. Much is zero-fill virtual data, likely large static arrays. SizeOfImage describes virtual layout, not resident working set or private commit. It flags x86 VA fragmentation as a risk, but does not show 221 MiB of RAM use. Both DLLs prefer image base 0x10000000; actual loaded addresses and relocation cost were not recorded. Their export sets match: AmdPowerXpressRequestHighPerformance, KisakUnifiedGetRuntimeApi, NvOptimusEnablement.

Both import DirectX 9, legacy audio/network/video/Windows/Bink and MSVC dependencies. MP additionally imports DSOUND.dll, steam_api.dll, MFPlat.DLL, and WMVCore.DLL. A single runtime needs a deliberate dependency policy and capability-gated startup; adding every MP import to every campaign launch can broaden platform requirements. The existing actor-release DLLs had matching 2026-11-17 10:29:52 timestamps; they were not generated or tested for this research. An MP map file was present in that output, but no SP map file, limiting symbol-level memory attribution.

## 2. Current lifecycle and cost boundaries

### Host and loading

src/unified/unified_host.cpp classifies maps: CoD4 campaign maps such as bog_a/bog_b select SP, mp_crash selects MP, and T4 maps are classified by campaign/MP. LoadRuntime around line 600 loads the corresponding DLL and gets KisakUnifiedGetRuntimeApi. InitializeRuntime around line 631 constructs separate home\sp or home\mp paths and calls initialize.

WinMain starts a runtime and calls its frame function. An empty/default CoD4 frontend launch also preloads MP after SP, sharing the window and deferring audio. The host keeps modules loaded for process lifetime; DestroyLoadedModules around line 704 cites worker threads that may return into DLL code. During a map switch, the host parks the old runtime, selects the destination, initializes it only if not already initialized, and frames only the selected runtime.

The API in src/unified/unified_runtime_api.h is for mode-specific engine instances. It includes initialize, frame, audio activation, park, and host callbacks; it does not describe one engine with replaceable game sessions.

### Initialization

Win_InitializeUnifiedRuntime in src/win32/win_main.cpp initializes OS/thread/localization/window/profile state before Com_Init. The KISAK_MP branch calls Steam_Init. Com_Init_Try_Block_Function in src/qcommon/common.cpp initializes command/dvar state, filesystem/configuration, system/networking, script VM, animation/object systems, server/client state, renderer, and other engine services, selecting different paths at compile time.

Unified startup can defer audio, then activate it through SetAudioActive. Existing unified_runtime.log samples record SP engine-init around 1.67–1.80 seconds and MP around 1.51–1.64 seconds on preloaded frontend paths; other MP-only samples are 2.3–2.6 seconds. A recorded later audio activation is around 0.46–0.51 seconds. They are existing log samples, not controlled timings or a breakdown.

Keep these distinct: DLL image load/import resolution; engine initialization and allocations; later activation such as audio; and resident memory/commit. Only the first three have relevant existing artifact/log evidence, and memory has not been measured. The replacement should measure each separately, plus first-frame and post-map steady-state time/memory.

### Park and re-entry

Park in src/unified/unified_runtime.cpp invokes Com_Shutdown unless retaining a safe frontend and shuts down audio. The wrapper has static g_initialized; Initialize returns early if it is already true, while the visible Park path does not visibly clear it. Com_ShutdownInternal disconnects and shuts down client/demo/server and restart state. This is not enough evidence to call re-entry broken; lower-level engine restart state may be handled elsewhere. It is a lifecycle proof requirement: test repeated A→B→A transitions, audio on/off, failed initialization, map restart, frontend retention, and process exit. One runtime should own and document this state machine.

### Frame and client ownership

Com_Frame dispatches through mode-specific server/client paths. SP connects/thinks client 0 in src/server/sv_client.cpp. MP uses its own server and network channels. src/cgame_mp/cg_local_mp.h sets STATIC_MAX_LOCAL_CLIENTS and MAX_LOCAL_CLIENTS to 1. Multiple network player slots on the MP server do not mean multiple local views are supported.

## 3. Meaning of genuine unification

One DLL is only a packaging result. A genuinely unified runtime has one process-wide owner for engine globals and subsystem lifetime; one initialization/shutdown state machine and frame scheduler; one active session with an explicit profile; shared low-level services; and runtime-selected campaign, multiplayer, and T4 Zombies behavior adapters. It must distinguish human participants, local controllers, views, network peers, gameplay entities, spectators, and NPCs. It can preserve separate SP and MP algorithms where semantics differ, while sharing ownership and contracts. It must not load the old DLLs as hidden sub-runtimes.

## 4. Player model and target design

Keep these concepts distinct:

| Concept | Meaning |
|---|---|
| Human participant | Person in a session, with stable session identity |
| Local controller | Input device/local user owned by this process |
| Local client/view | Local simulation/camera/viewport; current MP cap is one |
| Network peer | Remote connection and protocol state |
| Gameplay entity | Server-authoritative player actor/state |
| Spectator | Participant/view without an active player entity |
| NPC/bot/actor | AI-driven world entity; Zombies are not couch players |
| Session | Map, rules, authority, participants, capability set, and lifecycle |

Do not assume clientNum == localPlayerIndex == entityNum. Use explicit mappings with mode adapters. Campaign can map one local participant to the SP player entity and keep campaign save/checkpoint behavior. MP can map remote peers to replicated player entities; a listen host may have both local controller and server authority. Future split-screen needs N controller bindings and N client/view states on one server session/world, not N engine instances. Spectators can have a view without gameplay entity; NPCs use entity/AI identity and must not become human participants.

Recommended process model:

Unified Host → KisakCOD-GameRuntime.dll → ProcessEngine (one owner of globals/window/render/filesystem/jobs) → RuntimeSessionManager → profile registry (Campaign, Multiplayer, T4 Zombies) → shared session services (identity, map/bootstrap, scripts, frame phases, persistence routing) → profile-specific gameplay adapters.

Host selects SessionProfileId and supplies a SessionDescriptor. The process engine owns low-level services; a session owns gameplay/map state. Profile changes use explicit session teardown/activation inside the same runtime.

A conceptual boundary could include SessionProfileId; SessionDescriptor { profile, map, listen/dedicated role, required/optional capabilities, local controller limit, save namespace }; ParticipantId, LocalControllerId, NetworkPeerId, ViewId, EntityId; and profile operations Validate, InitializeSession, Frame, ShutdownSession. Keep exported C ABI simple and versioned; use internal C++ interfaces only at proven seams. Validate descriptors before initialization.

The script VM is a candidate common service, but built-in registration and globals are profile-specific. Use explicit profile-owned registration tables and audit name/argument/side-effect collisions. The paired actor implementations differ, so preserve them behind adapters and extract helpers only when behavior is proven equivalent. Zombies behavior stays on the MP-authoritative T4 route. One frame scheduler should make profile phases explicit; derive exact ordering from existing traces before changing it.

## 5. Opportunities, risks, and decisions

| Area | Opportunity | Risk | Direction |
|---|---|---|---|
| Process/host | One window, DLL, device, and process owner | Current dual runtime objects and worker lifetime | Keep host compatible first; move to versioned session API after teardown/re-entry proof. |
| Common engine | Compile true common code once | Many common files contain compile-time mode behavior | Extract true shared functions, replace mode branches incrementally with profile calls; never link two full variants into one namespace. |
| Clients/views | Shared input and view ownership | MP local-client arrays are capped at one | Preserve one-view parity first; audit every array/index/UI/HUD/audio path before expanding. |
| Server/gameplay | Shared session lifecycle/map descriptors | SP local authority/save and MP network authority differ | Common manager delegates to campaign or MP adapter; do not force SP through network protocol. |
| Scripts/actors | Shared VM/service contracts | Builtin and actor behavior diverges | Profile-owned registrations and actors; compatibility tests before extraction. |
| Persistence | One router | Campaign saves and MP stats differ | Preserve separate formats/namespaces, route by profile. |
| Steam/network/media/audio | Capability-based activation | MP has extra dependencies and initialization; audio activation costs time | Required/optional capability declarations, one audio owner, repeated activation tests. |
| Memory/VA | Avoid duplicate engine globals/images | MP image has large virtual .data; x86 fragmentation | Measure module ranges, commit, working set, private bytes, largest free VA and failures. |
| Maps/assets | One profile/map bootstrap | Current per-mode initialization differs | Resolve map to profile and validate capabilities; preserve retail WaW root and CoD4/WaW interpretation. |
| Zombies | Unify ownership without changing route | Target must stay unified executable MP runtime | Migrate as T4 MP profile after MP slice; no SP executable workaround. |

## 6. Startup and capability model

Initialize in five stages:

1. Process core: logging, OS/jobs, dvars/command, filesystem roots, localization, window, renderer, common DB/assets.
2. Profile capabilities: request only needed networking, Steam, voice, live storage, media, audio, achievements, controllers; distinguish required from optional and log results.
3. Session/map: validate profile/map/assets, scripts/rules, server/client roles, participant bindings, save namespace, map and first frame.
4. Transition: stop new work, drain/cancel jobs and callbacks, persist/release session state, close session capabilities, activate next session.
5. Process shutdown: drain callbacks/workers, destroy session, optional services, shared engine/window.

An offline campaign should not require Steam, voice, or MP profile storage. Zombies should retain its required MP-authoritative gameplay/network behavior and T4 content, with truly optional services gated. Confirm which dependencies are needed before changing them.

## 7. Migration strategy and roadmap

**Recommended: MP-centered hybrid staged into one runtime.** It starts from the existing MP server and required Zombies route, while campaign rules remain a real campaign adapter. SP-centered migration would have to add the full network/T4 path first. Linking both manifests is rejected because of globals and compile-time branches. A facade is only temporary; a wholesale rewrite risks working behavior.

Implementation is outside this research task. Preserve both DLL targets until acceptance.

**Stage 0 — Baselines and contracts:** record hashes, logs, manifests, launch arguments, home paths, map routing, saves, script registrations, structures, and thread ownership; add lifecycle harness. Gate: repeatable baseline; current Zombies changes untouched.

**Stage 1 — Replacement target/profile contract:** create KisakCOD-GameRuntime.dll from the existing MP-compatible implementation only; add profile/session/capability contract; route one controlled mp_crash test launch; keep old targets/routes as rollback. Gate: map startup, restart, clean exit and focused MP parity; no change to normal routes. This materially creates the single-runtime destination without pretending SP is already migrated.

**Stage 2 — One process lifecycle:** move shared initialization/shutdown ownership; replace dual runtime state with one runtime session manager; prove transitions, failed init, audio and frontend retention; avoid preloading a second engine. Gate: repeated transitions without stale threads/callbacks/audio/window state; collect timings/memory.

**Stage 3 — Shared contracts:** participant identity map, map/session descriptor, script registration manifests, explicit frame phases and adapter assertions. Gate: MP traces preserve current server/client order, map setup and player lifecycle.

**Stage 4 — WaW MP/Zombies:** add T4 profile and route nazi_zombie_prototype through the new one DLL, retaining MP authority, scripts, actors, retail asset root and existing map policy. Validate spawn, actor updates, damage, rounds, HUD/audio, map transitions and shutdown. Gate: target route works; legacy MP remains rollback until parity.

**Stage 5 — Campaign:** migrate SP server/client lifecycle, player-0 compatibility, campaign transitions, saves/checkpoints, scripts and UI via a campaign adapter. Preserve SP asset behavior. Gate: bog_b plus another transition/save-load scenario; campaign has no Steam/voice dependency.

**Stage 6 — Retire old DLLs:** route every supported profile through one target; test cold start, frontend, map changes, saves, online MP, Zombies, audio and shutdown; compare peak/steady memory and VA. Remove old targets in a separate change after a stable validation cycle; keep source/build rollback point. Gate: no supported path loads either legacy DLL.

## 8. Acceptance and future co-op

| Scenario | Acceptance purpose |
|---|---|
| mp_crash | First CoD4 MP migration slice: host/client/server, join/leave, restart, scripts, exit |
| bog_b | Campaign migration: scripts, checkpoint/save/load, transition, offline capabilities |
| mp_castle | WaW MP and correct retail asset separation |
| nazi_zombie_prototype | Required unified executable, MP-authoritative Zombies actors/rounds/HUD/audio |
| Two local humans/controllers (future) | Independent input/entities/views, viewports/UI/audio, one authority session |
| Mixed local and remote players (future) | Correct host/peer bindings, replication, disconnect/rejoin, no identity aliasing |

Two local players are not supported by the current evidence: MP local-client caps are one. Treat couch co-op as future until arrays, input, viewport, per-view UI/HUD, audio listener, respawn/save, and server mapping are audited and tested.

## 9. Measurements and open questions

On identical builds/settings, capture image-load time; process-core, capability, session/map, first-frame and audio time; DLL image bases and virtual ranges; commit/private bytes/working set/largest free x86 range; thread/callback ownership during transitions; frame traces; profile re-entry after Com_Shutdown; MP dependencies actually required for solo Zombies; script builtin collisions and player-state layout differences.

Use repeat launches and record build hash, commit, map, arguments and cache state. Compare distributions/peaks, not one log sample. The current evidence does not resolve resident memory, actual relocations, safe re-entry, SP save parity, or future split-screen behavior.

## 10. Preservation and source index

No code, build configuration, game data, or runtime artifacts were changed; no build or game launch was run. Existing Release DLLs and logs were inspected read-only and represent prior work. At research start, source branch was codex/waw-zombies-hud at 2a9ca097cbd370be977a0c90c532c99b7aca1c07. Existing user modifications in EffectsCore, weapon/event/database, game HUD/script, MP script and D3D preview files were not edited or reverted. The pre-existing untracked SPLITSCREEN_COOP_ARCHITECTURE_INVESTIGATION.md was retained unchanged.

Key sources: scripts/unified/CMakeLists.txt; scripts/common_files.cmake; scripts/sp/sp_files.cmake; scripts/mp/mp_files.cmake; src/unified/unified_host.cpp; src/unified/unified_runtime.cpp; src/unified/unified_runtime_api.h; src/win32/win_main.cpp; src/qcommon/common.cpp; src/cgame_mp/cg_local_mp.h; src/bgame/bg_local.h; src/client_mp/; src/game/, src/server/, src/game_mp/, src/server_mp/, src/game_mp/actor_runtime/. Existing artifact/log directory: C:\CODmashup\Build\JohnShootsgood\actor-release.

