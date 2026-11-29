# JohnShootsgood repository finalization investigation

**Date:** 2026-11-23 (America/Phoenix)  
**Scope:** Read-only source, Git, build, dependency, and publication readiness review.  
**Repository:** `C:\CODmashup\Sources\JohnShootsgood`  
**No implementation, staging, commits, remotes, builds, or gameplay checks were performed.** This report is the only file created for this investigation.

## 1. Executive summary

JohnShootsgood already has a recognizable source-repository layout and retains the engine's broad KisakCOD source structure. The active unified build has a clear MP-only gameplay runtime route, separate CMake source manifests, configuration instructions, and a maintained Game Control MCP helper. Preserve those, the legacy SP source/target, and all incomplete authored source.

The repository is not ready for a clean public clone/build or a push:

- Git is installed and works locally, but its configured commit identity is a Codex placeholder and must be set to the intended author before commits.
- There is no remote on the authoritative checkout. The authenticated GitHub connector can read the existing public `schnippshly-sudo/JohnShootsgood` repository, but reports `push: false`. Its authenticated account is `charlesbwise-lab`, a different owner. GitHub CLI (`gh`) is not installed. Network access to `github.com` succeeds.
- The checkout has 132 modified tracked files, 106 untracked entries (140 files, about 71.2 MB), and no staged changes. Twelve untracked source files and two test files are valuable work, not cleanup candidates.
- The local ignored `deps` tree is a necessary but untracked 10.1 MB dependency set. The unified build also relies on an external OpenAssetTools checkout and built x86 libraries, the DirectX SDK, Visual Studio 2022 C++ Win32 tools, CMake, and runtime game installations/data. Fresh-clone acquisition and licensing instructions are incomplete.
- The working `docs` tree is about 116 MB; about 71 MB is currently untracked evidence and diagnostics, much of it captures. Preserve report conclusions and reproducible tools; archive bulky one-off evidence outside the production source repository before later removal.
- Existing docs say the unified build produces an SP runtime DLL. Current `scripts/unified/CMakeLists.txt` creates `KisakCOD-Unified.exe` and `KisakCOD-MpRuntime.dll` only. Correct this mismatch during the follow-up.

**Readiness verdict:** source preservation is feasible without restructuring the engine tree. First preserve and review the dirty source patch, settle dependency licensing/acquisition, archive bulky generated evidence, update build documentation/ignore rules, and resolve Git identity and write access. A clean clone is not yet reproducible from the repository alone.

## 2. Git and GitHub status

| Item | Finding |
|---|---|
| Git | Installed at `C:\Program Files\Git\cmd\git.exe`; version `2.55.0.windows.5`. Local status, diff, log, and branch commands work in this checkout. |
| Local filesystem access | Git can read the worktree and index. No permission failure encountered. |
| Current checkout | Branch `codex/waw-zombies-hud`; HEAD `bf8e18c5a798dddd5a6e51514e6580011b5c3fb7`. No upstream is configured. |
| Commit identity | Local `user.name` / `user.email` are `Codex Local Baseline` / `codex-baseline@localhost`. Replace with the intended attribution before creating commits. |
| GitHub CLI | `gh` is not installed or on PATH. It is not needed for local Git, but its absence means CLI auth/status cannot be used. No installation was attempted. |
| GitHub connector | Authenticated profile is `charlesbwise-lab`. It can discover and read `schnippshly-sudo/JohnShootsgood`, which is public, default branch `main`, and reports `pull: true`, `push: false`. The connector account and repository owner differ. |
| Local GitHub authentication | Not established. No remote is configured, no `gh` exists, and no credential helper was found in repository/global Git configuration. The GitHub connector's read access is separate from credentials available to `git push`. |
| Network | HTTPS HEAD request to `https://github.com` returned HTTP 200. This confirms basic network reachability, not Git authentication or push permission. |
| Hooks / branch policy | No active repository hook files, custom hook path, or submodule configuration found. No remote is configured, so remote branch protection/push policy cannot be inspected. |
| LFS | Git LFS executable is installed, but no `.gitattributes`, LFS filters, or tracked LFS objects were found. Current images are small enough that LFS is not indicated by size alone. |

