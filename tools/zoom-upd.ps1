$d = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI"
Add-Type -AssemblyName System.Drawing
function PX($v) { [int]([math]::Round($v * 1350.0 / 1942.0)) }
function PY($v) { [int]([math]::Round($v * 844.0 / 1214.0)) }
$b = @(873,435,1009,539)
$imgs = @("$d\z30-idle.png", "$d\z32-fresh-upd.png")
$z = 6
$crops = @()
foreach ($f in $imgs) {
  $img = [System.Drawing.Bitmap]::FromFile($f)
  $x1 = PX($b[0]) - 4; $y1 = PY($b[1]) - 4; $x2 = PX($b[2]) + 4; $y2 = PY($b[3]) + 4
  $src = New-Object System.Drawing.Rectangle $x1, $y1, ($x2 - $x1), ($y2 - $y1)
  $out = New-Object System.Drawing.Bitmap ($src.Width * $z), ($src.Height * $z)
  $g = [System.Drawing.Graphics]::FromImage($out)
  $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::NearestNeighbor
  $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::Half
  $g.DrawImage($img, (New-Object System.Drawing.Rectangle 0, 0, $out.Width, $out.Height), $src, [System.Drawing.GraphicsUnit]::Pixel)
  $g.Dispose(); $img.Dispose()
  $crops += $out
}
$sheet = New-Object System.Drawing.Bitmap ($crops[0].Width * 2 + 16), $crops[0].Height
$g = [System.Drawing.Graphics]::FromImage($sheet)
$g.Clear([System.Drawing.Color]::White)
$g.DrawImage($crops[0], 0, 0, $crops[0].Width, $crops[0].Height)
$g.DrawImage($crops[1], $crops[0].Width + 16, 0, $crops[1].Width, $crops[1].Height)
$g.Dispose()
$sheet.Save("$d\z33-upd-idle-vs-hover.png", [System.Drawing.Imaging.ImageFormat]::Png)
$sheet.Dispose()
"ok"
