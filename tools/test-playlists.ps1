#Requires -Version 7.4
[CmdletBinding()]
param([string]$Build='out\release',[switch]$Video)
$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
$ctl=(Resolve-Path (Join-Path $Build 'wdctl.exe')).Path
$dir=Join-Path $root ('out\transfer-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $dir | Out-Null
$previous=$env:WALLPAPERDESK_TEST_DIR
$env:WALLPAPERDESK_TEST_DIR=Join-Path $dir 'first'
function Invoke-DeskPlan {
    $reply=& $ctl @args
    if ($LASTEXITCODE) {throw "wdctl operation failed ($LASTEXITCODE)"}
    return ($reply | ConvertFrom-Json)
}
function Confirm-DeskPlanError {
    & $ctl @args 2>$null
    if ($LASTEXITCODE -ne 1) {throw 'Expected wdctl to reject the file'}
}
try {
    $source=Join-Path $dir 'Импорт.wdlist'
    $dest=Join-Path $dir 'Экспорт.wdlist'
    $a='Горное озеро.png'
    $b='Морской ветер.png'
    Copy-Item -LiteralPath (Join-Path $root "examples\$a"),(Join-Path $root "examples\$b") -Destination $dir
    $header="WallpaperDesk/1`tdaily`n"
    $steps="0`t06:00`tcover`t$a`n120`t13:20`tcenter`t$a`n"
    [IO.File]::WriteAllText($source,$header+$steps)
    $info=Invoke-DeskPlan playlist import 'Рассвет' $source
    if ($info.count -ne 2 -or $info.mode -ne 'daily' -or @(Invoke-DeskPlan list).Count -ne 1) {
        throw 'Repeated source should create two steps and one asset'
    }
    Invoke-DeskPlan playlist export $info.id $dest
    Confirm-DeskPlanError playlist export $info.id $dest
    if ([IO.File]::ReadAllText($dest) -cne $header+$steps) {throw 'Round trip or overwrite guard failed'}
    [IO.File]::WriteAllText($source,$header+$steps+"0`t15:00`tcontain`t$b`n")
    Confirm-DeskPlanError playlist import 'Рассвет' $source
    if (@(Invoke-DeskPlan list).Count -ne 1) {throw 'Duplicate name left a partial import'}
    [IO.File]::AppendAllText($source,"0`t23:00`tstretch`tmissing.png`n")
    Confirm-DeskPlanError playlist import 'Ночь' $source
    if (@(Invoke-DeskPlan list).Count -ne 1 -or @(Invoke-DeskPlan playlist list).Count -ne 1) {
        throw 'Missing file left a partial import'
    }
    $env:WALLPAPERDESK_TEST_DIR=Join-Path $dir 'second'
    $copy=Invoke-DeskPlan playlist import 'Утро' $dest
    $item=Invoke-DeskPlan playlist show $copy.id
    if ($item.steps[1].at -ne '13:20' -or $item.steps[1].seconds -ne 120 -or
        $item.steps[1].fit -ne 'center') {throw 'Settings did not survive reimport'}
    foreach ($trigger in 'signin','theme') {
        Invoke-DeskPlan playlist mode $copy.id $trigger |Out-Null
        $eventFile=Join-Path $dir "$trigger.wdlist"
        Invoke-DeskPlan playlist export $copy.id $eventFile
        $roundtrip=Invoke-DeskPlan playlist import $trigger $eventFile
        if ($roundtrip.mode -ne $trigger -or $roundtrip.count -ne 2) {throw "Lost event $trigger"}
        if (!([IO.File]::ReadAllText($eventFile).Contains("# WallpaperDesk:$trigger"))) {throw 'Event hint missing'}
    }
    if ($Video) {
        $env:WALLPAPERDESK_TEST_DIR=Join-Path $dir 'sample'
        foreach ($name in 'Tour','Day') {
            $plan=Invoke-DeskPlan playlist import $name (Join-Path $root "examples\$name.wdlist")
            if ($plan.count -ne 6 -or @(Invoke-DeskPlan list).Count -ne 6) {throw 'Media import failed'}
        }
    }
    Write-Output 'Playlist transfer, reuse, atomic rollback and overwrite protection passed'
} finally {
    $env:WALLPAPERDESK_TEST_DIR=$previous
}