**States are distinct:** local Git works; local repository access works; the GitHub connector authenticates for read access; no local Git remote/authentication is configured; write permission is explicitly absent on the discovered repository; and no push has been attempted. The intended repo identity must be confirmed because the only discovered repository belongs to another account. Before a future push, either grant the appropriate account write access or select a repository/owner where it has write permission, then configure a remote and an approved local Git credential method. Do not infer permission from public visibility.

## 3. Current Git state and history

There are 1,158 tracked paths. The worktree has **132 tracked modifications**: 124 under `src/`, four under `scripts/`, and four under `docs/`. There are **106 untracked status entries**, comprising 140 files and about 71.2 MB. Nothing is staged. There are no local commits ahead/behind a remote to compare because there is no remote/upstream. One other local branch, `codex/pel1a-campaign-ai-snapshot`, is checked out in a separate worktree; do not merge or remove it as part of this cleanup without reviewing that worktree.

The main recent changes are not all audit output. The current history includes engine commits such as `322d196` (campaign vehicle paths in MP runtime), `a197862` (authored vehicle path runtime), `ab2539f` (extended MP entity snapshots), and `aa8ae57` (actor names/team-aware crosshairs), alongside many audit/report commits such as `4bd0919`, `240f05e`, and `71b51c0`. The current dirty source includes additional broad actor/script, campaign, movement, HUD, runtime, networking, database, ragdoll, and build-manifest work. The current report `docs/reports/runtime_consolidation_20261122/REPORT.md` records prior focused implementation commits and states that other implementation groups remain dirty. Treat that as useful provenance, not proof that the present dirty patch is accepted or complete.

The tree is dirty because later edits, new source, and refreshed evidence were made after earlier focused commits. Many recent Codex commits did land real source changes, while other commits recorded inventories, audits, and runtime evidence. A dirty worktree is not evidence that those commits were useless or that all remaining changes are generated. Preserve current source and tests until reviewed; do not reset, clean, or stage the entire worktree blindly.

Git diff currently reports about 11,585 insertions and 1,722 deletions across 132 modified files. New untracked source/build-linked candidates are:

- `src/qcommon/session_roster.{cpp,h}`: included through `scripts/common_files.cmake` and referenced by shared server/game code.
- `src/game_mp/g_animscripted_mp.{cpp,h}`: included in `scripts/mp/mp_files.cmake` and used by campaign vehicle/script code.
- `src/game_mp/actor_runtime/game/actor_turret.{cpp,h}`: valuable incomplete actor-runtime work, referenced by the actor runtime but not explicitly added to the current MP source manifest.
- `src/script/scr_checkpoint.{cpp,h}`, `src/server_mp/checkpoint_archive.{cpp,h}`, `src/server_mp/checkpoint_probe_mp.{cpp,h}`: checkpoint/save/probe work; not included by current CMake source manifests. Keep as WIP pending a decision on its maintained home and design status.
- `tests/session_roster_test.cpp` is wired to the optional `KISAK_BUILD_SESSION_ROSTER_TESTS`; `tests/checkpoint_archive_test.cpp` is not currently registered by CMake.

The modified source should be committed only in coherent dependency groups after review. There is no evidence here that every hunk is already accepted. The untracked checkpoint files should not be discarded merely because they are not compiled today.

## 4. Build targets and dependency footprint

### Maintained targets found

| Build surface | Targets / purpose | Source of configuration |
|---|---|---|
| Unified application (active route) | `KisakCOD-Unified.exe` plus `KisakCOD-MpRuntime.dll`; MP-derived runtime hosts CoD4 SP paths, CoD4 MP, WaW MP, and `nazi_zombie_prototype`. No unified SP runtime DLL is defined. | `scripts/unified/CMakeLists.txt`, `scripts/common_files.cmake`, `scripts/mp/mp_files.cmake`, `scripts/launch-unified.ps1` |
| Legacy clients/server | `KisakCOD-mp`, `KisakCOD-sp`, `KisakCOD-dedi`; retain corresponding SP and MP code, whether or not the unified build uses it. | Root `CMakeLists.txt`, `scripts/mp`, `scripts/sp`, `scripts/dedi`, `build-win.bat` |
| Radiant editor | `KisakCOD-Radiant`, separately configured; needs MFC and DirectX SDK. | `scripts/radiant` |
| Optional focused test | `SessionRosterTest` behind `KISAK_BUILD_SESSION_ROSTER_TESTS=ON`. Checkpoint test exists but is not registered. No test was run for this investigation. | Unified CMake and `tests/` |
| Game Control MCP | .NET console helper; `ModelContextProtocol` 2.4.0 and `Microsoft.Extensions.Hosting` 10.0.0; targets .NET 10. | `tools/game_control/JohnShootsgood.GameControl.csproj` |
| Miles EQ | Authored helper source/build support; local SDK path via `MILES_SDK_ROOT`. | `milesEq/` |
| Optional audio/profiling | Legacy CMake has optional OpenAL Soft and Tracy FetchContent targets. Unified CMake uses Miles and does not include those helper files. | `scripts/extern/openal.cmake`, `scripts/extern/tracy.cmake` |

