# ClamAV Guard 版本规划与代码风险映射

> 基线版本：**7.3.2**（本地已编译部署，`main` 仍为 7.3.1）
> 采集时间：2026-12-14
> 说明：下面的行号是按 7.3.2 实测得到的，后续每次提交都会漂移，**以函数名为准，行号仅作定位起点**。

---

## 0. 性能基线（真机实测）

| 指标 | 7.3.2 实测 | 8.0 目标 | 结论 |
| --- | --- | --- | --- |
| 冷启动到托盘图标挂载 | 289 ms | ≤ 1500 ms | 已达标，重构时别退化 |
| 空载工作集（静默驻留） | 21.4 MB | ≤ 80 MB | 已达标 |
| 主界面可见（二次调用 `/main`） | 144 ms | ≤ 300 ms | 可见≠首帧画完，8.0 需测"首帧绘制完成" |
| 主界面打开后工作集 | 24.2 MB | ≤ 80 MB | 已达标 |
| 结果表 | 5 列（含发现时间）+ 排序 + 筛选 + 多选 | 按需要再扩列 | 7.5 已落地 |
| 主界面截图 | `docs/baseline-main-7.3.2.png`（1080×675） | 同尺寸逐像素对比 | 重构验收基准 |

7.4.0 复测：冷启动到 `RtStart OK` 15 秒（含 clamd 载库），空载内存 30 MB（含实时防护），连点 20 次无卡死、`RtStop` 收尾 2 秒。

---

## 1. 代码规模与热点分布

| 文件 | 行数 | 职责 | 热点（7.3.2 行号） |
| --- | --- | --- | --- |
| main.cpp | 5823 | 窗口过程、自绘、托盘、威胁列表、徽章、状态栏、启动 | 见下表 |
| dialogs.cpp | 2539 | 设置窗（`SET_PAGES=5` @163）、引擎管理器、历史/隔离区窗口 | `MgrProc` @805、`ShowEngineManagerDialog` @1154 |
| engine.cpp | 1311 | 引擎安装/切换/备份/清理 | `DoSwitch` @876 |
| scan.cpp | 1340 | 扫描任务、结果写入、批量处置 | `StartScan` @229、`StopScan` @691、`g_threats` @14 |
| rtprotect.cpp | 979 | 实时防护（clamd 拉起、目录监视、扫描线程） | `RtClamdEnsure` @347、`RtClamdStop` @528、`RtStart` @766、`RtStop` @858、`RtRestart` @931、`RtBootThread` @940、`RtRestartAsync` @961 |
| settings.cpp | 552 | 配置读写（`settings.ini`） | `LoadSettings` @262、`SaveSettings` @359 |
| util.cpp | 706 | 字符串/路径/文件/日志工具 | — |
| proc.cpp | 391 | 子进程与任务运行态 | `JobRunning` @118 |
| skin.cpp | 673 | 贴图皮肤与自绘资源 | — |
| app.h | 506 | 全局声明、`ThreatItem` @217、`Rt*` API @487 附近 | — |

main.cpp 内部关键锚点：

| 功能 | 位置 |
| --- | --- |
| 威胁列表写入 | `AddThreatRow` @838、`UpdateThreatAction` @855、`RebuildThreatList` @863、`ClearThreats` @815、`GetThreatRowCount` @820 |
| 单条处置 | `ApplyOneThreat` @878、`ShowThreatDialogForRow` @918、`FocusThreatRow` @4524 |
| 列表列宽重算 | @832–835（比例 0.44 / 0.26 / 0.14 硬编码 4 列） |
| 列表创建 | 样式 `LVS_SINGLESEL` @4118；列头定义 @4126–4140 |
| 托盘 | `MakeTintedIcon` @1013、`TrayAdd` @1107、`TrayBalloon` @1141、`TrayCalcState` @1174、`TrayApplyState` @1244、`TrayNotifyThreat` @1285 |
| 窗口过程 | `WndProc` @4561；`WM_COMMAND` @4933、`WM_APP_RT` @5088、`WM_APP_TRAY` @5176、`WM_TIMER` @5205；宿主张窗的转发分支 @5525 起 |
| 徽章 | `CalcBadgeRect` @3469、`CalcBadgeDiscRect` @3480、`HitBadge` @3489、`BadgeDirtyRect` @3501、`DrawAutoBadge` @3512；点击处理 @4659（改配置 @4664、`RtRestartAsync` @4666）、悬停 @4688、右键 @4782 |
| 状态栏 | `SetStatusPart` @522、`RefreshInfoPanel` @528、`SB_SETPARTS`(3 段) @4157 |
| 主窗页签 | 标签 @4101–4103（**自绘热区，不是 `WC_TABCONTROL`**） |
| 日志 | `LogLine` @477、`FlushLogRing` 声明 @378/实现 @1300 附近、宿主灌入 @5499 |

