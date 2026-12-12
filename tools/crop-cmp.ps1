$d = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI"
Add-Type -AssemblyName System.Drawing
# 底图设计坐标 -> 截图像素：窗口左上(285,88)，缩放 1350/1942
function PX($v) { [int]([math]::Round($v * 1350.0 / 1942.0)) }
function PY($v) { [int]([math]::Round($v * 844.0 / 1214.0)) }

$boxes = @{
  pc   = @(141,443,262,537)
  doc  = @(140,541,248,633)
  mem  = @(513,445,606,546)
  cus  = @(518,543,602,652)
  upd  = @(873,435,1009,539)
  stop = @(869,546,1012,657)
}

function Crop($file, $b, $z) {
  $img = [System.Drawing.Bitmap]::FromFile($file)
  $x1 = PX($b[0]) - 6; $y1 = PY($b[1]) - 6
  $x2 = PX($b[2]) + 6; $y2 = PY($b[3]) + 6
  $src = New-Object System.Drawing.Rectangle $x1, $y1, ($x2 - $x1), ($y2 - $y1)
  $out = New-Object System.Drawing.Bitmap ($src.Width * $z), ($src.Height * $z)
  $g = [System.Drawing.Graphics]::FromImage($out)
  $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::NearestNeighbor
  $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::Half
  $g.DrawImage($img, (New-Object System.Drawing.Rectangle 0, 0, $out.Width, $out.Height), $src, [System.Drawing.GraphicsUnit]::Pixel)
  $g.Dispose(); $img.Dispose()
  return $out
}

function Pair($label, $f1, $f2, $b, $z, $outName) {
  $a = Crop $f1 $b $z
  $c = Crop $f2 $b $z
  $sheet = New-Object System.Drawing.Bitmap ($a.Width * 2 + 12), $a.Height
  $g = [System.Drawing.Graphics]::FromImage($sheet)
  $g.Clear([System.Drawing.Color]::White)
  $g.DrawImage($a, 0, 0, $a.Width, $a.Height)
  $g.DrawImage($c, $a.Width + 12, 0, $c.Width, $c.Height)
  $g.Dispose()
  $sheet.Save("$d\$outName", [System.Drawing.Imaging.ImageFormat]::Png)
  $a.Dispose(); $c.Dispose(); $sheet.Dispose()
  Write-Output "$label -> $outName"
}

Pair "upd fresh / stop2upd" "$d\z30-upd-fresh.png" "$d\z30-stop2upd.png" $boxes.upd 4 "z31-upd-cmp.png"
Pair "stop2upd / stop2upd-b" "$d\z30-stop2upd.png" "$d\z30-stop2upd-b.png" $boxes.upd 4 "z31-upd-cmp2.png"
Pair "cus / cus2stop" "$d\z30-cus.png" "$d\z30-cus2stop.png" $boxes.cus 4 "z31-cus-cmp.png"
Pair "idle / upd-fresh" "$d\z30-idle.png" "$d\z30-upd-fresh.png" $boxes.upd 4 "z31-idle-upd.png"
