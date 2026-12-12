Add-Type -AssemblyName System.Drawing
$d="C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI"
$file=[System.Drawing.Bitmap]::FromFile("$d\skin\full-before-shift.png")
$img=$file.Clone()
$file.Dispose()
$shift=10
$rects=@(
  @{n="PC";   x1=140; x2=250; y1=444; y2=537},
  @{n="MEM";  x1=514; x2=604; y1=450; y2=540},
  @{n="UPD";  x1=875; x2=974; y1=446; y2=543},
  @{n="DOC";  x1=139; x2=250; y1=542; y2=636},
  @{n="CUS";  x1=515; x2=604; y1=543; y2=645},
  @{n="STOP"; x1=875; x2=974; y1=546; y2=641}
)
foreach($r in $rects){
  $w=[int]($r.x2-$r.x1+1); $hh=[int]($r.y2-$r.y1+1)
  $px=New-Object 'object[,]' $w,$hh
  for($y=0;$y -lt $hh;$y++){ for($x=0;$x -lt $w;$x++){ $px[$x,$y]=$img.GetPixel([int]($r.x1+$x),[int]($r.y1+$y)) } }
  $bgR=New-Object 'double[,]' $w,$hh; $bgG=New-Object 'double[,]' $w,$hh; $bgB=New-Object 'double[,]' $w,$hh
  $dd=New-Object 'double[,]' $w,$hh
  for($x=0;$x -lt $w;$x++){
    $t1=$img.GetPixel([int]($r.x1+$x),[int]($r.y1+2)); $t2=$img.GetPixel([int]($r.x1+$x),[int]($r.y1+3))
    $b1=$img.GetPixel([int]($r.x1+$x),[int]($r.y2-2)); $b2=$img.GetPixel([int]($r.x1+$x),[int]($r.y2-3))
    $rT=($t1.R+$t2.R)/2.0; $gT=($t1.G+$t2.G)/2.0; $bT=($t1.B+$t2.B)/2.0
    $rB=($b1.R+$b2.R)/2.0; $gB=($b1.G+$b2.G)/2.0; $bB=($b1.B+$b2.B)/2.0
    for($y=0;$y -lt $hh;$y++){
      $t=([double]$y+1.0)/([double]$hh+1.0)
      $bgR[$x,$y]=$rT+($rB-$rT)*$t; $bgG[$x,$y]=$gT+($gB-$gT)*$t; $bgB[$x,$y]=$bT+($bB-$bT)*$t
      $p=$px[$x,$y]
      $dd[$x,$y]=[math]::Max([math]::Abs($p.R-$bgR[$x,$y]),[math]::Max([math]::Abs($p.G-$bgG[$x,$y]),[math]::Abs($p.B-$bgB[$x,$y])))
    }
  }
  # 图标核心（dd>14）膨胀 3px，用于区分"图标本体"和"背景高光带"
  $core=New-Object 'bool[,]' $w,$hh
  for($y=0;$y -lt $hh;$y++){ for($x=0;$x -lt $w;$x++){ if($dd[$x,$y] -gt 14){ $core[$x,$y]=$true } } }
  $near=New-Object 'bool[,]' $w,$hh
  for($y=0;$y -lt $hh;$y++){ for($x=0;$x -lt $w;$x++){
    if(-not $core[$x,$y]){ continue }
    for($dy=-3;$dy -le 3;$dy++){ for($dx=-3;$dx -le 3;$dx++){
      $nx=$x+$dx; $ny=$y+$dy
      if($nx -ge 0 -and $nx -lt $w -and $ny -ge 0 -and $ny -lt $hh){ $near[$nx,$ny]=$true }
    }}
  }}
  # 分类
  $isSwoosh=New-Object 'bool[,]' $w,$hh
  $alpha=New-Object 'double[,]' $w,$hh
  for($y=0;$y -lt $hh;$y++){ for($x=0;$x -lt $w;$x++){
    $p=$px[$x,$y]; $lum=($p.R+$p.G+$p.B)/3.0
    if($false){ $isSwoosh[$x,$y]=$true; continue }
    $a=($dd[$x,$y]-6.0)/10.0; if($a -lt 0){$a=0}; if($a -gt 1){$a=1}
    $alpha[$x,$y]=$a
  }}
  # 1) 除高光带外，整块填成背景
  for($y=0;$y -lt $hh;$y++){ for($x=0;$x -lt $w;$x++){
    if($isSwoosh[$x,$y]){ continue }
    $img.SetPixel([int]($r.x1+$x),[int]($r.y1+$y),[System.Drawing.Color]::FromArgb(
      [int]$bgR[$x,$y],[int]$bgG[$x,$y],[int]$bgB[$x,$y]))
  }}
  # 2) 图标（含柔边）贴到 +shift
  for($y=0;$y -lt $hh;$y++){ for($x=0;$x -lt $w;$x++){
    if($isSwoosh[$x,$y]){ continue }
    $a=$alpha[$x,$y]; if($a -le 0){ continue }
    $p=$px[$x,$y]
    $ty=[int]($r.y1+$shift+$y)
    $dst=$img.GetPixel([int]($r.x1+$x),$ty)
    $img.SetPixel([int]($r.x1+$x),$ty,[System.Drawing.Color]::FromArgb(
      [int]($dst.R+($p.R-$dst.R)*$a),[int]($dst.G+($p.G-$dst.G)*$a),[int]($dst.B+($p.B-$dst.B)*$a)))
  }}
  "moved $($r.n)"
}
$tmp="$d\skin\full-shifted.png"
if(Test-Path $tmp){ Remove-Item $tmp -Force }
$img.Save($tmp,[System.Drawing.Imaging.ImageFormat]::Png)
$img.Dispose()
Copy-Item $tmp "$d\skin\full.png" -Force
Remove-Item $tmp -Force
"saved"


