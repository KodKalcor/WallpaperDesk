#Requires -Version 7.4
[CmdletBinding()]
param([string]$Build='out\x64',[switch]$Uhd,[switch]$AudioMatrix,[switch]$SaveAs)

$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$ctl=(Resolve-Path "$Build/wdctl.exe").Path
$dir=(New-Item -ItemType Directory -Path "$root/out/upscale-$([guid]::NewGuid())").FullName
$previous=$env:WALLPAPERDESK_TEST_DIR
$count=$env:WALLPAPERDESK_TEST_OUTPUTS
$env:WALLPAPERDESK_TEST_DIR=$dir
$env:WALLPAPERDESK_TEST_OUTPUTS='1'

function Invoke-ScaleCommand {
    $reply=& $ctl @args
    if ($LASTEXITCODE) {throw "wdctl command failed $args"}
    $reply | ConvertFrom-Json
}
function Test-ScaleRefusal {
    & $ctl @args 2>$null | Out-Null
    if (!$LASTEXITCODE) {throw "Unexpected success $args"}
}
function Read-ScaleAudio([string]$Path) {
    $hash=& ffmpeg.exe -nostdin -loglevel error -i $Path -vn -acodec copy -f hash -
    if ($LASTEXITCODE -or $hash -notmatch '^SHA256=[a-f0-9]{64}$') {throw 'Cannot check audio payload'}
    return $hash
}
function Test-ScaleVideo($Result,[int]$Width,[int]$Height,[int]$Frames,[bool]$Audio) {
    if (!$Result.id -or $Result.cached -or $Result.frames -ne $Frames -or
        $Result.width -ne $Width -or $Result.height -ne $Height) {throw 'Unexpected export properties'}
    $tracks=(& ffprobe.exe -v error -show_streams -of json $Result.path | ConvertFrom-Json).streams
    $v=$tracks | Where-Object codec_type -eq video
    $a=$tracks | Where-Object codec_type -eq audio
    if ($LASTEXITCODE -or $v.codec_name -ne 'h264' -or $v.width -ne $Width -or $v.height -ne $Height -or
        $v.r_frame_rate -ne '24/1' -or [int]$v.nb_frames -ne $Frames -or [double]$v.start_time -gt 0.001 -or
        [Math]::Abs([double]$v.duration-$Frames/24) -gt 0.01 -or $v.color_space -ne 'bt709' -or
        $Audio -ne [bool]$a -or ($Audio -and ($a.codec_name -ne 'aac' -or [double]$a.start_time -gt 0.01))) {
        throw "Unexpected tracks $($tracks|ConvertTo-Json -Compress)"
    }
    Write-Output "$Width x $Height, $Frames frames, 24 fps, BT.709, audio $Audio"
}

