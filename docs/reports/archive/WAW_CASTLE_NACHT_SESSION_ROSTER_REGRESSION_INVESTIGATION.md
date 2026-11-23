# WaW Castle and Nacht Session-Roster Regression Investigation

**Investigation date:** 2026-11-17  
**Source repository:** `C:\CODmashup\Sources\JohnShootsgood`  
**Source HEAD:** `2a9ca097cbd370be977a0c90c532c99b7aca1c07` (working tree already contained unrelated session-roster, T4, HUD, and FX changes)

## Findings at a glance

- **Castle did not lose its client connection.** The message `Already connected to a server. Disconnect first` rejects a redundant second `connect` command because `CL_MapLoading` already put the local client into `CA_CHALLENGING`. The pending local connection is subsequently accepted, receives gamestate, reaches `CS_ACTIVE`, and opens the visible `team_marinesopfor` popup.
- **Castle did not reach a playing team state in the controlled run.** It remained a spectator because the controlled startup supplied no team/class menu response. This establishes a missing input in that smoke run, not that the menu fails for a user. Actual selection and playable movement were not tested here.
- **Nacht reached live player gameplay.** It loaded the retail map and scripts, accepted the local client, reached `CS_ACTIVE`, spawned entity 0 with `sessionState=0` and `pm_type=0`, received snapshots, and set the server client-system state to `WAVE_1`.
- **Nacht actor combat is still unverified.** The 22-second controlled log contains no `T4 co-op actor spawn attempt` or successful actor-spawn record. It does contain the map actor-type script and 40 `zombie_spawner` entities. The observed logs do not locate the first missing transition in the round-to-actor pipeline.
- The same Castle and Nacht connection/player states appear in the existing actor-enabled Release baseline logs. There is no demonstrated roster-caused regression in these observations.

## Per-map diagnostic table

| Question | Castle (`mp_castle`) | Nacht (`nazi_zombie_prototype`) |
|---|---|---|
| Correct executable/DLL verified? | **Verified.** Session-roster development host and sibling MP runtime DLL; hashes below. | **Verified.** Same development host and sibling MP runtime DLL. |
| Retail T4 assets loaded? | **Verified.** `mp_castle.ff` loaded from the retail WaW root. | **Verified.** `nazi_zombie_prototype.ff` loaded from the retail WaW root. |
| Server reached `SS_GAME`? | **Verified.** | **Verified.** |
| Client connection accepted? | **Verified.** `SV_DirectConnect` allocates slot 0 after the warning. | **Verified.** `SV_DirectConnect` allocates slot 0 after the warning. |
| Client reached `CS_ACTIVE`? | **Verified.** Gamestate sent; transition logged. Snapshot is active. | **Verified.** Gamestate sent; transition logged. Snapshots follow. |
| Player entity spawned? | **Verified, spectator only.** Entity 0 has `sessionState=2`, `pm_type=4`, at an intermission spawn. | **Verified, playing.** Entity 0 has `sessionState=0`, `pm_type=0`, at the original `script_struct` spawn. |
| Scripts initialized? | **Verified.** T4 map path and CoD4 TDM cgame/menu path initialized; team popup requested and shown. | **Verified.** Zombies/map scripts run far enough to spawn the player and set `WAVE_1`; spawner queries return map entities. |
| First failure or blocker? | **No menu response was sent by the controlled run.** The client remains spectator at the team popup. A real user's ability to select team/class was not tested. The duplicate-connect warning is nonfatal. | **No player-startup failure observed.** The first unverified gameplay stage is zombie actor spawning/round progression. A client-script callback for the `WAVE_1` command is explicitly absent, but it occurs after the server has spawned the playing player. |
| Regression versus baseline? | **No demonstrated regression.** The pre-roster actor-enabled Release run has the same warning, accepted connection, active spectator, and team popup. | **No demonstrated regression.** The pre-roster baseline has the same accepted player, playing state, `WAVE_1`, and lack of observed actor-spawn records. |
| Root cause established? | **Warning cause: yes. Reported failure to play: not established.** The automated run did not answer the visible team menu. | **Player gameplay: reached. Actor/round limitation: unknown.** The log does not show which script/engine transition prevents or delays an actor spawn. |

