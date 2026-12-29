# Synthetic offscreen rendering and recording on one physical adapter.
# No desktop capture, real game, input hooks or changes to user settings.
[CmdletBinding()]
param(
    [ValidateSet('Nvidia','Intel')]
    [string]$Adapter = 'Nvidia',
    [switch]$SaveUnderLoad,
    [string]$BuildDir = 'out/build/release'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$bin = Join-Path $root $BuildDir
$renderer = Join-Path $bin 'dr_gpu_render_load.exe'
$replay = Join-Path $bin 'dr_gpu_replay_probe.exe'
if (!(Test-Path $renderer) -or !(Test-Path $replay)) { throw 'Build both GPU test targets first.' }
$device = '--' + $Adapter.ToLowerInvariant()
$argsReplay = @('--pressure','--adaptive','--auto')
if ($SaveUnderLoad) { $argsReplay += '--save-load' }
if ($Adapter -eq 'Intel') { $argsReplay += '--hybrid' }
$log = Join-Path $root "out/pressure-$Adapter-$PID.log"
Write-Output 'Offscreen rendering alone'
& $renderer $device
if ($LASTEXITCODE) { throw "Renderer failed with code $LASTEXITCODE" }
$process = Start-Process -FilePath $replay -WorkingDirectory $root -ArgumentList $argsReplay -PassThru `
    -WindowStyle Hidden -RedirectStandardOutput $log -RedirectStandardError "$log.err"
try {
    $null = $process.Handle
    Start-Sleep -Seconds 2
    Write-Output 'Offscreen rendering alongside replay on the same adapter'
    & $renderer $device
    if ($LASTEXITCODE) { throw "Renderer failed with code $LASTEXITCODE" }
} finally {
    $process.WaitForExit()
    Get-Content -LiteralPath $log
}
if ($process.ExitCode) { throw "Replay failed with code $($process.ExitCode)" }
if (!(Select-String -LiteralPath $log -Pattern 'Direct (QSV|D3D11)=1')) {
    throw 'Direct GPU encoding was unavailable.'
}
if (!(Select-String -LiteralPath $log -Pattern 'Minimum target=(20|30|45) final=60 restarts=0')) {
    Write-Warning 'No complete throttle and recovery cycle. Inspect the external load samples.'
}
