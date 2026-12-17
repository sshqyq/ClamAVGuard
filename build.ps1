# =====================================================================
#  ClamAV Guard 8.2.3 - PowerShell 编译脚本（推荐，产物 bin\ClamAVGuard.exe）
#  适用于 Dev-C++ 4.9.9.2 / GCC 3.4.2 这类老工具链：
#  其 g++ 驱动与 collect2 在新版 Windows 上会崩溃，
#  这里绕过 g++/collect2，直接用 gcc -c 与 ld 完成编译链接。
#  编译单元含 src\engine.cpp（7.0 起多引擎切换）。
#
#  用法： 右键“使用 PowerShell 运行”，或在 PowerShell 中执行
#         powershell -ExecutionPolicy Bypass -File build.ps1
#         自定义工具链位置： build.ps1 -DevCpp "D:\Dev-Cpp"
# =====================================================================
param([string]$DevCpp = "")

$ErrorActionPreference = "Stop"

function Find-DevCpp {
    param([string]$hint)
    $cands = @()
    if ($hint) { $cands += $hint }
    $cands += @(
        "C:\Dev-Cpp",
        "C:\Program Files (x86)\Dev-Cpp",
        "C:\Program Files\Dev-Cpp",
        (Join-Path $env:ProgramFiles "Dev-Cpp"),
        (Join-Path ${env:ProgramFiles(x86)} "Dev-Cpp")
    )
    # PATH 里的 gcc（MinGW / MinGW-w64 / TDM-GCC 安装目录的上一级）
    $gccInPath = Get-Command gcc.exe -ErrorAction SilentlyContinue
    if ($gccInPath) { $cands += (Split-Path -Parent (Split-Path -Parent $gccInPath.Source)) }
    foreach ($c in $cands) {
        if ($c -and (Test-Path (Join-Path $c "bin\gcc.exe")) -and (Test-Path (Join-Path $c "bin\ld.exe"))) { return $c }
    }
    return $null
}

$devcpp = Find-DevCpp $DevCpp
if (-not $devcpp) {
    throw "未找到 Dev-C++ / MinGW 工具链目录（需要 bin\gcc.exe 与 bin\ld.exe）。请用 -DevCpp 指定，例如：build.ps1 -DevCpp `"D:\Dev-Cpp`""
}
$gcclib = Get-ChildItem (Join-Path $devcpp "lib\gcc\*\*") -Directory -ErrorAction SilentlyContinue |
          Where-Object { Test-Path (Join-Path $_.FullName "crtbegin.o") } |
          Select-Object -First 1 -ExpandProperty FullName
if (-not $gcclib) { throw "未找到 GCC 的 crtbegin.o（$devcpp\lib\gcc\...）" }
Write-Host "工具链： $devcpp"
$gcc     = Join-Path $devcpp "bin\gcc.exe"
$windres = Join-Path $devcpp "bin\windres.exe"
$ld      = Join-Path $devcpp "bin\ld.exe"

$root = Split-Path -Parent $MyInvocation.MyCommand.Definition
Set-Location $root
New-Item -ItemType Directory -Force -Path "bin", "build" | Out-Null

Write-Host "[1/3] 编译资源 ..."
Push-Location "res"
& $windres --include-dir "$devcpp\include" --include-dir "." -O coff -o "..\build\app.res" "app.rc"
if ($LASTEXITCODE -ne 0) { Pop-Location; throw "windres 失败" }
Pop-Location

Write-Host "[2/3] 编译源文件 ..."
$units = @("main", "scan", "dialogs", "settings", "proc", "util", "skin", "skinui", "rtprotect", "engine")
$objs = @()
foreach ($u in $units) {
    Write-Host "    src\$u.cpp"
    & $gcc -x c++ -c -O2 -DUNICODE -D_UNICODE -o "build\$u.o" "src\$u.cpp"
    if ($LASTEXITCODE -ne 0) { throw "编译 src\$u.cpp 失败" }
    $objs += "build\$u.o"
}

Write-Host "[3/3] 链接 ..."
& $ld --subsystem windows -o "bin\ClamAVGuard.exe" -e _WinMainCRTStartup `
    "$devcpp\lib\crt2.o" "$gcclib\crtbegin.o" `
    $objs "build\app.res" `
    -L"$devcpp\lib" -L"$gcclib" `
    --start-group -lmingw32 -lmingwex -lgcc -lstdc++ -lmsvcrt `
    -lkernel32 -luser32 -lgdi32 -lcomdlg32 -lcomctl32 -lshell32 -ladvapi32 -lole32 -luuid -lversion -lws2_32 -liphlpapi `
    --end-group "$gcclib\crtend.o"
if ($LASTEXITCODE -ne 0) { throw "链接失败" }

Write-Host ""
Write-Host "编译成功： $root\bin\ClamAVGuard.exe"