## A. Castle connection and menu analysis

### Exact warning origin

`CL_Connect_f` in `src/client_mp/cl_main_pc_mp.cpp` prints the warning at line 377 when `clientUIActives[0].connectionState >= CA_CONNECTING`, unless the command explicitly uses the `reconnect` form. In this case the state is `CA_CHALLENGING`, so the guard declines the new command.

The T4 startup path adds a second request after the server loads:

1. Unified startup routes retail T4 maps through `wawmap` in `src/unified/unified_runtime.cpp` (`ModeForMap`, `RouteMap`, `QueueT4MapCommand`).
2. `T4_WawMap_f` in `src/database/db_t4.cpp` calls `SV_SpawnServer`.
3. `SV_SpawnServer` in `src/server_mp/sv_init_mp.cpp` calls `CL_MapLoading` during map initialization.
4. With a local client running and no already-active localhost connection to preserve, `CL_MapLoading` sets `cls.servername` to `localhost`, disconnects/reset the local client, sets its connection state to `CA_CHALLENGING`, resolves the local address, and starts the normal loopback resend path.
5. Once the T4 server reaches `SS_GAME`, `T4_WawMap_f` queues `connect 127.0.0.1` again. `CL_Connect_f` rejects only this redundant command because the first local attempt is already in progress.
6. The existing attempt completes: `SV_DirectConnect` takes free slot 0, sends gamestate, and the client transitions through `CS_CLIENTLOADING` to `CS_ACTIVE`.

This is not evidence of a stale prior session, a bad client identity, a duplicate server slot, a roster binding conflict, or a failed direct-connect. The earliest divergence from native `mp_crash` is the extra `Cbuf_AddText(0, "connect 127.0.0.1\n")` in the T4 wrapper after `SV_SpawnServer`; native `mp_crash` does not need this second connect request.

### Actual Castle state

The clean controlled log records:

- `SS_GAME` for `mp_castle`.
- The warning, followed by `SV_DirectConnect` and a free-to-connected slot 0 transition.
- Gamestate delivery and `CS_CLIENTLOADING -> CS_ACTIVE`.
- `T4 spectator spawned` with `sessionState=2`, `pm_type=4`, at `mp_global_intermission` spawn 437.
- The active client waiting for a native script-menu response, followed by a visible `team_marinesopfor` popup.

No team/class response was queued in this hidden controlled startup. Source menu handling queues the native `mr` response when the user selects a menu item. Therefore the evidence supports “spectator awaiting menu input,” not “Castle connection rejected.” It does **not** prove whether the team and class menus accept normal user input, nor does it prove a playable team spawn, movement, or weapon use.

**Targeted repair/cleanup:** remove the redundant post-`SV_SpawnServer` connect request in `T4_WawMap_f` (or otherwise reuse the connection already initiated by `CL_MapLoading`). Do not weaken `CL_Connect_f`'s duplicate guard. This should remove the misleading warning while preserving one normal accepted local connection. Separately, validate Castle through real team and class menu input. Do not add an automatic team choice unless unattended boot-to-playing is an explicit product requirement.

## B. Nacht startup and actor analysis

The clean controlled run loads `zone/english/nazi_zombie_prototype.ff` from the vanilla WaW installation and selects the MP runtime's T4 co-op bootstrap. The map entity scan identifies one actor type, `aitype/axis_zombie_ger_ber_sshonor.gsc` (found in the map fastfile), and one traversal script. The server initializes to `SS_GAME`; after the same redundant-connect warning, it accepts slot 0, sends gamestate, reaches `CS_ACTIVE`, and sends snapshots.

The Zombies path then logs a genuine player spawn at the original map spawn `[0, 424, 17]`: `sessionState=0` (playing), team 0, `pm_type=0`. The server sets its client-system music state to `WAVE_1`; its `getentarray` queries find 40 `zombie_spawner` entities and 4 `later_round_spawners`.

