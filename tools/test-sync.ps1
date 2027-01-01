#Requires -Version 7.4
[CmdletBinding()]
param([string]$Build='out\x64',[ValidateRange(0,1000)][int]$Rounds=0,
      [string]$MeasureVideo,[switch]$Audio,[switch]$RealTime,[switch]$Repeated,[switch]$Playlist,[switch]$Brief)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$dir=(New-Item -ItemType Directory -Path "$root/out/sync-$([guid]::NewGuid())").FullName
$before=$env:WALLPAPERDESK_TEST_DIR
$count=$env:WALLPAPERDESK_TEST_OUTPUTS
try {
    $env:WALLPAPERDESK_TEST_DIR=$dir
    $env:WALLPAPERDESK_TEST_OUTPUTS='2'
    if ($Brief) { $Repeated=$Playlist=$true }
    if ($Playlist -and !$Repeated) {throw 'Use -Playlist together with -Repeated'}
    if ($RealTime -and $Repeated) {throw 'Select either -RealTime or -Repeated'}
    $action=if ($Brief) {'--brief'} elseif ($Playlist) {'--repeat-list'} elseif ($Repeated) {'--repeat'} else {'--measure'}
    if ($MeasureVideo) {
        if ($RealTime) {throw 'Use -RealTime with the generated timeline fixtures'}
        if ($Audio) {throw 'Use -Audio only with the generated silent track'}
        if (!$Rounds) { $Rounds=80 }
        & "$Build/wd_follow_test.exe" $action (Resolve-Path -LiteralPath $MeasureVideo).Path $Rounds
        if ($LASTEXITCODE) {throw 'In-place seek test failed'}
        return
    }
    $stream=@('-an')
    $options=@()
    if ($Audio) {
        $stream=@('-f','lavfi','-i','anullsrc=r=48000:cl=stereo','-c:a','aac')
        $options=@('--silent-track')
    }
    if ($RealTime) { $options+='--realtime' }
    foreach ($fps in 24,30) {
        & ffmpeg -v error -f lavfi -i "testsrc2=size=640x360:rate=$fps" @stream -t 12 `
            -c:v libx264 -preset ultrafast -pix_fmt yuv420p -g ($fps*2) -threads 3 "$dir/$fps.mp4"
        if ($LASTEXITCODE) {throw 'Cannot generate the timing fixture'}
    }
    if ($Repeated) {
        if (!$Rounds) { $Rounds=30 }
        & "$Build/wd_follow_test.exe" $action "$dir/24.mp4" $Rounds @options
    } else {
        & "$Build/wd_follow_test.exe" "$dir/24.mp4" "$dir/30.mp4" "$root/examples/Горное озеро.png" $Rounds @options
    }
    if ($LASTEXITCODE) {throw 'Elapsed playback test failed'}
} finally {
    $env:WALLPAPERDESK_TEST_DIR=$before
    $env:WALLPAPERDESK_TEST_OUTPUTS=$count
}
