param(
    [string]$Exe   = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI\bin\ClamAVGuard-x64.exe",
    [string]$OutDir= "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI",
    [int]$Lang = 0,
    [int]$Page = -1,          # -1 = 抓全部 4 页
    [string]$Tag = "tabs"
)
$ErrorActionPreference = "Continue"
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Text; using System.Runtime.InteropServices;
public class SHOT3 {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr p, EnumProc cb, IntPtr l);
  [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
  [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
  public static IntPtr found;
  public static IntPtr Find(uint pid, string cls){
    found = IntPtr.Zero;
    EnumWindows((h,l)=>{ uint p; GetWindowThreadProcessId(h, out p); if(p==pid){ var c=new StringBuilder(256); GetClassNameW(h,c,256); if(c.ToString()==cls){ found=h; return false; } } return true; }, IntPtr.Zero);
    return found;
  }
  public static IntPtr FindChild(IntPtr parent, string cls){
    found = IntPtr.Zero;
    EnumChildWindows(parent, (h,l)=>{ var c=new StringBuilder(256); GetClassNameW(h,c,256); if(c.ToString()==cls){ found=h; return false;} return true; }, IntPtr.Zero);
    return found;
  }
  public static void SelectTab(IntPtr dlg, IntPtr tab, int idx){
    SendMessageW(tab, 0x130C /*TCM_SETCURSEL*/, (IntPtr)idx, IntPtr.Zero);
    // WM_NOTIFY + NMHDR{hwndFrom, idFrom, code=TCN_SELCHANGE(-551)}
    IntPtr buf = Marshal.AllocHGlobal(24);
    Marshal.WriteIntPtr(buf, 0, tab);
    Marshal.WriteIntPtr(buf, IntPtr.Size, (IntPtr)GetDlgCtrlID(tab));
    Marshal.WriteInt32(buf, IntPtr.Size*2, -551);
    SendMessageW(dlg, 0x004E, (IntPtr)GetDlgCtrlID(tab), buf);
    Marshal.FreeHGlobal(buf);
  }
}
"@
[SHOT3]::SetProcessDPIAware() | Out-Null

function Grab([IntPtr]$h, [string]$path) {
    $r = New-Object SHOT3+RECT
    [SHOT3]::GetWindowRect($h, [ref]$r) | Out-Null
    $w = $r.R - $r.L; $hh = $r.B - $r.T
    $bmp = New-Object System.Drawing.Bitmap $w, $hh
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    [SHOT3]::PrintWindow($h, $hdc, 0) | Out-Null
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
RTEnabled=0
RTAction=0
RTAutoDevice=1
RTDirs=
"@
Set-Content -Path (Join-Path $sand "config\settings.ini") -Value $ini -Encoding Unicode

$ln = "cn"; if ($Lang -eq 1) { $ln = "en" }
$pages = @()
if ($Page -ge 0) { $pages = @($Page) } else { $pages = @(0,1,2,3) }

foreach ($pg in $pages) {
    $env:CLAMV_OPEN_SETTINGS = "1"
    $env:CLAMV_SETTINGS_PAGE = "$pg"
    $p = Start-Process -FilePath $shotExe -PassThru
    $procId = [uint32]$p.Id

    $dlg = [IntPtr]::Zero
    for ($i = 0; $i -lt 40; $i++) {
        Start-Sleep -Milliseconds 250
        $dlg = [SHOT3]::Find($procId, "ClamAVGuardSettings")
        if ($dlg -ne [IntPtr]::Zero) { break }
    }
    Start-Sleep -Milliseconds 900
    if ($dlg -eq [IntPtr]::Zero) { Write-Output "settings window not found (page $pg)" }
    else { Grab $dlg (Join-Path $OutDir ("tab{0}-{1}.png" -f $pg, $ln)) }

    Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
    Remove-Item Env:\CLAMV_OPEN_SETTINGS -ErrorAction SilentlyContinue
    Remove-Item Env:\CLAMV_SETTINGS_PAGE -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 400
}