There is a logged client-side limitation: `cg_servercmds_mp.cpp` reports that the `WAVE_1` client-system callback was not executed because the client-script VM is not integrated. This can affect the client callback's audio/HUD/state behavior; it does not explain away the successful server-side player spawn or prove a server gameplay failure.

The captured 22-second log has no actor-spawn attempt or successful actor-spawn message. It also does not establish that `round_spawn_func` reached the native actor creation path. Script-link warnings for missing functions are bound to hard runtime errors, but no invocation of those functions was logged. Repeated UI-expression parser errors also appear after cgame startup; the logs do not connect them to player spawn or round progression. Rendering submissions are logged, but these launches were hidden and no screenshot or direct visual review was made.

**Diagnosis:** Nacht does not share a connection failure with Castle in the sense of a rejected connection. Both print the same redundant-request warning, and both connections are accepted. Nacht demonstrably reaches a live playing player and wave-one server state. The remaining actor/round and visual behavior is **unknown**, not a proved actor failure. The current evidence cannot justify a speculative actor rewrite.

**Smallest next diagnostic for actor behavior:** during one bounded live wave-one session, record whether the initial `level.enemy_spawns` array is nonempty, whether `round_start`/`round_think` invokes the assigned spawn callback, and whether the prototype `spawn_zombie`/`dospawn` path enters the existing `T4Coop_SpawnActorFromSpawner` hook and returns an actor. Pair the trace with one visible first-wave check. Stop at the first missing transition and repair only that boundary. The existing logs alone do not establish it.

## C. Build, runtime, and roster comparison

### Runtime identities

| Build | Executable | MP runtime DLL | SHA-256 (EXE / DLL) |
|---|---|---|---|
| Development | `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\app\Release\KisakCOD-Unified.exe` (2026-11-17 13:29) | `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\app\Release\KisakCOD-MpRuntime.dll` (2026-11-17 13:28) | `46D66A15FD4E63FC1017949545A5544E6251709C40361486FDD78C2E87DA6B98` / `8634AC9A4D1B0BF4AF09D0D192BFB182F1615483596C7FC59FE7E8BB10404F29` |
| Actor-enabled Release baseline | `C:\CODmashup\Build\JohnShootsgood\actor-release\app\Release\KisakCOD-Unified.exe` (2026-11-16 21:31) | `C:\CODmashup\Build\JohnShootsgood\actor-release\app\Release\KisakCOD-MpRuntime.dll` (2026-11-17 10:29) | `C30EE231C254A54D5142D6A1F38C8AF047A246751F4AD85AA88CD7B6F9B40825` / `E6491AF4E93C8BD8DB2FBE5A58E43BCDAED3AC8CB35DDFF9E00113C61EEE352B` |
| Development after actor-warning correction build | Same development executable; hash unchanged. | `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\app\Release\KisakCOD-MpRuntime.dll` (2026-11-17 14:22) | `46D66A15FD4E63FC1017949545A5544E6251709C40361486FDD78C2E87DA6B98` / `8FD1CBFDB5872A20D64D3FB2C12E4A14E77BEF00B54AA9689DC67C51FAFE296A` |

The controlled runs used the unified development executable, not `KisakCOD-sp\Debug`, and loaded its sibling `KisakCOD-MpRuntime.dll`. The actor-enabled Release baseline was left untouched. Source HEAD was `2a9ca097cbd370be977a0c90c532c99b7aca1c07`; the source tree was dirty, so the hashes above are the authoritative identities of the tested binaries.

The map runs used the CoD4 retail directory as the working directory, with `--basepath "D:\SteamLibrary\steamapps\common\Call of Duty 4"`, `--wawpath "D:\SteamLibrary\steamapps\common\Call of Duty World at War"`, an isolated per-run `--homepath`, and `--map mp_castle` or `--map nazi_zombie_prototype`. Runtime logs confirm `fs_basepath`, `fs_wawpath`, `fs_homepath`, and MP runtime initialization. Castle selected `g_gametype "war"` and the IW3 TDM gameplay provider; Nacht selected the T4 co-op bootstrap. Retail WaW fastfiles came from the correct vanilla install; the Mod Tools folder was not used as a runtime root. Each run had a separate homepath.

