#Requires -Version 7.4
[CmdletBinding()]
param(
    [string]$Build='out\release',
    [string]$Wix='out\wix\wix.exe',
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
    $name="WallpaperDesk-$version-win64"
    $temp=Join-Path $root ('out\package-'+[Guid]::NewGuid().ToString('N'))
    $stage=Join-Path $temp 'files'
    $dist=Join-Path $root 'dist'
    New-Item -ItemType Directory -Force -Path $stage,$dist | Out-Null
    & cmake --build $buildDir --config Release
    if ($LASTEXITCODE) { throw 'Build failed' }
    & ctest --test-dir $buildDir -C Release --output-on-failure --no-tests=error
    if ($LASTEXITCODE) { throw 'Tests failed' }
    & cmake --install $buildDir --config Release --prefix $stage
    if ($LASTEXITCODE) { throw 'Install layout failed' }
    $exe=Get-Item -LiteralPath (Join-Path $stage 'WallpaperDesk.exe')
    if ($exe.VersionInfo.ProductVersion -ne $version) { throw 'Product version mismatch' }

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
        & $Wix build packaging\WallpaperDesk.wxs -arch x64 -d "Version=$version" -d "Stage=$stage" `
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
    $lines | Set-Content -LiteralPath (Join-Path $dist 'SHA256SUMS.txt') -Encoding ascii
    $lines
} finally {
    Set-Location -LiteralPath $start.Path
}
