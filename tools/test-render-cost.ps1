#Requires -Version 7.4
# Compare playback of the same wallpaper before and after a single local export.
[CmdletBinding()]
param(
    [string]$Build='out\x64',
    [string]$File=(Join-Path $PSScriptRoot '../examples/Закат в пустыне.mp4'),
    [ValidateSet('720','1080','1440','2160')][string]$Height='1080',
    [ValidateSet('soft','balanced','sharp')][string]$Detail='balanced',
    [ValidateSet(15,24,30,60)][int]$Fps=30,
    [ValidateRange(10,3600)][int]$Seconds=300,
    [ValidateRange(1,10)][int]$Rounds=2,
    [switch]$NoGpuCounters
)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$folder=(New-Item -ItemType Directory -Path "$root/out/render-cost-$([guid]::NewGuid())").FullName
$source=(Get-Item -LiteralPath $File).FullName
$ctl=(Resolve-Path -LiteralPath "$Build/wdctl.exe").Path
$original=(Get-FileHash -LiteralPath $source).Hash
$previous=$env:WALLPAPERDESK_TEST_DIR
$count=$env:WALLPAPERDESK_TEST_OUTPUTS
$env:WALLPAPERDESK_TEST_DIR=$folder
$env:WALLPAPERDESK_TEST_OUTPUTS='1'

function Invoke-RenderCostCommand {
    $reply=& $ctl @args
    if ($LASTEXITCODE) {throw "wdctl command failed: $args"}
    $reply | ConvertFrom-Json
}
function Get-RenderMean([object[]]$Data,[string]$Name) {
    $values=$Data | Where-Object {$null -ne $_.$Name} | Measure-Object -Property $Name -Average
    if ($values.Count) {return [math]::Round($values.Average,4)}
    return $null
}

try {
    Write-Output "Logs: $folder"
    $id=(Invoke-RenderCostCommand add $source).id
    $watch=[Diagnostics.Stopwatch]::StartNew()
    $copy=Invoke-RenderCostCommand upscale $id $Height $Detail
    $renderMs=$watch.ElapsedMilliseconds
    if (!$copy.id -or $copy.cached -or !$copy.frames) {throw 'Expected one new video'}
    $made=Get-Item -LiteralPath $copy.path
    $watch.Restart()
    $again=Invoke-RenderCostCommand upscale $id $Height $Detail
    $cacheMs=$watch.ElapsedMilliseconds
    if (!$again.cached -or $again.frames -or $again.id -ne $copy.id -or $again.path -ne $copy.path -or
        (Get-Item -LiteralPath $copy.path).LastWriteTimeUtc -ne $made.LastWriteTimeUtc) {
        throw 'Second request encoded the video again'
    }
    $export=[ordered]@{
        source_sha256=$original
        source_bytes=(Get-Item -LiteralPath $source).Length
        copy_bytes=$made.Length
        frames=$copy.frames
        width=$copy.width
        height=$copy.height
        detail=$Detail
        render_ms=$renderMs
        cached_ms=$cacheMs
        fps_limit=$Fps
        seconds=$Seconds
    }
    $export | ConvertTo-Json | Set-Content "$folder/export.json" -Encoding utf8NoBOM
    Write-Output "Export $renderMs ms, cached $cacheMs ms, $($copy.frames) frames, $($copy.width)x$($copy.height)"
    $runs=[Collections.Generic.List[object]]::new()
    for ($i=1;$i -le $Rounds;++$i) {
        $order='source','copy'
        if (!($i % 2)) {[array]::Reverse($order)}
        foreach ($kind in $order) {
            $inputFile=if ($kind -eq 'source') {$source} else {$made.FullName}
            $directory=Join-Path $folder "$i-$kind"
            & "$PSScriptRoot/test-load.ps1" -Build $Build -Kind video -File $inputFile -Seconds $Seconds `
                -Width $copy.width -Height $copy.height -Fps $Fps -ResultDirectory $directory `
                -NoGpuCounters:$NoGpuCounters | Tee-Object -FilePath "$directory.log"
            $samples=Get-Content -Raw -LiteralPath "$directory/counters.json" | ConvertFrom-Json
            $log=Get-Content -Raw -LiteralPath "$directory/result.txt"
            if ($log -notmatch '(\d+) frames/(\d+) reads, pts \S+, CPU\(one core\) ([0-9.]+)%') {
                throw 'Missing player status'
            }
            $run=[ordered]@{
                round=$i
                video=$kind
                frames=[int]$Matches[1]
                reads=[int]$Matches[2]
                cpu_percent_one_core=[double]$Matches[3]
                private_mib=Get-RenderMean $samples private_mib
                dedicated_mib=Get-RenderMean $samples dedicated_mib
                shared_mib=Get-RenderMean $samples shared_mib
                video_decode_percent=Get-RenderMean $samples video_decode
                graphics_3d_percent=Get-RenderMean $samples graphics_3d
            }
            if ($log -match 'system CPU mean ([0-9.]+)%') {$run.host_cpu_percent=[double]$Matches[1]}
            if ($log -match 'host CPU cycles (\d+)') {$run.cpu_cycles=[uint64]$Matches[1]}
            if ($log -match 'timeline elapsed ([0-9.]+) ms, last ([0-9.]+) ms, lag ([-0-9.]+) ms') {
                $run.playback_ms=[double]$Matches[1]
                $run.last_frame_ms=[double]$Matches[2]
                $run.last_frame_age_ms=[double]$Matches[3]
            }
            if ($log -match 'expired surfaces skipped (\d+)') {$run.skipped_expired=[int]$Matches[1]}
            if ($log -match 'clock resets (\d+)') {$run.clock_resets=[int]$Matches[1]}
            if ($log -match 'p95 (\d+) ms p99 (\d+) ms') {
                $run.p95_ms=[int]$Matches[1]
                $run.p99_ms=[int]$Matches[2]
            }
            $runs.Add([pscustomobject]$run)
            ConvertTo-Json -InputObject $runs -Depth 3 | Set-Content "$folder/playback.json" -Encoding utf8NoBOM
        }
    }
    if ((Get-FileHash -LiteralPath $source).Hash -ne $original) {throw 'Source file changed'}
    $runs | Format-Table round,video,frames,cpu_percent_one_core,private_mib,video_decode_percent,p99_ms
} finally {
    $env:WALLPAPERDESK_TEST_DIR=$previous
    $env:WALLPAPERDESK_TEST_OUTPUTS=$count
}
