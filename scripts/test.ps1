#Requires -Version 5.1
<#
.SYNOPSIS
    Builds DesktopReplay if needed and runs the unit test suite.
#>
[CmdletBinding()]
param(
    [ValidateSet('debug', 'release')]
    [string]$Preset = 'debug',
    [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'

if (-not $SkipBuild) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Preset $Preset
    if ($LASTEXITCODE -ne 0) {
        throw 'Build failed'
    }
}

Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $ctest = 'ctest'
    $cmakeBin = 'C:\Program Files\CMake\bin'
    if (Test-Path (Join-Path $cmakeBin 'ctest.exe')) {
        $ctest = Join-Path $cmakeBin 'ctest.exe'
        $env:PATH = "$cmakeBin;$env:PATH"
    }

    & $ctest --preset $Preset --output-on-failure
    if ($LASTEXITCODE -ne 0) {
        throw "Tests failed with exit code $LASTEXITCODE"
    }
    Write-Host 'All tests passed.' -ForegroundColor Green
}
finally {
    Pop-Location
}
