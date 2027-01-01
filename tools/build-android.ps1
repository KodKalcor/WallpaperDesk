#Requires -Version 7.4
[CmdletBinding()]
param(
    [string]$Sdk=$env:ANDROID_HOME,
    [string]$Ndk=$env:ANDROID_NDK_HOME,
    [string]$Jdk=$env:JAVA_HOME,
    [string]$BuildTools='37.0.0',
    [string]$Keystore,
    [string]$Alias='wallpaperdesk',
    [switch]$PlayerTest,
    [switch]$ClockTest,
    [switch]$ScaleTest
)
$ErrorActionPreference='Stop'
if ($ScaleTest) {$ClockTest=$true}
if ($ClockTest) {$PlayerTest=$true}
if (!$IsWindows) {throw 'Use PowerShell on Windows with the Windows NDK tools'}
$root=Split-Path -Parent $PSScriptRoot
$source=Join-Path $root 'platforms/android'
$bin=Join-Path $Sdk "build-tools/$BuildTools"
$tools=Join-Path $Ndk 'toolchains/llvm/prebuilt/windows-x86_64/bin'
$platform=Join-Path $Sdk 'platforms/android-36/android.jar'
foreach ($file in $platform,"$tools/clang.exe","$bin/aapt2.exe","$Jdk/bin/javac.exe") {
    if (!(Test-Path -LiteralPath $file)) {throw "Required tool missing at $file"}
}
$version=[version]([regex]::Match((Get-Content "$root/CMakeLists.txt" -Raw),'WallpaperDesk VERSION ([\d.]+)').Groups[1].Value)
$number=$version.Major*10000+$version.Minor*100+$version.Build
$state=(New-Item -ItemType Directory -Force "$root/out/android").FullName
$build=(New-Item -ItemType Directory "$state/build-$([Guid]::NewGuid().ToString('N'))").FullName
$null=New-Item -ItemType Directory -Force "$root/dist","$build/classes","$build/dex","$build/gen","$build/assets/examples"
$destination="$root/dist/WallpaperDesk-$version-android.apk"
$manifest="$source/AndroidManifest.xml"
$linkOptions=@()
if ($PlayerTest) {
    $manifest="$source/tests/AndroidManifest.xml"
    $linkOptions=@('--custom-package','io.github.kodkalcor.wallpaperdesk')
    $destination="$state/SessionTest.apk"
}
$java=$env:JAVA_HOME
$original=$env:WD_APK_PASSWORD
function Confirm-AndroidStep([string]$Step) {
    if ($LASTEXITCODE) {throw "$Step failed with exit code $LASTEXITCODE"}
}
Push-Location $root
try {
    $env:JAVA_HOME=$Jdk
    $targets=[ordered]@{
        'arm64-v8a'='aarch64-linux-android26'
        'armeabi-v7a'='armv7a-linux-androideabi26'
        'x86'='i686-linux-android26'
        'x86_64'='x86_64-linux-android26'
    }
    foreach ($abi in $targets.Keys) {
        $dir=(New-Item -ItemType Directory -Force "$build/lib/$abi").FullName
        $shared="$dir/libwallpaperdesk.so"
        & "$tools/clang.exe" "--target=$($targets[$abi])" -shared -std=c23 -O2 -fPIC `
            -ffunction-sections -fdata-sections -fvisibility=hidden -Wall -Wextra -Wpedantic -Werror -Isrc `
            '-Wl,--gc-sections,-z,max-page-size=16384,-z,common-page-size=16384,-z,relro,-z,now,--no-undefined' `
            -s -o $shared src/core.c src/playlist.c src/deck.c src/plan.c src/update.c platforms/android/update.c `
            src/upscale.c src/compare.c platforms/android/scale.c platforms/android/bridge.c platforms/android/render.c `
            -landroid -lEGL -lGLESv2 -ljnigraphics -lm
        Confirm-AndroidStep "C23 compilation for $abi"
        $loads=(& "$tools/llvm-readelf.exe" -lW $shared) -match '^\s*LOAD\s+'
        if (!$loads -or ($loads -notmatch '\s0x4000\s*$')) {throw "Bad ELF alignment in $abi"}
        $exports=(& "$tools/llvm-nm.exe" --dynamic --defined-only $shared) -match ' Java_io_github_kodkalcor_wallpaperdesk_Native_'
        $expected=Select-String -Path "$source/java/Native.java" -Pattern 'native \S+ (\w+)\('
        foreach ($method in $expected) {
            $name=$method.Matches[0].Groups[1].Value
            if (!($exports -cmatch ("_Native_"+$name+'$'))) {throw "Missing $name in $abi"}
        }
        if ($exports.Count -ne $expected.Count) {throw "JNI method count mismatch in $abi"}
        Write-Output "$abi  $((Get-Item $shared).Length) B, $($exports.Count) JNI methods, 16 KiB aligned"
    }

    Get-ChildItem "$root/examples" -File | Where-Object Extension -In '.mp4','.png','.wdlist' |
        Copy-Item -Destination "$build/assets/examples"
    if ($ClockTest) {
        & "$PSScriptRoot/clock-fixtures.ps1" -Directory "$build/assets/examples" -IncludeShortLoop
    }
    if ($ScaleTest) {
        & ffmpeg -loglevel error -nostdin -f lavfi -i 'testsrc2=size=320x180:rate=24:duration=2' `
            -f lavfi -i 'anullsrc=r=48000:cl=stereo:d=2' -c:a aac -c:v libx264 -pix_fmt yuv420p `
            -colorspace bt709 -color_trc bt709 -color_primaries bt709 -g 24 "$build/assets/examples/scale.mp4"
        Confirm-AndroidStep 'Android scale fixture'
        & ffmpeg -loglevel error -nostdin -display_rotation 90 -i "$build/assets/examples/scale.mp4" `
            -an -c:v copy "$build/assets/examples/rotate.mp4"
        Confirm-AndroidStep 'Android portrait fixture'
    }
    Copy-Item -LiteralPath "$root/LICENSE" -Destination "$build/assets/LICENSE"
    & "$bin/aapt2.exe" compile --dir "$source/res" -o "$build/compiled.zip"
    Confirm-AndroidStep 'Resources'
    & "$bin/aapt2.exe" link -I $platform --manifest $manifest @linkOptions `
        -0 mp4 -0 png -0 so --java "$build/gen" --min-sdk-version 26 --target-sdk-version 36 `
        --version-code $number --version-name $version.ToString() -o "$build/base.apk" "$build/compiled.zip"
    Confirm-AndroidStep 'Resource linking'
    $files=(Get-ChildItem "$source/java","$build/gen" -Filter '*.java' -Recurse).FullName
    if ($PlayerTest) { $files+=(Get-ChildItem "$source/tests" -Filter '*.java').FullName }
    & "$Jdk/bin/javac.exe" -encoding UTF-8 -source 8 -target 8 -Xlint:-options -bootclasspath "$bin/core-lambda-stubs.jar;$platform" `
        -d "$build/classes" @files
    Confirm-AndroidStep 'Java API bridge'
    & "$Jdk/bin/jar.exe" cf "$build/classes.jar" -C "$build/classes" .
    Confirm-AndroidStep 'JAR packaging'
    & "$bin/d8.bat" --min-api 26 --lib $platform --output "$build/dex" "$build/classes.jar"
    Confirm-AndroidStep 'DEX compilation'
    $archive=[IO.Compression.ZipFile]::Open("$build/base.apk",'Update')
    try {
        $entries=@{'classes.dex'="$build/dex/classes.dex"}
        foreach ($abi in $targets.Keys) {
            $path="lib/$abi/libwallpaperdesk.so"
            $entries[$path]="$build/$path"
        }
        # aapt2 on Windows can lose non-ASCII asset names. Write UTF-8 ZIP entries
        # directly and leave video data seekable for AssetManager.openFd().
        foreach ($asset in Get-ChildItem "$build/assets" -File -Recurse) {
            $entries[[IO.Path]::GetRelativePath($build,$asset.FullName).Replace('\','/')]=$asset.FullName
        }
        foreach ($clip in 'clock0','clock1','loop1') {
            if ($entries.ContainsKey("assets/examples/$clip.mp4") -ne [bool]$ClockTest) {
                throw "Unexpected frame clock assets for this build"
            }
        }
        foreach ($path in $entries.Keys) {
            $null=[IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive,$entries[$path],$path,'NoCompression')
        }
    } finally { $archive.Dispose() }

    & "$bin/zipalign.exe" -f -P 16 4 "$build/base.apk" "$build/aligned.apk"
    Confirm-AndroidStep 'APK alignment'
    if (!$Keystore) {
        # An application-specific test certificate, never the publisher's identity.
        $Keystore="$state/local-test.p12"
        $secret="$state/local-test.dpapi"
        if (!(Test-Path -LiteralPath $Keystore)) {
            $env:WD_APK_PASSWORD=[Convert]::ToHexString([Security.Cryptography.RandomNumberGenerator]::GetBytes(32))
            $env:WD_APK_PASSWORD | ConvertTo-SecureString -AsPlainText -Force | ConvertFrom-SecureString |
                Set-Content -LiteralPath $secret
            & "$Jdk/bin/keytool.exe" -genkeypair -storetype PKCS12 -keystore $Keystore -alias $Alias `
                -storepass:env WD_APK_PASSWORD -keypass:env WD_APK_PASSWORD -keyalg RSA -keysize 3072 `
                -validity 10000 -dname 'CN=WallpaperDesk local test' -noprompt
            Confirm-AndroidStep 'Test certificate'
        } else {
            $secure=(Get-Content -LiteralPath $secret -Raw).Trim() | ConvertTo-SecureString
            $env:WD_APK_PASSWORD=[Net.NetworkCredential]::new('', $secure).Password
        }
    }
    if (!$env:WD_APK_PASSWORD) {throw 'Set WD_APK_PASSWORD for the specified keystore'}
    & "$bin/apksigner.bat" sign --ks $Keystore --ks-key-alias $Alias --ks-pass env:WD_APK_PASSWORD `
        --key-pass env:WD_APK_PASSWORD --v4-signing-enabled false --out "$build/app.apk" "$build/aligned.apk"
    Confirm-AndroidStep 'Signing'
    & "$bin/apksigner.bat" verify --verbose "$build/app.apk"
    Confirm-AndroidStep 'Signature verification'
    & "$bin/zipalign.exe" -c -P 16 4 "$build/app.apk"
    Confirm-AndroidStep 'Verification of ZIP alignment'
    Copy-Item -LiteralPath "$build/app.apk" -Destination $destination -Force
    Get-FileHash -LiteralPath $destination -Algorithm SHA256
} finally {
    $env:JAVA_HOME=$java
    $env:WD_APK_PASSWORD=$original
    Pop-Location
}