### Roster relationship

The new `session_roster.cpp` is compiled as common code, but its function-local static roster is only constructed when `GetSessionRoster()` is called. Current call sites are in SP files (`src/server/sv_client.cpp`, `src/game/g_client.cpp`, `src/game/g_active.cpp`, `src/game/g_main.cpp`); the inspected `client_mp`, `server_mp`, and T4 connection paths have no roster call. The roster milestone therefore has no demonstrated MP startup/connection side effect in these paths.

The pre-roster actor-enabled Release logs reproduce the Castle warning followed by accepted slot 0, active spectator, and team popup. Its Nacht log reproduces accepted slot 0, a playing player, and `WAVE_1`. This is strong evidence against the roster being the cause of the observed states, though it does not prove every untested actor or visual behavior is identical.

The later user-requested MP actor warning correction is in `src/game_mp/actor_runtime/game/actor_aim.cpp`: it now treats a suppressed same-frame duplicate melee attack as a debug message, matching the SP copy. The development MP runtime target was then built successfully (0 errors, 25 warnings) and its updated identity is listed above. No game launch was made after that build, so the warning behavior is not runtime-verified. The actor-enabled Release baseline was not rebuilt or modified. This actor-attack warning is unrelated to the Castle connection warning.

### Other map comparisons

`bog_b` gameplay/input and `mp_crash` gameplay were confirmed by the user in this session. The earlier `mp_crash` log at `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\validation\mp-crash-home\mp\mods\iw3_bot_warfare_kisak\console_mp.log` shows the ordinary one-connect native MP path reaching `CS_ACTIVE` and snapshots. No new `bog_b` or `mp_crash` launch was performed for this investigation.

## D. Bounded repair and verification plan

1. **Remove only the redundant T4 connection request.** In `src/database/db_t4.cpp`, adjust `T4_WawMap_f` so it does not queue a second plain `connect 127.0.0.1` after `SV_SpawnServer`; retain the connection started by `CL_MapLoading` and keep `CL_Connect_f`'s duplicate protection intact. Expected result: Castle and Nacht each produce one accepted slot/gamestate and no misleading “Already connected” warning. Regression checks: both T4 maps and native `mp_crash`.
2. **Prove Castle user playability before changing menu policy.** Use ordinary input on `team_marinesopfor`, then the class menu. Verify a native `mr` response, spectator-to-playing session transition, valid team spawn, normal `pm_type`, and movement/weapon input. If that response path fails, trace that UI/menu boundary only. Do not assume the hidden smoke's lack of input is an engine menu defect.
3. **Locate Nacht's first missing actor transition before fixing it.** Use the bounded `enemy_spawns -> round callback -> spawn_zombie/dospawn -> T4Coop_SpawnActorFromSpawner -> actor result` trace described above. Fix only the first failed boundary. Treat the unexecuted client-script `WAVE_1` callback as a separate audio/HUD/state integration issue unless the required acceptance behavior depends on it.
4. **Preserve established behavior.** Re-run `bog_b` with gameplay/input, `mp_crash` with gameplay, Castle with actual team/class selection and visible play, and Nacht with a live player, an actually spawned zombie actor, first-wave interaction, existing HUD/FX, and visible world output. Record the exact executable, sibling DLL hash, roots, arguments, and isolated homepath for each run. Confirm no unexpected disconnect and no unrelated source/asset changes.

## Evidence paths

Development controlled-run logs:

- `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\validation\diagnostic-castle-clean\unified_runtime.log`
- `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\validation\diagnostic-castle-clean\mp\mods\iw3_bot_warfare_kisak\console_mp.log`
- `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\validation\diagnostic-nacht-clean\unified_runtime.log`
- `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\validation\diagnostic-nacht-clean\mp\mods\iw3_bot_warfare_kisak\console_mp.log`

Pre-roster actor-enabled baseline logs:

