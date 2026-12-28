param([Parameter(Mandatory=$true)][string]$StageDir)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$stage = (Resolve-Path -LiteralPath $StageDir).Path
$dump = Get-ChildItem 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe' |
    Sort-Object FullName -Descending | Select-Object -First 1
if (!$dump) { throw 'MSVC dumpbin was not found.' }

# The two FFmpeg runtimes and Qt plugins are loaded dynamically, so import
# inspection alone does not establish that the package is complete.
$required = @('DesktopReplay.exe','ffmpeg.exe','ffprobe.exe','platforms\qwindows.dll',
    'Qt6Multimedia.dll','multimedia\ffmpegmediaplugin.dll','qml\QtMultimedia\qmldir',
    'avcodec-61.dll','avformat-61.dll','avutil-59.dll','swscale-8.dll','swresample-5.dll',
    'avcodec-63.dll','avformat-63.dll','avutil-61.dll','swscale-10.dll','swresample-7.dll')
foreach ($item in $required) {
    if (!(Test-Path -LiteralPath (Join-Path $stage $item) -PathType Leaf)) { throw "Missing runtime file: $item" }
}
$licenses = @('installer\licenses\GPL-3.0.txt','installer\licenses\LGPL-2.1.txt',
    'installer\licenses\LGPL-3.0.txt','installer\licenses\fmt.txt','installer\licenses\spdlog.txt',
    'speexdsp-1.2.1\COPYING','THIRD_PARTY_NOTICES.md')
foreach ($item in $licenses) {
    $file = Get-Item -LiteralPath (Join-Path $root $item)
    if ($file.Length -lt 500) { throw "Empty or incomplete notice: $item" }
}
$files = @(Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object { $_.Extension -in '.dll','.exe' })
foreach ($file in $files) {
    if ($file.Name -match '^(gtest|dr_).*' -or ($file.Extension -eq '.exe' -and $file.Name -notin 'DesktopReplay.exe','ffmpeg.exe','ffprobe.exe')) {
        throw "Unexpected binary: $($file.Name)"
    }
    $lines = & $dump.FullName /nologo /dependents $file.FullName
    if ($LASTEXITCODE) { throw "Cannot inspect $($file.FullName)" }
    foreach ($line in $lines) {
        if ($line -notmatch '^\s+([a-z0-9._+-]+\.dll)\s*$') { continue }
        $dll = $Matches[1]
        if ($dll -match '^(api|ext)-ms-' -or (Test-Path -LiteralPath (Join-Path $stage $dll)) -or
            (Test-Path -LiteralPath (Join-Path $file.DirectoryName $dll))) { continue }
        if ($dll -notmatch '^(msvcp14|vcruntime14|concrt14|Qt6)' -and
            (Test-Path -LiteralPath (Join-Path "$env:SystemRoot\System32" $dll))) { continue }
        throw "Missing $dll required by $($file.FullName)"
    }
}
foreach ($tool in 'ffmpeg.exe','ffprobe.exe') {
    & (Join-Path $stage $tool) -version | Out-Null
    if ($LASTEXITCODE) { throw "Cannot start staged $tool" }
}
Write-Output "Validated $($files.Count) binaries, $($licenses.Count) license/notice inputs. Stage: $stage"
