#Requires -Version 7.4
# Decode the clock markers on synthetic outputs only. The diagnostic
# wd_clock_host is never distributed as a wallpaper renderer.
[CmdletBinding()]
param([string]$Build='out\x64',[switch]$Upscale,[switch]$ShortLoop,[switch]$Windows,
      [switch]$Stall,[switch]$PastEnd,[switch]$Resident,[switch]$Preroll,[switch]$Audio,
      [string]$ExistingBuild,[switch]$Uncued,[switch]$Cadence,[switch]$DelayedSeek,[switch]$LateCadence,
      [ValidateRange(1,10000)][int]$Covers,[switch]$LateReturn,[ValidateSet(1,2)][int]$SkipCycles)
$ErrorActionPreference='Stop'
if ($DelayedSeek) { $Resident=$true }
if ($LateCadence) { $Cadence=$true }
if ($SkipCycles) { $LateReturn=$true }
if (($Covers -or $LateReturn) -and ($Cadence -or $Uncued -or $Stall -or $Preroll -or $Resident -or $PastEnd -or
    ($Covers -and $LateReturn))) {
    throw 'Use -Covers and -LateReturn as separate scenarios'
}
if ($Cadence -and ($Uncued -or $Stall -or $Preroll -or $Resident -or $PastEnd)) {
    throw 'Use -Cadence as a separate scenario'
}
if ($Uncued -and ($Stall -or $Preroll -or $Resident -or $PastEnd)) {throw 'Use -Uncued as a separate scenario'}
if ($ExistingBuild -and !$Upscale) {throw 'Use -ExistingBuild with -Upscale to prepare a previous library'}
if ($Audio -and !$Resident -and !$Preroll -and !$Cadence -and !$Covers -and !$LateReturn) {
    throw 'Use -Audio with -Resident, -Preroll, -Cadence, -Covers or -LateReturn'
}
if (($Stall -and ($PastEnd -or $Preroll)) -or ($Resident -and ($Stall -or $PastEnd -or $Preroll))) {
    throw 'Use -Stall and -Resident separately from -PastEnd and -Preroll'
}
$root=(Resolve-Path "$PSScriptRoot/..").Path
$dir=(New-Item -ItemType Directory -Path "$root/out/display-clock-$([guid]::NewGuid())").FullName
$program=(Resolve-Path "$Build/wd_display_clock_test.exe").Path
$exporter=if ($ExistingBuild) {$ExistingBuild} else {$Build}
$ctl=(Resolve-Path "$exporter/wdctl.exe").Path
$oldDir=$env:WALLPAPERDESK_TEST_DIR
$oldOutputs=$env:WALLPAPERDESK_TEST_OUTPUTS
try {
    $env:WALLPAPERDESK_TEST_OUTPUTS='2'
    $env:WALLPAPERDESK_TEST_DIR=$dir
    & "$PSScriptRoot/clock-fixtures.ps1" -Directory $dir -ShortLoop:$ShortLoop -SilentTrack:($Audio -or $ExistingBuild)
    $movies=@("$dir/clock0.mp4","$dir/clock1.mp4")
    if ($Upscale) {
        for ($i=0;$i -lt 2;$i++) {
            $source=& $ctl add $movies[$i] | ConvertFrom-Json
            if ($LASTEXITCODE -or !$source.id) {throw 'Failed to import a marker movie'}
            $copy=& $ctl upscale $source.id 2x | ConvertFrom-Json
            $frames=if ($ShortLoop -and $i) {25} else {250}
            if ($LASTEXITCODE -or $copy.frames -ne $frames -or $copy.cached -or !$copy.path) {
                throw 'Expected a fresh MP4 with every input frame'
            }
            $movies[$i]=$copy.path
        }
        if (!$ExistingBuild) {
            $env:WALLPAPERDESK_TEST_DIR=(New-Item -ItemType Directory -Path "$dir/converted").FullName
        }
    }
    if ($ShortLoop) { $movies+='--short-loop' }
    if ($Stall) { $movies+='--stall' }
    if ($PastEnd) { $movies+='--past-end' }
    if ($Resident) { $movies+='--resident' }
    if ($DelayedSeek) { $movies+='--delayed-seek' }
    if ($Preroll) { $movies+='--preroll' }
    if ($Uncued) { $movies+='--uncued' }
    if ($LateCadence) { $movies+='--late-cadence' }
    elseif ($Cadence) { $movies+='--cadence' }
    if ($Covers) { $movies+=@('--covers',[string]$Covers) }
    if ($SkipCycles) { $movies+=@('--skip-cycles',[string]$SkipCycles) }
    elseif ($LateReturn) { $movies+='--late-return' }
    if ($Audio) { $movies+='--silent-track' }
    if ($Windows) { $movies+='--windows' }
    & $program @movies 2>&1 | Tee-Object -FilePath "$dir/frames.log"
    if ($LASTEXITCODE) {throw "Desktop clock check failed ($LASTEXITCODE). See $dir/frames.log"}
} finally {
    $env:WALLPAPERDESK_TEST_DIR=$oldDir
    $env:WALLPAPERDESK_TEST_OUTPUTS=$oldOutputs
}
