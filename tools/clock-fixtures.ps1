#Requires -Version 7.4
# Two silent ten-second movies. Each active row has black/white references
# around eight low-to-high bits of the frame number. The second row is dark.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Directory,
    [ValidateSet('mp4','ogv')][string]$Format='mp4'
)
$ErrorActionPreference='Stop'
$root=(Get-Item -LiteralPath $Directory).FullName
$pattern=(Get-Content -Raw -LiteralPath "$PSScriptRoot/../tests/clock-filter.txt").Trim()
$encoder=if ($Format -eq 'mp4') {
    @('-c:v','libx264','-preset','veryfast','-crf','15','-g','50','-bf','2','-movflags','+faststart')
} else {
    @('-c:v','libtheora','-q:v','9','-g','50')
}
foreach ($i in 0,1) {
    $filter=$pattern.Replace('ROW',[string]$i)
    $path=Join-Path $root "clock$i.$Format"
    & ffmpeg -loglevel error -nostdin -n -f lavfi -i 'nullsrc=size=320x180:rate=25:duration=10' `
        -vf $filter -pix_fmt yuv420p -an @encoder $path
    if ($LASTEXITCODE) {throw "Cannot create clock movie $i"}
    $check=& ffprobe -loglevel error -count_frames -select_streams v:0 -of json `
        -show_entries stream=nb_read_frames,avg_frame_rate $path | ConvertFrom-Json
    if ($LASTEXITCODE -or $check.streams[0].nb_read_frames -ne 250 -or
        $check.streams[0].avg_frame_rate -ne '25/1') {throw "Bad clock movie $i"}
}
