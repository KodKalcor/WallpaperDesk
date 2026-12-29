#Requires -Version 7.4
[CmdletBinding()]
param([string]$Build='out\release')
$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
$ctl=(Resolve-Path (Join-Path $Build 'wdctl.exe')).Path
$dir=Join-Path $root ('out\sound-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $dir | Out-Null
$previous=$env:WALLPAPERDESK_TEST_DIR
$env:WALLPAPERDESK_TEST_DIR=$dir
function Invoke-DeskTest {
    $reply=& $ctl @args
    if ($LASTEXITCODE) {throw "wdctl operation failed ($LASTEXITCODE)"}
    return ($reply | ConvertFrom-Json)
}
function Wait-DeskSound([int]$index,[string]$expected,[int]$asset) {
    $limit=[DateTime]::UtcNow.AddSeconds(12)
    do {
        $screen=(Invoke-DeskTest status).screens[$index]
        if (!$screen.pending -and $screen.asset -eq $asset -and $screen.audio -eq $expected) {
            return $screen
        }
        if ($screen.audio -eq 'error') {throw ("Audio error "+$screen.audio_error)}
        Start-Sleep -Milliseconds 80
    } while ([DateTime]::UtcNow -lt $limit)
    throw ("Expected $expected on screen "+($index+1)+", got "+$screen.audio)
}
try {
    $plain=Join-Path $dir 'plain.mp4'
    $silent=Join-Path $dir 'silent.mp4'
    & ffmpeg -loglevel error -nostdin -f lavfi -i 'color=c=navy:s=1280x720:r=24' -t 2 -c:v libx264 -pix_fmt yuv420p -an $plain
    if ($LASTEXITCODE) {throw 'H.264 fixture failed'}
    & ffmpeg -loglevel error -nostdin -i $plain -f lavfi -i 'anullsrc=r=48000:cl=stereo' -t 2 -c:v copy -c:a aac $silent
    if ($LASTEXITCODE) {throw 'Silent AAC fixture failed'}
    $a=(Invoke-DeskTest add $silent).id
    $b=(Invoke-DeskTest add $plain).id
    $state=Invoke-DeskTest start
    if ($state.sound -or $state.volume -ne 25) {throw 'Fresh profile must default to muted'}
    Invoke-DeskTest apply 1 $a | Out-Null
    $screen=Wait-DeskSound 0 off $a
    if ($screen.audio_frames) {throw 'Muted player submitted audio'}
    Invoke-DeskTest config sound on | Out-Null
    $screen=Wait-DeskSound 0 playing $a
    Start-Sleep -Milliseconds 2300
    $loop=Wait-DeskSound 0 playing $a
    if ($loop.audio_frames-$screen.audio_frames -lt 90000 -or $loop.frames -le $screen.frames) {
        throw 'Playback did not span a loop'
    }
    Invoke-DeskTest pause | Out-Null
    $frozen=Wait-DeskSound 0 off $a
    Start-Sleep -Milliseconds 300
    $still=Wait-DeskSound 0 off $a
    if ($still.audio_frames -ne $frozen.audio_frames -or $still.frames -ne $frozen.frames) {throw 'Pause failed'}
    Invoke-DeskTest auto | Out-Null
    Wait-DeskSound 0 playing $a | Out-Null
    Invoke-DeskTest config volume 0 | Out-Null
    Wait-DeskSound 0 off $a | Out-Null
    Invoke-DeskTest config volume 37 | Out-Null
    Wait-DeskSound 0 playing $a | Out-Null
    if ($state.screens.Count -gt 1) {
        Invoke-DeskTest apply 2 $a | Out-Null
        $second=Wait-DeskSound 1 off $a
        if ($second.audio_frames) {throw 'Unexpected second audio stream'}
        Invoke-DeskTest config speaker 2 | Out-Null
        Wait-DeskSound 0 off $a | Out-Null
        Wait-DeskSound 1 playing $a | Out-Null
        Invoke-DeskTest config speaker 1 | Out-Null
        Wait-DeskSound 1 off $a | Out-Null
    }
    Invoke-DeskTest apply 1 $b | Out-Null
    $noTrack=Wait-DeskSound 0 no_track $b
    if (!$noTrack.frames -or $noTrack.audio_frames) {throw 'Silent video failed'}
    Write-Output 'Silent AAC, loop, pause, volume, screen selection and missing-track checks passed'
} finally {
    try { & $ctl quit | Out-Null } finally { $env:WALLPAPERDESK_TEST_DIR=$previous }
}
