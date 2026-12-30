#Requires -Version 7.4
[CmdletBinding()]
param([string]$Build='out\x64',[switch]$Audio)

$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$ctl=(Resolve-Path "$Build/wdctl.exe").Path
$dir=(New-Item -ItemType Directory -Path "$root/out/resume-$([guid]::NewGuid())").FullName
$previous=$env:WALLPAPERDESK_TEST_DIR
$count=$env:WALLPAPERDESK_TEST_OUTPUTS
$env:WALLPAPERDESK_TEST_DIR=$dir
$env:WALLPAPERDESK_TEST_OUTPUTS='2'

function Invoke-ResumeCommand {
    $reply=& $ctl @args
    if ($LASTEXITCODE) {throw "wdctl command failed $args"}
    $reply | ConvertFrom-Json
}
function Wait-ResumeFrame([int]$minimum) {
    $limit=[DateTime]::UtcNow.AddSeconds(15)
    do {
        $state=Invoke-ResumeCommand status
        $s=$state.screens[0]
        $other=$state.screens[1]
        if ($s.error -ne '0x00000000' -or $s.audio -eq 'error') {
            throw "Playback failed $($s.error), $($s.audio_error)"
        }
        if (!$state.switching -and !$s.pending -and $s.pid -and $s.frames -ge 2 -and
            $s.media_ms -ge $minimum -and (!$Audio -or ($s.audio -eq 'playing' -and $s.audio_frames -gt 0))) {
            if ($other.pid -ne $s.pid -or $other.layout -ne 'span' -or $other.audio_frames) {throw 'Group routing'}
            return $s
        }
        Start-Sleep -Milliseconds 45
    } while ([DateTime]::UtcNow -lt $limit)
    throw "Timeout $($s|ConvertTo-Json -Compress)"
}
function Stop-ResumeHost {
    $before=(Invoke-ResumeCommand status).screens[0]
    $process=Get-Process -Id $before.pid
    Invoke-ResumeCommand unload | Out-Null
    if (!$process.WaitForExit(4000)) {throw 'Renderer kept running after unload'}
    $s=(Invoke-ResumeCommand status).screens
    if ($s[0].pid -or $s[1].pid -or $s[0].media_ms -lt 1000 -or $s[0].media_ms -ne $s[1].media_ms) {
        throw 'Position not retained on the entire group'
    }
    return $s[0]
}

try {
    $path=Join-Path $dir 'moving.mp4'
    & ffmpeg.exe -nostdin -loglevel error -f lavfi -i 'testsrc2=size=640x360:rate=24' `
        -f lavfi -i 'anullsrc=cl=stereo:r=48000' -t 8 '-c:v' libx264 -preset veryfast -threads 2 `
        -g 72 -sc_threshold 0 '-c:a' aac $path
    if ($LASTEXITCODE) {throw 'Cannot generate test video'}
    $id=(Invoke-ResumeCommand add $path).id
    $list=(Invoke-ResumeCommand playlist create 'Resume' loop).id
    # Deliberately use the same video twice. A different step starts at the beginning.
    Invoke-ResumeCommand playlist add $list $id 30 cover | Out-Null
    Invoke-ResumeCommand playlist add $list $id 60 contain | Out-Null
    Invoke-ResumeCommand start | Out-Null
    if ($Audio) {Invoke-ResumeCommand config sound on | Out-Null}
    Invoke-ResumeCommand group span all playlist $list | Out-Null
    $before=Wait-ResumeFrame 1300
    Invoke-ResumeCommand pause | Out-Null
    Start-Sleep -Milliseconds 150
    $still=(Invoke-ResumeCommand status).screens[0]
    Start-Sleep -Milliseconds 300
    $frozen=(Invoke-ResumeCommand status).screens[0]
    if ($frozen.pid -ne $before.pid -or $frozen.media_ms -ne $still.media_ms -or
        $still.remaining_ms -ne $frozen.remaining_ms -or $still.requests -ne $frozen.requests) {
        throw 'Manual pause did not freeze playback and timer'
    }
    foreach ($phase in 1,2) {
        $saved=Stop-ResumeHost
        if ($phase -eq 1 -and $saved.media_ms -ne $frozen.media_ms) {throw 'Paused frame lost'}
        Start-Sleep -Milliseconds 450
        $held=(Invoke-ResumeCommand status).screens[0]
        if ($held.remaining_ms -ne $saved.remaining_ms -or !$held.remaining_ms) {throw 'Timer drift while unloaded'}
        Invoke-ResumeCommand auto | Out-Null
        $live=Wait-ResumeFrame ($saved.media_ms+100)
        if ([Math]::Abs($live.start_ms-$saved.media_ms) -gt 1 -or $live.position -ne 1 -or
            $live.remaining_ms -ge $saved.remaining_ms -or $live.remaining_ms -lt $saved.remaining_ms-2000) {
            throw "Resume mismatch $($saved.media_ms) -> $($live.start_ms), timer $($saved.remaining_ms) -> $($live.remaining_ms)"
        }
        Write-Output "Restored $($live.start_ms) ms, $($live.remaining_ms) ms remaining, audio $($live.audio)"
    }
    $null=Stop-ResumeHost
    Invoke-ResumeCommand next 2 | Out-Null
    Invoke-ResumeCommand auto | Out-Null
    $next=Wait-ResumeFrame 1100
    if ($next.position -ne 2 -or $next.start_ms -gt 100 -or $next.remaining_ms -lt 50000) {throw 'Next step inherited position'}
    $null=Stop-ResumeHost
    Invoke-ResumeCommand apply 1 $id | Out-Null
    Invoke-ResumeCommand auto | Out-Null
    $first=Wait-ResumeFrame 1100
    if ($first.playlist -or $first.start_ms -gt 100) {throw 'New assignment inherited position'}
    Write-Output 'Two panels, one decoder, pause, unload, resume, skip and explicit reapply OK'
} finally {
    try { & $ctl quit | Out-Null } finally {
        $env:WALLPAPERDESK_TEST_DIR=$previous
        $env:WALLPAPERDESK_TEST_OUTPUTS=$count
    }
}
