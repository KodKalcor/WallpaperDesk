#Requires -Version 7.4
# Exercise the race between the Matroska end-of-stream notification and
# the last decoded audio packet. Every export receives a fresh filename.
[CmdletBinding()]
param(
    [string]$Build='out\x64',
    [ValidateRange(1,1000)][int]$Rounds=36
)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$dir=(New-Item -ItemType Directory -Path "$root/out/webm-export-$([guid]::NewGuid())").FullName
$ctl=(Resolve-Path "$Build/wdctl.exe").Path
$previous=$env:WALLPAPERDESK_TEST_DIR
$outputs=$env:WALLPAPERDESK_TEST_OUTPUTS
$env:WALLPAPERDESK_TEST_DIR=$dir
$env:WALLPAPERDESK_TEST_OUTPUTS='1'
try {
    Write-Output "Data $dir"
    foreach($seconds in '1','0.75','1.2'){
        $source=Join-Path $dir "input-$seconds.webm"
        & ffmpeg.exe -nostdin -loglevel error -n -f lavfi -i 'testsrc2=size=320x180:r=30000/1001:d=1' `
            -f lavfi -i "anullsrc=cl=stereo:r=48000:d=$seconds" '-c:a' libopus '-c:v' libvpx-vp9 `
            -deadline realtime -cpu-used 7 -threads 2 -g 24 $source
        if($LASTEXITCODE){throw 'Generate VP9/Opus'}
        $asset=& $ctl add $source |ConvertFrom-Json
        if($LASTEXITCODE -or !$asset.id){throw 'Import VP9/Opus'}
        $n=if($seconds -eq '1'){$Rounds}else{3}
        $target=[double]::Parse($seconds,[Globalization.CultureInfo]::InvariantCulture)
        for($i=0;$i -lt $n;$i++){
            $dest=Join-Path $dir "test-$seconds-$i.mp4"
            $copy=& $ctl upscale $asset.id 2x balanced $dest |ConvertFrom-Json
            if($LASTEXITCODE -or $copy.frames -ne 30 -or $copy.cached -ne 0){
                throw "Export $seconds s, iteration $i failed $($copy.error)"
            }
            $info=& ffprobe.exe -v error -show_entries stream=codec_type,codec_name,duration,nb_frames -of json $dest |ConvertFrom-Json
            if($LASTEXITCODE){throw "Probe $dest"}
            $video=$info.streams|Where-Object codec_type -eq video
            $audio=$info.streams|Where-Object codec_type -eq audio
            if($video.codec_name -ne 'h264' -or $video.nb_frames -ne 30 -or $audio.codec_name -ne 'aac' -or
                [math]::Abs([double]$audio.duration-$target) -gt .045){throw "Incomplete tracks in $dest"}
        }
        Write-Output "Opus $seconds s, VP9 30 frames, $n new MP4 exports OK"
    }
} finally {
    $env:WALLPAPERDESK_TEST_DIR=$previous
    $env:WALLPAPERDESK_TEST_OUTPUTS=$outputs
}
