#Requires -Version 7.4
[CmdletBinding()]
param([string]$Build='out\x64')
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$dir=New-Item -ItemType Directory -Path "$root/out/panels-$([guid]::NewGuid())"
$media="$dir/panels.mp4"
& ffmpeg.exe -v error -f lavfi -i 'color=c=red:size=640x320:rate=30,drawbox=x=320:y=0:w=320:h=320:color=blue:t=fill' `
    -t 1 -an -c:v libx264 -pix_fmt yuv420p -g 30 $media
if ($LASTEXITCODE) {throw 'Failed to prepare media'}
& "$Build/wd_panels_test.exe" $media
if ($LASTEXITCODE) {throw 'Panel rendering test failed'}
& "$Build/wd_group_test.exe" $media "$root/examples/Горное озеро.png"
if ($LASTEXITCODE) {throw 'Group lifecycle test failed'}

$swap="$dir/presentation.mp4"
& ffmpeg.exe -v error -f lavfi -i 'color=c=red:size=640x320:rate=30,drawbox=x=320:y=0:w=320:h=320:color=blue:t=fill' `
    -vf "hflip=enable='gte(n,12)'" -t 1 -an -c:v libx264 -pix_fmt yuv420p -g 30 $swap
if ($LASTEXITCODE) {throw 'Failed to prepare presentation test'}
& "$Build/wd_presentation_test.exe" $swap
if ($LASTEXITCODE) {throw 'Presentation readback failed'}
