[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidateRange(1, 999999)]
    [int]$ProcessId,

    [ValidateSet('off', 'on')]
    [string[]]$Modes = @('off', 'on'),

    [ValidateRange(1, 20)]
    [int]$ManualRestartsPerMode = 5,

    [ValidateRange(15, 180)]
    [int]$ReleaseTimeoutSeconds = 90,

    [ValidateRange(10, 180)]
    [int]$FiringTimeoutSeconds = 120,

    [switch]$ToggleModeBetweenRestarts,

    [string]$ExpectedWeaponName = '',

    [string]$LogPath = 'C:\CODmashup\Runtime\JohnShootsgood\home\mp\mods\iw3_bot_warfare_kisak\console_mp.log',

    [string]$ArtifactDirectory = 'C:\CODmashup\Research\CampaignPlayerAutomation\weapon-restart-regression'
)

$ErrorActionPreference = 'Stop'
$gameControl = 'C:\CODmashup\Sources\JohnShootsgood\tools\game_control\game-control.ps1'
$runId = [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssZ')
$runDirectory = Join-Path $ArtifactDirectory $runId
New-Item -ItemType Directory -Path $runDirectory -Force | Out-Null
$results = [System.Collections.Generic.List[object]]::new()

function Invoke-GameControl([string[]]$Arguments) {
    $output = & $gameControl @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "Game Control failed ($LASTEXITCODE): $($Arguments -join ' ')`n$($output -join "`n")"
    }
    $jsonLine = $output | Where-Object { $_ -match '^\s*\{.*\}\s*$' } | Select-Object -First 1
    if (-not $jsonLine) { throw "Game Control returned no JSON: $($Arguments -join ' ')`n$($output -join "`n")" }
    $json = $jsonLine | ConvertFrom-Json
    if ($json.error) {
        throw "Game Control rejected '$($Arguments -join ' ')': $($json.error)"
    }
    return $json
}

function Invoke-EngineCommand([string]$Command) {
    Invoke-GameControl @('command', '--pid', "$ProcessId", '--command', $Command, '--wait')
}

function Get-RecentLogLines {
    if (-not (Test-Path -LiteralPath $LogPath -PathType Leaf)) {
        throw "Campaign log is unavailable: $LogPath"
    }
    @(Get-Content -LiteralPath $LogPath)
}

function Get-LatestSnapshot {
    $lines = Get-RecentLogLines
    $server = $lines | Where-Object { $_ -match '^Campaign bot snapshot:' } | Select-Object -Last 1
    $client = $lines | Where-Object { $_ -match '^Campaign client weapon snapshot:' } | Select-Object -Last 1
    $owned = @($lines | Where-Object { $_ -match '^Campaign server owned weapon:' })
    $script = $lines | Where-Object { $_ -match '^Campaign script snapshot:' } | Select-Object -Last 1
    if (-not $server -or -not $client) { return $null }
    [PSCustomObject]@{ Server = $server; Client = $client; Owned = $owned; Script = $script; Lines = $lines }
}

function Get-Field([string]$Line, [string]$Name) {
    $match = [regex]::Match($Line, "(?:^|\s)$([regex]::Escape($Name))=([^\s]+)")
    if (-not $match.Success) { return $null }
    return ($match.Groups[1].Value -split '/')[0]
}

function Wait-ForReleasedEquippedWeapon([string]$Mode, [int]$Attempt) {
    $deadline = [DateTime]::UtcNow.AddSeconds($ReleaseTimeoutSeconds)
    while ([DateTime]::UtcNow -lt $deadline) {
        Invoke-EngineCommand 'jsg_campaign_bot_snapshot' | Out-Null
        Start-Sleep -Milliseconds 1100
        $sample = Get-LatestSnapshot
        if (-not $sample) { continue }

        $scriptReady = $sample.Script -match 'loadoutComplete=1'
        $released = (Get-Field $sample.Server 'movementReleased') -eq '1'
        $switchAllowed = (Get-Field $sample.Server 'weaponSelectionAllowed') -eq '1'
        $serverWeapon = [int](Get-Field $sample.Server 'weapon')
        $selection = [int](Get-Field $sample.Client 'selection')
        $snapshot = [int](Get-Field $sample.Client 'snapshot')
        $predicted = [int](Get-Field $sample.Client 'predicted')
        $viewmodel = [int](Get-Field $sample.Client 'viewmodel')
        $botMode = [int](Get-Field $sample.Server 'bot_mode')
        $desiredMode = if ($Mode -eq 'on') { 1 } else { 0 }
        $requestStillPending = (Get-Field $sample.Server 'pendingSelection') -eq '1'

        if (-not $scriptReady -or -not $released -or -not $switchAllowed -or $botMode -ne $desiredMode) {
            continue
        }

        $authoredWeaponMatch = [regex]::Match($sample.Script, 'scriptWeapon=([^\s]+)')
        if (-not $authoredWeaponMatch.Success -or $authoredWeaponMatch.Groups[1].Value -eq 'none') { continue }
        $authoredWeaponName = $authoredWeaponMatch.Groups[1].Value
        if ($ExpectedWeaponName -and $authoredWeaponName -ne $ExpectedWeaponName) { continue }
        if (-not $ExpectedWeaponName) { $ExpectedWeaponName = $authoredWeaponName }
        $ownedExpected = $sample.Owned | Where-Object { $_ -match "name=$([regex]::Escape($ExpectedWeaponName))(\s|$)" } | Select-Object -Last 1
        if (-not $ownedExpected) { continue }
        $ownedIndexMatch = [regex]::Match($ownedExpected, 'index=(\d+)')
        if (-not $ownedIndexMatch.Success) { continue }
        $expectedIndex = [int]$ownedIndexMatch.Groups[1].Value

        $converged = ($serverWeapon -eq $expectedIndex) -and ($selection -eq $expectedIndex) -and
            ($snapshot -eq $expectedIndex) -and ($predicted -eq $expectedIndex) -and
            ($viewmodel -gt 0) -and (-not $requestStillPending)
        if ($converged) {
            return [PSCustomObject]@{
                Mode = $Mode; Attempt = $Attempt; Weapon = $ExpectedWeaponName; WeaponIndex = $expectedIndex
                Server = $sample.Server; Client = $sample.Client; OwnedWeapons = $sample.Owned
                Script = $sample.Script; LogLines = $sample.Lines
            }
        }
    }
    $last = Get-LatestSnapshot
    throw "Restart $Attempt in Bot Mode $Mode did not converge to the authored equipped weapon before the timeout.`nServer=$($last.Server)`nClient=$($last.Client)`nScript=$($last.Script)"
}

function Assert-Firing([object]$Snapshot, [string]$Mode, [int]$Attempt, [int]$TimeoutSeconds) {
    $expectedIndex = [int]$Snapshot.WeaponIndex
    $clipBefore = [int](Get-Field $Snapshot.Server 'clip')
    if ($clipBefore -lt 0) { throw "Restart $Attempt in Bot Mode $Mode was not in a weapon-ready state before the firing assertion." }
    if ($Mode -eq 'off') { Invoke-EngineCommand 'jsg_input attack 350' | Out-Null }
    $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    while ([DateTime]::UtcNow -lt $deadline) {
        Invoke-EngineCommand 'jsg_campaign_bot_snapshot' | Out-Null
        Start-Sleep -Milliseconds 1100
        $after = Get-LatestSnapshot
        if (-not $after) { continue }
        $clipValue = Get-Field $after.Server 'clip'
        $weaponValue = Get-Field $after.Server 'weapon'
        if ($null -eq $clipValue -or $null -eq $weaponValue) { continue }
        $clipAfter = [int]$clipValue
        $serverWeapon = [int]$weaponValue
        if ($serverWeapon -eq $expectedIndex -and $clipAfter -ge 0 -and $clipAfter -lt $clipBefore) {
            return [PSCustomObject]@{ ClipBefore = $clipBefore; ClipAfter = $clipAfter; Server = $after.Server; Client = $after.Client }
        }
    }
    $after = Get-LatestSnapshot
    throw "Restart $Attempt in Bot Mode $Mode did not consume authored weapon ammunition within $TimeoutSeconds seconds. Last server=$($after.Server) Client=$($after.Client)"
}
$identity = Invoke-GameControl @('identity', '--pid', "$ProcessId")
if (-not $identity.runtimeLoaded -or $identity.activeRuntimePath -notmatch 'KisakCOD-MpRuntime\.dll$') {
    throw 'The process is not using the loaded unified AMD64 MP runtime.'
}
Invoke-EngineCommand 'developer 1' | Out-Null
Invoke-EngineCommand 'iw3_campaignIntroDiagnostics 1' | Out-Null
Invoke-EngineCommand 'iw3_campaign_bot_warfare_debug 1' | Out-Null

foreach ($mode in $Modes) {
    Invoke-EngineCommand "jsg_campaign_bot_mode $mode" | Out-Null
    $first = Wait-ForReleasedEquippedWeapon $mode 0
    $initialFire = Assert-Firing $first $mode 0 $FiringTimeoutSeconds
    $results.Add([PSCustomObject]@{ Kind = 'baseline'; Mode = $mode; Weapon = $first.Weapon; WeaponIndex = $first.WeaponIndex; Fire = $initialFire })

    for ($attempt = 1; $attempt -le $ManualRestartsPerMode; $attempt++) {
        $attemptMode = $mode
        if ($ToggleModeBetweenRestarts) {
            $attemptMode = if ($mode -eq 'on') { 'off' } else { 'on' }
            if (($attempt % 2) -eq 0) { $attemptMode = $mode }
            Invoke-EngineCommand "jsg_campaign_bot_mode $attemptMode" | Out-Null
        }
        Invoke-EngineCommand 'fast_restart' | Out-Null
        $verified = Wait-ForReleasedEquippedWeapon $attemptMode $attempt
        $fire = Assert-Firing $verified $attemptMode $attempt $FiringTimeoutSeconds
        $capture = Join-Path $runDirectory ("{0}-restart-{1:D2}.png" -f $attemptMode, $attempt)
        Invoke-GameControl @('capture', '--pid', "$ProcessId", '--out', $capture) | Out-Null
        if (-not (Test-Path -LiteralPath $capture -PathType Leaf) -or (Get-Item -LiteralPath $capture).Length -lt 1024) {
            throw "Final frame capture missing or incomplete after $attemptMode restart $attempt."
        }
        $results.Add([PSCustomObject]@{ Kind = 'manual_restart'; Mode = $attemptMode; Attempt = $attempt; Weapon = $verified.Weapon; WeaponIndex = $verified.WeaponIndex; Fire = $fire; Capture = $capture; Server = $verified.Server; Client = $verified.Client })
    }
}

$report = [PSCustomObject]@{
    CreatedUtc = [DateTime]::UtcNow.ToString('o')
    ProcessId = $ProcessId
    RuntimePath = $identity.activeRuntimePath
    RuntimeSha256 = $identity.runtimeFileSha256
    ExecutableSha256 = $identity.executableSha256
    ManualRestartsPerMode = $ManualRestartsPerMode
    ToggleModeBetweenRestarts = [bool]$ToggleModeBetweenRestarts
    Results = $results
}
$reportPath = Join-Path $runDirectory 'weapon-restart-regression.json'
$report | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $reportPath -Encoding utf8
Write-Output ($report | ConvertTo-Json -Depth 8)
Write-Output "ReportPath=$reportPath"
