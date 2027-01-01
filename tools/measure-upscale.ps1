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
    [ValidateRange(1,50)][int]$Rounds=3,
    [switch]$Resources,
    [switch]$InspectStreams
)
$ErrorActionPreference='Stop'
function Invoke-MeasuredUpscale([string]$Tool,[long]$Asset) {
    if ($Resources) {
        $rows=@(& $recorder $Tool $Asset $Target $Detail)
        if ($LASTEXITCODE -or $rows.Count -ne 2) {throw "Cannot measure $Tool ($LASTEXITCODE)"}
        $job=$rows[1] | ConvertFrom-Json
        $value=$rows[0] | ConvertFrom-Json
        if ($job.ms -le 0 -or $job.peak_bytes -le 0 -or !$job.processes) {throw 'Missing job counters'}
        if ($value.cached -and $job.processes -ne 1) {throw 'A cached lookup started a child process'}
        if (!$value.cached -and $job.processes -lt 2) {throw 'Missing export child'}
        return [pscustomobject]@{reply=$value;ms=$job.ms;cost=$job}
    }
    $timer=[Diagnostics.Stopwatch]::StartNew()
    $raw=& $Tool upscale $Asset $Target $Detail
    $timer.Stop()
    if ($LASTEXITCODE) {throw "Cannot run $Tool ($LASTEXITCODE)"}
    [pscustomobject]@{reply=($raw | ConvertFrom-Json);ms=$timer.Elapsed.TotalMilliseconds}
}

if ($Resources) {$recorder=(Resolve-Path -LiteralPath "$Build/wd_export_cost.exe").Path}
if ($InspectStreams) {$ffmpeg=(Get-Command ffmpeg.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source}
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
            $render=Invoke-MeasuredUpscale $ctl $id
            $new=$render.reply
            if ($new.cached -or !$new.id -or $new.frames -le 0) {throw 'Expected a fresh render'}
            $output=Get-Item -LiteralPath $new.path
            $shape="$($new.width)x$($new.height) $($new.frames)"
            if ($expected -and $expected -ne $shape) {throw 'Unexpected size or frame count'}
            $expected=$shape
            $stamp=$output.LastWriteTimeUtc
            $reuse=Invoke-MeasuredUpscale $ctl $id
            $hit=$reuse.reply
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
                render_ms=[Math]::Round($render.ms,2)
                reuse_ms=[Math]::Round($reuse.ms,2)
                bytes=$output.Length
            }
            if ($Resources) {
                foreach ($phase in 'render','reuse') {
                    $job=if ($phase -eq 'render') {$render.cost} else {$reuse.cost}
                    foreach ($metric in 'user_ms','kernel_ms','peak_bytes','processes','read_bytes','write_bytes') {
                        $row | Add-Member -NotePropertyName "${phase}_$metric" -NotePropertyValue $job.$metric
                    }
                }
            }
            if ($InspectStreams) {
                # Exclude container creation time. Keep audio and video independent.
                $detailLines=@(& $ffmpeg -nostdin -loglevel error -i $output.FullName -map '0:v:0' -map '0:a:0?' -c copy -f streamhash -hash sha256 -)
                $hashes=@($detailLines | Where-Object {$_ -and !($_.StartsWith('#'))})
                if ($LASTEXITCODE -or $hashes.Count -notin 1,2 -or $hashes[0] -cnotmatch '^0,(?:v,SHA256=|\s*\d+,\s*)([a-f0-9]{64})$') {
                    throw 'Missing video stream digest'
                }
                $row | Add-Member -NotePropertyName video_sha256 -NotePropertyValue $Matches[1]
                $audioHash=''
                if ($hashes.Count -eq 2) {
                    if ($hashes[1] -cnotmatch '^1,(?:a,SHA256=|\s*\d+,\s*)([a-f0-9]{64})$') {throw 'Missing audio stream digest'}
                    $audioHash=$Matches[1]
                }
                $row | Add-Member -NotePropertyName audio_sha256 -NotePropertyValue $audioHash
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
