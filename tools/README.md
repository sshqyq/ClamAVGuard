# tools —— 辅助脚本

可选脚本，不参与程序编译；仅在重新生成 `skin\spinner.png` 或抓取界面截图时使用。
全部为 Windows PowerShell 脚本，根目录由 `$PSScriptRoot` 自动推导（脚本位于 `tools\`，根目录即其上级），克隆到任意路径都能直接运行。

| 脚本 | 用途 |
| --- | --- |
| `make_spinner.ps1` | 从 `skin\full.png` 大按钮上抠出放大镜，生成扫描动画用的 `skin\spinner.png`（按亮度阈值转半透明） |
| `shot-cn2.ps1` | 抓主窗口截图（`PrintWindow(hwnd, hdc, 2)`，按窗口类名前缀匹配，先 `SetProcessDPIAware`） |
| `shot-settings.ps1` | 向主窗口投递 `WM_COMMAND(2012)` 打开选项设置后抓图 |

注意：

- 抓图需要在**本机交互式桌面**上运行：远程桌面下 `CopyFromScreen` 抓不到本程序窗口，所以统一用 `PrintWindow`。
- 抓图前请先启动 `bin\ClamAVGuard.exe`（脚本按窗口类名前缀 `ClamAVGuardMain` 查找窗口）。
- 修改 `res\*.rc` 或 `skin\*.png` 后需要重新执行 `build.ps1`，新资源才会打进 exe。

## 7.x 引擎功能的核对方式

`engine.*` 相关的自动化在开发期写在仓库根目录（已被 `.gitignore` 的 `/*.ps1` 规则排除），思路留档如下，需要时可在 `tools\` 里重建：

- 打开指定页签：设置环境变量 `CLAMV_SETTINGS_PAGE=5`（0..5）后启动 `ClamAVGuard-x64.exe /main`，再向主窗口投 `WM_COMMAND(2012)`。
- 引擎页按钮 ID：`4300` 列表、`4301` 安装并切换、`4302` 打开包目录、`4303` 重新扫描包、`4304` 检查官方版本、`4305` 切换历史。
- 切换历史窗口按钮 ID：`4351` 回退到此版本、`4352` 打开备份目录、`4353` 刷新、`4354` 关闭。
- 自绘确认框（`ClamAVGuardNotice`）没有子按钮，确认只能向窗口发 `WM_KEYDOWN(VK_RETURN)`；**不要**用跨进程 `SendMessage(LVM_*)` 传结构体指针操作列表，会把进程打崩，改列表请走 UI Automation。
- 核对结果看 `config\engine-state.ini`（`EngineVer` / `PkgName` / `InstalledAt`）、`config\engine-history.tsv` 新增行、`engine-backups\` 是否多出一份，以及 `engine\clamscan.exe --database=<库目录> --cvdcertsdir=<certs> --version` 的输出。
