#Requires -Version 7.4
[CmdletBinding()]
param(
    [ValidateSet('x86','x64','arm64')][string[]]$Arch=@('x86','x64','arm64'),
    [string]$LLVMDir='out\deps\llvm-mingw-20261215-ucrt-x86_64',
    [string]$SQLiteDir='out\deps\sqlite-amalgamation-3550000',
    [switch]$FetchTools,
    [switch]$Package,
    [switch]$ZipOnly,
    [string]$Wix='out\wix\wix.exe'
)
$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
function Get-DeskArchive([string]$Uri,[string]$Sha256) {
    $dir=Join-Path $root 'out\deps'
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    $file=Join-Path $dir $Uri.Split('/')[-1]
    if (!(Test-Path -LiteralPath $file)) {
        & curl.exe -fsSL --retry 3 --connect-timeout 15 --max-time 1800 --output $file $Uri
        if ($LASTEXITCODE) {throw "Download failed for $Uri"}
    }
    if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $Sha256) {
        throw "Unexpected SHA-256 for $file"
    }
    & tar.exe -xf $file -C $dir
    if ($LASTEXITCODE) { throw "Cannot unpack $file" }
}

$start=Get-Location
$previous=$env:PATH
try {
    Set-Location -LiteralPath $root
    if ($FetchTools) {
        Get-DeskArchive 'https://github.com/mstorsjo/llvm-mingw/releases/download/20261215/llvm-mingw-20261215-ucrt-x86_64.zip' `
            '3a8a99a53ba23f48e8f9c41214e3170a97aeb1b0b7d9dd2eb4e2c514669a2797'
        Get-DeskArchive 'https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip' `
            'c3408626159420e3096ff78825648787eb92e3e1250ecbae1ea096cfeb1fd782'
    }
    $llvm=(Resolve-Path -LiteralPath (Join-Path $LLVMDir 'bin')).Path.Replace('\','/')
    $sqlite=(Resolve-Path -LiteralPath $SQLiteDir).Path.Replace('\','/')
    $env:PATH=$llvm+';'+$env:PATH
    foreach ($target in $Arch) {
        $prefix=@{x86='i686';x64='x86_64';arm64='aarch64'}[$target]+'-w64-mingw32'
        $build="out/$target"
        & cmake -S . -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=Windows `
            "-DCMAKE_C_COMPILER=$llvm/$prefix-clang.exe" "-DCMAKE_RC_COMPILER=$llvm/$prefix-windres.exe" `
            "-DWD_SQLITE_DIR=$sqlite"
        if ($LASTEXITCODE) {throw "Configuration failed for $target"}
        & cmake --build $build --parallel 8
        if ($LASTEXITCODE) {throw "Build failed for $target"}
        if ($Package) {
            & "$PSScriptRoot\package.ps1" -Build $build -Arch $target -Wix $Wix -ZipOnly:$ZipOnly
        }
    }
} finally {
    $env:PATH=$previous
    Set-Location -LiteralPath $start.Path
}
