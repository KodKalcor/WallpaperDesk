#Requires -Version 7.4
# Compare the PCM produced by the real decoder and mixer against a known
# diagnostic sequence. No playback process or audio endpoint is needed.
[CmdletBinding()]
param([string]$Build='out\x64',[switch]$Upscale,[switch]$WebM,[switch]$OpusPackets)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$dir=(New-Item -ItemType Directory -Path "$root/out/pcm-clock-$([guid]::NewGuid())").FullName
$program=(Resolve-Path "$Build/wd_pcm_clock_test.exe").Path
$ctl=(Resolve-Path "$Build/wdctl.exe").Path
$oldDir=$env:WALLPAPERDESK_TEST_DIR
$oldOutputs=$env:WALLPAPERDESK_TEST_OUTPUTS
try {
    $env:WALLPAPERDESK_TEST_OUTPUTS='2'
    $env:WALLPAPERDESK_TEST_DIR=$dir
    Write-Output "Logs: $dir"
    $cases=@(
        @{rate=48000;channels=2;encoder='aac';container='mp4'},
        @{rate=44100;channels=1;encoder='aac';container='mp4'}
    )
    if ($WebM -or $OpusPackets) {
        if (!$OpusPackets) { $cases+=@{rate=48000;channels=2;encoder='libopus';container='webm'} }
        $cases+=@{rate=48000;channels=1;encoder='libvorbis';container='webm'}
        $cases+=@{rate=44100;channels=2;encoder='libvorbis';container='webm'}
    }
    if ($OpusPackets) {
        foreach ($size in '2.5','5','10','20','40','60') {
            foreach ($channels in 1,2) {
                $cases+=@{rate=48000;channels=$channels;encoder='libopus';container='webm';size=$size}
            }
        }
    }
    foreach ($case in $cases) {
        $rate=$case.rate
        $name="$($case.encoder)-$rate"
        $extra=@()
        if ($case.size) {
            $name+="-$($case.size)ms-$($case.channels)ch"
            $extra=@('-frame_duration',$case.size)
        }
        $pcm="$dir/$name.pcm"
        $movie="$dir/$name.$($case.container)"
        & $program --create $rate $pcm
        if ($LASTEXITCODE) {throw "Cannot create $name reference"}
        $video=if ($case.container -eq 'mp4') {
            @('-c:v','libx264','-preset','veryfast','-g','50','-bf','2')
        } else {
            @('-c:v','libvpx-vp9','-deadline','realtime','-cpu-used','7','-g','50')
        }
        & ffmpeg -loglevel error -nostdin -n -f lavfi -i 'color=c=navy:s=320x180:r=25:d=10' `
            -f s16le -ar $rate -ac 1 -i $pcm @video -pix_fmt yuv420p `
            -ac $case.channels -c:a $case.encoder @extra -b:a 160k $movie
        if ($LASTEXITCODE) {throw "Cannot encode $name fixture"}
        $hash=(Get-FileHash -LiteralPath $movie).Hash
        Write-Output "$name original"
        $check=if ($case.encoder -eq 'aac') {'--aac-edit'} else {'--webm'}
        & $program $check $rate $movie
        if ($LASTEXITCODE) {throw "Audio timing failed on $name"}
        if ($case.encoder -eq 'libvorbis') {
            & ffmpeg -loglevel error -nostdin -n -i $movie -f s16le -ar $rate -ac 1 -i $pcm `
                -map 0:v:0 -map 1:a:0 -c:v copy -af "aselect='not(between(t,2.4,2.65))'" `
                -c:a libvorbis -b:a 160k "$dir/gap-$rate.webm"
            if ($LASTEXITCODE) {throw 'Cannot encode packet gap'}
            & $program --gap $rate "$dir/gap-$rate.webm"
            if ($LASTEXITCODE) {throw 'Lost an intentional audio gap'}
        }
        if ($Upscale) {
            $inputClip=& $ctl add $movie | ConvertFrom-Json
            if ($LASTEXITCODE -or !$inputClip.id) {throw "Import failed on $name"}
            $copy=& $ctl upscale $inputClip.id 2x | ConvertFrom-Json
            if ($LASTEXITCODE -or $copy.frames -ne 250 -or $copy.cached -or !$copy.path) {
                throw "No new 250-frame MP4 for $name"
            }
            Write-Output "$name copy"
            if ($case.encoder -eq 'aac') {
                & "$PSScriptRoot/test-aac-packets.ps1" $movie $copy.path
            } else { $check='--webm-copy' }
            & $program $check $rate $copy.path
            if ($LASTEXITCODE) {throw "Audio timing failed on copy of $name"}
            if ($case.encoder -eq 'libvorbis') {
                $gap=& $ctl add "$dir/gap-$rate.webm" | ConvertFrom-Json
                if ($LASTEXITCODE -or !$gap.id) {throw 'Cannot import packet gap'}
                $gapped=& $ctl upscale $gap.id 2x | ConvertFrom-Json
                if ($LASTEXITCODE -or !$gapped.path) {throw 'Cannot encode copy with packet gap'}
                & $program --gap $rate $gapped.path
                if ($LASTEXITCODE) {throw 'Lost an intentional audio gap in the copy'}
            }
        }
        if ($hash -ne (Get-FileHash -LiteralPath $movie).Hash) {throw "Changed input $name"}
    }
} finally {
    $env:WALLPAPERDESK_TEST_DIR=$oldDir
    $env:WALLPAPERDESK_TEST_OUTPUTS=$oldOutputs
}
