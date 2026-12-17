# CoD4 crash and four-view diagnosis — 2026-12-01

## Disposition

The Win32 Release MP runtime and unified executable built successfully. The crashes are **not established as fixed**, and this run is **not a four-player handoff**. It produced one captured, temporary map-restart stall, then resumed on Bog B. The current foreground image is still a single 1280×720 view; Game Control cannot verify per-player or actor state, so I cannot claim the three companion cameras, weapons, or HUDs are correct.

I preserved the existing dirty gameplay work and added narrowly scoped guards around two observed lifecycle hazards plus a test-client re-entry path for map restart. The downed/revive path, four-view behavior, repeated slot reuse, and long-term stability still need regression coverage.

## Crash evidence reviewed

I reviewed Windows Application Error (event 1000) and Windows Error Reporting (event 1001) records, the retained WER reports, prior ProcDump captures, matching binaries, and the current Game Control session.

| Evidence | What it establishes |
| --- | --- |
| `0xC0000409`, `Parameter[0]=5` — `FAST_FAIL_INVALID_ARG` | Ten WER records from Nov. 12 through Dec. 1. Several Dec. 1 records fault at `ucrtbase+0x8ad52`; two other records fault at distinct offsets in the unified executable. They are not all proven to share one cause. A previously symbolized stack for the revive path runs through `ucrtbase!_invoke_watson` / `_invalid_parameter`, `atoi`, `Dvar_StringToInt`, `Dvar_GetInt`, then `IW3Campaign_RevivePlayer+0x2e0`. This is an invalid-argument fast-fail, not proof of a conventional stack buffer overflow. |
| `0xC0000409`, `Parameter[0]=8` — range-check fast-fail | One Nov. 30 WER record at `KisakCOD-MpRuntime.dll+0x0073477f`. No matching dump or symbolized caller was retained; cause unknown. |
| `0xC0000409`, `Parameter[0]=2` — stack-cookie fast-fail | One Nov. 20 WER record at `KisakCOD-MpRuntime.dll+0x0043306a`. No matching dump was retained. This is a separate integrity signal; it does not prove that it caused the later invalid-argument failures. |
| `0xC0000374` — heap corruption | One Nov. 29 WER record reports `ntdll` / `StackHash_e299` and `PCH_C8_FROM_ntdll+0x7890C`. The report has no useful call stack or retained dump, so it cannot identify the earlier corrupting operation or tie it to the fast-fails. |
| `0xC0000005`, six older WER records | Separate access-violation records, including WER parameter 0 value 8. Their referenced temporary dumps are gone; no caller attribution is possible from those reports alone. |
| Prior full dump: `0xC0000005` | `DObjGetTree+0x6` attempted a read from null (`Parameter[0]=0`, `Parameter[1]=0`; `eax=0`, `eip=KisakCOD_MpRuntime!DObjGetTree+6`). Stack: `DObjGetTree → WeaponRunXModelAnims → CG_UpdateViewWeaponAnim → CG_DrawActiveFrame → SCR_UpdateFrame`. Caller state was local client 0, weapon 16 (`m4_grenadier`), registered weapon info but `viewModelDObj=0` and `tree=0`. Player state used `viewmodelIndex=363`, whose `CS_MODELS+363` model configstring was empty. This is distinct from the `0xC0000409` reports. |
| Current ProcDump hang capture | The capture's `0x80000003` is the debugger break context from a hang dump, **not a game exception**. At capture, the main thread was waiting in `NtWaitForSingleObject → Sys_SyncDatabase → DB_SyncXAssets → SV_SpawnServer → SV_MapRestart → Com_Frame`. A database worker was actively decoding delayed images (`Image_LoadDxtc → DB_LoadDelayedImages → DB_LoadXFileInternal → DB_Thread`). CDB recorded 32 thread stacks. The main-thread register snapshot included `eax=0`, `ecx=0x16d0`, `esi=0xffffffff`, `edi=0x4f4`, `eip=ntdll!NtWaitForSingleObject`. The live process later resumed and completed remote command 7. This was a real slow/unresponsive interval, but the dump does not establish a deadlock or memory-corruption cause. |

