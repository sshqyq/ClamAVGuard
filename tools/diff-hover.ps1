$d = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI"
Add-Type -AssemblyName System.Drawing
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
function PxDiff($f1, $f2, $b) {
  $a = [System.Drawing.Bitmap]::FromFile($f1)
  $c = [System.Drawing.Bitmap]::FromFile($f2)
  $x1 = PX($b[0]); $y1 = PY($b[1]); $x2 = PX($b[2]); $y2 = PY($b[3])
  $n = 0; $maxd = 0
  for ($y = $y1; $y -lt $y2; $y++) {
    for ($x = $x1; $x -lt $x2; $x++) {
      $p = $a.GetPixel($x, $y); $q = $c.GetPixel($x, $y)
      $dd = [math]::Max([math]::Abs($p.R - $q.R), [math]::Max([math]::Abs($p.G - $q.G), [math]::Abs($p.B - $q.B)))
      if ($dd -gt 6) { $n++ }
      if ($dd -gt $maxd) { $maxd = $dd }
    }
  }
  $a.Dispose(); $c.Dispose()
  return "diffpx=$n maxdelta=$maxd"
}
Write-Output ("upd  fresh vs stop2upd : " + (PxDiff "$d\z32-fresh-upd.png" "$d\z30-stop2upd.png" $boxes.upd))
Write-Output ("upd  fresh vs stop2upd-b: " + (PxDiff "$d\z32-fresh-upd.png" "$d\z30-stop2upd-b.png" $boxes.upd))
Write-Output ("cus  fresh vs cus(after upd): " + (PxDiff "$d\z32-fresh-cus.png" "$d\z30-cus.png" $boxes.cus))
Write-Output ("stop fresh vs stop2upd stop region: " + (PxDiff "$d\z32-fresh-stop.png" "$d\z30-stop.png" $boxes.stop))
