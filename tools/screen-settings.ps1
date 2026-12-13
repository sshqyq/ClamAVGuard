param(
    [string]$Exe = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI\bin\ClamAVGuard-x64.exe",
    [string]$Out = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI\z-screen-tab.png",
    [int]$Page = 3,
    [int]$Lang = 0,
    [string]$Tag = "scr"
)
$ErrorActionPreference = "Continue"
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Text; using System.Runtime.InteropServices;
public class SCR {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
  public static IntPtr Find(uint pid, string cls){
    IntPtr found = IntPtr.Zero;
    EnumWindows((h,l)=>{ uint p; GetWindowThreadProcessId(h, out p); if(p==pid){ var c=new StringBuilder(256); GetClassNameW(h,c,256); if(c.ToString()==cls){ found=h; return false; } } return true; }, IntPtr.Zero);
    return found;
  }
}
"@
[SCR]::SetProcessDPIAware() | Out-Null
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
RTEnabled=0
RTAction=0
RTAutoDevice=1
RTDirs=
"@
Set-Content -Path (Join-Path $sand "config\settings.ini") -Value $ini -Encoding Unicode
$env:CLAMV_OPEN_SETTINGS = "1"
$env:CLAMV_SETTINGS_PAGE = "$Page"
$p = Start-Process -FilePath $shotExe -PassThru
$procId = [uint32]$p.Id
$dlg = [IntPtr]::Zero
for ($i=0; $i -lt 40; $i++) { Start-Sleep -Milliseconds 250; $dlg = [SCR]::Find($procId, "ClamAVGuardSettings"); if ($dlg -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 1200
[SCR]::SetForegroundWindow($dlg) | Out-Null
Start-Sleep -Milliseconds 500
$r = New-Object SCR+RECT
[SCR]::GetWindowRect($dlg, [ref]$r) | Out-Null
$w = $r.R - $r.L; $hh = $r.B - $r.T
Write-Output ("rect {0},{1} {2}x{3}" -f $r.L, $r.T, $w, $hh)
$bmp = New-Object System.Drawing.Bitmap $w, $hh
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($r.L, $r.T, 0, 0, (New-Object System.Drawing.Size($w,$hh)))
$g.Dispose()
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
Write-Output ("saved " + $Out)
Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
Remove-Item Env:\CLAMV_OPEN_SETTINGS -ErrorAction SilentlyContinue
Remove-Item Env:\CLAMV_SETTINGS_PAGE -ErrorAction SilentlyContinue
