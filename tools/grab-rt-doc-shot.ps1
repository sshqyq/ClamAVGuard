param(
  [string]$Exe = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI\bin\ClamAVGuard-x64.exe",
  [string]$OutDir = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI\images",
  [string]$OutName = "screenshot-rt-hit.png"
)
$ErrorActionPreference = "Continue"
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Text; using System.Runtime.InteropServices;
public class SHOT4 {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
  public static IntPtr Find(uint pid, string prefix){
    IntPtr found = IntPtr.Zero;
    EnumWindows((h,l)=>{ uint p; GetWindowThreadProcessId(h, out p); if(p==pid){ var c=new StringBuilder(256); GetClassNameW(h,c,256); if(c.ToString().StartsWith(prefix)){ found=h; return false; } } return true; }, IntPtr.Zero);
    return found;
  }
}
"@
[SHOT4]::SetProcessDPIAware() | Out-Null

$sand = Join-Path $env:TEMP "clamshot-rtdoc"
if (Test-Path -LiteralPath $sand) { Remove-Item -LiteralPath $sand -Recurse -Force }
New-Item -ItemType Directory -Path (Join-Path $sand "config") -Force | Out-Null
$shotExe = Join-Path $sand "ClamAVGuardShot_rtdoc.exe"
Copy-Item -LiteralPath $Exe -Destination $shotExe -Force

$ini = @"
ClamAVDir=D:\Tools\Clamav
ClamscanPath=D:\Tools\Clamav\clamscan.exe
FreshclamPath=D:\Tools\Clamav\freshclam.exe
DatabaseDir=D:\temp\rtdb-doc
QuarantineDir=D:\Tools\Clamav\ClamAVGuard\quarantine
LogDir=$($sand -replace '\\','\\')\logs
AutoStart=0
MinimizeToTray=1
Language=0
UpdateOnStart=0
ThreatAction=0
Recursive=1
Heuristic=1
DetectPUA=1
MaxFileSizeMB=100
RTEnabled=1
RTAction=0
RTAutoDevice=1
RTDirs=D:\Tools\Clamav\ClamAVGuard\demo-watch
"@
$ini = $ini -replace '\\\\logs','\logs'
Set-Content -Path (Join-Path $sand "config\settings.ini") -Value $ini -Encoding Unicode

$p = Start-Process -FilePath $shotExe -PassThru
$wpid = [uint32]$p.Id
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 80; $i++) {
    Start-Sleep -Milliseconds 250
    $h = [SHOT4]::Find($wpid, "ClamAVGuardMain_")
    if ($h -ne [IntPtr]::Zero) { break }
}
if ($h -eq [IntPtr]::Zero) { Write-Output "main window not found"; exit 1 }
[SHOT4]::ShowWindow($h, 5) | Out-Null
Start-Sleep -Seconds 26

$sample = 'D:\Tools\Clamav\ClamAVGuard\demo-watch\bill_2026.pdf.exe'
[System.IO.File]::WriteAllText($sample, "GAMEOVER`r`n", [System.Text.Encoding]::ASCII)
$log = Join-Path $sand "logs\$(Get-Date -Format yyyy-MM-dd).log"
for ($i = 0; $i -lt 60; $i++) {
  Start-Sleep -Milliseconds 500
  if ((Test-Path $log) -and (Select-String -Path $log -Pattern "\[实时\]\[威胁\]" -Quiet)) { break }
}
Start-Sleep -Seconds 3
[SHOT4]::ShowWindow($h, 5) | Out-Null
Start-Sleep -Milliseconds 700

$r = New-Object SHOT4+RECT
[SHOT4]::GetWindowRect($h, [ref]$r) | Out-Null
$w = $r.R - $r.L; $hh = $r.B - $r.T
$bmp = New-Object System.Drawing.Bitmap $w, $hh
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc()
[SHOT4]::PrintWindow($h, $hdc, 0) | Out-Null
$g.ReleaseHdc($hdc); $g.Dispose()
$out = Join-Path $OutDir $OutName
$bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
Write-Output ("saved {0}  {1}x{2}" -f $out, $w, $hh)
Get-Content $log | Select-Object -Last 4
Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
