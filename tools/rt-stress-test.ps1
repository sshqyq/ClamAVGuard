param(
    [string]$Exe = "C:\Users\sshqy\Doubao\chats\2026-12-10\new-chat-1\ClamAVGUI\bin\ClamAVGuard-x64.exe",
    [int]$Clicks = 5,
    [int]$IntervalMs = 250,
    [int]$BurstFiles = 0,
    [string]$Tag = "rtstress"
)
$ErrorActionPreference = "Continue"
Add-Type @"
using System; using System.Text; using System.Runtime.InteropServices;
public class RTW {
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, uint msg, IntPtr wp, IntPtr lp, uint flags, uint timeout, out IntPtr res);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
  public static IntPtr Find(uint pid, string prefix){
    IntPtr found = IntPtr.Zero;
    EnumWindows((h,l)=>{ uint p; GetWindowThreadProcessId(h, out p); if(p==pid){ var c=new StringBuilder(256); GetClassNameW(h,c,256); if(c.ToString().StartsWith(prefix)){ found=h; return false; } } return true; }, IntPtr.Zero);
    return found;
  }
}
"@

$sand = Join-Path $env:TEMP ("clamrt-" + $Tag)
if (Test-Path $sand) { Remove-Item -LiteralPath $sand -Recurse -Force }
New-Item -ItemType Directory -Path (Join-Path $sand "config") -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $sand "logs") -Force | Out-Null
$watch = Join-Path $sand "watch"
New-Item -ItemType Directory -Path $watch -Force | Out-Null

$shotExe = Join-Path $sand ("ClamAVGuardRT_" + $Tag + ".exe")
Copy-Item -LiteralPath $Exe -Destination $shotExe -Force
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
RTEnabled=1
RTAction=0
RTAutoDevice=0
RTDirs=$watch
"@
Set-Content -Path (Join-Path $sand "config\settings.ini") -Value $ini -Encoding Unicode

Get-Process clamd -ErrorAction SilentlyContinue | Stop-Process -Force

$env:CLAMV_RT_DEBUG = "1"   # 继承给子进程：写 logs\rt-debug.log
$p = Start-Process -FilePath $shotExe -PassThru
$wpid = [uint32]$p.Id
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 80; $i++) { Start-Sleep -Milliseconds 250; $h = [RTW]::Find($wpid, "ClamAVGuardMain_"); if ($h -ne [IntPtr]::Zero) { break } }
if ($h -eq [IntPtr]::Zero) { "主窗口未找到"; exit 1 }
Start-Sleep -Seconds 2

$rc = New-Object RTW+RECT
[RTW]::GetClientRect($h, [ref]$rc) | Out-Null
$cx = [int](1737.0 / 1942.0 * $rc.R)
$cy = [int](972.0 / 1214.0 * $rc.B)
"客户端 {0}x{1}，徽章中心 {2},{3}" -f $rc.R, $rc.B, $cx, $cy

$lp = [IntPtr](($cy -shl 16) -bor $cx)
$maxClamd = 0
$samples = @()

# 载库期间开始连点（这是最容易出并发问题的窗口）
Start-Sleep -Seconds 1
for ($i = 0; $i -lt $Clicks; $i++) {
    [RTW]::SendMessageW($h, 0x0201, [IntPtr]1, $lp) | Out-Null   # WM_LBUTTONDOWN
    [RTW]::SendMessageW($h, 0x0202, [IntPtr]0, $lp) | Out-Null   # WM_LBUTTONUP
    $n = @(Get-Process clamd -ErrorAction SilentlyContinue).Count
    if ($n -gt $maxClamd) { $maxClamd = $n }
    $samples += "click $($i+1): clamd=$n"
    Start-Sleep -Milliseconds $IntervalMs
}

