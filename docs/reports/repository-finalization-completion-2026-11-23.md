# JohnShootsgood local GitHub preparation — review checkpoint

**Prepared:** 2026-11-23 (America/Phoenix)  
**Repository:** `C:\CODmashup\Sources\JohnShootsgood`  
**Destination under review:** `https://github.com/schnippshly-sudo/JohnShootsgood`  
**State:** local preparation complete; nothing staged, committed, pushed, or uploaded.

The exact proposed paths and their working-tree status are recorded in [the machine-readable Git manifest](repository-finalization-git-manifest-2026-11-23.json). This report is the review checkpoint; it does not authorize Git publication.

## A. GitHub access and authorization

- Git is installed (2.55.0). Git Credential Manager 2.9.1 is configured, but `git-credential-manager github list` found no locally authenticated GitHub account. This Windows Git setup is not ready to push.
- The repository-local commit identity is the placeholder `Codex Local Baseline` / `codex-baseline@localhost`; replace it with the user's chosen author name and email before any commit.
- `gh` was initially absent. An official WinGet install downloaded the GitHub CLI MSI but stalled in Windows Installer; the verified stalled WinGet client was stopped, and `gh` remains unavailable. No account login was completed.
- The connected GitHub app identity is `charlesbwise-lab`, not `schnippshly-sudo`. It can read the target public repository but reports `push:false`; the repository-permission API request was denied with 403. No account credentials were copied or exposed.
- Anonymous `git ls-remote` succeeded with no refs returned; repository metadata reports public, default branch `main`, and size 0. The local repository has **no remote configured**, as requested. These checks establish public reachability, not write permission for the intended owner.
- The remaining local authorization step is for the user to sign in on this PC as `schnippshly-sudo` with `git-credential-manager github login` (available in the installed GCM) or `gh auth login --web`, then verify with `git-credential-manager github list` / `gh auth status` and confirm HTTPS selects that account. The ChatGPT connection does not provide local Git credentials. Do not apply a remote or push until that review is done.

## B. Recovery snapshot and starting state

Before moving or editing files, the source tree was on branch `codex/waw-zombies-hud`, HEAD `bf8e18c5a798dddd5a6e51514e6580011b5c3fb7`, with no staged paths and 266 status entries (132 tracked modifications and 134 untracked paths in the starting record). The linked worktree `C:\CODmashup\Worktrees\pel1a-campaign-ai-snapshot` at `a3f7e2dc96895c3c2d6bac4cbcf93418a2154ae5` was not touched.

Recovery material is outside the repository at `C:\CODmashup\Backups\JohnShootsgood_GitHubPrep_20261123_125719`:

- `repository-refs.bundle` preserves local refs/history and was verified.
- `tracked-working-tree.patch` captures the initial tracked worktree diff.
- `snapshot-manifest.json` records initial untracked files and hashes; `archive-manifest.json` maps archived evidence to original paths and SHA-256 hashes.
- `archived-evidence` contains 124 files totaling 110,099,686 bytes. The archive files and the remaining copied untracked files are hash-recorded; duplicated snapshot copies were removed only after matching hashes. The snapshot remains readable.

The protected release at `C:\CODmashup\Build\JohnShootsgood\actor-release\app\Release` was not used as a build destination. Its final hashes match the recorded pre-build values:

| Protected file | SHA-256 |
|---|---|
| `KisakCOD-Unified.exe` | `035E7A4C6968E4464FAE3584E1E5D0FB8CCF624839A71B3ACC4235F03DE0589F` |
| `KisakCOD-MpRuntime.dll` | `5D0CF7CE10F16CC37052D74F202CB3A2FA3089FAF15D15C1F64CB75165B2B23E` |

## C. Local preparation changes

