Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class G2 {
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
[G2]::SetProcessDPIAware() | Out-Null
$dir = if ($args.Count -gt 0) { $args[0] } else { "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI" }
$pidT = (Get-Process ClamAVGuard | Select-Object -First 1).Id
$script:main = [IntPtr]::Zero
$cb = [G2+EnumProc]{ param($h,$l)
  $p2 = 0; [G2]::GetWindowThreadProcessId($h,[ref]$p2) | Out-Null
  if ($p2 -eq $pidT) {
    $sb = New-Object System.Text.StringBuilder 256
    [G2]::GetClassName($h,$sb,256) | Out-Null
    if ($sb.ToString() -like "ClamAVGuardMain*") { $script:main = $h }
  }
  return $true }
[G2]::EnumWindows($cb,[IntPtr]::Zero) | Out-Null
if ($script:main -eq [IntPtr]::Zero) { "main window not found"; exit 1 }
[G2]::ShowWindow($script:main,9) | Out-Null
[G2]::SetForegroundWindow($script:main) | Out-Null
Start-Sleep -Milliseconds 700
$wr = New-Object G2+RECT
[G2]::GetWindowRect($script:main,[ref]$wr) | Out-Null
"win $($wr.L),$($wr.T)-$($wr.R),$($wr.B)"
$script:rec = @{}
$cb2 = [G2+EnumProc]{ param($h,$l)
  $id = [G2]::GetDlgCtrlID($h)
  if (@(1001,1002,1003,1005,1006,1030) -contains $id) {
    $r = New-Object G2+RECT; [G2]::GetWindowRect($h,[ref]$r) | Out-Null
    $script:rec[[string]$id] = @($r.L,$r.T,$r.R,$r.B)
  }
  return $true }
[G2]::EnumChildWindows($script:main,$cb2,[IntPtr]::Zero) | Out-Null
$names = @{ "1002"="pc"; "1001"="doc"; "1030"="mem"; "1003"="cus"; "1005"="upd"; "1006"="stop" }
function Grab($p){
  $bmp = New-Object System.Drawing.Bitmap ($wr.R-$wr.L),($wr.B-$wr.T)
  $g = [System.Drawing.Graphics]::FromImage($bmp); $hdc = $g.GetHdc()
  [G2]::PrintWindow($script:main,$hdc,2) | Out-Null
  $g.ReleaseHdc($hdc); $g.Dispose()
  $bmp.Save($p,[System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose() }
# 空闲基准
[G2]::SetCursorPos(($wr.L+$wr.R)/2, $wr.B-30) | Out-Null
Start-Sleep -Milliseconds 900
Grab "$dir\z17-idle.png"
"idle ok"
foreach($id in @("1002","1001","1030","1003","1005","1006")){
  $r = $script:rec[$id]
  if (-not $r) { "no ctrl $id"; continue }
  $cx = [int](($r[0]+$r[2])/2); $cy = [int](($r[1]+$r[3])/2)
  [G2]::SetCursorPos($cx,$cy) | Out-Null
  Start-Sleep -Milliseconds 900
  Grab ("$dir\z17-"+$names[$id]+".png")
  "hover $id -> $($names[$id]) at $cx,$cy  rect=$($r -join ',')"
}
