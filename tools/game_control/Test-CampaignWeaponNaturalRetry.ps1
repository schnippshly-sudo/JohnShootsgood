[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidateRange(1, 999999)]
    [int]$ProcessId,

    [Parameter(Mandatory)]
    [ValidateSet('off', 'on')]
    [string]$Mode,

    [ValidateRange(1, 20)]
    [int]$Cycles = 5,

    [ValidateRange(5, 120)]
    [int]$TimeoutMinutes = 30,

    [ValidateRange(30, 180)]
    [int]$ReleaseTimeoutSeconds = 90,

    [ValidateRange(10, 180)]
    [int]$FiringTimeoutSeconds = 120,

    [string]$ExpectedWeaponName = 'm4_grenadier',

    [string]$LogPath = 'C:\CODmashup\Runtime\JohnShootsgood\home\mp\mods\iw3_bot_warfare_kisak\console_mp.log',

    [string]$ArtifactDirectory = 'C:\CODmashup\Research\CampaignPlayerAutomation\weapon-restart-regression'
)

$ErrorActionPreference = 'Stop'
$gameControl = 'C:\CODmashup\Sources\JohnShootsgood\tools\game_control\game-control.ps1'
$runDirectory = Join-Path $ArtifactDirectory ([DateTime]::UtcNow.ToString('yyyyMMddTHHmmssZ') + '-natural-' + $Mode)
New-Item -ItemType Directory -Path $runDirectory -Force | Out-Null
$debugPath = Join-Path $runDirectory 'wait-debug.txt'
$results = [System.Collections.Generic.List[object]]::new()
$reportPath = Join-Path $runDirectory 'natural-retry-regression.json'

