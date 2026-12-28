param([string]$BuildDir = 'out\build\release')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root $BuildDir
$stage = Join-Path $root ('out\installer-stage-' + [guid]::NewGuid().ToString('N'))
$iscc = Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe'
if (!(Test-Path $iscc)) { throw 'Inno Setup 6 was not found.' }
if (!(Test-Path (Join-Path $build 'DesktopReplay.exe'))) { throw 'Build Release first.' }
$version = (Get-Item (Join-Path $build 'DesktopReplay.exe')).VersionInfo.ProductVersion
$scriptPath = Join-Path $root 'installer\DesktopReplay.iss'
if (!$version -or !(Select-String -LiteralPath $scriptPath -SimpleMatch ('#define AppVersion "' + $version + '"') -Quiet)) {
    throw "Installer and executable versions differ. Build Release first."
}
New-Item -ItemType Directory -Path $stage | Out-Null
Copy-Item (Join-Path $build 'DesktopReplay.exe') $stage
Copy-Item (Join-Path $build '*.dll') $stage -Exclude 'gtest*.dll'
foreach ($dir in @('generic','iconengines','imageformats','networkinformation','platforms','qml','styles','tls')) {
    if (Test-Path (Join-Path $build $dir)) { Copy-Item (Join-Path $build $dir) $stage -Recurse }
}
$crt = Get-ChildItem 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Redist\MSVC\*\x64\Microsoft.VC143.CRT' -Directory | Sort-Object FullName -Descending | Select-Object -First 1
if (!$crt) { throw 'MSVC x64 runtime files not found.' }
Copy-Item (Join-Path $crt.FullName '*.dll') $stage
& $iscc "/DStageDir=$stage" $scriptPath
if ($LASTEXITCODE -ne 0) { throw "Installer build failed: $LASTEXITCODE" }
