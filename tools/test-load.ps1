#Requires -Version 7.4
[CmdletBinding()]
param(
    [string]$Build='out\x64',
    [ValidateSet('photo','video')][string]$Kind='video',
    [ValidateRange(3,86400)][int]$Seconds=300,
    [ValidateSet(15,24,30,60)][int]$Fps=30,
    [ValidateRange(1,8192)][int]$Width=1920,
    [ValidateRange(1,8192)][int]$Height=1080,
    [string]$File,
    [string]$ResultDirectory,
    [switch]$NoGpuCounters
)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$program=(Resolve-Path "$Build/wd_host_test.exe").Path
if (!$ResultDirectory) {$ResultDirectory="$root/out/load-$([guid]::NewGuid())"}
$dir=New-Item -ItemType Directory -Path $ResultDirectory
if (!$File) {
    $ffmpeg=(Get-Command ffmpeg.exe).Source
    if ($Kind -eq 'photo') {
        $File="$dir/pattern.png"
        & $ffmpeg -v error -f lavfi -i smptebars=size=1920x1080:rate=1 -frames:v 1 -update 1 $File
    } else {
        $File="$dir/pattern.mp4"
        & $ffmpeg -v error -f lavfi -i smptebars=size=1920x1080:rate=30 -t 2 -an -c:v libx264 -pix_fmt yuv420p -g 60 $File
    }
    if ($LASTEXITCODE) {throw 'Failed to prepare media'}
}
$File=(Resolve-Path -LiteralPath $File).Path
$expected=if ($Kind -eq 'video') {'DeskVideo.exe'} else {'DeskPhoto.exe'}
$stdout="$dir/result.txt"
$stderr="$dir/error.txt"
Write-Output "Logs: $dir"
# Monitor number 0 creates a hidden window and leaves all desktop assignments alone.
$runner=Start-Process -FilePath $program -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdout `
    -RedirectStandardError $stderr -ArgumentList @(('"'+$File+'"'),'0',([string]($Seconds*1000)),([string]$Fps),$Width,$Height)
$rows=[Collections.Generic.List[object]]::new()
$prior=@{}
$target=$null
$gpu=!$NoGpuCounters
$watch=[Diagnostics.Stopwatch]::StartNew()
while (!$runner.HasExited -and $watch.Elapsed.TotalSeconds -lt 12) {
    Start-Sleep -Milliseconds 120
    $log=Get-Content -LiteralPath $stdout -Raw -ErrorAction SilentlyContinue
    if ($log -match '(?m)^host-pid (\d+)\r?$') {
        $workerId=[int]$Matches[1]
        $proc=Get-CimInstance Win32_Process -Filter "ParentProcessId = $($runner.Id) AND ProcessId = $workerId AND Name = '$expected'"
        if ($proc) {$target=Get-Process -Id $workerId -ErrorAction SilentlyContinue}
        if ($target -and !$target.HasExited) {break}
    }
}
$playback=[Diagnostics.Stopwatch]::StartNew()
while ($target -and !$target.HasExited -and !$runner.HasExited -and $playback.Elapsed.TotalSeconds -lt $Seconds) {
    $target.Refresh()
    $row=[ordered]@{
        seconds=[Math]::Round($playback.Elapsed.TotalSeconds,2)
        cpu_ms=[Math]::Round($target.TotalProcessorTime.TotalMilliseconds,2)
        private_mib=[Math]::Round($target.PrivateMemorySize64/1MB,2)
        handles=$target.HandleCount
        dedicated_mib=$null
        shared_mib=$null
        video_decode=$null
        video_processing=$null
        graphics_3d=$null
        copy=$null
    }
    if ($gpu) {
        try {
            $filter="Name LIKE 'pid_$($target.Id)_%'"
            $prefix="pid_$($target.Id)_"
            $mem=Get-CimInstance Win32_PerfRawData_GPUPerformanceCounters_GPUProcessMemory -Filter $filter |
                Where-Object {$_.Name.StartsWith($prefix)}
            if ($mem) {
                $row.dedicated_mib=[Math]::Round(($mem | Measure-Object DedicatedUsage -Sum).Sum/1MB,2)
                $row.shared_mib=[Math]::Round(($mem | Measure-Object SharedUsage -Sum).Sum/1MB,2)
            }
            $counters=Get-CimInstance Win32_PerfRawData_GPUPerformanceCounters_GPUEngine -Filter $filter
            foreach($counter in $counters) {
                if (!$counter.Name.StartsWith($prefix)) {continue}
                $key=switch -Regex ($counter.Name) {
                    'engtype_VideoDecode$' {'video_decode'}
                    'engtype_VideoProcessing$' {'video_processing'}
                    'engtype_3D$' {'graphics_3d'}
                    'engtype_Copy$' {'copy'}
                    default {''}
                }
                $last=$prior[$counter.Name]
                $prior[$counter.Name]=$counter
                if (!$key -or !$last) {continue}
                $duration=[int64]$counter.Timestamp_Sys100NS-[int64]$last.Timestamp_Sys100NS
                $busy=[int64]$counter.RunningTime-[int64]$last.RunningTime
                if ($duration -gt 0 -and $busy -ge 0) {
                    $row[$key]=[Math]::Round(([double]$row[$key]+100.0*$busy/$duration),4)
                }
            }
        } catch { $gpu=$false; Write-Warning 'GPU process counters unavailable.' }
    }
    if (!$target.HasExited) {$rows.Add([pscustomobject]$row)}
    if ($runner.WaitForExit(5000)) {break}
}
if (!$runner.WaitForExit(($Seconds+40)*1000)) {throw 'Timed out waiting for isolated measurement'}
$runner.WaitForExit()
$rows | Export-Csv -Path "$dir/counters.csv" -Encoding utf8
ConvertTo-Json -InputObject $rows -Depth 3 | Set-Content -Path "$dir/counters.json" -Encoding utf8NoBOM
Get-Content $stdout
if ($runner.ExitCode -ne 0) {Get-Content $stderr; throw "Measurement failed ($($runner.ExitCode))"}
if (!$rows.Count) {throw 'Could not find the isolated host'}
foreach($key in 'private_mib','handles','dedicated_mib','shared_mib','video_decode','video_processing','graphics_3d','copy') {
    $values=$rows | Where-Object {$null -ne $_.$key} | Measure-Object -Property $key -Average -Maximum
    if ($values.Count) {Write-Output ("{0} average {1:N3} max {2:N3}" -f $key,$values.Average,$values.Maximum)}
}
