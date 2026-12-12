# ClamAV Guard 6.0

[![License: MIT](https://img.shields.io/badge/license-MIT-green.svg)](LICENSE)
[![Platform](https://img.shields.io/badge/platform-Windows%207%2B-blue.svg)](#系统要求)
[![Language](https://img.shields.io/badge/C%2B%2B-98%20%2F%20Win32-lightgrey.svg)](#编译)

一个用纯 C++ / Win32 API 写的 **ClamAV 图形前端**。单文件绿色程序，不依赖 Qt / .NET / 任何运行库，全部界面图形资源编译进 exe，拷走一个文件就能用。

界面采用「**整窗底图 + 代码只绘制文字 + owner-draw 热区**」的架构：整幅界面是一张 1942×1214 的设计稿，程序运行时按窗口尺寸缩放贴图，文字（病毒库信息、状态栏、按钮标题、表格内容）全部由代码实时绘制，交互区域是覆盖在底图上的透明按钮与命中矩形。因此换肤只换图、改文案只改代码，两者互不干扰。

## 界面预览

同一套界面、中英双语（设置里切换，重启生效）：

| 简体中文 | English |
| --- | --- |
| ![主界面（中文）](images/screenshot-main-cn.jpg) | ![主界面（英文）](images/screenshot-main-en.jpg) |

### 选项设置（含界面语言切换）

![选项设置](images/screenshot-settings.jpg)

## 功能

| 模块 | 能力 |
| --- | --- |
| 查杀 | **一键全面查杀**（先扫运行中的进程映像，结束后自动接全盘扫描）、快速扫描（常用用户目录）、全盘扫描、自定义扫描（文件夹 / 多个文件）、内存查杀（枚举进程主映像与已加载 DLL 后交给 clamscan）、随时停止 |
| 病毒库 | 调用 freshclam 在线升级、显示库版本 / 特征条数 / 库时间 / 引擎版本、启动时可自动检查更新 |
| 配置文件 | freshclam.conf 图形化编辑（库目录、升级日志、镜像多行、每日检查次数、重试次数、时间戳 / 详细日志、HTTP 代理），也可直接编辑原文 |
| 威胁处理 | 三档策略（仅报告 / 自动隔离 / 自动删除）；结果清单点条目单独处理（隔离 / 删除 / 忽略），右键可复制路径；威胁详情含签名家族与类型说明 |
| 隔离区 | 独立窗口：原始路径、威胁名、隔离时间，支持恢复、删除、刷新、清空、打开目录 |
| 运行日志 | **逐文件显示引擎扫描结果**（`[OK] / [威胁] / [进程] / [注意]`），内存查杀先列出本次检查的进程与映像路径；日志按天落盘，明细上限 5000 行，超出只提示总量 |
| 设置 | 7 项路径（ClamAV 目录、clamscan、freshclam、库目录、conf、隔离区、日志）可浏览选择并自动探测；递归 `-r`、启发式、PUA、最大单文件、排除目录；威胁策略；托盘；定时扫描；**界面语言（简体中文 / English，重启生效）** |
| 托盘与自启 | 关闭主窗最小化到托盘、托盘快捷菜单；右下角绿勾徽章 = 开机自启开关（写 `HKCU\...\Run`，带 `/tray`） |
| 其他 | 中英双语界面、单实例、DPI 感知、主窗圆角、启动无闪屏（首帧快照）、命令行 `/tray` `/min` `/scan "目录"` |

快捷键：`F5` 快速扫描 · `F6` 更新病毒库 · `Esc` 停止 · `Ctrl+O` 扫描文件 · `Ctrl+S` 选项设置 · `Ctrl+M` 内存查杀。

## 系统要求

- Windows 7 及以上（同时提供 32 位与 64 位两个 exe，任选其一运行；两者版本同为 6.0，共享同一单实例）
- 已安装 [ClamAV for Windows](https://www.clamav.net/downloads)（需要 `clamscan.exe`、`freshclam.exe` 与 `database\`）
- 无需 .NET Framework、无 VC 运行库依赖

程序只调用 ClamAV 的命令行程序完成查杀与升级，本身不含 ClamAV 代码。

## 快速开始

1. 解压/放置 `ClamAVGuard.exe` 到任意可写目录（绿色免安装）。
2. 首次启动会自动探测 ClamAV；探测不到时打开「工具 → 选项设置」手动指定 `clamscan.exe` 所在目录。
3. 「更新 → 病毒库升级配置」可改镜像与代理，保存后点「在线升级」拉取病毒库。
4. 点右侧大按钮「查杀病毒木马」开始全面查杀；结果在「查杀结果」页，逐文件过程在「运行日志」页。
5. 想换英文界面：选项设置 →「界面语言」选 English → 保存 → 重启程序。

## 目录结构

```
ClamAVGuard/
├── src/                    源码（C++98 / Win32 API，无第三方库）
│   ├── app.h               公共声明：设置结构体、威胁项、扫描统计、控件 ID、i18n 宏
│   ├── util.cpp            字符串 / 编码 / 路径 / 时间 / 千分位 / 威胁类型说明
│   ├── settings.cpp        settings.ini 读写、ClamAV 自动探测、freshclam.conf 生成
│   ├── proc.cpp            子进程管道捕获（读线程 + 批量消息投递）
│   ├── scan.cpp            扫描参数拼装、输出解析、威胁处理、隔离区逻辑
│   ├── main.cpp            主窗口、底图绘制、托盘、定时器、日志、命令行
│   ├── dialogs.cpp         选项设置 / freshclam.conf / 隔离区 / 关于 四个窗口
│   └── skin.h / skin.cpp   RCDATA 皮肤资源解码（GDI+ 动态加载）与绘制
├── res/
│   ├── app.rc              图标、清单、版本信息、皮肤 RCDATA 打包
│   ├── app.manifest        ComCtl32 v6 视觉样式 + DPI 感知
│   └── app.ico             多尺寸程序图标（16~256）
├── skin/                   界面底图与贴图源文件（编译时打进 exe，运行时不需要）
├── images/                 README 截图
├── tools/                  资源 / 截图等辅助脚本（可选，不影响编译）
├── build.ps1               32 位构建脚本（PowerShell，自动探测工具链）
├── build-x64.ps1           64 位构建脚本（w64devkit / GCC，产物 ClamAVGuard-x64.exe）
├── ClamAVGUI.dev           Dev-C++ 工程文件
├── CHANGELOG.md
└── LICENSE
```

运行期数据全部落在 **exe 同级目录**（绿色免安装，整目录拷走即可迁移）；若该目录不可写（例如放进 `C:\Program Files`），自动退回 `%APPDATA%\ClamAVGuard\`：

```
<exe 目录>/
├── ClamAVGuard.exe
├── config/settings.ini      程序设置
├── logs/2026-12-11.log      运行日志，按天一个文件
└── quarantine/              index.txt + <编号>.qtn
```

## 编译

### 方式 A：build.ps1（推荐）

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1
# 工具链不在默认位置时：
powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1 -DevCpp "D:\Dev-Cpp"
```

脚本会自动在 `C:\Dev-Cpp`、`C:\Program Files (x86)\Dev-Cpp`、`PATH` 中的 gcc 等位置寻找工具链，然后依次执行：`windres` 编资源 → `gcc -x c++ -c` 逐个编译 `src/*.cpp` → `ld` 链接，产物为 `bin\ClamAVGuard.exe`。

> 为什么不用 `g++`：旧版 Dev-C++（4.9.9.2 / GCC 3.4.2）的 `g++.exe`（内部 `collect2`）在新版 Windows 上会直接崩溃（0xC0000005），所以脚本绕过 `g++`，用 `gcc -c` + `ld` 完成编译链接。

### 方式 A2：build-x64.ps1（64 位）

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\build-x64.ps1
# 工具链不在 C:\Dev-Cpp\w64devkit 时：
powershell -NoProfile -ExecutionPolicy Bypass -File .\build-x64.ps1 -DevKit "D:\Tools\w64devkit"
```

用 [w64devkit](https://github.com/skeeto/w64devkit)（x86_64-w64-mingw32 GCC）编译：`windres` 编资源 → `g++ -m64 -c -O2` 逐单元编译 → `g++ -m64 -mwindows -static` 链接，产物为 `bin\ClamAVGuard-x64.exe`（静态链接 libstdc++/libgcc，不依赖任何 DLL）。两个 exe 版本号相同，可并存；单实例判定会忽略文件名里的 `-x64`，所以先启动哪个就用哪个。

### 方式 B：Dev-C++

双击 `ClamAVGUI.dev`，编译选项已配好 `-DUNICODE -D_UNICODE -mwindows`，链接 `comctl32 comdlg32 shell32 ole32 uuid gdi32 user32 advapi32`。

### 方式 C：现代 MinGW-w64 / MSVC

代码严格按 C++98 编写，新版 g++ 可直接编译：

```bat
windres res\app.rc build\app.res
g++ -O2 -DUNICODE -D_UNICODE -mwindows -o bin\ClamAVGuard.exe ^
    src\util.cpp src\settings.cpp src\proc.cpp src\scan.cpp src\main.cpp src\dialogs.cpp src\skin.cpp ^
    build\app.res -lcomctl32 -lcomdlg32 -lshell32 -lole32 -luuid -lgdi32 -luser32 -ladvapi32
```

产物校验（可复现性参考）：

```powershell
Get-FileHash .\bin\ClamAVGuard.exe -Algorithm SHA256
```

## 实现要点

- **底图缩放**：设计稿 1942×1214，运行时按 `k = W/1942`、`ky = H/1214` 换算，字号与坐标统一走 `DK()/DKY()`，保证 100% / 125% / 150% 缩放下都对得齐。
- **首帧不闪**：`PrewarmUI()` 在 `ShowWindow` 之前把完整界面（含子控件、文字、表格）画进内存位图并留一份快照，第一次 `WM_PAINT` 直接贴图，不会先出底图再补字。
- **热区**：底图上覆盖透明 owner-draw 按钮，绘制时只画文字与图标、不画背景；悬停态由 `WM_MOUSEMOVE` 命中矩形驱动（如扫描按钮悬停时文字下方出现两端渐隐下划线）。
- **主按钮白光**：底图用的是无白光版本，「查杀病毒木马」按钮平时的边缘是干净的；鼠标移入按钮时再叠加 `btn-glow.png`（那圈白色霓虹亮边），移开即撤掉。悬停判定复用每 80ms 一次的光标轮询，不依赖子类化与鼠标消息。
- **标题栏窗口按钮**：最小化 / 关闭两个按钮同样由父窗口自绘。底图里的 `−` / `×` 是"白芯 + 深色描边"，无法直接改色：悬停时先用按钮内部底色把字形区域按纵向渐变抹平，再在同位置画黑色圆头字形（`DrawCapGlyph`），移开恢复原样；纯即时切换，没有动画。
- **行按钮图标浮起**：六个目标行的图标是烘焙在底图里的，没有单独素材。预先生成 `lift-*.png`（图标连同周围一小圈背景放大 10%、边缘羽化、带透明通道，`RCDATA` 内嵌），鼠标停在某一行上时贴着原位叠上去，再在其下缘画一道多层叠加的柔边椭圆投影，形成"图标浮起"的立体感；羽化保证边缘没有方块接缝。行按钮热区（上行顶 435、下行顶 541）比底图行高多出约 10 像素以容纳放大后的图标与投影，文字坐标由 `ROW_TEXT_DY` 补偿；两排图标连同文字整体位于色块垂直居中位置（上下各留 18px）。
- **扫描动画**：扫描期间在右下角插画屏幕上显示一枚放大镜，以镜片圆下端点为圆心公转、自身保持正立。
- **升级动画**：在线升级期间同一位置改为三枚大小不一、上下错落的白色向上箭头，从屏幕下方连续升到屏幕上方并循环；升级结果提示框关闭前动画持续播放，关闭后才停止。动画与底图在整窗离屏位图中一次性合成再贴回，不会与底图刷新抢时间。
- **停止按钮语义**：第二行按任务类型切换——升级时为「中止升级」，其余时间（含升级结果提示框关闭后）为「中止扫描」，英文界面同为 `Stop (Abort update)` / `Stop (Abort scan)`。
- **图形资源全内嵌**：`res\app.rc` 以 `RCDATA` 把底图、面板、按钮、徽章、放大镜打包进 exe，`skin.cpp` 用 GDI+（`LoadLibrary("gdiplus.dll")` + `GetProcAddress`，不链接 `gdiplus.lib`）在内存中解码，运行时不读 `skin\` 目录。
- **i18n**：`app.h` 中 `LANG_ZH / LANG_EN` 与 `LS(zh,en)` / `LSW(zh,en)`，语言存 `settings.ini` 的 `Language`，切换后重启生效；表头列宽、按钮字号随语言自适应（过长英文标题自动缩字号，不截字）。
- **开机自启静默**：`/tray` 启动只挂托盘不建可见窗口；启动后 6 秒内看护窗口可见性，被 Windows「重启后恢复应用」或壳层顶出时自动收回，用户双击托盘唤出后即停止看护；`RegisterApplicationRestart("/tray")` 让系统恢复应用时同样带隐藏参数。

## 已知限制

- 只做按需扫描，没有常驻实时监控；如需实时防护可接 `clamd` + `clamdscan`（扩展点在 `scan.cpp` 的 `BuildScanArgs()`）。
- 非管理员权限下扫描 `C:\Windows\System32\config`、其他用户目录等会 `拒绝访问`，这是系统权限限制；完整全盘请以管理员身份运行。
- 被其他杀软实时防护锁定的文件，ClamAV 返回 `Invalid argument`，属正常现象，日志中会标注。
- 界面按设计稿坐标缩放，窗口宽度小于约 900px 时文字会显拥挤。
- 隔离区是自定义封装（`<编号>.qtn` + `index.txt`），不是标准压缩包，请通过界面恢复。

## 许可

本项目源码与资源以 **MIT License** 发布，详见 [LICENSE](LICENSE)。

第三方说明：

- **ClamAV** 由 Cisco Talos 维护，以 **GPLv2** 分发。本项目仅在独立进程中调用其命令行程序（`clamscan.exe` / `freshclam.exe`），不链接、不修改、不打包其代码或二进制，因此不是 ClamAV 的衍生作品；使用 ClamAV 时请遵守其自身的 GPLv2 条款。
- 界面底图与图标为本项目自有素材，随本项目一并按 MIT 分发。
- `ClamAV` 名称仅用于说明兼容性，不表示与 Cisco / Talos 存在隶属或背书关系。