### Required inputs for unified build

- MSVC Visual Studio 2022 Win32/x86 toolchain and Windows SDK; the existing external CMake cache uses the Visual Studio 17 2022 generator with `Win32`.
- CMake >= 3.20 for the unified CMake project. The local CMake executable exists at `C:\CODmashup\BuildTools\cmake-3.31.12-windows-x86_64\bin\cmake.exe` but is not on PATH. `dotnet` is on PATH; `gh`, `cl`, `msbuild`, and `vswhere` are not.
- DirectX SDK headers and x86 libraries; a local SDK exists at `C:\CODmashup\BuildTools\DirectXSDK`. `DXSDK_DIR` is mandatory for unified configuration.
- OpenAssetTools source and prebuilt `Release_x86` static libraries. The integration notice pins provenance to commit `2826174cf74dd6a94bcc0a1b96c1967aa3d8d760`; local source is currently `C:\CODmashup\Git Sources\OpenAssetTools`, with 25 files in its Release_x86 library directory. It is a separate checkout, not a submodule, and the intended `Sources\References` location does not exist yet. `OPENASSETTOOLS_ROOT` is configurable.
- `deps/` local dependency inputs: 137 files, about 10.1 MB; wholly ignored by `.gitignore`. It contains authored/third-party zlib, ODE, Speex, dr_libs, Steam SDK headers and binaries, Bink headers/libs/runtime, Miles headers/libs/runtime/plugins. CMake compiles or links against these, stages runtime DLLs, and requires Miles providers. Their distribution terms differ; do not add all of `deps` to Git without a per-component rights review. Establish a documented acquisition/restore mechanism and pin versions/hashes for redistributable dependencies.
- Generated build-number source/header and CMake intermediates are generated under the external build directory. These should remain outside Git. Build output also stages Steam, Bink, Miles and optionally campaign support zones.
- The three CoD4 campaign support fastfiles are copied if found under `KISAK_CAMPAIGN_SUPPORT_ZONE_DIR`; their absence warns rather than preventing compilation. Runtime use also requires legitimate local CoD4 and retail WaW installations. These game files and extracted assets are not repository source and must not be uploaded.

The legacy build wrappers and root target graph add SP, MP, dedicated server, Radiant and optional OpenAL/Tracy requirements. The Game Control helper additionally needs .NET 10 SDK and NuGet restore. Its `Directory.Build.props` sets an output path under this machine's `C:\CODmashup\Build\JohnShootsgood`; make that output configurable or relative before claiming portable tool builds. The Miles EQ helper requires an SDK whose acquisition and redistribution terms need review.

### Reproducibility verdict

A new Windows PC could not clone this repository and build the intended targets from repository content alone. The ignored `deps` directory, OpenAssetTools source/libraries, DirectX SDK, MSVC components, .NET SDK, and Miles SDK are external prerequisites. Instructions currently use machine-specific absolute paths. Document exact versions, acquisition steps, licenses, environment variables, and expected outputs; provide a bootstrap script or a clearly pinned dependency checkout/build recipe where redistribution is not permitted. No full build was run.

## 5. Structure comparison with the local KisakCOD reference

The local reference `C:\CODmashup\Git Sources\KisakCOD-master` is a frozen rollback copy per project instructions, not the authoritative worktree. Both projects retain the broad engine `src/` organization and root CMake model. JohnShootsgood adds maintained `docs/`, a larger `scripts/` tree, `tools/`, optional tests, unified host/runtime sources, actor runtime integration and T4/OpenAssetTools adapters. These additions are functional project scope, not aesthetic clutter.