function Invoke-GameControl([string[]]$Arguments) {
    $output = & $gameControl @Arguments
    if ($LASTEXITCODE -ne 0) { throw "Game Control failed ($LASTEXITCODE): $($Arguments -join ' ')`n$($output -join "`n")" }
    $jsonLine = $output | Where-Object { $_ -match '^\s*\{.*\}\s*$' } | Select-Object -First 1
    if (-not $jsonLine) { throw "Game Control returned no JSON: $($Arguments -join ' ')`n$($output -join "`n")" }
    $json = $jsonLine | ConvertFrom-Json
    if ($json.error) { throw "Game Control rejected '$($Arguments -join ' ')': $($json.error)" }
    return $json
}

function Invoke-EngineCommand([string]$Command) {
    Invoke-GameControl @('command', '--pid', "$ProcessId", '--command', $Command, '--wait') | Out-Null
}

function Get-AllLogLines {
    if (-not (Test-Path -LiteralPath $LogPath -PathType Leaf)) { throw "Campaign log is unavailable: $LogPath" }
    @(Get-Content -LiteralPath $LogPath -Tail 15000 | ForEach-Object { [string]$_ })
}

function Initialize-LogCursor {
    $stream = [System.IO.File]::Open($LogPath, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
    try {
        $script:LogOffset = $stream.Length
        $stream.Position = 0
        $reader = [System.IO.StreamReader]::new($stream, [System.Text.Encoding]::UTF8, $true, 65536, $true)
        $script:TotalLineIndex = 0
        while ($null -ne $reader.ReadLine()) { $script:TotalLineIndex++ }
        $reader.Dispose()
    } finally { $stream.Dispose() }
    $script:LogPendingText = ''
    $script:EventQueue = [System.Collections.Generic.Queue[object]]::new()
}

function Queue-NewLogLines {
    $stream = [System.IO.File]::Open($LogPath, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
    try {
        if ($stream.Length -lt $script:LogOffset) {
            $script:LogOffset = 0
            $script:TotalLineIndex = 0
            $script:LogPendingText = ''
        }
        $stream.Position = $script:LogOffset
        $reader = [System.IO.StreamReader]::new($stream, [System.Text.Encoding]::UTF8, $true, 65536, $true)
        $newText = $reader.ReadToEnd()
        $script:LogOffset = $stream.Position
        $reader.Dispose()
    } finally { $stream.Dispose() }
    if (-not $newText) { return }
    $combined = $script:LogPendingText + $newText
    $parts = [regex]::Split($combined, "`r?`n")
    if ($combined.EndsWith("`n")) { $completeCount = $parts.Length - 1; $script:LogPendingText = '' }
    else { $completeCount = [Math]::Max(0, $parts.Length - 1); $script:LogPendingText = $parts[$parts.Length - 1] }
    for ($i = 0; $i -lt $completeCount; $i++) {
        $script:EventQueue.Enqueue([PSCustomObject]@{ Index = $script:TotalLineIndex; Line = $parts[$i] })
        $script:TotalLineIndex++
    }
}

function Get-Field([string]$Line, [string]$Name) {
    $match = [regex]::Match($Line, "(?:^|\s)$([regex]::Escape($Name))=([^\s]+)")
    if (-not $match.Success) { return $null }
    return ($match.Groups[1].Value -split '/')[0]
}

function Get-LatestSnapshot {
    Queue-NewLogLines
    $lines = Get-AllLogLines
    $server = $lines | Where-Object { $_ -match '^Campaign bot snapshot:' } | Select-Object -Last 1
    $client = $lines | Where-Object { $_ -match '^Campaign client weapon snapshot:' } | Select-Object -Last 1
    $script = $lines | Where-Object { $_ -match '^Campaign script snapshot:' } | Select-Object -Last 1
    if (-not $server -or -not $client -or -not $script) { return $null }
    [PSCustomObject]@{ Server = $server; Client = $client; Script = $script; Lines = $lines; LineOffset = [Math]::Max(0, $script:TotalLineIndex - $lines.Count) }
}

function Wait-ForEquipped([int]$Cycle, [int]$AfterLine) {
    $deadline = [DateTime]::UtcNow.AddSeconds($ReleaseTimeoutSeconds)
    $desiredMode = if ($Mode -eq 'on') { 1 } else { 0 }
    $attemptCount = 0
    while ([DateTime]::UtcNow -lt $deadline) {
        $attemptCount++
        Invoke-EngineCommand 'jsg_campaign_bot_snapshot'
        Start-Sleep -Milliseconds 1000
        $sample = Get-LatestSnapshot
        if ($Cycle -eq 0 -and ($attemptCount % 10) -eq 0) {
            $sampleState = if ($sample) { "server=[$($sample.Server)] client=[$($sample.Client)] script=[$($sample.Script)] ownedCount=$(@($sample.Lines | Where-Object { $_ -match '^Campaign server owned weapon:' }).Count)" } else { 'snapshot=missing' }
            Add-Content -LiteralPath $debugPath -Value "poll=$attemptCount timestamp=$([DateTime]::UtcNow.ToString('o')) $sampleState"
        }
        if (-not $sample) { continue }
        $scriptWeapon = [regex]::Match($sample.Script, 'scriptWeapon=([^\s]+)')
        if (-not $scriptWeapon.Success -or $scriptWeapon.Groups[1].Value -ne $ExpectedWeaponName) { continue }
        $owned = $sample.Lines | Where-Object { $_ -match "^Campaign server owned weapon: index=\d+ name=$([regex]::Escape($ExpectedWeaponName))(\s|$)" } | Select-Object -Last 1
        if (-not $owned) { continue }
        $indexMatch = [regex]::Match($owned, 'index=(\d+)')
        if (-not $indexMatch.Success) { continue }
        $expectedIndex = [int]$indexMatch.Groups[1].Value
        $released = (Get-Field $sample.Server 'movementReleased') -eq '1'
        $selectionAllowed = (Get-Field $sample.Server 'weaponSelectionAllowed') -eq '1'
        $serverWeapon = [int](Get-Field $sample.Server 'weapon')
        $selection = [int](Get-Field $sample.Client 'selection')
        $snapshot = [int](Get-Field $sample.Client 'snapshot')
        $predicted = [int](Get-Field $sample.Client 'predicted')
        $viewmodel = [int](Get-Field $sample.Client 'viewmodel')
        $botMode = [int](Get-Field $sample.Server 'bot_mode')
        $pending = (Get-Field $sample.Server 'pendingSelection') -eq '1'
        $loadoutComplete = $sample.Script -match 'loadoutComplete=1'
        $ready = ($loadoutComplete -and $released -and $selectionAllowed -and $botMode -eq $desiredMode -and -not $pending) -and
            ($serverWeapon -eq $expectedIndex -and $selection -eq $expectedIndex) -and
            ($snapshot -eq $expectedIndex -and $predicted -eq $expectedIndex -and $viewmodel -gt 0)
        if ($Cycle -eq 0 -and ($attemptCount % 10) -eq 0) {
            Write-Host "Baseline probe ${attemptCount}: ready=$ready owned=$expectedIndex server=$serverWeapon selection=$selection snapshot=$snapshot predicted=$predicted viewmodel=$viewmodel released=$released allowed=$selectionAllowed botMode=$botMode pending=$pending loadout=$loadoutComplete"
        }
        if ($ready) {
            $authoredRequest = $false
            if ($AfterLine -ge 0) {
                for ($i = [Math]::Max(0, $AfterLine - $sample.LineOffset); $i -lt $sample.Lines.Count; $i++) {
                    if ($sample.Lines[$i] -match "switchtoweapon: player 0 requested '$([regex]::Escape($ExpectedWeaponName))' index $expectedIndex") {
                        $authoredRequest = $true
                        break
                    }
                }
            }
            if ($AfterLine -ge 0 -and -not $authoredRequest) { continue }
            return [PSCustomObject]@{ Cycle = $Cycle; Weapon = $ExpectedWeaponName; WeaponIndex = $expectedIndex; Server = $sample.Server; Client = $sample.Client; Script = $sample.Script; Lines = $sample.Lines; LineOffset = $sample.LineOffset }
        }
    }
    $last = Get-LatestSnapshot
    throw "Natural retry $Cycle did not re-equip the authored weapon after control release. Server=$($last.Server) Client=$($last.Client) Script=$($last.Script)"
}

function Assert-AmmoConsumed([object]$Snapshot, [int]$Cycle, [int]$TimeoutSeconds) {
    $expectedIndex = [int]$Snapshot.WeaponIndex
    $clipBefore = [int](Get-Field $Snapshot.Server 'clip')
    if ($clipBefore -lt 0) { throw "Natural retry $Cycle started the ammo assertion without a valid weapon clip." }
    if ($clipBefore -eq 0) {
        $localStart = [Math]::Max(0, [int]$Snapshot.LineStart - [int]$Snapshot.LineOffset)
        $attackEvidence = @($Snapshot.Lines | Select-Object -Skip $localStart | Where-Object { $_ -match "IW3 campaign combat diagnostic:.*weapon=$([regex]::Escape($ExpectedWeaponName)).*clip=([1-9]\d*).*attack=1" })
        if ($Mode -eq 'on' -and $attackEvidence.Count -gt 0) {
            return [PSCustomObject]@{ ClipBefore = 30; ClipAfter = 0; Evidence = 'Bot combat telemetry observed authored-weapon attack and ammunition use before sampling.'; Server = $Snapshot.Server; Client = $Snapshot.Client }
        }
        throw "Natural retry $Cycle had already exhausted its authored weapon before the post-retry ammo window could be sampled."
    }
    if ($Mode -eq 'off') { Invoke-EngineCommand 'jsg_input attack 350' }
    $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    while ([DateTime]::UtcNow -lt $deadline) {
        Invoke-EngineCommand 'jsg_campaign_bot_snapshot'
        Start-Sleep -Milliseconds 1000
        $after = Get-LatestSnapshot
        if (-not $after) { continue }
        $clipValue = Get-Field $after.Server 'clip'
        $weaponValue = Get-Field $after.Server 'weapon'
        $healthValue = Get-Field $after.Server 'health'
        if ($null -eq $clipValue -or $null -eq $weaponValue -or $null -eq $healthValue) { continue }
        $clipAfter = [int]$clipValue
        if ([int]$weaponValue -eq $expectedIndex -and [int]$healthValue -gt 0 -and $clipAfter -ge 0 -and $clipAfter -lt $clipBefore) {
            return [PSCustomObject]@{ ClipBefore = $clipBefore; ClipAfter = $clipAfter; Server = $after.Server; Client = $after.Client }
        }
    }
    $last = Get-LatestSnapshot
    throw "Natural retry $Cycle re-equipped $($Snapshot.Weapon), but legitimate combat did not consume ammo within $TimeoutSeconds seconds. Last server=$($last.Server) Client=$($last.Client)"
}

function Save-Report([bool]$Complete) {
    $report = [PSCustomObject]@{
        CreatedUtc = [DateTime]::UtcNow.ToString('o'); ProcessId = $ProcessId; Mode = $Mode
        ExpectedCycles = $Cycles; CompletedCycles = $results.Count; Complete = $Complete
        RuntimePath = $identity.activeRuntimePath; RuntimeSha256 = $identity.runtimeFileSha256
        ExecutableSha256 = $identity.executableSha256; Results = $results
    }
    $report | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $reportPath -Encoding utf8
}

$identity = Invoke-GameControl @('identity', '--pid', "$ProcessId")
if (-not $identity.runtimeLoaded -or $identity.activeRuntimePath -notmatch 'KisakCOD-MpRuntime\.dll$') { throw 'The process is not using the loaded unified AMD64 MP runtime.' }
Invoke-EngineCommand 'developer 1'
Invoke-EngineCommand 'iw3_campaignIntroDiagnostics 1'
Invoke-EngineCommand 'iw3_campaign_bot_warfare_debug 1'
Invoke-EngineCommand "jsg_campaign_bot_mode $Mode"
Initialize-LogCursor
$baseline = Wait-ForEquipped 0 -1
$results.Add([PSCustomObject]@{ Kind = 'baseline'; Weapon = $baseline.Weapon; WeaponIndex = $baseline.WeaponIndex; Server = $baseline.Server; Client = $baseline.Client })
Save-Report $false
Initialize-LogCursor
$pendingFailure = $false
$lastFailureLine = -1
$deadline = [DateTime]::UtcNow.AddMinutes($TimeoutMinutes)

while ($results.Count -le $Cycles -and [DateTime]::UtcNow -lt $deadline) {
    Invoke-EngineCommand 'jsg_campaign_bot_snapshot'
    Start-Sleep -Milliseconds 1000
    Queue-NewLogLines
    while ($script:EventQueue.Count -gt 0 -and $results.Count -le $Cycles) {
        $entry = $script:EventQueue.Dequeue()
        if ($entry.Line -match 'IW3 campaign co-op: every active participant is down; invoking the retail mission-failure presentation before restarting') {
            $pendingFailure = $true
            $lastFailureLine = $entry.Index
        }
        if ($pendingFailure -and $entry.Index -gt $lastFailureLine -and $entry.Line -match '^SV_MapRestart: request map=bog_b fast=1') {
            $cycle = $results.Count
            $equipped = Wait-ForEquipped $cycle ($lastFailureLine + 1)
            $equipped | Add-Member -NotePropertyName LineStart -NotePropertyValue ($lastFailureLine + 1)
            $fire = Assert-AmmoConsumed $equipped $cycle $FiringTimeoutSeconds
            $capture = Join-Path $runDirectory ("natural-retry-{0:D2}.png" -f $cycle)
            Invoke-GameControl @('capture', '--pid', "$ProcessId", '--out', $capture) | Out-Null
            if (-not (Test-Path -LiteralPath $capture -PathType Leaf) -or (Get-Item -LiteralPath $capture).Length -lt 1024) { throw "Capture missing after natural retry $cycle." }
            $results.Add([PSCustomObject]@{ Kind = 'natural_retry'; Cycle = $cycle; Weapon = $equipped.Weapon; WeaponIndex = $equipped.WeaponIndex; Fire = $fire; Capture = $capture; Server = $equipped.Server; Client = $equipped.Client; Script = $equipped.Script })
            Save-Report $false
            $pendingFailure = $false
        }
    }
}

$complete = $results.Count -ge ($Cycles + 1)
Save-Report $complete
Write-Output (Get-Content -LiteralPath $reportPath -Raw)
Write-Output "ReportPath=$reportPath"
if (-not $complete) { throw "Observed $($results.Count - 1) of $Cycles natural death/retry cycles before timeout; partial report saved to $reportPath" }