- `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\validation\diagnostic-castle-actor-baseline\mp\mods\iw3_bot_warfare_kisak\console_mp.log`
- `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\validation\diagnostic-nacht-actor-baseline\mp\mods\iw3_bot_warfare_kisak\console_mp.log`

Primary source locations:

- `src/client_mp/cl_main_pc_mp.cpp` — duplicate-connect guard and warning.
- `src/client_mp/cl_main_mp.cpp` — `CL_MapLoading` local-client handoff.
- `src/database/db_t4.cpp` — T4 map spawn and redundant connect request.
- `src/server_mp/sv_init_mp.cpp` and `src/server_mp/sv_client_mp.cpp` — server startup, direct connect, and client-world entry.
- `src/unified/unified_runtime.cpp` — map classification and T4 `wawmap` routing.
- `src/game_mp/g_scr_main_mp.cpp` — T4 script hooks and actor-spawn diagnostic site.
- `src/cgame_mp/cg_servercmds_mp.cpp` — client-system callback limitation.

## E. Follow-up: actor-pool crash repair and live Nacht evidence (2026-11-17)

The later native crash report from dismembering a zombie was symbolized to `Actor_FreeExpendable()` in `src/game_mp/actor_runtime/game_mp/actor_mp.cpp`. The code called `G_FreeEntity()` and then asserted that the actor slot was no longer in use; `G_FreeEntity()` does not release the actor-pool entry. The crash was the resulting assertion breakpoint in `KisakCOD-MpRuntime.dll` (WER event 1001 at 2026-11-17 16:22:25, exception `0x80000003`). This is distinct from the earlier script exception in `_zombiemode_powerups.gsc` for a missing `tag_origin` on `zombie_skull`.

The development runtime now saves the entity/sentient pointers, sends the original death notification, calls `Actor_Free()` to release the actor slot and sentient state, validates the released state, and then calls `G_FreeEntity()` on the saved entity. The existing `G_Find` field offset correction in the same function is preserved. Only the isolated development MP runtime was rebuilt; the actor-enabled Release baseline was not modified.

**Live evidence:** process 31356 is still responding in `nazi_zombie_prototype`, using the development executable at `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\app\Release\KisakCOD-Unified.exe`. The current console log is `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\validation\nacht-actorpool-fix-20261117\home\mp\mods\iw3_bot_warfare_kisak\console_mp.log`. It records actor allocation failures followed by successful expendable cleanup for entities 331, 356, and 375, then subsequent script-model spawns #99, #100, and #101. The actor-pool cleanup path therefore ran three times without reproducing the assertion, and the game remained responsive afterward. The same log reaches `CS_ACTIVE` and `WAVE_1`, reports 97 of 103 original CreateFX placements prepared and 97 active native effects, and records zombie actor movement/targeting and lethal damage/death callbacks.

The crash fix is **verified under actor-pool pressure**. The user subsequently confirmed that a Kar98k dismemberment succeeded and the game stayed open in this post-fix run, directly reproducing the reported trigger without the native assertion. The current log also captures a separate script exception in `_challenges_coop.gsc:206` when `self.headshots` is undefined in the actor-killed callback; it did not terminate the process in the observed run and is not the native assertion that caused the reported crash.

### Current development identities

| Artifact | Path | SHA-256 |
|---|---|---|
| Unified executable | `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\app\Release\KisakCOD-Unified.exe` | `46D66A15FD4E63FC1017949545A5544E6251709C40361486FDD78C2E87DA6B98` |
| MP runtime DLL | `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\app\Release\KisakCOD-MpRuntime.dll` | `F5F7A5FC7569CF0B7E5DFF8E48D1A14FA9B9FBFBCABE183A4C44DC5F1985369D` |
| SP runtime DLL | `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\app\Release\KisakCOD-SpRuntime.dll` | `289CB39EA78C8F7D26CC8B3985DD7B0980DF580BE7FE0DE98E385EAAB3D9445E` |