Tracked path counts are 1,158 in JohnShootsgood and 1,063 in the reference snapshot. JohnShootsgood has 45 tracked documentation files and 26 tracked script files. The reference checkout itself is not a clean comparison baseline: it has 11 dirty/untracked status entries and local ignored `build/` and `bin/` directories totaling roughly 708 MB. It also shares an ignored local `deps/` set. Compare tracked organization only; do not copy its generated build tree or assume its dependency state is clean/reproducible.

Current project clutter is mostly accumulated investigation reports and raw evidence in documentation, not engine directory design. Keep engine files in their current domain folders. Avoid large-scale directory renames. A small documentation reorganization is reasonable after preserving links: put active architecture/build guides under `docs/`, dated investigation reports under `docs/reports/`, and move raw captures/logs to an external archive or a clearly separated opt-in evidence bundle.

## 6. File classification and disposition

| Category | Paths / examples | Proposed action and risk |
|---|---|---|
| **A: essential source/build** | `src/`, `scripts/`, root CMake/build wrappers, `.github/workflows`, `LICENSE`, `OPENASSETTOOLS-NOTICE.md`, `README.md`, `BUILDING.md`, required `tools/game_control` sources | Retain. Preserve all SP, MP, shared actor/animation/physics/render/sound/script/networking and OAT integration sources. Do not use current target membership as the retention rule. |
| **B: maintained development material** | `tools/game_control/`, `milesEq/` source, `tests/`, source-audit generators in `tools/`, current architecture/FX handoffs and concise runtime reports | Retain where reproducible and relevant; clarify build/restore commands and ownership. Keep tests adjacent to the feature and register them only when their target is maintained. |
| **C: valuable WIP** | New actor turret and checkpoint source; other untracked source and current dirty engine files | Preserve in Git after path-by-path review. Keep unfinished work in owning source directories when architecture is established; if isolated experiments, create a clearly named experimental source area or WIP branch/commit without deleting it. Do not call it garbage because it is incomplete or uncompiled. |
| **D: generated/one-off evidence** | Untracked `docs/reports/runtime_consolidation_20261122/evidence/` (77 entries, about 26.3 MB), `docs/fx/evidence-20261118/` (6 files, about 22 MB), `docs/reports/bog_b_spawn_fix/` (26 files, about 20 MB); assorted screenshots/logs/JSON inventories | Keep the conclusion/report and any evidence required to reproduce a claim. Archive bulky captures/logs outside the production repository with a manifest, then exclude narrow generated-evidence paths. Later deletion requires verification and approval. Preserve compact generator scripts and useful baselines. |
| **E: unclear/license/duplicate** | Ignored `deps/`; root dated investigation Markdown; generated audit JSON/CSV; legacy/unified docs; local build scripts | Review each group before disposition. Keep active handoffs; move dated reports from root into `docs/reports/`; archive superseded raw outputs instead of deleting. Review licensing and machine paths. No source duplicate was established as safely redundant in this pass. |

The untracked files group as follows: source WIP 12 files; tests 2; 77 runtime-consolidation evidence files (~26.3 MB); 6 FX captures (~22 MB); 26 Bog B spawn-fix artifacts (~20 MB); four parity-audit inventory files; 12 other reports/docs (~0.4 MB); plus one 2.5 MB compatibility JSON. About 68 MB of the 71.2 MB untracked total is those three evidence groups. Keep the current reports and compact inventories where they have continuing value; external archive is preferable for raw screen captures and transient logs.

At repository root, `SPLITSCREEN_COOP_ARCHITECTURE_INVESTIGATION.md`, `UNIFIED_RUNTIME_CONSOLIDATION_RESEARCH_2026-11-17.md`, and `WAW_CASTLE_NACHT_SESSION_ROSTER_REGRESSION_INVESTIGATION.md` are report-shaped documents and are misplaced, but useful historical context. Move them under `docs/reports/` only after checking links and preserving history. Keep root README, build docs, license, agent instructions, CMake entry point, and integration notice.

## 7. Duplicate, generated, sensitive, and publication review

