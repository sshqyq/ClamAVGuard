param(
    [string]$Exe = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI\bin\ClamAVGuard-x64.exe",
    [string]$Tag = "tray"
)
$ErrorActionPreference = "Continue"
Add-Type @"
using System; using System.Text; using System.Runtime.InteropServices;
public class TRW {
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  public static IntPtr Find(uint pid, string prefix){
    IntPtr found = IntPtr.Zero;
    EnumWindows((h,l)=>{ uint p; GetWindowThreadProcessId(h, out p); if(p==pid){ var c=new StringBuilder(256); GetClassNameW(h,c,256); if(c.ToString().StartsWith(prefix)){ found=h; return false; } } return true; }, IntPtr.Zero);
    return found;
  }
}
"@

$sand = Join-Path $env:TEMP ("clamtray-" + $Tag)
if (Test-Path $sand) { Remove-Item -LiteralPath $sand -Recurse -Force }
New-Item -ItemType Directory -Path (Join-Path $sand "config") -Force | Out-Null
$exe2 = Join-Path $sand ("ClamAVGuardTray_" + $Tag + ".exe")
Copy-Item -LiteralPath $Exe -Destination $exe2 -Force
$ini = @"
ClamAVDir=D:\Tools\Clamav
ClamscanPath=D:\Tools\Clamav\clamscan.exe
FreshclamPath=D:\Tools\Clamav\freshclam.exe
DatabaseDir=D:\Tools\Clamav\database
QuarantineDir=$sand\quarantine
LogDir=$sand\logs
AutoStart=0
MinimizeToTray=1
Language=0
UpdateOnStart=0
ThreatAction=0
Recursive=1
Heuristic=1
DetectPUA=1
MaxFileSizeMB=100
RTEnabled=0
RTAction=0
RTAutoDevice=0
RTDirs=
"@
Set-Content -Path (Join-Path $sand "config\settings.ini") -Value $ini -Encoding Unicode

function Wait-Window([int]$procId, [int]$tries = 60) {
    for ($i = 0; $i -lt $tries; $i++) {
        Start-Sleep -Milliseconds 250
        $h = [TRW]::Find([uint32]$procId, "ClamAVGuardMain_")
        if ($h -ne [IntPtr]::Zero) { return $h }
    }
    return [IntPtr]::Zero
}

"=== 1) 带 /tray 首次启动 ==="
$a = Start-Process -FilePath $exe2 -ArgumentList "/tray" -PassThru
$ha = Wait-Window $a.Id
if ($ha -eq [IntPtr]::Zero) { "  主窗口未创建（异常）"; exit 1 }
Start-Sleep -Seconds 6
"  启动 6 秒后窗口可见: " + [TRW]::IsWindowVisible($ha)

"=== 2) 再启一个带 /tray 的实例（模拟开机双重启动/系统恢复）==="
$b = Start-Process -FilePath $exe2 -ArgumentList "/tray" -PassThru
Start-Sleep -Seconds 4
$b.Refresh()
"  第二个实例是否已退出: " + $b.HasExited
"  已有窗口可见: " + [TRW]::IsWindowVisible($ha)

"=== 3) 用户手动双击（不带 /tray）==="
$c = Start-Process -FilePath $exe2 -PassThru
Start-Sleep -Seconds 4
"  第二个实例(无参数)是否已退出: " + $c.HasExited
"  已有窗口可见: " + [TRW]::IsWindowVisible($ha)
"=== 日志 ==="
Get-ChildItem (Join-Path $sand "logs") -Filter '*.log' -ErrorAction SilentlyContinue | ForEach-Object { Get-Content $_.FullName -Tail 12 }

Stop-Process -Id $a.Id -Force -ErrorAction SilentlyContinue
Get-Process -Name ("ClamAVGuardTray_" + $Tag) -ErrorAction SilentlyContinue | Stop-Process -Force
"清理完成"
