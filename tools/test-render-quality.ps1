#Requires -Version 7.4
# Compare final encoded copies with ordinary bilinear playback at 1280x720.
# The same degraded input and same 240 reference frames are used in each row.
[CmdletBinding()]
param(
    [string]$Build='out\x64',
    [ValidateSet(180,270,360)][int[]]$SourceHeight=@(360),
    [ValidateRange(12,40)][int[]]$Crf=@(18,32)
)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$dir=(New-Item -ItemType Directory -Path "$root/out/render-quality-$([guid]::NewGuid())").FullName
$ctl=(Resolve-Path "$Build/wdctl.exe").Path
$oldDir=$env:WALLPAPERDESK_TEST_DIR
$oldOutputs=$env:WALLPAPERDESK_TEST_OUTPUTS
$results=[Collections.Generic.List[object]]::new()

function Test-QualityFrames([string]$Path,[int]$Height) {
    $info=& ffprobe -loglevel error -select_streams v:0 -of json -show_entries `
        'stream=width,height,duration,pix_fmt:frame=best_effort_timestamp_time' $Path | ConvertFrom-Json
    if ($LASTEXITCODE -or $info.streams.Count -ne 1 -or $info.frames.Count -ne 240 -or
        $info.streams[0].width -ne 16*$Height/9 -or $info.streams[0].height -ne $Height -or
        $info.streams[0].pix_fmt -ne 'yuv420p' -or
        [Math]::Abs([double]$info.streams[0].duration-10) -gt .001) {throw "Unexpected video format: $Path"}
    for ($i=0;$i -lt 240;$i++) {
        $at=$info.frames[$i].best_effort_timestamp_time
        if ($null -eq $at -or [Math]::Abs([double]$at-$i/24.0) -gt .001) {throw "Frame $i is out of sync in $Path"}
    }
}

function Measure-QualityFrames([string]$Reference,[string]$Path,[string]$Mode) {
    $stats="frame-$($results.Count).txt"
    $inputFilter=if ($Mode -eq 'bilinear') {'scale=1280:720:flags=bilinear,'} else {''}
    # Each stream must first pass the real timestamp check above. Use frame
    # indices here so rounding in different MP4 time bases cannot pair a
    # reference frame with the preceding frame in the comparison.
    $filter="[0:v]$($inputFilter)settb=1/24,setpts=N[a];[1:v]settb=1/24,setpts=N[b];[a][b]ssim=stats_file=$stats"
    & ffmpeg -loglevel error -nostdin -threads 2 -i $Path -threads 2 -i $Reference `
        -filter_complex_threads 1 -filter_complex $filter -an -f null -
    if ($LASTEXITCODE) {throw "Image comparison failed on $Path"}
    $values=@(Get-Content -LiteralPath $stats | ForEach-Object {
        if ($_ -notmatch '\bAll:([-0-9.]+)') {throw "Missing SSIM value in $stats"}
        [double]$Matches[1]
    })
    if ($values.Count -ne 240) {throw "Expected all reference frames in $stats"}
    $mean=($values | Measure-Object -Average).Average
    $sorted=$values | Sort-Object
    [pscustomobject]@{
        mode=$Mode
        ssim_mean=[Math]::Round($mean,6)
        ssim_p05=$sorted[11]
        size_bytes=(Get-Item -LiteralPath $Path).Length
        frames=$values.Count
    }
}

Write-Output "Logs: $dir"
Push-Location $dir
try {
    $env:WALLPAPERDESK_TEST_DIR=$dir
    $env:WALLPAPERDESK_TEST_OUTPUTS='1'
    foreach ($clip in 'Закат в пустыне','Северное сияние','Шёлковые нити') {
        $reference="$root/examples/$clip.mp4"
        Test-QualityFrames $reference 720
        $hash=(Get-FileHash -LiteralPath $reference).Hash
        foreach ($height in $SourceHeight) {
            $width=[int]($height*16/9)
            foreach ($quality in $Crf) {
                $low="$dir/$clip-$height-$quality.mp4"
                & ffmpeg -loglevel error -nostdin -n -threads 2 -i $reference -an -filter_threads 1 `
                    -vf "scale=$($width):$($height):flags=area" -c:v libx264 -threads 2 -preset medium `
                    -crf $quality -pix_fmt yuv420p -colorspace bt709 -color_range tv $low
                if ($LASTEXITCODE) {throw "Cannot encode $low"}
                Test-QualityFrames $low $height
                $item=& $ctl add $low | ConvertFrom-Json
                if ($LASTEXITCODE -or !$item.id) {throw "Cannot import $low"}
                foreach ($mode in 'bilinear','soft','balanced','sharp') {
                    $path=$low
                    if ($mode -ne 'bilinear') {
                        $copy=& $ctl upscale $item.id 720 $mode | ConvertFrom-Json
                        if ($LASTEXITCODE -or $copy.frames -ne 240 -or !$copy.path -or $copy.cached) {
                            throw "Expected a new 240 frame export for $mode"
                        }
                        $path=$copy.path
                        Test-QualityFrames $path 720
                    }
                    $result=Measure-QualityFrames $reference $path $mode
                    $row=[pscustomobject]@{
                        clip=$clip; source_sha256=$hash; source_height=$height; crf=$quality
                        mode=$mode; ssim_mean=$result.ssim_mean; ssim_p05=$result.ssim_p05
                        frames=$result.frames; size_bytes=$result.size_bytes
                    }
                    $results.Add($row)
                    Write-Output "$clip $height CRF $quality $mode $($row.ssim_mean)"
                    ConvertTo-Json -InputObject $results -Depth 3 | Set-Content "$dir/quality.json" -Encoding utf8NoBOM
                }
            }
        }
        if ((Get-FileHash -LiteralPath $reference).Hash -ne $hash) {throw "Source changed: $reference"}
    }
} finally {
    Pop-Location
    $env:WALLPAPERDESK_TEST_DIR=$oldDir
    $env:WALLPAPERDESK_TEST_OUTPUTS=$oldOutputs
}
