param(
    [Parameter(Mandatory)]
    [ValidateSet('bog_b', 'mp_crash', 'mp_castle', 'nazi_zombie_prototype', 'blackout')]
    [string] $Map,
    [switch] $IsolatedHome
)

$ErrorActionPreference = 'Stop'
$runtime = 'C:\CODmashup\Build\JohnShootsgood\unified\native-x64-20261202'
$app = Join-Path (Join-Path $runtime 'app-x64') 'Release'
$runtimeHome = Join-Path 'C:\CODmashup\Runtime\JohnShootsgood' $(if ($IsolatedHome) { 'test-home' } else { 'home' })
$cod4 = 'D:\SteamLibrary\steamapps\common\Call of Duty 4'
$waw = 'D:\SteamLibrary\steamapps\common\Call of Duty World at War'
$exe = Join-Path $app 'KisakCOD-Unified.exe'

if (Get-Process -Name 'KisakCOD-Unified' -ErrorAction SilentlyContinue) {
    throw 'Close the current unified game before launching another map.'
}

foreach ($name in 'KisakCOD-Unified.exe', 'KisakCOD-MpRuntime.dll') {
    if (!(Test-Path -LiteralPath (Join-Path $app $name) -PathType Leaf)) {
        throw "Missing runtime file: $name"
    }
}
if (Test-Path -LiteralPath (Join-Path $app 'KisakCOD-SpRuntime.dll')) {
    throw 'The deployment contains retired KisakCOD-SpRuntime.dll; use a fresh MP-only deployment.'
}

$logDir = Join-Path $runtimeHome 'launch-logs'
New-Item -ItemType Directory -Force -Path $logDir | Out-Null
$settings = Join-Path $runtimeHome 'shared_settings.cfg'
$existing = if (Test-Path -LiteralPath $settings) { Get-Content -LiteralPath $settings }
$preserved = $existing | Where-Object { $_ -notmatch '^\s*(r_fullscreen|r_mode|r_noborder|com_maxfps)\s*=' }
@($preserved | Where-Object { $null -ne $_ }) + @(
    'r_fullscreen=0', 'r_mode=1280x720', 'r_noborder=0', 'com_maxfps=60'
) | Set-Content -LiteralPath $settings -Encoding ascii

$log = Join-Path $logDir ("{0:yyyyMMdd-HHmmss-fff}-{1}.log" -f (Get-Date), $Map)
$arguments = '--basepath "{0}" --wawpath "{1}" --homepath "{2}" --resolution 1280x720 --map {3}' -f $cod4, $waw, $runtimeHome, $Map
@("Command: `"$exe`" $arguments", "Working directory: $cod4", "Settings: $settings") |
    Set-Content -LiteralPath $log -Encoding utf8
$game = Start-Process -FilePath $exe -ArgumentList $arguments -WorkingDirectory $cod4 -PassThru
"PID: $($game.Id)" | Add-Content -LiteralPath $log

$expectedModule = 'KisakCOD-MpRuntime.dll'
$observed = $null
for ($attempt = 0; $attempt -lt 40; ++$attempt) {
    $game.Refresh()
    if ($game.HasExited) { break }
    try {
        $observed = $game.Modules | Where-Object ModuleName -eq $expectedModule | Select-Object -First 1
        if ($observed) { break }
    } catch {
        if ($game.HasExited) { break }
    }
    Start-Sleep -Milliseconds 250
}

if ($observed) {
    "Loaded runtime: $($observed.FileName)" | Add-Content -LiteralPath $log
} else {
    "Could not observe loaded runtime: $expectedModule" | Add-Content -LiteralPath $log
}
Write-Output $log
