# Turns logo.png into a multi-size logo.ico for the app and the setup.
param([string]$Png, [string]$Ico)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$source = [System.Drawing.Image]::FromFile($Png)
$sizes = 16, 24, 32, 48, 64, 128, 256
$images = foreach ($size in $sizes) {
    $bitmap = New-Object System.Drawing.Bitmap $size, $size
    $g = [System.Drawing.Graphics]::FromImage($bitmap)
    $g.InterpolationMode = 'HighQualityBicubic'
    $scale = [Math]::Min($size / $source.Width, $size / $source.Height)
    $w = $source.Width * $scale
    $h = $source.Height * $scale
    $g.DrawImage($source, [single](($size - $w) / 2), [single](($size - $h) / 2), [single]$w, [single]$h)
    $stream = New-Object System.IO.MemoryStream
    $bitmap.Save($stream, [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bitmap.Dispose()
    , $stream.ToArray()
}
$source.Dispose()
$out = New-Object System.IO.BinaryWriter ([System.IO.File]::Create($Ico))
$out.Write([uint16]0); $out.Write([uint16]1); $out.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $dim = [byte]($sizes[$i] % 256)
    $out.Write($dim); $out.Write($dim); $out.Write([byte]0); $out.Write([byte]0)
    $out.Write([uint16]1); $out.Write([uint16]32)
    $out.Write([uint32]$images[$i].Length); $out.Write([uint32]$offset)
    $offset += $images[$i].Length
}
foreach ($image in $images) { $out.Write([byte[]]$image) }
$out.Close()
