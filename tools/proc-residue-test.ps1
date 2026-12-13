param(
    [Parameter(Mandatory=$true)][string]$Phase,   # scanstop | rtclose | rtkill | rtforeign | rtoff
    [string]$Exe = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI\bin\ClamAVGuard-x64.exe",
    [string]$Tag = "res"
)
$ErrorActionPreference = "Continue"
Add-Type @"
using System; using System.Text; using System.Runtime.InteropServices;
public class WINH {
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
  [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h, int id);
  public delegate bool EnumProc(IntPtr h, IntPtr l);

  public static IntPtr ByClass(uint pid, string cls, bool prefix){
    IntPtr found = IntPtr.Zero;
    EnumWindows((h,l)=>{ uint p; GetWindowThreadProcessId(h, out p);
      if(p==pid){ var c=new StringBuilder(256); GetClassNameW(h,c,256);
        string s = c.ToString();
        bool hit = prefix ? s.StartsWith(cls) : (s == cls);
        if(hit){ found=h; return false; } }
      return true; }, IntPtr.Zero);
    return found;
  }
}
"@

function Clear-Clam {
    Get-Process clamd,clamscan,freshclam -ErrorAction SilentlyContinue | ForEach-Object {
        try { Stop-Process -Id $_.Id -Force -ErrorAction Stop } catch {}
    }
    Start-Sleep -Milliseconds 800
}

function Get-ClamProc([string]$name) {
    Get-CimInstance Win32_Process -Filter ("Name='" + $name + "'") -ErrorAction SilentlyContinue |
        Where-Object { $_.ExecutablePath -and $_.ExecutablePath.StartsWith("D:\Tools\Clamav") }
}

function Show-Clam {
    $any = $false
    foreach ($n in @("clamd.exe","clamscan.exe","freshclam.exe")) {
        $ps = Get-ClamProc $n
        foreach ($p in $ps) { $any = $true; Write-Output ("  REMAIN {0} pid={1} ppid={2}" -f $n, $p.ProcessId, $p.ParentProcessId) }
    }
    return $any
}

function Wait-Proc([string]$name, [int]$seconds) {
    $deadline = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $deadline) {
        $p = Get-ClamProc $name
        if ($p) { return $p }
        Start-Sleep -Milliseconds 400
    }
    return $null
}

function Wait-Gone([string]$name, [int]$seconds) {
    $deadline = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $deadline) {
        if (-not (Get-ClamProc $name)) { return $true }
        Start-Sleep -Milliseconds 400
    }
    return $false
}

$sand = Join-Path $env:TEMP ("clamres-" + $Phase)
if (Test-Path $sand) { Remove-Item $sand -Recurse -Force -ErrorAction SilentlyContinue }
New-Item -ItemType Directory -Path (Join-Path $sand "config") -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $sand "logs") -Force | Out-Null
$watch = Join-Path $env:TEMP "clamres-watch"
New-Item -ItemType Directory -Path $watch -Force | Out-Null
$shotExe = Join-Path $sand ("ClamAVGuardRes_" + $Phase + ".exe")
Copy-Item $Exe $shotExe -Force

$rt = 0
if ($Phase -ne "scanstop") { $rt = 1 }
$ini = @"
[Settings]
ClamAVDir=D:\Tools\Clamav
ClamscanPath=D:\Tools\Clamav\clamscan.exe
FreshclamPath=D:\Tools\Clamav\freshclam.exe
DatabaseDir=D:\Tools\Clamav\database
QuarantineDir=$sand\quarantine
LogDir=$sand\logs
AutoStart=0
MinimizeToTray=0
Language=0
UpdateOnStart=0
ThreatAction=0
Recursive=1
Heuristic=1
DetectPUA=1
MaxFileSizeMB=100
RTEnabled=$rt
RTAction=0
RTAutoDevice=0
RTDirs=$watch
"@
Set-Content -Path (Join-Path $sand "config\settings.ini") -Value $ini -Encoding Unicode

Write-Output ("=== phase " + $Phase)
Clear-Clam

