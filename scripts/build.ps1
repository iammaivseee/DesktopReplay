#Requires -Version 5.1
<#
.SYNOPSIS
    Configures and builds DesktopReplay with the selected CMake preset.

.PARAMETER Preset
    CMake preset name: debug or release.

.PARAMETER SkipConfigure
    Skip the configure step and only build.

.PARAMETER Clean
    Remove the preset build directory before configuring.
#>
[CmdletBinding()]
param(
    [ValidateSet('debug', 'release')]
    [string]$Preset = 'debug',
    [switch]$SkipConfigure,
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'

$scriptRoot = $PSScriptRoot
$repoRoot = Split-Path -Parent $scriptRoot

if (-not $env:VCPKG_ROOT) {
    if (Test-Path 'E:\vcpkg\vcpkg.exe') {
        $env:VCPKG_ROOT = 'E:\vcpkg'
    }
}

if (-not $env:VCPKG_ROOT) {
    throw 'VCPKG_ROOT is not set. Install vcpkg and set VCPKG_ROOT to its directory.'
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) {
    throw "vswhere.exe not found. Install Visual Studio Build Tools with the C++ workload."
}

$vsInstall = (& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath) | Select-Object -First 1
if (-not $vsInstall) {
    throw 'MSVC C++ build tools were not found. Install the "Desktop development with C++" workload.'
}
$vsInstall = $vsInstall.Trim()

$devShellModule = Join-Path $vsInstall 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll'
Import-Module $devShellModule
Enter-VsDevShell -VsInstallPath $vsInstall -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null

# The build tools do not always put CMake and Ninja on PATH, especially when they
# were installed separately from Visual Studio.
$cmakeDir = 'C:\Program Files\CMake\bin'
if ((Test-Path (Join-Path $cmakeDir 'cmake.exe'))) {
    $env:PATH = "$cmakeDir;$env:PATH"
}
if (-not (Get-Command ninja -ErrorAction SilentlyContinue)) {
    $ninja = Get-ChildItem (Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Packages') -Filter 'ninja.exe' -Recurse -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($ninja) {
        $env:PATH = "$($ninja.DirectoryName);$env:PATH"
    }
}
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    throw 'cmake.exe not found. Install CMake 3.25 or newer.'
}
if (-not (Get-Command ninja -ErrorAction SilentlyContinue)) {
    throw 'ninja.exe not found. Install Ninja.'
}

Push-Location $repoRoot
try {
    $buildDir = Join-Path $repoRoot "out\build\$Preset"
    if ($Clean -and (Test-Path $buildDir)) {
        Remove-Item -Recurse -Force $buildDir
    }

    if (-not $SkipConfigure) {
        Write-Host "Configuring preset '$Preset'..." -ForegroundColor Cyan
        & cmake --preset $Preset
        if ($LASTEXITCODE -ne 0) {
            throw "CMake configure failed with exit code $LASTEXITCODE"
        }
    }

    Write-Host "Building preset '$Preset'..." -ForegroundColor Cyan
    & cmake --build --preset $Preset
    if ($LASTEXITCODE -ne 0) {
        throw "Build failed with exit code $LASTEXITCODE"
    }

    Write-Host "Build succeeded." -ForegroundColor Green
    Write-Host "Executable: $(Join-Path $buildDir 'DesktopReplay.exe')"
}
finally {
    Pop-Location
}
