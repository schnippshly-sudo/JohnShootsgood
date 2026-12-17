# JohnShootsgood Game Control MCP

This local MCP server lets Codex inspect an already-running `KisakCOD-Unified.exe` or launch an explicitly MCP-owned game session. `game_launch` opens an interactive foreground window by default. Connecting the MCP server alone never launches or closes the game.

## Tools

- `game_status`: reports PID, active SP/MP runtime, map, frame, server state, and last completed remote command.
- `game_info`: adds the executable, isolated home, and process-specific pipe path.
- `game_command`: queues one printable, single-line engine command. The unified host validates it against its engine command/dvar registry and applies it through the normal command buffer on the runtime frame thread. The command ID is a queue/execution correlation token; use `game_wait_for` to confirm completion.
- `game_logs`: resolves the live process home path through its pipe, then pages through that home's persistent `console_mp.log` using a byte cursor; continue until `truncated` is false. This avoids stale session manifests when Windows reuses a PID. Processes without a persistent log fall back to the bounded live log ring.
- `game_wait_for`: waits for a map, server state, a later frame, or a completed command ID; each wait is capped at 120 seconds.
- `game_launch`: starts a development build in a visible, interactive foreground window by default with an isolated per-session home. Set `background_automation=true` only when automated testing must keep focus and input away from the game; this opts into non-activating mode and an ownership token. It routes an installed WaW map fastfile through the native `wawmap` provider command, and other requested maps through the ordinary `map` command. This selects the T4 world and gameplay provider before server startup, including retail campaign missions such as `mak`; it preserves each mission's normal introductory sequence. `home_path` may select `C:\CODmashup\Runtime\JohnShootsgood\home` to apply the current JSG shared settings, or the legacy unified MP home; omitted, it remains an isolated session home.
- `game_shutdown`: requests graceful shutdown for an owned session, then applies a bounded fallback only after rechecking that session's process identity.
- `game_crash_report`: reports owned-process exit state, persistent native exception JSON, minidump paths, symbolized stack paths/frames, and the complete console-log path and byte count.
- `game_desktop_status`: observes foreground window, cursor position/clipping, and the game's visible/minimized/no-activate state without changing them.
- `game_capture`: returns a current PNG from the D3D9 final back buffer, with image content plus frame/map/stage metadata.
- `game_capture_target`: captures the registered final composed color target and supports cropping. Unregistered intermediate targets are reported unavailable.
- `game_compare_images`: returns side-by-side, absolute-difference, and amplified-difference images plus RGB byte-channel metrics.
- `game_gpu_status`: reports D3D9 device availability/type. GPU execution time is explicitly unavailable.
- `game_diagnostics`: returns the current bridge state and a bounded selection of engine/script errors from the runtime log ring.
- `game_performance`: collects a bounded sample of process CPU time, working set, and frame-counter observations. Frame timing remains unavailable if the sampled bridge counter does not advance; it does not substitute GPU timing.

## Local bridge and safety

For an explicitly opted-in background automation or local-development session,
War Pig exposes `jsg_campaign_bot_mode status|on|off`,
`jsg_campaign_bot_snapshot`, and the read-only `jsg_vehicle_dump [targetname]`.
The first command controls only the existing local human player on `bog_b`; the
snapshot and vehicle dump report live campaign state and do not mutate mission
progress. These commands are rejected in ordinary foreground sessions unless
they were explicitly launched with one of those development capabilities.

In an explicitly opted-in background automation session, `game_command` also
accepts `jsg_input <action> <milliseconds>` (1–10000 ms). Actions are `forward`,
`back`, `left`, `right`, `jump`, `sprint`, `crouch`, `prone`, `attack`, `reload`,
and `use`; `sprint` includes forward movement. `jsg_input stop` cancels the
current request. `jsg_input state` prints the latest local server snapshot and
view angles to the console log; `jsg_input view <yaw> <pitch>` sets local view
angles. Each new timed request replaces the previous one. Movement is injected
into player 0's normal user command and expires automatically. Only forward
movement and expiry have been checked in gameplay; other actions, view control,
and restart/disconnect cleanup still require validation.

