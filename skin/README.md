# skin —— 界面素材源文件

`build.ps1` / `build-x64.ps1` 会用 `windres` 把这些 PNG 以 `RCDATA` 打进 exe，运行时不读取本目录，删掉也不影响已编译的程序。

| 文件 | 用途 |
| --- | --- |
| `full.png` | 整窗底图（设计稿 1942×1214），运行时按窗口尺寸等比缩放贴图 |
| `titlebar.png` / `panel.png` / `band.png` | 标题栏、面板、色带切片 |
| `tab-active.png` / `tab-normal.png` / `tab-sheen.png` | 页签的选中 / 未选中 / 高光态 |
| `row-normal.png` / `row-down.png` | 目标行按钮的常态与按下态 |
| `big-normal.png` / `big-down.png` / `btn-glow.png` | 主按钮的常态、按下态与悬停白光 |
| `small-normal.png` / `small-down.png` | 次级按钮 |
| `toparea.png` / `art.png` | 顶部信息区与右下插画 |
| `badge-on.png` / `badge-off.png` | 开机自启 + 实时防护合并徽章的两种状态 |
| `lift-*.png` | 六个目标行与徽章的「图标浮起」贴图（放大 10%、边缘羽化） |
| `spinner.png` | 扫描动画的放大镜（由 `tools\make_spinner.ps1` 从 `full.png` 抠出） |
| `arrow-up.png` | 升级动画的箭头 |

- 底图与贴图均为本项目自有素材，随本项目按 MIT 分发；"换肤只换图、改文案只改代码"，两者互不干扰。
- 本目录只保留编译必需的成品贴图，改图过程稿在 `.gitignore` 里被排除（规则为 `/skin/*` 加白名单）。
- 7.1：本次版本未改动任何素材，界面沿用 7.0 的底图与贴图，仅新增的「引擎」「切换历史」窗口用系统原生控件绘制。