try {
    $inputFile=Join-Path $dir 'Пробный ролик.mp4'
    & ffmpeg.exe -nostdin -v error -f lavfi -i 'testsrc2=size=640x360:rate=24' `
        -f lavfi -i 'anullsrc=cl=stereo:r=48000' -t 2 -c:v libx264 -preset fast -threads 2 `
        -colorspace bt709 -color_range tv -c:a aac $inputFile
    if ($LASTEXITCODE) {throw 'Cannot generate source'}
    $original=(Get-FileHash -LiteralPath $inputFile).Hash
    if ($SaveAs) {
        $gui=(Resolve-Path "$Build/wd_gui_test.exe").Path
        Push-Location -LiteralPath $dir
        try {
            $messages=& $gui --save-as $inputFile 2>&1
            $exitCode=$LASTEXITCODE
        } finally {Pop-Location}
        # Downstream logging may use paths relative to the caller.
        $messages
        if ($exitCode) {throw 'Save As or playlist UI failed'}
    }
    $id=(Invoke-ScaleCommand add $inputFile).id
    $master=Invoke-ScaleCommand upscale $id 2x
    Test-ScaleVideo $master 1280 720 48 $true
    if ((Read-ScaleAudio $inputFile) -ne (Read-ScaleAudio $master.path)) {throw 'AAC packets changed'}
    & "$PSScriptRoot/test-aac-packets.ps1" $inputFile $master.path
    $when=(Get-Item -LiteralPath $master.path).LastWriteTimeUtc
    $item=Invoke-ScaleCommand list | Where-Object id -eq $master.id
    if ($item.original -ne $id) {throw 'Missing source link'}
    $list=(Invoke-ScaleCommand playlist create 'Оригинал и копия' daily).id
    Invoke-ScaleCommand playlist add $list $master.id 5 cover 06:00 | Out-Null
    $old=Invoke-ScaleCommand playlist add $list $master.id 37 contain 19:45
    Test-ScaleRefusal playlist restore $list 0
    Test-ScaleRefusal playlist restore $list 3
    $reply=Invoke-ScaleCommand playlist restore $list 2
    if ($reply.asset -ne $id -or $reply.revision -ne $old.revision+1) {throw 'Unexpected restore reply'}
    Test-ScaleRefusal playlist restore $list 2
    $check=Invoke-ScaleCommand playlist show $list
    $step=$check.steps[1]
    if ($check.steps[0].asset -ne $master.id -or $step.asset -ne $id -or $step.seconds -ne 37 -or
        $step.at -ne '19:45' -or $step.fit -ne 'contain' -or $check.revision -ne $reply.revision) {
        throw 'Restore changed a different step or lost its settings'
    }
    Invoke-ScaleCommand playlist delete $list | Out-Null
    Write-Output 'Restore original by playlist position preserves fit, time, duration and other occurrences'
    $cached=Invoke-ScaleCommand upscale $id 720 balanced
    if (!$cached.cached -or $cached.frames -or $cached.id -ne $master.id -or $cached.path -ne $master.path -or
        (Get-Item -LiteralPath $master.path).LastWriteTimeUtc -ne $when) {throw 'Rendered twice'}
    # This directory has no DeskVideo.exe. Only a previously verified and
    # unchanged copy may succeed without starting the decoder.
    $only=Join-Path $dir 'wdctl.exe'
    Copy-Item -LiteralPath $ctl -Destination $only
    $hit=& $only upscale $id 720 | ConvertFrom-Json
    if ($LASTEXITCODE -or !$hit.cached -or $hit.frames -or $hit.id -ne $master.id) {
        throw 'Indexed file unexpectedly required a decoder'
    }
    [IO.File]::SetLastWriteTimeUtc($master.path,$when.AddSeconds(5))
    Test-ScaleRefusal upscale $id 720
    [IO.File]::SetLastWriteTimeUtc($master.path,$when)
    Invoke-ScaleCommand remove $master.id | Out-Null
    & $only upscale $id 720 2>$null | Out-Null
    if (!$LASTEXITCODE) {throw 'Unindexed file skipped the decoder check'}
    $master=Invoke-ScaleCommand upscale $id 720
    if (!$master.cached -or $master.frames -or $master.path -ne $cached.path -or
        (Get-Item -LiteralPath $master.path).LastWriteTimeUtc -ne $when) {throw 'Could not re-index MP4'}
    $item=Invoke-ScaleCommand list | Where-Object id -eq $master.id
    if (!$item -or $item.original) {throw 'Guessed a source for an unindexed file'}
    Write-Output 'Indexed hit required no decoder, changed file rejected, removed card re-probed'
    Test-ScaleRefusal upscale $id 2x sharp $inputFile
    Test-ScaleRefusal upscale $id 2x sharp $master.path
    Test-ScaleRefusal upscale $id 720 soft "$dir/bad.webm"
    Test-ScaleRefusal upscale $master.id 720
    $portrait="$dir/vertical.mp4"
    & ffmpeg.exe -nostdin -v error -display_rotation 90 -i $inputFile -an -c:v copy $portrait
    if ($LASTEXITCODE) {throw 'Cannot rotate source'}
    $rotated=(Invoke-ScaleCommand add $portrait).id
    $vertical=Invoke-ScaleCommand upscale $rotated 1080 sharp "$dir/Вертикально.mp4"
    $item=Invoke-ScaleCommand list | Where-Object id -eq $vertical.id
    if ($item.original -ne $rotated) {throw 'Missing source for Save As'}
    Test-ScaleVideo $vertical 1080 1920 48 $false
    $compare=& ffmpeg.exe -nostdin -i $vertical.path -i $portrait -filter_complex `
        '[1:v]scale=1080:1920[ref];[0:v][ref]ssim=shortest=1' -f null - 2>&1 | ForEach-Object {"$_"}
    if ($LASTEXITCODE -or ($compare -join ' ') -notmatch 'All:([0-9.]+)' -or [double]$Matches[1] -lt 0.92) {
        throw 'Incorrect rotation or image content'
    }
    Write-Output "Portrait SSIM $($Matches[1])"
    if ($Uhd) {
        $large=Invoke-ScaleCommand upscale $id 2160 soft
        Test-ScaleVideo $large 3840 2160 48 $true
        & "$PSScriptRoot/test-aac-packets.ps1" $inputFile $large.path
    }
    if ($AudioMatrix) {
        foreach ($rate in 44100,48000) {
            foreach ($seconds in 1,2,10) {
                $path=Join-Path $dir "audio-$rate-$seconds.mp4"
                $scale=if ($seconds -eq 2) {1000} else {$rate}
                & ffmpeg.exe -nostdin -loglevel error -n -f lavfi -i "color=c=gray:size=320x180:r=25:d=$seconds" `
                    -f lavfi -i "anullsrc=cl=stereo:r=$($rate):d=$seconds" -c:v libx264 -preset fast -threads 2 `
                    -c:a aac -movie_timescale $scale $path
                if ($LASTEXITCODE) {throw 'Cannot generate AAC fixture'}
                $before=(Get-FileHash -LiteralPath $path).Hash
                $asset=Invoke-ScaleCommand add $path
                $copy=Invoke-ScaleCommand upscale $asset.id 2x
                if ($copy.frames -ne 25*$seconds -or $copy.cached -or !$copy.path) {throw 'Missing AAC export'}
                & "$PSScriptRoot/test-aac-packets.ps1" $path $copy.path
                $time=& ffprobe.exe -v error -show_entries format=duration -of csv=p=0 $copy.path
                if ($LASTEXITCODE -or [Math]::Abs([double]$time-$seconds) -gt 0.00005) {
                    throw "Container duration $time differs from the intended $seconds seconds"
                }
                if ((Get-FileHash -LiteralPath $path).Hash -ne $before) {throw 'Changed AAC fixture'}
            }
        }
    }
    Invoke-ScaleCommand start | Out-Null
    Invoke-ScaleCommand apply 1 $master.id | Out-Null
    $limit=[DateTime]::UtcNow.AddSeconds(12)
    do {
        $s=(Invoke-ScaleCommand status).screens[0]
        if ($s.pid -and $s.frames -ge 5 -and $s.media_ms -ge 100) {break}
        Start-Sleep -Milliseconds 50
    } while ([DateTime]::UtcNow -lt $limit)
    if (!$s.pid -or $s.frames -lt 5 -or $s.error -ne '0x00000000') {throw 'Playback of exported clip failed'}
    if ((Get-FileHash -LiteralPath $inputFile).Hash -ne $original) {throw 'Original file changed'}
    if (Get-ChildItem -LiteralPath $dir -Recurse -Filter '*.part.mp4') {throw 'Temporary file left over'}
    Write-Output 'Cache, overwrite protection, exact AAC, orientation, original and playback OK'
} finally {
    try { & $ctl quit 2>$null | Out-Null } finally {
        $env:WALLPAPERDESK_TEST_DIR=$previous
        $env:WALLPAPERDESK_TEST_OUTPUTS=$count
    }
}
