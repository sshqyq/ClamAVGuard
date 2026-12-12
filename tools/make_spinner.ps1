Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent $PSScriptRoot   # 工程根目录（本脚本位于 tools\）
$src = [System.Drawing.Bitmap]::FromFile("$root\skin\full.png")
$x0 = 1300; $y0 = 522; $w = 100; $h = 90
$out = New-Object System.Drawing.Bitmap $w, $h, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
for ($y = 0; $y -lt $h; $y++) {
  for ($x = 0; $x -lt $w; $x++) {
    $c = $src.GetPixel($x0 + $x, $y0 + $y)
    $mn = [math]::Min($c.R, [math]::Min($c.G, $c.B))
    $a = ($mn - 95) / 160.0
    if ($a -lt 0) { $a = 0 }
    if ($a -gt 1) { $a = 1 }
    $al = [int]($a * 202)
    $out.SetPixel($x, $y, [System.Drawing.Color]::FromArgb($al, $c.R, $c.G, $c.B))
  }
}
$out.Save("$root\skin\spinner.png", [System.Drawing.Imaging.ImageFormat]::Png)
$out.Dispose(); $src.Dispose()

# 预览：贴到插画显示器屏幕中央（客户区 1107,597），放大 2 倍看抠图质量
$bg = [System.Drawing.Bitmap]::FromFile("$root\final-main-installed.png")
$sp = [System.Drawing.Bitmap]::FromFile("$root\skin\spinner.png")
$d = New-Object System.Drawing.Bitmap 600, 400
$g = [System.Drawing.Graphics]::FromImage($d)
$g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
$g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
$g.DrawImage($bg, (New-Object System.Drawing.Rectangle 0,0,600,400), (New-Object System.Drawing.Rectangle 1000,480,300,200), [System.Drawing.GraphicsUnit]::Pixel)
$g.DrawImage($sp, 300-55, 200-49, 110, 99)
$g.Dispose()
$d.Save("$root\z-spinner-on-screen.png", [System.Drawing.Imaging.ImageFormat]::Png)
$d.Dispose(); $bg.Dispose(); $sp.Dispose()
"ok"

