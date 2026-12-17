# Unified runtime crash capture

These scripts provide per-process crash capture for the authoritative x86 unified multiplayer Release executable. They make no machine-wide registry, WER, page-heap, or Application Verifier changes.

## Capture a personal gameplay session

Launch the game normally, then attach ProcDump to its exact executable path:

```powershell
pwsh.exe -NoProfile -ExecutionPolicy Bypass -File "C:\CODmashup\Sources\JohnShootsgood\tools\crash_capture\Start-KisakCODCrashCapture.ps1" -MapName bog_b -GameHomePath "C:\path\to\the\active\game\home"
```

For capture from process startup, run the same script with `-WaitForStart` in a PowerShell window, then launch exactly one unified game process. The script refuses multiple same-name processes or an executable outside the configured Release path. It waits up to 120 seconds by default; change that with `-WaitTimeoutSeconds` (10–600).

ProcDump runs hidden and defaults to four full dump slots for unhandled exceptions and process termination. Hung-window capture is off by default so a slow map load cannot consume a slot needed for a later exception; opt in with `-CaptureHangs` only for a test focused on hangs. Set `-DumpCount` from 2 through 8 when a different bounded allowance is needed. The supervisor snapshots the runtime log, console/game logs, configuration and Game Control metadata at attach, after each completed dump, and again at process exit. Each capture directory also contains matching EXE/DLL/PDB copies, SHA-256 hashes, and launch identity. Because `-t` also records normal process termination, a normal game exit can produce a dump too.

To stop capture without stopping the game, create the `STOP_CAPTURE` file at the path printed when the supervisor starts (also recorded as `stopSignalPath` in `capture-session.json`). The supervisor snapshots the final context, stops only its verified ProcDump child, and exits. Pressing Ctrl+C in a visible supervisor window has the same cleanup behavior. A normal game exit saves the at-exit snapshot and stops ProcDump automatically.

The capture script does not synthesize map, gameplay, or companion state. Pass `-MapName` and `-GameControlSessionId` when known. The caller should keep the capture folder and its adjacent `runtime-context` files together.

## Analyze a dump

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "C:\CODmashup\Sources\JohnShootsgood\tools\crash_capture\Analyze-KisakCODDump.ps1" -DumpPath "C:\path\to\capture\KisakCOD-Unified.exe_*.dmp"
```

The analyzer uses the x86 CDB installation, the matching symbols copied beside the dump, and Microsoft's public symbol server for OS/CRT symbols, then writes the exception record, exception context/registers, faulting stack, all thread stacks, and `!analyze -v` output to a text file.

## Verified behavior and limits

The exact ProcDump and CDB versions in this environment captured and symbolized a sacrificial x86 `FAST_FAIL_INVALID_ARG` process. The in-process handler was separately exercised with its existing isolated self-test. These checks validate the capture paths; they do not establish the cause of a real game crash. The helper must be run for each personal session that should be monitored. Windows Error Reporting LocalDumps was not used because Microsoft documents it under HKLM and the current workflow avoids machine-wide changes.
