# Store multiple PNG sizes in the ICO so Explorer and the taskbar use the closest size.
Add-Type -AssemblyName System.Drawing
$image = [Drawing.Image]::FromFile("$PSScriptRoot\..\assets\AppIcon.png")
$target = "$PSScriptRoot\..\src\Studio\Panel.ico"
$writer = [IO.BinaryWriter]::new([IO.File]::Create($target))
$sizes = 16,20,24,32,40,48,64,96,128,256
$offset = 6 + 16 * $sizes.Count
$buffers = [Collections.Generic.List[byte[]]]::new()
try {
    $writer.Write([uint16]0)
    $writer.Write([uint16]1)
    $writer.Write([uint16]$sizes.Count)
    foreach ($size in $sizes) {
        $bitmap = [Drawing.Bitmap]::new($size,$size)
        $graphics = [Drawing.Graphics]::FromImage($bitmap)
        $graphics.InterpolationMode = 'HighQualityBicubic'
        $graphics.PixelOffsetMode = 'HighQuality'
        $graphics.DrawImage($image,0,0,$size,$size)
        $stream = [IO.MemoryStream]::new()
        $bitmap.Save($stream,[Drawing.Imaging.ImageFormat]::Png)
        $buffer = $stream.ToArray()
        $buffers.Add($buffer)
        $writer.Write([byte]($size % 256))
        $writer.Write([byte]($size % 256))
        $writer.Write([uint16]0)
        $writer.Write([uint16]1)
        $writer.Write([uint16]32)
        $writer.Write([int]$buffer.Length)
        $writer.Write([int]$offset)
        $offset += $buffer.Length
        $stream.Dispose()
        $graphics.Dispose()
        $bitmap.Dispose()
    }
    foreach ($buffer in $buffers) { $writer.Write($buffer) }
} finally {
    $writer.Dispose()
    $image.Dispose()
}
