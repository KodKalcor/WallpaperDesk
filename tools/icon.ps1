$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$assets = Join-Path $root 'res'
$work = Join-Path $root 'out\icon'
New-Item -ItemType Directory -Path $work -Force | Out-Null
$sizes = @(16, 20, 24, 32, 40, 48, 64, 128, 256)
$images = foreach ($size in $sizes) {
    $png = Join-Path $work "$size.png"
    & rsvg-convert.exe -w $size -h $size -o $png (Join-Path $assets 'mark.svg')
    if ($LASTEXITCODE) { throw 'Unable to render the icon' }
    ,([System.IO.File]::ReadAllBytes($png))
}
$file = [System.IO.File]::Create((Join-Path $assets 'app.ico'))
$writer = [System.IO.BinaryWriter]::new($file)
try {
    $writer.Write([uint16]0)
    $writer.Write([uint16]1)
    $writer.Write([uint16]$sizes.Count)
    $offset = 6 + 16 * $sizes.Count
    for ($i = 0; $i -lt $sizes.Count; $i++) {
        $size = [byte]($sizes[$i] % 256)
        $writer.Write($size)
        $writer.Write($size)
        $writer.Write([uint16]0)
        $writer.Write([uint16]1)
        $writer.Write([uint16]32)
        $writer.Write([uint32]$images[$i].Length)
        $writer.Write([uint32]$offset)
        $offset += $images[$i].Length
    }
    foreach ($data in $images) { $writer.Write([byte[]]$data) }
} finally {
    $writer.Dispose()
    $file.Dispose()
}
