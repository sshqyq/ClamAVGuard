$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
$d="C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI"

$CX=1737; $CY=972          # 盘心（设计坐标）
$R=145                     # 画布半径：291x291，放大 1.12 后可完全盖住 306x306 的原位区
$Rcore=100                 # 全不透明半径（盘 79 + 绿晕/落影约 20）
$Rfade=116                 # 羽化终点

$x1=$CX-$R; $y1=$CY-$R
$W=2*$R+1; $H=$W

$imgFull=[System.Drawing.Image]::FromFile("$d\skin\full.png")
$imgLeaf=[System.Drawing.Image]::FromFile("$d\skin\leaf-red.png")
$imgOff =[System.Drawing.Image]::FromFile("$d\skin\badge-off.png")

$rectAll=New-Object System.Drawing.Rectangle 0,0,$W,$H

# 1) 开：直接取底图（底图自带绿对勾）
$bmpOn=New-Object System.Drawing.Bitmap $W,$H
$gfx=[System.Drawing.Graphics]::FromImage($bmpOn)
$gfx.InterpolationMode=[System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
$gfx.PixelOffsetMode=[System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
$gfx.DrawImage($imgFull,$rectAll,$x1,$y1,$W,$H,[System.Drawing.GraphicsUnit]::Pixel)
$gfx.Dispose()

# 2) 关：底图 + 红叶 + 红叉
$bmpOff=New-Object System.Drawing.Bitmap $W,$H
$gfx=[System.Drawing.Graphics]::FromImage($bmpOff)
$gfx.InterpolationMode=[System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
$gfx.PixelOffsetMode=[System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
$gfx.DrawImage($imgFull,$rectAll,$x1,$y1,$W,$H,[System.Drawing.GraphicsUnit]::Pixel)
$gfx.DrawImage($imgLeaf,(New-Object System.Drawing.Rectangle (1360-$x1),(846-$y1),210,204))
$gfx.DrawImage($imgOff,(New-Object System.Drawing.Rectangle (1584-$x1),(819-$y1),306,306))
$gfx.Dispose()
$imgFull.Dispose(); $imgLeaf.Dispose(); $imgOff.Dispose()

function Bake($srcBmp,$outFile){
  $AA=New-Object 'object[,]' $W,$H
  $AR=New-Object 'object[,]' $W,$H
  $AG=New-Object 'object[,]' $W,$H
  $AB=New-Object 'object[,]' $W,$H
  for($Y=0;$Y -lt $H;$Y++){
    $dy=($Y+$y1)-$CY
    for($X=0;$X -lt $W;$X++){
      $dx=($X+$x1)-$CX
      $dist=[math]::Sqrt($dx*$dx+$dy*$dy)
      if($dist -le $Rcore){ $a=1.0 }
      elseif($dist -ge $Rfade){ $a=0.0 }
      else{
        $t=($dist-$Rcore)/($Rfade-$Rcore)
        $a=1.0-(3*$t*$t-2*$t*$t*$t)
      }
      $p=$srcBmp.GetPixel($X,$Y)
      $AR[$X,$Y]=$p.R; $AG[$X,$Y]=$p.G; $AB[$X,$Y]=$p.B
      $AA[$X,$Y]=[int][math]::Round(255*$a)
    }
  }
  # 颜色外扩 6px，避免缩放时透明区渗黑
  $ok=New-Object 'bool[,]' $W,$H
  for($Y=0;$Y -lt $H;$Y++){ for($X=0;$X -lt $W;$X++){ $ok[$X,$Y]=($AA[$X,$Y] -gt 0) } }
  for($pass=0;$pass -lt 6;$pass++){
    $next=New-Object 'bool[,]' $W,$H
    for($Y=0;$Y -lt $H;$Y++){ for($X=0;$X -lt $W;$X++){ $next[$X,$Y]=$ok[$X,$Y] } }
    for($Y=0;$Y -lt $H;$Y++){
      for($X=0;$X -lt $W;$X++){
        if($ok[$X,$Y]){ continue }
        $sr=0;$sg=0;$sb=0;$n=0
        for($dyy=-1;$dyy -le 1;$dyy++){
          $yy=$Y+$dyy
          if($yy -lt 0 -or $yy -ge $H){ continue }
          for($dxx=-1;$dxx -le 1;$dxx++){
            $xx=$X+$dxx
            if($xx -lt 0 -or $xx -ge $W){ continue }
            if($ok[$xx,$yy]){ $sr+=$AR[$xx,$yy]; $sg+=$AG[$xx,$yy]; $sb+=$AB[$xx,$yy]; $n++ }
          }
        }
        if($n -gt 0){
          $AR[$X,$Y]=[int]($sr/$n); $AG[$X,$Y]=[int]($sg/$n); $AB[$X,$Y]=[int]($sb/$n)
          $next[$X,$Y]=$true
        }
      }
    }
    $ok=$next
  }
  for($Y=0;$Y -lt $H;$Y++){
    for($X=0;$X -lt $W;$X++){
      $av=[int]$AA[$X,$Y]; $rv=[int]$AR[$X,$Y]; $gv=[int]$AG[$X,$Y]; $bv=[int]$AB[$X,$Y]
      $c=[System.Drawing.Color]::FromArgb($av,$rv,$gv,$bv)
      $srcBmp.SetPixel($X,$Y,$c)
    }
  }
  $srcBmp.Save($outFile,[System.Drawing.Imaging.ImageFormat]::Png)
  "$([System.IO.Path]::GetFileName($outFile)) ${W}x${H}"
}

Bake $bmpOn  "$d\skin\lift-badge-on.png"
Bake $bmpOff "$d\skin\lift-badge-off.png"

# 预览：把开启态放大图按 1.12 贴回底图，检查边缘是否无缝
$imgFull2=[System.Drawing.Image]::FromFile("$d\skin\full.png")
$w2=[int]($W*1.12); $h2=[int]($H*1.12)
$prev=New-Object System.Drawing.Bitmap 1942,1214
$gfx=[System.Drawing.Graphics]::FromImage($prev)
$gfx.DrawImage($imgFull2,0,0,1942,1214)
$gfx.InterpolationMode=[System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
$gfx.DrawImage($bmpOn,(New-Object System.Drawing.Rectangle ($CX-[int]($w2/2)),($CY-[int]($h2/2)),$w2,$h2))
$gfx.Dispose()
$prev.Save("$d\z191-lift-on-preview.png",[System.Drawing.Imaging.ImageFormat]::Png)
$prev.Dispose(); $imgFull2.Dispose(); $bmpOn.Dispose(); $bmpOff.Dispose()
"preview ok"
