#Requires -Version 7.4
# A private key is needed only on the release machine. Builds of the public
# source use the checked-in public key and never need a signing credential.
[CmdletBinding(DefaultParameterSetName='Verify')]
param(
    [Parameter(Mandatory,ParameterSetName='Init')][switch]$Initialize,
    [Parameter(Mandatory,ParameterSetName='Sign')][switch]$Sign,
    [Parameter(ParameterSetName='Verify')][switch]$Verify,
    [string]$Directory="$PSScriptRoot/../dist",
    [string]$KeyFile="$PSScriptRoot/../out/keys/WallpaperDesk.Release.dpapi",
    [string]$PublicHeader="$PSScriptRoot/../src/update_public.h"
)

$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$hash=[Security.Cryptography.HashAlgorithmName]::SHA256
$padding=[Security.Cryptography.RSASignaturePadding]::Pkcs1
$scope=[Security.Cryptography.DataProtectionScope]::CurrentUser
$ascii=[Text.Encoding]::ASCII
$rsa=[Security.Cryptography.RSA]::Create()
try {
    if ($Initialize) {
        if (!$IsWindows) {throw 'Key initialization uses Windows DPAPI.'}
        if ((Test-Path -LiteralPath $KeyFile) -or (Test-Path -LiteralPath $PublicHeader)) {
            throw 'Refusing to overwrite an existing trust anchor or private key.'
        }
        $rsa.KeySize=3072
        $public=[Convert]::ToHexString($rsa.ExportSubjectPublicKeyInfo()).ToLowerInvariant()
        if ($public.Length -ne 844) {throw 'Unexpected public key encoding'}
        $private=$rsa.ExportPkcs8PrivateKey()
        try {
            $protected=[Security.Cryptography.ProtectedData]::Protect($private,$null,$scope)
        } finally {
            [Array]::Clear($private,0,$private.Length)
        }
        $null=[IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName([IO.Path]::GetFullPath($KeyFile)))
        $file=[IO.File]::Open($KeyFile,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
        try {$file.Write($protected,0,$protected.Length)} finally {$file.Dispose()}
        $text="#pragma once`n// Public RSA-3072 SubjectPublicKeyInfo, hex-encoded DER.`n#define WD_PUBLIC_KEY_HEX `"$public`"`n"
        $header=[IO.File]::Open($PublicHeader,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
        try {$header.Write($ascii.GetBytes($text))} finally {$header.Dispose()}
        Write-Output 'Created the public verification key and a private key protected by Windows DPAPI.'
        return
    }

    $source=Get-Content -Raw -LiteralPath $PublicHeader
    if ($source -cnotmatch '(?m)^#define WD_PUBLIC_KEY_HEX "([a-f0-9]{844})"\r?$') {throw 'Missing release public key'}
    $der=[Convert]::FromHexString($Matches[1])
    $used=0
    $rsa.ImportSubjectPublicKeyInfo($der,[ref]$used)
    if ($used -ne $der.Length -or $rsa.KeySize -ne 3072) {throw 'Invalid key'}

    $manifest=Join-Path $Directory 'WallpaperDesk.files'
    if ($Sign) {
        if (!$IsWindows) {throw 'Signing uses Windows DPAPI.'}
        & python.exe "$root/tools/verify-release.py" --dist $Directory
        if ($LASTEXITCODE) {throw 'Package verification failed'}
        $cmake=Get-Content -Raw "$root/CMakeLists.txt"
        if ($cmake -cnotmatch 'project\(WallpaperDesk VERSION ([0-9]+\.[0-9]+\.[0-9]+) ') {throw 'Missing version'}
        $version=$Matches[1]
        $prefix="WallpaperDesk-$version-"
        [string[]]$names=Get-ChildItem -LiteralPath $Directory -File |
            Where-Object {$_.Name.StartsWith($prefix,[StringComparison]::Ordinal)} |
            ForEach-Object {$_.Name.Substring($prefix.Length)}
        [Array]::Sort($names,[StringComparer]::Ordinal)
        $message="WallpaperDesk updates 1`nversion $version`n"
        foreach ($name in $names) {
            if ($name -cnotmatch '^[a-z][a-z0-9._-]{0,46}[a-z0-9]$' -or $name.Contains('..')) {throw 'Unsafe name'}
            $path=Join-Path $Directory ($prefix+$name)
            $bytes=(Get-Item -LiteralPath $path).Length
            if ($bytes -lt 1 -or $bytes -gt 512MB) {throw 'Unexpected package size'}
            $digest=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
            $message+="file $name $bytes $digest`n"
        }
        if (!$names.Count -or $names.Count -gt 32 -or $message.Length -gt 7350) {throw 'Invalid package count'}
        $private=[Security.Cryptography.ProtectedData]::Unprotect([IO.File]::ReadAllBytes($KeyFile),$null,$scope)
        try {
            $rsa.ImportPkcs8PrivateKey($private,[ref]$used)
            if ($used -ne $private.Length -or [Convert]::ToHexString($rsa.ExportSubjectPublicKeyInfo()) -cne
                [Convert]::ToHexString($der)) {throw 'Signing key differs from the public key in the application'}
        } finally {
            [Array]::Clear($private,0,$private.Length)
        }
        $signature=[Convert]::ToHexString($rsa.SignData($ascii.GetBytes($message),$hash,$padding)).ToLowerInvariant()
        [IO.File]::WriteAllText($manifest,$message+"signature $signature`n",$ascii)
    }
    $raw=[IO.File]::ReadAllBytes($manifest)
    if ($raw.Length -gt 8192 -or $raw.Where({$_ -ne 10 -and ($_ -lt 32 -or $_ -gt 126)},'First').Count) {
        throw 'Invalid manifest encoding'
    }
    $data=$ascii.GetString($raw)
    if ($data -cnotmatch '\A(WallpaperDesk updates 1\nversion ([0-9]+\.[0-9]+\.[0-9]+)\n(?:file [^\n]+\n){1,32})signature ([0-9a-f]{768})\n\z') {
        throw 'Malformed update manifest'
    }
    $message=$Matches[1]
    $version=$Matches[2]
    $signature=[Convert]::FromHexString($Matches[3])
    if (!$rsa.VerifyData($ascii.GetBytes($message),$signature,$hash,$padding)) {throw 'Signature rejected'}
    $rows=($message.TrimEnd() -split "`n") | Select-Object -Skip 2
    $previous=''
    foreach ($row in $rows) {
        if ($row -cnotmatch '^file ([a-z][a-z0-9._-]{0,46}[a-z0-9]) ([1-9][0-9]{0,8}) ([a-f0-9]{64})$') {
            throw 'Malformed package record'
        }
        $name=$Matches[1]
        $size=[long]$Matches[2]
        $expected=$Matches[3]
        if ($name.Contains('..') -or [StringComparer]::Ordinal.Compare($previous,$name) -ge 0 -or $size -gt 512MB) {
            throw 'Invalid package record'
        }
        $previous=$name
        $path=Join-Path $Directory "WallpaperDesk-$version-$name"
        if ((Get-Item -LiteralPath $path).Length -ne $size -or
            (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $expected) {
            throw "Package verification failed for $name"
        }
    }
    Write-Output "Verified signed WallpaperDesk $version catalog and $($rows.Count) packages."
} finally {
    $rsa.Dispose()
}
