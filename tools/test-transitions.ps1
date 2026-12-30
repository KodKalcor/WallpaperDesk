#Requires -Version 7.4
[CmdletBinding()]
param([string]$Build='out\x64',[switch]$Audio)

$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$ctl=(Resolve-Path "$Build/wdctl.exe").Path
$dir=(New-Item -ItemType Directory -Path "$root/out/dissolve-$([guid]::NewGuid())").FullName
$previous=$env:WALLPAPERDESK_TEST_DIR
$count=$env:WALLPAPERDESK_TEST_OUTPUTS
$env:WALLPAPERDESK_TEST_DIR=$dir
$env:WALLPAPERDESK_TEST_OUTPUTS='2'
$records=[Collections.Generic.List[object]]::new()
$clock=[Diagnostics.Stopwatch]::StartNew()

function Invoke-SceneCommand {
    $reply=& $ctl @args
    if ($LASTEXITCODE) {throw "wdctl command failed $args"}
    $reply | ConvertFrom-Json
}
function Read-Scene {
    $result=Invoke-SceneCommand status
    $s=$result.screens[0]
    $other=$result.screens[1]
    $s | Add-Member -NotePropertyName observed -NotePropertyValue $clock.ElapsedMilliseconds
    $records.Add($s)
    if ($s.error -ne '0x00000000' -or $s.audio -eq 'error') {throw "Playback failed $($s.error), $($s.audio_error)"}
    if ($other.audio_frames -or $other.incoming_audio) {throw 'Two speakers active for one group'}
    if (!$result.switching -and $s.pid -and ($s.pid -ne $other.pid -or
        $s.incoming_pid -ne $other.incoming_pid -or $other.layout -ne 'span')) {throw 'Group diverged'}
    return $s
}
function Wait-Scene([scriptblock]$Condition) {
    $limit=$clock.ElapsedMilliseconds+16000
    do {
        $s=Read-Scene
        if (& $Condition $s) {return $s}
        Start-Sleep -Milliseconds 45
    } while ($clock.ElapsedMilliseconds -lt $limit)
    throw "Timeout $Condition, last sample $($s|ConvertTo-Json -Compress)"
}
function Confirm-Overlay([int]$Source,[int]$Target,[int]$Duration) {
    $s=Wait-Scene {param($step) $step.asset -eq $Source -and $step.incoming -eq $Target -and $step.opacity -ge 60}
    if ($s.opacity -gt 190 -or $s.overlap_ms -gt $Duration -or $s.overlap_ms -lt $Duration-450 -or
        !$s.pid -or !$s.incoming_pid -or $s.incoming_pid -eq $s.pid -or !$s.incoming_frames) {
        throw "Expected a $Duration ms overlay $($s|ConvertTo-Json -Compress)"
    }
    return $s
}