---

## 2. 7.4 — 稳定性

### 2.1 实时防护高频开关后卡在"启动中"（✅ 7.4.0 已修复）

**实锤的根因（gdb 抓栈得到，不是推测）**：
1. `RtStop` 里 `CloseHandle(目录句柄)` 遇到**未完成的同步 `ReadDirectoryChangesW`** 会一直阻塞（栈：`RtStop → CloseHandle → ZwClose`，同时两个 `RtDirThread` 停在 `ZwNotifyChangeDirectoryFileEx`）。桌面被 OneDrive 接管后几乎必现，整条启停链就断在收尾那一步。
2. 重启请求用布尔标记"再来一遍"合并，在"检查完、清零前"到达的请求被永久丢掉。
3. 自愈补枪阈值 20 秒，而冷启动载库要 11~15 秒，常在刚好起来时把防护掐掉重来。

**改法**：`CancelIoEx` 取消挂起读 → 等线程退出 → 再关句柄（线程不退出就保留句柄与上下文，只在主线程关会阻塞的句柄是绝对禁止）；请求改代次计数；自愈改为跳过"启动中/扫描中"、阈值 45 秒。

**验证**：连点 20 次无卡死，`RtStop` 收尾耗时由 20 秒+ 降到 2 秒；冷启动单轮 15 秒完成；关闭后 2 秒内 clamd 退出且不被自愈拉起。

### 2.2 托盘状态一致性

- 代码：`TrayCalcState` @1174、`TrayApplyState` @1244、`WM_TIMER` @5205 内的 1 秒校正与自愈重试。
- 已完成部分：红色优先（待处理威胁显红）、`NIM_MODIFY` 失败重建图标、2 秒后二次刷新、90 秒超时回蓝、自愈重启 ≤2 次。
- 待补风险：自愈与用户手动关闭互相打架（用户刚关，自愈又拉起）；重试日志可能刷屏。
- 验收：频繁开关后颜色与配置一致；关闭后 1 秒内回蓝；日志只留变化行。

### 2.3 默认监视目录在 OneDrive 重定向下失效（✅ 7.4.0 已修复）

- 代码：`rtprotect.cpp` `RtDefaultDirs`、`RtWatchedDirs`。
- 根因：默认目录是 `%USERPROFILE%\Desktop / Downloads / Documents` 硬拼英文名。桌面被 OneDrive 接管后真实路径是 `%USERPROFILE%\OneDrive\桌面`，三个路径都不存在，`RtAddDir` 静默丢弃 → 监视列表为空 → 写桌面文件无 wake 事件。
- 改法：`SHGetKnownFolderPath`（动态取函数 + 自带 GUID，32 位老工具链可用）解析三个已知文件夹，失败回退 OneDrive / 传统路径；打开失败的目录写 `RtDbg`。
- 实测：`RtDefaultDirs -> C:\Users\sshqy\OneDrive\桌面 | C:\Users\sshqy\Downloads | C:\Users\sshqy\Documents`；往 OneDrive 桌面写文件 → 4 秒内 `wake` + `clean`。

### 2.4 扫描 / 防护 / 引擎切换互斥（✅ 7.4.0 已修复）

- 代码：`engine.cpp` `EngineSetSwitching`（新增内存态 `EngineSwitchingNow`）、`scan.cpp` `StartScan`、`rtprotect.cpp` `RtRestartAsync` / `RtKickDeferred`、`main.cpp` `WM_TIMER(wp==1)`。
- 规则：切换引擎时禁止开扫描、禁止启防护；扫描进行中请求开启防护会推迟到扫描结束自动补上。
- 验收：切换中触发扫描得到提示而非半状态；扫描中点开启，扫描不被拖慢、结束后自动转绿。

---

## 3. 7.5 — 查杀闭环（界面增量，底图不动）

### 3.1 前置小重构：行号与数据下标解耦（必须先做）