- Reworked `README.md` and `BUILDING.md` to describe the MP-only unified runtime, maintained legacy/editor/tool targets, Windows configure/build commands, external prerequisites, and known unfinished areas. Unified deployment is documented as `KisakCOD-Unified.exe` plus `KisakCOD-MpRuntime.dll`; `KisakCOD-SpRuntime.dll` is not a unified dependency.
- Added `docs/DEPENDENCIES.md`, recording versions/evidence, acquisition paths, and distribution constraints for local `deps/`, OpenAssetTools, DirectX, Visual Studio/MSVC, CMake, .NET 10, NuGet, Miles, Bink, and optional libraries.
- Tightened `.gitignore` for nested CMake/intermediate state, per-session outputs, and specified generated evidence locations without global JSON/CSV/PNG/DLL/library exclusions.
- Made the Game Control output root configurable through `JOHNSHOOTSGOOD_BUILD_ROOT`, with a default that preserves this PC's existing output location.
- Changed the Windows CI branch filter from `master` to the destination repository's current default, `main`.
- Moved two tracked root reports and three untracked historical reports into `docs/reports/archive/`; added an archive index. Updated current references where found. Historical inventories were retained rather than rewritten.
- The three untracked reports are `SPLITSCREEN_COOP_ARCHITECTURE_INVESTIGATION.md`, `UNIFIED_RUNTIME_CONSOLIDATION_RESEARCH_2026-11-17.md`, and `WAW_CASTLE_NACHT_SESSION_ROSTER_REGRESSION_INVESTIGATION.md`; each now lives under `docs/reports/archive/`.
- Moved five tracked runtime screenshots and bulky raw logs/captures to the external evidence archive; added local evidence indexes and notes in the related report folders. The archive manifest records original paths, hashes, sizes, and disposition. These raw files are not proposed for Git.
- No source implementation was removed as a duplicate. Legacy/SP and MP versions were retained where they serve distinct targets; ambiguity was resolved in favor of preserving work.

The source itself remains a large, mixed dirty baseline. Existing runtime-consolidation evidence describes accepted Bog B/World at War and MP-only integration alongside incomplete probes and other unreviewed changes. The build proves that the current source snapshot compiles; it does not certify every dirty source hunk as accepted or complete. The manifest lists every current changed path so the next review can inspect exact contents.

Tracked source changes span gameplay/shared `bgame`, client and server MP, actor AI/navigation, campaign/script VM, ragdoll, rendering/FX, database loading, sound, UI, and their build manifests. They cover the current integrated World at War/Zombies and MP-only work, but the pre-existing tree mixes accepted behavior with investigations and WIP. The current worktree file is the latest local version for each modified path; no older competing source copy was substituted. A per-hunk acceptance decision remains part of review, not something inferred from the successful build.

## D. Valuable incomplete source to retain

Keep the following source in the proposed baseline, labeled as incomplete rather than represented as shipped behavior:

- Checkpoint restoration scaffolding: `src/script/scr_checkpoint.{cpp,h}`, `src/server_mp/checkpoint_archive.{cpp,h}`, and `src/server_mp/checkpoint_probe_mp.{cpp,h}`. It is not in the current CMake target and does not implement complete save/restore.
- Actor-turret work in `src/game_mp/actor_runtime/game/actor_turret.{cpp,h}`. It is not currently listed in the active MP CMake manifest.
- Session roster / animation-scripted MP files `src/qcommon/session_roster.{cpp,h}` and `src/game_mp/g_animscripted_mp.{cpp,h}` are referenced by the active MP source manifests/call sites and should be kept.
- `tests/session_roster_test.cpp` is an optional maintained CMake target. `tests/checkpoint_archive_test.cpp` is preserved source but is not currently registered as a target.

No functionality is claimed for unintegrated files solely because they compile as part of other targets.

## E. Maintained targets and external dependencies

The prepared documentation accounts for the unified MP runtime, legacy SP/MP/dedicated targets, Radiant/editor components, Game Control MCP, Miles EQ helper, OpenAssetTools adapter, optional test targets, and developer audit utilities. The verified unified target contains no `KisakCOD-SpRuntime.dll`.

`deps/` remains intact locally and ignored; OpenAssetTools remains a separate checkout at commit `2826174cf74dd6a94bcc0a1b96c1967aa3d8d760` (GPLv3). A clean clone cannot build until these external inputs are supplied. The dependency manifest marks proprietary Bink/Miles/Steam SDK content and incompletely licensed/versioned ODE/Speex inputs as unresolved for redistribution. Do not commit SDK binaries or game data. DirectX SDK and MSVC are machine prerequisites; .NET 10 and pinned NuGet packages build Game Control. No complete dependency bootstrap or clean-machine reproducibility has been established.

## F. Build and one gameplay smoke check