The unified host listens on `\\.\pipe\JohnShootsgood.GameControl.<PID>`. The pipe uses a protected DACL for the process owner and SYSTEM and rejects remote clients. The stdio MCP helper discovers only processes named `KisakCOD-Unified.exe`; ordinary status/command tools still attach to manually launched games, while launch/shutdown/crash reporting are restricted to sessions created by that helper. If several unified game processes are running, tools require `process_id`.

Requests use a small one-line local protocol. Commands are capped at 1024 printable characters and reject control characters, quotes, semicolons, line breaks, and tabs. The engine side also rejects unknown commands/dvars and blocks commands such as `exec`, `quit`, `connect`, `writeconfig`, and `start`. `vid_restart` is available only to explicitly enabled background automation sessions. A bounded 32-command queue prevents unbounded accumulation. The live bridge ring retains at most 2048 messages and 512 KiB, with each message capped at 8 KiB; owned sessions additionally retain the engine's on-disk console log, which `game_logs` returns in pages of up to 200 lines or 64 KiB.

Normal `game_launch` and executable startup use the regular visible, foreground, input-active game window. Background automation is opt-in and uses a regular GPU-rendered D3D9 window with non-activating startup and input acquisition disabled. Visible-but-unfocused operation is the supported automation mode. Minimized, hidden, and fully occluded rendering have not been qualified. The current capture registry exposes only `final_composed_color`; float-Z, distortion, and scene-color captures are not available in this renderer build. Performance output separates process CPU from GPU and server timing, which remain unavailable. Unhandled native exceptions write a persistent full minidump, JSON exception/module report, and `.stack.txt` symbolized stack beneath the owned session's `logs` directory. Release PDBs are emitted beside the executable and runtime DLL so stack frames include source lines.

## Standalone CLI fallback

The worker also runs as a standalone CLI through `tools/game_control/game-control.ps1`. It uses the same `GameBridge`, `GameProcessManager`, protected game pipe, process identity checks, active-worker pointer, launch manifests, and command restrictions as MCP, but does not depend on MCP stdio transport. If an MCP call returns `Transport closed`, do not restart Codex Desktop just to inspect or control the game. Run:

```powershell
$gc = 'C:\CODmashup\Sources\JohnShootsgood\tools\game_control\game-control.ps1'
& $gc discover
& $gc status --pid 1234
& $gc info --pid 1234
& $gc identity --pid 1234
& $gc logs --pid 1234 --cursor 0 --lines 100
& $gc command --pid 1234 --command 'developer 1' --wait
& $gc command --pid 1234 --command 'jsg_input state' --wait
& $gc position --pid 1234 --x -10576.26 --y -19576.85 --z 35.93 --yaw 47.96 --pitch -3.52
& $gc capture --pid 1234 --out 'C:\CODmashup\Research\T4WaterSubsystem\captures\current.png'
```

Launch one visible local development session only after `discover` confirms no unified game is already running:

```powershell
& $gc launch --map mp_makin --mode foreground --resolution 1280x720
```

The response supplies the owned session ID and PID. `launch` refuses to create a competing `KisakCOD-Unified.exe`; `position` is restricted to a session explicitly launched by this CLI with `--local-dev-control`. Use `status`, `logs`, or `capture` with the returned PID. Capture exits zero only when positive frame dimensions and a PNG file are present. A missing/unavailable game returns a nonzero code with JSON describing the result. Operations are never automatically replayed after a pipe failure.

