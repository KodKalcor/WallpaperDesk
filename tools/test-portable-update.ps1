#Requires -Version 7.4
[CmdletBinding()]
param([string]$Build='out\x64',[string]$PreviousZip)

$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$source=(Resolve-Path -LiteralPath $Build).Path
$test=Join-Path $source 'wd_win_update_test.exe'
$dir=(New-Item -ItemType Directory -Path "$root/out/ZIP-проверка $([guid]::NewGuid())").FullName
$previous=$env:WALLPAPERDESK_TEST_DIR
$env:WALLPAPERDESK_TEST_DIR=$dir
$stage=(New-Item -ItemType Directory -Path "$dir/next").FullName
$dest="$dir/portable"
$programs='WallpaperDesk.exe','DeskLibrary.exe','DeskPhoto.exe','DeskVideo.exe','wdctl.exe'
$known=$programs+@('START.txt','LICENSE')

function Compare-PortableTree($expected) {
    $items=@(Get-ChildItem -LiteralPath $dest -Recurse -File)
    if ($expected.Count -ne $items.Count) {throw 'Unexpected file count'}
    foreach ($item in $items) {
        $key=[IO.Path]::GetRelativePath($dest,$item.FullName)
        if ($expected[$key] -ne (Get-FileHash -LiteralPath $item.FullName).Hash) {throw "Mismatch $key"}
    }
}

try {
    if ($PreviousZip) {[IO.Compression.ZipFile]::ExtractToDirectory((Resolve-Path $PreviousZip).Path,$dest)}
    else {
        $null=New-Item -ItemType Directory -Path $dest
        foreach ($file in $known) {[IO.File]::WriteAllText("$dest/$file","old $file")}
    }
    foreach ($file in $programs) {Copy-Item -LiteralPath "$source/$file" -Destination $stage}
    Copy-Item -LiteralPath "$root/LICENSE" -Destination $stage
    [IO.File]::WriteAllText("$stage/START.txt",'next version')
    [IO.File]::WriteAllText("$dest/local.txt",'untouched')
    [IO.File]::WriteAllText("$stage/local.txt",'do not install')
    $before=@{}
    foreach ($item in Get-ChildItem -LiteralPath $dest -File -Recurse) {
        $before[[IO.Path]::GetRelativePath($dest,$item.FullName)]=(Get-FileHash -LiteralPath $item.FullName).Hash
    }
    [IO.Compression.ZipFile]::CreateFromDirectory($stage,"$dir/payload.zip")
    # Failure after the first two replacements must restore those two files.
    $lock=[IO.File]::Open("$dest/wdctl.exe",'Open','Read','Read')
    try {
        & $test --portable "$dir/payload.zip" 2>$null
        if ($LASTEXITCODE -ne 2) {throw "Expected locked file rejection, got $LASTEXITCODE"}
    } finally {$lock.Dispose()}
    Compare-PortableTree $before
    & $test --portable "$dir/payload.zip"
    if ($LASTEXITCODE) {throw "ZIP upgrade failed with $LASTEXITCODE"}
    $after=$before.Clone()
    foreach ($file in $known) {$after[$file]=(Get-FileHash -LiteralPath "$stage/$file").Hash}
    Compare-PortableTree $after
    Write-Output 'Rollback, version checks, seven file replacements and preservation of personal files OK'
} finally {
    $env:WALLPAPERDESK_TEST_DIR=$previous
}