- No duplicate source/library copy was proven redundant. Some system implementations exist in both shared/legacy and MP actor trees by design; do not deduplicate based on names alone.
- No proprietary game fastfiles or game installation tree were found among tracked files. Six tracked PNG files are present: the GPL logo and five runtime evidence screenshots (about 6.4 MB total). Review whether screenshots are still useful; do not globally ignore `*.png` because the logo and deliberate documentation images are authored assets.
- No tracked `.exe`, `.dll`, `.lib`, `.pdb`, `.ff`, `.iwd`, `.asi`, `.flt`, or archive binaries were found. The required binary SDK files exist only in ignored `deps/`.
- A bounded scan for private-key blocks, common GitHub token formats, and high-confidence secret assignments found no matching readable files; no credential-named root files were found. This is not a full secret-history audit. Run a repository/history-aware secret scanner before publication, because deleting a secret in the current worktree does not erase it from Git history.
- README itself flags proprietary game data, extracted assets, local dependencies with unreviewed licenses, and source affected by the original KisakCOD DMCA complaint. Legal/ownership review is a publication blocker. GPLv3 notices and the OpenAssetTools GPLv3 linkage notice exist; Bink, Miles, Steam SDK and SDK binary redistribution terms still need specific confirmation.
- Public repository discovery does not establish ownership or permission to publish a derivative. Visibility and repository ownership must be confirmed by the user. No remote creation, push test, or branch-policy inspection was done.

## 8. `.gitignore`, attributes, and repository hygiene

`.gitignore` already covers much Visual Studio output, build products, generated build-number files, and local `/deps/`. It lacks `.gitattributes`, and the CMake-specific ignores are incomplete for nested build directories and IDE-generated CMake state. Broad extension ignores (`*.exe`, `*.dll`, `*.lib`, `*.exp`, `*.flt`) can silently hide a deliberately authored distributable, while current `docs/` accepts every generated capture/log/JSON output.

Recommended narrowly scoped additions/corrections (do not apply yet):

- Ignore `.vs/`, `CMakeFiles/`, `CMakeCache.txt`, `cmake_install.cmake`, generated `Makefile`, `build.ninja`, `compile_commands.json`, and known `build-*`/`out/` directories at any depth; retain exception rules for intentional build scripts and authored fixtures.
- Ignore local runtime/session homes, per-run logs, crash dumps, profiler outputs, test results, generated captures, and temporary diagnostics by their known output folders or suffixes. Keep hand-authored reports and selected checked-in fixtures.
- Retain `/deps/` as local-only until each dependency has an approved redistribution or bootstrap policy; add an explicit dependency manifest and acquisition instructions rather than unignoring the folder wholesale.
- Replace blanket binary hiding with documented exceptions if intentional binary fixtures are ever necessary; generated outputs remain ignored. Avoid globally ignoring `.png`, `.json`, `.csv`, `.log`, or `.flt` when authored uses exist.
- Keep game installations and extracted content outside the repo. The current `deps/` rule does not cover neighboring retail game roots, which are currently external; add only targeted paths if any game-data directory is ever placed inside the checkout.
- Add `.gitattributes` only for a deliberate text normalization policy (for example LF for source/CMake/PowerShell and binary treatment for images). Current Git warns that several modified LF files would become CRLF under existing Windows settings. Inspect and normalize intentionally, not as an accidental side effect of staging.
- `.gitignore` does not untrack files already committed. Existing screenshots and any generated reports in history require explicit, separate handling if history size/policy calls for it; do not rewrite history casually.

## 9. Suggested future commit structure

Do not stage all files. First inventory `git diff --name-status`, inspect complete diffs, and map each hunk to its feature and test/evidence. Use the following sequence as candidate boundaries, adjusting when source dependencies require it:

1. **Preservation checkpoint:** commit all reviewed, valuable engine/build-manifest source that must survive, with each logical feature dependency closed. If the patch cannot safely be separated, use one clearly named WIP commit after review rather than partial staging. Keep session roster + common manifest + its test together; keep scripted animation + MP manifest and its users together; keep actor/runtime, script builtins, campaign/vehicle, database, network/protocol, HUD, ragdoll and renderer changes in complete feature groups.
2. **WIP source:** commit checkpoint/archive/probe and uncompiled actor turret pieces as explicitly labeled WIP commits/branches if they remain intended work. Do not attach their generated audit captures unless required.
3. **Repository reproducibility:** commit revised build instructions, dependency manifest/bootstrap approach, corrected MP-only target description, portable Game Control output path, and narrow ignore/attributes changes.
4. **Maintained tools/tests/docs:** commit Game Control and reusable audits/tests with required build instructions; retain concise technical reports and the new investigation report.
5. **Evidence disposition:** create an outside-repository archive + manifest for raw evidence before excluding it; only commit compact evidence needed to substantiate current claims.
6. **Final hygiene commit:** include path moves only where justified, update references, and inspect the staged diff and resulting status. Never reset/delete dirty source to get a clean status.

