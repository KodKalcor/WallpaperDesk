#Requires -Version 7.4
# Each movie has black/white references around eight low-to-high bits of
# the frame number on its active row. The opposite row is dark.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Directory,
    [ValidateSet('mp4','ogv')][string]$Format='mp4',
    [switch]$ShortLoop,
    [switch]$IncludeShortLoop,
    [switch]$SilentTrack
)
$ErrorActionPreference='Stop'
if ($SilentTrack -and $Format -ne 'mp4') { throw 'Silent AAC fixtures require MP4' }
$root=(Get-Item -LiteralPath $Directory).FullName
$pattern=(Get-Content -Raw -LiteralPath "$PSScriptRoot/../tests/clock-filter.txt").Trim()
$encoder=if ($Format -eq 'mp4') {
    @('-c:v','libx264','-preset','veryfast','-crf','15','-g','50','-bf','2','-movflags','+faststart')
} else {
    @('-c:v','libtheora','-q:v','9','-g','50')
}
$clips=@('clock0','clock1')
if ($IncludeShortLoop) { $clips+='loop1' }
foreach ($name in $clips) {
    $i=[int]$name.Substring($name.Length-1)
    $filter=$pattern.Replace('ROW',[string]$i)
    $path=Join-Path $root "$name.$Format"
    $seconds=if ($name -eq 'loop1' -or ($ShortLoop -and $i)) {1} else {10}
    $audio=@('-an')
    if ($SilentTrack) {
        $audio=@('-f','lavfi','-i',"anullsrc=r=48000:cl=stereo:d=$seconds",'-c:a','aac')
    }
    & ffmpeg -loglevel error -nostdin -n -f lavfi -i "nullsrc=size=320x180:rate=25:duration=$seconds" `
        @audio -vf $filter -pix_fmt yuv420p @encoder $path
    if ($LASTEXITCODE) {throw "Cannot create clock movie $i"}
    $check=& ffprobe -loglevel error -count_frames -select_streams v:0 -of json `
        -show_entries stream=nb_read_frames,avg_frame_rate,r_frame_rate,duration $path | ConvertFrom-Json
    # Ogg/Theora can expose only a nominal rate. Count the decoded frames
    # and check the stream duration in both containers.
    if ($LASTEXITCODE -or $check.streams[0].nb_read_frames -ne (25*$seconds) -or
        [Math]::Abs([double]$check.streams[0].duration-$seconds) -gt 0.001 -or
        $check.streams[0].r_frame_rate -ne '25/1' -or
        ($Format -eq 'mp4' -and $check.streams[0].avg_frame_rate -ne '25/1')) {throw "Bad clock movie $i"}
}
