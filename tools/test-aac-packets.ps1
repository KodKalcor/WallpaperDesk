#Requires -Version 7.4
# Compare presentation times and the payload of each copied packet. Skip
# samples and final padding may also be represented by a short last packet.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Source,
    [Parameter(Mandatory)][string]$Copy
)

$ErrorActionPreference='Stop'
function Read-CopiedAac([string]$Path) {
    $stream=& ffprobe.exe -v error -select_streams a:0 -show_packets -show_data_hash sha256 `
        -show_entries stream=codec_name,time_base,start_pts,duration_ts,sample_rate,channels:packet=pts,size,data_hash `
        -of json $Path | ConvertFrom-Json
    if ($LASTEXITCODE -or $stream.streams.Count -ne 1 -or $stream.streams[0].codec_name -ne 'aac' -or
        !$stream.packets.Count -or !$stream.streams[0].duration_ts) {throw 'Expected one timed AAC stream'}
    return $stream
}
$a=Read-CopiedAac $Source
$b=Read-CopiedAac $Copy
foreach ($key in 'time_base','start_pts','duration_ts','sample_rate','channels') {
    if ($null -eq $a.streams[0].$key -or $a.streams[0].$key -ne $b.streams[0].$key) {
        throw "Changed AAC $key from $($a.streams[0].$key) to $($b.streams[0].$key)"
    }
}
if ($a.packets.Count -ne $b.packets.Count) {throw 'AAC packet count changed'}
for ($i=0;$i -lt $a.packets.Count;$i++) {
    $p=$a.packets[$i]
    $q=$b.packets[$i]
    if ($null -eq $p.pts -or $p.pts -ne $q.pts -or $p.size -ne $q.size -or
        $p.data_hash -notmatch '^SHA256:[a-f0-9]{64}$' -or $p.data_hash -ne $q.data_hash) {
        throw "Changed AAC time, size or content of packet $i"
    }
}
$track=$a.streams[0]
if ($track.time_base -ne "1/$($track.sample_rate)") {throw 'Unexpected AAC time base'}
Write-Output "AAC $($track.sample_rate) Hz, $($track.duration_ts) samples, $($a.packets.Count) matching timestamps and hashes"
