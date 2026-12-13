param(
  [string]$Exe,
  [string]$OutDir,
  [string]$Tag = "rtfinal",
  [int]$PrepSeconds = 6,
  [string]$WatchDir = '',
  [string]$SampleName = '',
  [switch]$DropSample
)

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class W32Shot {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr l);
  public delegate bool EnumWindowsProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[W32Shot]::SetProcessDPIAware() | Out-Null

function Find-Window([string]$prefix) {
  $script:found = [IntPtr]::Zero
  $cb = [W32Shot+EnumWindowsProc]{
    param($h, $l)
    $sb = New-Object System.Text.StringBuilder 256
    [W32Shot]::GetClassName($h, $sb, 256) | Out-Null
    if ($sb.ToString().StartsWith($prefix)) { $script:found = $h; return $false }
    return $true
  }
  [W32Shot]::EnumWindows($cb, [IntPtr]::Zero) | Out-Null
  return $script:found
}

$p = Start-Process -FilePath $Exe -PassThru
if (-not (Test-Path $OutDir)) { New-Item -ItemType Directory -Path $OutDir | Out-Null }

$h = [IntPtr]::Zero
for ($i = 0; $i -lt 40; $i++) {
  Start-Sleep -Milliseconds 300
  $h = Find-Window "ClamAVGuardMain_"
  if ($h -ne [IntPtr]::Zero) { break }
}
if ($h -eq [IntPtr]::Zero) { Write-Output "WINDOW_NOT_FOUND"; exit 1 }

[W32Shot]::ShowWindow($h, 5) | Out-Null
[W32Shot]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Seconds $PrepSeconds

if ($DropSample) {
  $w = if ($WatchDir -ne '') { $WatchDir } else { Join-Path $env:TEMP 'clamrt-watch' }
  $nm = if ($SampleName -ne '') { $SampleName } else { 'gameover_final_' + (Get-Random) + '.txt' }
  $f = Join-Path $w $nm
  [System.IO.File]::WriteAllText($f, "GAMEOVER`r`n", [System.Text.Encoding]::ASCII)
  for ($i = 0; $i -lt 120; $i++) {
    Start-Sleep -Milliseconds 500
    $log = Join-Path $env:TEMP "clamrt-test\logs\2026-12-13.log"
    if ((Test-Path $log) -and (Select-String -Path $log -Pattern "\[实时\]\[威胁\]" -Quiet)) { break }
  }
  Start-Sleep -Seconds 3
  [W32Shot]::ShowWindow($h, 5) | Out-Null
  Start-Sleep -Milliseconds 600
}

$r = New-Object W32Shot+RECT
[W32Shot]::GetWindowRect($h, [ref]$r) | Out-Null
$w2 = $r.Right - $r.Left; $h2 = $r.Bottom - $r.Top
$bmp = New-Object System.Drawing.Bitmap $w2, $h2
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc()
[W32Shot]::PrintWindow($h, $hdc, 0) | Out-Null
$g.ReleaseHdc($hdc)
$g.Dispose()
$out = Join-Path $OutDir ("z" + $Tag + ".png")
$bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
Write-Output ("SAVED " + $out + " " + $w2 + "x" + $h2 + " pid=" + $p.Id)
