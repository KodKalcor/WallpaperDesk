#Requires -Version 7.4
[CmdletBinding()]
param(
    [string]$Build='out\x64',
    [ValidateSet('h264','hevc','vp9','av1')][string[]]$Codecs=@('h264','hevc','vp9','av1'),
    [switch]$Audio
)

$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$dir=(New-Item -ItemType Directory -Path "$root/out/codecs-$([guid]::NewGuid())").FullName
$test=(Resolve-Path "$Build/wd_codecs_test.exe").Path
$ctl=(Resolve-Path "$Build/wdctl.exe").Path
$previous=$env:WALLPAPERDESK_TEST_DIR
$outputs=$env:WALLPAPERDESK_TEST_OUTPUTS
$env:WALLPAPERDESK_TEST_DIR=$dir
$env:WALLPAPERDESK_TEST_OUTPUTS='2'
$pattern='color=c=red:size=640x360:rate=24,drawbox=x=320:y=0:w=320:h=360:color=blue:t=fill,'+
         'drawbox=x=0:y=350:w=640:h=10:color=white:t=fill,drawbox=x=280:y=60:w=24:h=80:color=yellow:t=fill:enable=lt(t\,1)'
$encoders=@{
    h264=@('-c:v','libx264','-preset','veryfast')
    hevc=@('-c:v','libx265','-preset','ultrafast','-x265-params','pools=2:log-level=error','-tag:v','hvc1')
    vp9=@('-c:v','libvpx-vp9','-deadline','realtime','-cpu-used','7','-row-mt','1')
    av1=@('-c:v','libaom-av1','-cpu-used','8','-row-mt','1')
}
function Invoke-CodecFixture {
    & ffmpeg.exe -nostdin -loglevel error @args
    if ($LASTEXITCODE) {throw "Cannot generate $($args[-1])"}
}
function Invoke-CodecCommand {
    $reply=& $ctl @args
    if ($LASTEXITCODE) {throw "wdctl operation failed $args"}
    return ($reply|ConvertFrom-Json)
}
function Test-CodecPlayback([string]$name,[string]$codec,[bool]$sound) {
    $path=Join-Path $dir $name
    & $test $path $codec
    if ($LASTEXITCODE) {throw "Output or timing failed for $name"}
    $asset=Invoke-CodecCommand add $path
    if ($asset.width -ne 640 -or $asset.height -ne 360 -or $asset.fps1000 -ne 24000) {
        throw "Unexpected metadata for $name $($asset | ConvertTo-Json -Compress)"
    }
    Invoke-CodecCommand apply 1 $asset.id |Out-Null
    $until=[DateTime]::UtcNow.AddSeconds(15)
    do {
        $s=(Invoke-CodecCommand status).screens[0]
        if ($s.audio -eq 'error') {throw "Sound error $($s.audio_error) for $name"}
        if (!$s.pending -and $s.asset -eq $asset.id -and $s.frames -ge 2 -and
            (!$sound -or ($s.audio -eq 'playing' -and $s.audio_frames -gt 96000))) {break}
        if ([DateTime]::UtcNow -gt $until) {throw "Playback timeout for $name $($s|ConvertTo-Json -Compress)"}
        Start-Sleep -Milliseconds 80
    } while ($true)
    if ($s.codec -ne $codec -or $s.error -ne '0x00000000' -or (!$sound -and $s.audio_frames)) {
        throw "Unexpected status $($s|ConvertTo-Json -Compress)"
    }
    if ($sound) {Write-Output "$name played through audio loop ($($s.audio_frames) silent frames)"}
}
function Test-CodecRejection([string]$name) {
    $before=(Invoke-CodecCommand status).screens[0]
    & $ctl add (Join-Path $dir $name) *> $null
    if (!$LASTEXITCODE) {throw "Accepted unsupported file $name"}
    $after=(Invoke-CodecCommand status).screens[0]
    if (!$after.pid -or $before.pid -ne $after.pid -or $before.asset -ne $after.asset) {
        throw "Changed wallpaper on rejected import $name"
    }
}
try {
    $null=Invoke-CodecCommand start
    if ($Audio) { $null=Invoke-CodecCommand config sound on }
    $adapters=(Invoke-CodecCommand gpu 640 360).adapters
    foreach($codec in $Codecs) {
        if (!($adapters|Where-Object { $_.processor -and $_."$($codec)_configs" })) {
            throw "No compatible $codec decoder on this computer. Use -Codecs to select installed decoders."
        }
        $settings=$encoders[$codec]
        $source="$dir/$codec.mp4"
        Invoke-CodecFixture -f lavfi -i $pattern -f lavfi -i 'anullsrc=cl=stereo:r=48000' -t 2 -pix_fmt yuv420p `
            -g 24 -threads 3 @settings '-c:a' aac $source
        Test-CodecPlayback "$codec.mp4" $codec $Audio.IsPresent
        Invoke-CodecFixture -i $source -an '-c:v' copy "$dir/$codec.mkv"
        Test-CodecPlayback "$codec.mkv" $codec $false
        if ($codec -in 'h264','hevc') {
            $ext=if($codec -eq 'h264'){'m4v'}else{'mov'}
            Invoke-CodecFixture -i $source -an '-c:v' copy -f $(if($ext -eq 'mov'){'mov'}else{'mp4'}) "$dir/$codec.$ext"
            Test-CodecPlayback "$codec.$ext" $codec $false
        } else {
            $encoder=if ($codec -eq 'vp9') {'libopus'} else {'libvorbis'}
            Invoke-CodecFixture -i $source '-c:v' copy '-c:a' $encoder "$dir/$codec.webm"
            Test-CodecPlayback "$codec.webm" $codec $Audio.IsPresent
        }
    }
    Invoke-CodecFixture -f lavfi -i $pattern -t 1 '-c:v' mpeg4 "$dir/other.mp4"
    Test-CodecRejection 'other.mp4'
    [IO.File]::WriteAllBytes("$dir/truncated.webm",[byte[]](0x1a,0x45,0xdf,0xa3))
    Test-CodecRejection 'truncated.webm'
    if ($Codecs -contains 'hevc') {
        $settings=$encoders.hevc
        Invoke-CodecFixture -f lavfi -i $pattern -t 1 -pix_fmt yuv420p10le @settings "$dir/main10.mp4"
        Test-CodecRejection 'main10.mp4'
    }
    Write-Output 'Unsupported and truncated media rejected, previous host still active'
} finally {
    try { & $ctl quit | Out-Null } finally {
        $env:WALLPAPERDESK_TEST_DIR=$previous
        $env:WALLPAPERDESK_TEST_OUTPUTS=$outputs
    }
}
