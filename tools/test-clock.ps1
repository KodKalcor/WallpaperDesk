#Requires -Version 7.4
[CmdletBinding()]
param(
    [string]$Build='out\x64',
    [ValidateRange(1,500)][int]$Seeks=32,
    [ValidateSet('h264','hevc','vp9','av1')][string[]]$Codecs=@('h264'),
    [switch]$Upscale,
    [switch]$Compare
)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$dir=(New-Item -ItemType Directory -Path "$root/out/clock-$([guid]::NewGuid())").FullName
$test=(Resolve-Path "$Build/wd_frames_test.exe").Path
$ctl=(Resolve-Path "$Build/wdctl.exe").Path
if ($Compare) { $preview=(Resolve-Path "$Build/wd_compare_video_test.exe").Path }
$previous=$env:WALLPAPERDESK_TEST_DIR
$outputs=$env:WALLPAPERDESK_TEST_OUTPUTS
$env:WALLPAPERDESK_TEST_DIR=$dir
$env:WALLPAPERDESK_TEST_OUTPUTS='2'
$encoders=@{
    hevc=@('-c:v','libx265','-preset','ultrafast','-x265-params','pools=2:log-level=error','-tag:v','hvc1')
    vp9=@('-c:v','libvpx-vp9','-deadline','realtime','-cpu-used','7','-row-mt','1')
    av1=@('-c:v','libaom-av1','-cpu-used','8','-row-mt','1')
}
try {
    & "$PSScriptRoot/clock-fixtures.ps1" -Directory $dir
    foreach($codec in $Codecs) {
        foreach($row in 0,1) {
            $source="$dir/clock$row.mp4"
            if ($codec -ne 'h264') {
                $movie="$dir/$codec-$row.mp4"
                $options=$encoders[$codec]
                & ffmpeg -loglevel error -nostdin -n -i $source -an -pix_fmt yuv420p -g 50 -threads 3 @options $movie
                if ($LASTEXITCODE) {throw "Cannot create $codec movie"}
                $source=$movie
            }
            & $test $source $row $Seeks
            if ($LASTEXITCODE) {throw "Output frame mismatch on $codec"}
            if ($Upscale -or $Compare) {
                $asset=& $ctl add $source |ConvertFrom-Json
                if ($LASTEXITCODE -or !$asset.id) {throw "Cannot import $codec"}
            }
            if ($Compare) {
                $stored=@(Get-ChildItem -LiteralPath $dir -File -Force -Recurse -Filter '*.mp4').Count
                & $preview $asset.id $row 0
                if ($LASTEXITCODE) {throw "Preview mismatch on $codec"}
                if ($stored -ne @(Get-ChildItem -LiteralPath $dir -File -Force -Recurse -Filter '*.mp4').Count) {
                    throw 'Preview left a file on disk'
                }
                if ($codec -eq 'h264') {
                    foreach($angle in 90,180,270) {
                        $rotated="$dir/rotated-$row-$angle.mp4"
                        & ffmpeg -loglevel error -nostdin -n -display_rotation $angle -i $source -an -c:v copy $rotated
                        if ($LASTEXITCODE) {throw "Cannot rotate $source"}
                        $rotatedAsset=& $ctl add $rotated |ConvertFrom-Json
                        if ($LASTEXITCODE -or !$rotatedAsset.id) {throw 'Cannot import rotated video'}
                        & $preview $rotatedAsset.id $row $angle
                        if ($LASTEXITCODE) {throw "Preview mismatch at angle $angle"}
                    }
                }
            }
            if ($Upscale) {
                $copy=& $ctl upscale $asset.id 2x |ConvertFrom-Json
                if ($LASTEXITCODE -or $copy.frames -ne 250 -or $copy.width -ne 640 -or
                    $copy.height -ne 360 -or $copy.cached) {throw "Unexpected $codec export"}
                & $test $copy.path $row $Seeks
                if ($LASTEXITCODE) {throw "Output frame mismatch after $codec upscale"}
            }
        }
    }
} finally {
    $env:WALLPAPERDESK_TEST_DIR=$previous
    $env:WALLPAPERDESK_TEST_OUTPUTS=$outputs
}
