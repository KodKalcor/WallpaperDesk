#Requires -Version 7.4
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Serial,
    [ValidateSet('x86','x86_64','armeabi-v7a','arm64-v8a')][string[]]$Abi,
    [string]$Sdk=$env:ANDROID_HOME,
    [int]$Port=5037,
    [string]$TestApk=(Join-Path $PSScriptRoot '../out/android/SessionTest.apk')
)
$ErrorActionPreference='Stop'
$adb=Join-Path $Sdk 'platform-tools/adb.exe'
$package='io.github.kodkalcor.wallpaperdesk.tests'
function Invoke-DeskTestDevice {
    & $adb -P $Port -s $Serial @args
    if ($LASTEXITCODE) {throw "adb command failed on $Serial"}
}
if (!(Test-Path -LiteralPath $TestApk)) { throw 'First run tools/build-android.ps1 -PlayerTest' }
$available=(Invoke-DeskTestDevice shell getprop ro.product.cpu.abilist).Trim().Split(',')
if (!$Abi) {$Abi=@($available[0])}
foreach ($target in $Abi) {
    if ($target -notin $available) {throw "Device does not support $target"}
    Invoke-DeskTestDevice install --no-streaming -r --abi $target $TestApk
    Invoke-DeskTestDevice shell am start -W -S -n "$package/io.github.kodkalcor.wallpaperdesk.SessionTest"
    $process=(Invoke-DeskTestDevice shell pidof $package).Trim()
    if ($process -notmatch '^\d+$') {throw 'Expected one test process'}
    $wait=[Diagnostics.Stopwatch]::StartNew()
    while ($wait.Elapsed.TotalSeconds -lt 110) {
        $state=Invoke-DeskTestDevice shell "logcat -d -t 1800 --pid=$process -s WdSessionTest:I WallpaperDesk:W AndroidRuntime:E | tail -n 16"
        if (($state -join ' ') -match 'WdSessionTest: (PASS|FAIL)|FATAL EXCEPTION') {break}
        Start-Sleep -Seconds 2
    }
    $state
    if (!(($state -join ' ') -match 'WdSessionTest: PASS')) {throw "Test failed for $target"}
}
