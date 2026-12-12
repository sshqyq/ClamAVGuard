Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class GC4 {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  public struct RECT { public int Left, Top, Right, Bottom; }
  public static IntPtr Find(uint pid, string prefix) {
    IntPtr found = IntPtr.Zero;
    EnumWindows(delegate(IntPtr h, IntPtr l) {
      uint p; GetWindowThreadProcessId(h, out p);
      if (p != pid) return true;
      StringBuilder sb = new StringBuilder(256);
      GetClassNameW(h, sb, 256);
      if (sb.ToString().StartsWith(prefix)) { found = h; return false; }
      return true;
    }, IntPtr.Zero);
    return found;
  }
}
"@
[void][GC4]::SetProcessDPIAware()
$root = Split-Path -Parent $PSScriptRoot   # 工程根目录（本脚本位于 tools\）
$procId = (Get-Process ClamAVGuard).Id
$main = [GC4]::Find([uint32]$procId, "ClamAVGuardMain")
[void][GC4]::PostMessage($main, 0x0111, [IntPtr]2012, [IntPtr]::Zero)
Start-Sleep -Milliseconds 1600
$dlg = [GC4]::Find([uint32]$procId, "ClamAVGuardSettings")
if ($dlg -eq [IntPtr]::Zero) { "no dlg"; exit 1 }
$r = New-Object GC4+RECT
[void][GC4]::GetWindowRect($dlg, [ref]$r)
$w = $r.Right - $r.Left; $hh = $r.Bottom - $r.Top
$bmp = New-Object System.Drawing.Bitmap $w, $hh
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc(); [void][GC4]::PrintWindow($dlg, $hdc, 2); $g.ReleaseHdc($hdc); $g.Dispose()
$bmp.Save("$root\z-cn-settings.png", [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
"settings: $w x $hh"