- 代码：`app.h` `ThreatItem.row` @217 附近、`main.cpp` `AddThreatRow` @838、`UpdateThreatAction` @855、`ApplyOneThreat` @878、`FocusThreatRow` @4524、`scan.cpp` 写入点 @161–162（`push_back` 后立刻 `AddThreatRow`）。
- 风险（最高危）：排序/筛选后列表行号与 `g_threats` 下标失配 → **处置到错误文件**（用户以为隔离了 A，实际删了 B）。另一处隐患是 `push_back` 后 `g_threats` 扩容会让已存的 `row` 与实际行脱钩。
- 改法：列表项 `lParam` 存 `g_threats` 下标；`ThreatItem.row` 废弃；所有"按行取数据"改为"按 lParam 取数据"。
- 验收：1 万条随机排序后，任选一行处置，日志与磁盘上的文件名一致。

### 3.2 结果表加列、排序、多选、筛选

- 代码：列头 @4126–4140、列宽重算 @832–835、样式 `LVS_SINGLESEL` @4118。
- 风险：列宽合计超客户区 → 横向滚动条与末列被切；`LVS_SINGLESEL` 改多选后所有"选中行号"取数点需同步；表头排序需 `ListView_SortItems` + 稳定比较；中文表头被截断。
- 验收：6 列在 1080 宽下无横向滚动；排序 ≤1 s；筛选"只看待处理"正确。

### 3.3 汇总条 / 空态 / 浮动进度条 / 批量处置 / CSV 导出

- 代码：`WndProc` `WM_COMMAND` @4933、`ApplyOneThreat` @878、`RefreshInfoPanel` @528、状态栏 @522。
- 风险：批量处置逐条删除时下标漂移 → 越界或重复处理；处置中刷新列表引发重入；隔离失败未回滚仍显示"已隔离"；进度为估算值卡 99%；CSV 路径含逗号/换行串列、缺 BOM 中文乱码。
- 验收：20 条命中"全选→隔离"一次完成且托盘回绿；导出 CSV 用 Excel 打开中文正常。

---

## 4. 7.6 — 入口归位（已按 7.5.2 发布，仍不改底图）

> 状态：**已完成（版本号按用户要求打成 7.5.2）**。五项全部落地，实测见 CHANGELOG 的 7.5.2 段。

| 条目 | 代码锚点 | 风险 | 落地情况 |
| --- | --- | --- | --- |
| 页签收敛（安全中心单页） | `DrawTabButton`、`LayoutBitmap` 页签热区、`PatchTabBand` | 页签形状来自底图，删控件不够，必须抹掉底图形状 | ✅ 只建 `g_hTab[0]`；运行时用同带干净渐变覆盖 x≈348–966 的页签区 |
| 徽章拆分（只做状态指示） | `HitBadge`、`DrawAutoBadge` 气泡三行、`WM_SETCURSOR` | 点击语义变化（老用户以为"一键关两个"） | ✅ 点击不再切换、光标不再变手形、气泡第三行改为指路 |
| 运行日志移出主界面 | `LogLine`、`g_hSubTab[1]`、`LayoutBitmap`/`Layout` | 静默期缓冲环依赖宿主窗，改漏一处即空白 | ✅ 子页签删除；日志控件保留但常隐；新增「工具 → 查看今日日志」 |
| 状态栏三段化 | `SetStatusPart`、`SB_SETPARTS`、`StatusHoldActive` | 段数变化后仍写 idx=3 → 写进不存在的段 | ✅ 3 段（状态+进度 / 汇总 / 路径）；顺带修好 `RefreshInfoPanel` 因标签控件为 NULL 而整体早退的老问题 |
| 菜单精简 | `kMenuText[5]`、`g_menuHitL/R`、`PopulateMenuAt` 上限 | 删菜单但保留加速键 → 无效命令 | ✅ 五项顶级菜单，隔离区并入「工具」，加速键全部保留有效 |

验收：底图模式与回退模式各截一版；菜单/页签/徽章/日志/状态栏逐项点过；托盘三态未受影响。

---

## 5. 8.0 — 结构 / 治理 / 性能（纯完善，不加功能）

准入规则：**"不做这一项，用户会少一个能力吗？会 → 不进 8.0"**。

### 5.1 结构与状态（8.0.0）

- 现状：`main.cpp` 5823 行，承载窗口过程、自绘、托盘、列表、徽章、状态栏、启动流程；几十个 `g_*` 全局。
- 目标：拆 `core/ ui/ rt/ scan/ engine/`；`AppState` 集中；防护/扫描用状态机表达合法迁移。
- 风险：`static` 函数跨文件重名冲突；`WinMain` 初始化顺序（贴图/皮肤/托盘）被打破；C++98 无 thread-safe statics；无 lambda 导致回调上下文难传递；32 位 GCC 3.4.2 不支持 C++11 语法。
- 验收：同尺寸截图逐像素 diff；4 项基线指标不退化。