Prior focused engine commits remain valuable; this sequence concerns the outstanding tree and future hygiene, not rewriting existing history. Whether the existing branch should be pushed directly or used to create a clean publication branch is a user decision after ownership and legal review.

## 10. Specific follow-up changes, risks, and decisions

1. Preserve/review the 124 modified source files and 12 untracked source files; determine which current WIP groups are ready, incomplete, or experimental. Never reset/delete them to clear status.
2. Decide the permanent location and versioning method for OpenAssetTools, and whether its exact prebuilt libraries can be distributed or must be built from pinned source. Record dependency licenses and hashes.
3. Decide which files in the approximately 68 MB raw capture/report groups are essential evidence. Archive the rest externally with a manifest before excluding or later deleting it.
4. Correct README/BUILDING documentation: unified output is the EXE plus MP runtime only. Keep the legacy standalone SP target/source documented separately. Verify all build and launcher instructions against current CMake; the existing report says MP-only candidate was built previously, but this investigation ran no build.
5. Make Game Control .NET output location portable/configurable; document .NET 10 and NuGet restore. Decide on the Miles EQ SDK path/distribution.
6. Update `.gitignore` and consider `.gitattributes`; run a secret/history and licensing review before publication.
7. Set the intended Git commit identity. Confirm whether `schnippshly-sudo/JohnShootsgood` is the intended repository and arrange write access or choose an authorized destination. Confirm public/private visibility and ownership/legal authority.
8. Decide whether to organize dated root reports under `docs/reports/`; keep source directories and required project additions in place unless a concrete issue justifies a move.

Main risks: losing accepted engine changes through broad cleanup; publishing protected game content or improperly redistributed SDK files; pushing to a public repository without verified ownership/permission; producing commits attributed to the placeholder identity; and making the build docs claim reproducibility while dependencies remain machine-local.

## 11. Exact next-action plan for the authorized implementation task

The subsequent repository-finalization task should execute this sequence only after the report and publication destination are approved:

1. Preserve the entire current dirty tree and linked worktree state. Produce a path-level diff/untracked manifest and review every modified source/build manifest. Do not stage globally, reset, or delete.
2. Agree on the target owner, visibility, licensing posture, and repository write access. Set the correct local Git author identity and configure the approved remote/authentication path only with authorization.
3. Write a per-dependency inventory with version, license, acquisition/build procedure, and redistribution decision. Keep retail game files and extracted assets outside Git. Pin/build OpenAssetTools and document DXSDK/MSVC/CMake/.NET prerequisites.
4. Update build docs to distinguish unified MP runtime from legacy standalone SP/MP/dedi/Radiant targets; make local output paths configurable. Ensure a clean clone can configure the documented target once dependencies are provisioned.
5. Add precise ignore/attributes rules. Archive selected bulky generated evidence outside the checkout with a manifest before excluding it. Reorganize only report-shaped root docs when link targets are updated; keep all WIP source.
6. Stage and commit reviewed changes by dependency-complete engineering unit, including required new sources/tests. Review each staged diff, confirm no game assets/secrets/unreviewed binaries, and record commit identities. Leave unclear WIP preserved and clearly documented.
7. Reproduce the intended build on the prepared Windows environment: unified host and `KisakCOD-MpRuntime.dll` without requiring `KisakCOD-SpRuntime.dll`; also validate any maintained optional targets claimed as reproducible. Do not claim untested targets.
8. Run the one gameplay smoke check required for that later task: launch `mp_crash` and confirm the team-selection menu appears. No additional gameplay verification is required for this repository-maintenance objective.
9. Review final status, branch ancestry, generated output exclusion, repository size, licenses and visibility. Publish only to the confirmed authorized remote, then report the pushed commit and exact evidence. If write access or publication authorization remains unresolved, stop before push and hand back the prepared local commits.

**Investigation stop:** no builds, gameplay checks, staging, commits, branch changes, remote changes, uploads, moves, archives, deletes, or source edits were performed.