For an MCP worker outage, the standalone CLI keeps working from the active versioned worker. To publish a new worker for the registered MCP host without closing Codex Desktop:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File C:\CODmashup\Sources\JohnShootsgood\tools\game_control\deploy-helper.ps1
```

The stable host reloads that worker on the next MCP request. Desktop restart is reserved for one-time stable-host installation or a confirmed Desktop registration problem.

## Diagnostic player positioning

`game_command` and the standalone CLI `position` operation use the native `jsg_campaign_teleport x y z yaw pitch` diagnostic. Supported routes are IW3 CoD4 campaign maps, WaW/T4 campaign sessions, and private T4 multiplayer world sessions launched by the standalone CLI as an explicitly owned local development session. For T4 multiplayer, `G_InitGame` registers the handler only when both `DB_IsT4WorldSession()` and `UnifiedRuntime_IsLocalDevelopmentSession()` are true; command-buffer completion by itself does not prove the handler ran. The game-side command requires `developer 1`, calls the shared server `TeleportPlayer` path, and does not depend on `sv_cheats`/`g_cheats`. Arguments are world feet position followed by yaw and pitch. Verify the server log's `JSG campaign teleport` line, then issue `jsg_input state` and confirm the later client snapshot; capture the final composed framebuffer only after active gameplay/cinematic camera ownership settles. The immediate origin normally matches the requested XYZ; later collision and physics may move the player.

This is not an unrestricted client teleport. The Game Control pipe is owner/SYSTEM-only, the command allowlist applies the session policy, and `position` requires a verified helper-owned local development process. The game-side command independently checks `developer 1` and route predicates. Ordinary remote clients and unowned game processes cannot use this CLI position route, and T4 multiplayer registration is absent from ordinary sessions.

Use the screenshot and subsequent client snapshot to validate the actual Makin viewpoint after the introductory cinematic and any active T4 scripted camera tween release ownership. `jsg_input state` reports the latest network snapshot origin and local view angles; the final composed framebuffer is the visual camera evidence. A server teleport during an owned scripted view can correctly move/replicate the player while the rendered camera remains elsewhere, so wait for first-person gameplay and compare the shoreline landmarks before capturing water.

For ordinary `setviewpos` submitted through `game_command`, check the bridge result first. `MCP command rejected: command is unknown or blocked` means the command never reached the runtime command buffer; an unchanged `lastCompletedCommandId` confirms it was not executed. The MP server handler also checks `g_cheats` if a delivered `setviewpos` reaches it while cheats are off. Use the diagnostic above for supported campaign repositioning instead.

## Build and registration

Build the authoritative AMD64 unified Release targets from the maintained CMake tree:

```powershell
cmake --build C:\CODmashup\Build\JohnShootsgood\unified\native-x64-20261202 --config Release --target KisakCOD-MpRuntime KisakCOD-Unified --parallel 8
```

The configured unified output is selected by `UNIFIED_OUTPUT_DIR`; the native x64 Release runtime used here is under `C:\CODmashup\Build\JohnShootsgood\unified\native-x64-20261202\app-x64\Release`. Its `KISAK_ENABLE_EXPERIMENTAL_ACTOR_RUNTIME` setting must be checked in `CMakeCache.txt` when an actor-enabled build is required. The MCP helper is built with:

```powershell
dotnet build C:\CODmashup\Sources\JohnShootsgood\tools\game_control\JohnShootsgood.GameControl.csproj -c Release
```

The Game Control worker uses the official `ModelContextProtocol` C# SDK and targets .NET 10. A small stable stdio host is registered with Codex and launches the current worker from an immutable version directory. Host and worker intermediates and outputs are outside the source tree under `C:\CODmashup\Build\JohnShootsgood\game-control`. The existing `johnshootsgood-game-control` registration and tool names remain unchanged.

### Routine worker updates

After the one-time host installation below, deploy implementation changes while Codex remains open:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File C:\CODmashup\Sources\JohnShootsgood\tools\game_control\deploy-helper.ps1
```

The script builds a complete worker into a new version directory and atomically changes `active-worker.json`. The registered host notices the new pointer on the next MCP request, stops only its own worker, starts the new one, and replays MCP initialization. The Codex stdio connection stays open, and tool listings, screenshots, crash reports, and live console behavior continue through the worker. The active, currently loaded, and one rollback implementation are retained; cleanup is confined to version directories under the worker root. The worker restores MCP-owned game sessions only after checking the saved PID, start time, and executable path against each session manifest. If a worker exits during a call, that call receives a normal MCP error and the next request starts a fresh worker; side-effecting calls are never retried automatically. The host also stops its worker on host exit with a bounded cleanup fallback.