The corrected `T4_WawMap_f` still reuses a local connection at or beyond `CA_CONNECTING`, and keeps the fallback `connect 127.0.0.1` for other launch paths. The current Nacht log reaches the accepted direct connection and `CS_ACTIVE` without the redundant-connect warning. Castle still needs an in-process regression check on this latest MP DLL.

**Still open:** ambient FX remain visually unconfirmed despite the active placement/particle counts; the current-build `mp_crash` in-session switch hit the separate sound-alias restore failure documented below; current-build Castle, `mp_crash`, and `bog_b` gameplay regressions remain outstanding. Previously user-confirmed gameplay on those maps predates the runtime changes documented here. Do not treat the broader four-map baseline goal as complete yet.

## F. Follow-up: live cross-bank map-switch failure (2026-11-17)

After the user confirmed that a Kar98k dismemberment stayed stable in the actor-pool-fixed Nacht run, `map mp_crash` was issued in that same running process as requested. The CoD4 `mp_crash_load` zone loaded, then the runtime emitted `Missing soundalias "step_zombie"` and dropped to the error screen with `SND_GetAliasWithOffset: could not find sound alias 'step_zombie' with offset 0`. The subsequent log shows `ShutdownGame` and the loadscreen/error UI. This is a confirmed T4-to-IW3 cross-bank transition failure; `mp_crash` gameplay was not reached.

The cause is the shared sound archive/restore path: `DB_ArchiveAssets()` saves active `snd_channel_info_t` aliases before an asset reload; `DB_UnarchiveAssets()` later calls `DB_LoadSounds()` / `SND_Unarchive()` after the new fastfiles are active. `SND_Unarchive()` previously passed an outgoing-bank alias directly to `SND_GetAliasWithOffset()`, which calls `Com_Error(ERR_DROP)` when that alias is absent from the incoming bank. The visible `step_zombie` is a WaW zombie sound and is not in the CoD4 sound table.

The bounded source fix is in `src/sound/snd.cpp`: before restoring either archived alias, `SND_Unarchive()` checks that the alias list is valid and that `Com_FindSoundAlias()` can resolve its name in the new bank. If not, it logs and stops only that stale channel through `StopChannel(chanId)`, then returns. Channels whose aliases exist in the incoming bank still restore through the existing `SND_GetAliasWithOffset()` path.

The changed MP runtime was compiled and linked to staging at `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\validation\sound-alias-reload-fix\staging\KisakCOD-MpRuntime.dll`; the Release Win32 MSBuild target completed with exit code 0. Its SHA-256 is `25E749CA29799A5F2F1DEAF666D397CAEA8F2EC1FBAF7FF0A5AA807EBE10915B`. The active process 31356 still has the previous runtime loaded from `session-roster-dev\app\Release`; the staged fix has not been loaded or exercised in game. Runtime verification needs the current process to exit before the replacement DLL can be installed. After that, retry `mp_crash` and continue the remaining regressions in the same process.

## G. Ambient-FX submission evidence

The active Nacht log distinguishes FX submission from visual proof. `T4 CreateFX` prepared 97 of 103 authored placements and later counted 97 active native effects with hundreds of live particles. More specifically, the log records native mesh submission for the authored fog, smoke bank, indoor smoke fill, ceiling light rays, god rays, and static fire (`console_mp.log` lines 4929–4934), followed by backend draws for the smoke and god-ray materials (lines 5048–5066). This rules out an empty placement list or a complete failure to submit those FX meshes. It does not establish that they were visible in the final frame, and the user's report that ambient FX are still absent remains unresolved; no speculative timing or renderer change is justified by these counters alone.

## H. Staged sound-fix regression update (2026-11-17)

The old process was closed normally before the DLL replacement. The staged DLL was copied only into `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\app\Release\KisakCOD-MpRuntime.dll`; the staged and deployed SHA-256 values both equal `25E749CA29799A5F2F1DEAF666D397CAEA8F2EC1FBAF7FF0A5AA807EBE10915B`. The actor-enabled Release baseline remains `E6491AF4E93C8BD8DB2FBE5A58E43BCDAED3AC8CB35DDFF9E00113C61EEE352B`. The unified EXE remains `46D66A15FD4E63FC1017949545A5544E6251709C40361486FDD78C2E87DA6B98`; the SP DLL remains `289CB39EA78C8F7D26CC8B3985DD7B0980DF580BE7FE0DE98E385EAAB3D9445E`. No source edits or rebuild occurred during this validation.

