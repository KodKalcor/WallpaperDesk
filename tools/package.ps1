#Requires -Version 7.4
[CmdletBinding()]
param(
    [string]$Build='out\release',
    [string]$Wix='out\wix\wix.exe',
    [ValidateSet('x64','x86','arm64')][string]$Arch='x64',
    [switch]$ZipOnly
)
$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
$start=Get-Location
try {
    Set-Location -LiteralPath $root
    $buildDir=(Resolve-Path -LiteralPath $Build).Path
    $cache=Get-Content -LiteralPath (Join-Path $buildDir 'CMakeCache.txt')
    $version=($cache | Where-Object { $_ -match '^CMAKE_PROJECT_VERSION:STATIC=' }) -replace '^.*=',''
    if ($version -notmatch '^\d+\.\d+\.\d+$') { throw 'Configure CMake first' }
    $name="WallpaperDesk-$version-windows-$Arch"
    $machine=@{x64=0x8664;arm64=0xaa64;x86=0x014c}[$Arch]
    $temp=Join-Path $root ('out\package-'+[Guid]::NewGuid().ToString('N'))
    $stage=Join-Path $temp 'files'
    $dist=Join-Path $root 'dist'
    New-Item -ItemType Directory -Force -Path $stage,$dist | Out-Null
    & cmake --build $buildDir --config Release
    if ($LASTEXITCODE) { throw 'Build failed' }
    $system=[Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString().ToLowerInvariant()
    if ($Arch -eq $system -or ($Arch -eq 'x86' -and $system -eq 'x64')) {
        & ctest --test-dir $buildDir -C Release --output-on-failure --no-tests=error
        if ($LASTEXITCODE) { throw 'Tests failed' }
    } else {
        Write-Warning "Cross-build $Arch on $system. Native execution tests are outstanding."
    }
    & cmake --install $buildDir --config Release --prefix $stage
    if ($LASTEXITCODE) { throw 'Install layout failed' }
    foreach ($program in 'WallpaperDesk','DeskLibrary','DeskPhoto','DeskVideo','wdctl') {
        $exe=Get-Item -LiteralPath (Join-Path $stage "$program.exe")
        if ($exe.VersionInfo.ProductVersion -ne $version) { throw "Product version mismatch $program" }
        if ($exe.VersionInfo.CompanyName -ne 'VARNETH INTERACTIVE') { throw "Publisher mismatch $program" }
        $bytes=[IO.File]::ReadAllBytes($exe.FullName)
        $header=[BitConverter]::ToInt32($bytes,60)
        if ([BitConverter]::ToUInt32($bytes,$header) -ne 0x4550 -or
            [BitConverter]::ToUInt16($bytes,$header+4) -ne $machine) {throw "Wrong PE target $program"}
        if ($program -eq 'DeskLibrary' -and ![Text.Encoding]::Unicode.GetString($bytes).Contains('Шаг плейлиста')) {
            throw 'Russian dialog resource encoding mismatch'
        }
    }

    $zip=Join-Path $temp "$name.zip"
    [System.IO.Compression.ZipFile]::CreateFromDirectory($stage,$zip,
        [System.IO.Compression.CompressionLevel]::Optimal,$false,[System.Text.Encoding]::UTF8)
    $expanded=Join-Path $temp 'zip'
    [System.IO.Compression.ZipFile]::ExtractToDirectory($zip,$expanded)
    $outputs=@($zip)
    if (-not $ZipOnly) {
        $msi=Join-Path $temp "$name.msi"
        $decompiled=Join-Path $temp 'contents.wxs'
        $extracted=Join-Path $temp 'msi'
        & $Wix build packaging\WallpaperDesk.wxs -arch $Arch -d "Target=$Arch" -d "Version=$version" -d "Stage=$stage" `
            -intermediateFolder (Join-Path $temp 'wix') -pdbtype none -o $msi
        if ($LASTEXITCODE) { throw 'MSI build failed' }
        & $Wix msi decompile $msi -o $decompiled -x $extracted
        if ($LASTEXITCODE) { throw 'MSI inspection failed' }
        [xml]$layout=Get-Content -LiteralPath $decompiled -Raw
        if ($layout.Wix.Package.Scope -ne 'perUser') { throw 'Unexpected installation scope' }
        $files=$layout.SelectNodes("//*[local-name()='File']")
        if ($files.Count -ne (Get-ChildItem -LiteralPath $stage -File -Recurse).Count) { throw 'MSI contents mismatch' }
        $outputs+=$msi
    }
    foreach ($item in Get-ChildItem -LiteralPath $stage -File -Recurse) {
        $relative=[System.IO.Path]::GetRelativePath($stage,$item.FullName)
        $expected=(Get-FileHash -LiteralPath $item.FullName -Algorithm SHA256).Hash
        $unpacked=Join-Path $expanded $relative
        if ((Get-FileHash -LiteralPath $unpacked).Hash -ne $expected) { throw "ZIP mismatch $relative" }
        if (-not $ZipOnly) {
            $entry=@($files | Where-Object { $_.Name -eq $item.Name })
            if ($entry.Count -ne 1) { throw "MSI entry missing $relative" }
            $payload=Join-Path $extracted ('File\'+$entry[0].Id)
            if ((Get-FileHash -LiteralPath $payload).Hash -ne $expected) { throw "MSI mismatch $relative" }
        }
        Write-Host "Verified $relative"
    }
    $lines=foreach ($path in $outputs) {
        $file=Copy-Item -LiteralPath $path -Destination $dist -PassThru -Force
        $sum=(Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        "$sum  $($file.Name)"
    }
    Get-ChildItem -LiteralPath $dist -File -Filter "WallpaperDesk-$version-*" |
        Sort-Object Name | ForEach-Object {
            $sum=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
            "$sum  $($_.Name)"
        } | Set-Content -LiteralPath (Join-Path $dist 'SHA256SUMS.txt') -Encoding ascii
    $lines
} finally {
    Set-Location -LiteralPath $start.Path
}
