param(
    [ValidateSet('All', 'Map', 'Devmap', 'Wawmap', 'Wawcollision', 'Wawhost', 'Normal')]
    [string]$Test = 'All',
    [int]$MapTimeoutSeconds = 60,
    [int]$NormalTimeoutSeconds = 30,
    [int]$NormalObserveSeconds = 15
)

$ErrorActionPreference = 'Stop'
$runtimePath = 'C:\CODmashup\Build\KisakCOD-sp\Debug'
$exePath = Join-Path $runtimePath 'KisakCOD-mp.exe'
$homePath = 'C:\CODmashup\Build\KisakCOD-parser-probe\b32-crash'
$profileName = 'Pregga'
$wawPath = 'D:\SteamLibrary\steamapps\common\Call of Duty World at War'
$activeProfilePath = Join-Path $runtimePath 'players\profiles\active.txt'
$baseProfilePath = Join-Path $runtimePath ("players\profiles\{0}" -f $profileName)
$homeProfileConfig = Join-Path $homePath ("players\profiles\{0}\config_mp.cfg" -f $profileName)
$consoleLogPath = Join-Path $homePath 'main\console_mp.log'

foreach ($requiredPath in @($exePath, $activeProfilePath, $baseProfilePath, $homeProfileConfig)) {
    if (-not (Test-Path -LiteralPath $requiredPath)) {
        throw "Required existing test file or directory is missing: $requiredPath"
    }
}
if ((Get-Content -LiteralPath $activeProfilePath -Raw).Trim() -ne $profileName) {
    throw "The existing active profile is not '$profileName'; no profile data was changed."
}
if (-not (Test-Path -LiteralPath $wawPath -PathType Container)) {
    throw "The original World at War install was not found: $wawPath"
}

$existing = Get-CimInstance Win32_Process -Filter "name = 'KisakCOD-mp.exe'" |
    Where-Object { $_.ExecutablePath -eq $exePath }
if ($existing) {
    throw "The permanent KisakCOD MP executable is already running (PID $($existing.ProcessId)); close it before testing."
}

$testNames = if ($Test -eq 'All') { @('Map', 'Devmap', 'Wawmap', 'Wawcollision', 'Wawhost', 'Normal') } else { @($Test) }
$results = [System.Collections.Generic.List[object]]::new()

