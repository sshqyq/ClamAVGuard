# GDI 稳定性压测：反复改变主窗口尺寸，采样 GDI/User 对象数
# 用来验证"整窗位图缓存重建时的句柄泄漏"是否已经修掉
$ErrorActionPreference = "Stop"
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class G {
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr lp);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern uint GetGuiResources(IntPtr proc, uint flag);
  [DllImport("kernel32.dll")] public static extern IntPtr OpenProcess(uint access, bool inherit, uint pid);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  public delegate bool EnumProc(IntPtr h, IntPtr lp);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
$proc = Get-Process ClamAVGuard -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $proc) { "no process"; exit 1 }
$script:hwnd = [IntPtr]::Zero
$target = $proc.Id
$cb = [G+EnumProc]{
  param($h, $lp)
  $p2 = 0
  [void][G]::GetWindowThreadProcessId($h, [ref]$p2)
  if ($p2 -eq $target -and [G]::IsWindowVisible($h)) {
    $r = New-Object G+RECT
    [void][G]::GetWindowRect($h, [ref]$r)
    if (($r.Right - $r.Left) -gt 400) { $script:hwnd = $h; return $false }
  }
  return $true
}
[void][G]::EnumWindows($cb, [IntPtr]::Zero)
if ($script:hwnd -eq [IntPtr]::Zero) { "no window"; exit 1 }

$hp = [G]::OpenProcess(0x1000, $false, $target)   # PROCESS_QUERY_LIMITED_INFORMATION
$r = New-Object G+RECT
[void][G]::GetWindowRect($script:hwnd, [ref]$r)
$w0 = $r.Right - $r.Left; $h0 = $r.Bottom - $r.Top
"window0=${w0}x${h0}"
"gdi0=$([G]::GetGuiResources($hp,0)) user0=$([G]::GetGuiResources($hp,1))"

# 20 轮尺寸来回变化（每轮会触发两次整窗位图缓存重建）
for ($i = 0; $i -lt 20; $i++) {
  $dw = -30 - ($i % 7) * 12
  $dh = -20 - ($i % 5) * 10
  [void][G]::SetWindowPos($script:hwnd, [IntPtr]::Zero, 0, 0, $w0 + $dw, $h0 + $dh, 0x0002 -bor 0x0004)
  Start-Sleep -Milliseconds 120
}
[void][G]::SetWindowPos($script:hwnd, [IntPtr]::Zero, 0, 0, $w0, $h0, 0x0002 -bor 0x0004)
Start-Sleep -Milliseconds 600
"gdi1=$([G]::GetGuiResources($hp,0)) user1=$([G]::GetGuiResources($hp,1))"
"privMB=$([math]::Round($proc.PrivateMemorySize64/1MB,1))"
[void][G]::CloseHandle($hp)
