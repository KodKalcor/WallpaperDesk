#Requires -Version 7.4
[CmdletBinding()]
param([string]$Build='out\x64',[switch]$Extended)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$dir=(New-Item -ItemType Directory -Path "$root/out/photos-$([guid]::NewGuid())").FullName
$test=(Resolve-Path "$Build/wd_photos_test.exe").Path
$pattern='color=c=red:size=640x360,drawbox=x=320:y=0:w=320:h=360:color=blue:t=fill'
function New-PhotoFixture {
    & ffmpeg.exe -nostdin -loglevel error @args
    if ($LASTEXITCODE) {throw "Unable to generate $($args[-1])"}
}
function Test-PhotoFixture([string]$name,[string]$mode='normal') {
    & $test "$dir/$name" $mode
    if ($LASTEXITCODE) {throw "Failed to verify $name ($mode)"}
}
foreach ($ext in 'png','bmp','jpg','tiff') {
    $settings=if ($ext -eq 'tiff') {@('-pix_fmt','rgb24','-compression_algo','raw')} else {@('-threads','2')}
    New-PhotoFixture -f lavfi -i $pattern '-frames:v' 1 @settings "$dir/check.$ext"
    Test-PhotoFixture "check.$ext"
}
# APP1 Exif with a little-endian IFD containing only orientation 6 (90 degrees clockwise).
[byte[]]$jpg=[IO.File]::ReadAllBytes("$dir/check.jpg")
[byte[]]$tag=0xff,0xe1,0,34,69,120,105,102,0,0,73,73,42,0,8,0,0,0,1,0,18,1,3,0,1,0,0,0,6,0,0,0,0,0,0,0
[IO.File]::WriteAllBytes("$dir/turn.jpeg",[byte[]]($jpg[0..1]+$tag+$jpg[2..($jpg.Length-1)]))
Test-PhotoFixture 'turn.jpeg' 'rotate'
Copy-Item -LiteralPath "$dir/check.tiff" -Destination "$dir/turn.tif"
& tiffset.exe -s 274 6 "$dir/turn.tif"
if ($LASTEXITCODE) {throw 'tiffset failed'}
Test-PhotoFixture 'turn.tif' 'rotate'
& tiffcp.exe "$dir/check.tiff" "$dir/turn.tif" "$dir/book.tif"
if ($LASTEXITCODE) {throw 'tiffcp failed'}
Test-PhotoFixture 'book.tif' 'reject'
[IO.File]::WriteAllBytes("$dir/broken.bmp",[byte[]](66,77,0,0,0,0,0,0,0,0,0,0))
Test-PhotoFixture 'broken.bmp' 'reject'
if ($Extended) {
    New-PhotoFixture -f lavfi -i $pattern '-frames:v' 1 '-c:v' libwebp "$dir/picture.webp"
    Test-PhotoFixture 'picture.webp'
    $transparent='color=c=red:size=640x360,format=rgba,drawbox=x=320:y=0:w=320:h=360:color=blue@0:t=fill:replace=1'
    New-PhotoFixture -f lavfi -i $transparent '-frames:v' 1 '-c:v' libwebp -lossless 1 "$dir/transparent.webp"
    Test-PhotoFixture 'transparent.webp' 'alpha'
    New-PhotoFixture -f lavfi -i 'testsrc2=s=160x90:r=5' '-frames:v' 4 '-c:v' libwebp_anim "$dir/animation.webp"
    Test-PhotoFixture 'animation.webp' 'reject'
    New-PhotoFixture -f lavfi -i $pattern '-frames:v' 1 '-c:v' libaom-av1 -threads 2 -cpu-used 8 "$dir/picture.avif"
    Test-PhotoFixture 'picture.avif'
    Test-PhotoFixture 'picture.heic' 'heic'
    Copy-Item -LiteralPath "$dir/picture.heic" -Destination "$dir/picture.heif"
    Test-PhotoFixture 'picture.heif'
}
Write-Output 'Static photos, orientation and invalid input checks passed'
