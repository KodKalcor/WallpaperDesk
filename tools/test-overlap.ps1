#Requires -Version 7.4
[CmdletBinding()]
param(
    [string]$Build='out\x64',
    [ValidateRange(4,100000)][int]$Transitions=40,
    [switch]$BlockPhoto
)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$program=(Resolve-Path "$Build/wd_soak_test.exe").Path
$dir=New-Item -ItemType Directory -Path "$root/out/overlap-$([guid]::NewGuid())"
Write-Output "Logs: $dir"
Push-Location $dir
try {
    foreach ($fps in 24,30) {
        & ffmpeg.exe -nostdin -loglevel error -f lavfi -i "testsrc2=size=640x360:rate=$fps" `
            -f lavfi -i 'anullsrc=cl=stereo:r=48000' -t 8 '-c:v' libx264 -preset veryfast `
            -threads 2 -g 48 -sc_threshold 0 '-c:a' aac "motion-$fps.mp4"
        if ($LASTEXITCODE) {throw 'Failed to prepare silent video'}
    }
    $scenario=if ($BlockPhoto) {'--locked-photo'} else {'--overlap'}
    & $program $scenario $Transitions "$root/examples/Горное озеро.png" "$root/examples/Морской ветер.png" `
        motion-24.mp4 motion-30.mp4 | Tee-Object -FilePath "$dir/measurements.txt"
    if ($LASTEXITCODE) {throw "Transition test failed ($LASTEXITCODE)"}
} finally {
    Pop-Location
}