try {
    # Two distinct H.264 streams with a digital-silence track. No test tones
    # are sent to the listener. The C tests exercise nonzero PCM separately.
    $clips=@()
    foreach ($filter in 'testsrc2=size=640x360:rate=24','testsrc2=size=640x360:rate=30,hflip') {
        $path=Join-Path $dir "motion-$($clips.Count).mp4"
        & ffmpeg.exe -nostdin -loglevel error -f lavfi -i $filter -f lavfi -i 'anullsrc=cl=stereo:r=48000' `
            -t 12 '-c:v' libx264 -preset veryfast -threads 2 -g 48 -sc_threshold 0 '-c:a' aac $path
        if ($LASTEXITCODE) {throw 'Could not generate video'}
        $clips+=(Invoke-SceneCommand add $path).id
    }
    $a,$b=$clips
    $photo=(Invoke-SceneCommand add "$root/examples/Горное озеро.png").id
    $second=(Invoke-SceneCommand add "$root/examples/Морской ветер.png").id
    $list=(Invoke-SceneCommand playlist create 'Перекрытие' loop).id
    Invoke-SceneCommand playlist add $list $a 0 cover | Out-Null
    Invoke-SceneCommand playlist add $list $b 0 contain | Out-Null
    Invoke-SceneCommand playlist add $list $photo 6 cover | Out-Null
    Invoke-SceneCommand playlist add $list $second 6 contain | Out-Null
    $initial=Invoke-SceneCommand start
    if ($initial.fade_ms -ne 5000 -or $initial.sound) {throw 'Unexpected defaults'}
    if ($Audio) {Invoke-SceneCommand config sound on | Out-Null}
    Invoke-SceneCommand group span all playlist $list | Out-Null
    $start=Wait-Scene {param($s) $s.asset -eq $a -and $s.frames -gt 2}
    if ($start.incoming_pid) {throw 'Unnecessary decoder before preroll'}
    $both=Confirm-Overlay $a $b 5000
    $later=Wait-Scene {param($s) $s.opacity -ge 114}
    if ($later.frames -le $both.frames -or $later.incoming_frames -le $both.incoming_frames -or
        $later.media_ms -le $both.media_ms -or $later.incoming_ms -le $both.incoming_ms) {
        throw 'A moving layer was replaced with a still frame'
    }
    if ($Audio -and ($later.audio_frames -le $both.audio_frames -or $later.incoming_audio -le $both.incoming_audio -or
        $later.gain -ge $both.gain -or $later.incoming_gain -le $both.incoming_gain -or
        [Math]::Abs($later.gain+$later.incoming_gain-65536) -gt 2400 -or
        [Math]::Abs($later.opacity/255-$later.incoming_gain/65536) -gt 0.06)) {
        throw "Gains did not follow opacity $($later|ConvertTo-Json -Compress)"
    }
    if (!$Audio -and ($later.audio_frames -or $later.incoming_audio)) {throw 'Muted track decoded'}
    Write-Output "Two live clips $($both.overlap_ms) ms, opacity $($later.opacity)/255, PCM weights $($later.gain) + $($later.incoming_gain)"
    Invoke-SceneCommand pause | Out-Null
    Start-Sleep -Milliseconds 180
    $still=Read-Scene
    Start-Sleep -Milliseconds 800
    $frozen=Read-Scene
    foreach ($field in 'frames','incoming_frames','opacity','remaining_ms','media_ms','incoming_ms','pid','incoming_pid') {
        if ($still.$field -ne $frozen.$field) {throw "Pause drift in $field"}
    }
    Invoke-SceneCommand auto | Out-Null
    $resumed=Wait-Scene {param($s) $s.opacity -gt $frozen.opacity+15}
    if ($resumed.opacity -gt $frozen.opacity+60) {throw 'Pause caused an opacity jump'}
    $next=Wait-Scene {param($s) $s.asset -eq $b}
    if ($next.pid -ne $later.incoming_pid -or $next.media_ms -lt 4600 -or $next.remaining_ms -gt 7550 -or
        $next.remaining_ms -lt 5700) {throw 'Incoming clip restarted or lost its playback credit'}
    $toPhoto=Confirm-Overlay $b $photo 3000
    if ($Audio -and ($toPhoto.gain -ge 65536 -or $toPhoto.incoming_audio)) {throw 'Video to photo audio'}
    $images=Confirm-Overlay $photo $second 3000
    if ($images.frames -ne 1 -or $images.incoming_frames -ne 1) {throw 'Photos are being redrawn'}
    $toVideo=Confirm-Overlay $second $a 3000
    if ($Audio -and (!$toVideo.incoming_audio -or $toVideo.gain)) {throw 'Photo to video audio'}
    Write-Output "Clip to photo $($toPhoto.overlap_ms) ms, photos $($images.overlap_ms) ms, photo to clip $($toVideo.overlap_ms) ms"
    $null=Wait-Scene {param($s) $s.asset -eq $a}
    Invoke-SceneCommand config fade_ms 0 | Out-Null
    Invoke-SceneCommand next 2 | Out-Null
    $cut=Wait-Scene {param($s) $s.asset -eq $b}
    if ($cut.overlap_ms -or $cut.incoming -or $cut.media_ms -gt 1000) {throw 'Disabled transition'}
    Write-Output 'Overlays, audio, pause, playback credit, grouping, loop and explicit cut OK'
} finally {
    try {
        & $ctl quit *> $null
        $records | Export-Csv -LiteralPath (Join-Path $dir 'samples.csv')
        Write-Output "Trace $dir"
    } finally {
        $env:WALLPAPERDESK_TEST_DIR=$previous
        $env:WALLPAPERDESK_TEST_OUTPUTS=$count
    }
}
