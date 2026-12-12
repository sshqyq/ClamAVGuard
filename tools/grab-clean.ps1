# 验证"资源全内嵌"：把 exe 单独放到一个没有 skin 目录的空文件夹里运行并抓图
param([string]$Exe = "", [string]$Out = "")
$ErrorActionPreference = "Stop"
if (-not $Exe) { $Exe = Join-Path (Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Definition)) "bin\ClamAVGuard.exe" }
if (-not $Out) { $Out = Join-Path (Split-Path -Parent $Exe) "..\z183-clean-noskin.png" }
$dir = Join-Path $env:TEMP "clam53-clean"
if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
New-Item -ItemType Directory -Path $dir | Out-Null
$exe2 = Join-Path $dir "ClamAVGuard.exe"
Copy-Item $Exe $exe2 -Force

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W {
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr lp);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint cmd);
  public delegate bool EnumProc(IntPtr h, IntPtr lp);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@

$p = Start-Process -FilePath $exe2 -PassThru
Start-Sleep -Seconds 8
if ($p.HasExited) { Write-Output "PROCESS EXITED code=$($p.ExitCode)"; exit 1 }
"pid=$($p.Id)"

$script:found = [IntPtr]::Zero
$cb = [W+EnumProc]{
  param($h, $lp)
  $pid2 = 0
  [void][W]::GetWindowThreadProcessId($h, [ref]$pid2)
  if ($pid2 -eq $p.Id -and [W]::IsWindowVisible($h)) {
    $r = New-Object W+RECT
    [void][W]::GetWindowRect($h, [ref]$r)
    if (($r.Right - $r.Left) -gt 400) { $script:found = $h; return $false }
  }
  return $true
}
[void][W]::EnumWindows($cb, [IntPtr]::Zero)
if ($script:found -eq [IntPtr]::Zero) { Write-Output "NO WINDOW"; $p | Stop-Process -Force; exit 1 }

$r = New-Object W+RECT
[void][W]::GetWindowRect($script:found, [ref]$r)
$w = $r.Right - $r.Left; $hgt = $r.Bottom - $r.Top
"window=${w}x${hgt}"
$bmp = New-Object System.Drawing.Bitmap $w, $hgt
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc()
[void][W]::PrintWindow($script:found, $hdc, 0)
$g.ReleaseHdc($hdc)
$g.Dispose()
$tmp = Join-Path $env:TEMP "clean-shot.png"
$bmp.Save($tmp, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
Copy-Item $tmp $Out -Force
"saved=$Out"
$p | Stop-Process -Force
Start-Sleep -Seconds 1
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
