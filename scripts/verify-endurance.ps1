param(
    [Parameter(Mandatory)][string]$RunDir,
    [string]$BuildDir = 'out/build/edit',
    [int[]]$Minutes = @(1,60,120,180,240,300,360,420,480)
)
# Read only the probe's synthetic files. Never open a live capture device.
$ErrorActionPreference = 'Stop'
$ffmpeg = (Resolve-Path "$BuildDir/ffmpeg.exe").Path
$ffprobe = (Resolve-Path "$BuildDir/ffprobe.exe").Path
$tones = @(600,1400,1000)
$labels = @('Game','Voice chat','Microphone')
function Measure-Tone([byte[]]$Samples,[int]$Hz) {
    if ($Samples.Length -lt 19200) { throw 'Short audio window' }
    $w = 2 * [Math]::PI * $Hz / 48000
    $a = $b = 0.0
    for ($i=0; $i -lt 4800; ++$i) {
        $v = [BitConverter]::ToSingle($Samples,4*$i)
        $a += $v * [Math]::Cos($w*$i)
        $b += $v * [Math]::Sin($w*$i)
    }
    return [Math]::Sqrt($a*$a + $b*$b) / 2400
}
foreach ($minute in $Minutes) {
    $file = (Resolve-Path "$RunDir/out/endurance-$minute.mp4").Path
    & $ffmpeg -v error -nostdin -xerror -i $file -map 0 -f null -
    if ($LASTEXITCODE) { throw "Decode failed at $minute" }
    $data = & $ffprobe -v error -show_entries stream=codec_type,width,height,duration,start_time:stream_tags=handler_name:format_tags=comment -of json $file | ConvertFrom-Json
    $video = $data.streams[0]
    if ($data.streams.Count -ne 4 -or $video.width -ne 1920 -or $video.height -ne 1080 -or
        $data.format.tags.comment -notmatch '^DesktopReplay/1,(\d+)$') { throw "Invalid streams/marker at $minute" }
    if ([Math]::Abs(([double]$video.duration*1000 - [int]$Matches[1]) - 2000) -gt 250) { throw "Marker drift at $minute" }
    $maxTail=0
    for ($track=0; $track -lt 3; ++$track) {
        $s=$data.streams[$track+1]
        $tail = 1000*([double]$video.duration - [double]$s.start_time - [double]$s.duration)
        $maxTail=[Math]::Max([double]$maxTail,[Math]::Abs($tail))
        if ($s.tags.handler_name -ne $labels[$track] -or [double]$s.start_time -gt 0.025 -or
            $tail -lt -1 -or $tail -gt 250) { throw "Track timing/role at $minute track $track" }
        foreach ($offset in @('0.300',([double]$s.duration - 0.4).ToString('F3',[cultureinfo]::InvariantCulture))) {
            $p = [Diagnostics.Process]::new()
            $p.StartInfo.FileName=$ffmpeg
            $p.StartInfo.Arguments="-nostdin -v error -ss $offset -i ""$file"" -map 0:a:$track -t 0.12 -ar 48000 -ac 1 -f f32le pipe:1"
            $p.StartInfo.UseShellExecute=$false
            $p.StartInfo.CreateNoWindow=$true
            $p.StartInfo.RedirectStandardOutput=$true
            $stream=[IO.MemoryStream]::new()
            try {
                [void]$p.Start()
                $p.StandardOutput.BaseStream.CopyTo($stream)
                $p.WaitForExit()
                if ($p.ExitCode) { throw 'Audio decode failed' }
                for ($i=0; $i -lt 3; ++$i) {
                    $level=Measure-Tone $stream.ToArray() $tones[$i]
                    if ([double]::IsNaN($level) -or [double]::IsInfinity($level) -or ($track -eq $i -and ($level -lt 0.025 -or $level -gt 0.06)) -or
                        ($track -ne $i -and $level -gt 0.001)) { throw "Tone $i level $level at $minute track $track, $offset s" }
                }
            } finally { $stream.Dispose(); $p.Dispose() }
        }
    }
    "minute=$minute verified, max audio tail difference $([Math]::Round($maxTail,2)) ms"
}
