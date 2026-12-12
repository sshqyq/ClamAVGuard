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
function TopRow($file, $b) {
  $img = [System.Drawing.Bitmap]::FromFile($file)
  $x1 = PX($b[0]); $x2 = PX($b[2]); $y1 = PY($b[1]) - 3; $y2 = PY($b[3])
  $res = -1
  for ($y = $y1; $y -lt $y2; $y++) {
    $c = 0
    for ($x = $x1; $x -lt $x2; $x++) {
      $p = $img.GetPixel($x, $y)
      if ((($p.B - $p.R) -gt 60) -and ($p.R -lt 140)) { $c++ }
    }
    if ($c -ge 3) { $res = $y; break }
  }
  $img.Dispose()
  return $res
}
$idle = "$d\z30-idle.png"
foreach ($n in @('pc','doc','mem','cus','upd','stop')) {
  $ti = TopRow $idle $boxes[$n]
  $th = TopRow "$d\z32-fresh-$n.png" $boxes[$n]
  Write-Output ("{0,-5} idle_top={1}  hover_top={2}  {3}" -f $n, $ti, $th, $(if ($th -le $ti) { 'OK' } else { 'LOWER' }))
}
