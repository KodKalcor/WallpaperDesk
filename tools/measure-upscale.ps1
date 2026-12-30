#Requires -Version 7.4
# End-to-end time from launching wdctl to an indexed, playable file. The
# import and file inspection are outside this interval. Write one isolated
# profile per run so existing library entries can never count as a render.
[CmdletBinding()]
param(
    [string]$Build='out\x64',
    [string]$Baseline,
    [string]$File="$PSScriptRoot/../examples/Закат в пустыне.mp4",
    [ValidateSet('2x','720','1080','1440','2160')][string]$Target='1080',
    [ValidateSet('soft','balanced','sharp')][string]$Detail='balanced',
    [ValidateRange(1,50)][int]$Rounds=3
)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$source=(Resolve-Path -LiteralPath $File).Path
$results=New-Item -ItemType Directory -Path "$root/out/render-$([guid]::NewGuid())"
$executables=@{current=(Resolve-Path -LiteralPath "$Build/wdctl.exe").Path}
if ($Baseline) {$executables.baseline=(Resolve-Path -LiteralPath "$Baseline/wdctl.exe").Path}
$previous=$env:WALLPAPERDESK_TEST_DIR
$count=$env:WALLPAPERDESK_TEST_OUTPUTS
$original=(Get-FileHash -LiteralPath $source).Hash
$csv=Join-Path $results.FullName 'timings.csv'
Write-Host "Files and measurements in $($results.FullName)"
$expected=$null
try {
    $env:WALLPAPERDESK_TEST_OUTPUTS='1'
    for ($i=1;$i -le $Rounds;$i++) {
        $order=@('current')
        if ($Baseline) {
            if ($i % 2) {$order=@('baseline','current')} else {$order=@('current','baseline')}
        }
        foreach ($label in $order) {
            $ctl=$executables[$label]
            $env:WALLPAPERDESK_TEST_DIR=(New-Item -ItemType Directory -Path "$results/$label-$i").FullName
            $id=(& $ctl add $source | ConvertFrom-Json).id
            if ($LASTEXITCODE -or !$id) {throw 'Cannot import the source'}
            $timer=[Diagnostics.Stopwatch]::StartNew()
            $raw=& $ctl upscale $id $Target $Detail
            $timer.Stop()
            if ($LASTEXITCODE) {throw "$label render $i failed"}
            $new=$raw | ConvertFrom-Json
            if ($new.cached -or !$new.id -or $new.frames -le 0) {throw 'Expected a fresh render'}
            $output=Get-Item -LiteralPath $new.path
            $shape="$($new.width)x$($new.height) $($new.frames)"
            if ($expected -and $expected -ne $shape) {throw 'Unexpected size or frame count'}
            $expected=$shape
            $stamp=$output.LastWriteTimeUtc
            $cached=[Diagnostics.Stopwatch]::StartNew()
            $raw=& $ctl upscale $id $Target $Detail
            $cached.Stop()
            if ($LASTEXITCODE) {throw "$label cache check failed"}
            $hit=$raw | ConvertFrom-Json
            if (!$hit.cached -or $hit.frames -or $hit.id -ne $new.id -or $hit.path -ne $new.path -or
                (Get-Item -LiteralPath $new.path).LastWriteTimeUtc -ne $stamp) {
                throw 'Expected to reuse the existing MP4 without modifying it'
            }
            $row=[pscustomobject]@{
                build=$label
                run=$i
                width=$new.width
                height=$new.height
                frames=$new.frames
                render_ms=[Math]::Round($timer.Elapsed.TotalMilliseconds,2)
                reuse_ms=[Math]::Round($cached.Elapsed.TotalMilliseconds,2)
                bytes=$output.Length
            }
            $row | Export-Csv -LiteralPath $csv -Append
            $row
        }
    }
    if ((Get-FileHash -LiteralPath $source).Hash -ne $original) {throw 'Source file changed'}
} finally {
    $env:WALLPAPERDESK_TEST_DIR=$previous
    $env:WALLPAPERDESK_TEST_OUTPUTS=$count
}