### One-time stable host installation

The current registration points directly to the old implementation DLL, so that file must be released once while it is replaced by the stable host. This is the only Codex restart needed to establish the architecture:

1. Save work and fully exit Codex Desktop once.
2. In PowerShell, run:

   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File C:\CODmashup\Sources\JohnShootsgood\tools\game_control\deploy-helper.ps1 -InstallStableHost
   ```

3. Reopen Codex Desktop. The existing MCP registration name, command, DLL path, and tool names are retained. Later routine updates use the command in “Routine worker updates” without closing Codex.

If the helper DLL remains locked, the installer exits without stopping a process or replacing active files. Confirm Codex fully exited and rerun the same command. Session manifests preserve owned-process identity, crash-report paths, console-log locations, and the background launch token across worker replacement.

## Headless feasibility

The MP engine contains a dedicated-server mode, but the unified host currently follows its normal runtime initialization, shared-window, input, and audio lifecycle. The dedicated route was not exercised here, and this MCP task only needs remote control of a running GUI process. No headless behavior was added or claimed.

## Structured campaign launch

`game_launch_campaign` configures and launches one supported CoD4 campaign map in one MCP request. Pass four `participant_types` (`human` or `companion`) and matching `input_devices` (`keyboard_mouse` for P1, unique `xinput0`–`xinput3` for other humans, `none` for companions), plus `enabled_viewports`, resolution, FPS cap, window mode, retail roots and foreground preference. The optional `home_path` selects the current or legacy persistent JSG home when a staged fastfile must be loaded on startup; otherwise the tool creates an isolated MCP home. The tool validates conflicting assignments before launch and supplies the constrained native `jsg_campaign_configure` command as the unified host's first queued engine command. That command establishes the roster before queuing the requested campaign map. The MP runtime initializes shared engine assets without loading a gameplay map first. The response waits for the requested map, server, and client; a failed initialization includes the session exit report.

The native runtime build must include `jsg_campaign_configure`. Build `KisakCOD-MpRuntime` from the unified AMD64 build tree, then deploy the MCP worker with `deploy-helper.ps1`. The stable Game Control host reloads the versioned worker on the next MCP request.

## Campaign weapon restart regression

Run these against an MCP-owned local `bog_b` campaign session using the development unified executable. The restart test validates the authored loadout, server/client/snapshot/predicted weapon agreement, pending-selection release, first-person viewmodel index, and real clip reduction. It saves the report, per-restart composed-frame screenshots, and executable/runtime hashes under `Research/CampaignPlayerAutomation/weapon-restart-regression`.

```powershell
$root = 'C:\CODmashup\Sources\JohnShootsgood'
& "$root\tools\game_control\Test-CampaignWeaponRestart.ps1" -ProcessId 1234 -Modes off,on -ManualRestartsPerMode 5
& "$root\tools\game_control\Test-CampaignWeaponRestart.ps1" -ProcessId 1234 -Modes off -ManualRestartsPerMode 4 -ToggleModeBetweenRestarts
& "$root\tools\game_control\Test-CampaignWeaponNaturalRetry.ps1" -ProcessId 1234 -Mode on -Cycles 5
& "$root\tools\game_control\Test-CampaignWeaponNaturalRetry.ps1" -ProcessId 1234 -Mode off -Cycles 3
```

The natural-retry harness only counts the authored all-participants-down mission retry and verifies a later authored weapon request, released control, weapon convergence, and ammunition use. It does not synthesize a death. Stop or move the test to a different isolated session if the participant is outside combat and no natural retry occurs. Cross-map and ordinary multiplayer checks should be run separately because the campaign-only snapshot command intentionally rejects those sessions.
