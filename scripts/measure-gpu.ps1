# GPU engine time for a synthetic 1080p replay. No desktop or audio capture.
[CmdletBinding()]
param(
    [ValidateSet('IntelAuto','IntelNvenc','NvidiaAuto')]
    [string]$Mode = 'IntelAuto',
    [switch]$Stress,
    [switch]$Idle,
    [switch]$NoCursor,
    [switch]$HalfRate,
    [switch]$Scale720,
    [switch]$Dirty,
    [switch]$Adaptive,
    [string]$BuildDir = 'out/build/release'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path (Join-Path $root $BuildDir) 'dr_gpu_replay_probe.exe'
if (!(Test-Path -LiteralPath $exe)) { throw 'Build the release preset first.' }
$options = switch ($Mode) {
    'IntelAuto'   { '--hybrid'; '--auto' }
    'IntelNvenc'  { '--hybrid' }
    'NvidiaAuto'  { '--auto' }
}
$options = @($options)
if ($Dirty) { $options += '--dirty' }
if ($Adaptive) { $options += '--adaptive' }
if ($Idle) { $options += '--idle' }
if ($Stress) { $options += '--stress' }
if ($NoCursor) { $options += '--no-cursor' }
if ($HalfRate) { $options += '--30fps' }
if ($Scale720) { $options += '--720p' }
$log = Join-Path $root "out/gpu-$Mode-$PID.log"
$process = Start-Process -FilePath $exe -WorkingDirectory $root -ArgumentList $options `
    -PassThru -WindowStyle Hidden -RedirectStandardOutput $log -RedirectStandardError "$log.err"
try {
    # Windows PowerShell 5.1 needs a retained process handle to expose ExitCode.
    $null = $process.Handle
    $filter = "Name LIKE 'pid_$($process.Id)_%'"
    Start-Sleep -Milliseconds 1550
    $start = Get-CimInstance Win32_PerfRawData_GPUPerformanceCounters_GPUEngine -Filter $filter
    $memory = Get-CimInstance Win32_PerfRawData_GPUPerformanceCounters_GPUProcessMemory -Filter $filter
    Start-Sleep -Milliseconds 3200
    $end = Get-CimInstance Win32_PerfRawData_GPUPerformanceCounters_GPUEngine -Filter $filter
} finally {
    $process.WaitForExit()
    Get-Content -LiteralPath $log
}
if ($process.ExitCode -ne 0) {
    Get-Content -LiteralPath "$log.err" -Tail 10
    throw "Replay probe failed with code $($process.ExitCode)"
}
if (!$start -or !$end) { throw 'No GPU samples available for the test process.' }
$memory | Select-Object Name,
    @{Name='DedicatedMiB';Expression={[Math]::Round($_.DedicatedUsage/1MB,2)}},
    @{Name='SharedMiB';Expression={[Math]::Round($_.SharedUsage/1MB,2)}} | Format-Table -AutoSize
foreach ($counter in $end) {
    $base = $start | Where-Object Name -eq $counter.Name
    if (!$base -or $counter.RunningTime -le $base.RunningTime) { continue }
    $elapsed = $counter.Timestamp_Sys100NS - $base.Timestamp_Sys100NS
    if ($elapsed -le 0) { continue }
    [pscustomobject]@{
        Engine = $counter.Name
        Percent = [Math]::Round(100.0 * ($counter.RunningTime - $base.RunningTime) / $elapsed, 3)
        Seconds = [Math]::Round($elapsed / 1e7, 2)
    }
}