The reviewed fast-fail and heap-corruption WER archive folders contain `Report.wer` files only. Their records refer to `ProgramData\Microsoft\Windows\WER\Temp\*.tmp.mdmp` attachments, but the checked temporary dump paths are absent. That explains why Event Viewer preserved exception code/parameters while the earlier investigations had no usable context, registers, or stacks. Game Control's current crash report likewise has no native report or minidump and classifies the process as still running. WER records do not establish whether a prior corruption event caused a later termination.

## Capture infrastructure

An external, per-process ProcDump supervisor is attached to PID 28968. It uses the installed x86 ProcDump with `-ma -e -h -t -n 2`, so it can capture full-memory dumps on an unhandled exception, hung window, or process termination without a machine-wide WER/registry setting. The first dump is the 1,907,684,369-byte hang capture at `crash-captures\gameplay-20261201-200553\KisakCOD-Unified.exe_261201_202626.dmp`; one of its two dump slots remains available for a later exception. The matching EXE, MP DLL, and PDBs are beside it, with hashes and launch/session identity. CDB x86 10.0.29680.1004 produced the symbolized analysis file in that folder. A prior isolated sacrificial `FAST_FAIL_INVALID_ARG` exercise and the in-process handler self-test are recorded in `tools\crash_capture\README.md`; the live hang dump also verifies external hang capture. Logs, profile/shared settings, and the final one-view screenshot are preserved in `crash-captures\gameplay-20261201-200553\runtime-context\final-status-20261201-2121`.

The capture helper previously copied session logs only at process exit and omitted the runtime log at the root of the game home. I updated it to snapshot logs/configuration at attach, after each completed dump, and at exit; it now includes the root `unified_runtime.log`. It also stops only its verified ProcDump child when the supervisor is cancelled, leaving the game process running. The updated PowerShell script passes a parser check. The already-running supervisor was started from the earlier script version, so these snapshot/cleanup improvements apply to the next capture session, not PID 28968.

## Changes and ownership findings

- In `CG_UpdateViewWeaponAnim`, the CoD4 campaign path now defers weapon animation if the weapon has no viewmodel DObj. It logs the missing viewmodel once per client/weapon and returns before `WeaponRunXModelAnims` can dereference a null tree. This addresses the demonstrated null-DObj access, but the reason `viewmodelIndex=363` had no model configstring remains unresolved. The current session did not reproduce that exact transition, so the guard is not declared regression-verified.
- Before the change, observer packets advanced after map restart while all three snapshots remained at their pre-restart message/server time, with `ps.clientNum=0` and zeroed origins/weapons. Observer CGame initialization now requires a valid snapshot whose message number matches the observer connection's accepted server sequence and whose `ps.clientNum` matches that server slot. This prevents a stale snapshot from initializing a new observer after a restart. The existing working tree also tears down initialized observer CGame contexts before client-hunk reset and synchronizes renderer work during observer reset.
- When the host reaches campaign `ClientBegin`, retained Bot Warfare test clients in `CS_CONNECTED` are sent a fresh gamestate and explicitly entered into the world. The server-side restart path otherwise retains test clients without a network client's gamestate-ack/enter-world exchange. The current logs did not show the expected re-entry messages, and the single-view image does not prove that all three bots re-entered.
- The revive fast-fail source correction was already present: the BOOL `g_debugDamage` dvar is read through its boolean state instead of the integer/string conversion path. This Release run did not exercise Last Stand/revive, so the corrected revive route still needs a direct regression case.
- No dump implicated actor-pool bounds, collision-tree integrity, script-string allocation, FX handle reuse, or renderer worker use-after-free. The prior FX logs' `FX_ELEM_LIMIT(2048)` warnings are resource drops; reviewed handle stride remains consistent with `HANDLE_SCALE=4`. The current stack is in database image loading, not FX. I made no capacity expansion or warning suppression.

