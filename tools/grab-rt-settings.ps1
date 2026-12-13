param(
    [string]$Exe   = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI\bin\ClamAVGuard.exe",
    [string]$OutDir= "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI",
    [int]$Lang = 0,
    [int]$RT = 1,
    [int]$RTAction = 0,
    [string]$Tag = "rt"
)
$ErrorActionPreference = "Continue"
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Text; using System.Runtime.InteropServices; using System.Collections.Generic;
public class SHOT2 {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
  public static IntPtr Find(uint pid, string cls){
    IntPtr found = IntPtr.Zero;
    EnumWindows((h,l)=>{ uint p; GetWindowThreadProcessId(h, out p); if(p==pid){ var c=new StringBuilder(256); GetClassNameW(h,c,256); if(c.ToString()==cls){ found=h; return false; } } return true; }, IntPtr.Zero);
    return found;
  }
}
"@
[SHOT2]::SetProcessDPIAware() | Out-Null

function Grab([IntPtr]$h, [string]$path) {
    $r = New-Object SHOT2+RECT
    [SHOT2]::GetWindowRect($h, [ref]$r) | Out-Null
    $w = $r.R - $r.L; $hh = $r.B - $r.T
    $bmp = New-Object System.Drawing.Bitmap $w, $hh
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    [SHOT2]::PrintWindow($h, $hdc, 0) | Out-Null
    $g.ReleaseHdc($hdc); $g.Dispose()
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output ("saved {0}  {1}x{2}" -f $path, $w, $hh)
}

$sand = Join-Path $env:TEMP ("clamshot-" + $Tag)
if (Test-Path $sand) { Remove-Item $sand -Recurse -Force }
New-Item -ItemType Directory -Path (Join-Path $sand "config") -Force | Out-Null
$shotExe = Join-Path $sand ("ClamAVGuardShot_" + $Tag + ".exe")
Copy-Item $Exe $shotExe -Force

$ini = @"
[Settings]
ClamAVDir=D:\Tools\Clamav
ClamscanPath=D:\Tools\Clamav\clamscan.exe
FreshclamPath=D:\Tools\Clamav\freshclam.exe
DatabaseDir=D:\Tools\Clamav\database
QuarantineDir=D:\Tools\Clamav\ClamAVGuard\quarantine
LogDir=D:\Tools\Clamav\ClamAVGuard\logs
AutoStart=0
MinimizeToTray=1
Language=$Lang
UpdateOnStart=0
ThreatAction=0
Recursive=1
Heuristic=1
DetectPUA=1
MaxFileSizeMB=100
RTEnabled=$RT
RTAction=$RTAction
RTAutoDevice=1
RTDirs=
"@
Set-Content -Path (Join-Path $sand "config\settings.ini") -Value $ini -Encoding Unicode

$env:CLAMV_OPEN_SETTINGS = "1"
$p = Start-Process -FilePath $shotExe -PassThru
$pid32 = [uint32]$p.Id

$dlg = [IntPtr]::Zero; $main = [IntPtr]::Zero
for ($i = 0; $i -lt 40; $i++) {
    Start-Sleep -Milliseconds 250
    if ($dlg -eq [IntPtr]::Zero) { $dlg = [SHOT2]::Find($pid32, "ClamAVGuardSettings") }
    if ($dlg -ne [IntPtr]::Zero) { break }
}
Start-Sleep -Milliseconds 900

$idx = "1"
if ($Lang -eq 1) { $idx = "2" }
if ($dlg -ne [IntPtr]::Zero) { Grab $dlg (Join-Path $OutDir ("z3" + $idx + "-settings.png")) }
else { Write-Output "settings window not found" }
Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
Remove-Item Env:\CLAMV_OPEN_SETTINGS -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300
