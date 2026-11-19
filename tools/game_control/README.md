# JohnShootsgood Game Control MCP

This local MCP server lets Codex inspect an already-running `KisakCOD-Unified.exe` or launch an explicitly MCP-owned background test session. Connecting the MCP server alone never launches or closes the game.

## Tools

- `game_status`: reports PID, active SP/MP runtime, map, frame, server state, and last completed remote command.
- `game_info`: adds the executable, isolated home, and process-specific pipe path.
- `game_command`: queues one printable, single-line engine command. The unified host validates it against its engine command/dvar registry and applies it through the normal command buffer on the runtime frame thread. The command ID is a queue/execution correlation token; use `game_wait_for` to confirm completion.
- `game_logs`: reads recent engine output from a bounded in-memory ring. It returns a sequence cursor and a `truncated` flag when older output has rolled off.
- `game_wait_for`: waits for a map, server state, a later frame, or a completed command ID; each wait is capped at 120 seconds.
- `game_launch`: starts a development build in opt-in, visible, non-activating windowed mode with an isolated per-session home and ownership token. It routes the requested map after engine startup.
- `game_shutdown`: requests graceful shutdown for an owned session, then applies a bounded fallback only after rechecking that session's process identity.
- `game_crash_report`: reports owned-process exit state, last observed bridge status, recent runtime-log lines, and session-scoped dump files. This build does not configure minidump collection or symbolization.
- `game_desktop_status`: observes foreground window, cursor position/clipping, and the game's visible/minimized/no-activate state without changing them.
- `game_capture`: returns a current PNG from the D3D9 final back buffer, with image content plus frame/map/stage metadata.
- `game_capture_target`: captures the registered final composed color target and supports cropping. Unregistered intermediate targets are reported unavailable.
- `game_compare_images`: returns side-by-side, absolute-difference, and amplified-difference images plus RGB byte-channel metrics.
- `game_gpu_status`: reports D3D9 device availability/type. GPU execution time is explicitly unavailable.
- `game_diagnostics`: returns the current bridge state and a bounded selection of engine/script errors from the runtime log ring.
- `game_performance`: collects a bounded sample of process CPU time, working set, and frame-counter observations. Frame timing remains unavailable if the sampled bridge counter does not advance; it does not substitute GPU timing.

## Local bridge and safety

The unified host listens on `\\.\pipe\JohnShootsgood.GameControl.<PID>`. The pipe uses a protected DACL for the process owner and SYSTEM and rejects remote clients. The stdio MCP helper discovers only processes named `KisakCOD-Unified.exe`; ordinary status/command tools still attach to manually launched games, while launch/shutdown/crash reporting are restricted to sessions created by that helper. If several unified game processes are running, tools require `process_id`.

Requests use a small one-line local protocol. Commands are capped at 1024 printable characters and reject control characters, quotes, semicolons, line breaks, and tabs. The engine side also rejects unknown commands/dvars and blocks commands such as `exec`, `quit`, `connect`, `writeconfig`, and `start`. A bounded 32-command queue prevents unbounded accumulation. Engine logs retain at most 2048 messages and 512 KiB, with each message capped at 8 KiB; a tool response is capped at 200 messages and 32 KiB.

Background automation uses a regular GPU-rendered D3D9 window with non-activating startup and input acquisition disabled for that opt-in launch. Visible-but-unfocused operation is the supported mode. Minimized, hidden, and fully occluded rendering have not been qualified. The current capture registry exposes only `final_composed_color`; float-Z, distortion, and scene-color captures are not available in this renderer build. Performance output separates process CPU from GPU and server timing, which remain unavailable. The exit report is session-scoped, but native minidump collection, WER fault details, and symbolization are not configured.

## Build and registration

Build the native unified Release target from the maintained CMake build root:

```powershell
cmake --build C:\CODmashup\Build\JohnShootsgood\unified --config Release --target ALL_BUILD
```

The unified output is under `C:\CODmashup\Build\JohnShootsgood\unified\app\Release`. Its `KISAK_ENABLE_EXPERIMENTAL_ACTOR_RUNTIME` setting must be checked in `CMakeCache.txt` when an actor-enabled build is required. The MCP helper is built with:

```powershell
dotnet build C:\CODmashup\Sources\JohnShootsgood\tools\game_control\JohnShootsgood.GameControl.csproj -c Release
```

The helper uses the official `ModelContextProtocol` C# SDK and targets .NET 10. `Directory.Build.props` sends its outputs to `C:\CODmashup\Build\JohnShootsgood\game-control\bin`, outside the source tree. Codex registration is global and launches a built DLL with `dotnet`; inspect the configured path with `codex mcp get johnshootsgood-game-control` before replacing a registered helper. Registration changes are not part of this source build.

## Headless feasibility

The MP engine contains a dedicated-server mode, but the unified host currently follows its normal runtime initialization, shared-window, input, and audio lifecycle. The dedicated route was not exercised here, and this MCP task only needs remote control of a running GUI process. No headless behavior was added or claimed.