if ($Phase -eq "rtforeign" -or $Phase -eq "rtrace") {
    $conf = Join-Path $sand "clamd-manual.conf"
    $c = "TCPSocket 3310`r`nDatabaseDirectory D:\Tools\Clamav\database`r`nLogFile $sand\logs\clamd-manual.log`r`n"
    [System.IO.File]::WriteAllText($conf, $c, (New-Object System.Text.UTF8Encoding($false)))
    Start-Process -FilePath "D:\Tools\Clamav\clamd.exe" -ArgumentList ("--config-file=`"" + $conf + "`"") -WorkingDirectory $sand | Out-Null
    Write-Output "manual clamd launched, waiting for port 3310..."
    if ($Phase -eq "rtforeign") {
        for ($i = 0; $i -lt 120; $i++) {
            $c2 = New-Object System.Net.Sockets.TcpClient
            try { $c2.Connect("127.0.0.1", 3310); $c2.Close(); break } catch { $c2.Close(); Start-Sleep -Milliseconds 500 }
        }
        $m = Get-ClamProc "clamd.exe"
        Write-Output ("manual clamd pid=" + $m.ProcessId)
        Start-Sleep -Seconds 2
    } else {
        Write-Output "rtrace: start app immediately (port not ready yet)"
    }
}

$env:CLAMV_RT_DEBUG = "1"
$p = Start-Process -FilePath $shotExe -PassThru
$procId = [uint32]$p.Id
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 60; $i++) { Start-Sleep -Milliseconds 300; $h = [WINH]::ByClass($procId, "ClamAVGuardMain", $true); if ($h -ne [IntPtr]::Zero) { break } }
Write-Output ("app pid=" + $p.Id + " hwnd=" + $h)
Start-Sleep -Seconds 2

switch ($Phase) {
    "scanstop" {
        Write-Output "post quick scan (IDM_SCAN_QUICK=2003)"
        [void][WINH]::PostMessageW($h, 0x0111, [IntPtr]2003, [IntPtr]::Zero)
        $cs = Wait-Proc "clamscan.exe" 30
        if (-not $cs) { Write-Output "clamscan did NOT start -> can't test stop" }
        else {
            Write-Output ("clamscan running pid=" + $cs.ProcessId)
            Start-Sleep -Seconds 1
            Write-Output "post stop (IDM_SCAN_STOP=2006)"
            [void][WINH]::PostMessageW($h, 0x0111, [IntPtr]2006, [IntPtr]::Zero)
            if (Wait-Gone "clamscan.exe" 8) { Write-Output "RESULT ok: clamscan gone after stop" }
            else { Write-Output "RESULT FAIL: clamscan still running after stop" }
        }
    }
    "rtclose" {
        $cd = Wait-Proc "clamd.exe" 90
        if (-not $cd) { Write-Output "RESULT FAIL: clamd never started" }
        else {
            Write-Output ("clamd running pid=" + $cd.ProcessId + " ppid=" + $cd.ParentProcessId)
            [void][WINH]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
            Start-Sleep -Seconds 3
            if (Wait-Gone "clamd.exe" 10) { Write-Output "RESULT ok: clamd gone after closing app" }
            else { Write-Output "RESULT FAIL: clamd still running after close" }
        }
    }
    "rtkill" {
        $cd = Wait-Proc "clamd.exe" 90
        if (-not $cd) { Write-Output "RESULT FAIL: clamd never started" }
        else {
            Write-Output ("clamd running pid=" + $cd.ProcessId + " ppid=" + $cd.ParentProcessId)
            Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
            if (Wait-Gone "clamd.exe" 10) { Write-Output "RESULT ok: clamd killed with app (job object)" }
            else { Write-Output "RESULT FAIL: clamd survived app force-kill" }
        }
    }
    "rtforeign" {
        Start-Sleep -Seconds 8
        [void][WINH]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
        Start-Sleep -Seconds 3
        if (Wait-Gone "clamd.exe" 10) { Write-Output "RESULT ok: leftover clamd killed on RT stop" }
        else { Write-Output "RESULT FAIL: leftover clamd survived" }
    }
    "rtrace" {
        # 端口还没起来时程序就开工：自己拉起的 clamd 抢端口失败退出，转为复用遗留 clamd
        Start-Sleep -Seconds 30
        Write-Output "state before close:"
        Show-Clam | ForEach-Object { Write-Output $_ }
        [void][WINH]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
        Start-Sleep -Seconds 3
        if (Wait-Gone "clamd.exe" 12) { Write-Output "RESULT ok: stray clamd killed on RT stop (race case)" }
        else { Write-Output "RESULT FAIL: stray clamd survived (race case)" }
    }
    "rtoff" {
        $cd = Wait-Proc "clamd.exe" 90
        if (-not $cd) { Write-Output "RESULT FAIL: clamd never started" }
        else {
            Write-Output ("clamd running pid=" + $cd.ProcessId + " ppid=" + $cd.ParentProcessId)
            [void][WINH]::PostMessageW($h, 0x0111, [IntPtr]2012, [IntPtr]::Zero)
            $dlg = [IntPtr]::Zero
            for ($i = 0; $i -lt 40; $i++) { Start-Sleep -Milliseconds 250; $dlg = [WINH]::ByClass($procId, "ClamAVGuardSettings", $false); if ($dlg -ne [IntPtr]::Zero) { break } }
            if ($dlg -eq [IntPtr]::Zero) { Write-Output "RESULT FAIL: settings dialog not found" }
            else {
                $chk = [WINH]::GetDlgItem($dlg, 4026)
                Write-Output ("rt-enable checkbox hwnd=" + $chk)
                [void][WINH]::SendMessageW($chk, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)
                Start-Sleep -Milliseconds 300
                Write-Output "click save (IDS_OK=4031)"
                [void][WINH]::PostMessageW($dlg, 0x0111, [IntPtr]4031, [IntPtr]::Zero)
                Start-Sleep -Seconds 4
                if (Wait-Gone "clamd.exe" 12) { Write-Output "RESULT ok: clamd gone after disabling RT in settings" }
                else { Write-Output "RESULT FAIL: clamd survived disabling RT" }
            }
        }
    }
}

Write-Output "final state:"
$remain = Show-Clam
if (-not $remain) { Write-Output "  clean" }
Get-Process -Id $p.Id -ErrorAction SilentlyContinue | ForEach-Object { Write-Output ("  app still alive pid=" + $_.Id); Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue }
if ($Phase -eq "rtforeign" -or $Phase -eq "rtrace") { Get-Process clamd -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue }
