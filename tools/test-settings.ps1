#Requires -Version 7.4
[CmdletBinding()]
param([string]$Build='out\x64',[string]$PreviousBuild)

$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$target=(Resolve-Path "$Build/wdctl.exe").Path
$ctl=if ($PreviousBuild) {(Resolve-Path "$PreviousBuild/wdctl.exe").Path} else {$target}
$original=$ctl
$dir=(New-Item -ItemType Directory -Path "$root/out/settings-$([guid]::NewGuid())").FullName
$previous=$env:WALLPAPERDESK_TEST_DIR
$count=$env:WALLPAPERDESK_TEST_OUTPUTS
$env:WALLPAPERDESK_TEST_DIR=$dir
$env:WALLPAPERDESK_TEST_OUTPUTS='2'
$finished=$false

function Invoke-SettingsCommand {
    $reply=& $ctl @args
    if ($LASTEXITCODE) {throw "wdctl command failed $args"}
    $reply | ConvertFrom-Json
}
function Wait-SettingsGroup {
    $limit=[DateTime]::UtcNow.AddSeconds(12)
    do {
        $state=Invoke-SettingsCommand status
        $s=$state.screens[0]
        if (!$state.switching -and !$s.pending -and $s.pid -and $s.pid -eq $state.screens[1].pid -and
            $s.playlist -eq $album -and $s.asset -eq $photo -and $s.position -eq 1) {return $state}
        Start-Sleep -Milliseconds 50
    } while ([DateTime]::UtcNow -lt $limit)
    throw 'Group and playlist settings were not restored'
}
function Stop-SettingsController {
    $process=Get-Process -Id (Invoke-SettingsCommand status).pid
    Invoke-SettingsCommand quit | Out-Null
    if (!$process.WaitForExit(5000)) {throw 'Controller did not stop'}
}

