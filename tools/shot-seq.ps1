Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class G3 {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
  public delegate bool EnumProc(IntPtr h, IntPtr p);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h, EnumProc cb, IntPtr p);
  [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
}
"@
[G3]::SetProcessDPIAware() | Out-Null
$dir = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI"
$pidT = (Get-Process ClamAVGuard | Select-Object -First 1).Id
$script:main = [IntPtr]::Zero
$cb = [G3+EnumProc]{ param($h,$l)
  $p2 = 0; [G3]::GetWindowThreadProcessId($h,[ref]$p2) | Out-Null
  if ($p2 -eq $pidT) {
    $sb = New-Object System.Text.StringBuilder 256
    [G3]::GetClassName($h,$sb,256) | Out-Null
    if ($sb.ToString() -like "ClamAVGuardMain*") { $script:main = $h }
  }
  return $true }
[G3]::EnumWindows($cb,[IntPtr]::Zero) | Out-Null
if ($script:main -eq [IntPtr]::Zero) { "main window not found"; exit 1 }
[G3]::ShowWindow($script:main,9) | Out-Null
[G3]::SetForegroundWindow($script:main) | Out-Null
Start-Sleep -Milliseconds 700
$wr = New-Object G3+RECT
[G3]::GetWindowRect($script:main,[ref]$wr) | Out-Null
Write-Output ("win {0},{1}-{2},{3}" -f $wr.L,$wr.T,$wr.R,$wr.B)
$script:rec = @{}
$cb2 = [G3+EnumProc]{ param($h,$l)
  $id = [G3]::GetDlgCtrlID($h)
  if (@(1001,1002,1003,1005,1006,1030) -contains $id) {
    $r = New-Object G3+RECT; [G3]::GetWindowRect($h,[ref]$r) | Out-Null
    $script:rec[[string]$id] = @($r.L,$r.T,$r.R,$r.B)
  }
  return $true }
[G3]::EnumChildWindows($script:main,$cb2,[IntPtr]::Zero) | Out-Null
foreach ($k in $script:rec.Keys) { Write-Output ("ctrl {0} rect {1}" -f $k, ($script:rec[$k] -join ',')) }

function Grab($p){
  $bmp = New-Object System.Drawing.Bitmap ($wr.R-$wr.L),($wr.B-$wr.T)
  $g = [System.Drawing.Graphics]::FromImage($bmp); $hdc = $g.GetHdc()
  [G3]::PrintWindow($script:main,$hdc,2) | Out-Null
  $g.ReleaseHdc($hdc); $g.Dispose()
  $bmp.Save($p,[System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose() }

function Hover($id){
  $r = $script:rec[[string]$id]
  $cx = [int](($r[0]+$r[2])/2); $cy = [int](($r[1]+$r[3])/2)
  [G3]::SetCursorPos($cx,$cy) | Out-Null
  Start-Sleep -Milliseconds 900
  Write-Output ("hover {0} at {1},{2}" -f $id,$cx,$cy) }

# 空白处 -> 直接悬停在线升级
[G3]::SetCursorPos(($wr.L+$wr.R)/2, $wr.B-30) | Out-Null
Start-Sleep -Milliseconds 800
Grab "$dir\z30-idle.png"
Hover 1005; Grab "$dir\z30-upd-fresh.png"
# 停止 -> 在线升级（用户报告的路径）
Hover 1006; Grab "$dir\z30-stop.png"
Hover 1005; Grab "$dir\z30-stop2upd.png"
# 再来回一次
Hover 1006; Grab "$dir\z30-upd2stop.png"
Hover 1005; Grab "$dir\z30-stop2upd-b.png"
# 自定义扫描 <-> 停止 同样路径
Hover 1003; Grab "$dir\z30-cus.png"
Hover 1006; Grab "$dir\z30-cus2stop.png"
"done"
