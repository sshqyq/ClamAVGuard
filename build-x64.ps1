# =====================================================================
#  ClamAV Guard 8.2.3 - 64 位（x86_64）编译脚本
#  工具链：w64devkit（GCC 16.x / x86_64-w64-mingw32），解压即用，无需安装
#  用法： powershell -ExecutionPolicy Bypass -File build-x64.ps1
#         自定义工具链位置： build-x64.ps1 -DevKit "D:\Tools\w64devkit"
#         临时指定语言标准： build-x64.ps1 -Std "gnu++98"
#  产物： bin\ClamAVGuard-x64.exe
#  说明： 32 位产物仍由 build.ps1（Dev-Cpp GCC 3.4.2）生成，两套互不影响；
#        编译单元含 src\engine.cpp（7.0 起多引擎切换）。
# =====================================================================
param(
    [string]$DevKit = "C:\Dev-Cpp\w64devkit",
    [string]$Std = ""
)

$ErrorActionPreference = "Continue"

$gpp     = Join-Path $DevKit "bin\g++.exe"
$windres = Join-Path $DevKit "bin\windres.exe"
if (-not (Test-Path $gpp))     { throw "未找到 $gpp（请用 -DevKit 指定 w64devkit 目录）" }
if (-not (Test-Path $windres)) { throw "未找到 $windres" }

$root = Split-Path -Parent $MyInvocation.MyCommand.Definition
Set-Location $root
New-Item -ItemType Directory -Force -Path "bin", "build-x64" | Out-Null

$ver = & $gpp -dumpversion
Write-Host "工具链： $DevKit  (GCC $ver / x86_64-w64-mingw32)"

Write-Host "[1/3] 编译资源 ..."
Push-Location "res"
& $windres --include-dir "$DevKit\include" --include-dir "." -O coff -o "..\build-x64\app.res" "app.rc"
if ($LASTEXITCODE -ne 0) { Pop-Location; throw "windres 失败" }
Pop-Location

Write-Host "[2/3] 编译源文件 ..."
$units = @("main", "scan", "dialogs", "settings", "proc", "util", "skin", "skinui", "rtprotect", "engine")
$objs  = @()
$cflags = @("-m64", "-c", "-O2", "-DUNICODE", "-D_UNICODE", "-fno-strict-aliasing")
if ($Std -ne "") { $cflags += "-std=$Std" }
$failed = @()
foreach ($u in $units) {
    Write-Host "    src\$u.cpp"
    & $gpp @cflags -o "build-x64\$u.o" "src\$u.cpp" 2> "build-x64\$u.err"
    if ($LASTEXITCODE -ne 0) { $failed += $u }
    $objs += "build-x64\$u.o"
}
if ($failed.Count -gt 0) {
    Write-Host ""
    Write-Host "以下单元编译失败： $($failed -join ', ')" -ForegroundColor Red
    foreach ($u in $failed) {
        Write-Host ""
        Write-Host "===== $u.cpp =====" -ForegroundColor Yellow
        Get-Content "build-x64\$u.err" | Select-Object -First 60
    }
    throw "编译失败"
}

Write-Host "[3/3] 链接 ..."
& $gpp -m64 -O2 -mwindows -static -o "bin\ClamAVGuard-x64.exe" @objs "build-x64\app.res" `
    -lkernel32 -luser32 -lgdi32 -lcomdlg32 -lcomctl32 -lshell32 -ladvapi32 -lole32 -luuid -lversion -lws2_32 -liphlpapi
if ($LASTEXITCODE -ne 0) { throw "链接失败" }

Write-Host ""
Write-Host "编译成功： $root\bin\ClamAVGuard-x64.exe"
