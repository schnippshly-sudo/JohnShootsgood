param(
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$CliArguments
)

$ErrorActionPreference = 'Stop'
$controlRoot = 'C:\CODmashup\Build\JohnShootsgood\game-control\bin\net10.0'
$activeWorkerFile = Join-Path $controlRoot 'active-worker.json'
$workerRoot = Join-Path $controlRoot 'worker-versions'
if (-not (Test-Path -LiteralPath $activeWorkerFile -PathType Leaf)) {
    throw "Game Control worker is not deployed. Deploy it with tools\game_control\deploy-helper.ps1."
}

$active = Get-Content -LiteralPath $activeWorkerFile -Raw | ConvertFrom-Json
$version = [string]$active.version
if ([string]::IsNullOrWhiteSpace($version) -or $version.Contains('..') -or $version.IndexOfAny([IO.Path]::GetInvalidFileNameChars()) -ge 0) {
    throw 'The deployed worker version pointer is invalid.'
}
$versionRoot = [IO.Path]::GetFullPath((Join-Path $workerRoot $version))
$expectedPrefix = [IO.Path]::GetFullPath($workerRoot).TrimEnd('\') + '\'
if (-not $versionRoot.StartsWith($expectedPrefix, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'The deployed worker path escapes its version directory.'
}
$workerDll = Join-Path $versionRoot 'JohnShootsgood.GameControl.Worker.dll'
$runtimeConfig = Join-Path $versionRoot 'JohnShootsgood.GameControl.Worker.runtimeconfig.json'
if (-not (Test-Path -LiteralPath $workerDll -PathType Leaf) -or -not (Test-Path -LiteralPath $runtimeConfig -PathType Leaf)) {
    throw "The deployed Game Control worker is incomplete: $versionRoot"
}

& dotnet $workerDll --cli @CliArguments
exit $LASTEXITCODE
