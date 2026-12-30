#Requires -Version 7.4
[CmdletBinding()]
param([string]$Build='out\x64',[ValidateRange(0,1000)][int]$Rounds=0,
      [string]$MeasureVideo,[switch]$Audio)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$dir=(New-Item -ItemType Directory -Path "$root/out/sync-$([guid]::NewGuid())").FullName
$before=$env:WALLPAPERDESK_TEST_DIR
$count=$env:WALLPAPERDESK_TEST_OUTPUTS
try {
    $env:WALLPAPERDESK_TEST_DIR=$dir
    $env:WALLPAPERDESK_TEST_OUTPUTS='2'
    if ($MeasureVideo) {
        if (!$Rounds) { $Rounds=80 }
        & "$Build/wd_follow_test.exe" --measure (Resolve-Path -LiteralPath $MeasureVideo).Path $Rounds
        if ($LASTEXITCODE) {throw 'In-place seek test failed'}
        return
    }
    $stream=@('-an')
    $options=@()
    if ($Audio) {
        $stream=@('-f','lavfi','-i','anullsrc=r=48000:cl=stereo','-c:a','aac')
        $options=@('--silent-track')
    }
    foreach ($fps in 24,30) {
        & ffmpeg -v error -f lavfi -i "testsrc2=size=640x360:rate=$fps" @stream -t 12 `
            -c:v libx264 -preset ultrafast -pix_fmt yuv420p -g ($fps*2) -threads 3 "$dir/$fps.mp4"
        if ($LASTEXITCODE) {throw 'Cannot generate the timing fixture'}
    }
    & "$Build/wd_follow_test.exe" "$dir/24.mp4" "$dir/30.mp4" "$root/examples/Горное озеро.png" $Rounds @options
    if ($LASTEXITCODE) {throw 'Elapsed playback test failed'}
} finally {
    $env:WALLPAPERDESK_TEST_DIR=$before
    $env:WALLPAPERDESK_TEST_OUTPUTS=$count
}
