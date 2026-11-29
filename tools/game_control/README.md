# JohnShootsgood Game Control MCP

This local MCP server lets Codex inspect an already-running `KisakCOD-Unified.exe` or launch an explicitly MCP-owned game session. `game_launch` opens an interactive foreground window by default. Connecting the MCP server alone never launches or closes the game.

## Tools

- `game_status`: reports PID, active SP/MP runtime, map, frame, server state, and last completed remote command.
- `game_info`: adds the executable, isolated home, and process-specific pipe path.
- `game_command`: queues one printable, single-line engine command. The unified host validates it against its engine command/dvar registry and applies it through the normal command buffer on the runtime frame thread. The command ID is a queue/execution correlation token; use `game_wait_for` to confirm completion.
- `game_logs`: pages through the complete persistent `console_mp.log` for an MCP-owned session using a byte cursor; continue until `truncated` is false. Non-owned processes fall back to the bounded live log ring.
- `game_wait_for`: waits for a map, server state, a later frame, or a completed command ID; each wait is capped at 120 seconds.
- `game_launch`: starts a development build in a visible, interactive foreground window by default with an isolated per-session home. Set `background_automation=true` only when automated testing must keep focus and input away from the game; this opts into non-activating mode and an ownership token. It routes the requested map after engine startup. `home_path` may select the known persistent unified MP home for final validation; omitted, it remains an isolated session home.
- `game_shutdown`: requests graceful shutdown for an owned session, then applies a bounded fallback only after rechecking that session's process identity.
- `game_crash_report`: reports owned-process exit state, persistent native exception JSON, minidump paths, symbolized stack paths/frames, and the complete console-log path and byte count.
- `game_session_preserve`: writes an explicit keep marker for an MCP-owned session that is under investigation or represents an important milestone.
- `game_session_release`: removes that marker; the session remains eligible only on a later cleanup sweep.
- `game_desktop_status`: observes foreground window, cursor position/clipping, and the game's visible/minimized/no-activate state without changing them.
- `game_capture`: returns a current PNG from the D3D9 final back buffer, with image content plus frame/map/stage metadata.
- `game_capture_target`: captures the registered final composed color target and supports cropping. Unregistered intermediate targets are reported unavailable.
- `game_compare_images`: returns side-by-side, absolute-difference, and amplified-difference images plus RGB byte-channel metrics.
- `game_gpu_status`: reports D3D9 device availability/type. GPU execution time is explicitly unavailable.
- `game_diagnostics`: returns the current bridge state and a bounded selection of engine/script errors from the runtime log ring.
- `game_performance`: collects a bounded sample of process CPU time, working set, and frame-counter observations. Frame timing remains unavailable if the sampled bridge counter does not advance; it does not substitute GPU timing.

## Local bridge and safety

The unified host listens on `\\.\pipe\JohnShootsgood.GameControl.<PID>`. The pipe uses a protected DACL for the process owner and SYSTEM and rejects remote clients. The stdio MCP helper discovers only processes named `KisakCOD-Unified.exe`; ordinary status/command tools still attach to manually launched games, while launch/shutdown/crash reporting are restricted to sessions created by that helper. If several unified game processes are running, tools require `process_id`.

Requests use a small one-line local protocol. Commands are capped at 1024 printable characters and reject control characters, quotes, semicolons, line breaks, and tabs. The engine side also rejects unknown commands/dvars and blocks commands such as `exec`, `quit`, `connect`, `writeconfig`, and `start`. `vid_restart` is available only to explicitly enabled background automation sessions. A bounded 32-command queue prevents unbounded accumulation. The live bridge ring retains at most 2048 messages and 512 KiB, with each message capped at 8 KiB; owned sessions additionally retain the engine's on-disk console log, which `game_logs` returns in pages of up to 200 lines or 64 KiB.

Normal `game_launch` and executable startup use the regular visible, foreground, input-active game window. Background automation is opt-in and uses a regular GPU-rendered D3D9 window with non-activating startup and input acquisition disabled. Visible-but-unfocused operation is the supported automation mode. Minimized, hidden, and fully occluded rendering have not been qualified. The current capture registry exposes only `final_composed_color`; float-Z, distortion, and scene-color captures are not available in this renderer build. Performance output separates process CPU from GPU and server timing, which remain unavailable. Unhandled native exceptions write a persistent full minidump, JSON exception/module report, and `.stack.txt` symbolized stack beneath the owned session's `logs` directory. Release PDBs are emitted beside the executable and runtime DLL so stack frames include source lines.

## Build and registration

Build the native unified Release target from the maintained CMake build root:

```powershell
cmake --build C:\CODmashup\Build\JohnShootsgood\unified --config Release --target ALL_BUILD
```

The configured unified output is selected by `UNIFIED_OUTPUT_DIR`; the campaign candidate used here is under `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release`. Its `KISAK_ENABLE_EXPERIMENTAL_ACTOR_RUNTIME` setting must be checked in `CMakeCache.txt` when an actor-enabled build is required. The MCP helper is built with:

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

### Session retention policy

Before each new `game_launch`, the worker sweeps only direct, GUID-named MCP session directories with a valid owned-session manifest and a verifiable exited process identity. It never removes a running, identity-uncertain, recent, report-cited, explicitly retained, or reparse-point-containing session. A report reference is detected from Markdown and text files under `Sources\JohnShootsgood\docs\reports`.

Ordinary code-0 sessions receive a 14-day grace period. Older ordinary sessions are removed; when their pool exceeds 100 sessions or 8 GiB of logical data, the oldest ordinary sessions are trimmed to the cap. Sessions with failure evidence are retained for 180 days; report-cited or explicitly retained failures remain until released. Missing or malformed exit state is kept for review.

Before pruning a session, the worker writes unique profile saves, configuration, map-source files, scripts, and non-shared assets to a content-addressed store under `Build\JohnShootsgood\session-retained`. This store is capped at 2 GiB. If state cannot be saved, exceeds the per-session 256 MiB limit, or contains an unknown file type, the source session stays intact. `servercache.dat`, logs, and uncited screenshots are treated as regenerable/transient outputs. A small retention log records sweeps under `Build\JohnShootsgood\game-control\session-retention.log`.

Use `game_session_preserve` with a reason before a session needs longer preservation. It creates `retention.json`; `game_session_release` removes that marker. Retention runs before a new launch, not while a game is active. The 14-day grace and quota settings are constants in `SessionRetention.cs`.

The worker leaves session homes isolated. It does not hard-link mod fastfiles or scripts because the runtime has not been verified to treat every deployed file as immutable. Removing completed session homes bounds their repeated copies without changing live filesystem sharing.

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
