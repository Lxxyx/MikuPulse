# Generate a neutral background and locally drawn symbols for the public build.
param([string]$Destination = "$PSScriptRoot\dist")
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
New-Item -ItemType Directory -Force "$Destination\icons" | Out-Null

$icon = [Drawing.Bitmap]::new(64,64)
$g = [Drawing.Graphics]::FromImage($icon)
$g.SmoothingMode = 'AntiAlias'
$g.Clear([Drawing.Color]::FromArgb(0,111,128))
$pen = [Drawing.Pen]::new([Drawing.Color]::White,4)
$pen.LineJoin = 'Round'
$g.DrawLines($pen,[Drawing.Point[]]@('6,32','18,32','25,14','36,50','43,32','58,32'))
$stream = [IO.File]::Create("$PSScriptRoot\..\src\Studio\Panel.ico")
[Drawing.Icon]::FromHandle($icon.GetHicon()).Save($stream)
$stream.Dispose()
$g.Dispose()
$icon.Dispose()

$bmp = [Drawing.Bitmap]::new(2172,724)
$g = [Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode = 'AntiAlias'
$rect = [Drawing.Rectangle]::new(0,0,2172,724)
$gradient = [Drawing.Drawing2D.LinearGradientBrush]::new($rect,[Drawing.Color]::FromArgb(6,12,25),[Drawing.Color]::FromArgb(14,83,114),18.0)
$g.FillRectangle($gradient,$rect)
for ($i=0; $i -lt 65; $i++) {
    $pen.Color=[Drawing.Color]::FromArgb(110,60,210,230)
    $pen.Width=1.6
    $g.DrawBezier($pen,0,(480+3*$i),1200,(150+9*$i),1660,(-600+9*$i),2300,(170+7*$i))
}
New-Item -ItemType Directory -Force "$Destination\Wallpapers" | Out-Null
$bmp.Save("$Destination\Wallpapers\cccccccccccccccccccccccccccccccc.png",[Drawing.Imaging.ImageFormat]::Png)
$g.Dispose()
$bmp.Dispose()
$pen.Dispose()

# Two vector scenes for the alternate layouts.
New-Item -ItemType Directory -Force "$Destination\Wallpapers" | Out-Null
$frame = [Drawing.Rectangle]::new(0,0,1920,462)
function New-SceneBrush([string]$Top,[string]$Bottom) {
    [Drawing.Drawing2D.LinearGradientBrush]::new($frame, [Drawing.ColorTranslator]::FromHtml($Top), [Drawing.ColorTranslator]::FromHtml($Bottom),90.0)
}
function New-SceneColor([string]$Hex) {
    [Drawing.SolidBrush]::new([Drawing.ColorTranslator]::FromHtml($Hex))
}
$bmp=[Drawing.Bitmap]::new(1920,462)
$g=[Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode='AntiAlias'
$g.FillRectangle((New-SceneBrush '#392A59' '#FFAC68'),$frame)
$g.FillEllipse((New-SceneColor '#FFE4A3'),1460,55,284,284)
$random=[Random]::new(51)
foreach($level in 0..3) {
    $col=@('#AC5869','#753855','#422B4C','#201F39')[$level]
    $points=[Collections.Generic.List[Drawing.PointF]]::new()
    $points.Add([Drawing.PointF]::new(0,462))
    foreach($step in 0..96) {
        $x=$step*20
        $y=208+58*$level+40*[Math]::Sin($x/137+2*$level)+24*[Math]::Cos($x/54+$level)+$random.Next(-10,10)
        $points.Add([Drawing.PointF]::new($x,$y))
    }
    $points.Add([Drawing.PointF]::new(1920,462))
    $g.FillPolygon((New-SceneColor $col),$points.ToArray())
}
$bmp.Save("$Destination\Wallpapers\aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.png",[Drawing.Imaging.ImageFormat]::Png)
$g.FillRectangle((New-SceneBrush '#100F2A' '#493677'),$frame)
foreach($i in 1..650) {
    $r=$random.Next(1,4)
    $g.FillEllipse([Drawing.Brushes]::Lavender,$random.Next(1920),$random.Next(462),$r,$r)
}
$g.TranslateTransform(1150,235)
$g.RotateTransform(-13)
$orbit=[Drawing.Pen]::new([Drawing.Color]::FromArgb(150,193,180,252),2)
foreach($i in 1..5) {
    $r=210+102*$i
    $g.DrawEllipse($orbit,-$r,(-$r/5),(2*$r),(2*$r/5))
}
$planet=[Drawing.Drawing2D.LinearGradientBrush]::new([Drawing.Rectangle]::new(-182,-182,364,364),[Drawing.Color]::FromArgb(240,220,255),[Drawing.Color]::FromArgb(50,33,105),62.0)
$g.FillEllipse($planet,-180,-180,360,360)
$orbit.Color=[Drawing.Color]::FromArgb(210,234,228,255)
foreach ($j in 0..16) {
    $g.DrawArc($orbit,(-390-$j*4),(-61-$j), (780+$j*8),(122+$j*2),0,180)
}
$g.FillEllipse([Drawing.Brushes]::Lavender,-618,-44,27,27)
$bmp.Save("$Destination\Wallpapers\bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb.png",[Drawing.Imaging.ImageFormat]::Png)
$g.Dispose()
$bmp.Dispose()
