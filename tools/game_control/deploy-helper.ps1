param(
    [switch]$InstallStableHost,
    [ValidateRange(0, 3600)]
    [int]$WaitForUnlockSeconds = 0
)

$ErrorActionPreference = 'Stop'
$projectFile = Join-Path $PSScriptRoot 'JohnShootsgood.GameControl.csproj'
$hostProjectFile = Join-Path $PSScriptRoot 'host\JohnShootsgood.GameControl.Host.csproj'
$activeDirectory = 'C:\CODmashup\Build\JohnShootsgood\game-control\bin\net10.0'
$activeDll = Join-Path $activeDirectory 'JohnShootsgood.GameControl.dll'
$hostModeFile = Join-Path $activeDirectory 'host-mode.json'
$activeWorkerFile = Join-Path $activeDirectory 'active-worker.json'
$workerRoot = Join-Path $activeDirectory 'worker-versions'
$registrationName = 'johnshootsgood-game-control'
$stageRoot = Join-Path $env:TEMP ('jsg-game-control-deploy-' + [guid]::NewGuid().ToString('N'))
$version = [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssfffZ') + '-' + [guid]::NewGuid().ToString('N').Substring(0, 8)
$versionDirectory = Join-Path $workerRoot $version
$deploymentCommitted = $false

if (-not (Test-Path -LiteralPath $projectFile -PathType Leaf)) { throw "Game Control worker project not found: $projectFile" }
if (-not (Test-Path -LiteralPath $activeDll -PathType Leaf)) { throw "Registered helper DLL not found: $activeDll" }
$registration = (& codex mcp get $registrationName 2>&1 | Out-String)
if ($LASTEXITCODE -ne 0 -or $registration -notmatch [regex]::Escape($activeDll)) {
    throw "The current '$registrationName' registration does not point to '$activeDll'. No files were changed."
}

if (-not $InstallStableHost -and -not (Test-Path -LiteralPath $hostModeFile -PathType Leaf)) {
    throw "The stable host has not been installed. Close Codex Desktop completely, then run: powershell -NoProfile -ExecutionPolicy Bypass -File `"$PSScriptRoot\deploy-helper.ps1`" -InstallStableHost. After Codex reopens, ordinary deployments use this script without closing Codex."
}

if ($InstallStableHost) {
    if (-not (Test-Path -LiteralPath $hostProjectFile -PathType Leaf)) { throw "Stable host project not found: $hostProjectFile" }
    $deadline = [DateTime]::UtcNow.AddSeconds($WaitForUnlockSeconds)
    while ($true) {
        $holders = @(Get-CimInstance Win32_Process | Where-Object {
            $_.Name -eq 'dotnet.exe' -and $_.CommandLine -like ('*' + $activeDll + '*')
        })
        $exclusive = $null
        $unlocked = $false
        try {
            $exclusive = [System.IO.File]::Open($activeDll, [System.IO.FileMode]::Open,
                [System.IO.FileAccess]::ReadWrite, [System.IO.FileShare]::None)
            $unlocked = $true
        } catch [System.IO.IOException] { $unlocked = $false }
        finally { if ($null -ne $exclusive) { $exclusive.Dispose() } }
        if ($holders.Count -eq 0 -and $unlocked) { break }
        if ([DateTime]::UtcNow -ge $deadline) {
            $pids = ($holders | ForEach-Object { $_.ProcessId }) -join ', '
            throw "One-time host installation needs the registered DLL released. Close Codex Desktop completely, then rerun with -InstallStableHost. Current holder PID(s): $pids. No active helper was stopped."
        }
        Start-Sleep -Seconds 2
    }
}

try {
    New-Item -ItemType Directory -Path $stageRoot, $workerRoot, $versionDirectory -Force | Out-Null
    & dotnet build $projectFile --configuration Release --output $versionDirectory --nologo --verbosity minimal
    if ($LASTEXITCODE -ne 0) { throw "Game Control worker build failed with exit code $LASTEXITCODE." }
    $workerDll = Join-Path $versionDirectory 'JohnShootsgood.GameControl.Worker.dll'
    if (-not (Test-Path -LiteralPath $workerDll -PathType Leaf) -or
        -not (Test-Path -LiteralPath (Join-Path $versionDirectory 'JohnShootsgood.GameControl.Worker.runtimeconfig.json') -PathType Leaf)) {
        throw 'The worker build did not produce its DLL and runtime configuration.'
    }

    if ($InstallStableHost) {
        $hostStage = Join-Path $stageRoot 'host'
        New-Item -ItemType Directory -Path $hostStage | Out-Null
        & dotnet build $hostProjectFile --configuration Release --output $hostStage --nologo --verbosity minimal
        if ($LASTEXITCODE -ne 0) { throw "Stable Game Control host build failed with exit code $LASTEXITCODE." }
        foreach ($required in @('JohnShootsgood.GameControl.dll', 'JohnShootsgood.GameControl.deps.json', 'JohnShootsgood.GameControl.runtimeconfig.json')) {
            if (-not (Test-Path -LiteralPath (Join-Path $hostStage $required) -PathType Leaf)) { throw "Stable host output is missing $required." }
        }

        $oldHost = Join-Path $stageRoot 'old-host'
        New-Item -ItemType Directory -Path $oldHost | Out-Null
        foreach ($name in @('JohnShootsgood.GameControl.dll', 'JohnShootsgood.GameControl.pdb', 'JohnShootsgood.GameControl.exe', 'JohnShootsgood.GameControl.deps.json', 'JohnShootsgood.GameControl.runtimeconfig.json')) {
            $existing = Join-Path $activeDirectory $name
            if (Test-Path -LiteralPath $existing -PathType Leaf) { Copy-Item -LiteralPath $existing -Destination (Join-Path $oldHost $name) }
        }
        foreach ($path in @($activeWorkerFile, $hostModeFile)) {
            if (Test-Path -LiteralPath $path -PathType Leaf) { Copy-Item -LiteralPath $path -Destination (Join-Path $oldHost (Split-Path -Leaf $path)) }
        }
        $hostFiles = @('JohnShootsgood.GameControl.dll', 'JohnShootsgood.GameControl.pdb', 'JohnShootsgood.GameControl.exe', 'JohnShootsgood.GameControl.deps.json', 'JohnShootsgood.GameControl.runtimeconfig.json')
        try {
            foreach ($name in $hostFiles) {
                $source = Join-Path $hostStage $name
                if (Test-Path -LiteralPath $source -PathType Leaf) { Copy-Item -LiteralPath $source -Destination (Join-Path $activeDirectory $name) -Force }
                elseif (Test-Path -LiteralPath (Join-Path $activeDirectory $name) -PathType Leaf) { Remove-Item -LiteralPath (Join-Path $activeDirectory $name) -Force }
            }
            $pointer = @{ version = $version; deployedAtUtc = [DateTime]::UtcNow.ToString('o') } | ConvertTo-Json -Compress
            $pointerTemp = "$activeWorkerFile.tmp"
            [System.IO.File]::WriteAllText($pointerTemp, $pointer, [System.Text.UTF8Encoding]::new($false))
            if (Test-Path -LiteralPath $activeWorkerFile -PathType Leaf) {
                $pointerBackup = "$activeWorkerFile.$([guid]::NewGuid().ToString('N')).bak"
                [System.IO.File]::Replace($pointerTemp, $activeWorkerFile, $pointerBackup)
                Remove-Item -LiteralPath $pointerBackup -Force
            }
            else { Move-Item -LiteralPath $pointerTemp -Destination $activeWorkerFile }
            $mode = @{ architecture = 'stable-stdio-host/versioned-worker'; installedAtUtc = [DateTime]::UtcNow.ToString('o') } | ConvertTo-Json -Compress
            [System.IO.File]::WriteAllText($hostModeFile, $mode, [System.Text.UTF8Encoding]::new($false))
            $deploymentCommitted = $true
        } catch {
            foreach ($name in $hostFiles) {
                $backup = Join-Path $oldHost $name
                $target = Join-Path $activeDirectory $name
                if (Test-Path -LiteralPath $backup -PathType Leaf) { Copy-Item -LiteralPath $backup -Destination $target -Force }
            }
            foreach ($name in @('active-worker.json', 'host-mode.json')) {
                $backup = Join-Path $oldHost $name
                $target = Join-Path $activeDirectory $name
                if (Test-Path -LiteralPath $backup -PathType Leaf) { Copy-Item -LiteralPath $backup -Destination $target -Force }
                elseif (Test-Path -LiteralPath $target -PathType Leaf) { Remove-Item -LiteralPath $target -Force }
            }
            throw
        }

        # Remove the old in-place worker's copied SDK dependencies after commit.
        # The stable host uses framework dependencies; implementation dependencies
        # stay within worker version directories.
        Get-ChildItem -LiteralPath $activeDirectory -File | Where-Object {
            $_.Extension -in @('.dll', '.pdb') -and $_.Name -notin @('JohnShootsgood.GameControl.dll', 'JohnShootsgood.GameControl.pdb')
        } | Remove-Item -Force -ErrorAction SilentlyContinue
    } else {
        $pointer = @{ version = $version; deployedAtUtc = [DateTime]::UtcNow.ToString('o') } | ConvertTo-Json -Compress
        $pointerTemp = "$activeWorkerFile.tmp"
        [System.IO.File]::WriteAllText($pointerTemp, $pointer, [System.Text.UTF8Encoding]::new($false))
        if (Test-Path -LiteralPath $activeWorkerFile -PathType Leaf) {
            $pointerBackup = "$activeWorkerFile.$([guid]::NewGuid().ToString('N')).bak"
            [System.IO.File]::Replace($pointerTemp, $activeWorkerFile, $pointerBackup)
            Remove-Item -LiteralPath $pointerBackup -Force
        }
        else { Move-Item -LiteralPath $pointerTemp -Destination $activeWorkerFile }
        $deploymentCommitted = $true
    }

    # Keep the active, currently loaded, and immediately previous implementation.
    # A worker may remain loaded through several deployments until the next MCP call.
    $keepVersions = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    [void]$keepVersions.Add($version)
    if (Test-Path -LiteralPath $activeWorkerFile -PathType Leaf) {
        $activeVersion = (Get-Content -LiteralPath $activeWorkerFile -Raw | ConvertFrom-Json).version
        if ($activeVersion) { [void]$keepVersions.Add([string]$activeVersion) }
    }
    $loadedFile = Join-Path $activeDirectory 'loaded-worker.json'
    if (Test-Path -LiteralPath $loadedFile -PathType Leaf) {
        $loadedVersion = (Get-Content -LiteralPath $loadedFile -Raw | ConvertFrom-Json).version
        if ($loadedVersion) { [void]$keepVersions.Add([string]$loadedVersion) }
    }
    $previous = Get-ChildItem -LiteralPath $workerRoot -Directory | Where-Object { -not $keepVersions.Contains($_.Name) } | Sort-Object Name -Descending | Select-Object -First 1
    if ($previous) { [void]$keepVersions.Add($previous.Name) }
    foreach ($directory in Get-ChildItem -LiteralPath $workerRoot -Directory) {
        if (-not $keepVersions.Contains($directory.Name)) {
            $resolved = [System.IO.Path]::GetFullPath($directory.FullName)
            $expectedRoot = [System.IO.Path]::GetFullPath($workerRoot).TrimEnd('\') + '\'
            if ($resolved.StartsWith($expectedRoot, [StringComparison]::OrdinalIgnoreCase)) {
                Remove-Item -LiteralPath $resolved -Recurse -Force -ErrorAction SilentlyContinue
            }
        }
    }

    [pscustomobject]@{
        WorkerVersion = $version
        WorkerDll = $workerDll
        StableHostInstalled = [bool]$InstallStableHost
        CodexRegistration = $registrationName
        NextStep = if ($InstallStableHost) { 'Reopen Codex Desktop once. Later updates use deploy-helper.ps1 with no Codex restart.' } else { 'The registered host will reload this worker before its next MCP request.' }
    } | Format-List
} finally {
    if (-not $deploymentCommitted -and (Test-Path -LiteralPath $versionDirectory -PathType Container)) {
        $resolvedVersion = [System.IO.Path]::GetFullPath($versionDirectory)
        $resolvedWorkers = [System.IO.Path]::GetFullPath($workerRoot).TrimEnd('\') + '\'
        if ($resolvedVersion.StartsWith($resolvedWorkers, [StringComparison]::OrdinalIgnoreCase)) {
            Remove-Item -LiteralPath $resolvedVersion -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
    $tempRoot = [System.IO.Path]::GetFullPath($env:TEMP).TrimEnd('\') + '\'
    $resolvedStage = [System.IO.Path]::GetFullPath($stageRoot)
    if ($resolvedStage.StartsWith($tempRoot, [StringComparison]::OrdinalIgnoreCase) -and
        (Split-Path -Leaf $resolvedStage).StartsWith('jsg-game-control-deploy-', [StringComparison]::Ordinal)) {
        Remove-Item -LiteralPath $resolvedStage -Recurse -Force -ErrorAction SilentlyContinue
    }
}
