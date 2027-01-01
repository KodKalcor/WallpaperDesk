#Requires -Version 7.4
# Compare two local Windows builds on the same commands and same data.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Baseline,
    [Parameter(Mandatory)][string]$Candidate,
    [string]$Build=$Candidate
)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$test=(Resolve-Path -LiteralPath (Join-Path $Build 'wd_response_test.exe')).Path
$paths=@($Baseline,$Candidate) | ForEach-Object {
    $directory=(Resolve-Path -LiteralPath $_).Path
    foreach ($name in 'WallpaperDesk.exe','DeskLibrary.exe') {
        if (!(Test-Path -LiteralPath (Join-Path $directory $name) -PathType Leaf)) {
            throw "$name not found in $directory"
        }
    }
    $directory
}
$output=New-Item -ItemType Directory -Path "$root/out/response-$([guid]::NewGuid())"
Write-Output "Logs: $output"
Push-Location $output.FullName
try {
    foreach ($round in 1,2) {
        $extra=@()
        if ($round -eq 2) {$extra+='--reverse'}
        & $test --pair $paths[0] $paths[1] @extra > "round-$round.csv"
        if ($LASTEXITCODE) {throw "Pair run $round failed ($LASTEXITCODE)"}
    }
    $data=Import-Csv -LiteralPath 'round-1.csv','round-2.csv'
    $groups=@($data | Group-Object Action)
    if ($groups.Count -ne 3) {throw 'Expected three UI actions'}
    $summary=foreach ($group in $groups) {
        $rows=$group.Group
        if ($rows.Count -ne 1200 -or @($rows | Where-Object First -EQ '0').Count -ne 600) {
            throw "Incomplete pairs for $($group.Name)"
        }
        foreach ($variant in 'A','B') {
            $ms=@($rows | ForEach-Object {([long]$_."${variant}100ns")/10000.0} | Sort-Object)
            $cycles=@($rows | ForEach-Object {[long]$_."${variant}Cycles"} | Sort-Object)
            [pscustomobject]@{
                Action=$group.Name
                Build=$variant
                Samples=$rows.Count
                MedianMs=[math]::Round($ms[599],3)
                P95Ms=[math]::Round($ms[1139],3)
                P99Ms=[math]::Round($ms[1187],3)
                WorstMs=[math]::Round($ms[1199],3)
                MedianCycles=$cycles[599]
            }
        }
    }
    $summary | Export-Csv -LiteralPath 'summary.csv'
    $summary | Format-Table -AutoSize
} finally {
    Pop-Location
}
