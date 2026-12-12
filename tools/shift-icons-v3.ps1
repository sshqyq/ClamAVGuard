$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
$d="C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI"
$src=[System.Drawing.Bitmap]::FromFile("$d\skin\full-before-shift.png")

# 图标紧凑外接框（设计坐标）；整体下移 10 设计像素
$icons=@(
 @{N='pc';  X1=145;Y1=452;X2=244;Y2=530},
 @{N='mem'; X1=520;Y1=458;X2=598;Y2=533},
 @{N='upd'; X1=881;Y1=454;X2=966;Y2=537},
 @{N='doc'; X1=145;Y1=550;X2=244;Y2=630},
 @{N='cus'; X1=521;Y1=551;X2=598;Y2=638},
 @{N='stop';X1=881;Y1=554;X2=966;Y2=635}
)
$SH=10
$PAD=16
$BLOCK_TOP=447
$BLOCK_BOT=661

$W=$src.Width; $H=$src.Height
$out=$src.Clone((New-Object System.Drawing.Rectangle 0,0,$W,$H),$src.PixelFormat)

foreach($ic in $icons){
  $x1=$ic.X1-$PAD; $y1=[math]::Max($BLOCK_TOP,$ic.Y1-$PAD); $x2=$ic.X2+$PAD; $y2=[math]::Min($BLOCK_BOT,$ic.Y2+$PAD)
  $w=$x2-$x1+1; $h=$y2-$y1+1
  $topY=[math]::Max($BLOCK_TOP,$y1-8)
  $botY=[math]::Min($BLOCK_BOT,$y2+8)

  # 逐列纵向参考色：矩形外上/下各取 4 行平均
  $bgT=[Array]::CreateInstance([double],$w,3)
  $bgB=[Array]::CreateInstance([double],$w,3)
  for($i=0;$i -lt $w;$i++){
    $X=$x1+$i
    $r1=0.0;$g1=0.0;$b1=0.0;$n1=0
    $r2=0.0;$g2=0.0;$b2=0.0;$n2=0
    for($k=1;$k -le 4;$k++){
      $ya=$topY-$k; if($ya -ge 0){ $p=$src.GetPixel($X,$ya); $r1+=$p.R;$g1+=$p.G;$b1+=$p.B;$n1++ }
      $yb=$botY+$k; if($yb -lt $H){ $q=$src.GetPixel($X,$yb); $r2+=$q.R;$g2+=$q.G;$b2+=$q.B;$n2++ }
    }
    if($n1 -gt 0){$bgT[$i,0]=$r1/$n1;$bgT[$i,1]=$g1/$n1;$bgT[$i,2]=$b1/$n1}else{$p=$src.GetPixel($X,$topY);$bgT[$i,0]=$p.R;$bgT[$i,1]=$p.G;$bgT[$i,2]=$p.B}
    if($n2 -gt 0){$bgB[$i,0]=$r2/$n2;$bgB[$i,1]=$g2/$n2;$bgB[$i,2]=$b2/$n2}else{$q=$src.GetPixel($X,$botY);$bgB[$i,0]=$q.R;$bgB[$i,1]=$q.G;$bgB[$i,2]=$q.B}
  }

  # 掩膜：与纵向插值模型差异 > 2.5 视为图标实体（含柔光/投影）
  $m=[Array]::CreateInstance([bool],$w,$h)
  for($j=0;$j -lt $h;$j++){
    $v=$j/($h-1)
    for($i=0;$i -lt $w;$i++){
      $p=$src.GetPixel($x1+$i,$y1+$j)
      $dd=[math]::Max([math]::Abs($p.R-($bgT[$i,0]*(1-$v)+$bgB[$i,0]*$v)),[math]::Max([math]::Abs($p.G-($bgT[$i,1]*(1-$v)+$bgB[$i,1]*$v)),[math]::Abs($p.B-($bgT[$i,2]*(1-$v)+$bgB[$i,2]*$v))))
      $m[$i,$j]=($dd -gt 2.5)
    }
  }
  # 膨胀 7：连柔光一起搬走
  $R=7
  $md=[Array]::CreateInstance([bool],$w,$h)
  for($j=0;$j -lt $h;$j++){
    for($i=0;$i -lt $w;$i++){
      $hit=$false
      for($dj=-$R;$dj -le $R -and -not $hit;$dj++){
        $jj=$j+$dj; if($jj -lt 0 -or $jj -ge $h){continue}
        for($di=-$R;$di -le $R;$di++){
          $ii=$i+$di; if($ii -lt 0 -or $ii -ge $w){continue}
          if($m[$ii,$jj]){$hit=$true;break}
        }
      }
      $md[$i,$j]=$hit
    }
  }
  # 羽化 3
  $soft=[Array]::CreateInstance([double],$w,$h)
  $RB=3
  for($j=0;$j -lt $h;$j++){
    for($i=0;$i -lt $w;$i++){
      $s=0.0;$n=0
      for($dj=-$RB;$dj -le $RB;$dj++){
        $jj=$j+$dj; if($jj -lt 0 -or $jj -ge $h){continue}
        for($di=-$RB;$di -le $RB;$di++){
          $ii=$i+$di; if($ii -lt 0 -or $ii -ge $w){continue}
          $n++
          if($md[$ii,$jj]){ $s+=1.0 }
        }
      }
      $soft[$i,$j]=$s/$n
    }
  }

  # 贴回专用掩膜：只取图标实体（不含膨胀出的纯背景/白 swoosh），羽化 2
  $softT=[Array]::CreateInstance([double],$w,$h)
  $RB2=2
  for($j=0;$j -lt $h;$j++){
    for($i=0;$i -lt $w;$i++){
      $s=0.0;$n=0
      for($dj=-$RB2;$dj -le $RB2;$dj++){
        $jj=$j+$dj; if($jj -lt 0 -or $jj -ge $h){continue}
        for($di=-$RB2;$di -le $RB2;$di++){
          $ii=$i+$di; if($ii -lt 0 -or $ii -ge $w){continue}
          $n++
          if($m[$ii,$jj]){ $s+=1.0 }
        }
      }
      $softT[$i,$j]=$s/$n
    }
  }

  # 抹除：色块上缘附近（距块顶 <14px）用同行左右真实背景横向插值，其余用纵向模型
  for($j=0;$j -lt $h;$j++){
    $Y=$y1+$j
    $v=$j/($h-1)
    # 越靠近色块上缘，横向插值权重越高（平滑过渡，避免接缝）
    $wH = (26 - ($Y - $BLOCK_TOP))/26.0
    if($wH -lt 0){ $wH=0.0 }; if($wH -gt 1){ $wH=1.0 }
    $useH = ($wH -gt 0.001)
    if($useH){
      $i=0
      while($i -lt $w){
        if($soft[$i,$j] -le 0.01){ $i++; continue }
        $st=$i; while($i -lt $w -and $soft[$i,$j] -gt 0.01){ $i++ }
        $en=$i-1
        $lp=$src.GetPixel($x1+[math]::Max(0,$st-2),$Y)
        $rp=$src.GetPixel($x1+[math]::Min($w-1,$en+2),$Y)
        for($k=$st;$k -le $en;$k++){
          $t=($k-$st+1)/[double]($en-$st+2)
          $a=$soft[$k,$j]
          $rr=$lp.R*(1-$t)+$rp.R*$t
          $gg=$lp.G*(1-$t)+$rp.G*$t
          $bb=$lp.B*(1-$t)+$rp.B*$t
          $vr=$bgT[$k,0]*(1-$v)+$bgB[$k,0]*$v
          $vg=$bgT[$k,1]*(1-$v)+$bgB[$k,1]*$v
          $vb=$bgT[$k,2]*(1-$v)+$bgB[$k,2]*$v
          $rr=$rr*$wH+$vr*(1-$wH)
          $gg=$gg*$wH+$vg*(1-$wH)
          $bb=$bb*$wH+$vb*(1-$wH)
          $op=$src.GetPixel($x1+$k,$Y)
          $out.SetPixel($x1+$k,$Y,[System.Drawing.Color]::FromArgb(255,[int][math]::Round($op.R*(1-$a)+$rr*$a),[int][math]::Round($op.G*(1-$a)+$gg*$a),[int][math]::Round($op.B*(1-$a)+$bb*$a)))
        }
      }
    } else {
      for($i=0;$i -lt $w;$i++){
        $a=$soft[$i,$j]
        if($a -le 0.01){ continue }
        $rr=$bgT[$i,0]*(1-$v)+$bgB[$i,0]*$v
        $gg=$bgT[$i,1]*(1-$v)+$bgB[$i,1]*$v
        $bb=$bgT[$i,2]*(1-$v)+$bgB[$i,2]*$v
        $op=$src.GetPixel($x1+$i,$Y)
        $out.SetPixel($x1+$i,$Y,[System.Drawing.Color]::FromArgb(255,[int][math]::Round($op.R*(1-$a)+$rr*$a),[int][math]::Round($op.G*(1-$a)+$gg*$a),[int][math]::Round($op.B*(1-$a)+$bb*$a)))
      }
    }
  }

  # 贴回：源行 Y-SH，且源行必须仍在色块内部（否则会取到块外白底）
  for($j=0;$j -lt $h;$j++){
    $Y=$y1+$j
    $SY=$Y-$SH
    if($SY -lt $BLOCK_TOP){ continue }
    for($i=0;$i -lt $w;$i++){
      $a=$soft[$i,$j]
      if($a -le 0.01){ continue }
      $sp=$src.GetPixel($x1+$i,$SY)
      $dp=$out.GetPixel($x1+$i,$Y)
      $out.SetPixel($x1+$i,$Y,[System.Drawing.Color]::FromArgb(255,[int][math]::Round($dp.R*(1-$a)+$sp.R*$a),[int][math]::Round($dp.G*(1-$a)+$sp.G*$a),[int][math]::Round($dp.B*(1-$a)+$sp.B*$a)))
    }
  }
  "shifted $($ic.N)  rect=($x1,$y1)-($x2,$y2)"
}

$tmp="$d\skin\full_new.png"
$out.Save($tmp,[System.Drawing.Imaging.ImageFormat]::Png)
$out.Dispose();$src.Dispose()
Copy-Item $tmp "$d\skin\full.png" -Force
"done"


