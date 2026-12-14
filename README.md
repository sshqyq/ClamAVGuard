# ClamAV Guard 7.2

[![License: MIT](https://img.shields.io/badge/license-MIT-green.svg)](LICENSE)
[![Platform](https://img.shields.io/badge/platform-Windows%207%2B-blue.svg)](#系统要求)
[![Language](https://img.shields.io/badge/C%2B%2B-98%20%2F%20Win32-lightgrey.svg)](#编译)

一个用纯 C++ / Win32 API 写的 **ClamAV 图形前端**。单文件绿色程序，不依赖 Qt / .NET / 任何运行库，全部界面图形资源编译进 exe，拷走一个文件就能用。

界面采用「**整窗底图 + 代码只绘制文字 + owner-draw 热区**」的架构：整幅界面是一张 1942×1214 的设计稿，程序运行时按窗口尺寸缩放贴图，文字（病毒库信息、状态栏、按钮标题、表格内容）全部由代码实时绘制，交互区域是覆盖在底图上的透明按钮与命中矩形。因此换肤只换图、改文案只改代码，两者互不干扰。

## 界面预览

同一套界面、中英双语（设置里切换，重启生效）：

| 简体中文 | English |
| --- | --- |
| ![主界面（中文）](images/screenshot-main-cn.png) | ![主界面（英文）](images/screenshot-main-en.png) |

### 选项设置（分五页签）

设置窗口从一长条改成页签式：**程序与目录 / 扫描设置 / 自动化 / 实时防护 / 排除文件**，窗口高度从 940 收到 352，不用再滚动找选项。7.2 起引擎不再放在这里——安装、切换、备份、回退都是"点了就生效"的操作，硬塞在带「保存 / 取消」的配置窗里容易让人误以为切换也要先保存，所以整块拆成了独立的**引擎管理器**（工具菜单进入）。

| 简体中文 | English |
| --- | --- |
| ![选项设置：程序与目录（中文）](images/screenshot-settings-cn.png) | ![选项设置：程序与目录（英文）](images/screenshot-settings-en.png) |
| ![选项设置：自动化与定时内存巡检（中文）](images/screenshot-settings-auto-cn.png) | ![选项设置：自动化与定时内存巡检（英文）](images/screenshot-settings-auto-en.png) |
| ![选项设置：实时防护（中文）](images/screenshot-settings-rt-cn.png) | ![选项设置：实时防护（英文）](images/screenshot-settings-rt-en.png) |

### 引擎管理器（7.0 起，7.2 拆成独立窗口）

「工具 → 引擎管理器 → 引擎包」把 ClamAV 引擎本身纳入管理：把官方压缩包手工丢进 `engine-packages\`，页面上会按版本 / 架构 / 线路 / 大小列出来，选中后「安装并切换」走完解压 → 校验 → 备份 → 替换 → 复验，失败自动回滚到原引擎。当前不在用的架构（例如本机是 x64 时的 arm64 包）直接标「不可用」，底部还能一键检查官方最新版本：

![引擎管理器 · 引擎包子页](images/screenshot-engine-manager-cn.png)

顶部的状态卡常驻显示在用引擎、病毒库、备份份数与占用；下面的「历史」子页是一张表（时间 / 动作 / 从版本 / 到版本 / 架构 / 包名 / 耗时 / 结果 / 说明）。选中任意一行点「回退到此版本」，就能把该行记录的那个旧引擎从 `engine-backups\` 还原回来，同样走四道校验、失败自动回滚：

![引擎管理器 · 备份子页](images/screenshot-engine-backup-cn.png)

每次切换前会自动备份原引擎；选中一份可以「回退到此备份」或「删除选中」（删除进回收站，可恢复），左下角「保留最近 N 份 + 立即清理」把多余的旧备份一次收掉：

![引擎管理器 · 历史子页](images/screenshot-engine-history-cn.png)

### 升级配置与离线更新

「升级配置」窗口分两页：在线升级配置（freshclam 各项）与离线更新（选目录 → 校验 `main.cvd`/`daily.cvd` → 通过后才允许覆盖本地库并让 clamd 重新载入）。

![升级配置：在线](images/screenshot-update-conf-cn.png)

![升级配置：离线更新](images/screenshot-update-offline-cn.png)

### 实时防护命中

打开实时防护后，状态栏显示「防护状态：安全」；文件落盘即被扫描，命中时弹托盘气泡，并在「查杀结果」里追加一行，**来源**列标明是实时监控还是扫描，**处理**列等你自己决定：

![实时防护命中](images/screenshot-rt-hit.png)

## 功能

| 模块 | 能力 |
| --- | --- |
| 查杀 | **一键全面查杀**（先扫运行中的进程映像，结束后自动接全盘扫描）、快速扫描（常用用户目录）、全盘扫描、自定义扫描（文件夹 / 多个文件）、内存查杀（枚举进程主映像与已加载 DLL 后交给 clamscan）、随时停止 |
| **实时防护** | 常驻 `clamd` 监视指定目录（留空则监视桌面 / 下载 / 文档，可多行配置；压缩包默认不展开，可在设置里开启），文件写入落盘后**立即扫描**；命中即弹托盘气泡并追加到「查杀结果」，**来源**列标明「实时监控 / 扫描」；命中策略三档（默认**只提示不处理**，也可自动隔离 / 自动删除），插入 U 盘或移动硬盘可自动纳入监视；左下状态栏显示「防护状态：安全 / 实时防护启动中（不显示命中数量，命中直接进查杀清单）」 |
| 病毒库 | 调用 freshclam 在线升级、显示库版本 / 特征条数 / 库时间 / 引擎版本、启动时可自动检查更新 |
| 配置文件 | freshclam.conf 图形化编辑（库目录、升级日志、镜像多行、每日检查次数、重试次数、时间戳 / 详细日志、HTTP 代理），也可直接编辑原文；另有「离线更新」页签，先验签再覆盖本地库 |
| **引擎管理器** | 「工具 → 引擎管理器」独立窗口（820×536，三个子页）。「引擎包」子页扫描 `engine-packages\` 下的官方压缩包并按**版本 / 架构 / 线路 / 大小**列出，标出不适用本机架构的包；「安装并切换」= 解压到暂存区 → 四道校验（核心文件齐全 / PE 架构与本机一致 / 能报出版本 / 特征数非零）→ 备份原引擎 → 替换 → 复验，任一步失败自动回滚；切换过程有分阶段进度条（不可中途关闭），切换前强制结束扫描与实时防护；**切换历史是一张表**（时间 / 动作 / 从版本 / 到版本 / 架构 / 包名 / 耗时 / 结果 / 说明），选中一行即可「回退到此版本」（从 `engine-backups\` 还原，同样校验、失败回滚）；一键检查官方最新版本（写 `config\engine-update.ini` 缓存）；引擎不支持的选项在界面上直接置灰；上次切换若被强行中断，下次启动会在引擎页给出警示。启动**只读 `config\engine-state.ini` 缓存**，不探测、不启动进程，不影响启动速度 |
| 威胁处理 | 三档策略（仅报告 / 自动隔离 / 自动删除）；结果清单点条目单独处理（忽略 / **排除此文件** / 删除 / 隔离），右键可复制路径；被排除的文件在扫描与实时防护中都不会被送交引擎；威胁详情含签名家族、类型与**发现来源**；处理结果写进运行日志 |
| 隔离区 | 独立窗口：原始路径、威胁名、隔离时间，支持恢复、删除、刷新、清空、打开目录 |
| 运行日志 | **逐文件显示引擎扫描结果**（`[OK] / [威胁] / [进程] / [注意]`），实时防护另记 `[实时][威胁]` 与 `[处理]`（含来源与处置结果）；日志按天落盘，明细上限 5000 行，超出只提示总量 |
| 设置 | **五个页签**：「程序与目录」7 项路径可浏览选择并自动探测；「扫描设置」递归 `-r`、启发式、PUA、最大单文件、排除目录；「排除文件」页签用列表维护要跳过的单个文件（添加文件… / 删除选中 / 清空列表，支持多选）；「自动化」威胁策略、启动检查更新、托盘、定时扫描、界面语言、开机自动启动、定时内存巡检（间隔 + CPU 阈值，需实时防护开启）；「实时防护」开关 / 监视目录 / 命中策略 / U 盘自动监视 / 是否展开压缩包（默认关）；引擎的安装 / 切换 / 备份 / 回退统一在「引擎管理器」里做；排除项存 `config\exclusions.ini`，扫描与实时防护都跳过 |
| 托盘与自启 | 关闭主窗最小化到托盘、托盘快捷菜单；右下角徽章 = **开机自启 + 实时防护合并开关**（两项全开显示绿勾，否则红叉；点击一键全开 / 全关，悬停显示两项状态与点击后果；自启写 `HKCU\...\Run`，不带参数（启动即静默驻留托盘））；同一开关在「设置 → 自动化」页也有勾选项，两处任意改动都会同步 |
| 其他 | 中英双语界面、单实例、DPI 感知、主窗圆角、启动无闪屏（首帧快照）、命令行 `/main`（显示主界面）`/scan "目录"`（默认不带参数 = 只在托盘静默驻留） |

快捷键：`F5` 快速扫描 · `F6` 更新病毒库 · `Esc` 停止 · `Ctrl+O` 扫描文件 · `Ctrl+S` 选项设置 · `Ctrl+M` 内存查杀。

## 系统要求

- Windows 7 及以上（同时提供 32 位与 64 位两个 exe，任选其一运行；两者版本同为 7.2，共享同一单实例）
- ClamAV for Windows 的引擎文件与病毒库：可以放在程序目录 `engine\`（推荐，7.0 起由引擎管理器安装切换），也可以指向任意已安装的 ClamAV 目录（需要 `clamscan.exe`、`freshclam.exe` 与 `database\`；开启实时防护还需要同目录下的 `clamd.exe`）
- 无需 .NET Framework、无 VC 运行库依赖

程序只调用 ClamAV 的命令行程序 / 本地 socket 完成查杀与升级，本身不含 ClamAV 代码。

## 快速开始

1. 解压/放置 `ClamAVGuard.exe` 到任意可写目录（绿色免安装）。
2. 首次启动会自动探测 ClamAV；探测不到时打开「工具 → 选项设置」手动指定 `clamscan.exe` 所在目录。
3. 「更新 → 升级配置」可改镜像与代理，保存后点「在线升级」拉取病毒库；没有网络时可在同一窗口的「离线更新」页先校验 `main.cvd`/`daily.cvd` 再覆盖本地库。
4. 想换引擎版本：把官方 `clamav-<版本>.win.<架构>.zip` 放进 `engine-packages\`，然后「工具 → 引擎管理器 → 引擎包」选包点「安装并切换」。
5. 点右侧大按钮「查杀病毒木马」开始全面查杀；结果在「查杀结果」页，逐文件过程在「运行日志」页。
6. 想换英文界面：选项设置 →「界面语言」选 English → 保存 → 重启程序。
7. 想开实时防护：选项设置 →「实时防护」勾选「启用实时防护」，监视目录留空即监视桌面 / 下载 / 文档 / 临时目录（也可逐行填自己的目录），命中策略默认「仅报告（不做处理）」——发现威胁只提示、记入查杀结果，处置由你在清单里点选。保存后左下状态栏会显示「防护状态：安全」。

## 目录结构

```
ClamAVGuard/
├── src/                    源码（C++98 / Win32 API，无第三方库）
│   ├── app.h               公共声明：设置结构体、威胁项、扫描统计、控件 ID、i18n 宏
│   ├── util.cpp            字符串 / 编码 / 路径 / 时间 / 千分位 / 威胁类型说明
│   ├── settings.cpp        settings.ini 读写、ClamAV 自动探测、freshclam.conf 生成
│   ├── proc.cpp            子进程管道捕获（读线程 + 批量消息投递）
│   ├── scan.cpp            扫描参数拼装、输出解析、威胁处理、隔离区逻辑
│   ├── rtprotect.cpp       实时防护：ReadDirectoryChangesW 监视 + 自带 TCP 客户端直连 clamd
│   ├── engine.cpp          多引擎：架构识别、包解析、能力表、安装切换流水线、切换历史、备份清理、官方版本检查
│   ├── main.cpp            主窗口、底图绘制、托盘、定时器、日志、命令行
│   ├── dialogs.cpp         选项设置 / 升级配置 / 隔离区 / 关于 等窗口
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
├── config/
│   ├── settings.ini         程序设置
│   ├── exclusions.ini       排除清单（文件 / 目录，可手工编辑）
│   ├── freshclam.conf       升级配置（在「升级配置」窗口里编辑）
│   ├── clamd-rt.conf        实时防护运行期生成的 clamd 配置（自动维护）
│   ├── engine-state.ini     在用引擎缓存（启动只读这一份）
│   ├── engine-update.ini    官方最新版本检查结果缓存
│   └── engine-history.tsv   引擎切换历史（TSV，可作台账）
├── engine/                  在用引擎（4 个主程序 + 23 个 DLL，由引擎管理器安装，只放运行时文件）
│   └── .staging/            解压与校验用的暂存区
├── engine-packages/         手工放进去的官方引擎包（clamav-<版本>.win.<架构>.zip）
├── engine-backups/          每次切换前的原引擎备份（版本_架构_时间戳，自动保留最近 3 份）
├── database/                病毒库（main/daily/bytecode，跨引擎共用）
├── certs/clamav.crt         CVD 分离签名的根证书（1.5+ 载库必需）
├── logs/2026-12-14.log      运行日志，按天一个文件
├── quarantine/              index.txt + <编号>.qtn
└── temp/                    临时文件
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

双击 `ClamAVGUI.dev`，编译选项已配好 `-DUNICODE -D_UNICODE -mwindows`，链接 `comctl32 comdlg32 shell32 ole32 uuid gdi32 user32 advapi32 ws2_32 iphlpapi`。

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
- **启动与退出**：设了「启用实时防护」时，`clamd` 也是**启动 10 秒后**才拉起（启动瞬间不和界面抢 CPU / 内存，期间状态栏显示「实时防护启动中」）；完全退出时按「置退出标志 → 关定时器 → 结束 clamscan/freshclam → 停实时防护并杀 clamd（含按端口反查的残留）→ 按父进程兜底清扫」的顺序收干净，被任务管理器强杀则由 Job 对象兜底。
- **默认静默、`/main` 才出界面**：不带参数启动**只创建一个 0 尺寸、屏幕外、永不显示**的宿主窗（托盘图标、定时器、后台消息都挂在它上面），进程里根本不存在主界面窗口对象，所以 `ShowWindow` / `SetWindowPos` / Windows「重启后恢复应用」/ 壳层还原 / 启动优化工具**都没有对象可以显示**；只有 `/main`（或 `/show`、托盘点「显示主界面」）时才 `CreateWindowEx` 建主界面，建完立刻预热首帧 + 整窗真重绘，第一次露面就是完整画面。开机自启项写纯路径（不需要 `/tray`），`/tray` 仍等同于静默。
- **实时防护架构**：`rtprotect.cpp` 用 `ReadDirectoryChangesW` 异步重叠 IO，一个线程同时等最多 16 个监视根的事件，命中路径入队列（上限 256），另一个线程消费。文件写入后先等大小连续两次不变（最多 8×200ms）再扫，避免扫到"半截文件"；`.tmp/.part/.crdownload/~$` 等中间态文件、本程序的日志 / 隔离区 / ClamAV 目录与"排除目录"整段跳过；同一路径 + 大小 + 修改时间做过就不重复扫。
- **自己当 clamd 的客户端**：实时防护需要常驻引擎，程序在 `logs\clamd-rt.conf` 生成一份纯 ASCII 配置（`TCPSocket 3310`）并拉起 `clamd.exe`（无窗口、随程序退出），已有 clamd 在跑则复用。扫描**不用 `clamdscan`**，而是自己开 socket 发 `zINSTREAM\0` + 4 字节大端长度 + 文件数据 + 全零结束符——省掉每个文件 spawn 一次进程，也绕开了本机 `clamdscan.exe` 恒返回 exit=2 的坑。引擎在后台线程启动（载库约 10~15 秒），界面不卡；启动完成前状态栏显示「实时防护启动中」。
- **命中之后**：工作线程只投递 `WM_APP_RT` 事件给主线程，UI 更新、列表追加、日志、托盘气泡（5 秒内合并成「另有 N 项待处理」）全在主线程做，不跨线程碰窗口；策略为「自动隔离 / 自动删除」时由主线程代做处置，并在日志里留 `[处理] 实时监控 <文件> -> 已隔离`。查杀结果表因此变成四列：文件 / 威胁名称 / **来源** / **处理**。
- **引擎切换流水线**：切换在后台线程跑，主窗只收 `WM_APP_ENGPROG` 更新进度条、`WM_APP_ENGDONE` 收结果，UI 不阻塞。流程是「清空 `engine\.staging` → 解压包（优先系统自带 `tar.exe -xf`，退回 PowerShell `Expand-Archive`）→ 定位真正的引擎根目录（官方包常多一层同名目录）→ 四道校验 → 备份 `engine\` 到 `engine-backups\<版本>_<架构>_<时间戳>` → 清空 `engine\` 并写入新文件 → 复验」，校验或复制失败时自动把备份回滚回去，`engine\` 不会停在半新半旧的状态。四道校验里最关键的是**特征数必须非零**——这是唯一能挡住的"能跑但加载不到病毒库"的假成功。
- **架构看 PE 头，不看包名**：包名可以随便改，`PeArchOf()` 直接读解压后 `clamscan.exe` 的 PE 头 Machine 字段判断 x86/x64/arm64，与本机原生架构（`IsWow64Process2`）比对；包列表里不适用本机架构的包会标「不可用·本机 x64」并拒绝安装。
- **启动只读缓存**：引擎状态全部来自 `config\engine-state.ini`，程序启动时**不探测版本、不启动任何进程**，版本号变化时才回写（实测启动到打 `[引擎]` 日志约 0.24 s）。只有切换、点「重新扫描包」或「检查官方版本」时才真正跑引擎。
- **证书目录是硬依赖**：1.5+ 引擎加载带分离签名的 CVD 必须能找到根证书，而"证书恰好躺在 exe 旁边"这层巧合在引擎搬进 `engine\` 之后就不成立了。现在按能力表显式传：`clamscan --cvdcertsdir=<程序目录>\certs`、`clamd`/`freshclam` 配置写 `CVDCertsDirectory`；1.4.x 不支持该选项时全部跳过，否则会 `Unknown option` 直接退出。
- **按能力置灰**：`engine.cpp` 里有一张「选项 → 起始版本」能力表（如 `CVDCertsDirectory 1.5.0`、`ScanArchive 0.103.0`），低版本引擎时对应勾选项置灰、保存时过滤掉，管理器状态卡里直接列出「不适用」项。
- **只装运行时，不留开发文件**：官方 zip 解压出来约 900 MB，其中 `.pdb` / `.lib` / `include` / `UserManual` 占 1.6 GB 以上，程序一个都用不到。7.2 的 `CopyRuntimeFiles()` 按白名单（`.exe` `.dll` `.conf` `.crt` `.md` `.txt` + `COPYING` + `certs\`）复制，装完 `engine\` 只剩 107~128 MB；顺手在切换成功后删掉 `engine\.staging`（以前这里会长期残留几百 MB）。
- **备份按时间戳排序、只留最近 3 份**：备份目录名以版本号开头，7.1 按目录名倒序排会得出「1.4.7 永远比 1.5.5 旧」的错误结论，清理时会把刚做的「上一版本」备份先删掉。7.2 改为按名字尾部的时间戳排序（`EngineBackupDirs`），清理保留最近 N 份（默认 3，可在备份子页改），删除走 `SHFileOperation + FOF_ALLOWUNDO` 进回收站。
- **引擎管理器是独立窗口**：`MgrProc`（类名 `ClamAVGuardEngMgr`，820×536）顶部一张只读状态卡，下面 `WC_TABCONTROL` 三个子页（引擎包 / 备份 / 历史），每页一张表 + 自己那排按钮；`MgrCtl` 按页登记控件、`MgrShowPage` 控制显隐。设置窗因此回到 5 页纯配置，引擎管理器切完引擎会 `PostMessage(WM_APP_ENGCHK)` 让设置窗按新能力重新置灰。

## 已知限制

- 实时防护是「文件落盘后扫描」，不是内核驱动级拦截：恶意文件在被扫到之前已经写进磁盘，也只是发现即报告，不会阻断写入动作本身。要真正做到"写不进去"需要文件系统过滤驱动，本项目不做。
- 实时防护只监视配置的目录（及其子目录）与自动接入的可移动磁盘，不监视注册表、进程内存与网络流量；启动前已存在的旧文件需要另外做一次扫描。
- 常驻 `clamd` 会吃掉约 1 GB 内存（载入 360 万条特征的工作集），介意内存占用的机器请关掉实时防护，只用按需扫描。
- 非管理员权限下扫描 `C:\Windows\System32\config`、其他用户目录等会 `拒绝访问`，这是系统权限限制；完整全盘请以管理员身份运行。
- 被其他杀软实时防护锁定的文件，ClamAV 返回 `Invalid argument`，属正常现象，日志中会标注。
- 界面按设计稿坐标缩放，窗口宽度小于约 900px 时文字会显拥挤。
- 隔离区是自定义封装（`<编号>.qtn` + `index.txt`），不是标准压缩包，请通过界面恢复。
- 换引擎目前只支持官方 zip 手工放 `engine-packages\`，没有内置下载；`engine-backups\` 默认保留最近 3 份，更早的自动进回收站（想留更多可在备份子页把「保留最近 N 份」调大）。
- 引擎切换是一次性替换 `engine\`，不做双引擎并行；切换瞬间正在跑的扫描/实时防护会被强制结束。

## 许可

本项目源码与资源以 **MIT License** 发布，详见 [LICENSE](LICENSE)。

第三方说明：

- **ClamAV** 由 Cisco Talos 维护，以 **GPLv2** 分发。本项目仅在独立进程中调用其命令行程序（`clamscan.exe` / `freshclam.exe`），不链接、不修改、不打包其代码或二进制，因此不是 ClamAV 的衍生作品；使用 ClamAV 时请遵守其自身的 GPLv2 条款。
- 界面底图与图标为本项目自有素材，随本项目一并按 MIT 分发。
- `ClamAV` 名称仅用于说明兼容性，不表示与 Cisco / Talos 存在隶属或背书关系。