# 采样 60 秒：并发 clamd 数量 + 主窗口是否还能在 2 秒内应答
$dead = $false
if ($BurstFiles -gt 0) {
    # 等"实时防护已启动"真正写进日志（监视线程已创建）再写文件，否则事件发生在启动前会被漏掉
    $logToday = Join-Path $sand ("logs\" + (Get-Date -Format 'yyyy-MM-dd') + ".log")
    for ($i = 0; $i -lt 120; $i++) {
        if ((Test-Path $logToday) -and (@(Select-String -LiteralPath $logToday -Pattern '实时防护已启动' -ErrorAction SilentlyContinue).Count -gt 0)) { break }
        Start-Sleep -Milliseconds 500
    }
    Start-Sleep -Seconds 2
    # 突发写入：验证去抖与队列（同一文件连续改写只应扫一次）
    for ($i = 1; $i -le $BurstFiles; $i++) {
        $f = Join-Path $watch ("burst_{0}_{1}.txt" -f $Tag, $i)
        Set-Content -LiteralPath $f -Value ("hello $i") -Encoding ASCII
        Start-Sleep -Milliseconds 30
    }
    $hot = Join-Path $watch ("hot_{0}.txt" -f $Tag)
    for ($i = 0; $i -lt 6; $i++) {
        Set-Content -LiteralPath $hot -Value ("v$i") -Encoding ASCII
        Start-Sleep -Milliseconds 80
    }
    "突发文件已写入: $BurstFiles 个 + 热文件改写 6 次"
    # ClamAV 官方测试串（不是 EICAR，Windows Defender 不会拦），用来验证命中链路
    $hitFile = Join-Path $watch ("hit_{0}.txt" -f $Tag)
    Set-Content -LiteralPath $hitFile -Value "ClamAV-Test-File" -Encoding ASCII
    "已写入测试命中文件 hit_$Tag.txt"
}
for ($t = 0; $t -lt 120; $t++) {
    Start-Sleep -Milliseconds 500
    $n = @(Get-Process clamd -ErrorAction SilentlyContinue).Count
    if ($n -gt $maxClamd) { $maxClamd = $n }
    $out = [IntPtr]::Zero
    $ok = [RTW]::SendMessageTimeoutW($h, 0x0000, [IntPtr]0, [IntPtr]0, 2, 2000, [ref]$out)
    if ($ok -eq [IntPtr]::Zero) { $dead = $true; break }
    if ($t % 6 -eq 0) { $samples += ("t={0}s clamd={1}" -f ($t/2), $n) }
}

"--- 采样 ---"
$samples | ForEach-Object { $_ }
"并发 clamd 峰值: $maxClamd"
"主窗口是否失联: $dead"
"结束时 clamd 数量: " + (@(Get-Process clamd -ErrorAction SilentlyContinue).Count)
"--- ini ---"
Get-Content (Join-Path $sand "config\settings.ini") | Select-String 'RTEnabled|AutoStart'
"--- clamd 配置 ---"
if (Test-Path (Join-Path $sand "logs\clamd-rt.conf")) { Get-Content (Join-Path $sand "logs\clamd-rt.conf") }
"--- 运行日志尾部 ---"
if (Test-Path (Join-Path $sand "logs")) { Get-ChildItem (Join-Path $sand "logs") -Filter '*.log' | ForEach-Object { "== " + $_.Name; Get-Content $_.FullName -Tail 15 } }
"--- 命中统计 ---"
$mainLog = Join-Path $sand ("logs\" + (Get-Date -Format 'yyyy-MM-dd') + ".log")
if (Test-Path $mainLog) {
    "实时威胁行: " + @(Select-String -LiteralPath $mainLog -Pattern '\[实时\]\[威胁\]' -ErrorAction SilentlyContinue).Count
}
"--- 实时明细统计（需要 CLAMV_RT_DEBUG=1）---"
$dbg = Join-Path $sand "logs\rt-debug.log"
if (Test-Path $dbg) {
    $lines = Get-Content $dbg
    "clean: " + @($lines | Select-String 'clean ').Count
    "HIT  : " + @($lines | Select-String 'HIT ').Count
    "kill : " + @($lines | Select-String 'killed').Count
    "queue-full: " + @($lines | Select-String 'queue full').Count
    "hot 文件被扫次数: " + @($lines | Select-String ([regex]::Escape("hot_$Tag.txt"))).Count
}

Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 800
Get-Process clamd -ErrorAction SilentlyContinue | Stop-Process -Force
"清理完成"