## Validation performed and limits

- Built `KisakCOD-MpRuntime.vcxproj` and `KisakCOD-Unified.vcxproj` as Win32 Release into the existing authoritative output directory. Both builds succeeded.
- Used one unified MP process only, at 1280×720 with the CoD4 retail root and WaW retail asset root. No physical mouse/keyboard control or `SendInput` was used. The persisted profile still has `com_maxfps "30"`.
- The process remained active for about 78 minutes by the final composed capture. After diagnostic dvars were disabled (commands 8–10), Game Control reported Bog B, MP, server/client active, D3D available, and frame counter 139,372; a later status poll advanced to frame 151,744 with command 10 still the last completed command. The composed image at frame 139,362 is one full-screen view, and the game window was foreground. A bounded one-second sample earlier in the run observed 31 frames (about 29.35 fps) and 2.08 GB working set. Server tick time, active actor counts, and per-player team/spawn/position/weapon state are unavailable through this build's diagnostics.
- One `map_restart` was issued. ProcDump captured the database-sync stall; the process later returned to an active Bog B frame and continued running. No access violation, fast-fail, or heap-corruption event was observed during this run. The elapsed foreground time is not a controlled stress test: agent-triggered lifecycle coverage was limited to that single restart, with no repeated bot deletion/recreation, slot reuse, revive, or sustained FX-pressure cycle.
- The final composed screenshot (`capture_000038_frame_00139362.png`) is one full-screen viewport, not four. Bot count and companion view state remain unverified. Do not treat this run as a successful four-player handoff.

## Runtime identities

Authoritative Release directory: `C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release`

| Artifact | SHA-256 |
| --- | --- |
| `KisakCOD-Unified.exe` | `1C48E588B24BB93A6876E2364D8D1C39E89B78480288BB9824EC9ABC0EEF3520` |
| `KisakCOD-Unified.pdb` | `3D3A406D3F3127F709DA31B7CF676B484959A2D519B6AA2792CD0BF3F8B33E60` |
| `KisakCOD-MpRuntime.dll` | `D40616A43EC5CFDCA59993ED73F06E62110B7848D24EF2BE0F50E1F0A25B6732` |
| `KisakCOD-MpRuntime.pdb` | `134F5B665A2B0A29A5BF08AA6D63682374DE240EE519109DFED573D66F7060A3` |

## Next personal gameplay capture

The current monitor is still attached to PID 28968 (ProcDump PID 8040, supervisor PID 11108). Keep it open if continuing this session; it has already used one dump slot for the map-restart hang. For a later session, launch exactly one authoritative Release process, then run this from `pwsh.exe` and keep the PowerShell window open:

```powershell
pwsh.exe -NoProfile -ExecutionPolicy Bypass -File "C:\CODmashup\Sources\JohnShootsgood\tools\crash_capture\Start-KisakCODCrashCapture.ps1" -MapName bog_b -GameHomePath "C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\home" -GameControlSessionId "<Game Control session ID>"
```

Omit `-GameControlSessionId` for a personal launch without a Game Control session. The script refuses multiple unified-game processes or a different executable path. It writes a dated folder under `C:\CODmashup\Recovery\JohnShootsgood\crash-captures`; each full dump may require about 2 GB. To stop capture before exiting the game, press Ctrl+C in the supervisor window; the updated helper saves a final context snapshot and stops only the verified ProcDump process. The game remains running. To analyze a dump, run `Analyze-KisakCODDump.ps1` with its `.dmp` path.

The latest Game Control poll still found the process active on Bog B (frame 151,744); the last composed image at frame 139,362 showed one view. Diagnostic/probe dvars are disabled and the intended split-screen dvar was left untouched. Four-player stability and correct companion views remain unverified.