### 5.2 配置治理（8.0.0）

- 代码：`settings.cpp` `LoadSettings` @262 / `SaveSettings` @359；`config\settings.ini`、`engine-state.ini`、`engine-history.tsv`。
- 风险：迁移中途失败清空配置（必须先备份再迁移）；原子写 `MoveFileEx` 遇文件占用；32/64 双实例并发覆盖；旧版本读新配置丢字段。
- 验收：旧版/截断/缺字段/未知字段四类样本均能启动且给准确提示。

### 5.3 性能与规模（8.0.1）

- 列表虚拟化 `LVS_OWNERDATA` + `LVN_GETDISPINFO`；扫描 I/O 节流。
- 风险：虚拟模式与现有插入式代码混用导致空白；排序/选中失效；**扫描线程直接调 `AddThreatRow`（跨线程改 UI）在虚拟模式下会放大成崩溃**。
- 验收：1 万条滚动不掉帧；全盘扫描时点击延迟 ≤100 ms。

### 5.4 体验与可观测（8.0.2）

- 首页结论区、任务中心、顶部工具条压缩、暗色、高 DPI、崩溃转储、CI 双构建。
- 风险：`PrewarmUI` 与首帧不同步导致黑闪；dump 目录权限；32 位工具链语法兼容。
- 验收：启动/首帧/内存/滚动四项数字对比表；崩溃可生成 dump。

---

## 6. 跨版本约定与常见坑

1. `src/*.cpp|h` 与 `res/app.rc` 都必须 **UTF-8 无 BOM**。src 带 BOM 会被 GCC 3.4.2 报 `stray '\239'`；`app.rc` 带 BOM 会让老 windres 直接报 `no resources`（7.4 实测，纠正了此前"rc 需要 BOM"的错误结论）。
2. `LS(a) + LS(b)` 非法（指针相加）；拼接用 `LSW()` 或 `std::wstring`。
3. 修改 `SET_PAGES`、`IDC_BTN_*`、`IDM_*` 时，测试脚本与日志引用的索引要同步更新。
4. 跨线程改 UI 是既有隐患，7.5 起逐步改为"投递消息 + 主线程落表"，8.0 虚拟列表前必须完成。
5. 每版开工先跑"三件套回归"：徽章开关压测、扫描中切引擎、托盘三态截图。

---

## 7. 状态跟踪

| 版本 | 条目 | 状态 |
| --- | --- | --- |
| 7.4 | 实时防护高频开关卡死 | ✅ 7.4.0 修复（CancelIoEx + 代次请求 + 自愈阈值） |
| 7.4 | 托盘状态一致性收尾 | ✅ 7.4.0（tooltip 跟随、自愈跳过启动中/扫描中） |
| 7.4 | OneDrive 监视目录 | ✅ 7.4.0（SHGetKnownFolderPath） |
| 7.4 | 扫描/防护/引擎互斥 | ✅ 7.4.0（EngineSwitchingNow + RtKickDeferred） |
| 7.5 | 行号↔数据下标解耦 | ✅ 已完成 |
| 7.5 | 列/排序/多选/筛选 | ✅ 已完成 |
| 7.5 | 汇总条/空态/进度/批量/CSV | ✅ 已完成 |
| 7.6 | 页签收敛、徽章拆分、日志移出、状态栏三段、菜单精简 | ✅ 7.5.2（按用户指定版本号发布） |
| 8.0 | 配置治理：`settings.ini` 原子写 + `.bak`/`.bad` 兜底 | ✅ 7.6.2（第一批） |
| 8.0 | 体验与可观测：启动首帧"先画后显"（无白屏/残留/拖影）+ 首帧耗时日志 | ✅ 7.6.2（第一批） |
| 8.0 | 体验闭环：拖放扫描 | ✖ 7.6.3 实现、7.6.4 按需求撤回（不做） |
| 8.0 | 资源治理：实时防护加载前看 CPU，超过 20% 暂缓、回落后自动拉起 | ✅ 7.6.5 |
| 8.0 | 结构拆分（main.cpp 拆 core/ui/rt/scan/engine + AppState + 状态机） | 未开始 |
| 8.0 | 性能与规模：`LVS_OWNERDATA` 虚拟列表、扫描 I/O 节流、跨线程改 UI 全量改投递 | 未开始 |
| 8.0 | 体验与可观测（余下）：首页结论区、任务中心、顶部工具条压缩、暗色、高 DPI、崩溃转储、CI 双构建 | 未开始 |
