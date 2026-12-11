#Requires -Version 5.1
<#
.SYNOPSIS
    Starts the built DesktopReplay executable with the Qt runtime on PATH.
#>
[CmdletBinding()]
param(
    [ValidateSet('debug', 'release')]
    [string]$Preset = 'debug',
    [string]$QtRoot = 'C:\Qt\6.8.3\msvc2022_64'
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $repoRoot "out\build\$Preset\DesktopReplay.exe"
if (-not (Test-Path $exe)) {
    throw "Executable not found: $exe. Run scripts\build.ps1 first."
}

$qtBin = Join-Path $QtRoot 'bin'
if (-not (Test-Path (Join-Path $qtBin 'Qt6Core.dll'))) {
    throw "Qt runtime not found in $qtBin"
}

$env:PATH = "$qtBin;$env:PATH"
Start-Process -FilePath $exe -WorkingDirectory (Split-Path -Parent $exe)