- Reconfigured and built `KisakCOD-Unified` Release in the existing development tree `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122`; CMake configure and build succeeded. The output contains `KisakCOD-Unified.exe` (363,520 bytes) and `KisakCOD-MpRuntime.dll` (11,097,088 bytes), plus local Bink, Miles, and Steam runtime files. No `KisakCOD-SpRuntime.dll` was present.
- Development output hashes: EXE `00A653B7C2D1B0F19C2C4E94120F22A691A15C0BC86F3B92CB1EA83158CC54DA`; MP DLL `0F08F81947E961CE73F9A1C778E205E2C1A840D6867D2555C779498AAA5F6ADC`.
- The native build emitted existing macro redefinition warnings (`LOWORD`, `HIWORD`, `LOBYTE`, `HIBYTE`) and C4390 at `src/client/cl_console.cpp:1173`; linking succeeded.
- Game Control built successfully with .NET SDK 10.0.201, zero warnings/errors, using a separate verification output path because the normal DLL was locked by its running MCP host.
- Launched only `mp_crash` using the development build and `KisakCOD-MpRuntime.dll`. The captured frame visibly showed **CHOOSE TEAM**, with OpFor, Marines, and Auto-Assign entries. No team was selected and no gameplay actions were taken. The MCP-owned process was then shut down cleanly.

This verifies the requested narrow smoke check and the current local build. It does not establish clean-clone reproducibility, licensing clearance, or full gameplay parity.

## G. Exact proposed Git snapshot and next authorized work

At review time the manifest records all 220 changed paths: 138 modified, 7 deleted, and 75 untracked. It separates these statuses, labels likely preparation versus source/tooling groups, and flags paths requiring individual review. Current worktree status is expected to remain dirty; nothing was staged.

The proposed future commit plan is deliberately two coherent groups because the engine changes span mutually dependent systems and the existing evidence does not safely support finer attribution:

1. **Reviewed engine and maintained-tooling baseline.** Review and include the current `src/`, `scripts/`, `tests/`, and `tools/` changes together with required build manifests/configuration and valuable new WIP source. Preserve optional legacy targets. Do not claim all source changes are complete; retain the explicit WIP labels above. This commit should be formed only after reviewing the per-path and content diff in the manifest.
2. **Repository preparation and evidence disposition.** README/build/dependency documentation, `.gitignore`, CI default-branch update, Game Control output configurability, archived historical report relocations, evidence indexes, and the final report/manifest. Tracked screenshot deletions are intentional because matching originals and hashes are in the external archive. The two root report moves are retained at their new documentation paths.

No complete proposed snapshot has been staged to generate a Git diff. In the next separately authorized task:

1. Authenticate locally with `git-credential-manager github login`; verify `git-credential-manager github list` identifies `schnippshly-sudo` and test read access. Set the chosen author identity with `git config --local user.name "<approved name>"` and `git config --local user.email "<approved email>"`.
2. Re-review `git status --short --untracked-files=all`, this manifest, and all candidate file contents; resolve dependency and source-ownership licensing questions.
3. Only after publication is authorized, configure `origin` using `git remote add origin https://github.com/schnippshly-sudo/JohnShootsgood.git`. Stage the reviewed paths for each of the two proposed groups, inspect `git diff --cached --stat`, `git diff --cached --check`, and `git diff --cached`, then commit each reviewed group.
4. Recheck remote refs/default branch and push permission. Push only after a separate explicit push authorization; if approved and the remote remains empty with `main` intended, use `git push -u origin main`.

None of those commands was run here.

**Safety result:** no `git add`, commit, push, reset, clean, rebase, cherry-pick, merge, stash, branch change, remote configuration, or GitHub write was performed. The source remains uncommitted for review.

## Remaining blockers and limits

1. Local authentication as `schnippshly-sudo` and verified HTTPS push permission are not established.
2. ODE and Speex license/version provenance and redistribution rights for Steamworks, Miles, and Bink inputs need resolution; broader source ownership notices should also be reviewed before publication.
3. Clean-machine build reproducibility is incomplete because the ignored local dependencies and OpenAssetTools libraries have no automated bootstrap.
4. Dirty source changes mix accepted behavior and incomplete work; the path manifest is complete, but each source diff still needs human review before staging. No duplicate source files were deleted.
5. The attempted official WinGet GitHub CLI installation did not complete. This is not a source-build failure, but it means CLI login is not yet available.
6. `git diff --check` still reports an extra blank line at EOF in the already-dirty `src/sound/snd.cpp:4588`; it also emits expected LF-to-CRLF working-copy notices. The source whitespace was left intact rather than modifying unrelated engine code.
