# JohnShootsgood Project Instructions

## Project identity and source of truth

- The official project name is **JohnShootsgood**.
- The authoritative maintained source is `C:\CODmashup\Sources\JohnShootsgood`.
- The prior `C:\CODmashup\Git Sources\KisakCOD-master` tree is a frozen rollback copy. Do not continue development there unless explicitly rolling back.
- The original KisakCOD engine is the source base. Keep upstream engine identifiers and target names unless a separately reviewed change authorizes renaming.
- Preserve existing working features and unfinished work. Before broad implementation, inspect the owning source, logs and current behavior, then report the root cause and bounded change.

## Build and runtime policy

- Keep generated files outside the Git repository. Use `C:\CODmashup\Build\JohnShootsgood\unified` for the unified CMake build and `C:\CODmashup\Build\JohnShootsgood\legacy` for the legacy CMake build. Do not reuse historical build caches.
- The unified host loads its SP or MP runtime DLL from the host executable's directory. Keep `KisakCOD-Unified.exe`, both runtime DLLs and required support files from one build together; report the build directory and hashes when identifying a tested runtime.
- Preserve the unified SP/MP architecture. The active World at War Zombies route is `nazi_zombie_prototype` through the unified executable's MP runtime. Do not switch to a separate SP executable to solve Zombies presentation or HUD behavior.
- Normal executable startup and MCP `game_launch` must produce a visible, foreground, input-active game window ready to play, including direct map launches. Background, minimized, unfocused, or noninteractive behavior is opt-in for automated testing only; MCP callers must explicitly set `background_automation=true` when they need it. Do not add recurring manual focus workarounds.
- Default CoD4 content root: `D:\SteamLibrary\steamapps\common\Call of Duty 4`.
- Default retail World at War runtime asset root: `D:\SteamLibrary\steamapps\common\Call of Duty World at War`.
- World at War Mod Tools at `D:\SteamLibrary\steamapps\common\Call of Duty World at War MOD TOOLS` is a raw-file/development reference only. Never substitute it for the retail runtime asset root.
- Do not copy full game installations into the repository or modify either retail installation.

## Dependencies and references

- OpenAssetTools is a build dependency and remains a separate repository. The intended location is `C:\CODmashup\Sources\References\OpenAssetTools`; its path must remain configurable through `OPENASSETTOOLS_ROOT`.
- During the source migration, the existing OpenAssetTools checkout is still at `C:\CODmashup\Git Sources\OpenAssetTools`; use an explicit local CMake cache value until that reference is moved in a later, reviewed step.
- Keep third-party reference projects outside this repository and preserve their own Git histories. Do not edit the pristine engine reference or automatically merge reference code.
- Review licenses and redistribution terms before tracking or publishing bundled dependencies. Never publish proprietary retail assets, extracted game data, credentials or local profiles.

## Development and verification

- Diagnose and report root causes before major implementation changes.
- Verify actual gameplay when changing runtime behavior; compilation alone does not establish gameplay correctness.
- Do not proliferate numbered build/runtime folders. Use the designated output root and label retained historical builds with their purpose and evidence.
- Report the actual source commit, working-tree state, build configuration, executable/DLL paths and hashes for verified results. Distinguish build success from runtime validation.
- Do not push to GitHub or configure a remote without authorization. Publication of this derivative source remains subject to rights review because the original KisakCOD repository was removed following a DMCA complaint.

## Phase handoff

- End each substantial development phase with both a commit published to the authorized development branch and a verified, self-contained phase ZIP. Prepare the ZIP without waiting for a request.
- Include the executive review, complete changed files and unified patch, runtime captures and relevant logs, test results, architecture, open issues, and reproduction instructions with build hashes. Identify unavailable evidence and distinguish runtime observations from source inspection.
- Keep archives outside the repository. Exclude proprietary game data, binaries, credentials and unrelated personal files. Verify the ZIP contents and report its path, size and SHA-256.

## Campaign diagnostic positioning

- The existing local diagnostic command is `jsg_campaign_teleport x y z yaw pitch`; coordinates are player feet in world units, followed by yaw and pitch. The Makin shoreline bookmark is `jsg_campaign_teleport -10689 -19178 90 162 9`.
- It supports IW3 CoD4 campaign maps, active WaW/T4 campaign sessions, and private T4 multiplayer world sessions when launched by the standalone Game Control CLI with `--local-dev-control`. For the T4 multiplayer route, `G_InitGame` registers the handler only when `DB_IsT4WorldSession()` and `UnifiedRuntime_IsLocalDevelopmentSession()` are both true. It requires `developer 1` and uses the shared server `TeleportPlayer` implementation; it does not require or enable `sv_cheats`/`g_cheats`.
- Never expose this diagnostic to ordinary remote clients or general multiplayer sessions. Command-buffer completion alone is insufficient: verify the server log's `JSG campaign teleport` origin, a later `jsg_input state` snapshot, and the final composed framebuffer.
- Wait until the player is in active gameplay and any scripted cinematic/camera tween releases camera ownership. Verify the completed command in the log, then compare the client snapshot and final composed framebuffer before treating the rendered camera as positioned at the requested origin/angles.

## Game Control standalone fallback

- If MCP reports `Transport closed`, use the independent CLI wrapper; do not ask the user to restart Codex Desktop for ordinary worker outages. The wrapper runs the active versioned Game Control worker directly and shares the same pipe, ownership checks, command path, and session manifests as MCP.
- Exact working entry point and examples:

  ```powershell
  $gc = 'C:\CODmashup\Sources\JohnShootsgood\tools\game_control\game-control.ps1'
  & $gc discover
  & $gc status --pid 1234
  & $gc identity --pid 1234
  & $gc logs --pid 1234 --cursor 0 --lines 100
  & $gc launch --map mp_makin --mode foreground --resolution 1280x720
  & $gc command --pid 1234 --command 'developer 1' --wait
  & $gc position --pid 1234 --x -10576.26 --y -19576.85 --z 35.93 --yaw 47.96 --pitch -3.52
  & $gc capture --pid 1234 --out 'C:\CODmashup\Research\T4WaterSubsystem\captures\current.png'
  ```

- `position` is allowed only for an explicitly owned `--local-dev-control` development session. `launch` refuses to start a second `KisakCOD-Unified.exe`; use `discover` first and preserve ordinary user-launched sessions. The wrapper is at `tools/game_control/game-control.ps1`.
- To refresh a stale MCP worker while Codex stays open, run `powershell -NoProfile -ExecutionPolicy Bypass -File C:\CODmashup\Sources\JohnShootsgood\tools\game_control\deploy-helper.ps1`. The standalone wrapper works independently of MCP transport and uses the active worker pointer. Desktop restart is only relevant to initial stable-host installation or an actual Desktop-side registration problem.

## Standing execution policy
- Perform all project work directly in the primary Codex session. Never launch, delegate to, or run background agents, subagents, or autonomous AI workers in any phase. Ordinary compiler, build, test, and game processes are permitted.

