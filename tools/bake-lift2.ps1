$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
$d="C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI"
$src=[System.Drawing.Bitmap]::FromFile("$d\skin\full.png")

# 各图标工作矩形（设计坐标，含余量；已按整体下移 10 后的位置）
$defs=@(
 @{N='pc';  X1=140;Y1=454;X2=250;Y2=547},
 @{N='mem'; X1=514;Y1=460;X2=604;Y2=550},
 @{N='upd'; X1=875;Y1=456;X2=974;Y2=553},
 @{N='doc'; X1=139;Y1=552;X2=250;Y2=646},
 @{N='cus'; X1=515;Y1=553;X2=604;Y2=655},
 @{N='stop';X1=875;Y1=556;X2=974;Y2=651}
)
$M=12

foreach($df in $defs){
  $cx1=[math]::Max(0,$df.X1-$M); $cy1=[math]::Max(0,$df.Y1-$M)
  $cx2=[math]::Min($src.Width-1,$df.X2+$M); $cy2=[math]::Min($src.Height-1,$df.Y2+$M)
  $CW=$cx2-$cx1+1; $CH=$cy2-$cy1+1

  # 背景模型：画布外圈四边颜色双线性插值
  $topR=@();$topG=@();$topB=@();$botR=@();$botG=@();$botB=@()
  for($X=0;$X -lt $CW;$X++){
    $p=$src.GetPixel($cx1+$X,$cy1+1); $topR+=$p.R;$topG+=$p.G;$topB+=$p.B
    $q=$src.GetPixel($cx1+$X,$cy2-1); $botR+=$q.R;$botG+=$q.G;$botB+=$q.B
  }
  $leR=@();$leG=@();$leB=@();$riR=@();$riG=@();$riB=@()
  for($Y=0;$Y -lt $CH;$Y++){
    $p=$src.GetPixel($cx1+1,$cy1+$Y); $leR+=$p.R;$leG+=$p.G;$leB+=$p.B
    $q=$src.GetPixel($cx2-1,$cy1+$Y); $riR+=$q.R;$riG+=$q.G;$riB+=$q.B
  }
  $br=[Array]::CreateInstance([double],$CW,$CH)
  $bg=[Array]::CreateInstance([double],$CW,$CH)
  $bb2=[Array]::CreateInstance([double],$CW,$CH)
  for($Y=0;$Y -lt $CH;$Y++){
    $v=$Y/($CH-1)
    for($X=0;$X -lt $CW;$X++){
      $u=$X/($CW-1)
      $br[$X,$Y]=0.5*((1-$v)*$topR[$X]+$v*$botR[$X])+0.5*((1-$u)*$leR[$Y]+$u*$riR[$Y])
      $bg[$X,$Y]=0.5*((1-$v)*$topG[$X]+$v*$botG[$X])+0.5*((1-$u)*$leG[$Y]+$u*$riG[$Y])
      $bb2[$X,$Y]=0.5*((1-$v)*$topB[$X]+$v*$botB[$X])+0.5*((1-$u)*$leB[$Y]+$u*$riB[$Y])
    }
  }

  # 图标实体掩膜：与模型差异大，且排除"比背景更亮的白色 swoosh 斜带"
  # （swoosh 是底图背景的一部分，不能搬走，否则会被放大并错位）
  $raw=[Array]::CreateInstance([bool],$CW,$CH)
  for($Y=0;$Y -lt $CH;$Y++){
    for($X=0;$X -lt $CW;$X++){
      $p=$src.GetPixel($cx1+$X,$cy1+$Y)
      $dd=[math]::Max([math]::Abs($p.R-$br[$X,$Y]),[math]::Max([math]::Abs($p.G-$bg[$X,$Y]),[math]::Abs($p.B-$bb2[$X,$Y])))
      $lum=0.299*$p.R+0.587*$p.G+0.114*$p.B
      $isSwoosh = ($lum -gt 236) -and (($p.R - $br[$X,$Y]) -gt 4)
      $raw[$X,$Y] = (($dd -gt 10) -and (-not $isSwoosh))
    }
  }

  # 填内孔：从画布边界泛洪"外部"背景，未被泛洪到的非实体区即为图标内部（白色高光等）
  $outside=[Array]::CreateInstance([bool],$CW,$CH)
  for($Y=0;$Y -lt $CH;$Y++){ for($X=0;$X -lt $CW;$X++){
    if(($X -eq 0) -or ($Y -eq 0) -or ($X -eq $CW-1) -or ($Y -eq $CH-1)){ if(-not $raw[$X,$Y]){ $outside[$X,$Y]=$true } } } }
  for($iter=0;$iter -lt 400;$iter++){
    $changed=$false
    for($Y=0;$Y -lt $CH;$Y++){
      for($X=0;$X -lt $CW;$X++){
        if($outside[$X,$Y] -or $raw[$X,$Y]){ continue }
        if(($X -gt 0 -and $outside[($X-1),$Y]) -or ($X -lt $CW-1 -and $outside[($X+1),$Y]) -or
           ($Y -gt 0 -and $outside[$X,($Y-1)]) -or ($Y -lt $CH-1 -and $outside[$X,($Y+1)])){
          $outside[$X,$Y]=$true; $changed=$true
        }
      }
    }
    if(-not $changed){ break }
  }
  $filled=[Array]::CreateInstance([bool],$CW,$CH)
  for($Y=0;$Y -lt $CH;$Y++){ for($X=0;$X -lt $CW;$X++){ $filled[$X,$Y] = ($raw[$X,$Y] -or (-not $outside[$X,$Y])) } }

  # 只保留与图标本体相连的连通块：画布边缘可能捎带相邻行的文字/背景高光，
  # 它们与图标并不相连，必须剔掉，否则会被放大成错位的碎块
  $sx=-1;$sy=-1;$best=-1.0
  $ix1=$df.X1-$cx1; $iy1=$df.Y1-$cy1; $ix2=$df.X2-$cx1; $iy2=$df.Y2-$cy1
  for($Y=[math]::Max(0,$iy1);$Y -le [math]::Min($CH-1,$iy2);$Y++){
    for($X=[math]::Max(0,$ix1);$X -le [math]::Min($CW-1,$ix2);$X++){
      if(-not $raw[$X,$Y]){ continue }
      $p=$src.GetPixel($cx1+$X,$cy1+$Y)
      $dd=[math]::Max([math]::Abs($p.R-$br[$X,$Y]),[math]::Max([math]::Abs($p.G-$bg[$X,$Y]),[math]::Abs($p.B-$bb2[$X,$Y])))
      if($dd -gt $best){ $best=$dd; $sx=$X; $sy=$Y }
    }
  }
  if($sx -ge 0){
    $keep=[Array]::CreateInstance([bool],$CW,$CH)
    $keep[$sx,$sy]=$true
    for($iter=0;$iter -lt 600;$iter++){
      $changed=$false
      for($Y=0;$Y -lt $CH;$Y++){
        for($X=0;$X -lt $CW;$X++){
          if($keep[$X,$Y]){ continue }
          if(-not $raw[$X,$Y]){ continue }
          $nb=$false
          for($dy=-1;$dy -le 1 -and -not $nb;$dy++){
            $yy=$Y+$dy; if($yy -lt 0 -or $yy -ge $CH){continue}
            for($dx=-1;$dx -le 1;$dx++){
              $xx=$X+$dx; if($xx -lt 0 -or $xx -ge $CW){continue}
              if($keep[$xx,$yy]){ $nb=$true; break }
            }
          }
          if($nb){ $keep[$X,$Y]=$true; $changed=$true }
        }
      }
      if(-not $changed){ break }
    }
    # 用连通块重算：块内保留，块外的实体区（远处文字等）一律丢弃
    for($Y=0;$Y -lt $CH;$Y++){ for($X=0;$X -lt $CW;$X++){ $filled[$X,$Y] = ($keep[$X,$Y] -or $filled[$X,$Y]) } }
    # 再把"块外且孤立"的部分去掉：只保留与 keep 相连或被 keep 包围的区域
    for($Y=0;$Y -lt $CH;$Y++){ for($X=0;$X -lt $CW;$X++){ if(-not $keep[$X,$Y]){ $filled[$X,$Y]=$false } } }
    # 填回 keep 内部孔洞（图标里的白色高光/白方块）
    $hole=[Array]::CreateInstance([bool],$CW,$CH)
    for($Y=0;$Y -lt $CH;$Y++){ for($X=0;$X -lt $CW;$X++){ if(-not $keep[$X,$Y]){ $hole[$X,$Y]=$true } } }
    $outFlag=[Array]::CreateInstance([bool],$CW,$CH)
    for($Y=0;$Y -lt $CH;$Y++){ for($X=0;$X -lt $CW;$X++){
      if(($X -eq 0) -or ($Y -eq 0) -or ($X -eq $CW-1) -or ($Y -eq $CH-1)){ if($hole[$X,$Y]){ $outFlag[$X,$Y]=$true } } } }
    for($iter=0;$iter -lt 400;$iter++){
      $changed=$false
      for($Y=0;$Y -lt $CH;$Y++){
        for($X=0;$X -lt $CW;$X++){
          if($outFlag[$X,$Y] -or -not $hole[$X,$Y]){ continue }
          if(($X -gt 0 -and $outFlag[($X-1),$Y]) -or ($X -lt $CW-1 -and $outFlag[($X+1),$Y]) -or
             ($Y -gt 0 -and $outFlag[$X,($Y-1)]) -or ($Y -lt $CH-1 -and $outFlag[$X,($Y+1)])){
            $outFlag[$X,$Y]=$true; $changed=$true
          }
        }
      }
      if(-not $changed){ break }
    }
    for($Y=0;$Y -lt $CH;$Y++){ for($X=0;$X -lt $CW;$X++){ if($hole[$X,$Y] -and -not $outFlag[$X,$Y]){ $filled[$X,$Y]=$true } } }
  }

  # 外扩 2px 把柔光边一起带走，再羽化 2px
  $R2=6
  $grow=[Array]::CreateInstance([bool],$CW,$CH)
  for($Y=0;$Y -lt $CH;$Y++){
    for($X=0;$X -lt $CW;$X++){
      $hit=$false
      for($dy=-$R2;$dy -le $R2 -and -not $hit;$dy++){
        $yy=$Y+$dy; if($yy -lt 0 -or $yy -ge $CH){continue}
        for($dx=-$R2;$dx -le $R2;$dx++){
          $xx=$X+$dx; if($xx -lt 0 -or $xx -ge $CW){continue}
          if($filled[$xx,$yy]){$hit=$true;break}
        }
      }
      $grow[$X,$Y]=$hit
    }
  }
  $cov=[Array]::CreateInstance([double],$CW,$CH)
  $R3=2
  for($Y=0;$Y -lt $CH;$Y++){
    for($X=0;$X -lt $CW;$X++){
      $s=0.0;$n=0
      for($dy=-$R3;$dy -le $R3;$dy++){
        $yy=$Y+$dy; if($yy -lt 0 -or $yy -ge $CH){continue}
        for($dx=-$R3;$dx -le $R3;$dx++){
          $xx=$X+$dx; if($xx -lt 0 -or $xx -ge $CW){continue}
          $n++
          if($grow[$xx,$yy]){$s+=1.0}
        }
      }
      $cov[$X,$Y]=$s/$n
    }
  }

  # RGB 取真实底图；对透明区做颜色外扩，避免 GDI+ 缩放时透明像素颜色渗边（alpha bleed）
  $rr=[Array]::CreateInstance([int],$CW,$CH)
  $gg=[Array]::CreateInstance([int],$CW,$CH)
  $bb3=[Array]::CreateInstance([int],$CW,$CH)
  $aa=[Array]::CreateInstance([int],$CW,$CH)
  $ok=[Array]::CreateInstance([bool],$CW,$CH)
  for($Y=0;$Y -lt $CH;$Y++){
    for($X=0;$X -lt $CW;$X++){
      $p=$src.GetPixel($cx1+$X,$cy1+$Y)
      $rr[$X,$Y]=$p.R; $gg[$X,$Y]=$p.G; $bb3[$X,$Y]=$p.B
      $aa[$X,$Y]=[int][math]::Round(255*$cov[$X,$Y])
      $ok[$X,$Y]=($aa[$X,$Y] -gt 0)
    }
  }
  for($pass=0;$pass -lt 6;$pass++){
    $next=$ok.Clone()
    for($Y=0;$Y -lt $CH;$Y++){
      for($X=0;$X -lt $CW;$X++){
        if($ok[$X,$Y]){ continue }
        $sr=0;$sg=0;$sb=0;$n=0
        for($dy=-1;$dy -le 1;$dy++){
          $yy=$Y+$dy; if($yy -lt 0 -or $yy -ge $CH){continue}
          for($dx=-1;$dx -le 1;$dx++){
            $xx=$X+$dx; if($xx -lt 0 -or $xx -ge $CW){continue}
            if($ok[$xx,$yy]){ $sr+=$rr[$xx,$yy];$sg+=$gg[$xx,$yy];$sb+=$bb3[$xx,$yy];$n++ }
          }
        }
        if($n -gt 0){ $rr[$X,$Y]=[int]($sr/$n);$gg[$X,$Y]=[int]($sg/$n);$bb3[$X,$Y]=[int]($sb/$n);$next[$X,$Y]=$true }
      }
    }
    $ok=$next
  }

  $out=New-Object System.Drawing.Bitmap $CW,$CH
  $cnt=0
  for($Y=0;$Y -lt $CH;$Y++){
    for($X=0;$X -lt $CW;$X++){
      $out.SetPixel($X,$Y,[System.Drawing.Color]::FromArgb($aa[$X,$Y],$rr[$X,$Y],$gg[$X,$Y],$bb3[$X,$Y]))
      if($aa[$X,$Y] -gt 8){ $cnt++ }
    }
  }
  $file="$d\skin\lift-$($df.N).png"
  $out.Save($file,[System.Drawing.Imaging.ImageFormat]::Png)
  $out.Dispose()
  "baked lift-$($df.N).png  ${CW}x$CH  alpha像素=$cnt"
}
$src.Dispose()