foreach ($testName in $testNames) {
    $timeoutSeconds = if ($testName -eq 'Normal') { $NormalTimeoutSeconds } else { $MapTimeoutSeconds }
    $launchArgs = '+set logfile 2 +set fs_basepath "' + $runtimePath + '" +set fs_homepath "' + $homePath + '" +set fs_wawpath "' + $wawPath + '"'
    switch ($testName) {
        'Map' { $launchArgs += ' +map mp_crash +quit' }
        'Devmap' { $launchArgs += ' +devmap mp_crash +quit' }
        'Wawmap' { $launchArgs += ' +wawmap mp_castle' }
        'Wawcollision' { $launchArgs += ' +wawcolltest mp_castle' }
        'Wawhost' { $launchArgs += ' +wawhost mp_castle' }
        'Normal' { }
    }

    $beforeLogText = if (Test-Path -LiteralPath $consoleLogPath) {
        [System.IO.File]::ReadAllText($consoleLogPath)
    } else { '' }
    $startInfo = [System.Diagnostics.ProcessStartInfo]::new()
    $startInfo.FileName = $exePath
    $startInfo.Arguments = $launchArgs
    $startInfo.WorkingDirectory = $runtimePath
    $startInfo.UseShellExecute = $true
    $process = [System.Diagnostics.Process]::Start($startInfo)
    if (-not $process) { throw "Windows could not start $exePath for $testName." }

    $expected = switch ($testName) {
        'Map' { 'Map startup complete: mp_crash \(sv_cheats=0\)' }
        'Devmap' { 'Map startup complete: mp_crash \(sv_cheats=1\)' }
        'Wawmap' { 'T4 preview draw submitted: world' }
        'Wawcollision' { 'T4 native CM collision test completed: mp_castle PASS' }
        'Wawhost' { 'T4 IW3 player spawned: entity 0, ps.clientNum 0, gametype dm, connected 2, sessionState 0' }
        'Normal' { "Loaded zone 'localized_common_mp'" }
    }
    $timer = [System.Diagnostics.Stopwatch]::StartNew()
    $processAliveAtMatch = $false
    $observedExpectedAtRuntime = $false
    if ($testName -eq 'Normal') {
        $observation = [System.Diagnostics.Stopwatch]::StartNew()
        while ($observation.Elapsed.TotalSeconds -lt $NormalObserveSeconds -and $timer.Elapsed.TotalSeconds -lt $timeoutSeconds) {
            $process.Refresh()
            if ($process.HasExited) { break }
            Start-Sleep -Milliseconds 250
        }
        $process.Refresh()
        $processAliveAtMatch = -not $process.HasExited
    } else {
        while ($timer.Elapsed.TotalSeconds -lt $timeoutSeconds) {
            $process.Refresh()
            if ($process.HasExited) { break }
            if ($testName -eq 'Wawhost' -and (Test-Path -LiteralPath $consoleLogPath)) {
                try {
                    $liveLogText = [System.IO.File]::ReadAllText($consoleLogPath)
                    if ($liveLogText -ne $beforeLogText) {
                        $liveRunText = if ($beforeLogText.Length -gt 0 -and $liveLogText.StartsWith($beforeLogText, [System.StringComparison]::Ordinal)) {
                            $liveLogText.Substring($beforeLogText.Length)
                        } else {
                            $liveLogText
                        }
                        if ($liveRunText -match $expected) {
                            $observedExpectedAtRuntime = $true
                            $processAliveAtMatch = $true
                            break
                        }
                    }
                } catch [System.IO.IOException] {
                    # The game may be flushing its log while it is being read.
                }
            }
            Start-Sleep -Milliseconds 250
        }
    }

    $process.Refresh()
    $wasAliveBeforeClose = -not $process.HasExited
    if ($wasAliveBeforeClose) {
        [void]$process.CloseMainWindow()
        if (-not $process.WaitForExit(3000)) {
            $process.Kill()
            [void]$process.WaitForExit(3000)
        }
    }
    $timer.Stop()
    $process.Refresh()
    $exitCode = if ($process.HasExited) { $process.ExitCode } else { $null }

    $logText = ''
    if (Test-Path -LiteralPath $consoleLogPath) {
        $allLogText = [System.IO.File]::ReadAllText($consoleLogPath)
        if ($beforeLogText.Length -gt 0 -and $allLogText.StartsWith($beforeLogText, [System.StringComparison]::Ordinal)) {
            $logText = $allLogText.Substring($beforeLogText.Length)
        } else {
            $logText = $allLogText
        }
    }
    $matched = $observedExpectedAtRuntime -or ($logText -match $expected)
    $passed = $matched -and ($testName -ne 'Normal' -or $processAliveAtMatch) `
        -and ($testName -eq 'Normal' -or $exitCode -eq 0)

    $logLines = if ($logText) { @($logText -split "`r?`n" | Where-Object { $_ -match 'Map startup complete|Server:|Loaded zone|T4 install root|OpenAssetTools T4 Zone|GfxWorld arrays|wawmap:|wawcolltest|wawhost|T4 native collision|native CM results|T4 persistent|T4 live|T4 IW3|T4 CoD4|T4 DM|Map session providers|spawn\[|Error|ERROR|failed|FAILED' } | Select-Object -Last 24) } else { @() }
    $results.Add([pscustomobject]@{
        Test = $testName
        Passed = $passed
        DurationSeconds = [Math]::Round($timer.Elapsed.TotalSeconds, 2)
        Executable = $exePath
        WorkingDirectory = $runtimePath
        HomePath = $homePath
        Arguments = $launchArgs
        ExpectedLogMarker = $expected
        ProcessAliveAfterObservation = $processAliveAtMatch
        ProcessExited = $process.HasExited
        CleanupForcedStop = $wasAliveBeforeClose
        ShutdownRequested = ($logText -match 'quitting\.\.\.')
        ExitCodeAfterCleanup = $exitCode
        RelevantLog = @($logLines)
    })
    if (-not $passed) {
        Write-Warning "The $testName startup test did not reach its expected state within $timeoutSeconds seconds."
        break
    }
}

$results | ConvertTo-Json -Depth 5
if (@($results | Where-Object { -not $_.Passed }).Count -gt 0 -or $results.Count -ne $testNames.Count) {
    exit 1
}
exit 0
