param(
    [string]$ExecutablePath = 'C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release\KisakCOD-Unified.exe',
    [string]$RuntimeDirectory = 'C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\app\Release',
    [string]$GameHomePath = 'C:\CODmashup\Build\JohnShootsgood\unified\mp-only-20261122\home',
    [string]$OutputRoot = 'C:\CODmashup\Recovery\JohnShootsgood\crash-captures',
    [string]$MapName = 'unknown',
    [string]$GameControlSessionId = '',
    [ValidateRange(2, 8)]
    [int]$DumpCount = 4,
    [switch]$CaptureHangs,
    [switch]$WaitForStart,
    [ValidateRange(10, 600)]
    [int]$WaitTimeoutSeconds = 120
)

$ErrorActionPreference = 'Stop'

function Get-NormalizedPath([string]$Path) {
    return [IO.Path]::GetFullPath($Path).TrimEnd('\')
}

$expectedExecutable = Get-NormalizedPath $ExecutablePath
$runtimeDirectoryFull = Get-NormalizedPath $RuntimeDirectory
if ($expectedExecutable -ne (Get-NormalizedPath (Join-Path $runtimeDirectoryFull 'KisakCOD-Unified.exe'))) {
    throw 'ExecutablePath must be the KisakCOD-Unified.exe inside RuntimeDirectory so copied symbols match the monitored process.'
}
if ([IO.Path]::GetFileName($expectedExecutable) -ne 'KisakCOD-Unified.exe') {
    throw "Expected the unified multiplayer executable, received: $expectedExecutable"
}
if (-not (Test-Path -LiteralPath $expectedExecutable -PathType Leaf)) {
    throw "Executable not found: $expectedExecutable"
}

. (Join-Path $PSScriptRoot 'Get-KisakImageMachine.ps1')

$imageMachine = Get-KisakImageMachine $expectedExecutable
$procDumpName = switch ($imageMachine) {
    0x014C { 'procdump.exe' }
    0x8664 { 'procdump64.exe' }
    default { throw ('Unsupported image machine 0x{0:X4}: {1}' -f $imageMachine, $expectedExecutable) }
}
$procDumpPath = Join-Path 'C:\CODmashup\BuildTools\Sysinternals\ProcDump' $procDumpName
if (-not (Test-Path -LiteralPath $procDumpPath -PathType Leaf) -or (Get-KisakImageMachine $procDumpPath) -ne $imageMachine) {
    throw "Architecture-matched ProcDump was not found: $procDumpPath"
}

$artifactNames = @(
    'KisakCOD-Unified.exe',
    'KisakCOD-Unified.pdb',
    'KisakCOD-MpRuntime.dll',
    'KisakCOD-MpRuntime.pdb'
)
foreach ($name in $artifactNames) {
    if (-not (Test-Path -LiteralPath (Join-Path $runtimeDirectoryFull $name) -PathType Leaf)) {
        throw "Matching runtime artifact is missing: $(Join-Path $runtimeDirectoryFull $name)"
    }
}

$runtimeImage = Join-Path $runtimeDirectoryFull 'KisakCOD-MpRuntime.dll'
if ((Get-KisakImageMachine $runtimeImage) -ne $imageMachine) {
    throw "Runtime architecture does not match the unified host: $runtimeImage"
}

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$runDirectory = Join-Path $OutputRoot ("gameplay-$stamp")
$stopSignalPath = Join-Path $runDirectory 'STOP_CAPTURE'
$symbolDirectory = Join-Path $runDirectory 'symbols'
New-Item -ItemType Directory -Path $symbolDirectory -Force | Out-Null
foreach ($name in $artifactNames) {
    Copy-Item -LiteralPath (Join-Path $runtimeDirectoryFull $name) -Destination $symbolDirectory
}

$hashLines = foreach ($name in $artifactNames) {
    $artifactPath = Join-Path $symbolDirectory $name
    $hash = Get-FileHash -LiteralPath $artifactPath -Algorithm SHA256
    '{0}  {1}' -f $hash.Hash, $name
}
$hashLines | Set-Content -LiteralPath (Join-Path $runDirectory 'binary-sha256.txt') -Encoding ascii

$contextCandidates = @(
    (Join-Path $GameHomePath 'unified_runtime.log'),
    (Join-Path $GameHomePath 'mp\unified_runtime.log'),
    (Join-Path $GameHomePath 'mp\mods\iw3_campaign_coop\console_mp.log'),
    (Join-Path $GameHomePath 'mp\mods\iw3_campaign_coop\games_mp.log'),
    (Join-Path $GameHomePath 'mp\mods\iw3_bot_warfare_kisak\console_mp.log'),
    (Join-Path $GameHomePath 'mp\mp\players\profiles\Pregga\config_mp.cfg'),
    (Join-Path $GameHomePath 'mp\players\profiles\Pregga\config_mp.cfg')
)
if ($GameControlSessionId) {
    $controlSessionDirectory = Join-Path 'C:\CODmashup\Build\JohnShootsgood\mcp-sessions' $GameControlSessionId
    $contextCandidates += @(
        (Join-Path $controlSessionDirectory 'home\unified_runtime.log'),
        (Join-Path $controlSessionDirectory 'exit_report.json'),
        (Join-Path $controlSessionDirectory 'session_manifest.json')
    )
}
$copiedContext = @()
$contextCaptureErrors = @()
$contextDirectory = Join-Path $runDirectory 'runtime-context'
function Save-RuntimeContext([string]$SnapshotName) {
    $snapshotDirectory = Join-Path $contextDirectory $SnapshotName
    New-Item -ItemType Directory -Path $snapshotDirectory -Force | Out-Null
    $savedFiles = @()
    foreach ($candidate in $contextCandidates) {
        if (Test-Path -LiteralPath $candidate -PathType Leaf) {
            $destinationName = '{0}-{1}' -f $savedFiles.Count, [IO.Path]::GetFileName($candidate)
            Copy-Item -LiteralPath $candidate -Destination (Join-Path $snapshotDirectory $destinationName) -Force
            $savedFiles += [pscustomobject]@{
                source = $candidate
                snapshot = $SnapshotName
                copy = $destinationName
                capturedAtLocal = (Get-Date).ToString('o')
            }
        }
    }
    return $savedFiles
}

$process = $null
$deadline = (Get-Date).AddSeconds($WaitTimeoutSeconds)
do {
    $sameNameProcesses = @(Get-CimInstance Win32_Process -Filter "Name = 'KisakCOD-Unified.exe'")
    if ($sameNameProcesses.Count -gt 1) {
        throw "Found $($sameNameProcesses.Count) unified game processes; capture refused to avoid attaching ambiguously."
    }
    if ($sameNameProcesses.Count -eq 1) {
        if (-not $sameNameProcesses[0].ExecutablePath) {
            if ($WaitForStart -and (Get-Date) -lt $deadline) {
                Start-Sleep -Milliseconds 400
                continue
            }
            throw 'Windows has not exposed the running process path yet. Retry after the game window is initialized.'
        }
        $actualPath = Get-NormalizedPath $sameNameProcesses[0].ExecutablePath
        if ($actualPath -ne $expectedExecutable) {
            throw "The running process is not the authoritative Release binary. Expected $expectedExecutable; found $actualPath"
        }
        $process = $sameNameProcesses[0]
        break
    }
    if (-not $WaitForStart) {
        throw 'No running unified game process found. Launch the game first, or use -WaitForStart before launching exactly one game.'
    }
    if ((Get-Date) -ge $deadline) {
        throw "Timed out after $WaitTimeoutSeconds seconds waiting for the authoritative game executable."
    }
    Start-Sleep -Milliseconds 400
} while ($true)

try {
    $copiedContext = @(Save-RuntimeContext 'at-attach')
} catch {
    $contextCaptureErrors += "at-attach: $($_.Exception.Message)"
}

$dumpModes = @('full memory', 'unhandled exceptions', 'process termination')
if ($CaptureHangs) {
    $dumpModes += 'hung window'
}
$metadata = [ordered]@{
    captureSessionId = [guid]::NewGuid().ToString()
    startedAtLocal = (Get-Date).ToString('o')
    map = $MapName
    gameControlSessionId = $GameControlSessionId
    processId = [int]$process.ProcessId
    executablePath = $expectedExecutable
    commandLine = $process.CommandLine
    gameHomePath = $GameHomePath
    artifactsCopiedTo = $symbolDirectory
    contextFiles = $copiedContext
    contextCaptureErrors = $contextCaptureErrors
    procDumpPath = $procDumpPath
    procDumpPid = $null
    procDumpArguments = $null
    dumpCount = $DumpCount
    dumpModes = $dumpModes
    stopSignalPath = $stopSignalPath
}
$metadataPath = Join-Path $runDirectory 'capture-session.json'
$metadata | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $metadataPath -Encoding utf8

$stdoutPath = Join-Path $runDirectory 'procdump.stdout.txt'
$stderrPath = Join-Path $runDirectory 'procdump.stderr.txt'
$arguments = @('-accepteula', '-nobanner', '-ma', '-e')
if ($CaptureHangs) {
    $arguments += '-h'
}
$arguments += @('-t', '-n', [string]$DumpCount, [string]$process.ProcessId, ('"{0}"' -f $runDirectory))
$monitor = Start-Process -FilePath $procDumpPath -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdoutPath -RedirectStandardError $stderrPath
Start-Sleep -Seconds 2
if ($monitor.HasExited) {
    $out = if (Test-Path -LiteralPath $stdoutPath) { Get-Content -LiteralPath $stdoutPath -Raw } else { '' }
    $err = if (Test-Path -LiteralPath $stderrPath) { Get-Content -LiteralPath $stderrPath -Raw } else { '' }
    throw "ProcDump exited before attaching. stdout=$out stderr=$err"
}

$metadata.procDumpPid = $monitor.Id
$metadata.procDumpArguments = $arguments
$metadata.attachedAtLocal = (Get-Date).ToString('o')
$metadata | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $metadataPath -Encoding utf8
Write-Output "Capture active for PID $($process.ProcessId). ProcDump PID $($monitor.Id)."
Write-Output "Capture folder: $runDirectory"
Write-Output "Up to $DumpCount full dumps for unhandled exceptions and process termination."
if ($CaptureHangs) {
    Write-Output 'Hung-window capture is enabled.'
} else {
    Write-Output 'Hung-window capture is disabled to preserve dump slots for real failures.'
}
Write-Output "To stop capture without stopping the game, create this file: $stopSignalPath"
Write-Output 'Capture supervisor will copy final runtime logs when the game exits.'

$target = $null
$processExited = $false
$stopRequested = $false
$lastCompletedDump = 0
try {
    $target = [Diagnostics.Process]::GetProcessById([int]$process.ProcessId)
    while (-not $processExited -and -not $stopRequested) {
        if (Test-Path -LiteralPath $stopSignalPath -PathType Leaf) {
            $stopRequested = $true
            break
        }
        try {
            $target.Refresh()
            $processExited = $target.HasExited
        } catch [ArgumentException] {
            $processExited = $true
        }

        if (Test-Path -LiteralPath $stdoutPath -PathType Leaf) {
            try {
                # ProcDump's redirected stdout can be UTF-16LE without a BOM.
                # Removing NULs also handles when PowerShell reads that as UTF-8.
                $procDumpOutput = [IO.File]::ReadAllText($stdoutPath).Replace([string][char]0, '')
                foreach ($match in [regex]::Matches($procDumpOutput, '(?im)Dump\s+(\d+)\s+complete:')) {
                    $completedDump = [int]$match.Groups[1].Value
                    if ($completedDump -le $lastCompletedDump) {
                        continue
                    }
                    $lastCompletedDump = $completedDump
                    try {
                        $copiedContext += @(Save-RuntimeContext ("after-dump-{0}" -f $completedDump))
                    } catch {
                        $contextCaptureErrors += "after-dump-$completedDump`: $($_.Exception.Message)"
                    }
                    $metadata.contextFiles = $copiedContext
                    $metadata.contextCaptureErrors = $contextCaptureErrors
                    $metadata | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $metadataPath -Encoding utf8
                }
            } catch {
                $contextCaptureErrors += "ProcDump output polling: $($_.Exception.Message)"
            }
        }

        if (-not $processExited) {
            Start-Sleep -Milliseconds 1000
        }
    }
} catch [ArgumentException] {
    # The game can exit between the ProcDump attach check and this wait.
    $processExited = $true
} finally {
    if (-not $processExited) {
        try {
            $copiedContext += @(Save-RuntimeContext 'at-cancel')
        } catch {
            $contextCaptureErrors += "at-cancel: $($_.Exception.Message)"
        }
        $monitorProcess = Get-CimInstance Win32_Process -Filter "ProcessId = $($monitor.Id)" -ErrorAction SilentlyContinue
        if ($monitorProcess -and $monitorProcess.ExecutablePath -and (Get-NormalizedPath $monitorProcess.ExecutablePath) -eq (Get-NormalizedPath $procDumpPath)) {
            Stop-Process -Id $monitor.Id -Force
            $metadata.finalProcDumpPidState = 'stopped-without-stopping-game'
        } else {
            $metadata.finalProcDumpPidState = 'exited-before-supervisor'
        }
        $metadata.captureSupervisorStoppedAtLocal = (Get-Date).ToString('o')
        $metadata.contextFiles = $copiedContext
        $metadata.contextCaptureErrors = $contextCaptureErrors
        $metadata.captureStopRequested = $stopRequested
        $metadata | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $metadataPath -Encoding utf8
    }
}
if (-not $processExited) {
    Write-Output "Capture stopped. Game process $($process.ProcessId) remains running."
    return
}
try {
    Wait-Process -Id $monitor.Id -Timeout 60 -ErrorAction Stop
} catch {
    # The target may have ended before ProcDump finished flushing its dump.
}
try {
    $copiedContext += @(Save-RuntimeContext 'at-exit')
} catch {
    $contextCaptureErrors += "at-exit: $($_.Exception.Message)"
}
$metadata.observedProcessExitAtLocal = (Get-Date).ToString('o')
if ($target) {
    $metadata.processExitCode = $target.ExitCode
}
$monitorProcess = Get-CimInstance Win32_Process -Filter "ProcessId = $($monitor.Id)" -ErrorAction SilentlyContinue
if ($monitorProcess -and $monitorProcess.ExecutablePath -and (Get-NormalizedPath $monitorProcess.ExecutablePath) -eq (Get-NormalizedPath $procDumpPath)) {
    Stop-Process -Id $monitor.Id -Force
    $metadata.finalProcDumpPidState = 'stopped-after-game-exit'
} else {
    $metadata.finalProcDumpPidState = 'exited'
}
$metadata.contextFiles = $copiedContext
$metadata.contextCaptureErrors = $contextCaptureErrors
$metadata | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $metadataPath -Encoding utf8
Write-Output "Game process ended. Final logs and configuration copied to: $contextDirectory"
