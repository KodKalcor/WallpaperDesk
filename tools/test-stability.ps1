#Requires -Version 7.4
[CmdletBinding()]
param(
    [string]$Build='out\x64',
    [ValidateRange(10,100000)][int]$Switches=1000,
    [ValidateRange(0,172800)][int]$Seconds=7200,
    [string]$File,
    [switch]$Idle
)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$program=(Resolve-Path "$Build/wd_soak_test.exe").Path
$dir=New-Item -ItemType Directory -Path "$root/out/stability-$([guid]::NewGuid())"
if (!$File) {
    $File="$dir/pattern.mp4"
    & ffmpeg.exe -v error -f lavfi -i testsrc2=size=1920x1080:rate=30 -t 18 -c:v libx264 -preset veryfast `
        -pix_fmt yuv420p -g 60 -an $File
    if ($LASTEXITCODE) {throw 'Failed to prepare media'}
}
$File=(Resolve-Path -LiteralPath $File).Path
$count=$Switches
if ($Idle) {
    $count=0
    if (!$PSBoundParameters.ContainsKey('Seconds')) {$Seconds=300}
    if ($Seconds -lt 2) {throw 'Choose at least two seconds for idle measurement'}
}
Write-Output "Logs: $dir"
Push-Location $dir
try {
    & $program $count $Seconds "$root/examples/Горное озеро.png" "$root/examples/Морской ветер.png" $File |
        Tee-Object -FilePath "$dir/measurements.txt"
    if ($LASTEXITCODE) {throw "Stability test failed ($LASTEXITCODE)"}
} finally {
    Pop-Location
}
