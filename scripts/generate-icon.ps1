param(
    [string]$OutPath = "$PSScriptRoot\..\assets\soundunlocker.ico"
)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing

function Render-IconPng([int]$size) {
    $bmp = [System.Drawing.Bitmap]::new($size, $size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)

    [float]$s = $size
    [float]$pad = $s * 0.07
    [float]$diam = $s - (2.0 * $pad)
    $rect = [System.Drawing.RectangleF]::new($pad, $pad, $diam, $diam)

    # Dark glossy circle badge with cyan-to-orange boost ring
    $bgBrush = [System.Drawing.Drawing2D.LinearGradientBrush]::new(
        [System.Drawing.PointF]::new(0.0, 0.0),
        [System.Drawing.PointF]::new($s, $s),
        [System.Drawing.Color]::FromArgb(255, 16, 22, 36),
        [System.Drawing.Color]::FromArgb(255, 30, 18, 52)
    )
    $g.FillEllipse($bgBrush, $rect)
    $bgBrush.Dispose()

    $ringBrush = [System.Drawing.Drawing2D.LinearGradientBrush]::new(
        [System.Drawing.PointF]::new(0.0, 0.0),
        [System.Drawing.PointF]::new($s, $s),
        [System.Drawing.Color]::FromArgb(255, 34, 211, 238),
        [System.Drawing.Color]::FromArgb(255, 249, 115, 22)
    )
    [float]$ringW = [Math]::Max(1.6, $s * 0.07)
    $ringPen = [System.Drawing.Pen]::new($ringBrush, $ringW)
    $g.DrawEllipse($ringPen, $rect)
    $ringPen.Dispose()

    # Crisp white speaker silhouette
    [System.Drawing.PointF[]]$spkPoints = @(
        [System.Drawing.PointF]::new($s * 0.22, $s * 0.41),
        [System.Drawing.PointF]::new($s * 0.34, $s * 0.41),
        [System.Drawing.PointF]::new($s * 0.50, $s * 0.27),
        [System.Drawing.PointF]::new($s * 0.50, $s * 0.73),
        [System.Drawing.PointF]::new($s * 0.34, $s * 0.59),
        [System.Drawing.PointF]::new($s * 0.22, $s * 0.59)
    )
    $whiteBrush = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(255, 241, 245, 249))
    $g.FillPolygon($whiteBrush, $spkPoints)
    $whiteBrush.Dispose()

    # Two glowing boost sound-wave arcs
    [float]$arcW = [Math]::Max(1.4, $s * 0.068)
    $pen1 = [System.Drawing.Pen]::new([System.Drawing.Color]::FromArgb(255, 34, 211, 238), $arcW)
    $pen1.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
    $pen1.EndCap = [System.Drawing.Drawing2D.LineCap]::Round
    $g.DrawArc($pen1, [float]($s * 0.46), [float]($s * 0.34), [float]($s * 0.22), [float]($s * 0.32), [float](-55), [float]110)
    $pen1.Dispose()

    $pen2 = [System.Drawing.Pen]::new([System.Drawing.Color]::FromArgb(255, 249, 115, 22), $arcW)
    $pen2.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
    $pen2.EndCap = [System.Drawing.Drawing2D.LineCap]::Round
    $g.DrawArc($pen2, [float]($s * 0.52), [float]($s * 0.23), [float]($s * 0.30), [float]($s * 0.54), [float](-55), [float]110)
    $pen2.Dispose()

    $ringBrush.Dispose()
    $g.Dispose()

    $ms = [System.IO.MemoryStream]::new()
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    [byte[]]$bytes = $ms.ToArray()
    $ms.Dispose()
    return ,$bytes
}

$dir = Split-Path -Parent $OutPath
if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }

$sizes = @(16, 32, 48, 256)
$pngs = [System.Collections.Generic.List[byte[]]]::new()
foreach ($sz in $sizes) {
    $pngs.Add((Render-IconPng $sz))
}

$fs = [System.IO.File]::Create($OutPath)
$bw = [System.IO.BinaryWriter]::new($fs)

# ICONDIR header (6 bytes)
$bw.Write([UInt16]0)
$bw.Write([UInt16]1)
$bw.Write([UInt16]$sizes.Count)

[UInt32]$offset = 6 + (16 * $sizes.Count)
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $sz = $sizes[$i]
    [byte[]]$data = $pngs[$i]
    $dim = if ($sz -ge 256) { [byte]0 } else { [byte]$sz }
    $bw.Write($dim)
    $bw.Write($dim)
    $bw.Write([byte]0)
    $bw.Write([byte]0)
    $bw.Write([UInt16]1)
    $bw.Write([UInt16]32)
    $bw.Write([UInt32]$data.Length)
    $bw.Write($offset)
    $offset += [UInt32]$data.Length
}

foreach ($data in $pngs) {
    $bw.Write($data)
}

$bw.Flush()
$bw.Dispose()
$fs.Dispose()
Write-Host "Generated icon: $OutPath ($( (Get-Item $OutPath).Length ) bytes)"
