# Isolated synthetic media only. Run after building the release preset with tests.
[CmdletBinding()]
param([string]$BuildDir = 'out/build/release', [switch]$Intel)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$bin = Join-Path $root $BuildDir
$run = Join-Path $root ('out/editor-bench-' + [guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path "$run/out"
$env:QT_QPA_PLATFORM = 'offscreen'
$env:QT_QUICK_BACKEND = 'software'
function Start-EditorCheck($program, $options) {
    $p = Start-Process -FilePath "$bin/$program.exe" -WorkingDirectory $run -ArgumentList $options -PassThru -WindowStyle Hidden -RedirectStandardOutput "$run/$program.log" -RedirectStandardError "$run/$program.err"
    $null = $p.Handle
    return $p
}
function Read-EngineTime([int]$processId) {
    Get-CimInstance Win32_PerfRawData_GPUPerformanceCounters_GPUEngine -Filter "Name LIKE 'pid_${processId}_%'"
}
$editor = Start-EditorCheck dr_video_ui_test @('--montage','--stress')
$clock = [Diagnostics.Stopwatch]::StartNew()
while (!$editor.HasExited -and $clock.Elapsed.TotalSeconds -lt 100 -and !(Select-String -Quiet -Path "$run/dr_video_ui_test.log" -Pattern 'rendering')) {
    Start-Sleep -Milliseconds 150
}
if ($editor.HasExited) { Get-Content "$run/dr_video_ui_test.err" -Tail 6; throw "Editor failed before overlap $($editor.ExitCode)" }
$options = @('--auto','--adaptive','--stress')
if ($Intel) { $options += '--hybrid' }
$rec = Start-EditorCheck dr_gpu_replay_probe $options
try {
    Start-Sleep -Milliseconds 1400
    $worker = Get-CimInstance Win32_Process -Filter "ParentProcessId=$($editor.Id) AND Name='ffmpeg.exe'" |
        Where-Object { $_.CommandLine -match 'render.part' } | Select-Object -First 1
    if (!$worker) { throw 'No active renderer' }
    $render = Get-Process -Id $worker.ProcessId
    $first = @(Read-EngineTime $rec.Id) + @(Read-EngineTime $render.Id)
    $samples = for ($i=0; $i -lt 12 -and !$render.HasExited; $i++) {
        $rec.Refresh()
        $render.Refresh()
        $editor.Refresh()
        [pscustomobject]@{ Replay=$rec.PrivateMemorySize64/1MB; Export=$render.PrivateMemorySize64/1MB; Editor=$editor.PrivateMemorySize64/1MB }
        Start-Sleep -Milliseconds 300
    }
    $last = @(Read-EngineTime $rec.Id) + @(Read-EngineTime $render.Id)
    if (!$first -or !$last -or $render.HasExited) { throw 'No overlapping GPU samples' }
    foreach ($column in 'Replay','Editor','Export') {
        $memory = $samples | Measure-Object -Property $column -Average -Maximum
        '{0} private MiB mean={1:N1} peak={2:N1}' -f $column,$memory.Average,$memory.Maximum
    }
    "replay PID=$($rec.Id), export PID=$($render.Id)"
    foreach ($entry in $last) {
        $base = $first | Where-Object Name -eq $entry.Name
        if (!$base -or $entry.RunningTime -le $base.RunningTime) { continue }
        $ticks = $entry.Timestamp_Sys100NS - $base.Timestamp_Sys100NS
        if ($ticks -gt 0) { '{0} {1:N3}%' -f $entry.Name,(100.0*($entry.RunningTime-$base.RunningTime)/$ticks) }
    }
} finally {
    $editor.WaitForExit()
    $rec.WaitForExit()
    "Logs: $run"
    Get-Content "$run/dr_video_ui_test.log","$run/dr_gpu_replay_probe.log"
}
if ($editor.ExitCode -or $rec.ExitCode) { throw "Editor=$($editor.ExitCode), replay=$($rec.ExitCode)" }
foreach ($name in 'bench-stress.mp4','bench-replay.mp4') {
    & "$bin/ffmpeg.exe" -nostdin -v error -xerror -i "$run/out/$name" -f null -
    if ($LASTEXITCODE) { throw "Decode failed: $name" }
}
