#Requires -Version 7.4
param([string]$Build='out\release',[string]$Output='examples')
$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
$buildDir=Join-Path $root $Build
$outDir=Join-Path $root $Output
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
& cmake --build $buildDir --target wd_motion
if ($LASTEXITCODE) { throw 'Build failed' }
$themes=[ordered]@{north='Северное сияние';silk='Шёлковые нити';dunes='Закат в пустыне'}
foreach ($theme in $themes.Keys) {
    $file=Join-Path $outDir ($themes[$theme]+'.mp4')
    if (Test-Path -LiteralPath $file) { throw "Output already exists $file" }
    & (Join-Path $buildDir 'wd_motion.exe') $theme |
        ffmpeg.exe -loglevel error -n -f rawvideo -pixel_format rgb24 -video_size 1280x720 -framerate 24 -i - `
        -an -vf 'scale=out_color_matrix=bt709,format=yuv420p' -colorspace bt709 -color_trc bt709 -color_primaries bt709 `
        -c:v libx264 -threads 5 -preset medium -profile:v high -level:v 4.0 -crf 17 -movflags +faststart -frames:v 240 $file
    if ($LASTEXITCODE) { throw "Encoding failed $file" }
    Get-Item -LiteralPath $file | Select-Object Name,Length
}