try {
    $photo=(Invoke-SettingsCommand add "$root/examples/Горное озеро.png").id
    $coast=(Invoke-SettingsCommand add "$root/examples/Морской ветер.png").id
    $album=(Invoke-SettingsCommand playlist create 'Озеро и море' loop).id
    Invoke-SettingsCommand playlist add $album $photo 180 cover | Out-Null
    Invoke-SettingsCommand playlist add $album $coast 180 contain | Out-Null
    $from=(Invoke-SettingsCommand start).version
    $fromNine=$PreviousBuild -and $from -in '0.6.0','0.6.1','0.6.2'
    $snapshot=$fromNine -or ($PreviousBuild -and $from -in '0.4.0','0.5.0')
    if ($fromNine) {
        Invoke-SettingsCommand config sync_hidden off | Out-Null
        Invoke-SettingsCommand config fade_ms 2750 | Out-Null
        Invoke-SettingsCommand config updates manual | Out-Null
    }
    Invoke-SettingsCommand config fps 24 | Out-Null
    Invoke-SettingsCommand config volume 37 | Out-Null
    Invoke-SettingsCommand config speaker 2 | Out-Null
    Invoke-SettingsCommand config battery off | Out-Null
    Invoke-SettingsCommand group span all playlist $album | Out-Null
    $null=Wait-SettingsGroup
    $profile=(Invoke-SettingsCommand profile save 'Вместе').id
    Stop-SettingsController
    $ctl=$target
    $to=(Invoke-SettingsCommand start).version
    $s=Wait-SettingsGroup
    if ($s.fps -ne 24 -or $s.volume -ne 37 -or $s.speaker -ne 2 -or $s.pause_battery -or
        $s.unload_seconds -ne 30 -or $s.screens[1].layout -ne 'span') {throw 'Initial settings lost'}
    if ($fromNine) {
        if ($s.fade_ms -ne 2750 -or $s.updates -ne 'manual' -or $s.sync_hidden -ne 0) {
            throw 'Upgrade lost existing transition, update or elapsed-time settings'
        }
    } else {
        if ($s.fade_ms -ne 5000 -or $s.updates -ne 'ask') {throw 'Unexpected transition or update defaults'}
        if ($s.sync_hidden -ne 1) {throw 'Elapsed-time synchronization not enabled by default'}
    }
    $s=Invoke-SettingsCommand config sync_hidden off
    if ($s.sync_hidden -ne 0) {throw 'Elapsed-time synchronization not disabled'}
    foreach ($value in 0,500,10000,5000,3500) {
        $s=Invoke-SettingsCommand config fade_ms $value
        if ($s.fade_ms -ne $value) {throw 'Invalid transition reply'}
    }
    foreach ($mode in 'auto','ask','manual') {
        $s=Invoke-SettingsCommand config updates $mode
        if ($s.updates -ne $mode) {throw 'Invalid update mode'}
    }
    foreach ($invalid in '-1','10001','3s','bad','9999999999999999999999999999999') {
        & $ctl config fade_ms $invalid *> $null
        if (!$LASTEXITCODE) {throw "Accepted invalid transition $invalid"}
    }
    & $ctl config updates invalid *> $null
    if (!$LASTEXITCODE) {throw 'Accepted invalid update mode'}
    Invoke-SettingsCommand profile apply $profile | Out-Null
    $null=Wait-SettingsGroup
    foreach ($value in 1,77,3600,'never') {
        $expected=if ($value -eq 'never') {0} else {$value}
        Invoke-SettingsCommand config unload_after $value | Out-Null
        $s=Invoke-SettingsCommand status
        if ($s.unload_seconds -ne $expected -or $s.speaker -ne 2 -or $s.volume -ne 37) {
            throw "Could not set $value"
        }
    }
    foreach ($invalid in '0','-1','3601','1s','on','9999999999999999999999999999999') {
        & $ctl config unload_after $invalid *> $null
        if (!$LASTEXITCODE) {throw "Accepted invalid delay $invalid"}
    }
    Stop-SettingsController
    Invoke-SettingsCommand start | Out-Null
    $s=Wait-SettingsGroup
    if ($s.unload_seconds -ne 0 -or $s.volume -ne 37 -or $s.pause_battery) {throw 'Restart lost preferences'}
    if ($s.fade_ms -ne 3500 -or $s.updates -ne 'manual') {throw 'Restart lost transition or update mode'}
    if ($s.sync_hidden -ne 0) {throw 'Restart lost elapsed-time setting'}
    Stop-SettingsController
    if ($snapshot) {
        & $original list *> $null
        if (!$LASTEXITCODE) {throw 'Previous version opened a newer database'}
        $copies=@(Get-ChildItem -LiteralPath "$dir/backup" -File)
        if ($copies.Count -ne 1 -or $copies[0].Name -ne 'library-1.db') {throw 'Unexpected backup'}
        $env:WALLPAPERDESK_TEST_DIR=(New-Item -ItemType Directory -Path "$dir/restore").FullName
        Copy-Item -LiteralPath $copies[0].FullName -Destination "$dir/restore/library.db"
        $ctl=$original
        Invoke-SettingsCommand start | Out-Null
        $s=Wait-SettingsGroup
        if ($s.version -ne $from -or $s.fps -ne 24 -or $s.volume -ne 37 -or
            $s.speaker -ne 2 -or $s.pause_battery -or $s.screens[1].layout -ne 'span') {
            throw 'Backup did not restore original state'
        }
        if ($fromNine -and ($s.fade_ms -ne 2750 -or $s.updates -ne 'manual' -or $s.sync_hidden -ne 0)) {
            throw 'Backup did not preserve the previous sync and notification settings'
        }
        Invoke-SettingsCommand profile apply $profile | Out-Null
        $null=Wait-SettingsGroup
        Stop-SettingsController
        Write-Output "Restored pre-upgrade snapshot in $from"
    } elseif (!$PreviousBuild -and (Test-Path -LiteralPath "$dir/backup")) {
        throw 'Fresh installation created an unnecessary snapshot'
    }
    $finished=$true
    Write-Output "Settings $from -> $to, group, profile, playlist and release delay OK"
    Write-Output "Test data $dir"
} finally {
    try { if (!$finished) {& $ctl quit *> $null} } finally {
        $env:WALLPAPERDESK_TEST_DIR=$previous
        $env:WALLPAPERDESK_TEST_OUTPUTS=$count
    }
}