**Nacht → Crash:** With the deployed MP DLL, the in-process `map mp_crash` loaded `mp_crash` and reached `CS_ACTIVE` (cross-map run `console_mp.log` lines 2321–2325 and 3466). The prior `step_zombie` missing-alias message, `SND_GetAliasWithOffset` error, and `ERR_DROP` did not recur. No `Stopping sound channel` record was emitted either, so this run did not prove that an unavailable outgoing channel was selectively discarded or that a valid archived channel was restored. After reaching active state, PID 50064 crashed in `KisakCOD-MpRuntime.dll` with exception `0xC0000005`, fault offset `0x00242F3A`; WER report ID `eb1c366a-0cba-40d7-b2e2-3d0b73e98b3b`. The dump is `C:\Users\Pregga\AppData\Local\CrashDumps\KisakCOD-Unified.exe.50064.dmp`. The call stack and cause are not yet symbolicated. This transition is therefore only partially validated.

**Direct Crash and Castle:** A direct `--map mp_crash` startup in a fresh isolated home fell back to the CoD4 menu after a loopback connection timeout. From that still-open process, `map mp_crash` reached the actual team menu and active gameplay; the user selected OpFor and reported it worked. The same process then ran `wawmap mp_castle`, reached Castle's actual team menu, and the user selected OpFor/class and confirmed playable gameplay. A subsequent screenshot showed the player spawned in Castle with the weapon HUD. The MP log records T4 world plus IW3 War provider selection at line 5413, Castle `SS_GAME` at line 5942, the map change at line 5968, and `CS_ACTIVE` at line 6028.

**Return to Nacht:** In that same process, `wawmap nazi_zombie_prototype` switched from Castle. The current console log records the switch at line 6175, the correct retail WaW root and T4 zone at lines 6191–6193, provider selection and server startup at lines 7013–7017, `CS_ACTIVE` at line 8279, player spawn at line 9840, and `WAVE_1` at line 9841. Later AI samples (for example lines 11615–13202) show actors approaching the player. The user reports that the level looks great. During initialization, Windows intermittently marked the game window not responding; the log and CPU usage continued to advance, and the game later returned to a rendered Nacht view. The current log also contains repeated GSC parser errors (`found ')' but couldn't find what it was closing`, `stray operands`); these were not traced to a specific script in this run. The user has not yet confirmed damage/death or Kar98k dismemberment on this exact sound-fix DLL. The previously confirmed Kar98k retest was on the actor-pool-fix build before this sound-fix deployment.

**Launch records:**

- Nacht transition run: `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\validation\cross-map-sound-20261117\launch-nacht.txt`; home/logs under `...\cross-map-sound-20261117\home`.
- Direct Crash, Castle, and return-to-Nacht run: `C:\CODmashup\Build\JohnShootsgood\session-roster-dev\validation\mp-crash-direct-soundfix-20261117\launch.txt`; home/logs under `...\mp-crash-direct-soundfix-20261117\home`.
- Both used `--basepath "D:\SteamLibrary\steamapps\common\Call of Duty 4"` and `--wawpath "D:\SteamLibrary\steamapps\common\Call of Duty World at War"` with the isolated home shown in their launch records.

**Still incomplete:** `bog_b` campaign movement and mission behavior were not tested on the current development EXE/SP DLL. The Nacht-to-Crash run still crashes after active gameplay; valid sound-channel restoration and audible incoming-bank sound were not directly verified; Castle and direct Crash did pass actual user-selected playable sessions. Nacht reached player spawn and moving zombie actors on the current MP DLL, but current-build weapon damage/death/dismemberment remains unverified. The four-map regression baseline is not complete. Ambient-FX evidence remains a visible Nacht frame and the user's statement that the level looks great; this does not verify every authored ambient effect.
