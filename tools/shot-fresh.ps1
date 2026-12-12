Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class G4 {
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
[G4]::SetProcessDPIAware() | Out-Null
$dir = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI"
$pidT = (Get-Process ClamAVGuard | Select-Object -First 1).Id
$script:main = [IntPtr]::Zero
$cb = [G4+EnumProc]{ param($h,$l)
  $p2 = 0; [G4]::GetWindowThreadProcessId($h,[ref]$p2) | Out-Null
  if ($p2 -eq $pidT) {
    $sb = New-Object System.Text.StringBuilder 256
    [G4]::GetClassName($h,$sb,256) | Out-Null
    if ($sb.ToString() -like "ClamAVGuardMain*") { $script:main = $h }
  }
  return $true }
[G4]::EnumWindows($cb,[IntPtr]::Zero) | Out-Null
if ($script:main -eq [IntPtr]::Zero) { "main window not found"; exit 1 }
[G4]::ShowWindow($script:main,9) | Out-Null
[G4]::SetForegroundWindow($script:main) | Out-Null
Start-Sleep -Milliseconds 700
$wr = New-Object G4+RECT
[G4]::GetWindowRect($script:main,[ref]$wr) | Out-Null
$script:rec = @{}
$cb2 = [G4+EnumProc]{ param($h,$l)
  $id = [G4]::GetDlgCtrlID($h)
  if (@(1001,1002,1003,1005,1006,1030) -contains $id) {
    $r = New-Object G4+RECT; [G4]::GetWindowRect($h,[ref]$r) | Out-Null
    $script:rec[[string]$id] = @($r.L,$r.T,$r.R,$r.B)
  }
  return $true }
[G4]::EnumChildWindows($script:main,$cb2,[IntPtr]::Zero) | Out-Null
$names = @{ "1002"="pc"; "1001"="doc"; "1030"="mem"; "1003"="cus"; "1005"="upd"; "1006"="stop" }
function Grab($p){
  $bmp = New-Object System.Drawing.Bitmap ($wr.R-$wr.L),($wr.B-$wr.T)
  $g = [System.Drawing.Graphics]::FromImage($bmp); $hdc = $g.GetHdc()
  [G4]::PrintWindow($script:main,$hdc,2) | Out-Null
  $g.ReleaseHdc($hdc); $g.Dispose()
  $bmp.Save($p,[System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose() }
function Leave(){ [G4]::SetCursorPos(($wr.L+$wr.R)/2, $wr.B-30) | Out-Null; Start-Sleep -Milliseconds 700 }
function Hover($id){
  $r = $script:rec[[string]$id]
  [G4]::SetCursorPos([int](($r[0]+$r[2])/2), [int](($r[1]+$r[3])/2)) | Out-Null
  Start-Sleep -Milliseconds 900 }

# 每个行按钮：先离开再悬停 = "干净"状态
foreach ($id in @("1006","1005","1003","1001","1002","1030")) {
  Leave; Hover $id
  Grab ("$dir\z32-fresh-" + $names[$id] + ".png")
  Write-Output ("fresh " + $names[$id])
}
# 再走一遍 下排->上排 的切换路径
Leave; Hover 1006; Hover 1005; Grab "$d\z32-seq-upd.png"
Leave; Hover 1003; Hover 1030; Grab "$d\z32-seq-mem.png"
Leave; Hover 1001; Hover 1002; Grab "$d\z32-seq-pc.png"
Leave; Hover 1006; Grab "$d\z32-seq-stop.png"
"done"
