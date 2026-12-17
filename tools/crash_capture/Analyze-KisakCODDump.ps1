param(
    [Parameter(Mandatory = $true)]
    [string]$DumpPath,
    [string]$SymbolDirectory = '',
    [string]$CdbPath = ''
)

$ErrorActionPreference = 'Stop'
$dump = (Resolve-Path -LiteralPath $DumpPath).Path
if (-not $SymbolDirectory) {
    $SymbolDirectory = Join-Path (Split-Path -Parent $dump) 'symbols'
}
$symbols = (Resolve-Path -LiteralPath $SymbolDirectory).Path
if (-not $CdbPath) {
    . (Join-Path $PSScriptRoot 'Get-KisakImageMachine.ps1')
    $hostImage = Join-Path $symbols 'KisakCOD-Unified.exe'
    $machine = if (Test-Path -LiteralPath $hostImage -PathType Leaf) {
        Get-KisakImageMachine $hostImage
    } else {
        0x014C
    }
    $architecture = switch ($machine) {
        0x014C { 'x86' }
        0x8664 { 'amd64' }
        default { throw ('Unsupported debugger target machine 0x{0:X4}' -f $machine) }
    }
    $debuggerRoot = 'C:\Program Files\WindowsApps\Microsoft.WinDbg_1.2611.4001.0_x64__8wekyb3d8bbwe'
    $CdbPath = Join-Path $debuggerRoot "$architecture\cdb.exe"
}
if (-not (Test-Path -LiteralPath $CdbPath -PathType Leaf)) {
    throw "CDB was not found: $CdbPath"
}
$analysisPath = Join-Path (Split-Path -Parent $dump) (([IO.Path]::GetFileNameWithoutExtension($dump)) + '-analysis.txt')
$symbolSearchPath = '{0};srv*C:\CODmashup\BuildTools\symbols*https://msdl.microsoft.com/download/symbols' -f $symbols
$commands = '.reload /f; .ecxr; .exr -1; r; kv; ~* kv; !analyze -v; q'
& $CdbPath -z $dump -y $symbolSearchPath -logo $analysisPath -c $commands
if ($LASTEXITCODE -ne 0) {
    Write-Output "CDB returned exit code $LASTEXITCODE; the debugger log was retained for inspection."
}
Write-Output "Analysis written to: $analysisPath"
