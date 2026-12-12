$d = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI"
$stage = Join-Path $d "_pack_stage"

if ([string]::IsNullOrWhiteSpace($d) -or [string]::IsNullOrWhiteSpace($stage)) { throw "路径变量为空" }
if (-not (Test-Path -LiteralPath $stage -PathType Container)) { throw "stage 目录不存在: $stage" }
$stageFull = (Resolve-Path -LiteralPath $stage).Path
if ($stageFull.TrimEnd('\') -eq $d.TrimEnd('\')) { throw "stage 不能等于工程根" }
foreach ($sub in @('src','res','skin','tools')) {
  $p = Join-Path $stageFull $sub
  if (-not (Test-Path -LiteralPath $p -PathType Container)) { throw "子目录不存在: $p" }
}

# 源码与说明
Copy-Item "$d\src\*.cpp","$d\src\*.h" "$stageFull\src\" -Force
Copy-Item "$d\res\app.rc","$d\res\app.manifest","$d\res\app.ico" "$stageFull\res\" -Force
Copy-Item "$d\README.md","$d\CHANGELOG.md","$d\LICENSE","$d\build.ps1","$d\build-x64.ps1" $stageFull -Force
Copy-Item "$d\.gitattributes","$d\.gitignore" $stageFull -Force -ErrorAction SilentlyContinue

# 正式皮肤贴图：只放 26 个正式 png
$keep = @(
  'full.png','titlebar.png','panel.png','band.png','row-normal.png','row-down.png',
  'big-normal.png','big-down.png','small-normal.png','small-down.png','tab-active.png',
  'tab-normal.png','art.png','toparea.png','badge-on.png','badge-off.png','spinner.png',
  'leaf-red.png','arrow-up.png','btn-glow.png','lift-pc.png','lift-doc.png','lift-mem.png',
  'lift-cus.png','lift-upd.png','lift-stop.png','tab-sheen.png','lift-mag.png','lift-badge-on.png','lift-badge-off.png'
)
$skinStage = Join-Path $stageFull 'skin'
if ((Resolve-Path -LiteralPath $skinStage).Path -ne (Join-Path $stageFull 'skin')) { throw "skin 路径异常" }
Get-ChildItem -LiteralPath $skinStage -File -ErrorAction SilentlyContinue | Remove-Item -Force
foreach ($k in $keep) {
  $src = Join-Path $d "skin\$k"
  if (Test-Path -LiteralPath $src) { Copy-Item -LiteralPath $src $skinStage } else { Write-Output "MISSING skin\$k" }
}

# tools 只带抓图/核对脚本
$toolsKeep = @('shot-hover.ps1','shot-seq.ps1','shot-fresh.ps1','crop-cmp.ps1','diff-hover.ps1','zoom-upd.ps1','check-top2.ps1','grab-clean.ps1','stress-gdi.ps1','shift-icons-v3.ps1','bake-lift2.ps1','bake-badge-lift.ps1','grab-now.ps1','grab-idle.ps1','grab-x64.ps1','pack-repo.ps1','README.md')
$toolsStage = Join-Path $stageFull 'tools'
if ((Resolve-Path -LiteralPath $toolsStage).Path -ne (Join-Path $stageFull 'tools')) { throw "tools 路径异常" }
Get-ChildItem -LiteralPath $toolsStage -File -ErrorAction SilentlyContinue | Remove-Item -Force
foreach ($k in $toolsKeep) {
  $src = Join-Path $d "tools\$k"
  if (Test-Path -LiteralPath $src) { Copy-Item -LiteralPath $src $toolsStage }
}

# 两个 6.0 产物一起收进 bin\
$binStage = Join-Path $stageFull 'bin'
if (-not (Test-Path -LiteralPath $binStage -PathType Container)) { New-Item -ItemType Directory -Path $binStage | Out-Null }
foreach ($e in @('ClamAVGuard.exe','ClamAVGuard-x64.exe')) {
  $src = Join-Path $d "bin\$e"
  if (Test-Path -LiteralPath $src) { Copy-Item -LiteralPath $src $binStage } else { Write-Output "MISSING bin\$e" }
}

$zip = Join-Path $d "ClamAVGuard-6.0.0-repo.zip"
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
Compress-Archive -Path "$stageFull\*" -DestinationPath $zip -CompressionLevel Optimal
"zip  $([math]::Round((Get-Item -LiteralPath $zip).Length/1KB,1)) KB"
"files: " + ((Get-ChildItem -LiteralPath $stageFull -Recurse -File | Measure-Object).Count)
Get-ChildItem -LiteralPath $stageFull -Recurse -File | Group-Object { $_.Directory.Name } | ForEach-Object { "  {0,-8} {1}" -f $_.Name, $_.Count }
