#Requires -Version 7.4
[CmdletBinding()]
param([string]$Build='out\x64',[switch]$Video)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$ctl=(Resolve-Path (Join-Path $Build 'wdctl.exe')).Path
$dir=(New-Item -ItemType Directory -Path "$root/out/layout-$([guid]::NewGuid())").FullName
$previous=$env:WALLPAPERDESK_TEST_DIR
$count=$env:WALLPAPERDESK_TEST_OUTPUTS
$env:WALLPAPERDESK_TEST_DIR=$dir
$env:WALLPAPERDESK_TEST_OUTPUTS='3'
function Invoke-DeskLayout {
    $reply=& $ctl @args
    if ($LASTEXITCODE) {throw "wdctl command failed: $args"}
    $reply | ConvertFrom-Json
}
function Wait-DeskLayout {
    $limit=[DateTime]::UtcNow.AddSeconds(15)
    do {
        $state=Invoke-DeskLayout status
        $ready=!$state.switching
        foreach ($s in $state.screens) {
            if ($s.pending -or ($s.asset -and !$s.pid)) {$ready=$false}
            if ($s.error -ne '0x00000000') {throw "Screen $($s.number) failed: $($s.error)"}
        }
        if ($ready) {return $state.screens}
        Start-Sleep -Milliseconds 60
    } while ([DateTime]::UtcNow -lt $limit)
    throw 'Timed out preparing a layout'
}
function Stop-DeskLayout {
    $process=Get-Process -Id (Invoke-DeskLayout status).pid
    Invoke-DeskLayout quit | Out-Null
    if (!$process.WaitForExit(4000)) {throw 'Controller did not stop'}
}
try {
    $first=(Invoke-DeskLayout add "$root/examples/Горное озеро.png").id
    $second=(Invoke-DeskLayout add "$root/examples/Морской ветер.png").id
    $gone=Join-Path $dir 'changing.png'
    Copy-Item "$root/examples/Клёны под дождём.png" $gone
    $third=(Invoke-DeskLayout add $gone).id
    $album=(Invoke-DeskLayout playlist create 'Озеро и море' loop).id
    Invoke-DeskLayout playlist add $album $first 60 cover | Out-Null
    Invoke-DeskLayout playlist add $album $second 60 contain | Out-Null
    $s=Invoke-DeskLayout start
    if ($s.detected -ne 3 -or $s.screens[1].x -ge 0 -or $s.screens[2].y -ge 0) {throw 'Test topology'}
    Invoke-DeskLayout group span '1,2' $first cover | Out-Null
    $s=Wait-DeskLayout
    if ($s[0].pid -ne $s[1].pid -or $s[0].members -ne 3 -or $s[1].layout -ne 'span' -or $s[2].asset) {throw 'Span'}
    $profile=(Invoke-DeskLayout profile save 'Закат').id
    Invoke-DeskLayout apply 3 $third | Out-Null
    Wait-DeskLayout | Out-Null
    $bad=(Invoke-DeskLayout profile save 'Недоступный файл').id
    Invoke-DeskLayout group duplicate all playlist $album | Out-Null
    $s=Wait-DeskLayout
    if (($s.pid | Sort-Object -Unique).Count -ne 1 -or $s[2].playlist -ne $album) {throw 'Grouped playlist'}
    Invoke-DeskLayout next 2 | Out-Null
    $s=Wait-DeskLayout
    if ($s[0].position -ne 2 -or $s[1].asset -ne $second -or $s[2].members -ne 7) {throw 'Follower navigation'}
    $saved=(Invoke-DeskLayout profile save 'Повтор').id
    # Change an isolated test copy after saving. No live assignment may change.
    [IO.File]::AppendAllText($gone,'changed')
    & $ctl profile apply $bad 2>$null | Out-Null
    if (!$LASTEXITCODE) {throw 'Invalid profile accepted'}
    $s=Wait-DeskLayout
    if ($s[0].asset -ne $second -or $s[2].playlist -ne $album) {throw 'Failed profile damaged desktop'}
    Invoke-DeskLayout group single '1,3' | Out-Null
    $s=Wait-DeskLayout
    if (($s.pid | Sort-Object -Unique).Count -ne 3 -or ($s.layout -ne 'single')) {throw 'Detach'}
    Invoke-DeskLayout pause | Out-Null
    $pending=Invoke-DeskLayout profile apply $profile
    if (!$pending.switching -or $pending.screens[0].asset -ne $second) {throw 'Paused switch'}
    Invoke-DeskLayout auto | Out-Null
    $s=Wait-DeskLayout
    if ($s[2].asset -or $s[0].asset -ne $first -or $s[0].pid -ne $s[1].pid) {throw 'Saved empty screen'}
    Stop-DeskLayout
    Invoke-DeskLayout start | Out-Null
    $s=Wait-DeskLayout
    if ($s[1].layout -ne 'span' -or $s[1].pid -ne $s[0].pid) {throw 'Group after restart'}
    Invoke-DeskLayout profile apply $saved | Out-Null
    $s=Wait-DeskLayout
    if ($s[2].position -ne 2 -or $s[0].playlist -ne $album -or $s[2].layout -ne 'duplicate') {throw 'Playlist position'}
    if ($Video) {
        $clip=Join-Path $dir 'silent.mp4'
        & ffmpeg.exe -v error -f lavfi -i 'smptebars=size=1280x720:rate=30' -f lavfi -i 'anullsrc=r=48000:cl=stereo' `
            -t 2 -c:v libx264 -pix_fmt yuv420p -c:a aac $clip
        if ($LASTEXITCODE) {throw 'Video fixture failed'}
        $id=(Invoke-DeskLayout add $clip).id
        Invoke-DeskLayout config speaker 3 | Out-Null
        Invoke-DeskLayout config sound on | Out-Null
        Invoke-DeskLayout group span all $id | Out-Null
        $s=Wait-DeskLayout
        Start-Sleep -Milliseconds 1200
        $s=Wait-DeskLayout
        if (($s.pid | Sort-Object -Unique).Count -ne 1 -or $s[0].frames -lt 6 -or
            [math]::Abs($s[2].frames-$s[0].frames) -gt 1 -or $s[2].audio -ne 'playing' -or
            $s[1].audio_frames -or $s[0].audio_frames -or !$s[2].audio_frames) {throw 'Shared video or audio'}
        Invoke-DeskLayout unload | Out-Null
        Start-Sleep -Milliseconds 250
        if ((Invoke-DeskLayout status).screens.pid -ne 0) {throw 'Group remained allocated'}
        Invoke-DeskLayout auto | Out-Null
        $s=Wait-DeskLayout
        if ($s[0].pid -ne $s[2].pid) {throw 'Video reactivation'}
    }
    Stop-DeskLayout
    $env:WALLPAPERDESK_TEST_OUTPUTS='2'
    Invoke-DeskLayout start | Out-Null
    $s=Wait-DeskLayout
    if ($s.Count -ne 2 -or $s[0].members -ne 3 -or $s[0].pid -ne $s[1].pid) {throw 'Unplugged monitor'}
    Invoke-DeskLayout clear 2 | Out-Null
    $s=Wait-DeskLayout
    if ($s.asset -ne 0) {throw 'Clear group'}
    foreach ($id in $profile,$bad,$saved) {Invoke-DeskLayout profile delete $id | Out-Null}
    if (@(Invoke-DeskLayout profile list).Count) {throw 'Delete snapshots'}
    Write-Output 'Span, duplicate, list sync, split, rollback, restore, hotplug and profiles passed'
} finally {
    & $ctl quit 2>$null | Out-Null
    $env:WALLPAPERDESK_TEST_DIR=$previous
    $env:WALLPAPERDESK_TEST_OUTPUTS=$count
}
