#Requires -Version 7.4
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Serial,
    [ValidateSet('x86','x86_64','armeabi-v7a','arm64-v8a')][string[]]$Abi,
    [string]$Sdk=$env:ANDROID_HOME,
    [int]$Port=5037,
    [switch]$ScaleTest,
    [switch]$SyncTest,
    [switch]$DelayedReply,
    [switch]$DelayedDraw,
    [switch]$PhotoReturn,
    [switch]$StalledDecoder,
    [switch]$ShortLoop,
    [switch]$EndReveal,
    [string]$TestApk=(Join-Path $PSScriptRoot '../out/android/SessionTest.apk')
)
$ErrorActionPreference='Stop'
if ($EndReveal) {
    if ($DelayedDraw -or $DelayedReply -or $StalledDecoder) {throw 'Test the last visible frames separately from other stalls'}
    $ShortLoop=$true
}
if ($StalledDecoder) {$DelayedReply=$true}
if ($ShortLoop -or $DelayedReply -or $DelayedDraw) {$SyncTest=$true}
if ($DelayedDraw -and $DelayedReply) {throw 'Select one delay per test run'}
if ($PhotoReturn -and ($ScaleTest -or $SyncTest)) {throw 'Run the still image check separately'}
if ($ScaleTest -and $SyncTest) {throw 'Choose either the upscale test or the playback clock test'}
$adb=Join-Path $Sdk 'platform-tools/adb.exe'
$package='io.github.kodkalcor.wallpaperdesk.tests'
function Invoke-DeskTestDevice {
    & $adb -P $Port -s $Serial @args
    if ($LASTEXITCODE) {throw "adb command failed on $Serial"}
}
if (!(Test-Path -LiteralPath $TestApk)) { throw 'First run tools/build-android.ps1 -PlayerTest or -ScaleTest' }
$archive=[IO.Compression.ZipFile]::OpenRead((Resolve-Path $TestApk).Path)
try {
    $clock=$null -ne $archive.GetEntry('assets/examples/clock0.mp4')
    if ($clock -ne ($null -ne $archive.GetEntry('assets/examples/clock1.mp4'))) {throw 'Incomplete clock fixtures'}
    if ($ShortLoop -and !$archive.GetEntry('assets/examples/loop1.mp4')) {throw 'Rebuild with -ClockTest for short video loops'}
} finally { $archive.Dispose() }
if ($SyncTest -and !$clock) {throw 'Build the test APK with tools/build-android.ps1 -ClockTest to check actual frames'}
if ($ScaleTest -and !$clock) {throw 'Rebuild with tools/build-android.ps1 -ScaleTest to include marked preview frames'}
if ($clock -and !$ScaleTest -and !$PhotoReturn) {Write-Output 'Checking on-screen frame IDs and opacity'}
if ($ScaleTest) {
    $dir=(New-Item -ItemType Directory -Path (Join-Path $PSScriptRoot "../out/android/scale-$([Guid]::NewGuid())")).FullName
    $archive=[IO.Compression.ZipFile]::OpenRead((Resolve-Path $TestApk).Path)
    try {
        foreach($name in 'scale','rotate') {
            $item=$archive.GetEntry("assets/examples/$name.mp4")
            if (!$item) {throw 'Build the test APK with tools/build-android.ps1 -ScaleTest'}
            [IO.Compression.ZipFileExtensions]::ExtractToFile($item,"$dir/$name.mp4")
        }
    } finally { $archive.Dispose() }
    $digest=ffmpeg -v error -i "$dir/scale.mp4" -vn -acodec copy -f hash -
    if ($LASTEXITCODE -or $digest -notmatch '^SHA256=[0-9a-f]{64}$') {throw 'Cannot check AAC'}
}
$available=(Invoke-DeskTestDevice shell getprop ro.product.cpu.abilist).Trim().Split(',')
if (!$Abi) {$Abi=@($available[0])}
foreach ($target in $Abi) {
    if ($target -notin $available) {throw "Device does not support $target"}
    Invoke-DeskTestDevice install --no-streaming -r --abi $target $TestApk
    $extra=@()
    if ($ScaleTest) {$extra+=@('--ez','scale','true')}
    if ($SyncTest) {$extra+=@('--ez','sync','true')}
    if ($DelayedReply) {$extra+=@('--ez','delayedReply','true')}
    if ($DelayedDraw) {$extra+=@('--ez','delayedDraw','true')}
    if ($PhotoReturn) {$extra+=@('--ez','photoReturn','true')}
    if ($StalledDecoder) {$extra+=@('--ez','stallDecoder','true')}
    if ($ShortLoop) {$extra+=@('--ez','loops','true')}
    if ($EndReveal) {$extra+=@('--ez','endReveal','true')}
    if ($clock -and !$ScaleTest) {$extra+=@('--ez','clock','true')}
    Invoke-DeskTestDevice shell am start -W -S -n "$package/io.github.kodkalcor.wallpaperdesk.SessionTest" @extra
    $process=(Invoke-DeskTestDevice shell pidof $package).Trim()
    if ($process -notmatch '^\d+$') {throw 'Expected one test process'}
    $wait=[Diagnostics.Stopwatch]::StartNew()
    while ($wait.Elapsed.TotalSeconds -lt 110) {
        $state=Invoke-DeskTestDevice shell "logcat -d -t 1800 --pid=$process -s WdSessionTest:I WallpaperDesk:W AndroidRuntime:E | tail -n 60"
        if (($state -join ' ') -match 'WdSessionTest: (PASS|FAIL)|FATAL EXCEPTION') {break}
        Start-Sleep -Seconds 2
    }
    $state
    if (!(($state -join ' ') -match 'WdSessionTest: PASS')) {throw "Test failed for $target"}
    if ($EndReveal -and !($state -match 'PASS faint frame and expired transition')) {
        throw "Missing end-of-dissolve evidence for $target"
    }
    if ($PhotoReturn -and !($state -match 'PASS both photo boundaries')) {throw "Missing still frames on $target"}
    if ($DelayedDraw) {
        foreach ($phase in 13,14,16) {
            if (!($state -match "Phase $phase delay draw")) {throw "Missing slow draw $phase on $target"}
        }
    }
    if ($DelayedReply) {
        if ($StalledDecoder -and !($state -match 'Hold single video')) {throw "Missing stopped single video on $target"}
        if ($StalledDecoder -and !($state -match 'Hold one video')) {throw "Missing stopped decoder in transition on $target"}
        if (!($state -match 'Delay active transition')) {throw "Missing slow transition on $target"}
        foreach ($phase in 13,14,16) {
            if (!($state -match "Phase $phase delay position reply")) {throw "Missing slow reply $phase on $target"}
        }
    }
    if ($ScaleTest) {
        foreach ($row in 0,1) {
            $sample=0
            foreach ($frame in 38,125,213) {
                $expected="Comparison row $row sample $sample frames $frame / $frame stamp $($frame*40000)"
                if (!($state -match [regex]::Escape($expected))) {throw "$target preview mismatch $expected"}
                $sample++
            }
        }
        foreach ($name in 'scale','rotate') {
            $copy="$dir/$target-$name.mp4"
            Invoke-DeskTestDevice pull "/sdcard/Android/data/$package/files/$name-copy.mp4" "$copy"
            $media=ffprobe -v error -of json -show_streams "$copy" | ConvertFrom-Json
            $video=$media.streams | Where-Object codec_type -eq video
            $audio=$media.streams | Where-Object codec_type -eq audio
            if ($LASTEXITCODE -or $video.codec_name -ne 'h264' -or $video.width -ne 640 -or
                $video.height -ne 360 -or $video.nb_frames -ne 48 -or [double]$video.start_time -gt 0.001 -or
                [Math]::Abs([double]$video.duration-2) -gt 0.002) {throw "$target $name video stream"}
            if ($name -eq 'scale') {
                $hash=ffmpeg -v error -i $copy -vn -acodec copy -f hash -
                if ($LASTEXITCODE -or $audio.codec_name -ne 'aac' -or [double]$audio.start_time -gt 0.001 -or
                    [Math]::Abs([double]$audio.duration-2) -gt 0.07 -or $hash -ne $digest) {throw "$target AAC mismatch"}
            } elseif ($audio -or $video.side_data_list.rotation -ne 90) {throw "$target portrait rotation"}
            ffmpeg -v error -xerror -i $copy -f null -
            if ($LASTEXITCODE) {throw "$target $name decode"}
        }
        Write-Output "$target 6 marked previews, 2x, 48 frames, zero start, 90 degree rotation, exact AAC, silent track, reuse and cancellation OK"
    }
}
