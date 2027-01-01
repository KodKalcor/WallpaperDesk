#Requires -Version 7.4
[CmdletBinding()]
param(
    [string]$Build='out\x64',
    [switch]$WebM,
    [switch]$Upscale
)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$dir=(New-Item -ItemType Directory -Path "$root/out/video-time-$([guid]::NewGuid())").FullName
$test=(Resolve-Path "$Build/wd_video_time_test.exe").Path
$ctl=(Resolve-Path "$Build/wdctl.exe").Path
$previous=$env:WALLPAPERDESK_TEST_DIR
$outputs=$env:WALLPAPERDESK_TEST_OUTPUTS
$env:WALLPAPERDESK_TEST_DIR=$dir
$env:WALLPAPERDESK_TEST_OUTPUTS='1'

function Test-VideoPeriod([string]$name,[string]$rate,[int]$frames,[int]$ms,[string]$filter='', [string]$audio='aac') {
    $source=Join-Path $dir $name
    $encode=if($name.EndsWith('.webm')){
        @('-c:v','libvpx-vp9','-deadline','realtime','-cpu-used','7')
    }else{
        @('-c:v','libx264','-preset','fast')
    }
    $options=if($filter){@('-vf',$filter,'-fps_mode','vfr')}else{@()}
    & ffmpeg.exe -nostdin -loglevel error -n -f lavfi -i "testsrc2=size=320x180:r=$($rate):d=1" `
        -f lavfi -i 'anullsrc=cl=stereo:r=48000:d=1' '-c:a' $audio @options @encode -threads 2 -g 24 $source
    if($LASTEXITCODE){throw "Generate $name"}
    $asset=& $ctl add $source |ConvertFrom-Json
    if($LASTEXITCODE -or $asset.duration_ms -ne $ms){throw "Catalog duration $name $($asset.duration_ms) expected $ms ms"}
    Write-Output $name
    & $test $source $frames $ms
    if($LASTEXITCODE){throw "Source playback and seeks $name"}
    if($Upscale){
        $times=if($name.StartsWith('late.')){133,433,700}
            elseif($name.StartsWith('early.')){100,500,833}
            elseif($name.StartsWith('hold.')){133,300,833}
        if($times){
            & "$Build/wd_compare_video_test.exe" $asset.id --time @times
            if($LASTEXITCODE){throw "Preview $name"}
        }
        $copy=& $ctl upscale $asset.id 2x |ConvertFrom-Json
        if($LASTEXITCODE -or $copy.frames -ne $frames -or $copy.cached -ne 0){throw "Export $name $($copy.error)"}
        Write-Output "$name 2x"
        & $test $copy.path $frames $ms
        if($LASTEXITCODE){throw "Upscaled playback and seeks $name"}
    }
}
try {
    Write-Output "Data $dir"
    # Vary the cadence before and after the midpoint. Both end with a 1/30 s sample.
    Test-VideoPeriod 'late.mp4' '30' 24 933 "select='lt(n,21)+not(mod(n,3))'"
    Test-VideoPeriod 'early.mp4' '30' 16 1000 "select='gt(n,20)+not(mod(n,3))'"
    Test-VideoPeriod 'hold.mp4' '30' 22 1000 "select='lt(n,10)+gt(n,17)'"
    Test-VideoPeriod 'film.mp4' '24000/1001' 24 1001
    Test-VideoPeriod 'broadcast.mp4' '30000/1001' 30 1001
    Test-VideoPeriod 'fast.mp4' '60000/1001' 60 1001
    Test-VideoPeriod 'slow.mp4' '5' 5 1000
    Test-VideoPeriod 'aac-tail.mkv' '24' 24 1000
    Test-VideoPeriod 'ntsc.mkv' '30000/1001' 30 1001
    Test-VideoPeriod 'late.mkv' '30' 24 933 "select='lt(n,21)+not(mod(n,3))'"
    Test-VideoPeriod 'early.mkv' '30' 16 1000 "select='gt(n,20)+not(mod(n,3))'"
    if($WebM){
        Test-VideoPeriod 'late.webm' '30' 24 933 "select='lt(n,21)+not(mod(n,3))'" 'libopus'
        Test-VideoPeriod 'early.webm' '30' 16 1000 "select='gt(n,20)+not(mod(n,3))'" 'libopus'
        Test-VideoPeriod 'opus.webm' '24' 24 1000 '' 'libopus'
        Test-VideoPeriod 'fractional.webm' '30000/1001' 30 1001 '' 'libopus'
        Test-VideoPeriod 'vorbis.webm' '30000/1001' 30 1001 '' 'libvorbis'
    }
} finally {
    $env:WALLPAPERDESK_TEST_DIR=$previous
    $env:WALLPAPERDESK_TEST_OUTPUTS=$outputs
}
