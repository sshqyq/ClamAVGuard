/* main.cpp : 主窗口、界面布局、菜单、托盘、日志、定时器 */
#include "app.h"
#include "skin.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <tlhelp32.h>
#include <deque>

/* ---------------- 定时器 ID（7.8.2：以前散落各处的裸数字，改一处要去三个地方对） ----------------
   挂在宿主窗（g_hHost）上的：
     TMR_MAIN      1s   主循环：状态栏、计划任务、实时防护看门狗
     TMR_RT_DELAY  10s  启动后延时拉起实时防护（只触发一次）
     TMR_MEMSCHED  5s~  定时内存巡检（间隔由设置决定）
   挂在主界面（g_hMain）上的：
     TMR_HOVER     80ms 扫描目标按钮悬停检测
     TMR_ANIM      40ms 升级箭头/流动条动画
     TMR_TABHOVER  -    子页签悬停淡出
     TMR_FIRSTSHOW 900ms 唤出后一次性自检
     TMR_SUMFLUSH  150ms 查杀结果汇总合并刷新（扫描期间节流）
   10 / 14 / 15 / 16 / 17 是"启动即执行一次"的调试入口，见各自注释。 */
#define TMR_MAIN        1
#define TMR_HOVER       2
#define TMR_ANIM        3
#define TMR_TABHOVER    4
#define TMR_DBG_SETTINGS 10
#define TMR_RT_DELAY    11
#define TMR_MEMSCHED    12
#define TMR_FIRSTSHOW   13
#define TMR_DBG_THREATDLG 14
#define TMR_DBG_QUAR    15
#define TMR_DBG_CONF    16
#define TMR_DBG_CSV     17
#define TMR_SUMFLUSH    18
#define TMR_DBG_UPD     19   /* 调试：CLAMV_UPD_NOW 自动跑一次在线升级 */

/* ---------------- 全局 ---------------- */
HWND g_hMain = NULL;
/* 6.5：静默启动时**不创建**主界面，只建一个永不显示的"宿主窗"：
   托盘图标、定时器、后台线程回投的所有消息都挂在它身上。
   主界面只在用户明确要看（/main 参数、托盘点开、二次启动叫出）时才 CreateWindowEx。
   这样"开机自启弹主界面"不是靠拦截，而是根本无窗可弹。 */
HWND g_hHost = NULL;
/* 当前可用的 UI 宿主：主界面已创建时是 g_hMain，否则是 g_hHost。
   scan/proc/rtprotect 里的 PostMessage 目标一律改用它。 */
HWND g_hUi   = NULL;

static void ShutdownApp();          /* 退出清理（可重入保护，见定义处） */
bool EnsureMainWindow();            /* 按需创建主界面：已存在就返回 true */
static UINT g_wmShowMain = 0;       /* 二次启动时"请把主界面叫出来"的广播消息 */
static std::wstring g_clsMain, g_clsHost;
HWND g_hList = NULL;
HWND g_hLog  = NULL;
HWND g_hStatus = NULL;
HWND g_hProgress = NULL;      /* 7.6.8：流动条（创建时带 PBS_MARQUEE，只用于"不确定"状态） */
HWND g_hProgressPct = NULL;   /* 7.6.8：百分比进度条（不带 PBS_MARQUEE，否则 PBM_SETPOS 不生效） */
HINSTANCE g_hInst = NULL;
HFONT g_fUI = NULL;
HFONT g_fBold = NULL;
HFONT g_fBig = NULL;
HFONT g_fMono = NULL;
HFONT g_fLogo = NULL;
HFONT g_fSmall = NULL;

static HWND g_hLblState = NULL;
static HWND g_hLblDb = NULL;
static HWND g_hLblEng = NULL;
static HWND g_hLblSig = NULL;
static HWND g_hLblAction = NULL;
static HWND g_hLblPath = NULL;
static HWND g_hCardTitle = NULL;
static HWND g_hListTitle = NULL;
static HWND g_hLogTitle = NULL;
static HWND g_hBtn[6];
static HWND g_hBig = NULL;      /* 3.0 主查杀按钮 */
static HWND g_hAutoStart = NULL;/* 开机自动启动复选框 */
static HWND g_hTab[3];          /* 3.0 顶部标签页 */

/* 整幅底图模式（效果图当背景，代码只画文字） */
bool   g_uiBmp = false;
double g_k     = 1.0;           /* 设计稿(1942 宽) → 客户区 横向缩放比 */
double g_ky    = 1.0;           /* 设计稿(1214 高) → 客户区 纵向缩放比 */
#define DK(v) ((int)((v) * g_k + 0.5))
#define DKY(v) ((int)((v) * g_ky + 0.5))
static HFONT FontPx(int px, bool bold);
static void  PaintParentUnder(HWND ctl, HDC hdc, const RECT& rc);

/* 整窗离屏缓存：owner-draw 按钮从缓存里取背景，才能做到真透明 */
static HDC     g_cacheDC = NULL;
static HBITMAP g_cacheBmp = NULL;
static int     g_cacheW = 0, g_cacheH = 0;
static void EnsureCache(int W, int H);
static void CacheBlit(HWND ctl, HDC hdc, const RECT& rc);
static void CapBtnRect(int which, RECT* r);

/* 缩放后的底图缓存：整窗效果图只在窗口尺寸变化时做一次高质量缩放，
   之后每帧直接 1:1 贴，省掉每帧几十毫秒的 HighQualityBicubic 计算 */
static HDC     g_bgDC  = NULL;
static HBITMAP g_bgBmp = NULL;
static int     g_bgW = 0, g_bgH = 0;
static void EnsureBgCache(int W, int H);
static HWND g_hSide[6];        /* 左侧导航按钮 */
static int  g_sideSel = 0;     /* 当前选中的导航项（0=查杀病毒） */
static int  g_hdrH = 64;       /* 顶部横幅高度（96dpi 基准） */
static int  g_sideW = 122;     /* 左侧导航宽度（96dpi 基准） */
static HACCEL g_hAccel = NULL;
static HMENU  g_hMenuBar = NULL;   /* 底图模式下自绘菜单条用 */
static HMENU  g_hFilterMenu = NULL;/* 7.6.11：工具菜单里的「查杀结果筛选」子菜单，无结果时置灰 */
static HICON g_hIconBig = NULL;
static HICON g_hIconSmall = NULL;

/* 7.3 托盘图标三态（原色 / 绿 / 红） */
static void TrayApplyState(bool force);
static void TrayNotifyThreat();
static HBRUSH g_bgBrush = NULL;
static HBRUSH g_cardBrush = NULL;
static HPEN   g_borderPen = NULL;
static bool   g_trayAdded = false;
static bool   g_exiting = false;

/* 命令行按 token、忽略大小写地找参数（/x 与 -x 等价）。
   以前用 wcsstr 做子串匹配、而且区分大小写：exe 路径里带 "tray" 会误判，
   手打成 /TRAY 又认不出来 —— 认不出来的参数就落到了"显示主界面"那一侧。 */
static bool CmdLineHasArg(const wchar_t* name)
{
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return false;
    bool hit = false;
    int i;
    for (i = 1; i < argc; i++)
    {
        const wchar_t* a = argv[i];
        if (!a || (a[0] != L'/' && a[0] != L'-')) continue;
        if (_wcsicmp(a + 1, name) == 0) { hit = true; break; }
    }
    LocalFree(argv);
    return hit;
}

/* 6.5 启动语义（fail-safe）：**默认静默**——不创建、不绘制任何窗口，只在托盘驻留；
   只有显式 /main（或 /show）才在启动时把主界面亮出来。
   认不出来的参数、打错的参数、被壳层改写的参数，统统落到"静默"这一侧。 */
static bool CmdLineWantsMain()
{
    return CmdLineHasArg(L"main") || CmdLineHasArg(L"show");
}
static bool   g_userShown = false;   /* 6.5 起仅用于"二次启动叫出"的日志判断 */
static int    g_dpi = 96;
static RECT   g_cardRect;
static std::wstring g_logFile;
static int    g_logChars = 0;
static int    g_lastSchedDate = 0;
static UINT   g_taskbarMsg = 0;

static int S(int v) { return MulDiv(v, g_dpi, 96); }

/* 窗口刚显示的时间点：用于屏蔽“双击启动程序时第二下点穿到窗口上”的误操作 */
static DWORD g_shownTick = 0;

/* ==================================================================
   图标：用像素算法画一个带对勾的盾牌
   ================================================================== */
static double SegDist(double px, double py, double ax, double ay, double bx, double by)
{
    double vx = bx - ax, vy = by - ay;
    double wx = px - ax, wy = py - ay;
    double len2 = vx * vx + vy * vy;
    double t = (len2 > 0) ? (wx * vx + wy * vy) / len2 : 0;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    double dx = px - (ax + t * vx), dy = py - (ay + t * vy);
    return dx * dx + dy * dy;
}

/* 盾牌单像素：输入 0..1 归一化坐标，输出 RGBA */
static void ShieldPx(double fx, double fy, unsigned char& a,
                     unsigned char& r, unsigned char& g, unsigned char& b)
{
    a = 0; r = 0; g = 0; b = 0;

    /* 盾牌轮廓 */
    double top = 0.10, bot = 0.94, mid = 0.46;
    double halfW = 0.36;
    bool inside = false;
    if (fy >= top && fy <= bot)
    {
        double w;
        if (fy <= mid) w = halfW;
        else
        {
            double t = (fy - mid) / (bot - mid);
            w = halfW * (1.0 - t * t);
        }
        double cx = 0.5;
        if (fx >= cx - w && fx <= cx + w)
        {
            /* 顶部两角做一点圆角 */
            if (fy < top + 0.04 && (fx < 0.5 - w + 0.04 || fx > 0.5 + w - 0.04))
            {
                double cxx = (fx < 0.5) ? (0.5 - w + 0.04) : (0.5 + w - 0.04);
                double cyy = top + 0.04;
                double dx = fx - cxx, dy = fy - cyy;
                if (dx * dx + dy * dy > 0.04 * 0.04) inside = false;
                else inside = true;
            }
            else inside = true;
        }
    }
    if (!inside) return;

    /* 垂直渐变蓝 */
    double t = (fy - top) / (bot - top);
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    r = (unsigned char)(30 + (14 - 30) * t);
    g = (unsigned char)(111 + (61 - 111) * t);
    b = (unsigned char)(217 + (138 - 217) * t);
    a = 255;

    /* 白色对勾 */
    double th = 0.045;
    double d1 = SegDist(fx, fy, 0.30, 0.50, 0.45, 0.66);
    double d2 = SegDist(fx, fy, 0.45, 0.66, 0.71, 0.34);
    if (d1 < th * th || d2 < th * th) { r = 255; g = 255; b = 255; }
}

/* 在目标 HDC 上平滑绘制盾牌：3 倍超采样后与背景混合，任意尺寸都清晰 */
static void DrawShieldSmooth(HDC hdc, int x, int y, int size)
{
    if (size <= 0) return;
    const int SS = 3;                    /* 超采样倍数 */
    int n = size;

    HDC mem = CreateCompatibleDC(hdc);
    if (!mem) return;

    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = n;
    bi.bmiHeader.biHeight = -n;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = NULL;
    HBITMAP dib = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!dib || !bits) { DeleteDC(mem); return; }

    /* 先把目标区域内容拷进来，作为混合底 */
    HGDIOBJ old = SelectObject(mem, dib);
    BitBlt(mem, 0, 0, n, n, hdc, x, y, SRCCOPY);

    unsigned char* p = (unsigned char*)bits;
    int sy, sx;
    for (sy = 0; sy < n; sy++)
    {
        for (sx = 0; sx < n; sx++)
        {
            /* 超采样求平均 */
            unsigned int sr = 0, sg = 0, sb = 0, sa = 0, cnt = 0;
            int oy, ox;
            for (oy = 0; oy < SS; oy++)
            {
                for (ox = 0; ox < SS; ox++)
                {
                    double fx = (sx + (ox + 0.5) / SS) / n;
                    double fy = (sy + (oy + 0.5) / SS) / n;
                    unsigned char a, r, g, b;
                    ShieldPx(fx, fy, a, r, g, b);
                    sr += (unsigned int)r * a;
                    sg += (unsigned int)g * a;
                    sb += (unsigned int)b * a;
                    sa += a;
                    cnt++;
                }
            }
            if (!sa) continue;

            int idx = (sy * n + sx) * 4;
            /* 预乘平均 -> 非预乘颜色 */
            double cov = (double)sa / (255.0 * cnt);   /* 0..1 覆盖度 */
            if (cov > 1.0) cov = 1.0;
            int r = (int)(sr / (double)sa);
            int g = (int)(sg / (double)sa);
            int b = (int)(sb / (double)sa);

            int dr = p[idx + 2], dg = p[idx + 1], db = p[idx + 0];
            p[idx + 2] = (unsigned char)(r * cov + dr * (1.0 - cov));
            p[idx + 1] = (unsigned char)(g * cov + dg * (1.0 - cov));
            p[idx + 0] = (unsigned char)(b * cov + db * (1.0 - cov));
        }
    }

    BitBlt(hdc, x, y, n, n, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(dib);
    DeleteDC(mem);
}

static HICON MakeShieldIcon(int n)
{
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = n;
    bi.bmiHeader.biHeight = -n;   /* 自上而下 */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = NULL;
    HDC hdc = GetDC(NULL);
    HBITMAP hColor = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, hdc);
    if (!hColor || !bits) return NULL;

    unsigned char* p = (unsigned char*)bits;
    for (int y = 0; y < n; y++)
    {
        for (int x = 0; x < n; x++)
        {
            double fx = (x + 0.5) / n;
            double fy = (y + 0.5) / n;
            unsigned char a = 0, r = 0, g = 0, b = 0;
            ShieldPx(fx, fy, a, r, g, b);

            int idx = (y * n + x) * 4;
            p[idx + 0] = b;
            p[idx + 1] = g;
            p[idx + 2] = r;
            p[idx + 3] = a;
        }
    }

    HBITMAP hMask = CreateBitmap(n, n, 1, 1, NULL);
    ICONINFO ii;
    ZeroMemory(&ii, sizeof(ii));
    ii.fIcon = TRUE;
    ii.hbmMask = hMask;
    ii.hbmColor = hColor;
    HICON hIcon = CreateIconIndirect(&ii);
    DeleteObject(hColor);
    DeleteObject(hMask);
    return hIcon;
}

/* ==================================================================
   字体
   ================================================================== */
static HFONT MakeFont(const wchar_t* face, int pt, bool bold)
{
    LOGFONTW lf;
    ZeroMemory(&lf, sizeof(lf));
    lf.lfHeight = -MulDiv(pt, g_dpi, 72);
    lf.lfWeight = bold ? FW_BOLD : FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lstrcpynW(lf.lfFaceName, face, 32);
    return CreateFontIndirectW(&lf);
}

static void CreateFonts()
{
    g_fUI   = MakeFont(L"Microsoft YaHei UI", 9, false);
    g_fBold = MakeFont(L"Microsoft YaHei UI", 9, true);
    g_fBig  = MakeFont(L"Microsoft YaHei UI", 17, true);
    g_fMono = MakeFont(L"Consolas", 9, false);
    g_fLogo = MakeFont(L"Microsoft YaHei UI", 19, true);
    g_fSmall = MakeFont(L"Microsoft YaHei UI", 8, false);
    if (!g_fUI)   g_fUI = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (!g_fBold) g_fBold = g_fUI;
    if (!g_fBig)  g_fBig = g_fUI;
    if (!g_fMono) g_fMono = g_fUI;
    if (!g_fLogo) g_fLogo = g_fBig;
    if (!g_fSmall) g_fSmall = g_fUI;
}

/* ==================================================================
   日志
   ================================================================== */
static std::vector<std::wstring> s_logRing;   /* 无界面期间的内存日志（最多 800 行） */

static void LogTrim()
{
    int len = GetWindowTextLengthW(g_hLog);
    if (len <= 0) return;
    std::vector<wchar_t> buf((size_t)len + 1);
    GetWindowTextW(g_hLog, &buf[0], len + 1);
    int keep = 120000;
    if (len <= keep) { g_logChars = len; return; }
    std::wstring tail(&buf[0] + (len - keep), (size_t)keep);
    SendMessageW(g_hLog, WM_SETTEXT, 0, (LPARAM)tail.c_str());
    g_logChars = keep;
}

void LogClear()
{
    if (g_hLog) SendMessageW(g_hLog, WM_SETTEXT, 0, (LPARAM)L"");
    g_logChars = 0;
    s_logRing.clear();
}

/* 6.5：静默启动阶段没有日志控件，日志先写文件、同时留一份在内存环形缓冲里，
   用户第一次打开主界面时再灌进日志框 —— 这样"没窗口时也不丢日志"，
   打开界面还能看到开机以来的记录。 */
static void FlushLogRing(HWND h)
{
    if (!h || !IsWindow(h)) return;
    if (s_logRing.empty()) return;
    SendMessageW(h, WM_SETTEXT, 0, (LPARAM)L"");
    std::wstring all;
    size_t i;
    for (i = 0; i < s_logRing.size(); i++)
    {
        all += s_logRing[i];
        all += L"\r\n";
    }
    SendMessageW(h, WM_SETTEXT, 0, (LPARAM)all.c_str());
    g_logChars = (int)all.size();
    SendMessageW(h, EM_SETSEL, (WPARAM)g_logChars, (LPARAM)g_logChars);
    SendMessageW(h, EM_SCROLLCARET, 0, 0);
}

/* 日志文件按天创建：<日志目录>\2026-12-10.log，跨天自动换文件。
   这里做了两级节流（扫描时每个文件都会记一行日志，不能每行都做全量检查）：
   1) 2 秒内不重复"取日期 + 拼路径 + 查文件是否存在"；
   2) 写盘保持一个文件句柄，攒 64 行或遇到关键行才 FlushFileBuffers。 */
static HANDLE       g_logHandle = INVALID_HANDLE_VALUE;
static std::wstring g_logHandlePath;
static int          g_logDirty = 0;
static DWORD        s_logRotTick = 0;

/* 7.5.2：状态栏第 0 段既显示"状态 · 进度"，也显示"已完成 xx"这类一次性回执。
   回执要留得住：设一个短暂占位时间，这段时间里定时刷新不去覆盖它。 */
static DWORD        g_statusHold = 0;

static void LogFileClose()
{
    if (g_logHandle != INVALID_HANDLE_VALUE)
    {
        FlushFileBuffers(g_logHandle);
        CloseHandle(g_logHandle);
        g_logHandle = INVALID_HANDLE_VALUE;
    }
    g_logHandlePath.clear();
    g_logDirty = 0;
}

static void LogFileAppend(const std::wstring& path, const std::wstring& text, bool forceFlush)
{
    if (path.empty()) return;
    if (g_logHandle != INVALID_HANDLE_VALUE && g_logHandlePath != path) LogFileClose();

    if (g_logHandle == INVALID_HANDLE_VALUE)
    {
        EnsureDirW(DirNameOf(path));
        bool isNew = !FileExistsW(path);
        g_logHandle = CreateFileW(path.c_str(), FILE_APPEND_DATA,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                  OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (g_logHandle == INVALID_HANDLE_VALUE)
        {
            /* 句柄拿不到（被独占/权限不足）就退回一次性追加，日志不丢 */
            AppendTextFileW(path, text);
            return;
        }
        g_logHandlePath = path;
        if (isNew)
        {
            const char bom[3] = { (char)0xEF, (char)0xBB, (char)0xBF };
            DWORD bw = 0;
            WriteFile(g_logHandle, bom, 3, &bw, NULL);
        }
    }

    std::string data = WideToUtf8(text);
    DWORD wrote = 0;
    WriteFile(g_logHandle, data.data(), (DWORD)data.size(), &wrote, NULL);
    g_logDirty++;
    if (forceFlush || g_logDirty >= 64)
    {
        FlushFileBuffers(g_logHandle);
        g_logDirty = 0;
    }
}

static void LogRotateByDay()
{
    if (g_cfg.logDir.empty()) return;
    DWORD now = GetTickCount();
    if (s_logRotTick != 0 && (DWORD)(now - s_logRotTick) < 2000) return;
    s_logRotTick = now;

    std::wstring day = NowString(L"%Y-%m-%d");
    std::wstring f = JoinPath(g_cfg.logDir, day + L".log");
    if (f == g_logFile && !g_logFile.empty()) return;

    /* 换文件：先把旧句柄落盘关掉 */
    LogFileClose();
    bool isNew = !FileExistsW(f);
    g_logFile = f;
    if (isNew)
    {
        LogFileAppend(g_logFile, std::wstring(L"##### ") + APP_NAME + L" " + APP_VER +
                                  L"    " + NowString(L"%Y-%m-%d %H:%M:%S") + L"\r\n", true);
    }
}

/* ------------------------------------------------------------------
   8.2.0：日志落盘独立线程
   ------------------------------------------------------------------
   7.6.7 把"跨线程直接改界面"的问题解决了，但文件写入还留在调用线程
   （多数时候就是 UI 线程）：每行一次 WriteFile，关键行还要 FlushFileBuffers。
   实时防护一命中就是几十条日志，主线程跟着磁盘一起抖。
   现在所有落盘都排到一个专门的写线程：
     · 队列 + 自动事件，没有日志时线程纯等待，不占 CPU；
     · 轮转/建文件/关句柄全在写线程里做，别的线程不碰 g_logFile / g_logHandle；
     · 退出时 LogFileShutdown() 先把队列刷完再关线程，日志不丢。
   ------------------------------------------------------------------ */
struct LogRec { std::wstring s; bool force; };

static CRITICAL_SECTION s_logWcs;
static bool             s_logWcsReady = false;
static std::deque<LogRec> s_logWQ;
static HANDLE           s_logWev = NULL;
static HANDLE           s_logWth = NULL;
static LONG             s_logWstop = 0;
static LONG             s_logRotForce = 0;   /* 请求"重开当天文件并重写文件头" */
#define LOG_WQ_MAX 20000

static DWORD WINAPI LogWriterProc(LPVOID);

static void LogWriterEnsure()
{
    if (s_logWth) return;
    static LONG init = 0;
    if (!s_logWcsReady)
    {
        if (InterlockedCompareExchange(&init, 1, 0) == 0)
        {
            InitializeCriticalSection(&s_logWcs);
            s_logWcsReady = true;
        }
        else
        {
            while (!s_logWcsReady) SwitchToThread();
        }
    }
    if (s_logWev) return;
    s_logWev = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!s_logWev) return;      /* 事件都建不出来：退回同步写（下面有兜底） */
    DWORD tid = 0;
    s_logWth = CreateThread(NULL, 0, LogWriterProc, NULL, 0, &tid);
}

/* 把一行交给写线程；线程没起来就当场写，宁可慢一点也不丢日志 */
static void LogFileQueue(const std::wstring& text, bool force)
{
    LogWriterEnsure();
    if (!s_logWth || !s_logWcsReady)
    {
        LogRotateByDay();
        if (!g_logFile.empty()) LogFileAppend(g_logFile, text, force);
        return;
    }
    EnterCriticalSection(&s_logWcs);
    if (s_logWQ.size() >= LOG_WQ_MAX) s_logWQ.pop_front();     /* 长期不刷就丢最旧的 */
    LogRec r;
    r.s = text;
    r.force = force;
    s_logWQ.push_back(r);
    LeaveCriticalSection(&s_logWcs);
    SetEvent(s_logWev);
}

static DWORD WINAPI LogWriterProc(LPVOID)
{
    for (;;)
    {
        WaitForSingleObject(s_logWev, 500);
        const bool stopping = (InterlockedCompareExchange(&s_logWstop, 0, 0) != 0);

        if (InterlockedExchange(&s_logRotForce, 0))
        {
            LogFileClose();          /* 新会话要重写文件头 */
            s_logRotTick = 0;
        }
        LogRotateByDay();            /* 每条只做一次（内部还有 2 秒节流） */

        for (;;)
        {
            LogRec r;
            bool got = false;
            EnterCriticalSection(&s_logWcs);
            if (!s_logWQ.empty())
            {
                r = s_logWQ.front();
                s_logWQ.pop_front();
                got = true;
            }
            LeaveCriticalSection(&s_logWcs);
            if (!got) break;
            if (!g_logFile.empty()) LogFileAppend(g_logFile, r.s, r.force);
        }
        /* 收尾时前面已经把队列清空了，这里可以直接走 */
        if (stopping) break;
    }
    LogFileClose();
    return 0;
}

/* 退出前调用：请求停止 → 等它把队列写完 → 关句柄 */
static void LogFileShutdown()
{
    if (s_logWth)
    {
        InterlockedExchange(&s_logWstop, 1);
        SetEvent(s_logWev);
        WaitForSingleObject(s_logWth, 3000);
        CloseHandle(s_logWth);
        s_logWth = NULL;
        if (s_logWev) { CloseHandle(s_logWev); s_logWev = NULL; }
        return;
    }
    LogFileClose();                  /* 写线程没起来过（几乎不可能）：同步关 */
}

void LogLineCore(const std::wstring& s)
{
    /* 8.2.0：落盘交给独立的写线程（见下面的 LogFileQueue）。这里只管界面。
       以前每条日志都要在本线程 WriteFile + 偶尔 FlushFileBuffers，
       实时防护连续命中时（一秒几十条）主线程会被磁盘抖动带得一顿一顿。 */
    LogFileQueue(s + L"\r\n", (s.find(L"====") != std::wstring::npos) ||
                              (s.find(L"-----") != std::wstring::npos));

    /* 无界面期间（静默启动、用户还没打开主界面）先攒进环形缓冲 */
    if (!g_hLog)
    {
        if (s_logRing.size() >= 800) s_logRing.erase(s_logRing.begin());
        s_logRing.push_back(s);
        return;
    }

    std::wstring t = s + L"\r\n";
    /* 字符数自己维护，不再每行 WM_GETTEXTLENGTH 把整串数一遍 */
    SendMessageW(g_hLog, EM_SETSEL, (WPARAM)g_logChars, (LPARAM)g_logChars);
    SendMessageW(g_hLog, EM_REPLACESEL, FALSE, (LPARAM)t.c_str());
    if (IsWindowVisible(g_hLog)) SendMessageW(g_hLog, EM_SCROLLCARET, 0, 0);
    g_logChars += (int)s.size() + 2;
    if (g_logChars > 260000) LogTrim();
}

/* ------------------------------------------------------------------
   7.6.7：日志的线程模型
   ------------------------------------------------------------------
   以前 LogLine 是"谁调谁写"：既改 s_logRing（std::vector）、g_logChars，
   又对日志 EDIT 控件 SendMessageW。而 rtprotect.cpp 的目录监视线程、
   engine.cpp 的引擎切换线程也会调它，于是有两个硬伤：
     1) 两个线程同时对同一个 vector 做 push_back，堆被踩坏（随机崩溃/日志乱码）；
     2) 工作线程 SendMessage 等主线程处理，主线程此时若正卡在别的地方，
        轻则界面卡住，重则互相等住。
   现在的分工是：
     · 主线程（g_uiTid）继续独占控件、环形缓冲、日志文件句柄；
     · 工作线程只把行塞进一个带临界区的队列，再 PostMessage 请主线程来取；
     · 取的时候一次最多刷 200 行，队列还有就再投一次，避免一次占住 UI 太久；
     · 窗口已经没了（退出过程中）就直接一次性追加到文件，日志不丢。 */
static CRITICAL_SECTION s_logQcs;
static bool             s_logQcsReady = false;
static std::deque<std::wstring> s_logQ;
static DWORD            g_uiTid = 0;

#define LOG_Q_MAX 4000      /* 主线程长时间不来取时的上限，超了丢最旧的 */

void SetUiThreadId() { g_uiTid = GetCurrentThreadId(); }

bool IsUiThread() { return g_uiTid == 0 || GetCurrentThreadId() == g_uiTid; }

static void LogQEnsure()
{
    if (!s_logQcsReady)
    {
        static LONG init = 0;
        if (InterlockedCompareExchange(&init, 1, 0) == 0)
        {
            InitializeCriticalSection(&s_logQcs);
            s_logQcsReady = true;
        }
        else
        {
            /* 8.2.0：Sleep(0) 只是让出同优先级时间片，可能空转几十万次；SwitchToThread 明确让给其它可运行线程 */
            while (!s_logQcsReady) SwitchToThread();
        }
    }
}

/* 主线程：把队列里的行搬到界面上/文件里（最多 200 行，剩下的再投一次） */
void LogDrainQueue()
{
    if (!s_logQcsReady) return;
    int n = 0;
    for (;;)
    {
        std::wstring line;
        EnterCriticalSection(&s_logQcs);
        if (s_logQ.empty()) { LeaveCriticalSection(&s_logQcs); break; }
        line = s_logQ.front();
        s_logQ.pop_front();
        LeaveCriticalSection(&s_logQcs);
        LogLineCore(line);
        if (++n >= 200) break;
    }
    if (n >= 200)
    {
        EnterCriticalSection(&s_logQcs);
        bool more = !s_logQ.empty();
        LeaveCriticalSection(&s_logQcs);
        if (more && g_hUi) PostMessageW(g_hUi, WM_APP_LOGFLUSH, 0, 0);
    }
}

void LogLine(const std::wstring& s)
{
    if (!IsUiThread())
    {
        LogQEnsure();
        EnterCriticalSection(&s_logQcs);
        if (s_logQ.size() >= LOG_Q_MAX) s_logQ.pop_front();
        s_logQ.push_back(s);
        LeaveCriticalSection(&s_logQcs);

        HWND ui = g_hUi;
        if (ui) PostMessageW(ui, WM_APP_LOGFLUSH, 0, 0);
        /* 窗口已经没了（退出过程中）就只是留在队列里：
           退出路径会先 LogDrainQueue() 再关文件，正常情况不会丢；
           不在这里直接写文件，是为了避免跨线程去读主线程正在改的 g_logFile。 */
        return;
    }
    LogLineCore(s);
}

void LogBeginSession(const std::wstring& title)
{
    EnsureDirW(g_cfg.logDir);
    /* 8.2.0：文件句柄归写线程所有，这里只"请求"它换一份（重开当天文件并重写文件头）。
       以前是在这里直接 LogFileClose + LogRotateByDay，和写线程会抢同一个句柄。 */
    InterlockedExchange(&s_logRotForce, 1);
    LogClear();
    LogLine(LS(L"===== 会话开始 ", L"===== Session started ") + NowString(L"%Y-%m-%d %H:%M:%S") + L" =====");
    LogLine(LS(L"任务：", L"Task: ") + title);
    LogLine(L"------------------------------------------------------------");
}

/* ==================================================================
   状态栏 / 信息面板
   ================================================================== */
void SetStatusPart(int idx, const std::wstring& s)
{
    if (!g_hStatus) return;
    SendMessageW(g_hStatus, SB_SETTEXTW, (WPARAM)idx, (LPARAM)s.c_str());
}

/* 一次性回执（已完成 / 批量完成 / 已导出）：写第 0 段并压住 2.5 秒不被定时刷新覆盖 */
static void SetStatusTransient(const std::wstring& s)
{
    if (!g_hStatus) return;
    SetStatusPart(0, s);
    g_statusHold = GetTickCount() + 2500;
}

/* 定时刷新要覆盖第 0 段时先问一句：回执还在显示期内吗 */
static bool StatusHoldActive()
{
    if (g_statusHold == 0) return false;
    if ((int)(GetTickCount() - g_statusHold) < 0) return true;
    g_statusHold = 0;
    return false;
}

/* 8.0：扫描详情窗口是否正在显示。
   显示时主界面插画上的放大镜停转（数据就在窗口里滚，插画再转只会让人
   以为两处都在动）；窗口收进后台时恢复，插画变成"点我回来"的入口。
   声明放在前面：RunningStatusLine / UiAnimSync 都要看这个开关。 */
static bool g_scanWinShown = false;
static bool g_spinHot = false;      /* 光标是否停在可点击的插画上 */
bool SwForceHot();                  /* 离屏核对用：CLAMV_FORCE_SCANHOT=1 强制显示气泡 */

/* 7.6.8：运行中的状态栏第 0 段文字。
   7.8.3：升级不再写阶段与百分比（那些搬到独立的升级窗口里了），只留通用运行信息。 */
static std::wstring RunningStatusLine()
{
    std::wstring s = std::wstring(LS(L"运行中", L"Working")) + L" · ";
    s += LSW(L"已用时 ", L"Elapsed ") + FormatDuration((GetTickCount() - g_scan.startTick) / 1000);
    /* 8.0：扫描窗口被收进后台时，告诉用户点插画能叫回来 */
    if (!g_scanWinShown && ScanWinIsOpen() && g_scan.mode != 5)
        s += LS(L" · 点击右下插画查看扫描详情", L" - click the illustration for scan details");
    return s;
}

void RefreshInfoPanel()
{
    /* 7.5.2：旧版信息面板的静态控件已经不在（底图模式靠贴图、回退模式靠自绘），
       但这函数同时负责状态栏，所以不能因为标签控件不存在就整体返回。 */
    if (!g_hLblState && !g_hStatus) return;

    if (g_hLblState)
    {
    std::wstring st;
    if (g_scan.running)
    {
        if (g_scan.mode == 5) st = LS(L"● 正在升级病毒库", L"● Updating database");
        else st = LS(L"● 正在扫描", L"● Scanning");
    }
    else st = LS(L"● 待机 / 防护就绪", L"● Idle / protection ready");
    SetWindowTextW(g_hLblState, st.c_str());

    std::wstring db = g_scan.sigs.empty() ? LSW(L"病毒库：未检测到", L"Database: not found") : (LSW(L"病毒库：", L"Database: ") + g_scan.sigs);
    if (g_scan.knownViruses > 0)
        db += LS(L"（特征 ", L" (") + FormatThousands(g_scan.knownViruses) + LS(L" 条）", L" signatures)");
    if (g_hLblDb) SetWindowTextW(g_hLblDb, db.c_str());

    std::wstring eng = g_scan.engine.empty() ? LSW(L"扫描引擎：未检测到", L"Engine: not found") : (LSW(L"扫描引擎：", L"Engine: ") + g_scan.engine);
    if (g_hLblEng) SetWindowTextW(g_hLblEng, eng.c_str());

    std::wstring sig = g_scan.sigDate.empty() ? LSW(L"库文件时间：-", L"Database date: -") : (LSW(L"库文件时间：", L"Database date: ") + DateCn(g_scan.sigDate));
    if (g_hLblSig) SetWindowTextW(g_hLblSig, sig.c_str());

    const wchar_t* act[3] = { LS(L"仅报告", L"Report only"), LS(L"自动隔离", L"Quarantine"), LS(L"自动删除", L"Delete") };
    int a = g_cfg.action;
    if (a < 0 || a > 2) a = 0;
    if (g_hLblAction) SetWindowTextW(g_hLblAction, (LSW(L"威胁处理：", L"Threat action: ") + act[a]).c_str());

    std::wstring p = LSW(L"ClamAV 路径：\r\n", L"ClamAV path:\r\n") + (g_cfg.clamavDir.empty() ? LSW(L"未设置", L"(not set)") : g_cfg.clamavDir);
    if (g_hLblPath) SetWindowTextW(g_hLblPath, p.c_str());
    }

    if (!StatusHoldActive())
    {
        SetStatusPart(0, g_scan.running
            ? RunningStatusLine()
            : (std::wstring(LS(L"就绪", L"Ready")) + L" · " + LSW(L"已扫描文件 ", L"Files scanned ") + WInt(g_scan.scannedFiles) + LS(L" 个", L"")));
    }
    SetStatusPart(2, g_cfg.clamscanPath.empty() ? LS(L"未设置 clamscan.exe", L"clamscan.exe not set") : g_cfg.clamscanPath);
    RefreshThreatSummary();      /* 7.5：汇总段（项数 / 待处理 / 筛选 / 排序） */

    /* 顶栏库信息随之刷新 */
    if (g_hMain)
    {
        if (g_uiBmp)
        {
            /* 底图模式下库信息画在整幅图里，只能整窗重刷；有底图缓存，一帧成本很低 */
            InvalidateRect(g_hMain, NULL, FALSE);
        }
        else
        {
            RECT hr;
            GetClientRect(g_hMain, &hr);
            hr.bottom = S(g_hdrH) + 1;
            InvalidateRect(g_hMain, &hr, FALSE);
        }
    }
}

/* ---------------- 扫描中的旋转放大镜 ----------------
   画在右下角插画里的显示器屏幕上（底图坐标 1592,859）。
   放大镜本身不转：它以镜片圆的下端点为支点，整体绕该点做圆周运动，
   姿态（手柄朝右下）一直保持不变，看起来像拿放大镜在屏幕上画圈查找。 */
static bool s_spinOn = false;
static int  s_spinAngle = 0;

static int SpinDiameter()   /* 放大镜宽度（客户区像素） */
{
    return DK(120);
}
static int SpinOrbit()      /* 绕圈半径 */
{
    return DK(12);
}

static RECT SpinRect()
{
    int cx = DK(1570), cy = DKY(890);
    int dW = SpinDiameter();
    int dH = dW * 9 / 10;                       /* 素材 100x90 */
    int big = (dW > dH) ? dW : dH;
    int half = big + SpinOrbit() + DK(6);       /* 支点在偏心位置，留足余量 */
    RECT r;
    r.left = cx - half;
    r.top  = cy - half;
    r.right = cx + half;
    r.bottom = cy + half;
    return r;
}

/* 8.0：插画上的"点我回来"热区 —— 只在扫描跑着、详情窗口收在后台时生效 */
static bool ScanHotRect(RECT* out)
{
    if (!g_scan.running || g_scan.mode == 5) return false;
    if (g_scanWinShown) return false;
    if (!ScanWinIsOpen()) return false;
    RECT r = SpinRect();
    InflateRect(&r, DK(26), DK(26));
    if (out) *out = r;
    return true;
}

static bool HitScanIllustration(int mx, int my)
{
    RECT r;
    if (!ScanHotRect(&r)) return false;
    POINT p;
    p.x = mx; p.y = my;
    return PtInRect(&r, p) ? true : false;
}

static void DrawScanHotChip(HDC hdc)
{
    if (!g_spinHot && !SwForceHot()) return;
    RECT r;
    if (!ScanHotRect(&r)) return;
    const wchar_t* txt = LS(L"点击查看扫描详情", L"Click for scan details");
    int cx = (r.left + r.right) / 2;
    int hi = DK(42);                        /* 气泡高度 */
    int padx = DK(34);                      /* 左右内边距 */
    /* 按文字实际宽度定气泡宽，避免文字撑出圆角之外 */
    int tw = DK(120);
    {
        HGDIOBJ of0 = SelectObject(hdc, g_fUI);
        SIZE sz;
        sz.cx = 0; sz.cy = 0;
        if (GetTextExtentPoint32W(hdc, txt, lstrlenW(txt), &sz)) tw = sz.cx;
        SelectObject(hdc, of0);
    }
    RECT chip;
    chip.left = cx - (tw / 2 + padx);
    chip.right = cx + (tw / 2 + padx);
    chip.top = r.top - DK(20) - hi;
    chip.bottom = chip.top + hi;
    if (chip.top < DK(60)) { chip.top += DK(150); chip.bottom += DK(150); }
    {
        HBRUSH cb = CreateSolidBrush(RGB(40, 118, 192));
        HPEN cp = CreatePen(PS_SOLID, 1, RGB(28, 92, 158));
        HGDIOBJ ob = SelectObject(hdc, cb);
        HGDIOBJ op = SelectObject(hdc, cp);
        RoundRect(hdc, chip.left, chip.top, chip.right, chip.bottom, hi, hi);
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(cb);
        DeleteObject(cp);
    }
    HGDIOBJ of = SelectObject(hdc, g_fUI);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));
    DrawTextW(hdc, txt, -1, &chip, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, of);
}

static void DrawSpin(HDC hdc)
{
    if (!SkinHas(SKIN_SPINNER)) return;

    int cx = DK(1570), cy = DKY(890);
    int dW = SpinDiameter();
    int dH = dW * 9 / 10;
    int rho = SpinOrbit();

    double th = (double)s_spinAngle * 3.14159265358979 / 180.0;

    /* 支点：镜片圆的下端点，沿半径 rho 绕 (cx,cy) 公转 */
    int px = cx + (int)(rho * cos(th));
    int py = cy + (int)(rho * sin(th));

    /* 素材里镜片下端点在 (0.45, 0.82) 处：把它对准支点，图标本身不旋转 */
    RECT r;
    r.left   = px - (int)(0.45 * dW);
    r.top    = py - (int)(0.82 * dH);
    r.right  = r.left + dW;
    r.bottom = r.top + dH;

    SkinDrawStretch(hdc, SKIN_SPINNER, r);
}

/* ---------------- 升级病毒库中的上浮箭头 ----------------
   和扫描放大镜同一块位置（右下角插画里的显示器屏幕）：
   三个由大到小、上下叠放的向上箭头，各自沿同一循环慢慢上浮并淡出，
   循环错开相位，看起来像数据一层层往上"长"，代替原来的绿色进度条。 */
static bool s_updOn = false;
static int  s_updPhase = 0;

static const int UPD_CYCLE = 64;        /* 一轮 64 帧 × 40ms ≈ 2.6 秒 */

/* 三支箭头的固定参数（客户区像素按设计坐标换算）：
   中间那条从"红/绿徽章下方的屏幕底沿"升起，一路升到屏幕上方。
   尺寸底大顶小、位置左右错开，三层叠出纵深。 */
static const int UPD_W[3]   = { 49, 37, 29 };      /* 设计宽 */
static const int UPD_XOFF[3] = { 0, -16, 15 };     /* 设计横向偏移 */
static const int UPD_YTUB = 1016;                  /* 起点（屏幕底沿偏下） */
static const int UPD_YEND = 837;                   /* 终点（屏幕上方） */

static RECT UpdRect()
{
    int cx = DK(1582);
    int wMax = DK(49);
    int hMax = wMax * 256 / 205;
    RECT r;
    r.left   = cx - DK(16) - wMax / 2 - DK(8);
    r.right  = cx + DK(16) + wMax / 2 + DK(8);
    r.top    = DKY(UPD_YEND) - hMax - DK(10);
    r.bottom = DKY(UPD_YTUB) + hMax / 2 + DK(10);
    return r;
}

static void DrawUpdArrows(HDC hdc)
{
    if (!SkinHas(SKIN_ARROW_UP)) return;

    int cx = DK(1582);
    int y0 = DKY(UPD_YTUB);
    int y1 = DKY(UPD_YEND);

    int i;
    for (i = 0; i < 3; i++)
    {
        /* 相位错开：三支箭头排着队从下往上升，升到顶前淡出、从底部淡入，
           首尾相接所以看不出"跳帧"，也不会闪 */
        int ph = (s_updPhase + i * (UPD_CYCLE / 3)) % UPD_CYCLE;
        double t = (double)ph / (double)UPD_CYCLE;

        double a = 1.0;
        if (t < 0.14) a = t / 0.14;                 /* 淡入 */
        else if (t > 0.82) a = (1.0 - t) / 0.18;    /* 淡出 */
        if (a < 0) a = 0;
        if (a > 1) a = 1;

        int py = y0 + (int)((y1 - y0) * t);
        int w = DK(UPD_W[i]);
        int h = w * 256 / 205;
        int px = cx + DK(UPD_XOFF[i]);

        /* 底图由调用方先画好，这里只叠加箭头，避免整块重贴造成闪 */
        SkinDrawAlpha(hdc, SKIN_ARROW_UP, px, py, w, h, (int)(255.0 * a));
    }
}

/* 动画用的整窗离屏缓冲：底图 + 放大镜/箭头一次画完再贴回窗口，
   任何一次重绘都是原子的一帧，不会出现"先擦后画"的中间态 */
static HDC     s_dbDC = NULL;
static HBITMAP s_dbBmp = NULL;
static int     s_dbW = 0, s_dbH = 0;

static bool EnsureAnimBuf(HDC ref, int w, int h)
{
    if (w <= 0 || h <= 0) return false;
    if (s_dbDC && s_dbBmp && s_dbW == w && s_dbH == h) return true;
    if (s_dbBmp) { DeleteObject(s_dbBmp); s_dbBmp = NULL; }
    if (s_dbDC) { DeleteDC(s_dbDC); s_dbDC = NULL; }
    HDC dc = CreateCompatibleDC(ref);
    HBITMAP bmp = CreateCompatibleBitmap(ref, w, h);
    if (!dc || !bmp)
    {
        if (bmp) DeleteObject(bmp);
        if (dc) DeleteDC(dc);
        return false;
    }
    SelectObject(dc, bmp);
    s_dbDC = dc; s_dbBmp = bmp; s_dbW = w; s_dbH = h;
    return true;
}

static void UpdateHoverByCursor();   /* 前置声明：SetBusy 里要立即重算悬停目标 */
static void HoverForceRescan();      /* 前置声明：布局/状态变化后强制重算悬停 */
static bool RowHoverAllowed(int ctlId);
static bool g_stopActive = false;    /* 是否有可中止的任务（查杀 / 升级病毒库） */
/* 7.6.8：在线升级阶段进度条的状态 */
static bool s_updBarOn = false;      /* 底部进度条正作为升级阶段进度条显示 */
static bool s_updMarquee = false;    /* 进度条正处于"不确定"流动状态（长时间无新输出） */
static bool s_updBarFailed = false;  /* 升级失败：进度条标红 */

void SetUpdateBarFailed(bool failed)
{
    s_updBarFailed = failed;
}

/* 按当前 g_scan.updPct / updText 刷新进度条与底部状态文字。
   由 scan.cpp 在 freshclam 输出推进阶段时（UI 线程）调用，这里只做界面呈现。 */
void RefreshUpdateProgressUi()
{
    /* 注意：任务刚结束、结果提示框还开着时 g_scan.running 已被清掉（OnJobFinished 开头），
       收尾的 100% / 失败标红也要能刷新，所以这里不要求 running，只看 mode==5 且非静默 */
    if (g_scan.mode != 5 || g_silentJob) return;
    if (!g_hProgressPct) return;
    int pct = g_scan.updPct;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;

    /* 有新输出到达：如果此前在流动条状态，先切回百分比条 */
    if (s_updMarquee)
    {
        s_updMarquee = false;
        if (g_hProgress) SendMessageW(g_hProgress, PBM_SETMARQUEE, 0, 0);
        ShowWindow(g_hProgress, SW_HIDE);
        if (s_updBarOn) ShowWindow(g_hProgressPct, SW_SHOW);
    }
    if (s_updBarOn)
    {
        LPARAM clr = (LPARAM)(s_updBarFailed ? RGB(220, 53, 69) : (COLORREF)CLR_DEFAULT);
        SendMessageW(g_hProgressPct, PBM_SETBARCOLOR, 0, clr);
        /* 先定位置再切状态：Win10 主题条在 PBST_ERROR 下对"先切状态再改位置"有时只重画旧宽度，
           反过来（位置落定 → 再设颜色状态）能保证失败时红条按最终位置画满 */
        SendMessageW(g_hProgressPct, PBM_SETPOS, (WPARAM)pct, 0);
        SendMessageW(g_hProgressPct, PBM_SETSTATE, s_updBarFailed ? PBST_ERROR : PBST_NORMAL, 0);
        InvalidateRect(g_hProgressPct, NULL, FALSE);
    }
    if (g_scan.running && !StatusHoldActive())
        SetStatusPart(0, RunningStatusLine());
    if (g_hMain && g_uiBmp)
    {
        /* 底图模式：底部状态文字画在整幅底图里，只重绘底部一条带，避免整窗刷新 */
        RECT rc;
        GetClientRect(g_hMain, &rc);
        RECT band;
        band.left = 0;
        band.right = rc.right;
        band.top = DKY(1085);
        band.bottom = rc.bottom;
        if (band.top < 0) band.top = 0;
        if (band.top < rc.bottom) InvalidateRect(g_hMain, &band, FALSE);
    }
}

/* 在线升级长时间没有新输出（网络慢 / 卡在连接 / 大库下载无刷新）时，
   把进度条切成"不确定"流动条，让人知道程序在等而不是卡死。
   流动条是另一个创建时带 PBS_MARQUEE 的控件：带这个样式的控件不接受 PBM_SETPOS，
   所以百分比条（g_hProgressPct）不能带它，两条各管一种状态、同一位置互斥显示。 */
static void UpdBarSetMarquee()
{
    if (s_updMarquee || !s_updBarOn || !g_hProgress) return;
    s_updMarquee = true;
    if (g_hProgressPct) ShowWindow(g_hProgressPct, SW_HIDE);
    SendMessageW(g_hProgress, PBM_SETMARQUEE, 1, 30);
    ShowWindow(g_hProgress, SW_SHOW);
}

/* 7.6.9a：动画（查杀放大镜 / 升级箭头）的统一切换。
   提示框、确认框打开期间用 s_animHold 把它停掉：主界面 40ms 一帧地重绘时，
   一直盖在上面的模态小窗会跟着"闪"，停留时间越长越明显。 */
static bool s_animHold = false;

bool SwForceHot()
{
    static int on = -1;
    if (on < 0) { wchar_t b[8]; on = (GetEnvironmentVariableW(L"CLAMV_FORCE_SCANHOT", b, 8) > 0) ? 1 : 0; }
    return on == 1;
}

static void UiAnimSync(bool busy)
{
    if (!g_hMain) return;
    bool spinWanted = busy && !s_animHold && g_scan.running && g_scan.mode != 5 && !g_scanWinShown;
    bool updWanted  = busy && !s_animHold && g_scan.running && g_scan.mode == 5;
    bool anyOn = s_spinOn || s_updOn;

    if ((spinWanted || updWanted) && !anyOn)
    {
        s_spinOn = spinWanted;
        s_updOn = updWanted;
        s_spinAngle = 0;
        s_updPhase = 0;
        SetTimer(g_hMain, 3, 40, NULL);
    }
    else if (!spinWanted && !updWanted && anyOn)
    {
        s_spinOn = false;
        s_updOn = false;
        KillTimer(g_hMain, 3);
        RECT sr = SpinRect();
        RECT ur2 = UpdRect();
        UnionRect(&sr, &sr, &ur2);
        InflateRect(&sr, 2, 2);
        InvalidateRect(g_hMain, &sr, FALSE);
    }
    else if (anyOn && (s_spinOn != spinWanted || s_updOn != updWanted))
    {
        s_spinOn = spinWanted;
        s_updOn = updWanted;
        RECT sr = SpinRect();
        RECT ur3 = UpdRect();
        UnionRect(&sr, &sr, &ur3);
        InflateRect(&sr, 2, 2);
        InvalidateRect(g_hMain, &sr, FALSE);
    }
}

/* 提示框/确认框打开期间暂停动画，关闭后按当前任务状态恢复 */
static void UiAnimHold(bool on)
{
    if (s_animHold == on) return;
    s_animHold = on;
    UiAnimSync(g_scan.running);
}

void SetBusy(bool busy)
{
    g_stopActive = busy;
    /* 7.8.3：升级的中止搬到独立的升级窗口里了，主界面的「停止」只管查杀。
       所以升级期间这个按钮直接置灰，不再变成"停止（中止升级）"。 */
    bool updBusy = (busy && g_scan.mode == 5);
    int i;
    for (i = 0; i < 5; i++) if (g_hBtn[i]) EnableWindow(g_hBtn[i], !busy);
    if (g_hBtn[5]) EnableWindow(g_hBtn[5], busy && !updBusy);
    if (g_hBtn[5])
    {
        const wchar_t* stopText = LS(L"停止（中止扫描）", L"Stop (Abort scan)");
        SetWindowTextW(g_hBtn[5], stopText);
        InvalidateRect(g_hBtn[5], NULL, FALSE);
    }
    /* 任务开始/结束时"停止"行的悬停资格随之变化：光标正停在该行上时立刻补/收效果 */
    if (g_hMain) { HoverForceRescan(); UpdateHoverByCursor(); }
    if (g_hBig) EnableWindow(g_hBig, !busy);
    /* 7.8.3：升级进度已经不在主界面画了（独立窗口里），这里一律不显示底部进度条；
       查杀任务仍是原来的样子（右下角插画上的旋转放大镜）。 */
    bool updBar = false;
    (void)updBusy;
    if (!updBar)
    {
        s_updBarOn = false;
        s_updMarquee = false;
        s_updBarFailed = false;
    }
    if (g_hProgressPct || g_hProgress)
    {
        if (updBar)
        {
            /* 7.8.3：主界面不再显示升级进度条（dead branch，保留结构便于回退） */
            s_updBarOn = true;
        }
        else
        {
            s_updBarOn = false;
            s_updMarquee = false;
            s_updBarFailed = false;
            if (g_hProgressPct) ShowWindow(g_hProgressPct, SW_HIDE);
            if (g_hProgress)
            {
                ShowWindow(g_hProgress, SW_HIDE);
                SendMessageW(g_hProgress, PBM_SETMARQUEE, 0, (LPARAM)30);
            }
        }
    }

    if (g_hMain) UiAnimSync(busy);

    HMENU m = GetMenu(g_hMain);
    if (m)
    {
        UINT f1 = MF_BYCOMMAND | (busy ? MF_GRAYED : MF_ENABLED);
        UINT f2 = MF_BYCOMMAND | ((busy && !updBusy) ? MF_ENABLED : MF_GRAYED);
        EnableMenuItem(m, IDM_SCAN_QUICK, f1);
        EnableMenuItem(m, IDM_SCAN_FULL, f1);
        EnableMenuItem(m, IDM_SCAN_FOLDER, f1);
        EnableMenuItem(m, IDM_SCAN_FILE, f1);
        EnableMenuItem(m, IDM_UPD_NOW, f1);
        EnableMenuItem(m, IDM_SCAN_STOP, f2);
        DrawMenuBar(g_hMain);
    }
    RefreshInfoPanel();
}

/* ==================================================================
   威胁列表
   ================================================================== */
/* ==================================================================
   威胁列表（7.5：行号与数据下标解耦 + 五列 + 排序 / 筛选 / 批量）
   ==================================================================
   关键约束：g_threats 的下标是"数据身份"，ListView 的行号只是"当前显示顺序"。
   一旦支持排序和筛选，两者就不再相等——所以列表项的 lParam 一律存数据下标，
   所有"按行取数据"的地方必须走 ThreatDataIndex()。这是 7.5 最要紧的一条，
   弄反了会变成"用户点 A、实际处置了 B"。
   ================================================================== */
#ifndef LVM_SORTITEMSEX
#define LVM_SORTITEMSEX (LVM_FIRST + 81)   /* 旧头文件缺失；值必须与 SDK 一致，否则排序静默失效 */
#endif

static int  g_threatFilter = 0;   /* 0=全部 1=只看待处理 2=只看已处理 */
static int  g_sortCol = -1;       /* -1=按发现顺序 0=文件 1=威胁 2=来源 3=时间 4=处理 */
static int  g_sortAsc = 1;
static bool g_threatBatch = false;/* 批量处置进行中：抑制逐条刷新，最后统一重建 */
static bool s_sortPending = false;/* 7.6.7：扫描/批量期间挂起的排序，收尾时补一次 */
static bool s_listRebuild = false;/* 8.2.0：整表重建中，逐行插入阶段不做排序/滚动 */

static HWND g_hSumInfo  = NULL;
static HWND g_hFltBtn   = NULL;
static HWND g_hTreatBtn = NULL;
static HWND g_hEmpty    = NULL;

static void RebuildThreatListInt();
static void ApplyThreatSort();
/* g_subSel 定义在本函数之后：用一个小探针隔开声明顺序 */
static bool EmptyHintAllowed();

static bool ThreatPending(const ThreatItem& t) { return t.action.empty(); }

static bool ThreatMatchFilter(const ThreatItem& t)
{
    if (g_threatFilter == 1) return ThreatPending(t);
    if (g_threatFilter == 2) return !ThreatPending(t);
    return true;
}

void ClearThreats()
{
    g_threatOverflow = 0;      /* 7.8.2：溢出计数跟着结果一起清 */
    if (g_hList) SendMessageW(g_hList, LVM_DELETEALLITEMS, 0, 0);
    RefreshThreatSummary();
}

int GetThreatRowCount()
{
    if (!g_hList) return 0;
    return (int)SendMessageW(g_hList, LVM_GETITEMCOUNT, 0, 0);
}

/* 列表行 -> g_threats 下标；取不到（行已变、数据已清）返回 -1 */
int ThreatDataIndex(int lvRow)
{
    if (!g_hList || lvRow < 0) return -1;
    LVITEMW it;
    ZeroMemory(&it, sizeof(it));
    it.mask = LVIF_PARAM;
    it.iItem = lvRow;
    if (!SendMessageW(g_hList, LVM_GETITEMW, 0, (LPARAM)&it)) return -1;
    int idx = (int)it.lParam;
    if (idx < 0 || idx >= (int)g_threats.size()) return -1;
    return idx;
}

/* 数据下标 -> 列表行；当前筛选下不显示时返回 -1 */
static int ListRowOfThreat(int dataIndex)
{
    if (!g_hList) return -1;
    int n = GetThreatRowCount();
    int r;
    for (r = 0; r < n; r++)
        if (ThreatDataIndex(r) == dataIndex) return r;
    return -1;
}

static void SetColumnWidths()
{
    if (!g_hList) return;
    RECT rc;
    GetClientRect(g_hList, &rc);
    int w = rc.right - rc.left;
    if (w < S(120)) return;
    /* 5 列：文件 / 威胁名称 / 来源 / 发现时间 / 处理 */
    int w0 = (int)(w * 0.34);
    int w1 = (int)(w * 0.21);
    int w2 = (int)(w * 0.10);
    int w3 = (int)(w * 0.13);
    int w4 = w - w0 - w1 - w2 - w3 - S(4);
    if (w4 < S(70)) { w4 = S(70); w1 = w - w0 - w2 - w3 - w4 - S(4); if (w1 < S(90)) w1 = S(90); }
    SendMessageW(g_hList, LVM_SETCOLUMNWIDTH, 0, (LPARAM)w0);
    SendMessageW(g_hList, LVM_SETCOLUMNWIDTH, 1, (LPARAM)w1);
    SendMessageW(g_hList, LVM_SETCOLUMNWIDTH, 2, (LPARAM)w2);
    SendMessageW(g_hList, LVM_SETCOLUMNWIDTH, 3, (LPARAM)w3);
    SendMessageW(g_hList, LVM_SETCOLUMNWIDTH, 4, (LPARAM)w4);
}

static int CALLBACK ThreatSortProc(LPARAM l1, LPARAM l2, LPARAM)
{
    int i1 = (int)l1, i2 = (int)l2;
    if (i1 < 0 || i1 >= (int)g_threats.size()) return 0;
    if (i2 < 0 || i2 >= (int)g_threats.size()) return 0;
    const ThreatItem& a = g_threats[i1];
    const ThreatItem& b = g_threats[i2];
    const std::wstring* pa = &a.file;
    const std::wstring* pb = &b.file;
    if (g_sortCol == 1)      { pa = &a.name;    pb = &b.name; }
    else if (g_sortCol == 2) { pa = &a.src;     pb = &b.src; }
    else if (g_sortCol == 3) { pa = &a.foundAt; pb = &b.foundAt; }
    else if (g_sortCol == 4) { pa = &a.action;  pb = &b.action; }
    int c = _wcsicmp(pa->c_str(), pb->c_str());
    if (c == 0) c = (i1 < i2) ? -1 : ((i1 > i2) ? 1 : 0);   /* 同值按下标定序，避免抖动 */
    return g_sortAsc ? c : -c;
}

static void ApplyThreatSort()
{
    if (!g_hList || g_sortCol < 0) return;
    SendMessageW(g_hList, LVM_SORTITEMSEX, 0, (LPARAM)ThreatSortProc);
}

void AddThreatRow(const ThreatItem& t, int dataIndex)
{
    if (!g_hList) return;
    if (!ThreatMatchFilter(t)) { RefreshThreatSummary(); return; }   /* 当前筛选下不显示 */
    LVITEMW it;
    ZeroMemory(&it, sizeof(it));
    it.mask = LVIF_TEXT | LVIF_PARAM;
    it.iItem = GetThreatRowCount();
    it.iSubItem = 0;
    it.pszText = (LPWSTR)t.file.c_str();
    it.lParam = (LPARAM)dataIndex;              /* 数据身份，不是行号 */
    int row = (int)SendMessageW(g_hList, LVM_INSERTITEMW, 0, (LPARAM)&it);
    if (row < 0) return;
    ListView_SetItemText(g_hList, row, 1, (LPWSTR)t.name.c_str());
    std::wstring src = t.src.empty() ? std::wstring(LS(L"扫描", L"Scan")) : t.src;
    ListView_SetItemText(g_hList, row, 2, (LPWSTR)src.c_str());
    ListView_SetItemText(g_hList, row, 3, (LPWSTR)t.foundAt.c_str());
    ListView_SetItemText(g_hList, row, 4, (LPWSTR)(t.action.empty()
        ? LS(L"待处理", L"Pending") : t.action.c_str()));
    if (g_sortCol >= 0)
    {
        /* 7.6.7：扫描/批量进行中不逐条重排 —— N 条命中就是 N 次全表排序
           （SendMessage 的 LVM_SORTITEMSEX，O(n^2 log n)），界面会卡死。
           先挂起，等收尾时统一排一次。 */
        if (g_threatBatch || g_scan.running || s_listRebuild) s_sortPending = true;
        else ApplyThreatSort();
    }
    else if (!g_threatBatch && !g_scan.running && !s_listRebuild)
        SendMessageW(g_hList, LVM_ENSUREVISIBLE, (WPARAM)row, FALSE);
    RefreshThreatSummary();
}

void UpdateThreatAction(int dataIndex, const std::wstring& action)
{
    if (!g_hList) return;
    if (g_threatBatch) return;                  /* 批量：最后统一重建，别逐条刷 */
    int r = ListRowOfThreat(dataIndex);
    if (r >= 0)
    {
        ListView_SetItemText(g_hList, r, 4, (LPWSTR)action.c_str());
        /* 正在按"只看待处理"看的人，处理完这一条就应该让它消失 */
        if (g_threatFilter != 0)
        {
            int idx = ThreatDataIndex(r);
            if (idx >= 0 && !ThreatMatchFilter(g_threats[idx]))
                SendMessageW(g_hList, LVM_DELETEITEM, (WPARAM)r, 0);
        }
        RefreshThreatSummary();
    }
    else RebuildThreatListInt();
}

/* 6.5：静默启动期间实时监控已经抓到的威胁只进了 g_threats，没有列表可写；
   主界面一建好就把它们按原顺序补进查杀列表（来源列仍然是"实时监控"）。
   7.5：同时作为筛选/排序变化后的统一重建入口。 */
/* 7.8.2：汇总刷新的节流状态（定义必须早于 RebuildThreatListInt 使用） */
static bool      s_sumPending = false;
static bool      s_sumRebuild = false;
static UINT_PTR  s_sumTimer   = 0;

static void RebuildThreatListInt()
{
    if (!g_hList) return;
    s_sumRebuild = true;                        /* 7.8.2：重建期间汇总只记账，最后刷一次 */
    /* 8.2.0：整表重建期间关掉重绘并一次性告知总行数。
       以前是"边删边插边刷"，N 条记录就有 N 次重画 + N 次滚动条重算，
       上百条命中时能明显看出列表在抖。现在冻结重绘、预先分配行数，收尾只刷一屏。
       同理，排序也挂起：以前每一行插入都可能触发一次全表 LVM_SORTITEMSEX。 */
    SendMessageW(g_hList, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_hList, LVM_DELETEALLITEMS, 0, 0);
    SendMessageW(g_hList, LVM_SETITEMCOUNT, (WPARAM)g_threats.size(), 0);
    bool sortWasPending = s_sortPending;
    s_listRebuild = true;                       /* 让 AddThreatRow 别逐条排 */
    size_t i;
    for (i = 0; i < g_threats.size(); i++)
        AddThreatRow(g_threats[i], (int)i);
    s_listRebuild = false;
    s_sortPending = sortWasPending;
    /* 插完统一排一次（原来是每插一行就可能排一次） */
    if (g_sortCol >= 0 && !g_threatBatch && !g_scan.running) ApplyThreatSort();
    SendMessageW(g_hList, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_hList, NULL, TRUE);
    s_sumRebuild = false;
    FlushThreatSummary();
}

void RebuildThreatList() { RebuildThreatListInt(); }

/* 7.6.7：把扫描/批量期间挂起的"整表排序"补上（列表为空时也无害） */
void ApplyPendingThreatSort()
{
    if (!s_sortPending) return;
    s_sortPending = false;
    if (g_sortCol >= 0) ApplyThreatSort();
}

/* 7.6.7：批量处置（一键隔离 / 多选 / 自动处置）的外壳。
   期间 AddThreatRow / UpdateThreatAction 都不做逐条刷新与逐条 EnsureVisible，
   结束后统一重建一次 —— 以前 N 条威胁就是 N 次整表刷新 + N 次 O(n) 行查找。 */
void BeginThreatBatch() { g_threatBatch = true; }

void EndThreatBatch()
{
    g_threatBatch = false;
    RebuildThreatListInt();
    ApplyPendingThreatSort();
}

/* 汇总条 + 空态提示（7.5） */
static void RefreshThreatSummaryCore()
{
    int total = (int)g_threats.size();
    int pending = 0;
    size_t i;
    for (i = 0; i < g_threats.size(); i++)
        if (ThreatPending(g_threats[i])) pending++;

    /* 7.6.11：没有结果时筛选无从谈起。顺手把筛选复位成「全部」，
       否则会出现「按钮已置灰、却停在只看待处理」这种出不来的死状态 */
    if (total == 0 && g_threatFilter != 0) g_threatFilter = 0;

    std::wstring s;
    if (g_scan.running && g_scan.mode != 5)
        s = LS(L"扫描中 · 已扫描 ", L"Scanning - files ")
            + WInt(g_scan.scannedFiles) + LS(L" 个 · 命中 ", L" - found ") + WInt(total);
    else
        s = LSW(L"共 ", L"Total ") + WInt(total) + LSW(L" 项 · 待处理 ", L" - pending ") + WInt(pending);

    /* 汇总：底图模式看不到状态栏，所以同时写一个标签控件；状态栏那一段给非底图模式留着 */
    std::wstring sum = LSW(L"共 ", L"Total ") + WInt(total) +
                       LSW(L" 项 · 待处理 ", L" - pending ") + WInt(pending);
    /* 7.8.2：结果表有软上限，溢出部分只计数；不写出来等于"悄悄少了几百条" */
    if (g_threatOverflow > 0)
        sum += LSW(L" · 另有 ", L" - plus ") + WInt(g_threatOverflow) +
               LSW(L" 项超出显示上限", L" over the display limit");
    if (g_threatFilter != 0)
        sum += LSW(L" · 已隐藏 ", L" - hidden ") +
               WInt(total - (int)SendMessageW(g_hList, LVM_GETITEMCOUNT, 0, 0));
    if (g_hSumInfo) SetWindowTextW(g_hSumInfo, sum.c_str());

    const wchar_t* fl[3] = { LS(L"全部", L"All"), LS(L"待处理", L"Pending"), LS(L"已处理", L"Handled") };
    if (g_threatFilter < 0 || g_threatFilter > 2) g_threatFilter = 0;
    s += LSW(L" · 筛选：", L" - filter: ") + fl[g_threatFilter];
    if (g_sortCol >= 0 && g_sortCol <= 4)
    {
        const wchar_t* cn[5] = { LS(L"文件", L"File"), LS(L"威胁", L"Threat"), LS(L"来源", L"Source"),
                                 LS(L"时间", L"Time"), LS(L"处理", L"Action") };
        s += LSW(L" · 排序：", L" - sort: ") + cn[g_sortCol] + (g_sortAsc ? L" ↑" : L" ↓");
    }
    SetStatusPart(1, s);

    if (g_hFltBtn)
    {
        SetWindowTextW(g_hFltBtn, (LSW(L"筛选：", L"Filter: ") + fl[g_threatFilter]).c_str());
        /* 7.6.11：没有任何结果时筛选按钮置灰（自绘按钮按 ODS_DISABLED 画灰底灰字） */
        EnableWindow(g_hFltBtn, total > 0);
    }
    if (g_hTreatBtn)
    {
        std::wstring tb = LSW(L"一键隔离待处理", L"Quarantine pending");
        if (pending > 0) tb += L" (" + WInt(pending) + L")";
        SetWindowTextW(g_hTreatBtn, tb.c_str());
        EnableWindow(g_hTreatBtn, pending > 0);
    }
    if (g_hEmpty)
    {
        /* 只看"有没有可显示项"：子页签状态由 EmptyHintAllowed() 另外管 */
        bool show = (GetThreatRowCount() == 0) && !g_scan.running && EmptyHintAllowed();
        if (show)
        {
            /* 两种空态用不同文案：真没结果 vs 被筛选挡住了 */
            SetWindowTextW(g_hEmpty, g_threats.empty()
                ? LS(L"还没有查杀结果 · 点上方「我的电脑」开始全盘扫描",
                     L"No results yet - click \"My Computer\" to start a full scan")
                : LS(L"当前筛选下没有可显示项 · 把「筛选」切回「全部」即可看到所有结果",
                     L"Nothing matches the current filter - switch the filter back to All"));
        }
        /* 位置直接跟着列表控件的实际矩形走，不再依赖两套布局函数的推算 */
        if (show && g_hList && IsWindowVisible(g_hList))
        {
            RECT lr;
            GetWindowRect(g_hList, &lr);
            MapWindowPoints(NULL, GetParent(g_hEmpty), (POINT*)&lr, 2);
            int hh = S(40);
            int top = lr.top + ((lr.bottom - lr.top) / 2) - (hh / 2);
            MoveWindow(g_hEmpty, lr.left + S(2), top, (lr.right - lr.left) - S(4), hh, TRUE);
        }
        ShowWindow(g_hEmpty, show ? SW_SHOW : SW_HIDE);
        if (show)
        {
            SetWindowPos(g_hEmpty, HWND_TOP, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            InvalidateRect(g_hEmpty, NULL, TRUE);
            UpdateWindow(g_hEmpty);
        }
    }
}

/* 7.8.2：汇总刷新节流。
   扫描/批量处置期间每加一行都会重拼一遍字符串、改两三次控件文本，
   上千行命中时这些刷新本身就成了卡顿源。这里合并成 150ms 一次，
   收尾时由 FlushThreatSummary 补最后一帧（数字保证是最终值）。 */
void FlushThreatSummary()
{
    s_sumPending = false;
    if (s_sumTimer) { KillTimer(g_hMain, TMR_SUMFLUSH); s_sumTimer = 0; }
    RefreshThreatSummaryCore();
}

void RefreshThreatSummary()
{
    if (!g_hMain || s_sumRebuild || g_threatBatch || g_scan.running)
    {
        if (!g_hMain) { RefreshThreatSummaryCore(); return; }
        s_sumPending = true;
        if (!s_sumTimer) s_sumTimer = SetTimer(g_hMain, TMR_SUMFLUSH, 150, NULL);
        return;
    }
    FlushThreatSummary();
}

/* 7.8.2：结果表软上限。全盘扫描碰到大量样本（或用户扫一整个恶意样本目录）时，
   g_threats / 列表行数以前是无界的，内存和每次汇总的成本都跟着命中数线性涨。
   超过上限只累计计数，由汇总条写明"另有 N 项超出显示上限"。 */
#define kThreatMax 20000
int g_threatOverflow = 0;

bool AddThreatItem(const ThreatItem& t, int* outIndex)
{
    if (outIndex) *outIndex = -1;
    if ((int)g_threats.size() >= kThreatMax)
    {
        g_threatOverflow++;
        if (g_threatOverflow == 1 || g_threatOverflow % 500 == 0)
            LogLine(LSW(L"[注意] 查杀结果已达显示上限 ", L"[Note] result list reached its display limit ")
                    + WInt(kThreatMax) + LSW(L" 条，另有 ", L" rows; extra ")
                    + WInt(g_threatOverflow) + LSW(L" 项只计数不再列入（可用「导出 CSV」前的清理或分目录扫描缩小范围）",
                                                   L" findings are counted only"));
        RefreshThreatSummary();
        return false;
    }
    g_threats.push_back(t);
    int idx = (int)g_threats.size() - 1;
    AddThreatRow(g_threats[idx], idx);
    if (outIndex) *outIndex = idx;
    return true;
}

int ThreatOverflowCount() { return g_threatOverflow; }
static void ApplyOneThreat(HWND h, int idx, int act)
{
    if (idx < 0 || idx >= (int)g_threats.size()) return;
    std::wstring f = g_threats[idx].file;
    std::wstring out;
    if (act == 1)
    {
        std::wstring err;
        if (QuarantineFile(f, g_threats[idx].name, err)) out = LS(L"已隔离", L"Quarantined");
        else out = LSW(L"隔离失败：", L"Quarantine failed: ") + err;
    }
    else if (act == 2)
    {
        if (DeleteFileW(f.c_str())) out = LS(L"已删除", L"Deleted");
        else out = LSW(L"删除失败：", L"Delete failed: ") + Win32ErrText(GetLastError());
    }
    else if (act == 3)
    {
        /* 排除此文件：写进 settings.ini 的 ExcludeFiles，扫描与实时防护都会跳过它 */
        bool dup = false;
        for (size_t i = 0; i < g_cfg.excludeFiles.size(); i++)
            if (_wcsicmp(g_cfg.excludeFiles[i].c_str(), f.c_str()) == 0) { dup = true; break; }
        if (!dup) g_cfg.excludeFiles.push_back(f);
        SaveSettings();
        out = dup ? LS(L"已排除（此前已存在）", L"Excluded (already listed)")
                  : LS(L"已排除", L"Excluded");
    }
    else out = LS(L"未处理", L"Ignored");

    g_threats[idx].action = out;
    UpdateThreatAction(idx, out);
    LogLine(LS(L"[处理] ", L"[Action] ") +
            (g_threats[idx].src.empty() ? std::wstring(LS(L"扫描 ", L"Scan ")) : (g_threats[idx].src + L" ")) +
            f + L" -> " + out);
    if (g_threatBatch) return;                /* 批量：最后统一刷新一次，别逐条重画 */
    if (g_hStatus) SetStatusTransient(LSW(L"已完成 ", L"Done: ") + out);
    InvalidateRect(h, NULL, FALSE);
    TrayApplyState(false);      /* 7.3：处置完一条，若已无待处理项就回到绿色 */
}

/* 收集列表里所有选中项的数据下标（7.5：多选批量） */
static void CollectSelectedThreats(std::vector<int>& out)
{
    out.clear();
    if (!g_hList) return;
    int r = -1;
    for (;;)
    {
        r = (int)SendMessageW(g_hList, LVM_GETNEXTITEM, (WPARAM)r, LVNI_SELECTED);
        if (r < 0) break;
        int idx = ThreatDataIndex(r);
        if (idx >= 0) out.push_back(idx);
    }
}

/* 批量处置：按数据下标逐条走同一条处理路径，最后统一重建列表 */
static void ApplyBatchThreats(HWND h, const std::vector<int>& idxs, int act)
{
    if (idxs.empty()) return;
    BeginThreatBatch();
    QuarantineBatchBegin();          /* 7.6.7：隔离索引只落盘一次 */
    size_t i;
    for (i = 0; i < idxs.size(); i++)
        ApplyOneThreat(h, idxs[i], act);
    QuarantineBatchEnd();
    EndThreatBatch();
    std::wstring what = (act == 1) ? LS(L"隔离", L"quarantine")
                     : ((act == 2) ? LS(L"删除", L"delete") : LS(L"忽略", L"ignore"));
    LogLine(LS(L"[批量] 已对 ", L"[Batch] ") + WInt((int)idxs.size()) + LS(L" 项执行：", L" items: ") + what);
    SetStatusTransient(LSW(L"批量完成 ", L"Batch: ") + what + L" " + WInt((int)idxs.size()));
    InvalidateRect(h, NULL, FALSE);
    RefreshInfoPanel();
    TrayApplyState(false);
}

/* 一键处置：把所有待处理项一次性隔离（7.5 汇总条右侧的按钮） */
static void TreatAllPending(HWND h)
{
    std::vector<int> idxs;
    size_t i;
    for (i = 0; i < g_threats.size(); i++)
        if (ThreatPending(g_threats[i])) idxs.push_back((int)i);
    if (idxs.empty())
    {
        ShowNotice(h, LS(L"没有待处理项", L"Nothing pending"),
                   LS(L"查杀结果里已经没有待处理的威胁了。", L"No pending threats left in the results."), false);
        return;
    }
    std::wstring body = LSW(L"将隔离 ", L"Quarantine ") + WInt((int)idxs.size()) +
                        LS(L" 个待处理文件。\r\n\r\n", L" pending files.\r\n\r\n")
                        + LS(L"· 文件会被移动到隔离区，可以随时还原\r\n"
                             L"· 正在被占用的文件会隔离失败并保留在列表里\r\n"
                             L"· 病毒库、排除清单都不受影响",
                             L"· files are moved to quarantine and can be restored\r\n"
                             L"· locked files fail and stay in the list\r\n"
                             L"· the database and exclusions are untouched");
    if (!ShowConfirm(h, LS(L"一键处置", L"Handle all pending"), body,
                     LS(L"全部隔离", L"Quarantine all"), LS(L"取消", L"Cancel")))
        return;
    ApplyBatchThreats(h, idxs, 1);
}

/* 点清单某一条 -> 弹出该文件的处理对话框（隔离 / 删除 / 忽略 / 排除此文件） */
static void ShowThreatDialogForIndex(HWND h, int idx)
{
    int row = idx;
    if (row < 0 || row >= (int)g_threats.size()) return;
    std::wstring body = LS(L"威胁名称：", L"Threat: ") + g_threats[row].name +
                        LS(L"\n特征家族：", L"\nFamily: ") + ThreatFamily(g_threats[row].name) +
                        LS(L"\n病毒类型：", L"\nType: ") + ThreatKindCn(g_threats[row].name) +
                        LS(L"\n发现来源：", L"\nSource: ") +
                        (g_threats[row].src.empty() ? std::wstring(LS(L"扫描", L"Scan")) : g_threats[row].src) +
                        LS(L"\n发现时间：", L"\nFound: ") +
                        (g_threats[row].foundAt.empty() ? std::wstring(LS(L"未知", L"unknown")) : g_threats[row].foundAt) +
                        LS(L"\n\n文件路径：", L"\n\nFile: ") + g_threats[row].file +
                        LS(L"\n\n当前状态：", L"\n\nStatus: ") +
                        (g_threats[row].action.empty() ? LSW(L"待处理", L"Pending")
                                                       : g_threats[row].action);
    int act = AskThreatAction(h, body);
    if (act == 1 || act == 2 || act == 3) ApplyOneThreat(h, row, act);
}

/* CSV 导出（7.5）：UTF-8 带 BOM，Excel 直接双击不乱码 */
void ExportThreatsCsv(HWND owner)
{
    if (g_threats.empty())
    {
        ShowNotice(owner, LS(L"没有可导出的结果", L"Nothing to export"),
                   LS(L"查杀结果为空，先跑一次扫描。", L"The result list is empty. Run a scan first."), false);
        return;
    }
    wchar_t path[MAX_PATH];
    ZeroMemory(path, sizeof(path));
    _snwprintf(path, MAX_PATH - 1, L"ClamAVGuard-结果-%s.csv", NowString(L"%Y%m%d-%H%M%S").c_str());
    path[MAX_PATH - 1] = 0;

    /* 调试开关：CLAMV_CSV_TEST=<全路径> 直接写这个文件，跳过另存为对话框（离屏核对 CSV 用） */
    bool csvAuto = false;
    {
        wchar_t dbg[MAX_PATH];
        DWORD n = GetEnvironmentVariableW(L"CLAMV_CSV_TEST", dbg, MAX_PATH);
        if (n > 0 && n < MAX_PATH) { lstrcpynW(path, dbg, MAX_PATH); csvAuto = true; }
    }

    if (!csvAuto)
    {
        OPENFILENAMEW ofn;
        ZeroMemory(&ofn, sizeof(ofn));
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = owner;
        ofn.lpstrFilter = L"CSV (逗号分隔)(*.csv)\0*.csv\0所有文件(*.*)\0*.*\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrDefExt = L"csv";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetSaveFileNameW(&ofn)) return;
    }

    std::wstring csv;
    csv += LS(L"文件,威胁名称,来源,发现时间,处理\r\n", L"File,Threat name,Source,Found,Action\r\n");
    size_t i;
    for (i = 0; i < g_threats.size(); i++)
    {
        const ThreatItem& t = g_threats[i];
        std::wstring a = ThreatPending(t) ? std::wstring(LS(L"待处理", L"Pending")) : t.action;
        std::wstring src = t.src.empty() ? std::wstring(LS(L"扫描", L"Scan")) : t.src;
        const std::wstring* cells[5] = { &t.file, &t.name, &src, &t.foundAt, &a };
        for (int c = 0; c < 5; c++)
        {
            std::wstring v = *cells[c];
            /* 逗号/引号/换行一律放进引号里，内部引号翻倍，换行换成空格 */
            std::wstring q;
            for (size_t k = 0; k < v.size(); k++)
            {
                wchar_t ch = v[k];
                if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
                if (ch == L'"') { q += L'"'; q += L'"'; }
                else q += ch;
            }
            csv += L"\"";
            csv += q;
            csv += L"\"";
            if (c < 4) csv += L",";
        }
        csv += L"\r\n";
    }
    if (WriteTextFileW(path, csv))
    {
        LogLine(LS(L"[导出] 查杀结果已导出 ", L"[Export] results exported to ") + std::wstring(path));
        SetStatusTransient(LSW(L"已导出 ", L"Exported ") + WInt((int)g_threats.size()) + LS(L" 项", L" items"));
        ShowNotice(owner, LS(L"导出完成", L"Export finished"),
                   LSW(L"已导出 ", L"Exported ") + WInt((int)g_threats.size()) + LS(L" 项到：\r\n", L" items to:\r\n") + std::wstring(path),
                   false);
    }
    else
        ShowNotice(owner, LS(L"导出失败", L"Export failed"),
                   LSW(L"无法写入：", L"Cannot write: ") + path + L"\r\n" + Win32ErrText(GetLastError()), true);
}

/* ==================================================================
   菜单
   ================================================================== */
static void BuildMenu(HWND h)
{
    HMENU mb = CreateMenu();

    HMENU mFile = CreatePopupMenu();
    AppendMenuW(mFile, MF_STRING, IDM_SCAN_FILE, LS(L"扫描文件(&F)…\tCtrl+O", L"&Scan File...\tCtrl+O"));
    AppendMenuW(mFile, MF_STRING, IDM_EXPORT_CSV, LS(L"导出查杀结果为 CSV(&E)…", L"&Export results to CSV..."));
    AppendMenuW(mFile, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mFile, MF_STRING, IDM_EXIT, LS(L"退出(&X)", L"E&xit"));
    AppendMenuW(mb, MF_POPUP | MF_STRING, (UINT_PTR)mFile, LS(L"文件(&F)", L"&File"));

    HMENU mFilter = CreatePopupMenu();
    AppendMenuW(mFilter, MF_STRING, IDM_FLT_ALL, LS(L"全部结果", L"All results"));
    AppendMenuW(mFilter, MF_STRING, IDM_FLT_PENDING, LS(L"只看待处理", L"Pending only"));
    AppendMenuW(mFilter, MF_STRING, IDM_FLT_DONE, LS(L"只看已处理", L"Handled only"));
    g_hFilterMenu = mFilter;

    HMENU mScan = CreatePopupMenu();
    AppendMenuW(mScan, MF_STRING, IDM_SCAN_QUICK, LS(L"快速扫描(&Q)\tF5", L"&Quick Scan\tF5"));
    AppendMenuW(mScan, MF_STRING, IDM_SCAN_MEM, LS(L"扫描内存(&M)\tCtrl+M", L"Scan &Memory\tCtrl+M"));
    AppendMenuW(mScan, MF_STRING, IDM_SCAN_FULL, LS(L"全盘扫描(&A)", L"Full Sc&an"));
    AppendMenuW(mScan, MF_STRING, IDM_SCAN_FOLDER, LS(L"扫描指定文件夹(&D)…", L"Scan a F&older..."));
    AppendMenuW(mScan, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mScan, MF_STRING, IDM_SCAN_STOP, LS(L"停止任务(&S)\tEsc", L"&Stop\tEsc"));
    AppendMenuW(mb, MF_POPUP | MF_STRING, (UINT_PTR)mScan, LS(L"扫描(&S)", L"&Scan"));

    HMENU mUpd = CreatePopupMenu();
    AppendMenuW(mUpd, MF_STRING, IDM_UPD_NOW, LS(L"立即更新病毒库(&U)\tF6", L"Update &Now\tF6"));
    AppendMenuW(mUpd, MF_STRING, IDM_UPD_CONF, LS(L"编辑 freshclam.conf(&E)…", L"&Edit freshclam.conf..."));
    AppendMenuW(mUpd, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mUpd, MF_STRING, IDM_UPD_OPENDB, LS(L"打开病毒库目录", L"Open database folder"));
    AppendMenuW(mb, MF_POPUP | MF_STRING, (UINT_PTR)mUpd, LS(L"更新(&U)", L"&Update"));

    /* 7.5.2：顶级菜单 6 → 5，隔离区并入「工具」，页签收起后它的入口只剩这里 */
    HMENU mTool = CreatePopupMenu();
    /* 7.6.4：选项设置紧跟在引擎管理器下面 —— 两者都是"改程序/改引擎本身"的入口，
       放在一起比散在菜单中段更好找 */
    AppendMenuW(mTool, MF_STRING, IDM_ENGINE_MGR, LS(L"引擎管理器(&E)…", L"&Engine manager..."));
    AppendMenuW(mTool, MF_STRING, IDM_TOOL_SETTINGS, LS(L"选项设置(&O)…", L"&Options..."));
    AppendMenuW(mTool, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mTool, MF_STRING, IDM_QUAR_OPEN, LS(L"打开隔离区(&Q)…", L"Open &Quarantine..."));
    AppendMenuW(mTool, MF_STRING, IDM_QUAR_CLEAR, LS(L"清空隔离区", L"Clear Quarantine"));
    AppendMenuW(mTool, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mTool, MF_POPUP | MF_STRING, (UINT_PTR)mFilter, LS(L"查杀结果筛选(&F)", L"&Result filter"));
    AppendMenuW(mTool, MF_STRING, IDM_EXPORT_CSV, LS(L"导出查杀结果(&X)…", L"E&xport results..."));
    AppendMenuW(mTool, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mTool, MF_STRING, IDM_TOOL_VIEWLOG, LS(L"查看今日日志(&L)", L"View &today's log"));
    AppendMenuW(mTool, MF_STRING, IDM_TOOL_OPENLOG, LS(L"打开日志目录", L"Open log folder"));
    AppendMenuW(mb, MF_POPUP | MF_STRING, (UINT_PTR)mTool, LS(L"工具(&T)", L"&Tools"));

    HMENU mHelp = CreatePopupMenu();
    AppendMenuW(mHelp, MF_STRING, IDM_HELP_ABOUT, LS(L"关于(&A)", L"&About"));
    AppendMenuW(mb, MF_POPUP | MF_STRING, (UINT_PTR)mHelp, LS(L"帮助(&H)", L"&Help"));

    /* 7.6.2：底图模式不要系统菜单条（菜单本来就画在底图上），这里也绝不能 SetMenu。
       实测：对这个 WS_POPUP 窗口调 SetMenu，会让窗口在 WM_CREATE 里就提前显示 ——
       首帧还没合成，屏幕上先出现一块空窗，正是"启动白屏/拖影"的根源。
       菜单对象照样建好挂在 g_hMenuBar 上，自绘菜单条弹出下拉用的还是它。 */
    if (g_uiBmp)
    {
        g_hMenuBar = mb;
        return;
    }

    SetMenu(h, mb);
    g_hMenuBar = mb;
}

/* 底图模式：自绘菜单条点击后弹出对应下拉菜单 */
static void PopupMenuAt(HWND h, int idx, int cx, int cy)
{
    if (!g_hMenuBar || idx < 0 || idx > 4) return;
    HMENU sub = GetSubMenu(g_hMenuBar, idx);
    if (!sub) return;
    /* 7.6.11：没有查杀结果时，「查杀结果筛选」这一项置灰（菜单是静态建的，弹出前同步一次） */
    if (g_hFilterMenu)
    {
        int n = GetMenuItemCount(sub);
        int i;
        for (i = 0; i < n; i++)
            if (GetSubMenu(sub, i) == g_hFilterMenu)
            {
                EnableMenuItem(sub, i, MF_BYPOSITION | (g_threats.empty() ? MF_GRAYED : MF_ENABLED));
                break;
            }
    }
    POINT pt;
    pt.x = cx; pt.y = cy;
    ClientToScreen(h, &pt);
    SetForegroundWindow(h);
    int cmd = (int)TrackPopupMenu(sub,
        TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_RIGHTBUTTON,
        pt.x, pt.y, 0, h, NULL);
    if (cmd) SendMessageW(h, WM_COMMAND, MAKEWPARAM(cmd, 0), 0);
}

/* ==================================================================
   7.3 托盘图标三态
        实时防护未开启 → 原色（app.ico 的蓝盾）
        实时防护开启   → 绿
        发现威胁       → 红（有未处理项时一直保持；自动处置的也算，至少红 3 分钟）

   做法是把源图标的蓝色系像素换色相：白色对勾、灰色描边、透明边缘都不动，
   所以不需要额外维护三份 .ico 资源，视觉上与现在完全一致。
   ================================================================== */
static HICON g_hIconOn = NULL;      /* 绿：实时防护正常 */
static HICON g_hIconAlert = NULL;   /* 红：发现威胁 */

static HICON MakeTintedIcon(HICON src, int size, double targetHue)
{
    if (!src || size <= 0) return NULL;

    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = size;
    bi.bmiHeader.biHeight = -size;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = NULL;
    HDC hdc = GetDC(NULL);
    HBITMAP dib = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, hdc);
    if (!dib || !bits) return NULL;
    ZeroMemory(bits, (size_t)size * size * 4);

    HDC mem = CreateCompatibleDC(NULL);
    HGDIOBJ old = SelectObject(mem, dib);
    DrawIconEx(mem, 0, 0, src, size, size, 0, NULL, DI_NORMAL);
    SelectObject(mem, old);
    DeleteDC(mem);

    unsigned char* p = (unsigned char*)bits;
    for (int i = 0; i < size * size; i++)
    {
        unsigned char* q = p + i * 4;          /* BGRA */
        if (q[3] == 0) continue;
        double b = q[0] / 255.0, g = q[1] / 255.0, r = q[2] / 255.0;
        double mx = (r > g) ? ((r > b) ? r : b) : ((g > b) ? g : b);
        double mn = (r < g) ? ((r < b) ? r : b) : ((g < b) ? g : b);
        double d = mx - mn;
        if (d < 0.10) continue;                /* 白色对勾、灰色描边：不换色 */

        double hue;
        if (mx == r)      hue = 60.0 * fmod((g - b) / d, 6.0);
        else if (mx == g) hue = 60.0 * ((b - r) / d + 2.0);
        else              hue = 60.0 * ((r - g) / d + 4.0);
        if (hue < 0) hue += 360.0;
        if (hue < 170.0 || hue > 265.0) continue;   /* 只改蓝色系 */

        double l = (mx + mn) / 2.0;
        double den = 1.0 - fabs(2.0 * l - 1.0);
        double s = (den > 1e-6) ? (d / den) : 0.0;

        /* HSL -> RGB（只换 H） */
        double c = (1.0 - fabs(2.0 * l - 1.0)) * s;
        double hp = targetHue / 60.0;
        double x = c * (1.0 - fabs(fmod(hp, 2.0) - 1.0));
        double r1 = 0, g1 = 0, b1 = 0;
        int seg = ((int)hp) % 6;
        if (seg == 0)      { r1 = c; g1 = x; }
        else if (seg == 1) { r1 = x; g1 = c; }
        else if (seg == 2) { g1 = c; b1 = x; }
        else if (seg == 3) { g1 = x; b1 = c; }
        else if (seg == 4) { r1 = x; b1 = c; }
        else               { r1 = c; b1 = x; }
        double m = l - c / 2.0;
        q[2] = (unsigned char)((r1 + m) * 255.0 + 0.5);
        q[1] = (unsigned char)((g1 + m) * 255.0 + 0.5);
        q[0] = (unsigned char)((b1 + m) * 255.0 + 0.5);
    }

    HBITMAP hMask = CreateBitmap(size, size, 1, 1, NULL);
    ICONINFO ii;
    ZeroMemory(&ii, sizeof(ii));
    ii.fIcon = TRUE;
    ii.hbmMask = hMask;
    ii.hbmColor = dib;
    HICON out = CreateIconIndirect(&ii);
    DeleteObject(dib);
    DeleteObject(hMask);
    return out;
}

/* ==================================================================
   托盘
   ================================================================== */
static void TrayApplyState(bool force);
static int  TrayCalcState();
static HICON TrayIconForState(int st);
static std::wstring TrayTipForState(int st);
static DWORD g_trayRtfail = 0;   /* 实时防护启动失败的 tick（>0 表示确实起不来，别显示绿） */
static DWORD g_trayWantTick = 0; /* 什么时候发现"已开启但还没起来"，用来判断启动超时 */
static int   g_trayPrevEnabled = -1;
static DWORD g_trayVerifyAt = 0; /* 状态刚变过，稍后再刷一次，防资源管理器把图标缓存住 */
static int   g_trayRetry = 0;    /* 已开启却迟迟没起来时，自己补救的次数（最多 2 次） */
static HWND g_trayHwnd = NULL;
static int  g_trayState = -1;            /* 0=原色 1=绿 2=红 */
static int  g_trayTipActive = -1;        /* 7.4：上次 tooltip 里"是否真在跑"的记录 */
static DWORD g_trayAlertUntil = 0;       /* 命中后至少保持红色到这个 tick */

static void TrayAdd(HWND h)
{
    g_trayHwnd = h;
    g_trayState = TrayCalcState();
    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = h;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = TrayIconForState(g_trayState);
    if (!nid.hIcon) nid.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    lstrcpynW(nid.szTip, TrayTipForState(g_trayState).c_str(), 127);
    g_trayAdded = (Shell_NotifyIconW(NIM_ADD, &nid) != 0);
}

static void TrayRemove(HWND h)
{
    if (!g_trayAdded) return;
    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = h;
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_trayAdded = false;
}

/* 用户点了气泡之后要跳到哪一条查杀记录（-1 = 不跳，只开界面） */
static int g_balloonThreat = -1;

/* 托盘气泡：实时防护发现威胁时提示。5 秒内多条合并成一条，避免一口气弹几十个。
   threatRow >= 0 时记下来，用户点气泡（NIN_BALLOONUSERCLICK）就定位到这条记录。 */
static void TrayBalloon(const std::wstring& title, const std::wstring& text, DWORD flags, int threatRow)
{
    g_balloonThreat = threatRow;

    HWND hOwner = g_hHost ? g_hHost : g_hMain;   /* 托盘图标挂在宿主窗上（6.5） */
    if (!hOwner) return;
    if (!g_trayAdded) TrayAdd(hOwner);
    if (!g_trayAdded) return;

    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = hOwner;
    nid.uID = 1;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = flags;
    nid.uTimeout = 6000;
    lstrcpynW(nid.szInfoTitle, title.c_str(), 63);
    lstrcpynW(nid.szInfo, text.c_str(), 255);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

/* 未处理的威胁条数（action 为空 = 还没处置） */
static int TrayPendingThreats()
{
    int n = 0;
    for (size_t i = 0; i < g_threats.size(); i++)
        if (g_threats[i].action.empty()) n++;
    /* 联调：CLAMV_TRAY_FAKE=1 假装有一条待处理威胁，用来验证红色（不必真放毒） */
    if (GetEnvironmentVariableW(L"CLAMV_TRAY_FAKE", NULL, 0) > 0) n++;
    return n;
}

static int TrayCalcState()
{
    /* 截图/联调用：CLAMV_TRAY_FORCE=0|1|2 直接指定状态 */
    wchar_t fb[8];
    DWORD fn = GetEnvironmentVariableW(L"CLAMV_TRAY_FORCE", fb, 8);
    if (fn > 0 && fn < 8) return (int)wcstol(fb, NULL, 10);

    /* 频繁开关时最容易出错的地方：上一轮"启动失败"的标记如果不随开关一起清，
       用户再点一次开启就会一直是蓝的。所以只要开关状态变了，标记一律清掉重来 */
    int en = g_cfg.rtEnabled ? 1 : 0;
    if (en != g_trayPrevEnabled)
    {
        g_trayPrevEnabled = en;
        g_trayRtfail = 0;
        g_trayWantTick = 0;
        g_trayRetry = 0;
    }

    /* 红色优先于一切：不管是实时命中还是手工扫描，只要清单里还有没处理的项，
       图标就必须是红的——否则用户扫出一堆病毒，抬头却看到"一切正常"的绿盾。 */
    if (TrayPendingThreats() > 0) return 2;
    if (g_trayAlertUntil && (long)(GetTickCount() - g_trayAlertUntil) < 0) return 2;

    if (!RtIsActive())
    {
        /* 用户把实时防护打开了，但 clamd 载库要十几秒 —— 这段"启动中"按已开启算绿色，
           否则点了开启图标不动，看着就像没生效；真起不来（收到启动失败）才回蓝 */
        if (!en || g_trayRtfail) return 0;
        if (!g_trayWantTick)
        {
            g_trayWantTick = GetTickCount();
            if (!g_trayWantTick) g_trayWantTick = 1;
        }
        /* 90 秒还没起来又没报错（线程卡住 / 被别的进程抢了端口），按失败处理，
           免得一直绿着骗人 */
        if ((DWORD)(GetTickCount() - g_trayWantTick) > 90000) return 0;
        return 1;
    }

    g_trayWantTick = 0;
    g_trayRtfail = 0;

    /* 7.8.2：线程还在跑、clamd 却已经不通了 —— 这正是"图标绿着、其实没在防护"。
       10 秒内的抖动仍算绿（重连/瞬时拥塞不闪图标），超过就转"引擎异常"态（3），
       tooltip 明确写"正在重连"，同时由 RtEngineWatchdog 在 60 秒内自愈。 */
    if (!RtEngineReady())
    {
        if (!en) return 0;
        if (!g_trayWantTick)
        {
            g_trayWantTick = GetTickCount();
            if (!g_trayWantTick) g_trayWantTick = 1;
        }
        if ((DWORD)(GetTickCount() - g_trayWantTick) > 10000) return 3;
        return 1;
    }
    g_trayWantTick = 0;
    return 1;                                         /* 正常防护 → 绿 */
}

static HICON TrayIconForState(int st)
{
    if (st == 1 && g_hIconOn)    return g_hIconOn;
    if (st == 2 && g_hIconAlert) return g_hIconAlert;
    return g_hIconSmall;          /* 0 = 未开启，3 = 引擎异常（同一张"非绿"图标） */
}

static std::wstring TrayTipForState(int st)
{
    std::wstring tip = LS(APP_TITLE, APP_TITLE_EN);
    if (st == 1)
    {
        if (RtIsActive())
            tip += LS(L"  —  实时防护已开启", L"  -  real-time protection on");
        else
            tip += LS(L"  —  实时防护正在启动…", L"  -  real-time protection starting...");
    }
    else if (st == 2)
    {
        int p = TrayPendingThreats();
        tip += LS(L"  —  发现威胁", L"  -  threat found");
        if (p > 0) tip += LS(L"（", L" (") + WInt(p) + LS(L" 项待处理）", L" pending)");
    }
    else if (st == 3)
    {
        tip += LS(L"  —  防护引擎未就绪，正在自动重连…", L"  -  engine unavailable, reconnecting...");
    }
    return tip;
}

static void TrayApplyState(bool force)
{
    int st = TrayCalcState();
    /* 7.4：状态没变但"防护从启动中变成了真在跑"，tooltip 也要跟着改，
       否则鼠标悬停一直显示"正在启动…"，用户会以为卡住了 */
    int act = RtIsActive() ? 1 : 0;
    bool tipDirty = (st == 1 && act != g_trayTipActive);
    if (!force && st == g_trayState && !tipDirty) return;
    if (st != g_trayState)
        LogLine(LSW(L"[托盘] 状态 ", L"[Tray] state ") + WInt(g_trayState) + L" -> " + WInt(st) +
                LSW(L"（防护=", L" (rt=") + WInt(RtIsActive() ? 1 : 0) +
                LSW(L" 待处理=", L" pending=") + WInt(TrayPendingThreats()) +
                LSW(L" 保持至=", L" hold=") + WInt((int)g_trayAlertUntil) + L")");
    g_trayState = st;
    if (!g_trayAdded || !g_trayHwnd) return;

    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_trayHwnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_TIP;
    nid.hIcon = TrayIconForState(st);
    if (!nid.hIcon) nid.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    lstrcpynW(nid.szTip, TrayTipForState(st).c_str(), 127);
    if (!Shell_NotifyIconW(NIM_MODIFY, &nid))
    {
        /* 资源管理器忙 / 托盘被重建过：MODIFY 会失败，图标就停在旧的那张。
           这里删掉重加一次，保证最终看到的一定是当前状态 */
        LogLine(LSW(L"[托盘] NIM_MODIFY 失败，改为重建图标（状态=", L"[Tray] NIM_MODIFY failed, re-adding (state=") +
                WInt(st) + L")");
        NOTIFYICONDATAW del;
        ZeroMemory(&del, sizeof(del));
        del.cbSize = sizeof(del);
        del.hWnd = g_trayHwnd;
        del.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &del);
        nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        nid.uCallbackMessage = WM_APP_TRAY;
        g_trayAdded = (Shell_NotifyIconW(NIM_ADD, &nid) != 0);
    }
    g_trayTipActive = act;
    if (!force) g_trayVerifyAt = GetTickCount() + 2000;   /* 2 秒后再刷一次，压掉图标缓存 */
}

/* 实时防护命中：立刻转红，自动处置的情况下也保持 3 分钟，避免一闪而过 */
static void TrayNotifyThreat()
{
    g_trayAlertUntil = GetTickCount() + 180000;
    TrayApplyState(false);
}

static HDC     g_preDC = NULL;static HBITMAP g_preBmp = NULL;
static int     g_preW = 0, g_preH = 0;

/* 7.6.2 首帧可观测：g_bootTick 在 WinMain 入口取，首帧真正画完时算差值写日志。
   有了这条数字，"启动快不快"就不用靠肉眼猜，版本之间也能直接对比。 */
static DWORD   g_bootTick = 0;
static bool    g_firstFrameDone = false;

/* ------------------------------------------------------------------
   启动首帧诊断（CLAMV_BOOTDIAG=1 才生效，正常使用零开销）
   目的：回答"窗口已经显示出来了，子控件到底画了没有、什么时候画的"。
   做法：给几个代表性控件挂一个计数窗口过程，记录首次 WM_PAINT 相对
   ShowWindow 的时刻，并在几个时间点把计数写进日志。
   ------------------------------------------------------------------ */
static HWND    s_diagKid[6];
static WNDPROC s_diagOld[6];
static int     s_diagPaint[6];
static int     s_diagErase[6];
static int     s_diagN = 0;
static DWORD   s_diagShowTick = 0;
static bool    s_diagOn = false;

static LRESULT CALLBACK DiagKidProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    int i;
    for (i = 0; i < s_diagN; i++)
        if (s_diagKid[i] == h) break;
    if (i < s_diagN)
    {
        if (m == WM_PAINT)
        {
            if (s_diagPaint[i] == 0 && s_diagShowTick)
                LogLine(LSW(L"[诊断] 子控件#", L"[Diag] child #") + WInt(i)
                        + LSW(L" 首次 WM_PAINT：显示后 ", L" first WM_PAINT after show ")
                        + WInt((int)(GetTickCount() - s_diagShowTick)) + L" ms");
            s_diagPaint[i]++;
        }
        else if (m == WM_ERASEBKGND) s_diagErase[i]++;
        return CallWindowProcW(s_diagOld[i], h, m, wp, lp);
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void DiagHook(HWND h)
{
    if (GetEnvironmentVariableW(L"CLAMV_BOOTDIAG", NULL, 0) <= 0) return;
    s_diagOn = true;
    HWND kids[6];
    kids[0] = g_hBtn[1];      /* “我的电脑”自绘按钮 */
    kids[1] = g_hBig;         /* 主查杀大按钮 */
    kids[2] = g_hList;        /* 结果列表 */
    kids[3] = g_hTab[0];      /* 顶部页签 */
    kids[4] = g_hSumInfo;     /* 汇总条 */
    kids[5] = g_hEmpty;       /* 空态提示 */
    int i;
    s_diagN = 0;
    for (i = 0; i < 6; i++)
    {
        if (!kids[i] || !IsWindow(kids[i])) continue;
        s_diagKid[s_diagN] = kids[i];
        s_diagPaint[s_diagN] = 0;
        s_diagErase[s_diagN] = 0;
        s_diagOld[s_diagN] = (WNDPROC)SetWindowLongPtrW(kids[i], GWLP_WNDPROC, (LONG_PTR)DiagKidProc);
        s_diagN++;
    }
    s_diagShowTick = GetTickCount();
    LogLine(LSW(L"[诊断] 已挂钩子控件 ", L"[Diag] hooked children ") + WInt(s_diagN)
            + LSW(L" 个；挂钩时主窗可见=", L"; main visible at hook=")
            + (IsWindowVisible(h) ? L"1" : L"0"));
    LogLine(LS(L"[诊断] 挂钩时已收到 WM_PAINT 的控件数见下方统计", L"[Diag] see following stats"));
    int k;
    for (k = 0; k < s_diagN; k++)
    {
        RECT ur;
        bool dirty = GetUpdateRect(s_diagKid[k], &ur, FALSE) != FALSE;
        LogLine(LSW(L"[诊断] 控件#", L"[Diag] child #") + WInt(k)
                + LSW(L" 待重绘区=", L" dirty=") + (dirty ? L"有" : L"无")
                + LSW(L" 可见=", L" visible=") + (IsWindowVisible(s_diagKid[k]) ? L"1" : L"0"));
    }
}

static void DiagDump(const wchar_t* tag)
{
    if (!s_diagOn) return;
    std::wstring s = L"[诊断] ";
    s += tag;
    s += LSW(L" 显示后 ", L" after show ");
    s += WInt((int)(GetTickCount() - s_diagShowTick));
    s += L" ms";
    int i;
    for (i = 0; i < s_diagN; i++)
    {
        s += L" | #";
        s += WInt(i);
        s += L" P=";
        s += WInt(s_diagPaint[i]);
        s += L" E=";
        s += WInt(s_diagErase[i]);
    }
    LogLine(s);
}

static void PrewarmUI(HWND h);   /* 先声明：唤出前先把完整首帧画出 */

/* ------------------------------------------------------------------
   7.6.6 首次露面的正确做法：先遮蔽、再整帧画完、最后一次揭示

   为什么必须这么做（7.6.2~7.6.5 的"隐藏态贴快照"为什么不行）：
   1) 隐藏窗口没有可见区域，GetDC + BitBlt 的落笔会被 win32k 丢弃，贴了等于没贴；
   2) 子控件在父窗隐藏时不收 WM_PAINT，快照里永远只有底图；
   3) 主窗带 WS_CLIPCHILDREN，父窗的 BitBlt 本来就画不进子控件矩形，
      子控件内容只能由子控件自己画——它们只有在窗口"可见"之后才画。
   于是窗口一露出来必然是"底图 + 子控件白块"，等子控件陆续画完才补齐。

   DWM 遮蔽（DWMWA_CLOAK）恰好提供了"窗口已可见、DWM 却不合成"的中间态：
   子控件照常绘制，用户什么也看不到；画完撤掉遮蔽，第一帧就是成品。
   老系统（Win7 无此属性）退化为"显示后同步画完"，仍比等消息循环强。
   ------------------------------------------------------------------ */
static void DwiCloak(HWND h, bool on)
{
    typedef HRESULT (WINAPI *PFN_DwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);
    static PFN_DwmSetWindowAttribute pfn = NULL;
    static bool tried = false;
    if (!tried)
    {
        tried = true;
        HMODULE m = LoadLibraryW(L"dwmapi.dll");
        if (m) pfn = (PFN_DwmSetWindowAttribute)GetProcAddress(m, "DwmSetWindowAttribute");
    }
    if (!pfn || !h) return;
    BOOL v = on ? TRUE : FALSE;
    HRESULT hr = pfn(h, 13 /* DWMWA_CLOAK */, &v, sizeof(v));
    if (s_diagOn)
    {
        wchar_t hx[16];
        wsprintfW(hx, L"%08X", (unsigned)hr);
        LogLine(LSW(L"[诊断] DWM 遮蔽 -> ", L"[Diag] cloak -> ") + std::wstring(on ? L"开" : L"关")
                + LSW(L"，hr=", L", hr=") + hx);
    }
}

static BOOL CALLBACK PaintChildNowProc(HWND c, LPARAM lp)
{
    (void)lp;
    if (!IsWindow(c) || !IsWindowVisible(c)) return TRUE;
    InvalidateRect(c, NULL, TRUE);   /* 带擦除：首次成图必须让子控件自己铺底色 */
    UpdateWindow(c);                 /* 同步画完，不等消息循环 */
    return TRUE;
}

static void PaintFirstFrameNow(HWND h)
{
    if (!h || !IsWindow(h)) return;
    InvalidateRect(h, NULL, FALSE);
    UpdateWindow(h);                 /* 父窗：整幅底图（快照存在时就是一次 BitBlt） */
    EnumChildWindows(h, PaintChildNowProc, 0);
}
static void PrewarmUI(HWND h);   /* 先声明：唤出前先把完整首帧画出 */
static void DwiCloak(HWND h, bool on);      /* DWM 遮蔽：画的过程对用户不可见 */
static void PaintFirstFrameNow(HWND h);     /* 父窗 + 全部子控件同步画完 */
static void FlushLogRing(HWND h);/* 先声明：把静默期攒下的日志灌进日志框 */

/* ------------------------------------------------------------------
   6.5：主界面按需创建

   静默启动时根本没有主窗口，只有宿主窗（见 WinMain）。用户要看的这一刻才
   CreateWindowEx：窗口的 WM_CREATE 会把菜单、全部子控件、皮肤、加速键一次建好，
   建完立刻预热首帧，所以第一次露面就是完整画面。

   "开机自启弹主界面 / 弹出半成品空窗口"这一类问题，到这里是**结构上不存在**：
   没有窗口对象，就没有任何 API（ShowWindow / SetWindowPos / SC_RESTORE /
   会话恢复 / 第三方启动优化）能把它显示出来，也不需要任何拦截或看护定时器。
   ------------------------------------------------------------------ */
static void ShowMainWindow()
{
    if (!EnsureMainWindow()) return;
    g_userShown = true;
    HWND h = g_hMain;

    /* 第一次显示与之后的"从托盘再叫出来"是两件事，这里用自己记的标记区分，
       不去问 IsWindowVisible —— 建窗过程中系统/接口可能已经把这个窗口标成可见
       （实测 SetMenu、SetWindowRgn 这类调用都可能提前触发），
       拿它做判断会让"先画后显"整段被跳过。 */
    static bool s_firstShow = true;
    bool firstShow = s_firstShow;
    s_firstShow = false;

    if (firstShow)
    {
        /* 兜底：不管前面谁把它弄显示了，这里先收回去，保证接下来是"藏着重画" */
        if (IsWindowVisible(h)) ShowWindow(h, SW_HIDE);

        /* 首帧预热：底图（标题、页签、状态栏等文字层）一次合成到内存位图 */
        if (g_uiBmp && !g_preDC) PrewarmUI(h);

        /* 7.6.6 起改为"DWM 遮蔽 → 整帧画完 → 一次性揭示"：
           窗口先被 DWM cloak 隐藏，此时它已经是"可见窗口"，子控件会真正收到
           WM_PAINT（7.6.5 及更早是在隐藏态先贴一张快照，可子控件在隐藏态根本
           不画，快照里只有底图；窗口一露出来就是"只有底图 + 白块"，靠 900ms 后
           的整窗重绘补，用户看到的正是那一段）。
           现在把父窗与全部子控件同步画完，再把遮蔽撤掉，用户看到的第一帧就是成品。 */
        DiagHook(h);              /* 诊断：记录显示瞬间各子控件的重绘状态 */
        DwiCloak(h, true);        /* 先遮蔽：画的过程用户看不到 */
        ShowWindow(h, SW_SHOW);
        SetForegroundWindow(h);
        PaintFirstFrameNow(h);    /* 父窗 + 全部子控件，同步画完 */
        DwiCloak(h, false);       /* 画完了再揭示：原子地出现完整界面 */
        DiagDump(L"揭示后");

        if (g_bootTick)
            LogLine(LSW(L"[窗口] 首次显示完成 ", L"[Window] first show done ")
                    + WInt((int)(GetTickCount() - g_bootTick)) + L" ms");
    }
    else
    {
        /* 再次唤出：最小化了才 RESTORE。对普通窗口调 SW_RESTORE 会多触发一次
           位置/尺寸校正，正是"从托盘回来闪一下"的常见来源。 */
        if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
        ShowWindow(h, SW_SHOW);
        SetForegroundWindow(h);
    }

    g_shownTick = GetTickCount();
    HoverForceRescan();      /* 窗口刚显示：控件矩形重新问一遍 */
    /* 8.0：扫描详情窗口随主界面一起回到台前（它只是被"收进后台"了）。
       8.0 修订：不再只看 g_scan.running——扫描结束、结果态窗口被主界面收托盘带走后，
       主界面回来时必须把结果窗一起叫回来（否则用户根本没机会看到结果）。 */
    if (ScanWinIsOpen() && !ScanWinIsShown())
    {
        if (g_scan.running || ScanWinWasTrayHidden())
        {
            LogLine(LS(L"[窗口] 扫描窗口随主界面回到台前（运行中=", L"[Window] scan window restored (running=")
                    + WInt(g_scan.running ? 1 : 0) + L")");
            ScanWinShow();
        }
    }

    /* 7.6.2：不再在显示后立刻整窗重绘（那等于把刚贴好的首帧再擦一遍重画，
       重绘过程中就会露出底色）。只保留一次 900ms 后的轻量校正（不擦背景），
       兜住极少数"快照与真实状态不一致"的情况。 */
    if (firstShow) SetTimer(h, 13, 900, NULL);
    LogLine(LS(L"[启动] 显示主界面（按需创建 + 首帧先画后显）", L"[Startup] main window shown (prewarmed before visible)"));
    /* 若还没有库信息，补探一次 */
    if (g_scan.engine.empty()) RefreshVersionInfoAsync();
}

/* 首帧快照 → 窗口表面。
   7.6.6：只剩 WM_PAINT 里的那一次使用（窗口已可见、由 UpdateWindow/RedrawWindow
   驱动）。原先"窗口还隐藏时 BitBlt 到窗口 DC"的做法已删除：隐藏窗口没有可见区域，
   GDI 的落笔被丢弃，实际什么也没留下，反而让"先画后显"看起来是对的。 */

/* 首帧成图的那一刻记一笔：从 WinMain 入口算起的总耗时写进日志。
   "启动高效"从此是一个可比较的数字，而不是感觉。 */
static void MarkFirstFrame()
{
    if (g_firstFrameDone) return;
    g_firstFrameDone = true;
    if (!g_bootTick) return;
    DWORD dt = GetTickCount() - g_bootTick;
    LogLine(LSW(L"[启动] 首帧合成完成 ", L"[Startup] first frame composed ") + WInt((int)dt) + L" ms");
}

/* ------------------------------------------------------------------ */
/* 7.6.6：原先这里还有一个 RepaintAll()（显示后整窗重绘一次）与它的 900ms 定时器。
   它的唯一用途是补"首帧快照里没有子控件"这个洞，也就是用户看到白屏/只剩底图的
   那一段。现在首帧在 DWM 遮蔽下就画完整了，这条补丁连同 InvalidateChildProc
   一起删掉——少一次整窗重绘，也就少一次二次闪动。 */

/* ==================================================================
   皮肤绘制：渐变圆角块、图标
   ================================================================== */
/* 逐行/逐像素渐变原先每一条都 CreateSolidBrush + DeleteObject（一次整窗重绘
   就是上千次内核对象创建）。改用系统库存画刷 DC_BRUSH：select 一次，之后
   只 SetDCBrushColor 改色，像素结果完全一致，开销降到可忽略。 */
static HGDIOBJ GrabDcBrush(HDC hdc)
{
    return SelectObject(hdc, GetStockObject(DC_BRUSH));
}
static void ReleaseDcBrush(HDC hdc, HGDIOBJ old)
{
    if (old) SelectObject(hdc, old);
}

static void FillGradRound(HDC hdc, const RECT& rc, COLORREF top, COLORREF bottom, int radius, bool border)
{
    int w = rc.right - rc.left, hgt = rc.bottom - rc.top;
    if (w <= 0 || hgt <= 0) return;

    BeginPath(hdc);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
    EndPath(hdc);
    SaveDC(hdc);
    SelectClipPath(hdc, RGN_AND);

    HGDIOBJ obr = GrabDcBrush(hdc);
    HBRUSH dcBrush = (HBRUSH)GetStockObject(DC_BRUSH);
    for (int y = 0; y < hgt; y++)
    {
        double t = (hgt > 1) ? (double)y / (hgt - 1) : 0;
        int r = (int)(GetRValue(top) + (GetRValue(bottom) - GetRValue(top)) * t);
        int g = (int)(GetGValue(top) + (GetGValue(bottom) - GetGValue(top)) * t);
        int b = (int)(GetBValue(top) + (GetBValue(bottom) - GetBValue(top)) * t);
        SetDCBrushColor(hdc, RGB(r, g, b));
        RECT line;
        line.left = rc.left; line.right = rc.right;
        line.top = rc.top + y; line.bottom = line.top + 1;
        FillRect(hdc, &line, dcBrush);
    }
    ReleaseDcBrush(hdc, obr);
    RestoreDC(hdc, -1);

    if (border)
    {
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(150, 188, 228));
        HGDIOBJ op = SelectObject(hdc, pen);
        HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(pen);
    }
}

/* 侧栏图标：0 放大镜 1 下载箭头 2 保险箱 3 文档 4 齿轮 5 信息 */
static void DrawGlyph(HDC hdc, int x, int y, int sz, int kind, COLORREF col)
{
    HPEN pen = CreatePen(PS_SOLID, 2, col);
    HGDIOBJ op = SelectObject(hdc, pen);
    HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    int cx = x + sz / 2, cy = y + sz / 2;

    switch (kind)
    {
    case 0:   /* 放大镜 */
    {
        int r = sz / 3;
        Ellipse(hdc, cx - r, cy - r - sz / 10, cx + r, cy + r - sz / 10);
        MoveToEx(hdc, cx + r - 1, cy + r - sz / 10, NULL);
        LineTo(hdc, x + sz - 1, y + sz - 1);
        break;
    }
    case 1:   /* 向下箭头 + 底线 */
    {
        MoveToEx(hdc, cx, y + 1, NULL);
        LineTo(hdc, cx, y + sz - sz / 3);
        MoveToEx(hdc, cx - sz / 3, y + sz - sz / 2 - 1, NULL);
        LineTo(hdc, cx, y + sz - sz / 3);
        LineTo(hdc, cx + sz / 3, y + sz - sz / 2 - 1);
        MoveToEx(hdc, x + 2, y + sz - 2, NULL);
        LineTo(hdc, x + sz - 2, y + sz - 2);
        break;
    }
    case 2:   /* 保险箱（方框 + 提手） */
        Rectangle(hdc, x + 2, y + sz / 3, x + sz - 2, y + sz - 2);
        MoveToEx(hdc, x + sz / 3, y + sz / 3, NULL);
        LineTo(hdc, x + sz / 3, y + 2);
        LineTo(hdc, x + sz - sz / 3, y + 2);
        LineTo(hdc, x + sz - sz / 3, y + sz / 3);
        MoveToEx(hdc, cx, y + sz / 2, NULL);
        LineTo(hdc, cx, y + sz - 5);
        break;
    case 3:   /* 文档 */
        Rectangle(hdc, x + sz / 4, y + 1, x + sz - sz / 4, y + sz - 1);
        for (int i = 1; i <= 3; i++)
        {
            int ly = y + sz / 3 + i * (sz / 6);
            MoveToEx(hdc, x + sz / 4 + 3, ly, NULL);
            LineTo(hdc, x + sz - sz / 4 - 3, ly);
        }
        break;
    case 4:   /* 齿轮 */
    {
        int r = sz / 3;
        Ellipse(hdc, cx - r, cy - r, cx + r, cy + r);
        for (int i = 0; i < 6; i++)
        {
            double a = i * 3.1415926 / 3;
            int x1 = cx + (int)(cos(a) * r), y1 = cy + (int)(sin(a) * r);
            int x2 = cx + (int)(cos(a) * (r + 3)), y2 = cy + (int)(sin(a) * (r + 3));
            MoveToEx(hdc, x1, y1, NULL);
            LineTo(hdc, x2, y2);
        }
        break;
    }
    default:  /* 信息 i */
        Ellipse(hdc, x + 1, y + 1, x + sz - 1, y + sz - 1);
        MoveToEx(hdc, cx, y + sz / 3, NULL);
        LineTo(hdc, cx, y + sz / 3 + 1);
        MoveToEx(hdc, cx, cy, NULL);
        LineTo(hdc, cx, y + sz - sz / 4);
        break;
    }

    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(pen);
}

/* 自绘：顶部动作按钮（primary=蓝底白字） */
static void DrawActionButton(const DRAWITEMSTRUCT* d)
{
    HDC hdc = d->hDC;
    RECT rc = d->rcItem;
    bool dis = (d->itemState & ODS_DISABLED) != 0;
    bool down = (d->itemState & ODS_SELECTED) != 0;
    bool primary = (d->CtlID == IDC_BTN_QUICK || d->CtlID == IDC_BTN_UPDATE);

    COLORREF top, bot, txt;
    if (dis)
    {
        top = RGB(246, 247, 249); bot = RGB(233, 236, 240); txt = RGB(165, 172, 182);
    }
    else if (primary)
    {
        top = down ? RGB(38, 96, 172) : RGB(70, 140, 214);
        bot = down ? RGB(28, 78, 146) : RGB(38, 100, 176);
        txt = RGB(255, 255, 255);
    }
    else
    {
        top = down ? RGB(212, 220, 231) : RGB(253, 254, 255);
        bot = down ? RGB(198, 208, 222) : RGB(226, 232, 241);
        txt = down ? RGB(28, 40, 56) : RGB(38, 54, 78);
    }

    FillGradRound(hdc, rc, top, bot, S(8), !primary);

    wchar_t text[128];
    GetWindowTextW(d->hwndItem, text, 128);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, txt);
    HGDIOBJ of = SelectObject(hdc, g_fUI);
    RECT tr = rc;
    DrawTextW(hdc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, of);
}

/* 自绘：左侧导航项 */
static void DrawSideItem(const DRAWITEMSTRUCT* d)
{
    HDC hdc = d->hDC;
    RECT rc = d->rcItem;
    bool sel = ((int)d->CtlID - IDC_NAV_SCAN) == g_sideSel;

    if (sel)
    {
        RECT r = rc;
        r.right -= S(4);
        FillGradRound(hdc, r, RGB(62, 126, 202), RGB(34, 88, 162), S(8), false);
    }
    else if (d->itemState & ODS_SELECTED)
    {
        RECT r = rc;
        r.right -= S(4);
        FillGradRound(hdc, r, RGB(224, 233, 245), RGB(205, 217, 233), S(8), false);
    }

    COLORREF col = sel ? RGB(255, 255, 255) : RGB(46, 66, 94);
    DrawGlyph(hdc, rc.left + S(12), rc.top + (rc.bottom - rc.top - S(20)) / 2, S(20),
              (int)d->CtlID - IDC_NAV_SCAN, col);

    wchar_t text[64];
    GetWindowTextW(d->hwndItem, text, 64);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, col);
    HGDIOBJ of = SelectObject(hdc, g_fUI);
    RECT tr = rc;
    tr.left += S(42);
    DrawTextW(hdc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, of);
}

/* ==================================================================
   顶部横幅 + 左侧导航底板（早期经典布局，已停用，仅作参考）
   ================================================================== */
static void PaintChrome(HDC hdc, int W, int H)
{
    RECT rc;
    GetClientRect(g_hMain, &rc);
    int hdrH = S(g_hdrH);
    int sideW = S(g_sideW);

    /* --- 顶栏：银灰渐变 --- */
    int i;
    HGDIOBJ hdrBr = GrabDcBrush(hdc);
    HBRUSH hdrBrush = (HBRUSH)GetStockObject(DC_BRUSH);
    for (i = 0; i < hdrH; i++)
    {
        double t = (double)i / (hdrH > 1 ? hdrH - 1 : 1);
        int r = (int)(252 + (218 - 252) * t);
        int g = (int)(253 + (227 - 253) * t);
        int b = (int)(255 + (240 - 255) * t);
        SetDCBrushColor(hdc, RGB(r, g, b));
        RECT line;
        line.left = 0; line.right = W; line.top = i; line.bottom = i + 1;
        FillRect(hdc, &line, hdrBrush);
    }
    ReleaseDcBrush(hdc, hdrBr);
    /* 底部蓝色细条 + 灰色分隔线 */
    RECT acc;
    acc.left = 0; acc.right = W; acc.top = hdrH - S(3); acc.bottom = hdrH;
    HBRUSH ba = CreateSolidBrush(RGB(52, 112, 190));
    FillRect(hdc, &acc, ba);
    DeleteObject(ba);
    acc.top = hdrH; acc.bottom = hdrH + 1;
    HBRUSH bg2 = CreateSolidBrush(RGB(176, 188, 204));
    FillRect(hdc, &acc, bg2);
    DeleteObject(bg2);

    /* 图标 + 产品名 */
    int iy = (hdrH - S(38)) / 2;
    if (g_hIconBig)
        DrawIconEx(hdc, S(14), iy, g_hIconBig, S(38), S(38), 0, NULL, DI_NORMAL);

    SetBkMode(hdc, TRANSPARENT);
    HGDIOBJ of = SelectObject(hdc, g_fLogo);
    SetTextColor(hdc, RGB(26, 46, 74));
    RECT tr;
    tr.left = S(62); tr.top = S(6); tr.right = S(62) + S(280); tr.bottom = hdrH - S(16);
    DrawTextW(hdc, APP_NAME, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    SelectObject(hdc, g_fSmall);
    SetTextColor(hdc, RGB(96, 112, 134));
    tr.left = S(64); tr.top = hdrH - S(28); tr.right = S(64) + S(360); tr.bottom = hdrH - S(6);
    DrawTextW(hdc, L"ClamAV 图形前端 · 病毒扫描 / 病毒库升级 / 隔离管理", -1, &tr,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* 版本徽标 */
    SelectObject(hdc, g_fLogo);
    SIZE szLogo;
    GetTextExtentPoint32W(hdc, APP_NAME, lstrlenW(APP_NAME), &szLogo);
    SelectObject(hdc, g_fSmall);
    RECT br2;
    br2.left = S(62) + szLogo.cx + S(8);
    br2.right = br2.left + S(46);
    br2.top = S(16);
    br2.bottom = S(16) + S(20);
    FillGradRound(hdc, br2, RGB(80, 148, 220), RGB(42, 100, 176), S(6), false);
    SetTextColor(hdc, RGB(255, 255, 255));
    RECT bt = br2;
    DrawTextW(hdc, L"2.0", -1, &bt, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* 右侧：库信息（两行） */
    SelectObject(hdc, g_fSmall);
    SetTextColor(hdc, RGB(70, 86, 108));
    std::wstring l1 = L"病毒库 " + (g_scan.sigs.empty() ? std::wstring(L"-") : g_scan.sigs);
    if (g_scan.knownViruses > 0)
        l1 += L"    特征 " + FormatThousands(g_scan.knownViruses) + L" 条";
    std::wstring l2 = L"引擎 " + (g_scan.engine.empty() ? std::wstring(L"-") : g_scan.engine);
    l2 += L"    库时间 " + (g_scan.sigDate.empty() ? std::wstring(L"-") : DateCn(g_scan.sigDate));

    RECT r1;
    r1.left = W - S(330); r1.right = W - S(16);
    r1.top = S(12); r1.bottom = S(12) + S(20);
    DrawTextW(hdc, l1.c_str(), -1, &r1, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    RECT r2 = r1;
    r2.top += S(20); r2.bottom += S(20);
    SetTextColor(hdc, RGB(110, 126, 148));
    DrawTextW(hdc, l2.c_str(), -1, &r2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    SelectObject(hdc, of);

    /* --- 左侧导航底板 --- */
    int navH = rc.bottom - hdrH;
    HGDIOBJ navBr = GrabDcBrush(hdc);
    HBRUSH navBrush = (HBRUSH)GetStockObject(DC_BRUSH);
    for (i = 0; i < navH; i++)
    {
        double t = (double)i / (navH > 1 ? navH - 1 : 1);
        int r = (int)(243 + (228 - 243) * t);
        int g = (int)(246 + (233 - 246) * t);
        int b = (int)(251 + (243 - 251) * t);
        SetDCBrushColor(hdc, RGB(r, g, b));
        RECT line;
        line.left = 0; line.right = sideW; line.top = hdrH + i; line.bottom = hdrH + i + 1;
        FillRect(hdc, &line, navBrush);
    }
    ReleaseDcBrush(hdc, navBr);
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(196, 206, 220));
    HGDIOBJ op = SelectObject(hdc, pen);
    MoveToEx(hdc, sideW, hdrH, NULL);
    LineTo(hdc, sideW, rc.bottom);
    SelectObject(hdc, op);
    DeleteObject(pen);
}

/* ==================================================================
   早期皮肤（蓝色渐变 + 标签页 + 白色圆角面板；已被 5.0 底图模式取代，保留作回退）
   ================================================================== */
static RECT g_p1, g_p2, g_p3;          /* 三块白色面板 */
static int  g_tabSel = 0;
static int  g_subSel = 0;          /* 0=查杀结果 1=运行日志 */
static HWND g_hSubTab[2];          /* 面板内两个子页签 */

/* 空态提示只在"查杀结果"页签且没有可显示项时出现（定义位置要晚于 g_subSel） */
static bool EmptyHintAllowed() { return g_subSel == 0; }

/* 顶部页签悬停：文字由白渐变成黑，同时一道柔光从左向右掠过页签表面（循环） */
static int   g_tabHover = -1;                  /* 当前悬停的页签下标，-1 = 没有 */
static float g_tabFade[3] = { 0.f, 0.f, 0.f }; /* 0 = 常态白色文字，1 = 悬停黑色文字 */
static float g_tabSweep[3] = { 0.f, 0.f, 0.f };/* 光带横扫进度 0..1 */
static int   g_tabHold[3] = { 0, 0, 0 };       /* 光带扫完后的停顿帧数 */
static bool  g_tabAnimOn = false;              /* 是否还有页签在动（决定是否继续刷定时器） */

/* 标题栏两个窗口按钮的悬停状态。
   大按钮「查杀病毒木马」的悬停动画（柔光扫过 + 文字渐变）已取消，
   改为即时的图标浮起效果，因此不再保留大按钮的动画状态变量。 */
static int   g_capHover = 0;                   /* 0=无 1=最小化 2=关闭 */

static void GradRect(HDC hdc, const RECT& rc, COLORREF top, COLORREF bottom)
{
    int hgt = rc.bottom - rc.top;
    if (hgt <= 0) return;
    HGDIOBJ obr = GrabDcBrush(hdc);
    HBRUSH dcBrush = (HBRUSH)GetStockObject(DC_BRUSH);
    int i;
    for (i = 0; i < hgt; i++)
    {
        double t = (hgt > 1) ? (double)i / (hgt - 1) : 0;
        int r = (int)(GetRValue(top) + (GetRValue(bottom) - GetRValue(top)) * t);
        int g = (int)(GetGValue(top) + (GetGValue(bottom) - GetGValue(top)) * t);
        int b = (int)(GetBValue(top) + (GetBValue(bottom) - GetBValue(top)) * t);
        SetDCBrushColor(hdc, RGB(r, g, b));
        RECT line;
        line.left = rc.left; line.right = rc.right;
        line.top = rc.top + i; line.bottom = line.top + 1;
        FillRect(hdc, &line, dcBrush);
    }
    ReleaseDcBrush(hdc, obr);
}

/* 白色面板：圆角 + 浅蓝描边 */
static void DrawPanel(HDC hdc, const RECT& rc)
{
    if (SkinReady())
    {
        SkinDrawBox(hdc, SKIN_PANEL, rc, 8);
        return;
    }

    HBRUSH br = CreateSolidBrush(RGB(255, 255, 255));
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(160, 196, 232));
    HGDIOBJ ob = SelectObject(hdc, br);
    HGDIOBJ op = SelectObject(hdc, pen);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, S(6), S(6));
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

static void PanelTitle(HDC hdc, const RECT& rc, const wchar_t* text, COLORREF col)
{
    RECT tr = rc;
    tr.left += S(26);
    tr.top += S(6);
    tr.bottom = tr.top + S(22);
    SetBkMode(hdc, TRANSPARENT);

    /* 区块标题：前面一小块蓝方块 */
    RECT sq;
    sq.left = rc.left + S(13); sq.right = sq.left + S(5);
    sq.top = tr.top + (S(22) - S(12)) / 2; sq.bottom = sq.top + S(12);
    HBRUSH sb = CreateSolidBrush(RGB(58, 128, 202));
    FillRect(hdc, &sq, sb);
    DeleteObject(sb);

    SetTextColor(hdc, col);
    HGDIOBJ of = SelectObject(hdc, g_fBold);
    DrawTextW(hdc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, of);

    /* 标题下的浅蓝分隔线 */
    RECT ln;
    ln.left = rc.left + S(12); ln.right = rc.right - S(12);
    ln.top = tr.bottom + S(2); ln.bottom = ln.top + 1;
    HBRUSH lb = CreateSolidBrush(RGB(214, 231, 248));
    FillRect(hdc, &ln, lb);
    DeleteObject(lb);
}

/* 图标：6=硬盘 7=内存条 8=文件夹 9=放大镜(大) */
static void DrawIcon3(HDC hdc, int x, int y, int sz, int kind, COLORREF col)
{
    HPEN pen = CreatePen(PS_SOLID, 2, col);
    HGDIOBJ op = SelectObject(hdc, pen);
    HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    int cx = x + sz / 2, cy = y + sz / 2;

    switch (kind)
    {
    case 6:   /* 硬盘：圆角方框 + 底部横线 */
        RoundRect(hdc, x + 1, y + sz / 4, x + sz - 1, y + sz - sz / 5, 3, 3);
        MoveToEx(hdc, x + 3, y + sz - sz / 3, NULL);
        LineTo(hdc, x + sz - 3, y + sz - sz / 3);
        break;
    case 7:   /* 内存条：方框 + 引脚 */
        Rectangle(hdc, x + 1, y + sz / 4, x + sz - 1, y + sz - sz / 3);
        {
            int i;
            for (i = 0; i < 4; i++)
            {
                int px = x + 3 + i * (sz - 6) / 3;
                MoveToEx(hdc, px, y + sz - sz / 3, NULL);
                LineTo(hdc, px, y + sz - sz / 6);
            }
        }
        break;
    case 8:   /* 文件夹 */
        MoveToEx(hdc, x + 1, y + sz - 3, NULL);
        LineTo(hdc, x + 1, y + 3);
        LineTo(hdc, cx - 2, y + 3);
        LineTo(hdc, cx + 1, y + sz / 3);
        LineTo(hdc, x + sz - 1, y + sz / 3);
        LineTo(hdc, x + sz - 1, y + sz - 3);
        LineTo(hdc, x + 1, y + sz - 3);
        break;
    case 9:   /* 放大镜（粗） */
    {
        int r = sz / 3;
        Ellipse(hdc, cx - r, cy - r - sz / 8, cx + r, cy + r - sz / 8);
        MoveToEx(hdc, cx + r - 1, cy + r - sz / 8, NULL);
        LineTo(hdc, x + sz - 1, y + sz - 1);
        break;
    }
    default:
        Ellipse(hdc, x + 1, y + 1, x + sz - 1, y + sz - 1);
        break;
    }

    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(pen);
}

/* 扫描目标行按钮 */
/* ---- 扫描目标行的悬停下划线：定时轮询光标位置 ---- */
static HWND g_hoverRow = 0;
/* 大按钮悬停：底图里没有白光，悬停时才把霓虹亮边盖回去 */
static bool g_bigHover = false;

struct RowSubEntry { HWND h; LONG old; };
static RowSubEntry s_rowSub[8];
static int s_rowSubN = 0;

/* 悬停下划线：两端向面板底色渐隐的细线（纯 GDI，逐像素取色，无矩形色块） */
static void DrawRowUnderline(HDC hdc, int x1, int x2, int y, int th)
{
    int w = x2 - x1;
    if (w < 8 || th < 1) return;
    const int br0 = 240, bg0 = 246, bb0 = 252;   /* 按钮面板底色近似 */
    const int br1 = 44,  bg1 = 104, bb1 = 172;   /* 线条主色 */
    int x;
    HGDIOBJ obr = GrabDcBrush(hdc);
    HBRUSH dcBrush = (HBRUSH)GetStockObject(DC_BRUSH);
    for (x = 0; x < w; x++)
    {
        double t = (double)x / (double)(w - 1);
        double fin = 0.15, a;
        if (t < fin) a = t / fin;
        else if (t > 1.0 - fin) a = (1.0 - t) / fin;
        else a = 1.0;
        int rr = br0 + (int)((br1 - br0) * a + 0.5);
        int gg = bg0 + (int)((bg1 - bg0) * a + 0.5);
        int bb = bb0 + (int)((bb1 - bb0) * a + 0.5);
        SetDCBrushColor(hdc, RGB(rr, gg, bb));
        RECT r;
        r.left = x1 + x; r.right = r.left + 1;
        r.top = y; r.bottom = y + th;
        FillRect(hdc, &r, dcBrush);
    }
    ReleaseDcBrush(hdc, obr);
}

static void HookRowHover(HWND h)
{
    if (s_rowSubN >= 8) return;
    s_rowSub[s_rowSubN].h = h;
    s_rowSub[s_rowSubN].old = 0;
    s_rowSubN++;
}

/* 顶部页签悬停已改为即时切换（只有文字变色，没有过渡、没有光带），
   由 UpdateHoverByCursor 直接把 g_tabFade 置到 0/1 并重绘该按钮；
   这里保留空实现，让残留的 40ms 定时器在一帧内被收掉。 */
static bool TabHoverTick()
{
    int i;
    for (i = 0; i < 3; i++)
    {
        g_tabSweep[i] = 0.f;
        g_tabHold[i] = 0;
    }
    g_tabAnimOn = false;
    return false;
}

/* 悬停检测的"光标没动就跳过"缓存（见 UpdateHoverByCursor） */
static POINT s_hoverLastPt;
static bool  s_hoverValid = false;
static bool  s_hoverForce = true;
static int   s_hoverIdle = 0;

static void HoverForceRescan()
{
    s_hoverForce = true;
}

/* 光标此刻是不是落在主窗口的顶层窗口上。
   悬停检测原来是"光标在控件的屏幕矩形里就算悬停"，没管这个矩形上面
   有没有盖着别的窗口 —— 弹出设置/扫描/提示框时，鼠标在弹窗上移动，
   底下主界面的行按钮和页签照样跟着亮。8.2.3 起加这一道判断：
   顶层窗口不是主窗，就当"什么都没悬停"。 */
static bool CursorOnMainWindow(const POINT& pt)
{
    if (!g_hMain || !IsWindow(g_hMain) || !IsWindowVisible(g_hMain)) return false;
    HWND w = WindowFromPoint(pt);
    if (!w) return false;
    HWND root = GetAncestor(w, GA_ROOT);
    if (!root) return false;
    if (root == g_hMain) return true;
    return root == GetAncestor(g_hMain, GA_ROOT);
}

/* 把主界面所有悬停态清掉（弹窗盖上来 / 光标离开主窗时调用） */
static void HoverClearAll()
{
    if (g_hoverRow)
    {
        HWND oldH = g_hoverRow;
        g_hoverRow = 0;
        if (IsWindow(oldH)) InvalidateRect(oldH, NULL, FALSE);
    }
    if (g_tabHover >= 0)
    {
        int old = g_tabHover;
        g_tabHover = -1;
        for (int i = 0; i < 3; i++) { g_tabFade[i] = 0.f; g_tabSweep[i] = 0.f; g_tabHold[i] = 0; }
        if (old < 3 && g_hTab[old] && IsWindow(g_hTab[old]))
            InvalidateRect(g_hTab[old], NULL, FALSE);
    }
    if (g_bigHover)
    {
        g_bigHover = false;
        if (g_hBig && IsWindow(g_hBig)) InvalidateRect(g_hBig, NULL, FALSE);
    }
    if (g_capHover)
    {
        int oldBtn = g_capHover;
        g_capHover = 0;
        if (g_hMain && IsWindow(g_hMain))
        {
            RECT cr;
            CapBtnRect(oldBtn, &cr);
            InflateRect(&cr, DK(16), DKY(16));
            InvalidateRect(g_hMain, &cr, FALSE);
        }
    }
}

static void UpdateHoverByCursor(){
    POINT pt;
    pt.x = 0; pt.y = 0;
    if (!GetCursorPos(&pt)) return;

    /* 光标不在主窗口上（被弹窗遮住 / 跑到别的程序上）：直接清悬停，别去问控件矩形 */
    if (!CursorOnMainWindow(pt))
    {
        if (!s_hoverValid || s_hoverForce || pt.x != s_hoverLastPt.x || pt.y != s_hoverLastPt.y)
        {
            s_hoverLastPt = pt;
            s_hoverValid = true;
            s_hoverForce = false;
            s_hoverIdle = 0;
            HoverClearAll();
        }
        return;
    }

    /* 每 80ms 一次的悬停检测：鼠标没动时不必把 6 个行按钮 + 3 个页签 + 大按钮的
       屏幕矩形重新问一遍（每次十几趟内核调用）。位置没变就直接沿用上次结果；
       布局/可见性变化时用 HoverForceRescan() 立刻失效，另外每 12 次（约 1 秒）
       强制全量重算一次，窗口被外部移动后最多 1 秒自愈。 */
    if (!s_hoverForce && s_hoverValid &&
        pt.x == s_hoverLastPt.x && pt.y == s_hoverLastPt.y && s_hoverIdle < 12)
    {
        s_hoverIdle++;
        return;
    }
    s_hoverLastPt = pt;
    s_hoverValid = true;
    s_hoverForce = false;
    s_hoverIdle = 0;

    HWND hit = 0;
    int i;
    for (i = 0; i < s_rowSubN; i++)
    {
        RECT r;
        if (!GetWindowRect(s_rowSub[i].h, &r)) continue;
        if (pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom)
        {
            hit = s_rowSub[i].h;
            break;
        }
    }
    if (hit && !RowHoverAllowed((int)GetDlgCtrlID(hit))) hit = 0;
    if (hit != g_hoverRow)
    {
        HWND oldH = g_hoverRow;
        g_hoverRow = hit;
        if (oldH) InvalidateRect(oldH, NULL, FALSE);
        if (hit) InvalidateRect(hit, NULL, FALSE);
    }

    /* 顶部页签悬停：只把文字刷成黑色，不做任何动画（无渐变、无光带） */
    {
        int nt = -1;
        for (int i = 0; i < 3; i++)
        {
            if (!g_hTab[i] || !IsWindow(g_hTab[i]) || !IsWindowVisible(g_hTab[i])) continue;
            RECT tr;
            if (!GetWindowRect(g_hTab[i], &tr)) continue;
            if (pt.x >= tr.left && pt.x < tr.right && pt.y >= tr.top && pt.y < tr.bottom)
            {
                nt = i;
                break;
            }
        }
        if (nt != g_tabHover)
        {
            int old = g_tabHover;
            g_tabHover = nt;
            for (int i = 0; i < 3; i++)
            {
                g_tabFade[i] = (i == nt) ? 1.f : 0.f;
                g_tabSweep[i] = 0.f;
                g_tabHold[i] = 0;
            }
            if (old >= 0) InvalidateRect(g_hTab[old], NULL, FALSE);
            if (nt >= 0) InvalidateRect(g_hTab[nt], NULL, FALSE);
        }
    }

    /* 大按钮同上：光标在按钮矩形内才算悬停，变化时才重绘按钮 */
    if (g_hBig && IsWindow(g_hBig))
    {
        RECT br;
        bool over = false;
        if (GetWindowRect(g_hBig, &br))
            over = (pt.x >= br.left && pt.x < br.right && pt.y >= br.top && pt.y < br.bottom);
        /* 调试开关：设置环境变量 CLAMV_FORCE_HOVER 可强制进入悬停态，用于离屏核对效果 */
        static int s_forceHover = -1;
        if (s_forceHover < 0)
            s_forceHover = (GetEnvironmentVariableW(L"CLAMV_FORCE_HOVER", NULL, 0) > 0) ? 1 : 0;
        if (s_forceHover) over = true;
        if (over != g_bigHover)
        {
            g_bigHover = over;
            /* 无动画：进出悬停只是即时重绘（放大镜换成浮起版 / 白光盖回 / 撤掉） */
            InvalidateRect(g_hBig, NULL, FALSE);
        }
    }

    /* 标题栏两个窗口按钮（最小化 / 关闭）：同一套悬停动画 */
    if (g_hMain && IsWindow(g_hMain))
    {
        POINT cpt = pt;
        ScreenToClient(g_hMain, &cpt);
        int nc = 0;
        if (cpt.y >= 0 && cpt.y < DKY(90))
        {
            if (cpt.x >= DK(1655) && cpt.x <= DK(1762)) nc = 1;
            else if (cpt.x > DK(1868)) nc = 2;
        }
        if (nc != g_capHover)
        {
            int oldBtn = g_capHover;
            g_capHover = nc;
            /* 字形改色：把旧按钮和新按钮的区域都刷一遍（区域要盖住抹除框） */
            RECT cr;
            if (oldBtn) { CapBtnRect(oldBtn, &cr); InflateRect(&cr, DK(16), DKY(16)); InvalidateRect(g_hMain, &cr, FALSE); }
            if (nc)     { CapBtnRect(nc, &cr);     InflateRect(&cr, DK(16), DKY(16)); InvalidateRect(g_hMain, &cr, FALSE); }
        }
    }
}

/* ------------------------------------------------------------------
   行按钮悬停时的"图标浮起"：
   六个图标是烘焙在底图里的，代码没有单独素材。做法是预先用脚本把
   "图标 + 一小圈背景"裁下来、放大 8%、边缘羽化，做成带透明通道的小图
   （skin\lift-*.png，编进 exe），悬停时贴着原位叠上去，再在下方垫一道柔边投影。
   羽化过的边缘不留方框接缝，看起来就是图标自己浮起来了。
   ------------------------------------------------------------------ */
/* 行按钮是否允许出现悬停效果：停止按钮只在真的有任务在跑时才响应
   （空闲时没有可中止的任务，悬停不该给出"可按"的暗示） */
static bool RowHoverAllowed(int ctlId)
{
    if (ctlId == IDC_BTN_STOP) return g_stopActive;
    return true;
}

static void DrawRowIconLift(HDC hdc, int ctlId)
{
    SkinId id;
    int dl, dt;      /* 贴图左上角（设计稿坐标） */
    int ox, oy;      /* 行按钮自身左上角（设计稿坐标） */

    switch (ctlId)
    {
    /* ox/oy 取控件（热区）左上角：热区已向上、向左外扩，贴图不会被控件裁掉 */
    /* 行内容整体下移 10 设计像素后，贴图已按新底图重烤（画布即图标外扩 12px 的真实底图），
       dt/dl 即画布左上角设计坐标 */
    case IDC_BTN_FULL:   id = SKIN_LIFT_PC;   dl = 128; dt = 442; ox = 124; oy = 435; break;/* 我的电脑 */
    case IDC_BTN_QUICK:  id = SKIN_LIFT_DOC;  dl = 127; dt = 540; ox = 124; oy = 541; break;/* 我的文档 */
    case IDC_BTN_MEM:    id = SKIN_LIFT_MEM;  dl = 502; dt = 448; ox = 505; oy = 435; break;/* 我的内存 */
    case IDC_BTN_CUSTOM: id = SKIN_LIFT_CUS;  dl = 503; dt = 541; ox = 505; oy = 541; break;/* 自定义扫描 */
    case IDC_BTN_UPDATE: id = SKIN_LIFT_UPD;  dl = 863; dt = 444; ox = 852; oy = 435; break;/* 在线升级 */
    case IDC_BTN_STOP:   id = SKIN_LIFT_STOP; dl = 863; dt = 544; ox = 852; oy = 541; break;/* 停止 */
    default: return;
    }

    int w = 0, h = 0;
    if (!SkinSize(id, &w, &h)) return;

    int x = DK(dl) - DK(ox);
    int y = DKY(dt) - DKY(oy);
    int iw = DK(w), ih = DKY(h);

    /* 悬停时把贴图整体放大 1.12 倍（绕自身中心），做出"图标浮起"的体积感。
       贴图本身只有图标的透明通道、不含背景，放大只会让图标变大，
       不会盖住背景，因此不会出现方框。 */
    {
        const double LIFT_SCALE = 1.12;
        int nw = (int)(iw * LIFT_SCALE + 0.5);
        int nh = (int)(ih * LIFT_SCALE + 0.5);
        x -= (nw - iw) / 2;
        y -= (nh - ih) / 2;
        iw = nw; ih = nh;
    }

    /* 贴图自身已带柔边投影，这里不再另画 */
    RECT dst, src;
    SetRect(&dst, x, y, x + iw, y + ih);
    SetRect(&src, 0, 0, w, h);
    SkinDrawPartAlpha(hdc, id, dst, src, 255);
}

static void DrawRowButton(const DRAWITEMSTRUCT* d)
{
    HDC hdc = d->hDC;
    RECT rc = d->rcItem;
    bool dis = (d->itemState & ODS_DISABLED) != 0;
    bool down = (d->itemState & ODS_SELECTED) != 0;

    /* 底图模式：图标和底板都在底图里，只画主标题 + 说明两行字 */
    if (g_uiBmp)
    {
        CacheBlit(d->hwndItem, hdc, rc);
        /* 悬停：该行图标浮起（放大 + 投影）。热区比底图行高多出一圈，
           文字坐标用 ROW_TEXT_DY 补回来，和底图保持对齐。 */
        if (d->hwndItem == g_hoverRow && !dis && RowHoverAllowed((int)d->CtlID) && SkinHas(SKIN_LIFT_PC))
        {
            DrawRowIconLift(hdc, (int)d->CtlID);
        }
        /* 文字坐标按各自热区外扩的量补回来：上行 +28、下行 +21 设计像素，
           再加原来那 4 个像素，保证文字仍落在底图行里原来的位置 */
        const int ROW_TEXT_DY = DK((d->CtlID == IDC_BTN_FULL || d->CtlID == IDC_BTN_MEM ||
                                    d->CtlID == IDC_BTN_UPDATE) ? 32 : 25);
        /* 热区左边界也外扩过：第一列 -16、第三列 -18，文字 x 要补回来 */
        const int ROW_TEXT_DX = DK((d->CtlID == IDC_BTN_FULL || d->CtlID == IDC_BTN_QUICK) ? 16 :
                                   ((d->CtlID == IDC_BTN_UPDATE || d->CtlID == IDC_BTN_STOP) ? 18 : 0));
        wchar_t raw[128];
        GetWindowTextW(d->hwndItem, raw, 128);
        wchar_t mainText[128] = { 0 };
        wchar_t subText[128] = { 0 };
        {
            const wchar_t* lp = wcschr(raw, L'（');
            if (!lp) lp = wcschr(raw, L'(');
            int n = lp ? (int)(lp - raw) : lstrlenW(raw);
            if (n > 120) n = 120;
            memcpy(mainText, raw, n * sizeof(wchar_t));
            mainText[n] = 0;
            if (lp)
            {
                const wchar_t* rp = wcschr(lp, L'）');
                if (!rp) rp = wcschr(lp, L')');
                const wchar_t* st = lp + 1;
                int m = rp ? (int)(rp - st) : lstrlenW(st);
                if (m > 120) m = 120;
                if (m > 0) { memcpy(subText, st, m * sizeof(wchar_t)); subText[m] = 0; }
            }
        }
        SetBkMode(hdc, TRANSPARENT);
        int tx = rc.left + DK(130) + ROW_TEXT_DX;
        int fs = DK(g_lang == LANG_EN ? 32 : 38);
        HGDIOBJ o1 = SelectObject(hdc, FontPx(fs, true));
        {   /* 标题宽度自适应：超出按钮可用宽度就逐级缩小字号，避免英文长标题被裁掉 */
            SIZE szT; szT.cx = 0; szT.cy = 0;
            GetTextExtentPoint32W(hdc, mainText, lstrlenW(mainText), &szT);
            int avail = rc.right - tx - DK(10);
            int minFs = DK(22);
            while (szT.cx > avail && fs > minFs)
            {
                fs -= 2;
                SelectObject(hdc, FontPx(fs, true));
                GetTextExtentPoint32W(hdc, mainText, lstrlenW(mainText), &szT);
            }
        }
        SetTextColor(hdc, dis ? RGB(178, 188, 200) : RGB(16, 60, 116));
        RECT t1 = rc;
        t1.left = tx;
        if (subText[0])
        {
            t1.top = rc.top + ROW_TEXT_DY - DK(3); t1.bottom = rc.top + ROW_TEXT_DY + DK(41);
        }
        else
        {   /* 单行标题：热区上下多出来的一圈要扣掉，保持原来的垂直居中位置 */
            t1.top = rc.top + ROW_TEXT_DY; t1.bottom = rc.top + ROW_TEXT_DY + DK(76);
        }
        DrawTextW(hdc, mainText, -1, &t1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        /* 悬停：标题文字下方一条两端渐隐的细下划线 */
        if (d->hwndItem == g_hoverRow && mainText[0] && !dis && RowHoverAllowed((int)d->CtlID))
        {
            SIZE sz;
            sz.cx = 0; sz.cy = 0;
            GetTextExtentPoint32W(hdc, mainText, lstrlenW(mainText), &sz);
            int mid = (t1.top + t1.bottom) / 2;
            (void)mid;
            int uy;
            if (subText[0])
                uy = rc.top + ROW_TEXT_DY + DK(70);      /* 有说明小字时，画在小字下方 */
            else
                uy = rc.top + ROW_TEXT_DY + DK(64);      /* 单行标题：字底下方约 7px */
            if (uy + DK(3) > rc.bottom - DK(2)) uy = rc.bottom - DK(2) - DK(3);
            DrawRowUnderline(hdc, tx + DK(6), tx + sz.cx - DK(6), uy, DK(3));
        }
        SelectObject(hdc, o1);

        if (subText[0])
        {
            HGDIOBJ o2 = SelectObject(hdc, FontPx(DK(23), false));
            SetTextColor(hdc, RGB(96, 122, 156));
            RECT t2 = rc;
            t2.left = tx; t2.top = rc.top + ROW_TEXT_DY + DK(39); t2.bottom = rc.top + ROW_TEXT_DY + DK(73);
            DrawTextW(hdc, subText, -1, &t2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            SelectObject(hdc, o2);
        }
        return;
    }

    COLORREF top, bot, txt;
    int kind = 8;

    if (dis) { top = RGB(250, 252, 254); bot = RGB(246, 249, 252); txt = RGB(178, 188, 200); }
    else if (down) { top = RGB(214, 234, 250); bot = RGB(200, 224, 246); txt = RGB(16, 58, 108); }
    else { top = RGB(255, 255, 255); bot = RGB(252, 254, 255); txt = RGB(24, 72, 126); }

    switch ((int)d->CtlID)
    {
    case IDC_BTN_FULL:   kind = 6; break;   /* 我的电脑 -> 全盘 */
    case IDC_BTN_QUICK:  kind = 8; break;   /* 我的文档 -> 快速 */
    case IDC_BTN_MEM:    kind = 7; break;   /* 我的内存 */
    case IDC_BTN_CUSTOM: kind = 8; break;   /* 自定义 */
    }

    if (SkinReady())
        SkinDrawBox(hdc, down ? SKIN_ROW_DOWN : SKIN_ROW, rc, 6);
    else
        FillGradRound(hdc, rc, top, bot, S(6), true);

    /* 图标：略大，垂直居中 */
    DrawIcon3(hdc, rc.left + S(12), rc.top + (rc.bottom - rc.top - S(22)) / 2, S(22), kind,
              dis ? RGB(186, 194, 204) : RGB(48, 108, 180));

    /* 文字：主标题 + 括号内的说明做第二行小灰字（效果图的双行观感） */
    wchar_t raw[128];
    GetWindowTextW(d->hwndItem, raw, 128);
    wchar_t mainText[128] = { 0 };
    wchar_t subText[128] = { 0 };
    {
        const wchar_t* lp = wcschr(raw, L'（');
        if (!lp) lp = wcschr(raw, L'(');
        int n = lp ? (int)(lp - raw) : lstrlenW(raw);
        if (n > 120) n = 120;
        memcpy(mainText, raw, n * sizeof(wchar_t));
        mainText[n] = 0;
        if (lp)
        {
            const wchar_t* rp = wcschr(lp, L'）');
            if (!rp) rp = wcschr(lp, L')');
            const wchar_t* st = lp + 1;
            int m = rp ? (int)(rp - st) : lstrlenW(st);
            if (m > 120) m = 120;
            if (m > 0) { memcpy(subText, st, m * sizeof(wchar_t)); subText[m] = 0; }
        }
    }

    SetBkMode(hdc, TRANSPARENT);
    int tx = rc.left + S(44);
    if (subText[0])
    {
        SetTextColor(hdc, txt);
        HGDIOBJ of1 = SelectObject(hdc, g_fUI);
        RECT t1 = rc;
        t1.left = tx; t1.top = rc.top + S(5); t1.bottom = rc.top + S(24);
        DrawTextW(hdc, mainText, -1, &t1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(hdc, of1);

        SetTextColor(hdc, dis ? RGB(190, 198, 208) : RGB(122, 146, 176));
        HGDIOBJ of2 = SelectObject(hdc, g_fSmall);
        RECT t2 = rc;
        t2.left = tx; t2.top = rc.top + S(21); t2.bottom = rc.bottom - S(3);
        DrawTextW(hdc, subText, -1, &t2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(hdc, of2);
    }
    else
    {
        SetTextColor(hdc, txt);
        HGDIOBJ of = SelectObject(hdc, g_fUI);
        RECT tr = rc;
        tr.left = tx;
        DrawTextW(hdc, mainText, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(hdc, of);
    }
}

/* 主按钮：查杀病毒木马 */
static void DrawBigButton(const DRAWITEMSTRUCT* d)
{
    HDC hdc = d->hDC;
    RECT rc = d->rcItem;
    bool dis = (d->itemState & ODS_DISABLED) != 0;
    bool down = (d->itemState & ODS_SELECTED) != 0;

    /* 底图模式：玻璃按钮整块在底图里，只写字 */
    if (g_uiBmp)
    {
        CacheBlit(d->hwndItem, hdc, rc);
        /* 底图里按钮是"无白光"版本：鼠标移上去才把白色霓虹亮边盖回来 */
        if (g_bigHover && !dis && SkinHas(SKIN_BTN_GLOW))
        {
            RECT gr;
            gr.left = DK(1226); gr.top = DKY(478);
            gr.right = DK(1826); gr.bottom = DKY(656);
            SkinDrawStretch(hdc, SKIN_BTN_GLOW, gr);
        }
        /* 悬停时左侧放大镜换成"浮起"版：只放大、不带扫光等动画 */
        if (g_bigHover && !dis)
        {
            int w = 0, h = 0;
            if (SkinSize(SKIN_LIFT_MAG, &w, &h))
            {
                const double LIFT_SCALE = 1.12;
                /* 绕放大镜图标自身中心（设计稿 1350,571）放大，图标不会跑位。
                   贴图画布左上在设计稿 (1264,508)，所以图标中心在贴图内的相对位置是
                   (86,63.5) 设计像素，按贴图实际缩放比例折算，避免图标偏出中心。 */
                int cx = DK(1350) - DK(1248);
                int cy = DKY(571) - DKY(490);
                int nw = (int)(DK(w) * LIFT_SCALE + 0.5);
                int nh = (int)(DKY(h) * LIFT_SCALE + 0.5);
                int x = cx - (int)(86.0 * nw / w + 0.5);
                int y = cy - (int)(63.0 * nh / h + 0.5);
                RECT dst, src;
                SetRect(&dst, x, y, x + nw, y + nh);
                SetRect(&src, 0, 0, w, h);
                SkinDrawPartAlpha(hdc, SKIN_LIFT_MAG, dst, src, 255);
            }
        }
        wchar_t t[64];
        GetWindowTextW(d->hwndItem, t, 64);
        SetBkMode(hdc, TRANSPARENT);
        /* 去掉悬停动画：文字默认纯白、禁用变灰；
           悬停时与页签、标题栏最小化/关闭按钮统一用纯黑 RGB(0,0,0) */
        SetTextColor(hdc, dis ? RGB(190, 200, 212)
                              : (g_bigHover ? RGB(0, 0, 0) : RGB(255, 255, 255)));
        HGDIOBJ ofb = SelectObject(hdc, FontPx(DK(56), true));
        RECT tb = rc;
        tb.left += DK(120);
        DrawTextW(hdc, t, -1, &tb, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(hdc, ofb);
        return;
    }

    COLORREF top, bot;
    if (dis) { top = RGB(232, 238, 246); bot = RGB(214, 224, 238); }
    else if (down) { top = RGB(30, 92, 164); bot = RGB(18, 66, 130); }
    else { top = RGB(86, 162, 228); bot = RGB(24, 106, 186); }

    if (SkinReady())
        SkinDrawBox(hdc, down ? SKIN_BIG_DOWN : SKIN_BIG, rc, 14);
    else
        FillGradRound(hdc, rc, top, bot, S(8), true);

    /* 纯自绘时补一条上部高光（贴图里已含玻璃高光） */
    if (!SkinReady() && !dis)
    {
        SaveDC(hdc);
        BeginPath(hdc);
        RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, S(8), S(8));
        EndPath(hdc);
        SelectClipPath(hdc, RGN_AND);
        RECT hl = rc;
        hl.bottom = rc.top + (rc.bottom - rc.top) * 45 / 100;
        GradRect(hdc, hl, RGB(150, 200, 244), RGB(92, 162, 226));
        RestoreDC(hdc, -1);
    }

    int isz = S(40);
    int ix = rc.left + S(26);
    int iy = rc.top + (rc.bottom - rc.top - isz) / 2 - S(6);
    DrawIcon3(hdc, ix, iy, isz, 9, dis ? RGB(160, 170, 182) : RGB(255, 255, 255));

    SetBkMode(hdc, TRANSPARENT);
    /* 与皮肤分支一致：悬停时文字转纯黑 RGB(0,0,0) */
    SetTextColor(hdc, dis ? RGB(150, 160, 172)
                          : (g_bigHover ? RGB(0, 0, 0) : RGB(255, 255, 255)));
    HGDIOBJ of = SelectObject(hdc, g_fBig);
    RECT tr = rc;
    tr.left += S(86);
    tr.right -= S(10);
    DrawTextW(hdc, L"查杀病毒木马", -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, of);
}

/* 小号链接/次按钮：在线升级、停止 */
static void DrawSmallButton(const DRAWITEMSTRUCT* d)
{
    HDC hdc = d->hDC;
    RECT rc = d->rcItem;
    bool dis = (d->itemState & ODS_DISABLED) != 0;
    bool down = (d->itemState & ODS_SELECTED) != 0;

    COLORREF top, bot, txt;
    if (dis) { top = RGB(250, 252, 254); bot = RGB(242, 246, 251); txt = RGB(180, 188, 200); }
    else if (down) { top = RGB(206, 226, 248); bot = RGB(188, 212, 242); txt = RGB(16, 58, 108); }
    else { top = RGB(255, 255, 255); bot = RGB(228, 242, 254); txt = RGB(26, 96, 164); }

    if (SkinReady())
        SkinDrawBox(hdc, down ? SKIN_SMALL_DOWN : SKIN_SMALL, rc, 8);
    else
        FillGradRound(hdc, rc, top, bot, S(6), true);
    wchar_t text[128];
    GetWindowTextW(d->hwndItem, text, 128);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, txt);
    HGDIOBJ of = SelectObject(hdc, g_fUI);
    RECT tr = rc;
    DrawTextW(hdc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, of);
}

/* 面板内的子页签：查杀结果 / 运行日志 */
static void DrawSubTab(const DRAWITEMSTRUCT* d)
{
    HDC hdc = d->hDC;
    RECT rc = d->rcItem;
    int idx = (int)d->CtlID - IDC_SUBTAB_LIST;
    bool sel = (idx == g_subSel);

    /* 未选中：浅蓝底 + 蓝字；选中：白底 + 底部蓝色指示条 + 粗体深蓝字 */
    if (sel)
    {
        HBRUSH br = CreateSolidBrush(RGB(255, 255, 255));
        FillRect(hdc, &rc, br);
        DeleteObject(br);

        RECT ind;
        ind.left = rc.left + S(6); ind.right = rc.right - S(6);
        ind.top = rc.bottom - S(2); ind.bottom = rc.bottom;
        HBRUSH ib = CreateSolidBrush(RGB(52, 128, 200));
        FillRect(hdc, &ind, ib);
        DeleteObject(ib);
    }
    else
    {
        HBRUSH br = CreateSolidBrush(RGB(232, 243, 253));
        FillRect(hdc, &rc, br);
        DeleteObject(br);
        RECT ln;
        ln.left = rc.left; ln.right = rc.right;
        ln.top = rc.bottom - 1; ln.bottom = rc.bottom;
        HBRUSH lb = CreateSolidBrush(RGB(210, 229, 246));
        FillRect(hdc, &ln, lb);
        DeleteObject(lb);
    }

    wchar_t text[64];
    GetWindowTextW(d->hwndItem, text, 64);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, sel ? RGB(18, 82, 152) : RGB(72, 108, 148));
    HGDIOBJ of = SelectObject(hdc, sel ? g_fBold : g_fUI);
    RECT tr = rc;
    DrawTextW(hdc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, of);
}

/* 7.5：结果区的小扁平按钮（筛选 / 一键隔离）。
   不能复用 DrawRowButton —— 它走 CacheBlit 贴底图，位置对不上会糊。 */
static void DrawFlatButton(const DRAWITEMSTRUCT* d)
{
    HDC hdc = d->hDC;
    RECT rc = d->rcItem;
    bool dis  = (d->itemState & ODS_DISABLED) != 0;
    bool down = (d->itemState & ODS_SELECTED) != 0;
    bool treat = (d->CtlID == IDC_TREAT_BTN);

    /* 白底（和卡片同色），避免露出底图像素 */
    HBRUSH wb = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(hdc, &rc, wb);
    DeleteObject(wb);

    RECT r = rc;
    InflateRect(&r, -S(1), -S(1));

    COLORREF bd, fg;
    if (dis)
    {
        bd = RGB(214, 222, 232); fg = RGB(168, 178, 190);
        HBRUSH br = CreateSolidBrush(RGB(246, 248, 251));
        FillRect(hdc, &r, br);
        DeleteObject(br);
    }
    else if (treat)
    {
        /* 处置类按钮：淡蓝实底，hover 加深一点 */
        bd = RGB(150, 188, 228);
        fg = RGB(18, 82, 152);
        HBRUSH br = CreateSolidBrush(down ? RGB(206, 228, 248) : RGB(232, 243, 253));
        FillRect(hdc, &r, br);
        DeleteObject(br);
    }
    else
    {
        bd = RGB(198, 216, 235);
        fg = RGB(60, 96, 136);
        HBRUSH br = CreateSolidBrush(down ? RGB(236, 244, 252) : RGB(255, 255, 255));
        FillRect(hdc, &r, br);
        DeleteObject(br);
    }

    /* 圆角描边 */
    {
        int rad = S(8);
        HPEN pen = CreatePen(PS_SOLID, 1, bd);
        HGDIOBJ op = SelectObject(hdc, pen);
        HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        RoundRect(hdc, r.left, r.top, r.right, r.bottom, rad, rad);
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(pen);
    }

    wchar_t text[128];
    GetWindowTextW(d->hwndItem, text, 128);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, fg);
    HGDIOBJ of = SelectObject(hdc, g_fUI);
    RECT tr = r;
    tr.left += S(6); tr.right -= S(6);
    DrawTextW(hdc, text, -1, &tr,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(hdc, of);
}

/* 顶部页签悬停：只把文字刷成黑色，不做扫光动画（原 DrawSheenBand 已移除） */

/* 标题栏两个窗口按钮的客户区矩形（与 WM_LBUTTONDOWN 里判定的热区一致） */
static void CapBtnRect(int which, RECT* r)
{
    RECT rc;
    rc.left = 0; rc.top = 0; rc.right = DK(1942); rc.bottom = DKY(90);
    if (g_hMain && IsWindow(g_hMain)) GetClientRect(g_hMain, &rc);
    if (which == 2) SetRect(r, DK(1866), DKY(18), rc.right - DK(6), DKY(88));
    else            SetRect(r, DK(1655), DKY(18), DK(1765), DKY(88));
}

/* 标题栏两个窗口按钮的悬停光带：画在父窗口 DC 上（不写进底图缓存），
   WM_PAINT 与 WM_PRINTCLIENT 都走这里，截屏/打印出来一致 */
/* 标题栏两个窗口按钮：悬停时不加动画，直接把烘焙在底图里的白色字形
   改成黑色。底图里的字形是"白芯 + 一圈深色描边"，没法直接变色，
   所以先用按钮内部底色把这块抹平（按上下两点的纵向渐变填充），
   再在同样位置画黑色字形。 */
static void EraseGlyphBox(HDC hdc, int x1, int y1, int x2, int y2)
{
    if (x2 <= x1 || y2 <= y1) return;
    int mx = x1 + (x2 - x1) / 2;
    COLORREF cTop = GetPixel(hdc, mx, y1 - 2);
    COLORREF cBot = GetPixel(hdc, mx, y2 + 1);
    if (cTop == CLR_INVALID) cTop = RGB(40, 117, 210);
    if (cBot == CLR_INVALID) cBot = cTop;
    int r0 = GetRValue(cTop), g0 = GetGValue(cTop), b0 = GetBValue(cTop);
    int r1 = GetRValue(cBot), g1 = GetGValue(cBot), b1 = GetBValue(cBot);
    int hgt = y2 - y1;
    int y;
    HGDIOBJ obr = GrabDcBrush(hdc);
    HBRUSH dcBrush = (HBRUSH)GetStockObject(DC_BRUSH);
    for (y = 0; y < hgt; y++)
    {
        double t = (hgt > 1) ? (double)y / (double)(hgt - 1) : 0.0;
        COLORREF c = RGB(r0 + (int)((r1 - r0) * t + 0.5),
                         g0 + (int)((g1 - g0) * t + 0.5),
                         b0 + (int)((b1 - b0) * t + 0.5));
        SetDCBrushColor(hdc, c);
        RECT rr;
        rr.left = x1; rr.right = x2; rr.top = y1 + y; rr.bottom = y1 + y + 1;
        FillRect(hdc, &rr, dcBrush);
    }
    ReleaseDcBrush(hdc, obr);
}

/* 悬停时画黑色 − / ×（which：1=最小化 2=关闭） */
static void DrawCapGlyph(HDC hdc)
{
    if (!g_capHover) return;
    COLORREF ink = RGB(0, 0, 0);
    if (g_capHover == 2)
    {
        /* 叉号：底图白色字形（含描边）约 1297..1320 × 18..41（设备像素） */
        int cx = DK(1882), cy = DKY(42);
        int hx = DK(18), hy = DKY(18);
        EraseGlyphBox(hdc, cx - hx, cy - hy, cx + hx, cy + hy);
        int r = DK(12);
        HPEN pen = CreatePen(PS_SOLID, DK(7), ink);
        HGDIOBJ op = SelectObject(hdc, pen);
        MoveToEx(hdc, cx - r, cy - r, NULL); LineTo(hdc, cx + r, cy + r);
        MoveToEx(hdc, cx + r, cy - r, NULL); LineTo(hdc, cx - r, cy + r);
        SelectObject(hdc, op);
        DeleteObject(pen);
    }
    else
    {
        /* 减号：底图白色字形（含描边）约 1193..1218 × 28..36（设备像素） */
        int cx = DK(1734), cy = DKY(46);
        int hx = DK(15), hy = DKY(8);
        EraseGlyphBox(hdc, cx - hx, cy - hy, cx + hx, cy + hy);
        int r = DK(14);
        HPEN pen = CreatePen(PS_SOLID, DK(7), ink);
        HGDIOBJ op = SelectObject(hdc, pen);
        MoveToEx(hdc, cx - r, cy, NULL);
        LineTo(hdc, cx + r, cy);
        SelectObject(hdc, op);
        DeleteObject(pen);
    }
}

/* 顶部标签页 */
static void DrawTabButton(const DRAWITEMSTRUCT* d)
{
    HDC hdc = d->hDC;
    RECT rc = d->rcItem;
    int idx = (int)d->CtlID - IDC_TAB_MAIN;
    bool sel = (idx == 0 || idx == g_tabSel);

    /* 底图模式：标签形状由底图提供，这里只写字 */
    if (g_uiBmp)
    {
        wchar_t t[64];
        GetWindowTextW(d->hwndItem, t, 64);
        CacheBlit(d->hwndItem, hdc, rc);

        SetBkMode(hdc, TRANSPARENT);
        if (sel)
        {
            SetTextColor(hdc, RGB(16, 56, 110));
        }
        else
        {
            /* 悬停时直接变黑（无过渡动画） */
            bool hov = (idx >= 0 && idx < 3 && g_tabFade[idx] > 0.5f);
            SetTextColor(hdc, hov ? RGB(0, 0, 0) : RGB(255, 255, 255));
        }
        HGDIOBJ of = SelectObject(hdc, FontPx(DK(30), true));
        RECT tr = rc;
        DrawTextW(hdc, t, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(hdc, of);
        return;
    }

    if (SkinReady())
    {
        RECT tr2 = rc;
        tr2.bottom += S(4);
        SkinDrawBox(hdc, sel ? SKIN_TAB_ACTIVE : SKIN_TAB_NORMAL, tr2, 12);
        if (sel)
        {
            RECT r = rc;
            r.top = rc.bottom - S(3);
            HBRUSH wb = CreateSolidBrush(RGB(255, 255, 255));
            FillRect(hdc, &r, wb);
            DeleteObject(wb);
        }
    }
    else if (sel)
    {
        HBRUSH br = CreateSolidBrush(RGB(255, 255, 255));
        HGDIOBJ ob = SelectObject(hdc, br);
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(150, 188, 228));
        HGDIOBJ op = SelectObject(hdc, pen);
        RoundRect(hdc, rc.left, rc.top - S(2), rc.right, rc.bottom + S(6), S(6), S(6));
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(br);
        DeleteObject(pen);
        RECT r = rc;
        r.top = rc.bottom - S(4);
        HBRUSH wb = CreateSolidBrush(RGB(255, 255, 255));
        FillRect(hdc, &r, wb);
        DeleteObject(wb);
    }
    else
    {
        GradRect(hdc, rc, RGB(126, 178, 232), RGB(88, 150, 214));
        /* 顶部高光 */
        RECT hl = rc;
        hl.bottom = rc.top + (rc.bottom - rc.top) / 2;
        GradRect(hdc, hl, RGB(158, 202, 242), RGB(120, 174, 230));
        RECT sep;
        sep.left = rc.right - 1; sep.right = rc.right;
        sep.top = rc.top + S(6); sep.bottom = rc.bottom - S(6);
        HBRUSH sb = CreateSolidBrush(RGB(84, 142, 202));
        FillRect(hdc, &sep, sb);
        DeleteObject(sb);
    }

    wchar_t text[64];
    GetWindowTextW(d->hwndItem, text, 64);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, sel ? RGB(20, 88, 166) : RGB(255, 255, 255));
    HGDIOBJ of = SelectObject(hdc, sel ? g_fBold : g_fUI);
    RECT tr = rc;
    DrawTextW(hdc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, of);
}

/* 右下角产品插图：显示器 + 绿色安全徽章（纯自绘，不用位图） */
static void DrawProductArt(HDC hdc, int x, int y, int w, int h)
{
    /* 显示器外框（按高度定宽，保证 4:3 且不溢出面板） */
    int mh = h * 74 / 100;
    int mw = mh * 4 / 3;
    int mx = x + (w - mw) / 2;
    int my = y + S(2);
    RECT mr;
    mr.left = mx; mr.right = mx + mw;
    mr.top = my; mr.bottom = my + mh;
    FillGradRound(hdc, mr, RGB(242, 246, 251), RGB(210, 224, 240), S(5), true);

    /* 屏幕 */
    RECT sr = mr;
    sr.left += S(4); sr.right -= S(4); sr.top += S(4); sr.bottom -= S(5);
    FillGradRound(hdc, sr, RGB(52, 124, 202), RGB(20, 72, 140), S(2), false);
    RECT gl = sr;
    gl.bottom = sr.top + (sr.bottom - sr.top) / 2;
    GradRect(hdc, gl, RGB(104, 166, 226), RGB(58, 130, 198));

    /* 屏幕上的一块白色窗口 */
    RECT wn;
    wn.left = sr.left + S(7); wn.right = sr.right - S(7);
    wn.top = sr.top + S(7); wn.bottom = sr.bottom - S(9);
    HBRUSH wb = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(hdc, &wn, wb);
    DeleteObject(wb);
    RECT tl;
    tl.left = wn.left; tl.right = wn.right;
    tl.top = wn.top; tl.bottom = tl.top + S(5);
    HBRUSH tb = CreateSolidBrush(RGB(206, 226, 246));
    FillRect(hdc, &tl, tb);
    DeleteObject(tb);

    /* 底座 */
    HBRUSH sb = CreateSolidBrush(RGB(198, 212, 228));
    RECT st;
    st.left = mx + mw / 2 - S(8); st.right = mx + mw / 2 + S(8);
    st.top = mr.bottom; st.bottom = mr.bottom + S(7);
    FillRect(hdc, &st, sb);
    RECT bs;
    bs.left = mx + mw / 2 - S(20); bs.right = mx + mw / 2 + S(20);
    bs.top = st.bottom; bs.bottom = st.bottom + S(3);
    FillRect(hdc, &bs, sb);
    DeleteObject(sb);

    /* 绿色安全徽章（压在显示器右下角） */
    int bd = h * 34 / 100;
    int bx = x + w - bd - S(4);
    int by = y + h - bd;
    HBRUSH gb = CreateSolidBrush(RGB(70, 176, 96));
    HPEN gp = CreatePen(PS_SOLID, 1, RGB(44, 142, 70));
    HGDIOBJ ob = SelectObject(hdc, gb);
    HGDIOBJ op = SelectObject(hdc, gp);
    Ellipse(hdc, bx, by, bx + bd, by + bd);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(gb);
    DeleteObject(gp);

    HPEN wp = CreatePen(PS_SOLID, S(2), RGB(255, 255, 255));
    HGDIOBJ o2 = SelectObject(hdc, wp);
    MoveToEx(hdc, bx + bd * 28 / 100, by + bd * 52 / 100, NULL);
    LineTo(hdc, bx + bd * 44 / 100, by + bd * 68 / 100);
    LineTo(hdc, bx + bd * 74 / 100, by + bd * 34 / 100);
    SelectObject(hdc, o2);
    DeleteObject(wp);
}

/* 面板一里的浅蓝高光带（列表行与大按钮嵌在里面） */
static void DrawScanBand(HDC hdc)
{
    RECT b;
    b.left = g_p1.left + S(10);
    b.right = g_p1.right - S(10);
    b.top = g_p1.top + S(10);
    b.bottom = b.top + S(236);

    if (SkinReady())
    {
        SkinDrawBox(hdc, SKIN_BAND, b, 8);
        return;
    }

    FillGradRound(hdc, b, RGB(238, 247, 255), RGB(206, 229, 250), S(5), true);

    /* 带内顶部一条高光，底部一条暗线 */
    RECT hl;
    hl.left = b.left + S(2); hl.right = b.right - S(2);
    hl.top = b.top + S(2); hl.bottom = hl.top + 1;
    HBRUSH hb = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(hdc, &hl, hb);
    DeleteObject(hb);

    RECT dl;
    dl.left = b.left + S(2); dl.right = b.right - S(2);
    dl.top = b.bottom - S(3); dl.bottom = dl.top + 1;
    HBRUSH db = CreateSolidBrush(RGB(178, 208, 238));
    FillRect(hdc, &dl, db);
    DeleteObject(db);
}

/* 顶栏 + 标签条 + 内容背景 + 三块面板标题 */
static void PaintChrome3(HDC hdc, int W, int H)
{
    RECT rcAll;
    rcAll.left = 0; rcAll.top = 0; rcAll.right = W; rcAll.bottom = H;

    int hdrH = S(g_hdrH);
    int tabH = S(34);

    /* 顶栏：白 → 淡蓝的浅色标题区 */
    RECT rh;
    rh.left = 0; rh.right = W; rh.top = 0; rh.bottom = hdrH;
    if (SkinReady()) SkinDrawStretch(hdc, SKIN_TITLEBAR, rh);
    else GradRect(hdc, rh, RGB(255, 255, 255), RGB(206, 231, 252));

    /* 顶栏装饰弧线（有贴图时弧线已在底图里） */
    if (!SkinReady())
    {
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(186, 216, 244));
        HGDIOBJ op = SelectObject(hdc, pen);
        HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        int i;
        for (i = 0; i < 3; i++)
            Arc(hdc, W - S(520) + i * S(30), -S(60) + i * S(26),
                W - S(120) + i * S(30), S(120) + i * S(26),
                W - S(520), S(10), W - S(300), S(60));
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(pen);
    }

    /* 图标 + 产品名 */
    int iy = (hdrH - S(44)) / 2;
    DrawShieldSmooth(hdc, S(16), iy, S(44));

    SetBkMode(hdc, TRANSPARENT);
    HGDIOBJ of = SelectObject(hdc, g_fLogo);
    SetTextColor(hdc, RGB(18, 84, 158));
    RECT tr;
    tr.left = S(70); tr.right = S(70) + S(320); tr.top = S(8); tr.bottom = hdrH - S(18);
    DrawTextW(hdc, APP_NAME, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* 版本号紧跟在产品名后，间隔与 “ClamAV Guard” 之间的词间距一致 */
    SIZE szName;
    GetTextExtentPoint32W(hdc, APP_NAME, lstrlenW(APP_NAME), &szName);
    SIZE szSpace;
    GetTextExtentPoint32W(hdc, L" ", 1, &szSpace);

    SelectObject(hdc, g_fBig);
    SetTextColor(hdc, RGB(146, 190, 232));
    RECT vr;
    vr.left = S(70) + szName.cx + szSpace.cx;
    vr.right = vr.left + S(70); vr.top = S(4); vr.bottom = hdrH - S(18);
    DrawTextW(hdc, APP_VER, -1, &vr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    SelectObject(hdc, g_fSmall);
    SetTextColor(hdc, RGB(84, 122, 162));
    tr.left = S(72); tr.top = hdrH - S(30); tr.right = S(72) + S(420); tr.bottom = hdrH - S(8);
    DrawTextW(hdc, L"病毒扫描 · 病毒库升级 · 隔离区 · 绿色免安装", -1, &tr,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* 右侧库信息 */
    std::wstring l1 = L"病毒库 " + (g_scan.sigs.empty() ? std::wstring(L"-") : g_scan.sigs);
    if (g_scan.knownViruses > 0) l1 += L"（特征 " + FormatThousands(g_scan.knownViruses) + L" 条）";
    std::wstring l2 = L"引擎 " + (g_scan.engine.empty() ? std::wstring(L"-") : g_scan.engine);
    l2 += L"    库时间 " + (g_scan.sigDate.empty() ? std::wstring(L"-") : DateCn(g_scan.sigDate));

    SelectObject(hdc, g_fUI);
    SetTextColor(hdc, RGB(22, 70, 132));
    RECT r1;
    r1.left = W - S(420); r1.right = W - S(28);
    r1.top = S(18); r1.bottom = S(18) + S(20);
    DrawTextW(hdc, l1.c_str(), -1, &r1, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    RECT r2 = r1;
    r2.top += S(20); r2.bottom += S(20);
    SelectObject(hdc, g_fSmall);
    SetTextColor(hdc, RGB(80, 112, 152));
    DrawTextW(hdc, l2.c_str(), -1, &r2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, of);

    /* 顶栏下沿蓝线 */
    RECT rb;
    rb.left = 0; rb.right = W; rb.top = hdrH; rb.bottom = hdrH + S(2);
    HBRUSH bb = CreateSolidBrush(RGB(120, 170, 222));
    FillRect(hdc, &rb, bb);
    DeleteObject(bb);

    /* 标签条底色 */
    RECT rt;
    rt.left = 0; rt.right = W; rt.top = hdrH + S(2); rt.bottom = hdrH + tabH;
    GradRect(hdc, rt, RGB(232, 244, 254), RGB(214, 234, 251));

    /* 7.5.3：页签取消，这条带子只放一行"当前页"文字（与底图模式的卡片标题同一口径） */
    {
        HGDIOBJ ofT = SelectObject(hdc, g_fBold);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, RGB(20, 74, 126));
        RECT tt;
        tt.left = S(30); tt.right = W - S(30);
        tt.top = rt.top; tt.bottom = rt.bottom;
        DrawTextW(hdc, LS(L"安全中心", L"Security Center"), -1, &tt,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(hdc, ofT);
    }

    /* 内容区背景：加深的天蓝，让白色面板浮起来（贴近效果图） */
    RECT rc;
    rc.left = 0; rc.right = W; rc.top = hdrH + tabH; rc.bottom = H;
    GradRect(hdc, rc, RGB(226, 240, 253), RGB(198, 221, 246));

    /* 两块面板（查杀结果与运行日志合并成一块，靠子页签切换） */
    DrawPanel(hdc, g_p1);
    DrawPanel(hdc, g_p2);

    /* 页签行底部分隔线 */
    {
        RECT ln;
        ln.left = g_p2.left + S(8); ln.right = g_p2.right - S(8);
        ln.top = g_p2.top + S(36); ln.bottom = ln.top + 1;
        HBRUSH lb = CreateSolidBrush(RGB(219, 234, 249));
        FillRect(hdc, &ln, lb);
        DeleteObject(lb);
    }

    /* 面板一顶部浅蓝高光带（扫描目标行 + 大按钮都嵌在里面） */
    DrawScanBand(hdc);

    /* 面板一底部：安全建议 / 服务状态 两栏 + 产品插图 */
    {
        int bandBottom = g_p1.top + S(256);
        int topY = bandBottom + S(9);
        int midX = g_p1.left + (g_p1.right - g_p1.left) * 42 / 100;
        int artW = S(150), artH = S(66);
        int artX = g_p1.right - S(16) - artW;
        int leftR = midX - S(20);
        int rightR = artX - S(16);

        SetBkMode(hdc, TRANSPARENT);

        /* 竖分隔线 */
        RECT v;
        v.left = midX; v.right = midX + 1;
        v.top = topY; v.bottom = topY + S(58);
        HBRUSH vb = CreateSolidBrush(RGB(214, 231, 248));
        FillRect(hdc, &v, vb);
        DeleteObject(vb);

        /* 标题 */
        HGDIOBJ of0 = SelectObject(hdc, g_fBold);
        SetTextColor(hdc, RGB(24, 80, 150));
        RECT t1;
        t1.left = g_p1.left + S(16); t1.right = leftR;
        t1.top = topY; t1.bottom = topY + S(18);
        DrawTextW(hdc, L"安全建议", -1, &t1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        RECT t2 = t1;
        t2.left = midX + S(14); t2.right = rightR;
        DrawTextW(hdc, L"服务状态", -1, &t2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(hdc, of0);

        /* 左栏三条建议 */
        const wchar_t* act[] = { L"仅报告", L"自动隔离", L"自动删除" };
        int a = g_cfg.action; if (a < 0 || a > 2) a = 0;
        std::wstring ln[3];
        ln[0] = std::wstring(L"监控与定时扫描：") + (g_cfg.schedEnabled ? L"已启用" : L"未启用");
        ln[1] = L"扫描引擎：" + (g_scan.engine.empty() ? std::wstring(L"未检测到") : (g_scan.engine + L" 就绪"));
        ln[2] = L"威胁处理：" + std::wstring(act[a]);

        SelectObject(hdc, g_fSmall);
        int i;
        for (i = 0; i < 3; i++)
        {
            int y = topY + S(22) + i * S(17);
            RECT ck;
            ck.left = g_p1.left + S(17); ck.right = ck.left + S(11);
            ck.top = y + S(3); ck.bottom = ck.top + S(11);
            HBRUSH cb = CreateSolidBrush(RGB(64, 172, 92));
            HGDIOBJ ob = SelectObject(hdc, cb);
            HPEN cp = CreatePen(PS_SOLID, S(1), RGB(64, 172, 92));
            HGDIOBJ op = SelectObject(hdc, cp);
            Ellipse(hdc, ck.left, ck.top, ck.right, ck.bottom);
            SelectObject(hdc, ob); SelectObject(hdc, op);
            DeleteObject(cb); DeleteObject(cp);

            HPEN wp = CreatePen(PS_SOLID, S(1), RGB(255, 255, 255));
            HGDIOBJ o2 = SelectObject(hdc, wp);
            MoveToEx(hdc, ck.left + S(3), ck.top + S(5), NULL);
            LineTo(hdc, ck.left + S(5), ck.top + S(8));
            LineTo(hdc, ck.left + S(9), ck.top + S(3));
            SelectObject(hdc, o2);
            DeleteObject(wp);

            SetTextColor(hdc, RGB(52, 104, 156));
            RECT r;
            r.left = ck.right + S(8); r.right = leftR;
            r.top = y; r.bottom = y + S(16);
            DrawTextW(hdc, ln[i].c_str(), -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }

        /* 右栏三条服务状态 */
        std::wstring s2[3];
        s2[0] = std::wstring(L"当前版本：") + APP_VER;
        s2[1] = std::wstring(L"病毒库版本：") + (g_scan.sigs.empty() ? std::wstring(L"未检测到") : g_scan.sigs);
        s2[2] = std::wstring(L"库更新时间：") + (g_scan.sigDate.empty() ? std::wstring(L"-") : DateCn(g_scan.sigDate));
        for (i = 0; i < 3; i++)
        {
            int y = topY + S(22) + i * S(17);
            RECT dt;
            dt.left = midX + S(15); dt.right = dt.left + S(6);
            dt.top = y + S(5); dt.bottom = dt.top + S(6);
            HBRUSH db2 = CreateSolidBrush(RGB(70, 146, 212));
            FillRect(hdc, &dt, db2);
            DeleteObject(db2);

            SetTextColor(hdc, RGB(52, 104, 156));
            RECT r;
            r.left = dt.right + S(7); r.right = rightR;
            r.top = y; r.bottom = y + S(16);
            DrawTextW(hdc, s2[i].c_str(), -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }

        /* 产品插图 */
        if (SkinReady())
        {
            RECT ar;
            ar.left = artX - S(6); ar.right = artX + artW + S(6);
            ar.top = topY - S(12); ar.bottom = ar.top + S(80);
            SkinDrawStretch(hdc, SKIN_ART, ar);
        }
        else
            DrawProductArt(hdc, artX, topY - S(4), artW, artH);
        SelectObject(hdc, of);
    }

    /* 合并面板右上：ClamAV 路径（与页签同一行） */
    {
        RECT r;
        r.right = g_p2.right - S(14);
        r.left = r.right - S(430);
        r.top = g_p2.top + S(6); r.bottom = r.top + S(22);
        SetBkMode(hdc, TRANSPARENT);
        SelectObject(hdc, g_fSmall);
        SetTextColor(hdc, RGB(110, 130, 156));
        std::wstring p = L"ClamAV 路径：" + (g_cfg.clamavDir.empty() ? std::wstring(L"未设置") : g_cfg.clamavDir);
        DrawTextW(hdc, p.c_str(), -1, &r, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(hdc, of);
    }
}

/* ==================================================================
   3.0 风格提示框（替代系统 MessageBox，用于扫描/升级完成）
   ================================================================== */
static HWND  g_ntWnd = NULL;
static RECT  g_ntBtnRect;          /* 主按钮（蓝色实心）*/
static RECT  g_ntBtnR[4];          /* 从右往左排列的按钮 */
static std::wstring g_ntBtnT[4];
static int   g_ntBtnN = 1;
static int   g_ntPrimary = 0;
static int   g_ntEscIdx = 0;
static int   g_ntHover = -1;
static int   g_ntResult = 0;
static RECT  g_ntCloseRect;
static RECT  g_ntTextRect;
static std::wstring g_ntTitle;
static std::wstring g_ntBody;
/* 7.6.9：升级确认页的结构化总结模式 */
static bool g_ntSumOn = false;
static UpdateSummary g_ntSum;
static const UpdateSummary* g_ntSumPending = NULL;
static bool  g_ntWarn = false;
static bool  g_ntBtnDown = false;
static DWORD g_ntTid = 0;

static void NtClose()
{
    if (!g_ntWnd) return;
    HWND h = g_ntWnd;
    g_ntWnd = NULL;
    DestroyWindow(h);
    /* 唤醒 ShowNotice 里正在等待消息的循环（不投递 WM_QUIT，避免误杀主消息循环） */
    if (g_ntTid) PostThreadMessageW(g_ntTid, WM_NULL, 0, 0);
}

static void DrawWarnIcon(HDC hdc, int x, int y, int sz)
{
    /* 圆角三角警告标志 */
    POINT p[3];
    p[0].x = x + sz / 2; p[0].y = y;
    p[1].x = x + sz;     p[1].y = y + sz - S(2);
    p[2].x = x;          p[2].y = y + sz - S(2);
    HBRUSH br = CreateSolidBrush(RGB(255, 196, 62));
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(224, 158, 24));
    HGDIOBJ ob = SelectObject(hdc, br);
    HGDIOBJ op = SelectObject(hdc, pen);
    Polygon(hdc, p, 3);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    DeleteObject(pen);

    RECT r;
    r.left = x; r.top = y + S(4); r.right = x + sz; r.bottom = y + sz;
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));
    HGDIOBJ of = SelectObject(hdc, g_fBold);
    DrawTextW(hdc, L"!", -1, &r, DT_CENTER | DT_TOP | DT_SINGLELINE);
    SelectObject(hdc, of);
}

/* 7.6.9：升级确认页总结的专用绘制（白色面板已经由 DrawPanel 画好）
   8.2.0：给"每帧都在画"的窗口加一份字体缓存。
   以前扫描窗 400 ms 一帧、每帧 6 个 CreateFontW，一小时就是几万个 GDI
   对象新建/销毁；现在这些高频路径改用 NtFontCached（调用方不要删），
   只画一次的静态面板仍用 NtFontPx 自己建、自己删。 */
static HFONT NtFontPxRaw(int realPx, bool bold)
{
    return CreateFontW(-realPx, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}

static HFONT NtFontPx(int px, bool bold)
{
    return NtFontPxRaw(S(px), bold);
}

#define kFontCacheMax 32
struct FontCacheSlot { int px; bool bold; HFONT f; };
static FontCacheSlot s_fontCache[kFontCacheMax];
static int s_fontCacheN = 0;

static HFONT NtFontCached(int px, bool bold)
{
    const int realPx = S(px);        /* 缩放后才是真正的字号，缓存键也用它 */
    for (int i = 0; i < s_fontCacheN; i++)
        if (s_fontCache[i].px == realPx && s_fontCache[i].bold == bold)
            return s_fontCache[i].f;
    HFONT f = NtFontPxRaw(realPx, bold);
    if (f && s_fontCacheN < kFontCacheMax)
    {
        s_fontCache[s_fontCacheN].px = realPx;
        s_fontCache[s_fontCacheN].bold = bold;
        s_fontCache[s_fontCacheN].f = f;
        s_fontCacheN++;
    }
    return f;
}

/* 退出前调用：所有窗口都销毁之后再释放缓存里的字体 */
void FontCacheRelease()
{
    for (int i = 0; i < s_fontCacheN; i++)
        if (s_fontCache[i].f) DeleteObject(s_fontCache[i].f);
    s_fontCacheN = 0;
}

static void NtPaintSummary(HDC hdc, const RECT& rc)
{
    const int W = rc.right, H = rc.bottom;
    const int x0 = S(40), xr = W - S(40);
    const COLORREF cDark  = RGB(34, 56, 88);
    const COLORREF cGray  = RGB(110, 128, 150);
    const COLORREF cGreen = RGB(22, 150, 92);
    const COLORREF cBlue  = RGB(32, 112, 184);

    SetBkMode(hdc, TRANSPARENT);

    /* 结论图标：有更新=绿色对勾圆，已是最新=蓝色信息圆 */
    {
        int cx = x0 + S(12), cy = S(100), r = S(12);
        bool upd = g_ntSum.updated;
        HBRUSH br = CreateSolidBrush(upd ? cGreen : cBlue);
        HPEN bp = CreatePen(PS_SOLID, 1, upd ? cGreen : cBlue);
        HGDIOBJ ob = SelectObject(hdc, br);
        HGDIOBJ op = SelectObject(hdc, bp);
        Ellipse(hdc, cx - r, cy - r, cx + r + 1, cy + r + 1);
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(br);
        DeleteObject(bp);
        if (upd)
        {
            HPEN ck = CreatePen(PS_SOLID, S(3) > 0 ? S(3) : 1, RGB(255, 255, 255));
            HGDIOBJ oc = SelectObject(hdc, ck);
            POINT pts[3] = {
                { cx - S(6), cy + S(0) },
                { cx - S(2), cy + S(4) },
                { cx + S(6), cy - S(4) }
            };
            Polyline(hdc, pts, 3);
            SelectObject(hdc, oc);
            DeleteObject(ck);
        }
        else
        {
            HFONT fi = NtFontCached(15, true);
            HGDIOBJ of0 = SelectObject(hdc, fi);
            SetTextColor(hdc, RGB(255, 255, 255));
            RECT ir = { cx - r, cy - r, cx + r + 1, cy + r + 1 };
            DrawTextW(hdc, L"i", -1, &ir, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(hdc, of0);
        }
    }

    /* 主结论 */
    {
        HFONT fh = NtFontCached(18, true);
        HGDIOBJ of = SelectObject(hdc, fh);
        SetTextColor(hdc, cDark);
        RECT hr = { x0 + S(34), S(84), xr, S(116) };
        DrawTextW(hdc, g_ntSum.headline.c_str(), -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(hdc, of);
    }
    /* 副说明 */
    {
        HFONT fs = NtFontCached(13, false);
        HGDIOBJ of = SelectObject(hdc, fs);
        SetTextColor(hdc, cGray);
        RECT sr = { x0 + S(34), S(116), xr, S(140) };
        DrawTextW(hdc, g_ntSum.subline.c_str(), -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(hdc, of);
    }

    /* 版本变化卡片： 病毒库版本 旧版本 → 新版本 [ +N 种 ] */
    if (g_ntSum.hasVersionCard)
    {
        RECT card = { x0, S(152), xr, S(220) };
        HBRUSH cb = CreateSolidBrush(RGB(241, 247, 254));
        HPEN cp = CreatePen(PS_SOLID, 1, RGB(210, 228, 246));
        HGDIOBJ ob = SelectObject(hdc, cb);
        HGDIOBJ op = SelectObject(hdc, cp);
        RoundRect(hdc, card.left, card.top, card.right, card.bottom, S(16), S(16));
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(cb);
        DeleteObject(cp);

        HFONT fk = NtFontCached(13, false);
        HFONT fv = NtFontCached(20, true);
        HFONT fa = NtFontCached(16, true);
        HGDIOBJ of0 = SelectObject(hdc, fk);
        SetTextColor(hdc, cGray);
        RECT kr = { x0 + S(18), S(152), x0 + S(144), S(220) };
        DrawTextW(hdc, LS(L"病毒库版本", L"Database version"), -1, &kr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SelectObject(hdc, fv);
        SetTextColor(hdc, cBlue);
        RECT orr = { x0 + S(146), S(152), x0 + S(228), S(220) };
        DrawTextW(hdc, g_ntSum.oldVer.c_str(), -1, &orr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        SelectObject(hdc, fa);
        SetTextColor(hdc, RGB(130, 150, 175));
        RECT ar = { x0 + S(228), S(152), x0 + S(258), S(220) };
        DrawTextW(hdc, L"\u2192", -1, &ar, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SelectObject(hdc, fv);
        SetTextColor(hdc, cGreen);
        RECT nr = { x0 + S(258), S(152), x0 + S(348), S(220) };
        DrawTextW(hdc, g_ntSum.newVer.c_str(), -1, &nr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(hdc, of0);

        /* 右侧徽章 */
        {
            bool upd = g_ntSum.updated;
            RECT bd = { card.right - S(120) - S(16), S(168), card.right - S(16), S(204) };
            HBRUSH bb = CreateSolidBrush(upd ? RGB(225, 245, 234) : RGB(234, 243, 252));
            HPEN bp = CreatePen(PS_SOLID, 1, upd ? RGB(160, 220, 190) : RGB(190, 215, 240));
            HGDIOBJ ob2 = SelectObject(hdc, bb);
            HGDIOBJ op2 = SelectObject(hdc, bp);
            RoundRect(hdc, bd.left, bd.top, bd.right, bd.bottom, S(36), S(36));
            SelectObject(hdc, ob2);
            SelectObject(hdc, op2);
            DeleteObject(bb);
            DeleteObject(bp);
            HFONT fb = NtFontCached(14, true);
            HGDIOBJ ofb = SelectObject(hdc, fb);
            SetTextColor(hdc, upd ? cGreen : cBlue);
            DrawTextW(hdc, g_ntSum.deltaText.c_str(), -1, &bd, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            SelectObject(hdc, ofb);
        }
    }

    /* 键值行 */
    {
        HFONT fk = NtFontCached(13, false);
        HFONT fv = NtFontCached(13, true);
        int y = S(232);
        for (int i = 0; i < (int)g_ntSum.rows.size(); i++)
        {
            if (i > 0)
            {
                HPEN sp = CreatePen(PS_SOLID, 1, RGB(232, 239, 247));
                HGDIOBJ os = SelectObject(hdc, sp);
                MoveToEx(hdc, x0, y - S(13), NULL);
                LineTo(hdc, xr, y - S(13));
                SelectObject(hdc, os);
                DeleteObject(sp);
            }
            HGDIOBJ of0 = SelectObject(hdc, fk);
            SetTextColor(hdc, cGray);
            RECT kr = { x0, y - S(14), x0 + S(124), y + S(14) };
            DrawTextW(hdc, g_ntSum.rows[i].key.c_str(), -1, &kr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            SelectObject(hdc, fv);
            bool hl = (i == 0 && g_ntSum.highlightFirst);
            SetTextColor(hdc, hl ? cGreen : cDark);
            RECT vr = { x0 + S(132), y - S(14), xr, y + S(14) };
            DrawTextW(hdc, g_ntSum.rows[i].val.c_str(), -1, &vr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            SelectObject(hdc, of0);
            y += S(31);
        }
    }

    /* 脚注 */
    if (!g_ntSum.footer.empty())
    {
        HFONT fn = NtFontCached(12, false);
        HGDIOBJ of = SelectObject(hdc, fn);
        SetTextColor(hdc, cGray);
        RECT nr = { x0, H - S(56) - S(26), xr, H - S(56) - S(4) };
        DrawTextW(hdc, g_ntSum.footer.c_str(), -1, &nr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(hdc, of);
    }
}

/* 7.6.9a：提示框整窗双缓冲。以前是直接往窗口 DC 上画（渐变逐行填 + 面板 + 多段文字），
   任何一次重绘（悬停换色、拖动标题栏、被别的窗口遮住再露出）都会看见"先白后蓝"的闪一下。
   现在统一画进内存位图，最后一次 BitBlt，只刷无效区。 */
static void NtPaint(HDC hdc, const RECT& rc)
{

    /* 整窗浅蓝→白渐变，和 5.0 主界面的底图同一套色 */
    GradRect(hdc, rc, RGB(228, 241, 253), RGB(252, 254, 255));

    /* 标题条：主界面同色系蓝渐变 + 底部一条浅色高光线 */
    RECT hdr;
    hdr.left = 0; hdr.right = rc.right; hdr.top = 0; hdr.bottom = S(54);
    if (g_ntWarn) GradRect(hdc, hdr, RGB(142, 192, 240), RGB(44, 110, 182));
    else          GradRect(hdc, hdr, RGB(104, 176, 234), RGB(32, 112, 184));
    {
        RECT hl = hdr;
        hl.top = hdr.bottom - S(1);
        HBRUSH hb = CreateSolidBrush(RGB(240, 248, 255));
        FillRect(hdc, &hl, hb);
        DeleteObject(hb);
    }

    /* 8.2.2：提示/确认框按类型给不同图标：警告三角 / 询问圆圈 / 信息圆圈 */
    if (g_ntWarn) SkinIcon(hdc, S(18), S(14), S(26), SKIN_IC_WARN, RGB(255, 255, 255));
    else if (g_ntBtnN > 1) SkinIcon(hdc, S(18), S(13), S(28), SKIN_IC_QUESTION, RGB(255, 255, 255));
    else SkinIcon(hdc, S(18), S(13), S(28), SKIN_IC_INFO, RGB(255, 255, 255));

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));
    RECT tr;
    tr.left = S(54); tr.right = rc.right - S(44); tr.top = 0; tr.bottom = S(52);
    HGDIOBJ of = SelectObject(hdc, g_fBold);
    DrawTextW(hdc, g_ntTitle.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    /* 关闭按钮 × */
    SelectObject(hdc, g_fUI);
    SetTextColor(hdc, RGB(226, 238, 252));
    DrawTextW(hdc, L"×", -1, &g_ntCloseRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* 正文面板 */
    RECT panel;
    panel.left = S(14); panel.right = rc.right - S(14);
    panel.top = S(62); panel.bottom = rc.bottom - S(56);
    DrawPanel(hdc, panel);

    if (g_ntSumOn)
    {
        NtPaintSummary(hdc, rc);
    }
    else
    {
        SetTextColor(hdc, RGB(34, 56, 88));
        SelectObject(hdc, g_fUI);
        RECT body = g_ntTextRect;
        DrawTextW(hdc, g_ntBody.c_str(), -1, &body, DT_LEFT | DT_TOP | DT_WORDBREAK);
    }

    /* 按钮：主按钮蓝底白字，其余白底蓝框蓝字 */
    for (int i = 0; i < g_ntBtnN; i++)
    {
        RECT br = g_ntBtnR[i];
        bool hot = (i == g_ntHover);
        if (i == g_ntPrimary)
        {
            COLORREF bt = (g_ntBtnDown && hot) ? RGB(30, 86, 152) : (hot ? RGB(88, 156, 228) : RGB(74, 142, 216));
            COLORREF bb = (g_ntBtnDown && hot) ? RGB(22, 68, 126) : (hot ? RGB(44, 112, 188) : RGB(34, 100, 176));
            FillGradRound(hdc, br, bt, bb, (br.bottom - br.top) / 2, true);
            SetTextColor(hdc, RGB(255, 255, 255));
        }
        else
        {
            HBRUSH wb = CreateSolidBrush(hot ? RGB(232, 242, 253) : RGB(255, 255, 255));
            HPEN pn = CreatePen(PS_SOLID, S(1) > 0 ? S(1) : 1, hot ? RGB(120, 176, 226) : RGB(170, 200, 230));
            HGDIOBJ ob = SelectObject(hdc, wb);
            HGDIOBJ op = SelectObject(hdc, pn);
            { int rr0 = br.bottom - br.top; RoundRect(hdc, br.left, br.top, br.right, br.bottom, rr0, rr0); }
            SelectObject(hdc, ob);
            SelectObject(hdc, op);
            DeleteObject(wb);
            DeleteObject(pn);
            SetTextColor(hdc, RGB(46, 110, 178));
        }
        SelectObject(hdc, g_fBold);
        DrawTextW(hdc, g_ntBtnT[i].c_str(), -1, &br, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    SelectObject(hdc, of);
}

/* 双缓冲包装：画进内存位图后一次贴到屏幕（只贴无效区） */
static void NtPaintWindow(HWND h)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    if (rc.right > 0 && rc.bottom > 0)
    {
        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = mem ? CreateCompatibleBitmap(hdc, rc.right, rc.bottom) : NULL;
        if (mem && bmp)
        {
            HGDIOBJ ob = SelectObject(mem, bmp);
            NtPaint(mem, rc);
            RECT r = ps.rcPaint;
            if (r.right <= r.left || r.bottom <= r.top) r = rc;
            /* 必须在位图仍选入 mem 时贴图，否则源是 DC 默认的 1x1 单色位图，窗口会变全白 */
            BitBlt(hdc, r.left, r.top, r.right - r.left, r.bottom - r.top,
                   mem, r.left, r.top, SRCCOPY);
            SelectObject(mem, ob);
            DeleteObject(bmp);
            DeleteDC(mem);
        }
        else
        {
            /* 双缓冲分配失败时退回直接绘制，绝不留下空白窗口 */
            if (mem) DeleteDC(mem);
            NtPaint(hdc, rc);
        }
    }
    EndPaint(h, &ps);
}

static LRESULT CALLBACK NoticeProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
        NtPaintWindow(h);
        return 0;

    case WM_PRINTCLIENT:
    {
        /* 备用绘制入口：截图 / 打印 / 部分远程桌面重绘走这里，直接画进给定 DC */
        RECT rc;
        GetClientRect(h, &rc);
        if (rc.right > 0 && rc.bottom > 0) NtPaint((HDC)wp, rc);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_NCHITTEST:
    {
        LRESULT r = DefWindowProcW(h, msg, wp, lp);
        if (r == HTCLIENT)
        {
            POINT p;
            p.x = (short)LOWORD(lp); p.y = (short)HIWORD(lp);
            ScreenToClient(h, &p);
            RECT rc;
            GetClientRect(h, &rc);
            if (p.y < S(52) && p.x < rc.right - S(36)) return HTCAPTION;
        }
        return r;
    }

    case WM_LBUTTONDOWN:
    {
        POINT p;
        p.x = (short)LOWORD(lp); p.y = (short)HIWORD(lp);
        for (int i = 0; i < g_ntBtnN; i++)
            if (PtInRect(&g_ntBtnR[i], p))
            {
                g_ntBtnDown = true;
                g_ntHover = i;
                InvalidateRect(h, NULL, FALSE);
                break;
            }
        return 0;
    }

    case WM_LBUTTONUP:
    {
        POINT p;
        p.x = (short)LOWORD(lp); p.y = (short)HIWORD(lp);
        bool wasDown = g_ntBtnDown;
        g_ntBtnDown = false;
        for (int i = 0; i < g_ntBtnN; i++)
            if (wasDown && PtInRect(&g_ntBtnR[i], p))
            {
                g_ntResult = i;
                NtClose();
                return 0;
            }
        g_ntHover = -1;
        if (PtInRect(&g_ntCloseRect, p)) { g_ntResult = g_ntEscIdx; NtClose(); return 0; }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }

    case WM_MOUSEMOVE:
    {
        POINT p;
        p.x = (short)LOWORD(lp); p.y = (short)HIWORD(lp);
        int hv = -1;
        for (int i = 0; i < g_ntBtnN; i++)
            if (PtInRect(&g_ntBtnR[i], p)) { hv = i; break; }
        if (hv != g_ntHover)
        {
            g_ntHover = hv;
            InvalidateRect(h, NULL, FALSE);
            TRACKMOUSEEVENT tme;
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = h;
            tme.dwHoverTime = 0;
            TrackMouseEvent(&tme);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        if (g_ntHover != -1) { g_ntHover = -1; InvalidateRect(h, NULL, FALSE); }
        return 0;

    case WM_KEYDOWN:
        if (wp == VK_RETURN || wp == VK_SPACE) { g_ntResult = g_ntPrimary; NtClose(); return 0; }
        if (wp == VK_ESCAPE) { g_ntResult = g_ntEscIdx; NtClose(); return 0; }
        return 0;

    case WM_CLOSE:
        g_ntResult = g_ntEscIdx;
        NtClose();
        return 0;

    case WM_DESTROY:
        g_ntWnd = NULL;
        return 0;
    }
    if (msg == WM_SYSCOMMAND) return 0;
    return DefWindowProcW(h, msg, wp, lp);
}

static int ShowNoticeEx(HWND owner, const wchar_t* title, const std::wstring& body, bool warn,
                        const wchar_t** labels, int labelN, int primary, int escIdx)
{
    /* 7.6.9：结构化总结模式（升级确认页）复用小窗流程，只是正文改为自绘 */
    bool sumMode = (g_ntSumPending != NULL);
    if (sumMode)
    {
        g_ntSum = *g_ntSumPending;
        g_ntSumOn = true;
        g_ntTitle = g_ntSum.title;
        g_ntBody.clear();
    }
    else
    {
        g_ntSumOn = false;
        g_ntTitle = title ? title : LS(L"提示", L"Notice");
        g_ntBody = body;
    }
    g_ntWarn = warn;
    g_ntBtnN = (labelN < 1) ? 1 : (labelN > 4 ? 4 : labelN);
    for (int i = 0; i < g_ntBtnN; i++) g_ntBtnT[i] = labels[i] ? labels[i] : LS(L"确定", L"OK");
    g_ntPrimary = (primary >= 0 && primary < g_ntBtnN) ? primary : 0;
    g_ntEscIdx = (escIdx >= 0 && escIdx < g_ntBtnN) ? escIdx : 0;
    g_ntHover = -1;
    g_ntResult = g_ntEscIdx;

    /* 先量正文高度，决定窗口大小 */
    int W = S(600);
    int H = 0;
    int txtTop = S(62) + S(16);
    if (sumMode)
    {
        /* 总结模式：行数决定高度（首行 232，行距 31，末尾留给脚注与按钮区） */
        int n = (int)g_ntSum.rows.size();
        W = S(660);
        if (n < 1) n = 1;
        int lastBottom = S(232) + (n - 1) * S(31) + S(14);
        H = lastBottom + S(12) + S(26) + S(56);
        txtTop = S(232);
    }
    else
    {
        HDC sdc = GetDC(NULL);
        HGDIOBJ of = SelectObject(sdc, g_fUI);
        RECT calc;
        calc.left = 0; calc.top = 0; calc.right = W - S(60); calc.bottom = 0;
        DrawTextW(sdc, g_ntBody.c_str(), -1, &calc, DT_LEFT | DT_WORDBREAK | DT_CALCRECT);
        SelectObject(sdc, of);
        ReleaseDC(NULL, sdc);
        int textH = calc.bottom - calc.top;
        if (textH < S(30)) textH = S(30);
        /* 正文区上留 16、下留 22 的内边距，保证末行不会压到面板边框 */
        H = txtTop + textH + S(22) + S(56);
    }
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    if (H > wa.bottom - wa.top - S(40)) H = wa.bottom - wa.top - S(40);

    static bool clsDone = false;
    if (!clsDone)
    {
        WNDCLASSEXW wc;
        ZeroMemory(&wc, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW;   /* 8.2.0：弹窗补系统投影 */
        wc.lpfnWndProc = NoticeProc;
        wc.hInstance = g_hInst;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.hbrBackground = NULL;
        wc.lpszClassName = L"ClamAVGuardNotice";
        RegisterClassExW(&wc);
        clsDone = true;
    }

    int px = wa.left + ((wa.right - wa.left) - W) / 2;
    int py = wa.top + ((wa.bottom - wa.top) - H) / 2;
    if (owner)
    {
        RECT ow;
        GetWindowRect(owner, &ow);
        px = ow.left + ((ow.right - ow.left) - W) / 2;
        py = ow.top + ((ow.bottom - ow.top) - H) / 2;
        if (px < wa.left) px = wa.left;
        if (py < wa.top) py = wa.top;
    }

    /* 按钮从右往左排：最右为常用操作（主按钮） */
    int bw = S(104), bh = S(34), gap = S(10);
    for (int i = 0; i < g_ntBtnN; i++)
    {
        int idx = (g_ntBtnN - 1) - i;          /* 先摆最右边的（数组最后一个） */
        g_ntBtnR[idx].right = W - S(14) - i * (bw + gap);
        g_ntBtnR[idx].left = g_ntBtnR[idx].right - bw;
        g_ntBtnR[idx].bottom = H - S(14);
        g_ntBtnR[idx].top = g_ntBtnR[idx].bottom - bh;
    }
    g_ntBtnRect = g_ntBtnR[g_ntPrimary];

    g_ntCloseRect.left = W - S(40); g_ntCloseRect.right = W - S(10);
    g_ntCloseRect.top = S(8);       g_ntCloseRect.bottom = S(44);

    g_ntTextRect.left = S(30);
    g_ntTextRect.right = W - S(30);
    g_ntTextRect.top = txtTop;
    g_ntTextRect.bottom = H - S(56);

    g_ntBtnDown = false;
    g_ntTid = GetCurrentThreadId();
    /* 不把主窗口设为 owner：主窗口一旦隐藏/最小化到托盘，owned 弹窗会被系统一起隐藏 */
    g_ntWnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, L"ClamAVGuardNotice",
        g_ntTitle.c_str(), WS_POPUP, px, py, W, H,
        NULL, NULL, g_hInst, NULL);
    if (!g_ntWnd) return g_ntResult;
    {
        HRGN wr = CreateRoundRectRgn(0, 0, W + 1, H + 1, S(16), S(16));
        SetWindowRgn(g_ntWnd, wr, TRUE);
    }

    if (owner) EnableWindow(owner, FALSE);
    /* 7.6.9a：先把主界面上的动画停掉再显示，避免"小窗盖在 25fps 重绘的窗口上"持续闪 */
    UiAnimHold(true);
    ShowWindow(g_ntWnd, SW_SHOW);
    SetForegroundWindow(g_ntWnd);
    UpdateWindow(g_ntWnd);

    MSG msg;
    while (g_ntWnd && IsWindow(g_ntWnd))
    {
        int r = GetMessageW(&msg, NULL, 0, 0);
        if (r == 0 || r == -1) break;
        if (!IsDialogMessageW(g_ntWnd, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (g_ntWnd && IsWindow(g_ntWnd)) { HWND h = g_ntWnd; g_ntWnd = NULL; DestroyWindow(h); }
    g_ntTid = 0;
    if (owner) { EnableWindow(owner, TRUE); SetForegroundWindow(owner); }
    UiAnimHold(false);   /* 提示框关掉：任务还在跑就把动画接上 */
    return g_ntResult;
}

void ShowNotice(HWND owner, const wchar_t* title, const std::wstring& body, bool warn)
{
    const wchar_t* labels[1] = { LS(L"确定", L"OK") };
    ShowNoticeEx(owner, title, body, warn, labels, 1, 0, 0);
}

/* 7.6.9：升级确认页——结构化总结（版本变化 + 新增查杀病毒数 + 各库状态 + 用时） */
void ShowUpdateSummaryNotice(HWND owner, const UpdateSummary& s)
{
    const wchar_t* labels[1] = { LS(L"确定", L"OK") };
    g_ntSumPending = &s;
    ShowNoticeEx(owner, s.title.c_str(), std::wstring(), false, labels, 1, 0, 0);
    g_ntSumPending = NULL;
    g_ntSumOn = false;
}

/* ==================================================================
   7.8.3：手动在线升级的独立阶段窗口
   ------------------------------------------------------------------
   以前升级复用主界面：底部绿色进度条当百分比、状态栏改写成阶段文字。
   但升级本身是一串"有先后、可能中途失败"的环节，一条线加一句话看不出
   卡在哪一步，而且它把主界面从"防护状态显示"变成了"升级进度显示"。
   现在改成独立小窗：五个阶段逐个打勾 ✓ / 打叉 ✗，失败就停在那一步；
   「中止升级」也搬进这个窗口，主界面的停止按钮只管查杀。
   自动后台升级（启动检查 / 定时检查）不开窗，行为与以前完全一致。
   ================================================================== */
static HWND         g_uwWnd = NULL;
static HWND         g_uwOwner = NULL;
static int          g_uwMaxStage = 0;      /* 已推进到的最远阶段 0..4 */
static bool         g_uwDone = false;      /* 任务已结束（成功 / 失败 / 中止） */
static bool         g_uwOk = false;
static bool         g_uwAborting = false;  /* 已点「中止升级」，等任务真正退出 */
static std::wstring g_uwFailMsg;
static UpdateSummary g_uwSum;
static bool         g_uwHasSum = false;
static int          g_uwHover = -1;
static int          g_uwDown = -1;
static int          g_uwBtnN = 0;
static RECT         g_uwBtn[2];
static RECT         g_uwCloseRect;

static const int UW_STAGE_N = 5;

static std::wstring UwStageLabel(int i)
{
    if (i == 0) return LS(L"连接升级服务器", L"Connect to the update server");
    if (i == 1) return LS(L"检查 / 下载 daily 病毒库", L"Check / download the daily database");
    if (i == 2) return LS(L"检查 / 下载 main 病毒库", L"Check / download the main database");
    if (i == 3) return LS(L"检查 / 下载 bytecode 库", L"Check / download the bytecode database");
    return LS(L"校验并启用新病毒库（实时防护不中断）", L"Verify and activate the new database (no protection gap)");
}

static int UwHeight()   /* 窗口客户区高度：运行期矮一些，出结果后加高放摘要 */
{
    return g_uwDone ? (g_uwOk ? S(588) : S(512)) : S(520);
}

static void UwCloseWin()
{
    HWND h = g_uwWnd;
    g_uwWnd = NULL;
    if (h && IsWindow(h)) DestroyWindow(h);
}

/* 一个圆底图标：✓ / ✗ / 进行中 / 待执行 */
static void UwDrawMark(HDC hdc, int cx, int cy, int st)
{
    int r = S(12);
    COLORREF fill, edge;
    if (st == 1)      { fill = RGB(46, 166, 110); edge = RGB(34, 138, 90); }   /* 完成 */
    else if (st == 2) { fill = RGB(214, 64, 72);  edge = RGB(184, 44, 52); }    /* 失败 */
    else if (st == 3) { fill = RGB(58, 132, 208); edge = RGB(40, 106, 176); }   /* 进行中 */
    else              { fill = RGB(240, 245, 251); edge = RGB(196, 210, 226); } /* 待执行 */

    HBRUSH b = CreateSolidBrush(fill);
    HPEN   p = CreatePen(PS_SOLID, 1, edge);
    HGDIOBJ ob = SelectObject(hdc, b);
    HGDIOBJ op = SelectObject(hdc, p);
    Ellipse(hdc, cx - r, cy - r, cx + r, cy + r);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(b);
    DeleteObject(p);

    if (st == 1)
    {
        HPEN cp = CreatePen(PS_SOLID, S(3) > 0 ? S(3) : 1, RGB(255, 255, 255));
        HGDIOBJ oc = SelectObject(hdc, cp);
        MoveToEx(hdc, cx - S(6), cy, NULL);
        LineTo(hdc, cx - S(1), cy + S(5));
        LineTo(hdc, cx + S(6), cy - S(5));
        SelectObject(hdc, oc);
        DeleteObject(cp);
    }
    else if (st == 2)
    {
        HPEN cp = CreatePen(PS_SOLID, S(3) > 0 ? S(3) : 1, RGB(255, 255, 255));
        HGDIOBJ oc = SelectObject(hdc, cp);
        MoveToEx(hdc, cx - S(4), cy - S(4), NULL);
        LineTo(hdc, cx + S(5), cy + S(5));
        MoveToEx(hdc, cx + S(4), cy - S(4), NULL);
        LineTo(hdc, cx - S(5), cy + S(5));
        SelectObject(hdc, oc);
        DeleteObject(cp);
    }
    else if (st == 3)
    {
        HBRUSH wb = CreateSolidBrush(RGB(255, 255, 255));
        HGDIOBJ ob2 = SelectObject(hdc, wb);
        HGDIOBJ op2 = SelectObject(hdc, GetStockObject(NULL_PEN));
        int ir = S(4);
        Ellipse(hdc, cx - ir, cy - ir, cx + ir, cy + ir);
        SelectObject(hdc, ob2);
        SelectObject(hdc, op2);
        DeleteObject(wb);
    }
}

static void UwPaint(HDC hdc, const RECT& rc)
{
    const COLORREF cDark  = RGB(30, 52, 84);
    const COLORREF cGray  = RGB(120, 136, 156);
    const COLORREF cBlue  = RGB(34, 100, 176);
    const COLORREF cGreen = RGB(24, 138, 92);
    const COLORREF cRed   = RGB(200, 52, 60);

    int W = rc.right, H = rc.bottom;
    GradRect(hdc, rc, RGB(228, 241, 253), RGB(252, 254, 255));

    /* 标题条 */
    RECT hdr;
    hdr.left = 0; hdr.right = W; hdr.top = 0; hdr.bottom = S(54);
    GradRect(hdc, hdr, RGB(104, 176, 234), RGB(32, 112, 184));
    {
        RECT hl = hdr;
        hl.top = hdr.bottom - S(1);
        HBRUSH hb = CreateSolidBrush(RGB(240, 248, 255));
        FillRect(hdc, &hl, hb);
        DeleteObject(hb);
    }
    /* 8.2.2：各类窗各用各的图标，不再一律盾牌 */
    SkinIcon(hdc, S(16), S(12), S(28), SKIN_IC_DOWNLOAD, RGB(255, 255, 255));
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));
    {
        HGDIOBJ of = SelectObject(hdc, g_fBold);
        RECT tr;
        tr.left = S(54); tr.right = W - S(44); tr.top = 0; tr.bottom = S(52);
        DrawTextW(hdc, g_uwDone ? LS(L"病毒库升级结果", L"Database update result")
                                : LS(L"正在升级病毒库", L"Updating virus database"),
                  -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(hdc, of);
    }
    SelectObject(hdc, g_fUI);
    SetTextColor(hdc, RGB(226, 238, 252));
    /* 8.2.0：标题栏不再画 ×。运行中关不掉（只有"中止升级"），
       结束后窗口下方有明确的"关闭"按钮，右上角那个 × 只会让人误以为能直接关。 */

    /* 正文面板 */
    RECT panel;
    panel.left = S(14); panel.right = W - S(14);
    panel.top = S(62); panel.bottom = H - S(56);
    DrawPanel(hdc, panel);

    int x0 = S(34), xr = W - S(34);

    /* 顶部一行说明 + 当前库版本 */
    {
        HGDIOBJ of = SelectObject(hdc, NtFontCached(15, true));
        SetTextColor(hdc, cDark);
        RECT tr;
        tr.left = x0; tr.right = xr; tr.top = S(76); tr.bottom = S(102);
        std::wstring t = g_uwDone
            ? (g_uwOk ? (g_uwHasSum && g_uwSum.updated
                          ? LS(L"病毒库已更新到最新版本", L"Database updated to the latest version")
                          : LS(L"病毒库已是最新版本", L"Database is already up to date"))
                      : (g_uwAborting ? LS(L"本次升级已中止", L"Update aborted")
                                      : LS(L"本次升级未完成", L"Update did not complete")))
            : LS(L"按阶段执行的升级过程", L"Update progress by stage");
        DrawTextW(hdc, t.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(hdc, of);

        HGDIOBJ of2 = SelectObject(hdc, NtFontCached(12, false));
        SetTextColor(hdc, cGray);
        RECT vr;
        vr.left = x0; vr.right = xr; vr.top = S(102); vr.bottom = S(124);
        std::wstring v = LS(L"当前病毒库 ", L"Current database ");
        v += g_scan.sigs.empty() ? std::wstring(L"-") : g_scan.sigs;
        v += L"  ·  ClamAV ";
        v += g_scan.engine.empty() ? std::wstring(L"-") : g_scan.engine;
        if (g_uwDone && g_uwOk && g_uwHasSum && !g_uwSum.newVer.empty() && g_uwSum.oldVer != g_uwSum.newVer)
        {
            v += L"  ·  ";
            v += g_uwSum.oldVer + L" → " + g_uwSum.newVer;
        }
        DrawTextW(hdc, v.c_str(), -1, &vr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(hdc, of2);
    }

    /* 阶段清单 */
    {
        int y = S(140);
        for (int i = 0; i < UW_STAGE_N; i++)
        {
            int st;   /* 0 待执行 1 完成 2 失败 3 进行中 */
            if (g_uwDone)
            {
                if (g_uwOk) st = 1;
                else
                {
                    st = (i < g_uwMaxStage) ? 1 : ((i == g_uwMaxStage) ? 2 : 0);
                    /* 失败收尾时，某个库连状态都没拿到（0=未知）就别画绿勾，避免"下载失败还显示完成" */
                    if (st == 1 && i >= 1 && i <= 3 && g_scan.updDbStatus[i - 1] <= 0) st = 0;
                }
            }
            else
            {
                if (i < g_uwMaxStage) st = 1;
                else if (i == g_uwMaxStage) st = 3;
                else st = 0;
            }

            UwDrawMark(hdc, x0 + S(12), y + S(14), st);

            HGDIOBJ of = SelectObject(hdc, NtFontCached(13, st == 1 || st == 2 || st == 3));
            SetTextColor(hdc, st == 2 ? cRed : (st == 3 ? cBlue : (st == 0 ? cGray : cDark)));
            RECT tr;
            tr.left = x0 + S(34); tr.right = xr - S(120); tr.top = y; tr.bottom = y + S(28);
            DrawTextW(hdc, UwStageLabel(i).c_str(), -1, &tr,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            SelectObject(hdc, of);

            /* 右侧小字：三个库各自的结论（已更新 / 已是最新） */
            std::wstring note;
            if (g_uwDone && !g_uwOk && i == g_uwMaxStage) note = g_uwAborting ? LS(L"已中止", L"aborted")
                                                                              : LS(L"失败", L"failed");
            else if (st == 1 && i >= 1 && i <= 3)
            {
                int k = i - 1;
                if (g_scan.updDbStatus[k] == 2) note = LS(L"已更新", L"updated");
                else if (g_scan.updDbStatus[k] == 1) note = LS(L"已是最新", L"up to date");
            }
            else if (st == 3) note = LS(L"进行中…", L"running...");
            else if (g_uwDone && !g_uwOk && st == 0 && i >= 1 && i <= 3 && i < g_uwMaxStage)
                note = LS(L"未完成", L"not completed");
            if (!note.empty())
            {
                HGDIOBJ of3 = SelectObject(hdc, NtFontCached(12, false));
                SetTextColor(hdc, st == 2 ? cRed : cGray);
                RECT nr;
                nr.left = xr - S(120); nr.right = xr; nr.top = y; nr.bottom = y + S(28);
                DrawTextW(hdc, note.c_str(), -1, &nr,
                          DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                SelectObject(hdc, of3);
            }
            y += S(44);
        }
    }

    int yPanel = S(140) + UW_STAGE_N * S(44);   /* 阶段清单结束位置 */

    if (!g_uwDone)
    {
        /* 进度条 */
        int pct = g_scan.updPct;
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        RECT bar;
        bar.left = x0; bar.right = xr; bar.top = yPanel + S(14); bar.bottom = yPanel + S(14) + S(12);
        HBRUSH tb = CreateSolidBrush(RGB(226, 235, 246));
        HPEN   tp = CreatePen(PS_SOLID, 1, RGB(206, 220, 238));
        HGDIOBJ ob = SelectObject(hdc, tb);
        HGDIOBJ op = SelectObject(hdc, tp);
        RoundRect(hdc, bar.left, bar.top, bar.right, bar.bottom, S(12), S(12));
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(tb);
        DeleteObject(tp);
        if (pct > 0)
        {
            RECT fillr = bar;
            fillr.right = bar.left + (bar.right - bar.left) * pct / 100;
            if (fillr.right < fillr.left + S(4)) fillr.right = fillr.left + S(4);
            HBRUSH fb = CreateSolidBrush(s_updBarFailed ? RGB(214, 64, 72) : RGB(58, 132, 208));
            HGDIOBJ ob2 = SelectObject(hdc, fb);
            HGDIOBJ op2 = SelectObject(hdc, GetStockObject(NULL_PEN));
            RoundRect(hdc, fillr.left, fillr.top, fillr.right, fillr.bottom, S(12), S(12));
            SelectObject(hdc, ob2);
            SelectObject(hdc, op2);
            DeleteObject(fb);
        }

        /* 当前阶段文字 + 百分比 */
        {
            HGDIOBJ of = SelectObject(hdc, g_fUI);
            SetTextColor(hdc, RGB(44, 92, 148));
            RECT tr;
            tr.left = x0; tr.right = xr - S(60); tr.top = bar.bottom + S(14); tr.bottom = bar.bottom + S(38);
            std::wstring line = g_scan.updText.empty() ? LS(L"正在准备…", L"Preparing...") : g_scan.updText;
            DrawTextW(hdc, line.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            RECT pr;
            pr.left = xr - S(60); pr.right = xr; pr.top = bar.bottom + S(14); pr.bottom = bar.bottom + S(38);
            SetTextColor(hdc, cBlue);
            HGDIOBJ of2 = SelectObject(hdc, NtFontCached(13, true));
            DrawTextW(hdc, (WInt(pct) + L"%").c_str(), -1, &pr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            SelectObject(hdc, of2);
            SelectObject(hdc, of);
        }

        {
            HGDIOBJ of = SelectObject(hdc, NtFontCached(12, false));
            SetTextColor(hdc, cGray);
            RECT tr;
            tr.left = x0; tr.right = xr; tr.top = yPanel + S(72); tr.bottom = yPanel + S(96);
            std::wstring hint = g_uwAborting
                ? LS(L"正在中止升级，等待 freshclam 退出…", L"Aborting; waiting for freshclam to exit...")
                : LS(L"升级期间实时防护照常工作（下载在影子目录，换库时不停防护）；手动查杀暂不可用。",
                     L"Real-time protection keeps running during the update (downloads go to a shadow folder). Manual scans are paused.");
            DrawTextW(hdc, hint.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            SelectObject(hdc, of);
        }
    }
    else
    {
        /* 结果区：分隔线 + 关键数字 */
        {
            HPEN sp = CreatePen(PS_SOLID, 1, RGB(224, 234, 246));
            HGDIOBJ os = SelectObject(hdc, sp);
            MoveToEx(hdc, x0, yPanel + S(10), NULL);
            LineTo(hdc, xr, yPanel + S(10));
            SelectObject(hdc, os);
            DeleteObject(sp);
        }
        int y = yPanel + S(24);
        if (!g_uwOk)
        {
            /* 8.2.0：这里以前每次重绘 CreateFontW 且从不 DeleteObject，失败态停久了就是一路漏 */
            HGDIOBJ of = SelectObject(hdc, NtFontCached(12, false));
            SetTextColor(hdc, RGB(150, 60, 66));
            RECT tr;
            tr.left = x0; tr.right = xr; tr.top = y; tr.bottom = H - S(70);
            std::wstring m = g_uwFailMsg.empty() ? LS(L"升级没有完成，详情见运行日志。", L"The update did not finish; see the run log.") : g_uwFailMsg;
            DrawTextW(hdc, m.c_str(), -1, &tr, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_END_ELLIPSIS);
            SelectObject(hdc, of);
        }
        else if (g_uwHasSum)
        {
            /* 8.2.0：改缓存字体，画完不删（缓存归进程所有） */
            HFONT fk = NtFontCached(12, false);
            HFONT fv = NtFontCached(12, true);
            int n = (int)g_uwSum.rows.size();
            if (n > 4) n = 4;
            for (int i = 0; i < n; i++)
            {
                HGDIOBJ ofk = SelectObject(hdc, fk);
                SetTextColor(hdc, cGray);
                RECT kr;
                kr.left = x0; kr.right = x0 + S(120); kr.top = y; kr.bottom = y + S(26);
                DrawTextW(hdc, g_uwSum.rows[i].key.c_str(), -1, &kr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                SelectObject(hdc, fv);
                SetTextColor(hdc, (i == 0 && g_uwSum.highlightFirst) ? cGreen : cDark);
                RECT vr;
                vr.left = x0 + S(128); vr.right = xr; vr.top = y; vr.bottom = y + S(26);
                DrawTextW(hdc, g_uwSum.rows[i].val.c_str(), -1, &vr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                SelectObject(hdc, ofk);
                y += S(30);
            }
            /* 缓存字体不在这里释放 */
        }
    }

    /* 按钮：运行期只有「中止升级」，结束后是「查看日志」+「关闭」 */
    for (int i = 0; i < g_uwBtnN; i++)
    {
        RECT br = g_uwBtn[i];
        bool hot = (i == g_uwHover);
        bool primary = (i == g_uwBtnN - 1) && g_uwDone;      /* 结束后的「关闭」是主按钮 */
        if (primary)
        {
            COLORREF bt = (g_uwDown == i && hot) ? RGB(30, 86, 152) : (hot ? RGB(88, 156, 228) : RGB(74, 142, 216));
            COLORREF bb = (g_uwDown == i && hot) ? RGB(22, 68, 126) : (hot ? RGB(44, 112, 188) : RGB(34, 100, 176));
            FillGradRound(hdc, br, bt, bb, (br.bottom - br.top) / 2, true);
            SetTextColor(hdc, RGB(255, 255, 255));
        }
        else
        {
            HBRUSH wb = CreateSolidBrush(hot ? RGB(232, 242, 253) : RGB(255, 255, 255));
            HPEN pn = CreatePen(PS_SOLID, S(1) > 0 ? S(1) : 1, hot ? RGB(120, 176, 226) : RGB(170, 200, 230));
            HGDIOBJ ob = SelectObject(hdc, wb);
            HGDIOBJ op = SelectObject(hdc, pn);
            int rr0 = br.bottom - br.top;
            RoundRect(hdc, br.left, br.top, br.right, br.bottom, rr0, rr0);
            SelectObject(hdc, ob);
            SelectObject(hdc, op);
            DeleteObject(wb);
            DeleteObject(pn);
            SetTextColor(hdc, RGB(46, 110, 178));
        }
        SelectObject(hdc, g_fBold);
        const wchar_t* cap = L"";
        if (!g_uwDone) cap = g_uwAborting ? LS(L"正在中止…", L"Aborting...") : LS(L"中止升级", L"Abort update");
        else           cap = (i == 0 && g_uwBtnN > 1) ? LS(L"查看日志", L"Open log") : LS(L"关闭", L"Close");
        DrawTextW(hdc, cap, -1, &br, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}

/* 8.2.0：窗口级双缓冲缓存。
   以前每次 WM_PAINT 都 CreateCompatibleBitmap（扫描窗 850×708 ≈ 2.4 MB，
   400 ms 一次），一小时就是几千次大块位图分配；现在按窗口尺寸缓存一张，
   只有尺寸变了才重建。 */
struct BackBuf { HDC dc; HBITMAP bmp; HGDIOBJ old; int w, h; };
static BackBuf s_uwBuf = { NULL, NULL, NULL, 0, 0 };   /* 升级窗口 */
static BackBuf s_swBuf = { NULL, NULL, NULL, 0, 0 };   /* 扫描详情窗口 */

static void BackBufRelease(BackBuf* b)
{
    if (!b->dc) return;
    if (b->bmp)
    {
        SelectObject(b->dc, b->old);
        DeleteObject(b->bmp);
    }
    DeleteDC(b->dc);
    b->dc = NULL; b->bmp = NULL; b->old = NULL; b->w = 0; b->h = 0;
}

static bool BackBufEnsure(BackBuf* b, int w, int h)
{
    if (b->dc && b->w == w && b->h == h) return true;
    BackBufRelease(b);
    HDC screen = GetDC(NULL);
    b->dc  = CreateCompatibleDC(screen);
    b->bmp = CreateCompatibleBitmap(screen, w, h);
    ReleaseDC(NULL, screen);
    if (!b->dc || !b->bmp) { BackBufRelease(b); return false; }
    b->old = SelectObject(b->dc, b->bmp);
    b->w = w;
    b->h = h;
    return true;
}

static void UwPaintWindow(HWND h)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    if (rc.right > 0 && rc.bottom > 0)
    {
        if (BackBufEnsure(&s_uwBuf, rc.right, rc.bottom))
        {
            UwPaint(s_uwBuf.dc, rc);
            RECT r = ps.rcPaint;
            if (r.right <= r.left || r.bottom <= r.top) r = rc;
            BitBlt(hdc, r.left, r.top, r.right - r.left, r.bottom - r.top, s_uwBuf.dc, r.left, r.top, SRCCOPY);
        }
        else
            UwPaint(hdc, rc);
    }
    EndPaint(h, &ps);
}

/* 按钮排布：运行期一个「中止升级」；结束后「查看日志」「关闭」 */
static void UwLayoutButtons(int W, int H)
{
    int bw = S(112), bh = S(34), gap = S(10);
    g_uwBtnN = 0;
    if (g_uwDone)
    {
        int right = W - S(20);
        g_uwBtn[1].right = right; g_uwBtn[1].left = right - bw;
        g_uwBtn[0].right = g_uwBtn[1].left - gap; g_uwBtn[0].left = g_uwBtn[0].right - bw;
        g_uwBtnN = 2;
    }
    else
    {
        int right = W - S(20);
        g_uwBtn[0].right = right; g_uwBtn[0].left = right - bw;
        g_uwBtnN = 1;
    }
    for (int i = 0; i < g_uwBtnN; i++)
    {
        g_uwBtn[i].bottom = H - S(14);
        g_uwBtn[i].top = g_uwBtn[i].bottom - bh;
    }
    /* 8.2.0：不再有 × 热区，置成空矩形，点击判定自然失效 */
    SetRectEmpty(&g_uwCloseRect);
}

static void UwAbort()
{
    if (g_uwDone || g_uwAborting) return;
    g_uwAborting = true;
    LogLine(LS(L"[用户操作] 在升级窗口中中止升级", L"[User] Abort update requested in the update window"));
    g_uwFailMsg = LS(L"已按你的要求中止本次升级。", L"The update was aborted at your request.");
    if (g_uwWnd) InvalidateRect(g_uwWnd, NULL, FALSE);
    StopJob();
}

static LRESULT CALLBACK UpdateWinProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
        UwPaintWindow(h);
        return 0;

    case WM_PRINTCLIENT:
    {
        RECT rc;
        GetClientRect(h, &rc);
        if (rc.right > 0 && rc.bottom > 0) UwPaint((HDC)wp, rc);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_TIMER:
        InvalidateRect(h, NULL, FALSE);
        return 0;

    case WM_NCHITTEST:
    {
        LRESULT r = DefWindowProcW(h, msg, wp, lp);
        if (r == HTCLIENT)
        {
            POINT p;
            p.x = (short)LOWORD(lp); p.y = (short)HIWORD(lp);
            ScreenToClient(h, &p);
            RECT rc;
            GetClientRect(h, &rc);
            if (p.y < S(52) && p.x < rc.right - S(36)) return HTCAPTION;
        }
        return r;
    }

    case WM_MOUSEMOVE:
    {
        POINT p;
        p.x = (short)LOWORD(lp); p.y = (short)HIWORD(lp);
        int hv = -1;
        for (int i = 0; i < g_uwBtnN; i++)
            if (PtInRect(&g_uwBtn[i], p)) { hv = i; break; }
        if (hv != g_uwHover)
        {
            g_uwHover = hv;
            InvalidateRect(h, NULL, FALSE);
            TRACKMOUSEEVENT tme;
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = h;
            tme.dwHoverTime = 0;
            TrackMouseEvent(&tme);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        if (g_uwHover != -1) { g_uwHover = -1; InvalidateRect(h, NULL, FALSE); }
        return 0;

    case WM_LBUTTONDOWN:
    {
        POINT p;
        p.x = (short)LOWORD(lp); p.y = (short)HIWORD(lp);
        for (int i = 0; i < g_uwBtnN; i++)
            if (PtInRect(&g_uwBtn[i], p)) { g_uwDown = i; InvalidateRect(h, NULL, FALSE); break; }
        return 0;
    }

    case WM_LBUTTONUP:
    {
        POINT p;
        p.x = (short)LOWORD(lp); p.y = (short)HIWORD(lp);
        int down = g_uwDown;
        g_uwDown = -1;
        if (down >= 0 && down < g_uwBtnN && PtInRect(&g_uwBtn[down], p))
        {
            if (!g_uwDone)
            {
                UwAbort();
            }
            else if (down == 0 && g_uwBtnN > 1)
            {
                /* 查看日志：交给主界面同一套"打开今日日志" */
                PostMessageW(g_hUi ? g_hUi : h, WM_COMMAND, IDM_TOOL_VIEWLOG, 0);
            }
            else
            {
                UwCloseWin();
            }
            return 0;
        }
        /* 8.2.0：× 已移除，不再有"点标题栏右侧关窗"的路径 */
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }

    case WM_KEYDOWN:
        /* 运行期不响应 Esc：中止升级要明确点按钮，避免误触 */
        if (wp == VK_ESCAPE && g_uwDone) { UwCloseWin(); return 0; }
        if (wp == VK_RETURN && g_uwDone) { UwCloseWin(); return 0; }
        return 0;

    case WM_CLOSE:
        if (g_uwDone) { UwCloseWin(); return 0; }
        return 0;   /* 升级还在跑：不关窗（要中止请点「中止升级」） */

    case WM_DESTROY:
        KillTimer(h, 1);
        BackBufRelease(&s_uwBuf);      /* 8.2.0：随手放掉缓存位图 */
        if (g_uwWnd == h) g_uwWnd = NULL;
        return 0;
    }
    if (msg == WM_SYSCOMMAND) return 0;
    return DefWindowProcW(h, msg, wp, lp);
}

bool UpdWinIsOpen()
{
    return g_uwWnd != NULL && IsWindow(g_uwWnd);
}

bool UpdWinCreate(HWND owner)
{
    if (UpdWinIsOpen()) return true;

    static bool clsDone = false;
    if (!clsDone)
    {
        WNDCLASSEXW wc;
        ZeroMemory(&wc, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW;   /* 8.2.0：系统投影 */
        wc.lpfnWndProc = UpdateWinProc;
        wc.hInstance = g_hInst;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.hbrBackground = NULL;
        wc.lpszClassName = L"ClamAVGuardUpdate";
        RegisterClassExW(&wc);
        clsDone = true;
    }

    g_uwDone = false;
    g_uwOk = false;
    g_uwAborting = false;
    g_uwMaxStage = 0;
    g_uwFailMsg.clear();
    g_uwHasSum = false;
    g_uwHover = -1;
    g_uwDown = -1;

    int W = S(680), H = UwHeight();
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int px = wa.left + ((wa.right - wa.left) - W) / 2;
    int py = wa.top + ((wa.bottom - wa.top) - H) / 2;
    UwLayoutButtons(W, H);

    g_uwOwner = owner;
    g_uwWnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, L"ClamAVGuardUpdate",
        LS(L"在线升级病毒库", L"Update virus database"), WS_POPUP,
        px, py, W, H, NULL, NULL, g_hInst, NULL);
    if (!g_uwWnd) return false;
    {
        HRGN wr = CreateRoundRectRgn(0, 0, W + 1, H + 1, S(16), S(16));
        SetWindowRgn(g_uwWnd, wr, TRUE);
    }
    if (owner) EnableWindow(owner, FALSE);
    UiAnimHold(true);
    SetTimer(g_uwWnd, 1, 400, NULL);
    ShowWindow(g_uwWnd, SW_SHOW);
    SetForegroundWindow(g_uwWnd);
    UpdateWindow(g_uwWnd);
    return true;
}

void UpdWinRefresh()
{
    if (!UpdWinIsOpen() || g_uwDone) return;
    if (g_scan.updStage > g_uwMaxStage) g_uwMaxStage = g_scan.updStage;
    InvalidateRect(g_uwWnd, NULL, FALSE);
}

void UpdWinFinish(bool ok, const UpdateSummary& sum, const std::wstring& failMsg, int stageHint)
{
    if (!UpdWinIsOpen()) return;
    g_uwDone = true;
    g_uwOk = ok;
    /* 用户主动中止时不覆盖中止文案：freshclam 被结束后的退出码只会给出"网络失败"这类误导信息 */
    if (!(g_uwAborting && !ok)) g_uwFailMsg = failMsg;
    if (ok) { g_uwSum = sum; g_uwHasSum = true; g_uwMaxStage = UW_STAGE_N - 1; }
    else if (g_uwAborting) { /* 中止：停在已到达的阶段 */ }
    else if (stageHint >= 0 && stageHint < UW_STAGE_N) g_uwMaxStage = stageHint;
    else if (g_scan.updStage < UW_STAGE_N && g_scan.updStage > g_uwMaxStage) g_uwMaxStage = g_scan.updStage;

    /* 结束后加高窗口放摘要（保持左上角不动） */
    RECT wr;
    GetWindowRect(g_uwWnd, &wr);
    int W = wr.right - wr.left, H = UwHeight();
    UwLayoutButtons(W, H);
    SetWindowPos(g_uwWnd, NULL, 0, 0, W, H, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    {
        HRGN rg = CreateRoundRectRgn(0, 0, W + 1, H + 1, S(16), S(16));
        SetWindowRgn(g_uwWnd, rg, TRUE);
    }
    InvalidateRect(g_uwWnd, NULL, FALSE);
}

void UpdWinRun()
{
    if (!UpdWinIsOpen()) return;
    MSG msg;
    while (UpdWinIsOpen())
    {
        int r = GetMessageW(&msg, NULL, 0, 0);
        if (r == 0 || r == -1) break;
        if (!IsDialogMessageW(g_uwWnd, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (UpdWinIsOpen()) UwCloseWin();
    if (g_uwOwner) { EnableWindow(g_uwOwner, TRUE); SetForegroundWindow(g_uwOwner); }
    g_uwOwner = NULL;
    UiAnimHold(false);
}

/* ==================================================================
   8.0：手动扫描的独立详情窗口
   ------------------------------------------------------------------
   以前扫描的回显全挤在主界面：右下角插画转放大镜、状态栏一行"已扫描 N"。
   问题是扫描过程中根本看不出"一共多少个、还剩多久"，而且 g_scan.scannedFiles
   原先只在结束时由 clamscan 的汇总行回填，整个扫描期间那个数字一直是 0。
   现在：手动扫描弹一个非模态窗口，三态（准备 / 扫描中 / 完成），逐文件
   实时计数（scan.cpp 的 TryFileResultLine 里自增），文件清单由另一个线程
   并行数一遍（8 秒到点就停，数到的当"预计总数"）。
   关窗 ≠ 停止扫描：只是收进后台，主界面插画这时才转放大镜，点它把窗口
   叫回来。自动 / 定时 / 命令行扫描不弹窗，行为与 7.8.5 完全一致。
   ================================================================== */
static HWND  s_swWnd = NULL;
static HWND  s_swOwner = NULL;
static int   s_swHover = -1;
static int   s_swDown = -1;
static int   s_swBtnN = 0;
static RECT  s_swBtn[2];
static int   s_swPct = 0;            /* 只增不减的百分比，避免清单变大时进度条倒退 */
static int   s_swSpeed = 0;          /* 个/秒 */
static DWORD s_swSpeedTick = 0;
static int   s_swSpeedBase = 0;
static int   s_swOutcome = 0;        /* 0 运行 / 1 完成 / 2 有问题 / 3 已停止 */
static bool  s_swTrayHidden = false; /* 被主界面收托盘连带藏起（等主界面回来时叫回） */
static std::wstring s_swErr;

static const int SW_STAGE_N = 5;

/* 8.2.0：扫描窗的字体全部走缓存（每次重绘不再 CreateFontW） */
static HFONT SwFont(int px, bool bold) { return NtFontCached(px, bold); }

static void SwDraw(HDC hdc, HFONT f, const std::wstring& s, int l, int t, int r, int b,
                   COLORREF col, UINT align)
{
    HGDIOBJ of = SelectObject(hdc, f);
    SetTextColor(hdc, col);
    SetBkMode(hdc, TRANSPARENT);
    RECT rc;
    rc.left = l; rc.top = t; rc.right = r; rc.bottom = b;
    DrawTextW(hdc, s.c_str(), -1, &rc, align | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(hdc, of);
}

static int SwHeight()
{
    return (s_swOutcome != 0) ? S(566) : S(452);
}

static void SwLayoutButtons(int W, int H)
{
    int bw = S(112), bh = S(34), gap = S(10);
    int right = W - S(20);
    s_swBtn[1].right = right; s_swBtn[1].left = right - bw;
    s_swBtn[0].right = s_swBtn[1].left - gap; s_swBtn[0].left = s_swBtn[0].right - bw;
    s_swBtnN = 2;
    for (int i = 0; i < s_swBtnN; i++)
    {
        s_swBtn[i].bottom = H - S(14);
        s_swBtn[i].top = s_swBtn[i].bottom - bh;
    }
}

/* 一张指标卡：上面灰色小标题，下面深色数值 */
static void SwCard(HDC hdc, const RECT& rc, HFONT fk, HFONT fv,
                   const std::wstring& key, const std::wstring& val, COLORREF vcol)
{
    DrawPanel(hdc, rc);
    SwDraw(hdc, fk, key, rc.left + S(12), rc.top + S(6), rc.right - S(10), rc.top + S(26),
           RGB(120, 136, 156), DT_LEFT);
    SwDraw(hdc, fv, val, rc.left + S(12), rc.top + S(24), rc.right - S(10), rc.bottom - S(4),
           vcol, DT_LEFT);
}

static void SwBar(HDC hdc, const RECT& bar, int pct, COLORREF fill)
{
    HBRUSH tb = CreateSolidBrush(RGB(226, 235, 246));
    HPEN   tp = CreatePen(PS_SOLID, 1, RGB(206, 220, 238));
    HGDIOBJ ob = SelectObject(hdc, tb);
    HGDIOBJ op = SelectObject(hdc, tp);
    RoundRect(hdc, bar.left, bar.top, bar.right, bar.bottom, S(12), S(12));
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(tb);
    DeleteObject(tp);
    if (pct <= 0) return;
    RECT fr = bar;
    fr.right = bar.left + (bar.right - bar.left) * pct / 100;
    if (fr.right < fr.left + S(4)) fr.right = fr.left + S(4);
    HBRUSH fb = CreateSolidBrush(fill);
    HGDIOBJ ob2 = SelectObject(hdc, fb);
    HGDIOBJ op2 = SelectObject(hdc, GetStockObject(NULL_PEN));
    RoundRect(hdc, fr.left, fr.top, fr.right, fr.bottom, S(12), S(12));
    SelectObject(hdc, ob2);
    SelectObject(hdc, op2);
    DeleteObject(fb);
}

/* 载库阶段的估计进度：只跟"进程启动到现在多久"有关，单调递增、95% 封顶。
   t/(t+1200) 的形状是"开头快、越往后越慢"，正好对应戴库那几秒的观感
   （1 秒≈43%，2 秒≈59%，3 秒≈68%，5 秒≈78%，10 秒≈85%）。 */
static int SwLoadPct(DWORD ms)
{
    int t = (int)ms;
    if (t < 0) t = 0;
    int p = (t * 95) / (t + 1200);
    if (p > 95) p = 95;
    if (p < 2 && t > 80) p = 2;     /* 前 80ms 只显示 0%，避免刚开窗就跳数 */
    return p;
}

static std::wstring SwStageLabel(int i)
{
    if (i == 0) return LS(L"检查扫描引擎", L"Check the scan engine");
    if (i == 1) return LS(L"加载病毒库", L"Load the virus database");
    if (i == 2) return LS(L"统计文件清单", L"Count the file list");
    if (i == 3) return LS(L"逐个文件检查", L"Inspect files one by one");
    return LS(L"汇总扫描结果", L"Collect the results");
}

static void SwPaint(HDC hdc, const RECT& rc)
{
    const COLORREF cDark  = RGB(30, 52, 84);
    const COLORREF cGray  = RGB(120, 136, 156);
    const COLORREF cBlue  = RGB(34, 100, 176);
    const COLORREF cGreen = RGB(24, 138, 92);
    const COLORREF cRed   = RGB(200, 52, 60);
    const COLORREF cAmber = RGB(186, 118, 24);

    int W = rc.right, H = rc.bottom;
    GradRect(hdc, rc, RGB(228, 241, 253), RGB(252, 254, 255));

    HFONT fSmall = SwFont(11, false);
    HFONT fBody  = SwFont(12, false);
    HFONT fBodyB = SwFont(12, true);
    HFONT fMid   = SwFont(13, true);
    HFONT fTitle = SwFont(15, true);
    HFONT fBig   = SwFont(28, true);

    /* 标题条 */
    RECT hdr;
    hdr.left = 0; hdr.right = W; hdr.top = 0; hdr.bottom = S(54);
    GradRect(hdc, hdr, RGB(104, 176, 234), RGB(32, 112, 184));
    {
        RECT hl = hdr;
        hl.top = hdr.bottom - S(1);
        HBRUSH hb = CreateSolidBrush(RGB(240, 248, 255));
        FillRect(hdc, &hl, hb);
        DeleteObject(hb);
    }
    SkinIcon(hdc, S(16), S(12), S(28), SKIN_IC_SEARCH, RGB(255, 255, 255));
    {
        std::wstring t;
        if (s_swOutcome == 0) t = LS(L"正在扫描", L"Scanning");
        else if (s_swOutcome == 3) t = LS(L"扫描已停止", L"Scan stopped");
        else if (s_swOutcome == 2) t = LS(L"扫描结束 · 有问题", L"Scan finished with problems");
        else t = g_threats.empty() ? LS(L"扫描完成", L"Scan finished")
                                   : LS(L"扫描完成 · 发现威胁", L"Scan finished with threats");
        HGDIOBJ of = SelectObject(hdc, fTitle);
        SetTextColor(hdc, RGB(255, 255, 255));
        SetBkMode(hdc, TRANSPARENT);
        RECT tr;
        tr.left = S(54); tr.right = W - S(12); tr.top = 0; tr.bottom = S(52);
        DrawTextW(hdc, t.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(hdc, of);
    }
    /* 8.0 修订：标题条不再画 ×（关闭一律走窗口下部按钮，运行期的 ×/Esc 语义容易误触） */

    /* 正文面板 */
    RECT panel;
    panel.left = S(14); panel.right = W - S(14);
    panel.top = S(62); panel.bottom = H - S(56);
    DrawPanel(hdc, panel);

    int x0 = S(34), xr = W - S(34);
    int y0 = S(136);

    /* 目标 + 引擎 / 病毒库 */
    {
        std::wstring line = g_scan.target.empty() ? LS(L"（未指定目标）", L"(no target)") : g_scan.target;
        SwDraw(hdc, fTitle, line, x0, S(74), xr, S(102), cDark, DT_LEFT);

        std::wstring v = LS(L"引擎 ", L"Engine ");
        v += g_scan.engine.empty() ? std::wstring(L"-") : g_scan.engine;
        v += LS(L"  ·  病毒库 ", L"  ·  database ");
        v += g_scan.sigs.empty() ? std::wstring(L"-") : g_scan.sigs;
        if (g_scan.knownViruses > 0)
            v += LS(L"（", L" (") + FormatThousands(g_scan.knownViruses) + LS(L" 条特征）", L" signatures)");
        if (!g_scan.sigDate.empty())
            v += L"  ·  " + DateCn(g_scan.sigDate);
        SwDraw(hdc, fBody, v, x0, S(102), xr, S(124), cGray, DT_LEFT);
    }

    /* 结果态的时间线：目标 → 引擎/库 → 结论 → 数字 */
    if (s_swOutcome != 0)
    {
        std::wstring line;
        COLORREF lc = cGreen;
        if (s_swOutcome == 1)
        {
            /* 8.0 修订：clamscan 发现威胁时退出码是 1，以前被归到"完成"，结论却写
               "未发现威胁"；现在按实际命中数给措辞 */
            if (!g_threats.empty())
            {
                line = LS(L"扫描完成，发现 ", L"Scan finished, ") + WInt((int)g_threats.size())
                     + LS(L" 个威胁，需要处理", L" threat(s) found");
                lc = cRed;
            }
            else
                line = LS(L"扫描完成，未发现威胁", L"Scan finished, no threats found");
        }
        else if (s_swOutcome == 3) { line = LS(L"已按你的要求停止本次扫描", L"Stopped at your request"); lc = cAmber; }
        else { line = LS(L"扫描结束，有问题需要处理", L"Scan finished with problems"); lc = cRed; }
        SwDraw(hdc, fTitle, line, x0, S(126), xr, S(152), lc, DT_LEFT);
    }

    bool prep = (s_swOutcome == 0 && g_scan.loadMs == 0 && g_scan.scannedFiles == 0);

    if (prep)
    {
        /* ---------------- 准备态：五个阶段打勾 ---------------- */
        int y = y0;
        for (int i = 0; i < SW_STAGE_N; i++)
        {
            int st;
            std::wstring note;
            if (i == 0)
            {
                st = 1;
                note = g_scan.engine.empty() ? std::wstring(L"-") : g_scan.engine;
            }
            else if (i == 1)
            {
                st = (g_scan.loadMs > 0) ? 1 : 3;
                if (st == 1) note = LS(L"用时 ", L"in ") + FormatDuration(g_scan.loadMs / 1000);
                else
                {
                    /* 8.2.3：戴库这一段 clamscan 不报进度，一直挂"读取中…"看着像死机。
                       这里按启动到现在的时间给一条只涨不退回的估计值（95% 封顶，
                       真加载完就直接跳到"用时 xx"），窗口每 400ms 重绘一次，数字会动。 */
                    DWORD el = GetTickCount() - g_scan.startTick;
                    note = LS(L"读取中… ", L"loading... ") + WInt(SwLoadPct(el)) + L"%";
                }
            }
            else if (i == 2)
            {
                int ls = ScanListState();
                if (ls == 0) { st = 3; note = LS(L"统计中…", L"counting..."); }
                else { st = 1; if (ls == 2) note = LS(L"达时限，按下限计", L"stopped at the time limit"); }
                if (st == 1 && note.empty())
                    note = WInt(ScanListFiles()) + LS(L" 个文件", L" files");
            }
            else if (i == 3)
                st = 0;
            else
                st = 0;

            UwDrawMark(hdc, x0 + S(12), y + S(14), st);
            SwDraw(hdc, fMid, SwStageLabel(i), x0 + S(34), y, xr - S(160), y + S(28),
                   (st == 1) ? cDark : (st == 3 ? cBlue : cGray), DT_LEFT);
            if (!note.empty())
                SwDraw(hdc, fBody, note, xr - S(160), y, xr, y + S(28),
                       (st == 3) ? cBlue : cGray, DT_RIGHT);
            y += S(40);
        }
        SwDraw(hdc, fBody, LS(L"准备阶段只读目录、不打开文件内容；实时防护照常工作。",
                              L"The preparation step only lists directories; real-time protection keeps running."),
               x0, y + S(6), xr, y + S(30), cGray, DT_LEFT);
    }
    else if (s_swOutcome == 0)
    {
        /* ---------------- 扫描态 ---------------- */
        int listFiles = ScanListFiles();
        int pct = s_swPct;

        SwDraw(hdc, fSmall, LS(L"已扫描", L"Scanned"), x0, y0, x0 + S(200), y0 + S(20), cGray, DT_LEFT);
        SwDraw(hdc, fBig, FormatThousands(g_scan.scannedFiles), x0, y0 + S(16), x0 + S(320), y0 + S(58), cDark, DT_LEFT);

        std::wstring right = LS(L"清单 ", L"list ");
        right += (listFiles > 0) ? FormatThousands(listFiles) : std::wstring(L"-");
        if (ScanListState() == 2) right += LS(L"（预计）", L" (est.)");
        SwDraw(hdc, fMid, right, xr - S(260), y0 + S(14), xr, y0 + S(44), cGray, DT_RIGHT);

        RECT bar;
        bar.left = x0; bar.right = xr; bar.top = y0 + S(68); bar.bottom = y0 + S(82);
        SwBar(hdc, bar, pct, RGB(58, 132, 208));
        std::wstring ps;
        if (listFiles > 0) ps = WInt(pct) + L"%";
        else ps = LS(L"统计中", L"counting");
        SwDraw(hdc, fBodyB, ps, xr - S(120), y0 + S(44), xr, y0 + S(66), cBlue, DT_RIGHT);

        SwDraw(hdc, fBody, g_scan.curFile.empty() ? LS(L"等待第一个文件结果…", L"waiting for the first file result...") : g_scan.curFile,
               x0, y0 + S(88), xr - S(70), y0 + S(112), cGray, DT_LEFT | DT_PATH_ELLIPSIS);

        /* 六张指标卡 */
        int cw = (xr - x0 - S(20)) / 3, ch = S(56);
        int cy = y0 + S(120);
        RECT c1;
        for (int i = 0; i < 6; i++)
        {
            int col = i % 3, row = i / 3;
            RECT cr;
            cr.left = x0 + col * (cw + S(10));
            cr.right = cr.left + cw;
            cr.top = cy + row * (ch + S(10));
            cr.bottom = cr.top + ch;

            std::wstring k, val;
            COLORREF vc = cDark;
            if (i == 0) { k = LS(L"清单文件", L"Files in list"); val = listFiles > 0 ? FormatThousands(listFiles) : LS(L"统计中…", L"counting..."); }
            else if (i == 1) { k = LS(L"清单目录", L"Folders"); val = FormatThousands(ScanListDirs()); }
            else if (i == 2)
            {
                k = LS(L"命中威胁", L"Threats");
                val = WInt((int)g_threats.size());
                if (!g_threats.empty()) vc = cRed;
            }
            else if (i == 3)
            {
                k = LS(L"扫描速度", L"Speed");
                /* 小样本下"0 个/秒"没有意义（单文件扫描必然为 0），显"—"更诚实 */
                val = (s_swSpeed > 0) ? (WInt(s_swSpeed) + LS(L" 个/秒", L" /s")) : std::wstring(L"—");
            }
            else if (i == 4)
            {
                k = LS(L"已用时", L"Elapsed");
                val = FormatDuration((GetTickCount() - g_scan.startTick) / 1000);
            }
            else
            {
                k = LS(L"预计剩余", L"Remaining");
                if (listFiles > 0 && s_swSpeed > 0 && listFiles > g_scan.scannedFiles)
                    val = FormatDuration((listFiles - g_scan.scannedFiles) / s_swSpeed);
                else
                    val = L"—";
            }
            SwCard(hdc, cr, fSmall, fBodyB, k, val, vc);
        }
    }
    else
    {
        /* ---------------- 完成态 ---------------- */
        int listFiles = ScanListFiles();
        DWORD elapsed = (GetTickCount() - g_scan.startTick) / 1000;

        int cw = (xr - x0 - S(20)) / 3, ch = S(52);
        int cy = S(162);
        RECT cr;
        for (int i = 0; i < 6; i++)
        {
            int col = i % 3, row = i / 3;
            cr.left = x0 + col * (cw + S(10));
            cr.right = cr.left + cw;
            cr.top = cy + row * (ch + S(10));
            cr.bottom = cr.top + ch;

            std::wstring k, val;
            COLORREF vc = cDark;
            if (i == 0) { k = LS(L"已扫描文件", L"Files scanned"); val = FormatThousands(g_scan.scannedFiles); }
            else if (i == 1) { k = LS(L"清单文件", L"Files in list"); val = listFiles > 0 ? FormatThousands(listFiles) : std::wstring(L"—"); }
            else if (i == 2)
            {
                k = LS(L"命中威胁", L"Threats");
                val = WInt((int)g_threats.size());
                if (!g_threats.empty()) { vc = cRed; }
            }
            else if (i == 3) { k = LS(L"错误数", L"Errors"); val = WInt(g_scan.errorCount); if (g_scan.errorCount > 0) vc = cRed; }
            else if (i == 4) { k = LS(L"用时", L"Elapsed"); val = FormatDuration(elapsed); }
            else
            {
                k = LS(L"平均速度", L"Average speed");
                /* 样本太小时不显示 0 个/秒：文件数 <10 或整除为 0 一律显"—" */
                {
                    int avg = (elapsed > 0) ? (int)(g_scan.scannedFiles / (int)elapsed) : 0;
                    if (g_scan.scannedFiles < 10 || avg <= 0) val = L"—";
                    else val = WInt(avg) + LS(L" 个/秒", L" /s");
                }
            }
            SwCard(hdc, cr, fSmall, fBodyB, k, val, vc);
        }

        /* 明细行 */
        int y = cy + 2 * (ch + S(10)) + S(6);
        struct Row { std::wstring k, v; };
        Row rows[3];
        rows[0].k = LS(L"引擎 / 病毒库", L"Engine / database");
        rows[0].v = (g_scan.engine.empty() ? std::wstring(L"-") : g_scan.engine) + L"  ·  " +
                    (g_scan.sigs.empty() ? std::wstring(L"-") : g_scan.sigs);
        rows[1].k = LS(L"引擎 + 库载入", L"Engine + DB load");
        rows[1].v = g_scan.loadMs > 0 ? FormatDuration(g_scan.loadMs / 1000) : std::wstring(L"—");
        rows[2].k = LS(L"清单统计", L"List counting");
        {
            std::wstring v = WInt(listFiles) + LS(L" 个文件 / ", L" files / ") + WInt(ScanListDirs()) + LS(L" 个目录", L" folders");
            int ls = ScanListState();
            if (ls == 2) v += LS(L"（到时限，仅下限）", L" (time limit reached)");
            if (ScanListMs() > 0) v += LS(L"，用时 ", L", ") + FormatDuration(ScanListMs() / 1000);
            rows[2].v = v;
        }
        for (int i = 0; i < 3; i++)
        {
            SwDraw(hdc, fBody, rows[i].k, x0, y, x0 + S(120), y + S(24), cGray, DT_LEFT);
            SwDraw(hdc, fBodyB, rows[i].v, x0 + S(128), y, xr, y + S(24), cDark, DT_LEFT);
            y += S(26);
        }

        if (!g_threats.empty())
        {
            int show = 0;
            for (size_t i = 0; i < g_threats.size() && show < 3; i++, show++)
            {
                std::wstring t = L"· " + g_threats[i].name + L"   " + g_threats[i].file;
                SwDraw(hdc, fBody, t, x0, y, xr, y + S(22), cRed, DT_LEFT | DT_PATH_ELLIPSIS);
                y += S(22);
            }
            if ((int)g_threats.size() > show)
            {
                SwDraw(hdc, fBody, LS(L"…… 其余见查杀清单", L"... see the threat list"),
                       x0, y, xr, y + S(22), cGray, DT_LEFT);
                y += S(22);
            }
        }
        else if (!s_swErr.empty())
        {
            RECT er;
            er.left = x0; er.right = xr; er.top = y; er.bottom = panel.bottom - S(8);
            HGDIOBJ of = SelectObject(hdc, fBody);
            SetTextColor(hdc, cRed);
            SetBkMode(hdc, TRANSPARENT);
            DrawTextW(hdc, s_swErr.c_str(), -1, &er, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_END_ELLIPSIS);
            SelectObject(hdc, of);
        }
    }

    /* 按钮 */
    for (int i = 0; i < s_swBtnN; i++)
    {
        RECT br = s_swBtn[i];
        bool hot = (i == s_swHover);
        bool primary = (i == s_swBtnN - 1) && (s_swOutcome != 0);
        if (primary)
        {
            COLORREF bt = (s_swDown == i && hot) ? RGB(30, 86, 152) : (hot ? RGB(88, 156, 228) : RGB(74, 142, 216));
            COLORREF bb = (s_swDown == i && hot) ? RGB(22, 68, 126) : (hot ? RGB(44, 112, 188) : RGB(34, 100, 176));
            FillGradRound(hdc, br, bt, bb, (br.bottom - br.top) / 2, true);
            SetTextColor(hdc, RGB(255, 255, 255));
        }
        else
        {
            HBRUSH wb = CreateSolidBrush(hot ? RGB(232, 242, 253) : RGB(255, 255, 255));
            HPEN pn = CreatePen(PS_SOLID, S(1) > 0 ? S(1) : 1, hot ? RGB(120, 176, 226) : RGB(170, 200, 230));
            HGDIOBJ ob = SelectObject(hdc, wb);
            HGDIOBJ op = SelectObject(hdc, pn);
            int rr0 = br.bottom - br.top;
            RoundRect(hdc, br.left, br.top, br.right, br.bottom, rr0, rr0);
            SelectObject(hdc, ob);
            SelectObject(hdc, op);
            DeleteObject(wb);
            DeleteObject(pn);
            SetTextColor(hdc, RGB(46, 110, 178));
        }
        SelectObject(hdc, fBodyB);
        const wchar_t* cap;
        if (s_swOutcome == 0)
            cap = (i == 0) ? LS(L"后台运行", L"Run in background") : LS(L"停止扫描", L"Stop scan");
        else
            cap = (i == 0) ? LS(L"查看日志", L"Open log") : LS(L"关闭", L"Close");
        DrawTextW(hdc, cap, -1, &br, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    /* 8.2.0：字体由 NtFontCached 统一持有，窗口这里不再 DeleteObject */
}

static void SwPaintWindow(HWND h)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    if (rc.right > 0 && rc.bottom > 0)
    {
        if (BackBufEnsure(&s_swBuf, rc.right, rc.bottom))
        {
            SwPaint(s_swBuf.dc, rc);
            RECT r = ps.rcPaint;
            if (r.right <= r.left || r.bottom <= r.top) r = rc;
            BitBlt(hdc, r.left, r.top, r.right - r.left, r.bottom - r.top, s_swBuf.dc, r.left, r.top, SRCCOPY);
        }
        else
            SwPaint(hdc, rc);
    }
    EndPaint(h, &ps);
}

/* 400ms 一跳：算速度、推百分比，再整窗重绘一次（双缓冲，不闪） */
static void SwTick(HWND h)
{
    if (s_swOutcome == 0)
    {
        DWORD now = GetTickCount();
        if (s_swSpeedTick == 0) { s_swSpeedTick = now; s_swSpeedBase = g_scan.scannedFiles; }
        else if (now - s_swSpeedTick >= 900)
        {
            int d = g_scan.scannedFiles - s_swSpeedBase;
            int sec = (int)((now - s_swSpeedTick) / 1000);
            if (sec < 1) sec = 1;
            int v = d / sec;
            /* 两拍平滑：瞬时值抖动太大，"414 → 1 → 380" 这种读数没法看 */
            s_swSpeed = (s_swSpeed > 0) ? (s_swSpeed + v) / 2 : v;
            s_swSpeedTick = now;
            s_swSpeedBase = g_scan.scannedFiles;
        }
        int disc = ScanListFiles();
        if (disc > 0)
        {
            int p = g_scan.scannedFiles * 100 / disc;
            if (p > 100) p = 100;
            if (p > s_swPct) s_swPct = p;
        }
    }
    InvalidateRect(h, NULL, FALSE);
}

static void SwSyncAnim()
{
    g_scanWinShown = (s_swWnd != NULL && IsWindow(s_swWnd) && IsWindowVisible(s_swWnd));
    /* 主界面放大镜：窗口在台前就停，收进后台就转 */
    g_spinHot = false;
    UiAnimSync(g_scan.running);
    RefreshInfoPanel();
    if (g_hMain && IsWindow(g_hMain)) HoverForceRescan();
}

bool ScanWinIsOpen()  { return s_swWnd != NULL && IsWindow(s_swWnd); }
bool ScanWinIsShown() { return ScanWinIsOpen() && IsWindowVisible(s_swWnd); }

void ScanWinAnimSync() { SwSyncAnim(); }

void ScanWinRefresh()
{
    if (!ScanWinIsOpen()) return;
    InvalidateRect(s_swWnd, NULL, FALSE);
}

/* 8.0 修订：全面查杀是两段串行（常用位置 → 全盘），第二段复用同一个窗口。
   以前只 Refresh，窗口里还留着上一段的 100%、速度、完成结论；现在每段开头
   把运行态指标复位，并把窗口高度从结果态收回运行态。 */
void ScanWinPhaseReset()
{
    if (!ScanWinIsOpen()) return;
    s_swOutcome = 0;
    s_swErr.clear();
    s_swPct = 0;
    s_swSpeed = 0;
    s_swSpeedBase = g_scan.scannedFiles;
    s_swSpeedTick = GetTickCount();
    s_swDown = -1;
    s_swHover = -1;

    RECT wr;
    GetWindowRect(s_swWnd, &wr);
    int W = wr.right - wr.left, H = SwHeight();
    SwLayoutButtons(W, H);
    SetWindowPos(s_swWnd, NULL, 0, 0, W, H, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    {
        HRGN rg = CreateRoundRectRgn(0, 0, W + 1, H + 1, S(16), S(16));
        SetWindowRgn(s_swWnd, rg, TRUE);
    }
    InvalidateRect(s_swWnd, NULL, FALSE);
    SwSyncAnim();
}

void ScanWinShow()
{
    if (!ScanWinIsOpen()) return;
    ShowWindow(s_swWnd, SW_SHOWNORMAL);
    SetForegroundWindow(s_swWnd);
    SwSyncAnim();
}

void ScanWinHideToBack()
{
    if (!ScanWinIsShown()) return;
    s_swTrayHidden = false;      /* 用户主动"后台运行"：主界面回来时不要强行弹回 */
    ShowWindow(s_swWnd, SW_HIDE);
    SwSyncAnim();
}

/* 主界面收托盘时连带藏起扫描窗：记住这次是"被主界面带走的"，
   主界面回来时要把结果态窗口一起叫回来（8.0 修订：以前只按 g_scan.running 判断，
   扫描结束后结果窗就再也不回来了） */
void ScanWinHideForTray()
{
    if (!ScanWinIsShown()) return;
    s_swTrayHidden = true;
    ShowWindow(s_swWnd, SW_HIDE);
    LogLine(LS(L"[窗口] 扫描窗口随主界面收进后台（结果态=", L"[Window] scan window hidden with tray (result=")
            + WInt(s_swOutcome != 0 ? 1 : 0) + L")");
    SwSyncAnim();
}

bool ScanWinWasTrayHidden()
{
    return s_swTrayHidden;
}

void ScanWinShowIfTrayHidden()
{
    if (!s_swTrayHidden) return;
    s_swTrayHidden = false;
    if (ScanWinIsOpen() && !ScanWinIsShown()) ScanWinShow();
}

void ScanWinRestore()
{
    if (!ScanWinIsOpen()) return;
    ScanWinShow();
}

void ScanWinClose()
{
    HWND h = s_swWnd;
    s_swWnd = NULL;
    if (h && IsWindow(h)) DestroyWindow(h);
    SwSyncAnim();
}

static void SwStopClicked()
{
    if (s_swOutcome != 0) return;
    LogLine(LS(L"[用户操作] 在扫描窗口中停止扫描", L"[User] Stop requested in the scan window"));
    StopScan();
    ScanWinRefresh();
}

static LRESULT CALLBACK ScanWinProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
        SwPaintWindow(h);
        return 0;

    case WM_PRINTCLIENT:
    {
        RECT rc;
        GetClientRect(h, &rc);
        if (rc.right > 0 && rc.bottom > 0) SwPaint((HDC)wp, rc);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_TIMER:
        SwTick(h);
        return 0;

    case WM_NCHITTEST:
    {
        LRESULT r = DefWindowProcW(h, msg, wp, lp);
        if (r == HTCLIENT)
        {
            POINT p;
            p.x = (short)LOWORD(lp); p.y = (short)HIWORD(lp);
            ScreenToClient(h, &p);
            RECT rc;
            GetClientRect(h, &rc);
            if (p.y < S(52)) return HTCAPTION;   /* ×已去掉：整条标题栏都可拖动 */
        }
        return r;
    }

    case WM_MOUSEMOVE:
    {
        POINT p;
        p.x = (short)LOWORD(lp); p.y = (short)HIWORD(lp);
        int hv = -1;
        for (int i = 0; i < s_swBtnN; i++)
            if (PtInRect(&s_swBtn[i], p)) { hv = i; break; }
        if (hv != s_swHover)
        {
            s_swHover = hv;
            InvalidateRect(h, NULL, FALSE);
            TRACKMOUSEEVENT tme;
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = h;
            tme.dwHoverTime = 0;
            TrackMouseEvent(&tme);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        if (s_swHover != -1) { s_swHover = -1; InvalidateRect(h, NULL, FALSE); }
        return 0;

    case WM_LBUTTONDOWN:
    {
        POINT p;
        p.x = (short)LOWORD(lp); p.y = (short)HIWORD(lp);
        for (int i = 0; i < s_swBtnN; i++)
            if (PtInRect(&s_swBtn[i], p)) { s_swDown = i; InvalidateRect(h, NULL, FALSE); break; }
        return 0;
    }

    case WM_LBUTTONUP:
    {
        POINT p;
        p.x = (short)LOWORD(lp); p.y = (short)HIWORD(lp);
        int down = s_swDown;
        s_swDown = -1;
        if (down >= 0 && down < s_swBtnN && PtInRect(&s_swBtn[down], p))
        {
            if (s_swOutcome == 0)
            {
                if (down == 0) ScanWinHideToBack();   /* 后台运行 ≠ 停止 */
                else SwStopClicked();
            }
            else if (down == 0)
                PostMessageW(g_hUi ? g_hUi : h, WM_COMMAND, IDM_TOOL_VIEWLOG, 0);
            else
                ScanWinClose();
            return 0;
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }

    case WM_KEYDOWN:
        /* 运行期 Esc = 收进后台（不是停止），结果态才是关闭 */
        if (wp == VK_ESCAPE || wp == VK_RETURN)
        {
            if (s_swOutcome == 0) ScanWinHideToBack();
            else ScanWinClose();
            return 0;
        }
        return 0;

    case WM_CLOSE:
        if (s_swOutcome == 0) { ScanWinHideToBack(); return 0; }
        ScanWinClose();
        return 0;

    case WM_DESTROY:
        LogLine(LS(L"[窗口] 扫描窗口关闭（结果态=", L"[Window] scan window destroyed (result=")
                + WInt(s_swOutcome != 0 ? 1 : 0) + L")");
        KillTimer(h, 1);
        BackBufRelease(&s_swBuf);      /* 8.2.0：随手放掉缓存位图 */
        if (s_swWnd == h) s_swWnd = NULL;
        return 0;
    }
    if (msg == WM_SYSCOMMAND) return 0;
    return DefWindowProcW(h, msg, wp, lp);
}

void ScanWinCreate(HWND owner)
{
    static bool clsDone = false;
    if (!clsDone)
    {
        WNDCLASSEXW wc;
        ZeroMemory(&wc, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW;   /* 8.2.0：系统投影 */
        wc.lpfnWndProc = ScanWinProc;
        wc.hInstance = g_hInst;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.hbrBackground = NULL;
        wc.lpszClassName = L"ClamAVGuardScan";
        RegisterClassExW(&wc);
        clsDone = true;
    }

    /* 上一轮的结果窗还开着：原地复用，重新变回运行态 */
    if (ScanWinIsOpen())
    {
        s_swOutcome = 0;
        s_swErr.clear();
        s_swPct = 0;
        s_swSpeed = 0;
        s_swSpeedTick = 0;
        s_swSpeedBase = 0;
        s_swHover = -1;
        s_swDown = -1;
        s_swTrayHidden = false;
        RECT wr;
        GetWindowRect(s_swWnd, &wr);
        int W = wr.right - wr.left, H = SwHeight();
        SwLayoutButtons(W, H);
        SetWindowPos(s_swWnd, NULL, 0, 0, W, H, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        {
            HRGN rg = CreateRoundRectRgn(0, 0, W + 1, H + 1, S(16), S(16));
            SetWindowRgn(s_swWnd, rg, TRUE);
        }
        ScanWinShow();
        return;
    }

    s_swOutcome = 0;
    s_swErr.clear();
    s_swPct = 0;
    s_swSpeed = 0;
    s_swSpeedTick = 0;
    s_swSpeedBase = 0;
    s_swHover = -1;
    s_swDown = -1;

    int W = S(680), H = SwHeight();
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int px = wa.left + ((wa.right - wa.left) - W) / 2;
    int py = wa.top + ((wa.bottom - wa.top) - H) / 2 - S(40);
    if (py < wa.top + S(10)) py = wa.top + S(10);
    SwLayoutButtons(W, H);

    s_swOwner = owner;
    s_swWnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"ClamAVGuardScan",
        LS(L"扫描详情", L"Scan details"), WS_POPUP,
        px, py, W, H, owner, NULL, g_hInst, NULL);
    if (!s_swWnd) return;
    {
        HRGN wr = CreateRoundRectRgn(0, 0, W + 1, H + 1, S(16), S(16));
        SetWindowRgn(s_swWnd, wr, TRUE);
    }
    SetTimer(s_swWnd, 1, 400, NULL);
    ShowWindow(s_swWnd, SW_SHOWNORMAL);
    UpdateWindow(s_swWnd);
    SwSyncAnim();
}

void ScanWinFinish(bool ok, bool stopped, const std::wstring& err)
{
    if (!ScanWinIsOpen()) return;
    s_swOutcome = stopped ? 3 : (ok ? 1 : 2);
    s_swErr = err;
    s_swDown = -1;
    s_swHover = -1;

    RECT wr;
    GetWindowRect(s_swWnd, &wr);
    int W = wr.right - wr.left, H = SwHeight();
    SwLayoutButtons(W, H);
    SetWindowPos(s_swWnd, NULL, 0, 0, W, H, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    {
        HRGN rg = CreateRoundRectRgn(0, 0, W + 1, H + 1, S(16), S(16));
        SetWindowRgn(s_swWnd, rg, TRUE);
    }
    /* 后台跑完的任务：自动把窗口叫到前面（这是用户唯一能看结果的地方） */
    if (!IsWindowVisible(s_swWnd))
    {
        ShowWindow(s_swWnd, SW_SHOWNORMAL);
        SetForegroundWindow(s_swWnd);
    }
    InvalidateRect(s_swWnd, NULL, FALSE);
    SwSyncAnim();
}

/* 自绘提示框/确认框的模态循环里会继续派发消息（含托盘菜单、快捷键），
   所以任务入口要问一句"现在是不是有提示框开着"，避免在提示框之上又起一个任务 */
bool NoticeActive()
{
    return g_ntWnd != NULL && IsWindow(g_ntWnd);
}

/* 与主界面同风格的是/否确认框：右侧按钮为主操作，Esc 等同取消。
   返回 true = 点了"确定/开始"那一侧。 */
bool ShowConfirm(HWND owner, const wchar_t* title, const std::wstring& body,
                 const wchar_t* okLabel, const wchar_t* cancelLabel, bool defaultCancel)
{
    const wchar_t* labels[2] = { cancelLabel ? cancelLabel : LS(L"取消", L"Cancel"),
                                 okLabel ? okLabel : LS(L"确定", L"OK") };
    /* 8.2.0：defaultCancel —— 删除/清空这类不可撤销的操作，默认焦点放在"取消"上，
       回车不再等于"我确定"（对齐原来 MessageBox 的 MB_DEFBUTTON2 行为） */
    int r = ShowNoticeEx(owner, title, body, false, labels, 2, defaultCancel ? 0 : 1, 0);
    return r == 1;
}

int AskThreatAction(HWND owner, const std::wstring& body)
{
    /* 按钮（左→右）：忽略 / 排除此文件 / 删除文件 / 隔离文件（默认，最右）
       返回：1 = 隔离，2 = 删除，3 = 排除此文件，0 = 忽略 */
    const wchar_t* labels[4] = { LS(L"忽略", L"Ignore"),
                                 LS(L"排除此文件", L"Exclude file"),
                                 LS(L"删除文件", L"Delete file"),
                                 LS(L"隔离文件", L"Quarantine file") };
    int r = ShowNoticeEx(owner, LS(L"威胁处理", L"Threat handling"), body, true, labels, 4, 3, 0);
    if (r == 3) return 1;
    if (r == 2) return 2;
    if (r == 1) return 3;
    return 0;
}

/* ==================================================================
   位图底图模式：整幅效果图 + 文字层 + 透明热区
   ================================================================== */
static const int UI_BASE_W = 1942;   /* 底图设计宽度 */
static const int UI_BASE_H = 1214;   /* 整窗底图设计高度 */
static const int UI_TOP_H  = 560;    /* 旧版上半部底图设计高度（回退用） */

struct FontSlot { int px; bool bold; HFONT f; };
static FontSlot g_fs[16];
static int      g_fsN = 0;

static HFONT FontPx(int px, bool bold)
{
    int i;
    if (px < 8) px = 8;
    for (i = 0; i < g_fsN; i++)
        if (g_fs[i].px == px && g_fs[i].bold == bold) return g_fs[i].f;
    if (g_fsN >= 16) return bold ? g_fBold : g_fUI;
    HFONT f = CreateFontW(-px, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL,
                          FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    g_fs[g_fsN].px = px; g_fs[g_fsN].bold = bold; g_fs[g_fsN].f = f;
    g_fsN++;
    return f;
}

/* 设计坐标 → 客户区像素（DK 见文件头部定义） */

/* 一行文字（设计坐标，垂直居中） */
static void UIText(HDC hdc, const std::wstring& s, int x1, int y1, int x2, int y2,
                   int px, COLORREF col, bool bold, UINT align)
{
    HGDIOBJ of = SelectObject(hdc, FontPx(px, bold));
    SetTextColor(hdc, col);
    SetBkMode(hdc, TRANSPARENT);
    RECT r;
    r.left = DK(x1); r.top = DKY(y1); r.right = DK(x2); r.bottom = DKY(y2);
    DrawTextW(hdc, s.c_str(), -1, &r, align | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, of);
}

/* 像素坐标版文字绘制（状态栏等跟窗口高度走的区域用） */
static void UITextPx(HDC hdc, const std::wstring& s, int l, int t, int r, int b,
                     int px, COLORREF col, bool bold, UINT align)
{
    HGDIOBJ of = SelectObject(hdc, FontPx(px, bold));
    SetTextColor(hdc, col);
    SetBkMode(hdc, TRANSPARENT);
    RECT rc;
    rc.left = l; rc.top = t; rc.right = r; rc.bottom = b;
    DrawTextW(hdc, s.c_str(), -1, &rc, align | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, of);
}

/* 让 owner-draw 控件背后的父窗口内容重画一遍（按钮才能真正“透明”） */
static void PaintParentUnder(HWND ctl, HDC hdc, const RECT& rc)
{
    (void)ctl; (void)hdc; (void)rc;
}

/* 位图仍被 SelectObject 选在 DC 里时，DeleteObject 会直接失败 —— 整张位图
   句柄就漏在那里，反复改变窗口尺寸时越积越多（整窗位图一次就是好几 MB）。
   这里把一张进程级的 1x1 占位位图选进去顶掉它，再删位图、删 DC。
   占位位图全局只有一个并长期复用，所以不会自己变成新的泄漏源。 */
static HBITMAP ScratchBitmap()
{
    static HBITMAP s_scratch = NULL;
    if (!s_scratch) s_scratch = CreateBitmap(1, 1, 1, 1, NULL);
    return s_scratch;
}

static void DestroyMemoryDC(HDC* pdc, HBITMAP* pbmp)
{
    HDC dc = *pdc;
    HBITMAP bmp = *pbmp;
    *pdc = NULL;
    *pbmp = NULL;
    if (!dc)
    {
        if (bmp) DeleteObject(bmp);
        return;
    }
    HBITMAP scratch = ScratchBitmap();
    HBITMAP cur = scratch ? (HBITMAP)SelectObject(dc, scratch) : NULL;
    if (bmp) DeleteObject(bmp);
    DeleteDC(dc);
    if (cur && cur != bmp && cur != scratch) DeleteObject(cur);
}

static void EnsureCache(int W, int H)
{
    if (W <= 0 || H <= 0) return;
    if (g_cacheDC && W == g_cacheW && H == g_cacheH) return;
    HDC sdc = GetDC(NULL);
    if (g_cacheDC) DestroyMemoryDC(&g_cacheDC, &g_cacheBmp);
    g_cacheDC = CreateCompatibleDC(sdc);
    g_cacheBmp = CreateCompatibleBitmap(sdc, W, H);
    if (g_cacheDC && g_cacheBmp) SelectObject(g_cacheDC, g_cacheBmp);
    ReleaseDC(NULL, sdc);
    g_cacheW = W; g_cacheH = H;
}

/* 底图缩放缓存：只有窗口尺寸变化才重建，重建时做一次高质量缩放 */
static void EnsureBgCache(int W, int H)
{
    if (W <= 0 || H <= 0) return;
    if (g_bgDC && W == g_bgW && H == g_bgH) return;

    if (g_bgDC) DestroyMemoryDC(&g_bgDC, &g_bgBmp);
    HDC sdc = GetDC(NULL);
    g_bgDC  = CreateCompatibleDC(sdc);
    g_bgBmp = CreateCompatibleBitmap(sdc, W, H);
    ReleaseDC(NULL, sdc);
    if (!g_bgDC || !g_bgBmp) { if (g_bgDC) { DeleteDC(g_bgDC); g_bgDC = NULL; } if (g_bgBmp) { DeleteObject(g_bgBmp); g_bgBmp = NULL; } return; }
    SelectObject(g_bgDC, g_bgBmp);

    RECT rr;
    rr.left = 0; rr.top = 0; rr.right = W; rr.bottom = H;
    SkinDrawStretch(g_bgDC, SKIN_FULL, rr);
    g_bgW = W; g_bgH = H;
}

static void CacheBlit(HWND ctl, HDC hdc, const RECT& rc)
{
    if (!g_cacheDC) return;
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;
    /* 按钮 DC 的坐标是相对按钮自己的，先换算成父客户区坐标再去取缓存 */
    POINT p;
    p.x = 0; p.y = 0;
    HWND par = GetParent(ctl);
    if (par) MapWindowPoints(ctl, par, &p, 1);
    else { p.x = 0; p.y = 0; }
    BitBlt(hdc, rc.left, rc.top, w, h, g_cacheDC, p.x + rc.left, p.y + rc.top, SRCCOPY);
}

static const wchar_t* kMenuText[5] = { L"文件", L"扫描", L"更新", L"工具", L"帮助" };
static const wchar_t* kMenuTextEn[5] = { L"File", L"Scan", L"Update", L"Tools", L"Help" };
static const wchar_t* MT(int i) { return (g_lang == LANG_EN) ? kMenuTextEn[i] : kMenuText[i]; }
static int g_menuHitL[5] = { 0,0,0,0,0 };
static int g_menuHitR[5] = { 0,0,0,0,0 };
static int g_menuHot = -1;   /* 悬停中的菜单项下标，-1 = 没有 */

/* 右侧插画里那枚圆形徽章（底图原本画的绿对勾）：只看「开机自动启动 + 实时防护」的合计状态。
   两个都开 = 绿对勾；只要有一个没开 = 红叉（细节看悬停提示）。
   7.5.2 起它只做状态指示，点击不再切换开关——开关统一收口到「设置」与托盘菜单，
   同一个开关散落在三处最容易出现"点了没反应/状态对不上"。悬停浮出三行提示。 */
static bool g_badgeHover = false;

/* 两个联动开关是否都在开启状态（徽章外观按它取） */
static bool BadgeAllOn()
{
    return g_cfg.autoStart && g_cfg.rtEnabled;
}

static void CalcBadgeRect(RECT* rc)
{
    /* 贴图画布 340px 铺到 306 设计像素：红盘直径仍是 157.5，不放大图标；
       多出来的余量是贴图自带的一圈柔和落影，用来把底图绿对勾溢出的绿色投影压掉 */
    rc->left   = DK(1584);
    rc->top    = DKY(819);
    rc->right  = DK(1890);
    rc->bottom = DKY(1125);
}

/* 红盘本体（不含落影）矩形：命中判定与悬停气泡都按它对齐 */
static void CalcBadgeDiscRect(RECT* rc)
{
    rc->left   = DK(1658);
    rc->top    = DKY(893);
    rc->right  = DK(1816);
    rc->bottom = DKY(1051);
}

/* 圆形命中：只认圆内，避免四个角误触 */
static bool HitBadge(int x, int y)
{
    RECT r;
    CalcBadgeDiscRect(&r);
    double cx = (r.left + r.right) * 0.5;
    double cy = (r.top + r.bottom) * 0.5;
    double rad = (r.right - r.left) * 0.5;
    double dx = x - cx, dy = y - cy;
    return (dx * dx + dy * dy) <= (rad * rad);
}

/* 徽章 + 悬停气泡需要刷新的范围 */
static void BadgeDirtyRect(RECT* rc)
{
    RECT r;
    CalcBadgeRect(&r);
    rc->left   = r.left - DK(404);
    rc->top    = r.top - DK(28);        /* 悬停放大的上溢量 */
    rc->right  = r.right + DK(28);
    rc->bottom = r.bottom + DK(24);
    if (rc->left < 0) rc->left = 0;
}

static void DrawAutoBadge(HDC hdc)
{
    if (!g_uiBmp) return;

    RECT r;
    CalcBadgeRect(&r);
    /* 已开启（两个都开）时什么都不画：底图自带的绿对勾和绿叶就是最好的那一版；
       只要有一个没开就盖上贴图——先把书上的绿叶换成红色版本（同位置、同尺寸，
       除叶子颜色外像素与底图逐位相同，所以边缘无缝），
       再盖红叉（贴图自带柔和落影，把绿对勾外圈溢出的绿色投影一并压掉） */
    if (!BadgeAllOn())
    {
        RECT lr;
        lr.left   = DK(1360);
        lr.top    = DKY(846);
        lr.right  = DK(1570);
        lr.bottom = DKY(1050);
        SkinDrawStretch(hdc, SKIN_LEAF_RED, lr);
        SkinDrawStretch(hdc, SKIN_BADGE_OFF, r);
    }

    if (!g_badgeHover) return;

    /* 悬停立体化：把徽章按 1.12 放大、中心对齐并上浮 3 设计像素贴回原位。
       放大后的贴图范围（341 设计像素）大于原位 306，原徽章连同外圈光晕被完全覆盖；
       贴图外缘自带羽化，与插画背景柔和相接，不会被看出贴块边界。 */
    RECT er;
    {
        RECT br0;
        CalcBadgeRect(&br0);
        int bw = br0.right - br0.left;
        int bh = br0.bottom - br0.top;
        int nw = (int)(bw * 1.12f + 0.5f);
        int nh = (int)(bh * 1.12f + 0.5f);
        int cx = (br0.left + br0.right) / 2;
        int cy = (br0.top + br0.bottom) / 2 - DKY(3);
        er.left   = cx - nw / 2;
        er.top    = cy - nh / 2;
        er.right  = er.left + nw;
        er.bottom = er.top + nh;
        SkinDrawStretch(hdc, BadgeAllOn() ? SKIN_LIFT_BADGE_ON : SKIN_LIFT_BADGE_OFF, er);
    }

    /* 悬停提示：7.5.2 起徽章只做状态指示，不再点击切换，第三行改成指路 */
    const wchar_t* l1 = g_cfg.autoStart
        ? LS(L"开机自启：已开启", L"Start with Windows: ON")
        : LS(L"开机自启：已关闭", L"Start with Windows: OFF");
    const wchar_t* l2 = g_cfg.rtEnabled
        ? LS(L"实时防护：已开启", L"Real-time protection: ON")
        : LS(L"实时防护：已关闭", L"Real-time protection: OFF");
    const wchar_t* l3 = LS(L"开关：设置 → 自动化 / 实时防护", L"Switches: Settings > Automation / RT");
    const wchar_t* lines[3] = { l1, l2, l3 };

    /* 气泡只占右侧插画区：右边贴住徽章，左边不越过查杀清单的右边界，
       否则会被列表子控件盖住（子控件永远画在父窗口之上） */
    SetBkMode(hdc, TRANSPARENT);

    int limitL = DK(1252);      /* 查杀清单右边界之外 */
    RECT dr;
    CalcBadgeDiscRect(&dr);     /* 垂直居中仍按圆盘本体 */
    int limitR = er.left - DK(14);   /* 右端让开放大后的徽章左边缘 */
    int avail = limitR - limitL;

    /* 三行文字按可用宽度挑字号：19 → 17 → 15，挑第一个装得下的，
       保证英文长句不被裁掉（中文两版也不会缩成蚂蚁字） */
    static const int cand[] = { 19, 17, 15 };
    int fs = cand[2];
    int maxw = 0;
    HGDIOBJ of = NULL;
    for (int ci = 0; ci < 3; ci++)
    {
        if (of) SelectObject(hdc, of);
        of = SelectObject(hdc, FontPx(DK(cand[ci]), false));
        maxw = 0;
        for (int i = 0; i < 3; i++)
        {
            SIZE ts;
            ts.cx = 0; ts.cy = 0;
            GetTextExtentPoint32W(hdc, lines[i], lstrlenW(lines[i]), &ts);
            if ((int)ts.cx > maxw) maxw = (int)ts.cx;
        }
        fs = cand[ci];
        if (maxw + DK(26) <= avail) break;
    }
    (void)fs;

    int lineH = DK(26);
    int th = lineH * 3 + DK(18);
    int tw = maxw + DK(26);
    if (tw > avail) tw = avail;
    if (tw < DK(80)) tw = DK(80);

    RECT br;
    br.right  = limitR;
    br.left   = limitR - tw;
    br.top    = (dr.top + dr.bottom) / 2 - th / 2;
    br.bottom = br.top + th;

    HBRUSH bg = CreateSolidBrush(RGB(255, 255, 255));
    HPEN   pn = CreatePen(PS_SOLID, 1, RGB(146, 180, 222));
    HGDIOBJ ob = SelectObject(hdc, bg);
    HGDIOBJ op = SelectObject(hdc, pn);
    RoundRect(hdc, br.left, br.top, br.right, br.bottom, DK(14), DK(14));
    SelectObject(hdc, op);
    SelectObject(hdc, ob);
    DeleteObject(bg);
    DeleteObject(pn);

    for (int i = 0; i < 3; i++)
    {
        RECT tr = br;
        tr.left += DK(6);
        tr.right -= DK(6);
        tr.top = br.top + DK(9) + lineH * i;
        tr.bottom = tr.top + lineH;
        SetTextColor(hdc, i < 2 ? RGB(26, 66, 120) : RGB(96, 128, 168));
        DrawTextW(hdc, lines[i], -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    SelectObject(hdc, of);
}

/* 悬停项的重绘区域（含下方阴影需要的余量） */
static void MenuDirtyRect(int i, RECT* out)
{
    out->left   = g_menuHitL[i] - DK(10);
    out->right  = g_menuHitR[i] + DK(10);
    out->top    = DKY(88) - DK(8);
    out->bottom = DKY(146) + DK(12);
}

/* 自绘菜单条文字，同时记录点击热区（像素坐标）。
   鼠标悬停的那一项在文字下方压一层浅色投影，作为"当前指向哪一项"的区分。 */
static void DrawMenuText(HDC hdc)
{
    HGDIOBJ of = SelectObject(hdc, FontPx(DK(26), false));
    int y1 = DKY(88);
    int y2 = DKY(142);
    int x = DK(70);
    int i;
    for (i = 0; i < 5; i++)
    {
        const wchar_t* mt = MT(i);
        SIZE sz;
        sz.cx = 0; sz.cy = 0;
        GetTextExtentPoint32W(hdc, mt, lstrlenW(mt), &sz);
        RECT r;
        r.left = x - DK(12);
        r.top = y1;
        r.right = x + sz.cx + DK(12);
        r.bottom = y2;
        g_menuHitL[i] = r.left;
        g_menuHitR[i] = r.right;

        if (i == g_menuHot)
        {
            /* 两遍浅色字下移叠加 = 字下方一层柔和投影（越往下越浅） */
            RECT rs = r;
            int dy;
            for (dy = DK(2); dy <= DK(4); dy += DK(1))
            {
                rs = r;
                OffsetRect(&rs, 0, dy);
                SetTextColor(hdc, dy <= DK(2) ? RGB(150, 178, 214) : RGB(196, 213, 234));
                DrawTextW(hdc, mt, -1, &rs, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        }

        SetTextColor(hdc, RGB(30, 76, 134));
        DrawTextW(hdc, mt, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        x += sz.cx + DK(46);
    }
    SelectObject(hdc, of);
}

/* 7.5.3：页签彻底取消。7.5.2 曾用 PatchTabBand 在运行时把底图上的第 2、3 个页签
   抹掉，但"抹像素"本身就有接缝——取样带不是同一横向位置的渐变，页签右边缘的深蓝
   描边又正好落在补丁起刀处，于是留下一条硬竖线和一片发平的色块。
   现在改成把页签从底图里彻底重画掉（一次性、离线），运行时不再做任何像素修补。 */

/* 底图模式下的整窗绘制：整幅效果图当背景，代码只写字 */
static void PaintBitmapUI(HDC hdc, int W, int H)
{
    g_k  = (double)W / (double)UI_BASE_W;
    g_ky = (double)H / (double)UI_BASE_H;

    RECT rcAll;
    rcAll.left = 0; rcAll.top = 0; rcAll.right = W; rcAll.bottom = H;

    if (SkinHas(SKIN_FULL))
    {
        /* 缩放结果有缓存，每帧只做一次 1:1 BitBlt，不再重复高质量重采样 */
        EnsureBgCache(W, H);
        if (g_bgDC) BitBlt(hdc, 0, 0, W, H, g_bgDC, 0, 0, SRCCOPY);
        else SkinDrawStretch(hdc, SKIN_FULL, rcAll);
    }
    else
    {
        GradRect(hdc, rcAll, RGB(226, 240, 253), RGB(198, 221, 246));
        if (SkinHas(SKIN_TOP))
        {
            RECT rt;
            rt.left = 0; rt.top = 0; rt.right = W; rt.bottom = DKY(UI_TOP_H);
            SkinDrawStretch(hdc, SKIN_TOP, rt);
        }
    }

    SetBkMode(hdc, TRANSPARENT);

    /* 菜单条 */
    DrawMenuText(hdc);

    /* 产品名 + 版本号（盾牌在底图里） */
    UIText(hdc, APP_NAME, 262, 152, 900, 252, DK(66), RGB(15, 58, 112), true, DT_LEFT);
    UIText(hdc, APP_VER, 765, 152, 1030, 252, DK(66), RGB(146, 192, 236), true, DT_LEFT);

    /* 7.5.3：页签取消后，"当前在哪"由卡片内的一行标题承担。
       底图上卡片顶边在 320、入口面板在 380，中间 60px 正好放一行 30px 的标题。
       本函数只在底图模式（g_uiBmp）下调用，无底图时走 PaintChrome3 的极简界面。 */
    UIText(hdc, LS(L"安全中心", L"Security Center"),
           96, 355, 600, 399, DK(36), RGB(16, 62, 124), true, DT_LEFT);

    /* 右侧库信息 */
    {
        std::wstring sigsTxt = g_scan.sigs.empty() ? std::wstring(L"-") : g_scan.sigs;
        std::wstring engTxt  = g_scan.engine.empty() ? std::wstring(L"-") : g_scan.engine;
        std::wstring dateTxt = g_scan.sigDate.empty() ? std::wstring(L"-") : DateCn(g_scan.sigDate);
        std::wstring l1, l2;
        if (g_lang == LANG_EN)
        {
            l1 = L"Virus database " + sigsTxt + L"  ·  Engine " + engTxt;
            l2 = L"Updated " + dateTxt;
        }
        else
        {
            l1 = L"病毒库 " + sigsTxt;
            l1 += L"  ·  引擎 " + engTxt;
            l2 = L"库时间 " + dateTxt;
        }
        UIText(hdc, l1, 1120, 156, 1874, 202, DK(26), RGB(16, 62, 124), false, DT_RIGHT);
        UIText(hdc, l2, 1120, 202, 1874, 248, DK(26), RGB(16, 62, 124), false, DT_RIGHT);
    }

    /* 底部状态栏文字 */
    {
        std::wstring st;
        std::wstring prot;
        if (g_scan.running && g_scan.mode != 5) prot = LS(L"正在扫描", L"Scanning");
        /* 8.2.0：收尾那几秒单独给一句，别继续显示"安全" */
        else if (g_cfg.rtEnabled && RtStopping()) prot = LS(L"实时防护正在停止", L"RT stopping");
        else if (g_cfg.rtEnabled && RtIsActive()) prot = LS(L"安全", L"Safe");
        else if (g_cfg.rtEnabled) prot = LS(L"实时防护启动中", L"RT starting");
        else prot = LS(L"正常", L"Normal");

        if (g_lang == LANG_EN)
        {
            st = L"Protection: " + prot;
            st += L"    ·    Database ";
            st += g_scan.sigs.empty() ? std::wstring(L"not found") : g_scan.sigs;
            st += L"    ·    ClamAV ";
            st += g_scan.engine.empty() ? std::wstring(L"not found") : (g_scan.engine + L" ready");
        }
        else
        {
            st = L"防护状态：" + prot;
            st += L"    ·    病毒库 ";
            st += g_scan.sigs.empty() ? std::wstring(L"未检测到") : g_scan.sigs;
            st += L"    ·    ClamAV ";
            st += g_scan.engine.empty() ? std::wstring(L"未检测到") : (g_scan.engine + L" 就绪");
        }
        /* 8.0：扫描详情窗口收进后台时，状态栏给出"点插画叫回来"的提示。
           注意这里才是真正露在界面上的那一行（底图模式不显示状态栏控件）。 */
        if (g_scan.running && g_scan.mode != 5 && !g_scanWinShown && ScanWinIsOpen())
        {
            if (g_lang == LANG_EN) st += L"    ·    click the illustration for scan details";
            else st += L"    ·    点右下插画查看扫描详情";
        }
        UITextPx(hdc, st, DK(150), DKY(1126), W - DK(150), DKY(1222),
                 DK(26), RGB(44, 92, 148), false, DT_LEFT);
    }

    /* 右下角插画上的徽章：开机自动启动开关 */
    DrawAutoBadge(hdc);
}

/* 启动预热：在窗口还没显示的时候，先把"父窗底图"画进内存双缓冲，再复制一份首帧快照。
   底图缩放、字体度量、文字排版这些一次性开销都发生在用户看不见的时候，
   首帧 WM_PAINT 因此只是一次 1:1 BitBlt。
   7.6.6：快照里不含子控件（隐藏态画不出来，见下方说明），子控件改在 DWM 遮蔽下
   由 PaintFirstFrameNow 真画一遍，两者合起来才是"整帧画完再出现"。 */

static void PrewarmUI(HWND h)
{
    RECT rc;
    GetClientRect(h, &rc);
    int W = rc.right - rc.left, H = rc.bottom - rc.top;
    if (W <= 0 || H <= 0) return;
    if (!g_uiBmp) return;

    EnsureCache(W, H);
    if (!g_cacheDC) return;

    PaintBitmapUI(g_cacheDC, W, H);

    if (g_preDC) DestroyMemoryDC(&g_preDC, &g_preBmp);

    HDC sdc = GetDC(NULL);
    HDC dc = CreateCompatibleDC(sdc);
    HBITMAP bmp = CreateCompatibleBitmap(sdc, W, H);
    ReleaseDC(NULL, sdc);
    if (!dc || !bmp)
    {
        if (dc) DeleteDC(dc);
        if (bmp) DeleteObject(bmp);
        return;
    }
    SelectObject(dc, bmp);
    BitBlt(dc, 0, 0, W, H, g_cacheDC, 0, 0, SRCCOPY);

    /* 7.6.6：这里原先还想用 SendMessage(WM_PRINT, PRF_CHILDREN) 把子控件一起画进
       快照，实测无效——此刻父窗还是隐藏的，子控件 IsWindowVisible 为假，
       DefWindowProc 的 PRF_CHILDREN 一趟就跳过了，快照里只有底图。
       快照从此只负责"父窗底图"这一件事；子控件改由 PaintFirstFrameNow 在
       DWM 遮蔽状态下真画一遍（见 ShowMainWindow）。 */

    g_preDC = dc;
    g_preBmp = bmp;
    g_preW = W;
    g_preH = H;

    MarkFirstFrame();
}

/* 主窗圆角区域：底图四角是白的，裁掉才不露白三角。尺寸没变就不重建。
   单独抽出来是为了能在窗口显示之前先设好，避免第一帧还是矩形+白角。 */
static void ApplyMainRoundRgn(HWND h)
{
    RECT rc;
    GetClientRect(h, &rc);
    int W = rc.right - rc.left, H = rc.bottom - rc.top;
    if (W <= 60 || H <= 60) return;

    static int s_rgnW = -1, s_rgnH = -1;
    if (W == s_rgnW && H == s_rgnH) return;
    s_rgnW = W;
    s_rgnH = H;
    /* 底图四角的白底已在生成阶段换成蓝色（fill_corners5.ps1），裁切线整条落在
       蓝色区域内，所以半径取 12px 左右就够，不会留白边也不会切到内容。 */
    int dia = DK(36);
    if (dia < 10) dia = 10;
    HRGN rgn = CreateRoundRectRgn(0, 0, W + 1, H + 1, dia, dia);
    /* 7.6.2：bRedraw 传 FALSE。原来传 TRUE，窗口还在隐藏态就触发一次重绘，
       画的是"上一份内容/空底"，等真正显示时就会闪一下。 */
    if (rgn && !SetWindowRgn(h, rgn, FALSE)) DeleteObject(rgn);
}

/* 底图模式下的控件布局 */
static void LayoutBitmap(HWND h, int W, int H)
{
    g_k  = (double)W / (double)UI_BASE_W;
    g_ky = (double)H / (double)UI_BASE_H;

    /* 布局期间关重绘：几十个控件逐个挪动，中间态没必要一帧帧画出来，
       等全部就位后一次性重绘，启动和切页都更快、也不会闪 */
    SendMessageW(h, WM_SETREDRAW, FALSE, 0);

    ApplyMainRoundRgn(h);

    /* 隐藏不参与底图模式的控件 */
    if (g_hStatus) ShowWindow(g_hStatus, SW_HIDE);
    if (g_hLblState) ShowWindow(g_hLblState, SW_HIDE);
    if (g_hLblDb) ShowWindow(g_hLblDb, SW_HIDE);
    if (g_hLblEng) ShowWindow(g_hLblEng, SW_HIDE);
    if (g_hLblSig) ShowWindow(g_hLblSig, SW_HIDE);
    if (g_hLblAction) ShowWindow(g_hLblAction, SW_HIDE);
    if (g_hLblPath) ShowWindow(g_hLblPath, SW_HIDE);

    /* 顶部标签热区：7.5.2 只剩第一个（安全中心） */
    {
        const int tx[3] = { 76, 347, 645 };
        const int tw[3] = { 271, 284, 284 };
        int i;
        for (i = 0; i < 3; i++)
        {
            if (!g_hTab[i]) continue;
            MoveWindow(g_hTab[i], DK(tx[i]), DKY(334), DK(tw[i]), DKY(90), TRUE);
        }
    }

    /* 四个扫描目标：两行两列，与底图左列四个图标对齐。
       7.5.3：页签取消后卡片顶边上提、入口面板整体上移 63（底图同步重画），
       所以下列坐标比 7.5.2 统一减 63；入口面板与卡片的相对关系保持不变。
       热区比底图行大一圈：悬停时图标放大 1.1 倍需要这点余量，
       否则放大后的图标会被控件自身裁出平边。
       文字位置由 DrawRowButton 内的 ROW_TEXT_DY / ROW_TEXT_DX 补回，与底图行完全对齐。 */
    MoveWindow(g_hBtn[1], DK(124), DKY(410), DK(376), DKY(127), TRUE);  /* 我的电脑 */
    MoveWindow(g_hBtn[0], DK(124), DKY(516), DK(376), DKY(133), TRUE);  /* 我的文档 */
    MoveWindow(g_hBtn[3], DK(505), DKY(410), DK(360), DKY(127), TRUE);  /* 我的内存 */
    MoveWindow(g_hBtn[2], DK(505), DKY(516), DK(360), DKY(133), TRUE);  /* 自定义扫描 */

    /* 大按钮：文字贴在底图玻璃按钮上 */
    MoveWindow(g_hBig, DK(1248), DKY(465), DK(548), DKY(166), TRUE);

    /* 白面板下部：子页签 + 复选框 + 列表 + 底部功能按钮
       7.5.3：整行上移 63（637 起），列表顶也上移 63，高度同步增加 63，
       底部与进度条（1092）保持不动——省下来的行高全部给了查杀结果表。 */
    {
        MoveWindow(g_hSubTab[0], DK(62), DKY(675), DK(160), DKY(44), TRUE);

        /* 7.5：子页签这一行右端放「汇总 + 筛选 + 一键隔离待处理」（与列表右边缘对齐） */
        MoveWindow(g_hSumInfo,  DK(398), DKY(675), DK(346), DKY(44), TRUE);
        MoveWindow(g_hFltBtn,   DK(756), DKY(675), DK(196), DKY(44), TRUE);
        MoveWindow(g_hTreatBtn, DK(968), DKY(675), DK(274), DKY(44), TRUE);

        int cx = DK(62);
        int cy = DKY(727);
        int cw = DK(1180);
        int ch = DKY(361);
        if (ch < DK(80)) ch = DK(80);
        MoveWindow(g_hList, cx, cy, cw, ch, TRUE);
        MoveWindow(g_hLog, cx, cy, cw, ch, TRUE);
        ShowWindow(g_hList, SW_SHOW);
        ShowWindow(g_hLog, SW_HIDE);
        /* 7.5 空态提示：贴在列表上部三分之一处 */
        if (g_hEmpty)
        {
            MoveWindow(g_hEmpty, cx + DK(2), cy + ch / 3, cw - DK(4), DK(44), TRUE);
            /* 列表是自绘控件，会把重叠的兄弟窗口盖掉：每次布局都把提示重新顶到最上层 */
            SetWindowPos(g_hEmpty, HWND_TOP, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            ShowWindow(g_hEmpty, (GetThreatRowCount() == 0 && g_subSel == 0 && !g_scan.running)
                                 ? SW_SHOW : SW_HIDE);
            InvalidateRect(g_hEmpty, NULL, TRUE);
        }
        /* 刚显示出来的控件必须自己重画一遍，否则那块会一直留着底图像素 */
        {
            HWND shown = (g_subSel == 0) ? g_hList : g_hLog;
            InvalidateRect(shown, NULL, TRUE);
            UpdateWindow(shown);
        }

        MoveWindow(g_hBtn[4], DK(852), DKY(410), DK(378), DKY(127), TRUE);  /* 在线升级 */
        MoveWindow(g_hBtn[5], DK(852), DKY(516), DK(378), DKY(133), TRUE);  /* 停止 */

        MoveWindow(g_hProgress, cx, DKY(1092), cw, DKY(8), TRUE);   /* 与查杀结果列表等宽 */
        if (g_hProgressPct) MoveWindow(g_hProgressPct, cx, DKY(1092), cw, DKY(8), TRUE);
    }

    g_cardRect = g_p1 = g_p2 = g_p3;
    g_p1.left = DK(44); g_p1.right = W - DK(44);
    g_p1.top = DKY(331); g_p1.bottom = DKY(1105);
    g_p2 = g_p3 = g_p1;
    SetColumnWidths();
    SendMessageW(h, WM_SETREDRAW, TRUE, 0);
    /* 先父后子一次画完：父窗口更新离屏缓存，owner-draw 子控件再从这里取背景 */
    RedrawWindow(h, NULL, NULL,
                 RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW | RDW_NOERASE);
}

/* ==================================================================
   布局
   ================================================================== */
static void Layout(HWND h)
{
    RECT rcClient;
    GetClientRect(h, &rcClient);
    if (g_uiBmp)
    {
        LayoutBitmap(h, rcClient.right, rcClient.bottom);
        return;
    }
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);

    RECT rcStat;
    GetWindowRect(g_hStatus, &rcStat);
    int statH = rcStat.bottom - rcStat.top;

    int W = rcClient.right;
    int H = rcClient.bottom - statH;

    int m = S(12);
    int hdrH = S(g_hdrH);
    int tabH = S(34);
    int contentTop = hdrH + tabH;

    /* ---- 标签条：7.5.2 起只有一个「安全中心」标签 ---- */
    int tabW = S(112);
    int tabY = hdrH + S(2);
    int ti;
    for (ti = 0; ti < 3; ti++)
    {
        if (!g_hTab[ti]) continue;
        MoveWindow(g_hTab[ti], m + S(6) + ti * (tabW + S(2)), tabY, tabW, tabH - S(2), TRUE);
    }

    /* ---- 三块面板 ---- */
    int pad = S(14);
    int p1H = S(348);
    int rowH = S(42);
    int rowGap = S(9);
    int bigW = S(238);

    g_p1.left = m;
    g_p1.right = W - m;
    g_p1.top = contentTop + S(10);
    g_p1.bottom = g_p1.top + p1H;

    /* 面板二/三合并成一块：上半部两个子页签，下面同一区域切换显示列表或日志 */
    g_p2.left = m;
    g_p2.right = W - m;
    g_p2.top = g_p1.bottom + S(8);
    g_p2.bottom = H - S(8);
    if (g_p2.bottom - g_p2.top < S(120)) g_p2.bottom = g_p2.top + S(120);

    g_p3 = g_p2;   /* 旧代码仍引用 g_p3，这里让它指向同一块区域 */

    /* ---- 面板一内容：左侧扫描目标行 + 右侧大按钮 ---- */
    int rowX = g_p1.left + S(20);
    int rowW = (g_p1.right - pad - bigW - S(24)) - rowX;
    if (rowW < S(280)) rowW = S(280);
    int rowY = g_p1.top + S(24);

    MoveWindow(g_hBtn[1], rowX, rowY, rowW, rowH, TRUE);              /* 我的电脑（全盘） */
    MoveWindow(g_hBtn[0], rowX, rowY + (rowH + rowGap), rowW, rowH, TRUE);   /* 我的文档（快速） */
    MoveWindow(g_hBtn[3], rowX, rowY + (rowH + rowGap) * 2, rowW, rowH, TRUE); /* 我的内存 */
    MoveWindow(g_hBtn[2], rowX, rowY + (rowH + rowGap) * 3, rowW, rowH, TRUE); /* 自定义扫描 */

    int progY = g_p1.bottom - S(16);
    MoveWindow(g_hProgress, rowX, progY, rowW, S(10), TRUE);
    if (g_hProgressPct) MoveWindow(g_hProgressPct, rowX, progY, rowW, S(10), TRUE);

    int bigX = g_p1.right - pad - bigW;
    MoveWindow(g_hBig, bigX, rowY, bigW, S(96), TRUE);
    /* 在线升级 / 停止：等宽两列，合计宽度与大按钮一致 */
    int smallW = (bigW - S(8)) / 2;
    MoveWindow(g_hBtn[4], bigX, rowY + S(104), smallW, S(30), TRUE);               /* 在线升级 */
    MoveWindow(g_hBtn[5], bigX + smallW + S(8), rowY + S(104), smallW, S(30), TRUE); /* 停止 */

    /* 开机自动启动选项（大按钮下方） */
    if (g_hAutoStart)
        MoveWindow(g_hAutoStart, bigX, rowY + S(142), bigW, S(24), TRUE);

    /* 状态文字：页签右侧 */
    if (g_hLblState)
        MoveWindow(g_hLblState, g_p2.left + S(10) + S(104) * 2 + S(24),
                   g_p2.top + S(9), S(240), S(22), TRUE);

    /* ---- 子页签：查杀结果 / 运行日志 ---- */
    {
        int stW = S(104), stH = S(28);
        int stY = g_p2.top + S(6);
        int stX = g_p2.left + S(10);
        MoveWindow(g_hSubTab[0], stX, stY, stW, stH, TRUE);

        /* 7.5：这一行右侧放「汇总 + 筛选 + 一键隔离待处理」，汇总文字在状态栏 */
        int right = g_p2.right - S(10);
        int bw2 = S(150), bw1 = S(112), bgap = S(8);
        if (g_hTreatBtn) MoveWindow(g_hTreatBtn, right - bw2, stY, bw2, stH, TRUE);
        if (g_hFltBtn)   MoveWindow(g_hFltBtn, right - bw2 - bgap - bw1, stY, bw1, stH, TRUE);
        if (g_hSumInfo)  MoveWindow(g_hSumInfo,
                                    stX + stW * 2 + S(16), stY,
                                    right - bw2 - bgap - bw1 - S(10) - (stX + stW * 2 + S(16)), stH, TRUE);
    }

    /* ---- 共用一个内容区：列表 / 日志按当前页签显示 ---- */
    {
        int cx = g_p2.left + S(10);
        int cy = g_p2.top + S(40);
        int cw = g_p2.right - g_p2.left - S(20);
        int ch = g_p2.bottom - g_p2.top - S(48);
        if (ch < S(60)) ch = S(60);
        MoveWindow(g_hList, cx, cy, cw, ch, TRUE);
        MoveWindow(g_hLog, cx, cy, cw, ch, TRUE);
        ShowWindow(g_hList, SW_SHOW);
        ShowWindow(g_hLog, SW_HIDE);
        /* 7.5 空态提示：盖在列表上，只在"没有可显示项"时露出来 */
        if (g_hEmpty)
        {
            MoveWindow(g_hEmpty, cx + S(1), cy + ch / 3, cw - S(2), S(64), TRUE);
            ShowWindow(g_hEmpty, (GetThreatRowCount() == 0 && g_subSel == 0 && !g_scan.running)
                                 ? SW_SHOW : SW_HIDE);
        }
        /* 刚显示出来的控件必须自己重画一遍，否则那块会一直留着底图像素 */
        {
            HWND shown = (g_subSel == 0) ? g_hList : g_hLog;
            InvalidateRect(shown, NULL, TRUE);
            UpdateWindow(shown);
        }
    }

    g_cardRect = g_p1;
    SetColumnWidths();
    /* 7.5.2：回退模式的状态栏是三段拼出来的，布局完成后补一次，避免首帧第 0/2 段空着 */
    if (!g_uiBmp && g_hStatus) RefreshInfoPanel();
    InvalidateRect(h, NULL, TRUE);
}

/* ==================================================================
   控件创建
   ================================================================== */
static HWND MkStatic(HWND parent, const wchar_t* text, int id, HFONT font, DWORD style)
{
    HWND h = CreateWindowExW(0, L"STATIC", text,
        WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, g_hInst, NULL);
    if (font) SendMessageW(h, WM_SETFONT, (WPARAM)font, TRUE);
    return h;
}

static HWND MkButton(HWND parent, const wchar_t* text, int id)
{
    HWND h = CreateWindowExW(0, L"BUTTON", text,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | BS_OWNERDRAW,
        0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, g_hInst, NULL);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_fUI, TRUE);
    return h;
}

static void CreateControls(HWND h)
{
    /* 扫描目标行（带图标的目标列表） */
    const wchar_t* btnText[6] = {
        LS(L"我的文档（快速扫描）",        L"My Documents (Quick scan)"),
        LS(L"我的电脑（全盘扫描）",        L"This PC (Full scan)"),
        LS(L"自定义扫描",                  L"Custom Scan"),
        LS(L"我的内存（内存查杀）",        L"My Memory (Memory scan)"),
        LS(L"在线升级（更新病毒库）",      L"Online Update (Update database)"),
        LS(L"停止（中止扫描）",            L"Stop (Abort scan)")
    };
    const int btnId[6] = { IDC_BTN_QUICK, IDC_BTN_FULL, IDC_BTN_CUSTOM,
                           IDC_BTN_MEM, IDC_BTN_UPDATE, IDC_BTN_STOP };
    int i;
    for (i = 0; i < 6; i++)
    {
        g_hBtn[i] = MkButton(h, btnText[i], btnId[i]);
        HookRowHover(g_hBtn[i]);   /* 悬停下划线跟踪 */
    }

    /* 上下两行的热区有重叠（悬停放大要余量），重叠带里"后创建的在上面"会
       把另一行浮起的图标下半截盖掉（停止→在线升级时最明显）。这里显式排
       z 序：每列上行压在下列之上，配合 WS_CLIPSIBLINGS，下行重绘不会侵入
       上行的浮起区域。 */
    {
        int zorder[6] = { 0, 2, 5, 1, 3, 4 };   /* 从最低到最高：下排三列，再上排三列 */
        for (i = 0; i < 6; i++)
            SetWindowPos(g_hBtn[zorder[i]], HWND_TOP, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    /* 主查杀大按钮 */
    g_hBig = MkButton(h, LS(L"查杀病毒木马", L"Scan Now"), IDC_BTN_BIG);

    /* 开机自动启动：右下角徽章只显示状态，开关在「设置 → 自动化」（见 DrawAutoBadge） */

    /* 顶部标签页：7.5.3 起彻底取消。单页界面没有"还有别的页"的暗示，
   卡片内的一行标题「安全中心」承担当前页标识（见 PaintBitmapUI），
   升级配置 / 隔离区 由「工具」菜单进入。g_hTab 全部留空。 */
    g_hTab[0] = NULL;
    g_hTab[1] = NULL;
    g_hTab[2] = NULL;

    /* 面板内的子页签：7.5.2 起只剩「查杀结果」一个标题，运行日志挪到「工具 → 查看今日日志」 */
    g_hSubTab[0] = MkButton(h, LS(L"查杀结果", L"Results"), IDC_SUBTAB_LIST);
    g_hSubTab[1] = NULL;

    /* 7.5：结果区右侧的「筛选」与「一键隔离待处理」，自绘扁平按钮 */
    g_hFltBtn   = MkButton(h, LS(L"筛选：全部", L"Filter: All"), IDC_FLT_BTN);
    g_hTreatBtn = MkButton(h, LS(L"一键隔离待处理", L"Quarantine pending"), IDC_TREAT_BTN);
    /* 汇总标签：底图模式没有状态栏，项数/待处理数放这里 */
    g_hSumInfo  = MkStatic(h, L"", IDC_SUM_INFO, g_fUI, SS_RIGHT | SS_NOPREFIX | SS_CENTERIMAGE);

    /* 面板二、三的标题由自绘完成（不建静态控件） */

    /* 7.6.8：两条进度条叠在同一位置，按状态互斥显示——
       g_hProgress 带 PBS_MARQUEE，只做"长时间无输出"的流动条；
       g_hProgressPct 不带该样式（带了这个样式 PBM_SETPOS 不生效），做百分比进度条。 */
    g_hProgress = CreateWindowExW(0, PROGRESS_CLASSW, NULL,
        WS_CHILD | PBS_MARQUEE, 0, 0, 10, 10, h,
        (HMENU)(INT_PTR)IDC_PROGRESS, g_hInst, NULL);
    g_hProgressPct = CreateWindowExW(0, PROGRESS_CLASSW, NULL,
        WS_CHILD, 0, 0, 10, 10, h,
        (HMENU)(INT_PTR)(IDC_PROGRESS + 100), g_hInst, NULL);

    /* 7.5：去掉 LVS_SINGLESEL，改多选，支持批量处置。
       WS_CLIPSIBLINGS 是为了让空态提示（兄弟窗口）盖在列表上时不被列表重绘糊掉。 */
    g_hList = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | LVS_REPORT | LVS_SHOWSELALWAYS,
        0, 0, 10, 10, h, (HMENU)(INT_PTR)IDC_LIST, g_hInst, NULL);
    SendMessageW(g_hList, WM_SETFONT, (WPARAM)g_fUI, TRUE);
    SendMessageW(g_hList, LVM_SETEXTENDEDLISTVIEWSTYLE,
                 LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES,
                 LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);

    LVCOLUMNW col;
    /* 5 列：文件 / 威胁名称 / 来源 / 发现时间 / 处理（7.5 新增"发现时间"） */
    const wchar_t* heads[5] = {
        LS(L"文件", L"File"),
        LS(L"威胁名称", L"Threat name"),
        LS(L"来源", L"Source"),
        LS(L"发现时间", L"Found"),
        LS(L"处理", L"Action")
    };
    int widths[5] = { 340, 210, 100, 130, 120 };
    for (i = 0; i < 5; i++)
    {
        ZeroMemory(&col, sizeof(col));
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        col.pszText = (LPWSTR)heads[i];
        col.cx = widths[i];
        col.iSubItem = i;
        SendMessageW(g_hList, LVM_INSERTCOLUMNW, (WPARAM)i, (LPARAM)&col);
    }

    g_hLog = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
        0, 0, 10, 10, h, (HMENU)(INT_PTR)IDC_LOG, g_hInst, NULL);
    SendMessageW(g_hLog, WM_SETFONT, (WPARAM)g_fMono, TRUE);
    SendMessageW(g_hLog, EM_SETLIMITTEXT, (WPARAM)0x7FFFFFE0, 0);

    /* 7.5 空态引导：盖在列表上的一行提示，列表有内容就藏起来 */
    g_hEmpty = MkStatic(h,
        LS(L"还没有查杀结果 · 点上方「我的电脑」开始全盘扫描",
           L"No results yet - click \"My Computer\" to start a full scan"),
        IDC_EMPTY_HINT, g_fUI, SS_CENTER | SS_NOPREFIX | SS_CENTERIMAGE | WS_CLIPSIBLINGS);
    ShowWindow(g_hEmpty, SW_HIDE);

    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"",
        WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, h,
        (HMENU)(INT_PTR)IDC_STATUS, g_hInst, NULL);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_fUI, TRUE);
    /* 7.5.2：状态栏收敛成 3 段 —— 状态+进度 / 查杀结果汇总 / 路径。
       4 段时"进度"和"已完成/已导出"这类一闪而过的消息各占一段，读起来更碎；
       合到第 0 段后，一条状态线就能从头读到尾。 */
    int parts[3];
    parts[0] = S(360);
    parts[1] = S(700);
    parts[2] = -1;
    SendMessageW(g_hStatus, SB_SETPARTS, 3, (LPARAM)parts);
}

/* ==================================================================
   任务调度 / 定时
   ================================================================== */
static void CheckScheduled()
{
    if (!g_cfg.schedEnabled) return;
    if (JobRunning()) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    int today = st.wYear * 10000 + st.wMonth * 100 + st.wDay;
    if (g_lastSchedDate == today) return;

    int nowMin  = st.wHour * 60 + st.wMinute;
    int wantMin = g_cfg.schedHour * 60 + g_cfg.schedMin;
    /* 7.6.7：以前只认"当前这一分钟"，机器在 03:00 处于睡眠/待机就直接整天不扫，
       用户看到的只是"计划任务没生效"。现在错过也会补跑：到点即扫，
       或者在 3 小时窗口内补一次（再久就不补了，免得半夜没扫、白天突然全盘扫）。 */
    bool onTime = (nowMin == wantMin);
    bool catchUp = (nowMin > wantMin) && (nowMin - wantMin <= 180);
    if (!onTime && !catchUp) return;
    g_lastSchedDate = today;
    if (g_cfg.schedMode == 1) ScanFull();
    else ScanQuick();
}

/* 7.8.2：实时防护看门狗。
   以前 clamd 挂掉（崩了/被杀/端口被占）只在结果列表和气泡里报一次，监视线程
   和扫描线程都还活着 → RtIsActive() 恒真 → 之后每个文件都被"引擎不可用"跳过，
   托盘却一直绿着。用户以为在防护，实际整段会话一个文件都没扫。
   现在每秒检查一次：引擎连续 60 秒不可用就自动重连，最多 3 次，之后明确提示。 */
static void RtEngineWatchdog()
{
    static DWORD s_downSince = 0;
    static int   s_retry = 0;
    static bool  s_gaveUp = false;

    if (!g_cfg.rtEnabled || g_exiting || !RtIsActive() || RtEngineReady() || RtStarting())
    {
        s_downSince = 0;
        s_retry = 0;
        s_gaveUp = false;
        return;
    }
    DWORD now = GetTickCount();
    if (!s_downSince) { s_downSince = now; return; }
    if ((DWORD)(now - s_downSince) < 60000) return;
    s_downSince = now;

    if (s_gaveUp) return;
    if (s_retry >= 3)
    {
        s_gaveUp = true;
        LogLine(LS(L"[实时][错误] 防护引擎连续 3 次重连失败，实时防护已暂停。"
                   L"请检查病毒库目录与 3310 端口，或手动关闭再打开实时防护。",
                   L"[RT][Error] Engine reconnect failed 3 times; real-time protection is paused. "
                   L"Check the database folder / port 3310, or toggle real-time protection."));
        TrayBalloon(LS(L"实时防护已暂停", L"Real-time protection paused"),
                    LS(L"防护引擎多次重连失败，请手动关闭再打开实时防护", L"Engine reconnect failed, please toggle real-time protection"),
                    NIIF_ERROR, -1);
        TrayApplyState(false);
        return;
    }
    s_retry++;
    LogLine(LSW(L"[实时] 检测到防护引擎不可用，自动重连（第 ", L"[RT] engine unavailable, reconnecting (")
            + WInt(s_retry) + LSW(L"/3 次）", L"/3)"));
    RtRestartAsync();
}

/* ==================================================================
   命令处理
   ================================================================== */
static void BrowseFilesAndScan(HWND h)
{
    std::vector<wchar_t> buf(64 * 1024);
    buf[0] = 0;
    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = h;
    ofn.lpstrFilter = LS(L"所有文件\0*.*\0可执行文件\0*.exe;*.dll\0", L"All files\0*.*\0Executables\0*.exe;*.dll\0");
    ofn.lpstrFile = &buf[0];
    ofn.nMaxFile = (DWORD)buf.size();
    ofn.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle = LS(L"选择要扫描的文件（可多选）", L"Select files to scan (multiple allowed)");
    if (!GetOpenFileNameW(&ofn)) return;

    std::vector<std::wstring> files;
    wchar_t* p = &buf[0];
    std::wstring dir = p;
    p += wcslen(p) + 1;
    if (*p == 0)
    {
        files.push_back(dir);
    }
    else
    {
        while (*p)
        {
            std::wstring name = p;
            files.push_back(JoinPath(dir, name));
            p += wcslen(p) + 1;
        }
    }
    ScanFiles(files);
}

static void BrowseFolderAndScan(HWND h)
{
    BROWSEINFOW bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.hwndOwner = h;
    bi.lpszTitle = LS(L"选择要扫描的文件夹", L"Select a folder to scan");
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return;
    wchar_t path[MAX_PATH * 2];
    path[0] = 0;
    if (SHGetPathFromIDListW(pidl, path)) ScanFolder(path);
    CoTaskMemFree(pidl);
}

static void OpenInExplorer(const std::wstring& path)
{
    if (path.empty()) return;
    ShellExecuteW(g_hUi, L"open", path.c_str(), NULL, NULL, SW_SHOWNORMAL);
}

/* 7.5.2：主界面不再嵌日志窗口，改由菜单直接打开当日日志文件 */
static void OpenTodayLog(HWND h)
{
    if (g_cfg.logDir.empty())
    {
        MessageBoxW(h, LS(L"还没有设置日志目录。", L"Log folder is not set."), APP_NAME, MB_ICONINFORMATION);
        return;
    }
    /* 8.2.0：不再直接调 LogRotateByDay / 读 g_logFile（那是写线程的私有状态），
       按"当天日志"规则自己算路径即可？—— 路径规则就是 logDir\<日期>.log。 */
    std::wstring f = JoinPath(g_cfg.logDir, NowString(L"%Y-%m-%d") + L".log");
    if (!FileExistsW(f))
    {
        MessageBoxW(h, (LS(L"今天的日志还没有内容。\n", L"No log content for today yet.\n") + f).c_str(),
                    APP_NAME, MB_ICONINFORMATION);
        return;
    }
    HINSTANCE r = ShellExecuteW(h, L"open", f.c_str(), NULL, NULL, SW_SHOWNORMAL);
    if ((INT_PTR)r <= 32)
        ShellExecuteW(h, L"open", L"notepad.exe", f.c_str(), NULL, SW_SHOWNORMAL);
}

static void ClearQuarantineWithConfirm(HWND h)
{
    std::vector<QuarEntry> v = LoadQuarantine();
    if (v.empty())
    {
        MessageBoxW(h, LS(L"隔离区已经是空的。", L"The quarantine is already empty."), APP_NAME, MB_ICONINFORMATION);
        return;
    }
    std::wstring msg = LS(L"确定要清空隔离区吗？\n共 ", L"Clear the quarantine?\n") + WInt((int)v.size()) + LS(L" 个文件将被永久删除，无法恢复。", L" file(s) will be permanently deleted.");
    if (MessageBoxW(h, msg.c_str(), APP_NAME, MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES) return;
    ClearQuarantine();
    MessageBoxW(h, LS(L"隔离区已清空。", L"The quarantine has been cleared."), APP_NAME, MB_ICONINFORMATION);
}

/* “自定义扫描”按钮：下拉选择扫描文件夹 / 扫描文件 */
static void ShowCustomScanMenu(HWND h)
{
    RECT r;
    GetWindowRect(g_hBtn[2], &r);
    HMENU pm = CreatePopupMenu();
    AppendMenuW(pm, MF_STRING, IDM_SCAN_FOLDER, LS(L"扫描文件夹(&D)…", L"Scan a f&older..."));
    AppendMenuW(pm, MF_STRING, IDM_SCAN_FILE, LS(L"扫描指定文件(&F)…", L"Scan f&iles..."));
    SetForegroundWindow(h);
    int cmd = (int)TrackPopupMenu(pm, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                                  r.left, r.bottom + S(2), 0, h, NULL);
    DestroyMenu(pm);
    if (cmd == IDM_SCAN_FOLDER) BrowseFolderAndScan(h);
    else if (cmd == IDM_SCAN_FILE) BrowseFilesAndScan(h);
}

static void OnCommand(HWND h, int id, int code)
{
    /* 刚弹出窗口的 0.6 秒内，忽略“会开新窗口”的命令：
       双击快捷方式启动时，第二下鼠标往往正好落在新窗口上（点穿） */
    if (g_shownTick && GetTickCount() - g_shownTick < 600 &&
        (id == IDC_TAB_DB || id == IDC_TAB_QUAR ||
         id == IDM_TOOL_SETTINGS || id == IDM_UPD_CONF || id == IDM_QUAR_OPEN || id == IDM_ENGINE_MGR))
        return;

    /* 面板内只剩「查杀结果」一个标题，点它没有任何页可切 */
    if (id == IDC_SUBTAB_LIST || id == IDC_SUBTAB_LOG) return;

    /* 顶部标签页：7.5.2 起只有一个「安全中心」，点它不再切页 */
    if (id >= IDC_TAB_MAIN && id <= IDC_TAB_QUAR)
    {
        g_tabSel = 0;
        if (g_hTab[0]) InvalidateRect(g_hTab[0], NULL, FALSE);
        return;
    }

    /* 左侧导航（1.x/2.x 保留入口，2.x 的按钮已隐藏但 ID 仍可用） */
    if (id >= IDC_NAV_SCAN && id <= IDC_NAV_ABOUT)
    {
        int sel = id - IDC_NAV_SCAN;
        g_sideSel = sel;
        int i;
        for (i = 0; i < 6; i++) if (g_hSide[i]) InvalidateRect(g_hSide[i], NULL, TRUE);

        switch (sel)
        {
        case 0: break;
        case 1: UpdateDatabase(); break;
        case 2: ShowQuarantineDialog(h); break;
        case 3: OpenInExplorer(g_cfg.logDir); break;
        case 4: ShowSettingsDialog(h); break;
        case 5: ShowAboutDialog(h); break;
        }

        if (sel != 0)
        {
            g_sideSel = 0;
            for (i = 0; i < 6; i++) if (g_hSide[i]) InvalidateRect(g_hSide[i], NULL, TRUE);
        }
        return;
    }

    switch (id)
    {
    case IDC_BTN_BIG:      ScanAll(); break;
    case IDC_AUTO_START:
    {
        bool on = SendMessageW(g_hAutoStart, BM_GETCHECK, 0, 0) == BST_CHECKED;
        g_cfg.autoStart = on;
        ApplyAutoStart(on);
        SaveSettings();
        LogLine(on ? LS(L"[设置] 已开启开机自动启动", L"[Settings] autostart enabled")
                   : LS(L"[设置] 已关闭开机自动启动", L"[Settings] autostart disabled"));
        break;
    }
    case IDC_BTN_QUICK:    ScanQuick(); break;
    case IDC_BTN_FULL:     ScanFull(); break;
    case IDC_BTN_CUSTOM:   ShowCustomScanMenu(h); break;
    case IDC_BTN_MEM:      ScanMemory(); break;
    case IDC_BTN_FILE:     BrowseFilesAndScan(h); break;
    case IDC_BTN_UPDATE:   UpdateDatabase(); break;
    case IDC_BTN_STOP:     StopScan(); break;

    /* 7.5：查杀结果区 —— 筛选 / 一键处置 */
    case IDC_FLT_BTN:
        g_threatFilter = (g_threatFilter + 1) % 3;
        RebuildThreatList();
        LogLine(LSW(L"[筛选] 当前视图：", L"[Filter] view: ") +
                ((g_threatFilter == 0) ? LS(L"全部结果", L"all")
                 : ((g_threatFilter == 1) ? LS(L"只看待处理", L"pending only")
                                          : LS(L"只看已处理", L"handled only"))));
        break;
    case IDC_TREAT_BTN:    TreatAllPending(h); break;
    case IDM_FLT_ALL:      g_threatFilter = 0; RebuildThreatList(); break;
    case IDM_FLT_PENDING:  g_threatFilter = 1; RebuildThreatList(); break;
    case IDM_FLT_DONE:     g_threatFilter = 2; RebuildThreatList(); break;
    case IDM_EXPORT_CSV:   ExportThreatsCsv(h); break;

    case IDM_SCAN_QUICK:   ScanQuick(); break;
    case IDM_SCAN_MEM:     ScanMemory(); break;
    case IDM_SCAN_FULL:    ScanFull(); break;
    case IDM_SCAN_FOLDER:  BrowseFolderAndScan(h); break;
    case IDM_SCAN_FILE:    BrowseFilesAndScan(h); break;
    case IDM_SCAN_STOP:    StopScan(); break;

    case IDM_UPD_NOW:      UpdateDatabase(); break;
    case IDM_UPD_CONF:     ShowFreshclamDialog(h); break;
    case IDM_UPD_OPENDB:   OpenInExplorer(g_cfg.dbDir); break;

    case IDM_QUAR_OPEN:    ShowQuarantineDialog(h); break;
    case IDM_QUAR_CLEAR:   ClearQuarantineWithConfirm(h); break;

    case IDM_ENGINE_MGR:    ShowEngineManagerDialog(h); break;
    case IDM_TOOL_SETTINGS: ShowSettingsDialog(h); break;
    case IDM_TOOL_OPENLOG:  OpenInExplorer(g_cfg.logDir); break;
    case IDM_TOOL_CLEARLOG: LogClear(); break;
    case IDM_TOOL_VIEWLOG:  OpenTodayLog(h); break;

    case IDM_HELP_ABOUT:   ShowAboutDialog(h); break;

    case IDM_TRAY_SHOW:    ShowMainWindow(); break;
    case IDM_TRAY_SCAN:    ScanQuick(); break;
    case IDM_TRAY_SCANWIN: ScanWinRestore(); break;
    case IDM_TRAY_UPDATE:  UpdateDatabase(); break;
    case IDM_TRAY_EXIT:
        ShutdownApp();
        if (g_hMain) DestroyWindow(g_hMain);
        else g_exiting = true, PostQuitMessage(0);
        break;

    case IDM_EXIT:
        SendMessageW(h, WM_CLOSE, 0, 0);
        break;
    }
    (void)code;
}

/* ==================================================================
   7.6.7：崩溃兜底
   ------------------------------------------------------------------
   以前任何一处崩掉就是"进程静默消失"：用户只看到图标没了，日志停在半截，
   事后没有任何可查的东西。这里挂一个未处理异常过滤器，崩的时候把 minidump
   和一行现场说明写进 logs\，下次启动时日志里会明确提示"上次异常退出"。
   注意：过滤器里不能用 std::wstring / LogLine —— 崩的时候堆可能已经不可信，
   所以只用固定缓冲区 + 原生 API。dbghelp 也是动态取，不影响老系统启动。
   ================================================================== */
struct CgMiniDumpExceptionInfo
{
    DWORD ThreadId;
    EXCEPTION_POINTERS* ExceptionPointers;
    BOOL ClientPointers;
};
typedef BOOL (WINAPI *PFN_MiniDumpWriteDump)(HANDLE, DWORD, HANDLE, DWORD,
                                             void*, void*, void*);

static std::wstring g_crashDir;        /* 由主线程在启动时填好（崩溃时只读） */
static HMODULE     g_dbghelp = NULL;   /* 8.2.0：启动时预加载，崩溃时不再 LoadLibrary */

/* 8.2.0：崩溃时最怕"堆已经不可信"，这时候再去 LoadLibrary（要分配内存、要读磁盘、
   可能要弹安全软件对话框）很容易失败，于是最需要 dump 的那次反而没有 dump。
   所以启动早期就把 dbghelp 加载好，崩溃处理器只做 GetProcAddress。 */
void CrashPreload()
{
    if (!g_dbghelp) g_dbghelp = LoadLibraryW(L"dbghelp.dll");
}

static LONG WINAPI CrashFilter(EXCEPTION_POINTERS* ep)
{
    DWORD code = 0;
    if (ep && ep->ExceptionRecord) code = ep->ExceptionRecord->ExceptionCode;

    wchar_t stamp[32];
    stamp[0] = 0;
    {
        SYSTEMTIME st;
        GetLocalTime(&st);
        /* 8.2.0：wsprintfW 没有长度参数，是"无界"接口。崩溃处理器里尤其不能赌，
           全部换成带尺寸的 _snwprintf，并手动补结尾 0（老 msvcrt 截断时不补）。 */
        _snwprintf(stamp, 31, L"%04d%02d%02d-%02d%02d%02d",
                   st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        stamp[31] = 0;
    }

    wchar_t dir[MAX_PATH * 2];
    dir[0] = 0;
    lstrcpynW(dir, g_crashDir.c_str(), 400);      /* 先截断，后面格式化才不会溢出 */
    if (!dir[0]) GetTempPathW(400, dir);

    wchar_t dmp[MAX_PATH * 2];
    dmp[0] = 0;
    _snwprintf(dmp, MAX_PATH * 2 - 1, L"%s\\crash-%s.dmp", dir, stamp);
    dmp[MAX_PATH * 2 - 1] = 0;

    BOOL dumped = FALSE;
    HMODULE dbg = g_dbghelp;              /* 8.2.0：已预加载；万一没加载上再兜一次 */
    if (!dbg) dbg = LoadLibraryW(L"dbghelp.dll");
    if (dbg)
    {
        PFN_MiniDumpWriteDump pfn =
            (PFN_MiniDumpWriteDump)GetProcAddress(dbg, "MiniDumpWriteDump");
        HANDLE f = CreateFileW(dmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (pfn && f != INVALID_HANDLE_VALUE)
        {
            CgMiniDumpExceptionInfo info;
            info.ThreadId = GetCurrentThreadId();
            info.ExceptionPointers = ep;
            info.ClientPointers = FALSE;
            /* 1 = MiniDumpWithDataSegs：文件小，但栈和模块表都在，足够定位 */
            dumped = pfn(GetCurrentProcess(), GetCurrentProcessId(), f, 1, &info, NULL, NULL);
        }
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    }

    /* 次启动要看的那一行现场说明 */
    {
        wchar_t txt[MAX_PATH * 2];
        _snwprintf(txt, MAX_PATH * 2 - 1, L"%s\\last-crash.txt", dir);
        txt[MAX_PATH * 2 - 1] = 0;
        HANDLE f = CreateFileW(txt, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE)
        {
            wchar_t wbuf[600];
            wbuf[0] = 0;
            _snwprintf(wbuf, 599, L"time=%s\r\nexception=0x%08X\r\ndump=%s\r\n",
                       stamp, (unsigned)code, dumped ? dmp : L"(no dump)");
            wbuf[599] = 0;
            char buf[1600];
            int n = WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, buf, sizeof(buf) - 1, NULL, NULL);
            if (n > 0)
            {
                DWORD bw = 0;
                WriteFile(f, buf, (DWORD)(n - 1), &bw, NULL);
            }
            CloseHandle(f);
        }
    }

    return EXCEPTION_EXECUTE_HANDLER;   /* 交给系统结束进程，不做"带病继续" */
}

static void InitCrashHandler()
{
    g_crashDir = g_cfg.logDir.empty() ? JoinPath(AppRootDir(), L"logs") : g_cfg.logDir;
    EnsureDirW(g_crashDir);
    CrashPreload();                     /* 8.2.0：先把 dbghelp 拉进来 */
    SetUnhandledExceptionFilter(CrashFilter);
}

/* 启动时检查"上次是不是崩过" —— 有崩溃就记一行，然后把标记改名，避免天天报 */
static void CheckLastCrash()
{
    std::wstring dir = g_cfg.logDir.empty() ? JoinPath(AppRootDir(), L"logs") : g_cfg.logDir;
    std::wstring p = JoinPath(dir, L"last-crash.txt");
    if (!FileExistsW(p)) return;
    std::wstring t = ReadTextFileW(p);
    LogLine(LS(L"[启动][注意] 上次运行异常退出，现场信息：", L"[Startup][note] last run crashed: ") + TrimW(t));
    MoveFileExW(p.c_str(), (p + L".old").c_str(), MOVEFILE_REPLACE_EXISTING);
}

/* ==================================================================
   定时内存巡检（依赖实时防护开启）
   ------------------------------------------------------------------
   自程序启动起，每 N 分钟（默认 60）做一次内存检查。检查前先采样整机
   CPU 利用率，超过阈值（默认 20%）就跳过本轮 —— 用户正在忙的时候不要
   再压一份扫描上去。采样放在后台线程里做，主界面不会被 400ms 的采样卡住。
   ================================================================== */
static LONG g_memCpuBusy = 0;   /* 1 = 已有采样线程在跑，防重入 */

/* 7.6.5：非阻塞的整机 CPU 取样 —— 取"距上次调用"这段窗口的占用率。
   第一次调用只登记基准并返回 -1（窗口太短，算出来没意义）。
   与下面 SampleCpuPercent 的分工：那个要 Sleep(400) 才出结果，只能放后台线程；
   这个只读前后两次 GetSystemTimes，零等待，可以在定时器里直接问。 */
/* 7.6.5：让其它模块能问"是不是正在退出"（g_exiting 只在 main.cpp 里） */
bool AppExiting()
{
    return g_exiting;
}

int CpuPercentWindow()
{
    static FILETIME s_i, s_k, s_u;
    static bool s_has = false;
    /* 7.6.7：这个函数既被 UI 定时器调，也被防护启动线程调，基准被两个线程
       交替改写时算出来的占用率会乱跳（"刚空闲却判成忙"），所以加一把小锁。 */
    static CRITICAL_SECTION cs;
    static bool csReady = false;
    if (!csReady)
    {
        static LONG init = 0;
        if (InterlockedCompareExchange(&init, 1, 0) == 0)
        {
            InitializeCriticalSection(&cs);
            csReady = true;
        }
        else
        {
            while (!csReady) SwitchToThread();
        }
    }

    FILETIME i, k, u;
    if (!GetSystemTimes(&i, &k, &u)) return -1;

    EnterCriticalSection(&cs);
    if (!s_has)
    {
        s_i = i; s_k = k; s_u = u; s_has = true;
        LeaveCriticalSection(&cs);
        return -1;
    }

    ULONGLONG i1 = ((ULONGLONG)s_i.dwHighDateTime << 32) | s_i.dwLowDateTime;
    ULONGLONG k1 = ((ULONGLONG)s_k.dwHighDateTime << 32) | s_k.dwLowDateTime;
    ULONGLONG u1 = ((ULONGLONG)s_u.dwHighDateTime << 32) | s_u.dwLowDateTime;
    ULONGLONG i2 = ((ULONGLONG)i.dwHighDateTime << 32) | i.dwLowDateTime;
    ULONGLONG k2 = ((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime;
    ULONGLONG u2 = ((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime;

    s_i = i; s_k = k; s_u = u;      /* 基准始终前移：每次量到的都是刚过去的那段 */
    LeaveCriticalSection(&cs);

    if (i2 <= i1 || k2 < k1 || u2 < u1) return -1;   /* 计数回绕/异常，这轮不算数 */
    ULONGLONG idle  = i2 - i1;
    ULONGLONG total = (k2 - k1) + (u2 - u1);          /* kernel 里已含 idle */
    if (total == 0) return -1;

    int busy = (int)((total - idle) * 100 / total);
    if (busy < 0) busy = 0;
    if (busy > 100) busy = 100;
    return busy;
}

/* 取两次 GetSystemTimes 的差值算整机 CPU 占用（kernel 时间含 idle，要减掉） */
static int SampleCpuPercent()
{
    FILETIME fi1, fk1, fu1, fi2, fk2, fu2;
    if (!GetSystemTimes(&fi1, &fk1, &fu1)) return -1;
    Sleep(400);
    if (!GetSystemTimes(&fi2, &fk2, &fu2)) return -1;

    ULONGLONG i1 = ((ULONGLONG)fi1.dwHighDateTime << 32) | fi1.dwLowDateTime;
    ULONGLONG k1 = ((ULONGLONG)fk1.dwHighDateTime << 32) | fk1.dwLowDateTime;
    ULONGLONG u1 = ((ULONGLONG)fu1.dwHighDateTime << 32) | fu1.dwLowDateTime;
    ULONGLONG i2 = ((ULONGLONG)fi2.dwHighDateTime << 32) | fi2.dwLowDateTime;
    ULONGLONG k2 = ((ULONGLONG)fk2.dwHighDateTime << 32) | fk2.dwLowDateTime;
    ULONGLONG u2 = ((ULONGLONG)fu2.dwHighDateTime << 32) | fu2.dwLowDateTime;

    ULONGLONG idle  = i2 - i1;
    ULONGLONG total = (k2 - k1) + (u2 - u1);   /* kernel + user，kernel 里已含 idle */
    if (total == 0) return -1;
    int busy = (int)((total - idle) * 100 / total);
    if (busy < 0) busy = 0;
    if (busy > 100) busy = 100;
    return busy;
}

static DWORD WINAPI MemChkThread(LPVOID)
{
    int cpu = SampleCpuPercent();
    if (g_hUi)
        PostMessageW(g_hUi, WM_APP_MEMCHK, (WPARAM)(cpu < 0 ? 0 : cpu),
                     (LPARAM)(cpu < 0 ? -1 : 0));
    InterlockedExchange(&g_memCpuBusy, 0);
    return 0;
}

/* 按当前配置重新布置定时器（启动、保存设置后都调一次） */
void ArmMemSchedTimer()
{
    if (!g_hHost) return;
    KillTimer(g_hHost, 12);
    if (g_cfg.memSchedEnabled && !g_exiting)
    {
        UINT ms = (UINT)g_cfg.memSchedMin * 60u * 1000u;
        /* 7.6.7：兜底钳位。SetTimer 传 0 会变成"队列一空就触发"的高频定时器，
           把 CPU 吃满；这里最小 60 秒、最长 24 小时。 */
        if (ms < 60u * 1000u) ms = 60u * 1000u;
        if (ms > 24u * 3600u * 1000u) ms = 24u * 3600u * 1000u;
        SetTimer(g_hHost, 12, ms, NULL);
    }
}

/* 到点了：先看前置条件，再起采样线程（阈值判断在主线程收到 CPU 值后做） */
static void MemSchedTick(HWND h)
{
    (void)h;
    if (!g_cfg.memSchedEnabled) { KillTimer(g_hHost, 12); return; }
    if (!g_cfg.rtEnabled)
    {
        LogLine(LS(L"[内存巡检] 实时防护未开启，本轮跳过", L"[Memory check] real-time protection is off, skipped"));
        return;
    }
    if (JobRunning())
    {
        LogLine(LS(L"[内存巡检] 已有任务在运行，本轮跳过", L"[Memory check] another task is running, skipped"));
        return;
    }
    if (InterlockedCompareExchange(&g_memCpuBusy, 1, 0) != 0) return;   /* 上一轮还在采样 */

    DWORD tid = 0;
    HANDLE th = CreateThread(NULL, 0, MemChkThread, NULL, 0, &tid);
    if (th) CloseHandle(th);
    else InterlockedExchange(&g_memCpuBusy, 0);
}

/* ==================================================================
   退出清理：幂等，主界面可能压根没建过，也可能已经销毁
   ================================================================== */
static void ShutdownApp()
{
    LogLine(LS(L"[调试] 开始退出清理", L"[Debug] shutdown starts"));
    g_exiting = true;
    KillTimer(g_hHost, 1);    KillTimer(g_hHost, 11);
    KillTimer(g_hHost, 12);
    if (g_hMain)
    {
        KillTimer(g_hMain, 1);
        KillTimer(g_hMain, 2);
        KillTimer(g_hMain, 13);
    }
    StopJob();               /* 结束在跑的 clamscan / freshclam */
    RtStop();                /* 先收实时防护，别让扫描线程在窗口销毁后还往这里发消息 */
    KillClamResidue();       /* 兜底：Job 释放到进程退出之间清掉任何残留的 clam* 子进程 */
    TrayRemove(g_hHost ? g_hHost : g_hMain);
    if (g_hAccel) { DestroyAcceleratorTable(g_hAccel); g_hAccel = NULL; }
    /* 8.2.0：弹窗的缓存位图与字体缓存都在这里收尾。
       代码顺序上 g_hMain 到这里还没销毁，但两边缓存的位图/字体都只是"进程内私有资源"，
       提前放掉不会有窗口再拿它们往屏幕上画（后续只剩 WM_DESTROY 的默认处理）。 */
    BackBufRelease(&s_uwBuf);
    BackBufRelease(&s_swBuf);
    FontCacheRelease();
    LogDrainQueue();         /* 7.6.7：把工作线程排队的日志行刷完，再关文件 */
    LogFileShutdown();       /* 8.2.0：写线程把队列写干净后自己关句柄 */
}

/* ==================================================================
   气泡点击 → 打开主界面并定位到那条查杀记录
   ------------------------------------------------------------------
   实时防护命中时托盘会弹气泡；用户点气泡就把他送到「查杀结果」里对应的那一行，
   省得自己在列表里翻。row < 0（例如"实时防护提示"这类不含威胁的气泡）只开界面。
   ================================================================== */
static void FocusThreatRow(int row)
{
    if (!EnsureMainWindow()) return;

    /* 7.5.2：面板下方固定就是查杀结果，不用再切页签 */
    g_subSel = 0;

    ShowMainWindow();            /* 建窗 + 预热首帧 + 整窗重绘（已存在则只唤出） */
    if (!g_hList) return;
    if (row < 0 || row >= (int)g_threats.size()) return;

    /* 7.5：气泡带来的是数据下标，列表可能已排序/过滤，先换算成实际列表行 */
    int lvRow = ListRowOfThreat(row);
    if (lvRow < 0)
    {
        /* 当前筛选把它挡住了：切回"全部"再找一次 */
        g_threatFilter = 0;
        RebuildThreatList();
        lvRow = ListRowOfThreat(row);
    }
    if (lvRow < 0) return;

    /* 清掉原有选中/焦点，再点中目标行并滚到可见处 */
    LVITEMW it;
    ZeroMemory(&it, sizeof(it));
    it.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
    it.state = 0;
    SendMessageW(g_hList, LVM_SETITEMSTATE, (WPARAM)(INT_PTR)-1, (LPARAM)&it);
    it.state = LVIS_SELECTED | LVIS_FOCUSED;
    SendMessageW(g_hList, LVM_SETITEMSTATE, (WPARAM)lvRow, (LPARAM)&it);
    ListView_EnsureVisible(g_hList, lvRow, FALSE);
    SetFocus(g_hList);

    LogLine(LS(L"[实时] 已从气泡跳转到查杀记录第 ", L"[RT] jumped from balloon to result row ")
            + WInt(lvRow + 1) + LS(L" 行", L""));
}

/* ==================================================================
   定时器分发（7.8.2：从 WndProc 的 case WM_TIMER 里抽出来）
   ------------------------------------------------------------------
   以前全部挤在一个 case 里、用 if (wp == N) 串联，10~17 号那几个分支的缩进
   和大括号层级跟实际语义对不上（能编译，但读起来像错的），加一个定时器很容易
   挂错分支。现在按 TMR_* 常量分派，一个分支只做一件事。
   ================================================================== */
static void OnTimerTick(HWND h, WPARAM wp)
{
    switch (wp)
    {
    case TMR_MAIN:
    {
        /* 7.3：每秒校正一次托盘图标。实时防护被停掉、威胁处理完、命中保持期满，
           都靠这里回到正确的颜色，不依赖事件是否齐全 */
        TrayApplyState(false);
        RtKickDeferred();      /* 7.4：扫描结束就补上先前被推迟的"开启实时防护" */
        /* 频繁开关时 RtRestart 内部会撞竞态（BOOT 线程还在收尾，新的开启请求被折叠），
           结果是"配置里开着、线程却没跑"。这里每 20 秒补一枪，最多补两次。
           7.4：启动线程还在跑（正在载库）时不补，扫描进行中也不补 —— 载库和扫描同时
           抢盘会把两边都拖慢，等扫描结束由 RtKickDeferred 接上 */
        if (g_cfg.rtEnabled && !RtIsActive() && !RtStarting() && !g_scan.running &&
            !g_trayRtfail && g_trayRetry < 2 &&
            g_trayWantTick && (DWORD)(GetTickCount() - g_trayWantTick) > 45000)
        {
            g_trayRetry++;
            g_trayWantTick = GetTickCount();
            LogLine(LSW(L"[托盘] 实时防护迟迟未起来，第 ", L"[Tray] RT not running, retry ") +
                    WInt(g_trayRetry) + LSW(L" 次重启", L" restart"));
            RtRestartAsync();
        }
        if (RtIsActive() || !g_cfg.rtEnabled) g_trayRetry = 0;
        if (g_trayVerifyAt && (long)(GetTickCount() - g_trayVerifyAt) >= 0)
        {
            g_trayVerifyAt = 0;
            TrayApplyState(true);          /* 状态已定，再刷一遍图标 */
        }

        /* 7.8.2：引擎挂了要自己拉回来（以前只有用户手动关开才恢复） */
        RtEngineWatchdog();

        if (g_scan.running)
        {
            if (!StatusHoldActive())
                SetStatusPart(0, RunningStatusLine());
            /* 7.8.3：升级的进度条已经从主界面搬到独立窗口，这里不再需要"流动条"兜场 */
        }
        CheckScheduled();
        return;
    }

    case TMR_HOVER:
    {
        /* 调试开关：设置环境变量 CLAMV_FORCE_BADGE_HOVER 可强制徽章进入悬停态（离屏核对用） */
        static int s_forceBadge = -1;
        if (s_forceBadge < 0)
            s_forceBadge = (GetEnvironmentVariableW(L"CLAMV_FORCE_BADGE_HOVER", NULL, 0) > 0) ? 1 : 0;
        if (s_forceBadge && !g_badgeHover)
        {
            g_badgeHover = true;
            RECT u;
            BadgeDirtyRect(&u);
            InvalidateRect(h, &u, FALSE);
        }
        /* 调试开关：CLAMV_FORCE_MENU_HOVER=0..5 强制某个菜单项进入悬停态（离屏核对用） */
        static int s_forceMenu = -2;
        if (s_forceMenu == -2)
        {
            wchar_t buf[16];
            s_forceMenu = -1;
            if (GetEnvironmentVariableW(L"CLAMV_FORCE_MENU_HOVER", buf, 16) > 0)
            {
                int idx = _wtoi(buf);
                if (idx >= 0 && idx <= 5) s_forceMenu = idx;
            }
        }
        if (s_forceMenu >= 0 && g_menuHot != s_forceMenu)
        {
            g_menuHot = s_forceMenu;
            RECT u;
            MenuDirtyRect(g_menuHot, &u);
            InvalidateRect(h, &u, FALSE);
        }
        UpdateHoverByCursor();
        return;
    }

    case TMR_ANIM:
        if (s_spinOn)
        {
            s_spinAngle += 9;
            if (s_spinAngle >= 360) s_spinAngle -= 360;
            RECT sr = SpinRect();
            InflateRect(&sr, 2, 2);
            InvalidateRect(h, &sr, FALSE);
        }
        if (s_updOn)
        {
            s_updPhase++;
            if (s_updPhase >= UPD_CYCLE) s_updPhase -= UPD_CYCLE;
            RECT ur = UpdRect();
            InflateRect(&ur, 2, 2);
            InvalidateRect(h, &ur, FALSE);
        }
        return;

    case TMR_TABHOVER:
        if (!TabHoverTick()) KillTimer(h, TMR_TABHOVER);
        return;

    case TMR_SUMFLUSH:
        if (s_sumTimer) KillTimer(h, TMR_SUMFLUSH);
        s_sumTimer = 0;
        FlushThreatSummary();
        return;

    case TMR_FIRSTSHOW:
        /* 唤出后的一次性自愈：900ms 再整窗校一次，补偿首帧快照可能的缺项 */
        KillTimer(h, TMR_FIRSTSHOW);
        /* 7.6.6：揭示前整帧已画完，这里不再整窗重绘（那会二次刷新、带来闪动）。
           只留一次诊断采样，便于核实"揭示后 900ms 内有没有东西还被补画"。 */
        DiagDump(L"900ms 检查");
        return;

    case TMR_RT_DELAY:
        /* 启动后的实时防护延时到点（10 秒）：这时界面早已就绪，再把 clamd 拉起来 */
        KillTimer(g_hHost, TMR_RT_DELAY);
        if (g_cfg.rtEnabled && !g_exiting && !RtIsActive())
        {
            LogLine(LS(L"[实时] 启动延时结束，开始拉起实时防护", L"[RT] startup delay elapsed, starting real-time protection"));
            RtRestartAsync();
        }
        return;

    case TMR_MEMSCHED:
        MemSchedTick(h);       /* 定时内存巡检到点 */
        return;

    case TMR_DBG_SETTINGS:
        /* 调试开关：CLAMV_OPEN_SETTINGS=1 启动后自动打开设置窗口（离屏核对用）
           8.2.2：CLAMV_OPEN_MGR=1 改为打开引擎管理器 */
        KillTimer(h, TMR_DBG_SETTINGS);
        if (GetEnvironmentVariableW(L"CLAMV_OPEN_MGR", NULL, 0) > 0)
        {
            SendMessageW(h, WM_COMMAND, IDM_ENGINE_MGR, 0);
            return;
        }
        SendMessageW(h, WM_COMMAND, IDM_TOOL_SETTINGS, 0);
        return;

    case TMR_DBG_THREATDLG:
        /* 调试开关：CLAMV_THREAT_DLG=1 自动弹出处置对话框；CLAMV_EXCL_TEST=1 直接做一次"排除" */
        KillTimer(h, TMR_DBG_THREATDLG);
        if (!g_threats.empty())
        {
            if (GetEnvironmentVariableW(L"CLAMV_EXCL_TEST", NULL, 0) > 0)
            {
                LogLine(L"[调试] 自动执行一次“排除此文件”（CLAMV_EXCL_TEST）");
                ApplyOneThreat(h, 0, 3);
            }
            else
            {
                LogLine(L"[调试] 自动打开威胁处置对话框（CLAMV_THREAT_DLG）");
                ShowThreatDialogForIndex(h, 0);
            }
        }
        return;

    case TMR_DBG_QUAR:
        /* 调试开关：CLAMV_OPEN_QUAR=1 启动后自动打开隔离区（离屏核对用） */
        KillTimer(h, TMR_DBG_QUAR);
        SendMessageW(h, WM_COMMAND, IDM_QUAR_OPEN, 0);
        return;

    case TMR_DBG_CONF:
        /* 调试开关：CLAMV_OPEN_CONF=1 启动后自动打开升级配置（离屏核对用） */
        KillTimer(h, TMR_DBG_CONF);
        SendMessageW(h, WM_COMMAND, IDM_UPD_CONF, 0);
        return;

    case TMR_DBG_UPD:
        /* 调试开关：CLAMV_UPD_NOW=1 启动后自动跑一次在线升级（离屏核对升级窗口用） */
        KillTimer(h, TMR_DBG_UPD);
        SendMessageW(h, WM_COMMAND, IDM_UPD_NOW, 0);
        return;

    case TMR_DBG_CSV:
        /* 调试开关：CLAMV_CSV_TEST 已指定导出路径，这里自动导一次 */
        KillTimer(h, TMR_DBG_CSV);
        LogLine(L"[调试] 自动导出查杀结果 CSV（CLAMV_CSV_TEST）");
        ExportThreatsCsv(h);
        return;

    default:
        return;
    }
}

/* ==================================================================
   窗口过程
   ================================================================== */
static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_CREATE:
    {
        BuildMenu(h);
        CreateControls(h);
        HDC hdc = GetDC(h);
        g_dpi = GetDeviceCaps(hdc, LOGPIXELSY);
        ReleaseDC(h, hdc);
        if (g_dpi < 96) g_dpi = 96;

        /* 位图皮肤：优先用 exe\skin 下的贴图，缺失则整体退回纯自绘 */
        if (!SkinReady())
            SkinInit((HINSTANCE)GetWindowLongPtrW(h, GWLP_HINSTANCE));

        /* 有整窗底图就走「整幅底图 + 文字层」模式 */
        g_uiBmp = SkinReady() && SkinHas(SKIN_FULL);
        if (g_uiBmp) SetMenu(h, NULL);

        g_bgBrush   = CreateSolidBrush(RGB(245, 246, 248));
        g_cardBrush = CreateSolidBrush(RGB(255, 255, 255));
        g_borderPen = CreatePen(PS_SOLID, 1, RGB(216, 220, 226));

        /* 托盘图标延后到窗口显示之后再挂：Shell_NotifyIcon 要等 explorer 响应，
           放在 CreateWindow 里会拖慢第一帧出现的时间。
           注意：1（主循环）、11（实时防护延时）、12（内存巡检）挂在宿主窗上，
           这里只挂纯界面的定时器，避免主界面关掉后这些轮子也停了。 */
        SetTimer(h, 2, 80, NULL);   /* 扫描目标按钮悬停检测 */
        RefreshInfoPanel();

        ACCEL acc[6];
        acc[0].fVirt = FVIRTKEY;              acc[0].key = VK_F5; acc[0].cmd = IDM_SCAN_QUICK;
        acc[1].fVirt = FVIRTKEY;              acc[1].key = VK_F6; acc[1].cmd = IDM_UPD_NOW;
        acc[2].fVirt = FVIRTKEY;              acc[2].key = VK_ESCAPE; acc[2].cmd = IDM_SCAN_STOP;
        acc[3].fVirt = FVIRTKEY | FCONTROL;   acc[3].key = 'O';   acc[3].cmd = IDM_SCAN_FILE;
        acc[4].fVirt = FVIRTKEY | FCONTROL;   acc[4].key = 'S';   acc[4].cmd = IDM_TOOL_SETTINGS;
        acc[5].fVirt = FVIRTKEY | FCONTROL;   acc[5].key = 'M';   acc[5].cmd = IDM_SCAN_MEM;
        g_hAccel = CreateAcceleratorTableW(acc, 6);
        /* 7.6.2 兜底：主界面必须是"藏着的"，等 ShowMainWindow 预热首帧后再显出来。
           建窗过程中任何一步（SetMenu、系统内部重排等）把它弄显示了，这里立刻收回去，
           保证"先画后显"这条顺序不被破坏。 */
        if (IsWindowVisible(h)) ShowWindow(h, SW_HIDE);
        return 0;
    }

    case WM_SIZE:
        Layout(h);
        HoverForceRescan();      /* 尺寸变了，悬停矩形要重算 */
        return 0;

    case WM_MOVE:
        HoverForceRescan();
        return 0;

    case WM_NCHITTEST:
    {
        if (!g_uiBmp) break;
        POINT pt;
        pt.x = (int)(short)LOWORD(lp);
        pt.y = (int)(short)HIWORD(lp);
        ScreenToClient(h, &pt);
        RECT rc;
        GetClientRect(h, &rc);
        int b = DKY(8);
        bool inL = pt.x < b, inR = pt.x >= rc.right - b;
        bool inT = pt.y < b, inB = pt.y >= rc.bottom - b;
        if (inT && inL) return HTTOPLEFT;
        if (inT && inR) return HTTOPRIGHT;
        if (inB && inL) return HTBOTTOMLEFT;
        if (inB && inR) return HTBOTTOMRIGHT;
        if (inL) return HTLEFT;
        if (inR) return HTRIGHT;
        if (inT) return HTTOP;
        if (inB) return HTBOTTOM;
        /* 右上三个窗口按钮走客户区，自己处理 */
        if (pt.y < DKY(90) && pt.x > DK(1640)) return HTCLIENT;
        if (pt.y < DKY(88)) return HTCAPTION;
        return HTCLIENT;
    }

    case WM_LBUTTONDOWN:
    {
        if (!g_uiBmp) break;
        int mx = (int)(short)LOWORD(lp);
        int my = (int)(short)HIWORD(lp);
        if (my < DKY(90))
        {
            /* 标题栏只剩两个按钮：最小化、关闭（中间的最大化已从底图擦掉，热区留空） */
            if (mx >= DK(1655) && mx <= DK(1762)) { ShowWindow(h, SW_MINIMIZE); return 0; }
            if (mx > DK(1868)) { PostMessageW(h, WM_CLOSE, 0, 0); return 0; }
            return 0;
        }
        if (my >= DKY(88) && my < DKY(146))
        {
            int i;
            for (i = 0; i < 5; i++)
                if (mx >= g_menuHitL[i] && mx <= g_menuHitR[i])
                { PopupMenuAt(h, i, mx, my); return 0; }
        }
        /* 右下角徽章：7.5.2 起只做状态指示，点击不再联动开关。
           开关统一收口到「设置 → 自动化」与托盘右键菜单，避免同一开关散落三处。 */
        if (HitBadge(mx, my)) return 0;
        /* 8.0：插画热区 —— 把收在后台的扫描窗口叫回来 */
        if (HitScanIllustration(mx, my)) { ScanWinRestore(); return 0; }
        break;
    }

    case WM_MOUSEMOVE:
    {
        if (g_uiBmp)
        {
            int mx = (int)(short)LOWORD(lp);
            int my = (int)(short)HIWORD(lp);

            /* 8.0：插画热区悬停 —— 提示气泡跟着出现/消失 */
            {
                bool hot = HitScanIllustration(mx, my);
                if (hot != g_spinHot)
                {
                    RECT r;
                    g_spinHot = hot;
                    if (ScanHotRect(&r))
                    {
                        r.top -= DK(60);
                        InvalidateRect(h, &r, FALSE);
                    }
                    if (hot)
                    {
                        TRACKMOUSEEVENT tme;
                        tme.cbSize = sizeof(tme);
                        tme.dwFlags = TME_LEAVE;
                        tme.hwndTrack = h;
                        tme.dwHoverTime = 0;
                        TrackMouseEvent(&tme);
                    }
                }
            }

            bool in = HitBadge(mx, my);
            if (in != g_badgeHover)
            {
                g_badgeHover = in;
                RECT u;
                BadgeDirtyRect(&u);
                InvalidateRect(h, &u, FALSE);
                if (in)
                {
                    TRACKMOUSEEVENT tme;
                    tme.cbSize = sizeof(tme);
                    tme.dwFlags = TME_LEAVE;
                    tme.hwndTrack = h;
                    tme.dwHoverTime = 0;
                    TrackMouseEvent(&tme);
                }
            }

            /* 菜单条悬停：命中哪一项就在该项文字下方压一层投影 */
            int mi = -1;
            {
                int i;
                if (my >= DKY(88) && my < DKY(146))
                    for (i = 0; i < 5; i++)
                        if (mx >= g_menuHitL[i] && mx <= g_menuHitR[i]) { mi = i; break; }
            }
            if (mi != g_menuHot)
            {
                int oldHot = g_menuHot;
                g_menuHot = mi;
                if (oldHot >= 0)
                {
                    RECT u;
                    MenuDirtyRect(oldHot, &u);
                    InvalidateRect(h, &u, FALSE);
                }
                if (mi >= 0)
                {
                    RECT u;
                    MenuDirtyRect(mi, &u);
                    InvalidateRect(h, &u, FALSE);
                    TRACKMOUSEEVENT tme;
                    tme.cbSize = sizeof(tme);
                    tme.dwFlags = TME_LEAVE;
                    tme.hwndTrack = h;
                    tme.dwHoverTime = 0;
                    TrackMouseEvent(&tme);
                }
            }
        }
        break;
    }

    case WM_MOUSELEAVE:
    {
        bool dirty = false;
        RECT u;
        u.left = u.top = u.right = u.bottom = 0;
        if (g_spinHot)
        {
            g_spinHot = false;
            RECT hr;
            if (ScanHotRect(&hr))
            {
                hr.top -= DK(60);
                u = hr;
                dirty = true;
            }
        }
        if (g_badgeHover)
        {
            g_badgeHover = false;
            RECT b;
            BadgeDirtyRect(&b);
            u = b;
            dirty = true;
        }
        if (g_menuHot >= 0)
        {
            RECT m;
            MenuDirtyRect(g_menuHot, &m);
            if (dirty)
            {
                RECT tmp;
                UnionRect(&tmp, &u, &m);
                u = tmp;
            }
            else
            {
                u = m;
                dirty = true;
            }
            g_menuHot = -1;
        }
        if (dirty) InvalidateRect(h, &u, FALSE);
        return 0;
    }

    case WM_SETCURSOR:
    {
        /* 徽章 7.5.2 起不可点击，光标保持默认箭头，不再给"能点"的暗示。
           例外：8.0 的插画热区 —— 扫描窗口收在后台时它是"点我回来"的入口 */
        POINT p;
        if (GetCursorPos(&p))
        {
            POINT c = p;
            ScreenToClient(h, &c);
            if (HitScanIllustration(c.x, c.y))
            {
                SetCursor(LoadCursorW(NULL, IDC_HAND));
                return TRUE;
            }
        }
        break;
    }

    case WM_GETMINMAXINFO:
    {
        MINMAXINFO* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(900);
        mm->ptMinTrackSize.y = S(620);
        return 0;
    }

    case WM_ERASEBKGND:
    {
        HDC hdc = (HDC)wp;
        RECT rc;
        GetClientRect(h, &rc);
        if (g_uiBmp)
        {
            /* 底图模式下 WM_PAINT 会整幅覆盖客户区，这里再刷一遍纯色只会造成闪烁 */
            return 1;
        }
        FillRect(hdc, &rc, g_bgBrush);
        return 1;
    }

    case WM_PRINTCLIENT:
    {
        HDC hdc = (HDC)wp;
        RECT rcAll;
        GetClientRect(h, &rcAll);
        if (g_uiBmp)
        {
            EnsureCache(rcAll.right, rcAll.bottom);
            if (g_cacheDC)
            {
                PaintBitmapUI(g_cacheDC, rcAll.right, rcAll.bottom);
                if ((s_spinOn || s_updOn) && EnsureAnimBuf(hdc, rcAll.right, rcAll.bottom))
                {
                    BitBlt(s_dbDC, 0, 0, rcAll.right, rcAll.bottom, g_cacheDC, 0, 0, SRCCOPY);
                    if (s_spinOn) DrawSpin(s_dbDC);
                    if (s_updOn) DrawUpdArrows(s_dbDC);
                    BitBlt(hdc, 0, 0, rcAll.right, rcAll.bottom, s_dbDC, 0, 0, SRCCOPY);
                }
                else
                    BitBlt(hdc, 0, 0, rcAll.right, rcAll.bottom, g_cacheDC, 0, 0, SRCCOPY);
                DrawScanHotChip(hdc);
                DrawCapGlyph(hdc);
            }
        }
        else PaintChrome3(hdc, rcAll.right, rcAll.bottom);
        return 0;
    }

    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rcAll;
        GetClientRect(h, &rcAll);
        if (g_uiBmp)
        {
            /* 第一帧直接用预热快照：一次 1:1 BitBlt 就完整呈现，
               不再走"重建缓存 → 重画底图 → 再补文字"的那套流程 */
            if (g_preDC && rcAll.right == g_preW && rcAll.bottom == g_preH)
            {
                BitBlt(hdc, 0, 0, g_preW, g_preH, g_preDC, 0, 0, SRCCOPY);
                DeleteObject(g_preBmp);
                DeleteDC(g_preDC);
                g_preDC = NULL;
                g_preBmp = NULL;
                g_preW = 0;
                g_preH = 0;
                MarkFirstFrame();
                EndPaint(h, &ps);
                return 0;
            }
            EnsureCache(rcAll.right, rcAll.bottom);
            if (g_cacheDC)
            {
                PaintBitmapUI(g_cacheDC, rcAll.right, rcAll.bottom);
                RECT r = ps.rcPaint;
                if (r.right <= r.left || r.bottom <= r.top) r = rcAll;
                int w = r.right - r.left, hh = r.bottom - r.top;
                if (w > 0 && hh > 0)
                {
                    /* 有动画时整窗合成再贴块：底图与动画永远同时出现，
                       不会出现"底图先刷、箭头后补"的闪一下 */
                    if ((s_spinOn || s_updOn) && EnsureAnimBuf(hdc, rcAll.right, rcAll.bottom))
                    {
                        BitBlt(s_dbDC, 0, 0, rcAll.right, rcAll.bottom, g_cacheDC, 0, 0, SRCCOPY);
                        if (s_spinOn) DrawSpin(s_dbDC);
                        if (s_updOn) DrawUpdArrows(s_dbDC);
                        BitBlt(hdc, r.left, r.top, w, hh, s_dbDC, r.left, r.top, SRCCOPY);
                    }
                    else
                        BitBlt(hdc, r.left, r.top, w, hh, g_cacheDC, r.left, r.top, SRCCOPY);
                }
                DrawScanHotChip(hdc);
            }
            /* 标题栏最小化 / 关闭按钮的悬停光带（画在父窗口上，不写进底图缓存） */
            DrawCapGlyph(hdc);
        }
        else PaintChrome3(hdc, rcAll.right, rcAll.bottom);
        MarkFirstFrame();
        EndPaint(h, &ps);
        return 0;
    }

    case WM_DRAWITEM:
    {
        const DRAWITEMSTRUCT* d = (const DRAWITEMSTRUCT*)lp;
        int id = (int)d->CtlID;
        if (id >= IDC_TAB_MAIN && id <= IDC_TAB_QUAR)
            DrawTabButton(d);
        else if (id == IDC_SUBTAB_LIST || id == IDC_SUBTAB_LOG)
            DrawSubTab(d);
        else if (id == IDC_FLT_BTN || id == IDC_TREAT_BTN)
            DrawFlatButton(d);
        else if (id == IDC_BTN_BIG)
            DrawBigButton(d);
        else
            DrawRowButton(d);
        return TRUE;
    }

    case WM_CTLCOLOREDIT:
    {
        HDC hdc = (HDC)wp;
        SetBkColor(hdc, RGB(255, 255, 255));
        SetTextColor(hdc, RGB(34, 56, 88));
        return (LRESULT)g_cardBrush;
    }

    case WM_CTLCOLORSTATIC:
    {
        HDC hdc = (HDC)wp;
        HWND ctl = (HWND)lp;
        SetBkMode(hdc, TRANSPARENT);
        if (ctl == g_hAutoStart)
        {
            SetTextColor(hdc, RGB(40, 66, 100));
            return (LRESULT)g_cardBrush;   /* 与白色面板同底色 */
        }
        if (ctl == g_hLblState)
            SetTextColor(hdc, g_scan.running ? RGB(214, 122, 0) : RGB(20, 120, 60));
        if (ctl == g_hEmpty)
        {
            SetTextColor(hdc, RGB(140, 154, 172));
            SelectObject(hdc, g_fUI);
            return (LRESULT)g_cardBrush;
        }
        if (ctl == g_hSumInfo)
        {
            SetTextColor(hdc, RGB(96, 116, 140));
            /* 7.6.2：这个静态框比文字宽得多，右对齐后左边留出一大片。
               底图模式下它压着的不是白色，而是卡片那条浅底（采样 248,249,251）——
               原来返回纯白刷子，就等于在"查杀结果"右边糊了一块白矩形，
               看着像旧「运行日志」页签留下的空框。这里按底图颜色给刷子。 */
            if (g_uiBmp)
            {
                static HBRUSH s_sumBg = NULL;
                if (!s_sumBg) s_sumBg = CreateSolidBrush(RGB(248, 249, 251));
                return (LRESULT)s_sumBg;
            }
            return (LRESULT)g_cardBrush;
        }
        bool onCard = (ctl == g_hCardTitle || ctl == g_hLblState || ctl == g_hLblDb ||
                       ctl == g_hLblEng || ctl == g_hLblSig || ctl == g_hLblAction ||
                       ctl == g_hLblPath);
        return (LRESULT)(onCard ? g_cardBrush : g_bgBrush);
    }

    case WM_COMMAND:
        OnCommand(h, LOWORD(wp), HIWORD(wp));
        return 0;

    case WM_NOTIFY:
    {
        LPNMHDR nh = (LPNMHDR)lp;
        if (nh->idFrom == IDC_LIST && nh->code == LVN_COLUMNCLICK)
        {
            /* 7.5：点表头排序，同一列再点一次切升降序 */
            LPNMLISTVIEW nv = (LPNMLISTVIEW)lp;
            int col = nv->iSubItem;
            if (col == g_sortCol) g_sortAsc = !g_sortAsc;
            else { g_sortCol = col; g_sortAsc = true; }
            ApplyThreatSort();
            RefreshThreatSummary();
            return 0;
        }
        if (nh->idFrom == IDC_LIST && nh->code == NM_RCLICK)
        {
            /* 7.5：右键菜单按"当前选中项"批量执行，没选中就只留筛选/导出 */
            std::vector<int> sel;
            CollectSelectedThreats(sel);
            POINT pt;
            GetCursorPos(&pt);
            HMENU pm = CreatePopupMenu();
            const UINT fDis = sel.empty() ? (UINT)(MF_STRING | MF_GRAYED) : (UINT)MF_STRING;
            std::wstring n = WInt((int)sel.size());
            std::wstring m1 = LSW(L"隔离所选 (", L"Quarantine selected (") + n + L")";
            std::wstring m2 = LSW(L"删除所选 (", L"Delete selected (") + n + L")";
            std::wstring m3 = LSW(L"忽略所选 (", L"Ignore selected (") + n + L")";
            AppendMenuW(pm, fDis, 1, m1.c_str());
            AppendMenuW(pm, fDis, 2, m2.c_str());
            AppendMenuW(pm, fDis, 3, m3.c_str());
            AppendMenuW(pm, MF_SEPARATOR, 0, NULL);
            AppendMenuW(pm, MF_STRING, 4, LS(L"复制文件路径", L"Copy file path"));
            AppendMenuW(pm, MF_STRING, 7, LS(L"导出查杀结果为 CSV…", L"Export results to CSV..."));
            AppendMenuW(pm, MF_SEPARATOR, 0, NULL);
            HMENU fs = CreatePopupMenu();
            AppendMenuW(fs, MF_STRING | (g_threatFilter == 0 ? MF_CHECKED : 0), 11, LS(L"全部结果", L"All"));
            AppendMenuW(fs, MF_STRING | (g_threatFilter == 1 ? MF_CHECKED : 0), 12, LS(L"只看待处理", L"Pending only"));
            AppendMenuW(fs, MF_STRING | (g_threatFilter == 2 ? MF_CHECKED : 0), 13, LS(L"只看已处理", L"Handled only"));
            AppendMenuW(pm, (UINT)(MF_POPUP | (g_threats.empty() ? MF_GRAYED : 0)), (UINT_PTR)fs, LS(L"筛选", L"Filter"));
            int pend = 0;
            {
                size_t i;
                for (i = 0; i < g_threats.size(); i++) if (ThreatPending(g_threats[i])) pend++;
            }
            AppendMenuW(pm, MF_SEPARATOR, 0, NULL);
            std::wstring mAll = LSW(L"一键隔离全部待处理", L"Quarantine all pending");
            if (pend > 0) mAll += L" (" + WInt(pend) + L")";
            AppendMenuW(pm, (UINT)(MF_STRING | (pend > 0 ? 0 : MF_GRAYED)), 5, mAll.c_str());

            int cmd = (int)TrackPopupMenu(pm, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                          pt.x, pt.y, 0, h, NULL);
            DestroyMenu(pm);
            if (cmd >= 1 && cmd <= 3)
            {
                if (!sel.empty()) ApplyBatchThreats(h, sel, cmd);
            }
            else if (cmd == 4)
            {
                std::wstring all;
                size_t i;
                for (i = 0; i < sel.size(); i++)
                {
                    if (i) all += L"\r\n";
                    all += g_threats[sel[i]].file;
                }
                if (!all.empty() && OpenClipboard(h))
                {
                    EmptyClipboard();
                    size_t sz = (all.size() + 1) * sizeof(wchar_t);
                    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sz);
                    if (g)
                    {
                        void* dst = GlobalLock(g);
                        memcpy(dst, all.c_str(), sz);
                        GlobalUnlock(g);
                        SetClipboardData(CF_UNICODETEXT, g);
                    }
                    CloseClipboard();
                }
            }
            else if (cmd == 5) TreatAllPending(h);
            else if (cmd == 7) ExportThreatsCsv(h);
            else if (cmd == 11 || cmd == 12 || cmd == 13)
            {
                g_threatFilter = cmd - 11;
                RebuildThreatList();
            }
            return 0;
        }
        if (nh->idFrom == IDC_LIST && nh->code == NM_CLICK)
        {
            /* 7.5：只有单选时才弹处置对话框；多选是为了批量操作，别打断 */
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(g_hList, &pt);
            LVHITTESTINFO hti;
            ZeroMemory(&hti, sizeof(hti));
            hti.pt = pt;
            int hit = (int)SendMessageW(g_hList, LVM_SUBITEMHITTEST, 0, (LPARAM)&hti);
            int selCount = (int)SendMessageW(g_hList, LVM_GETSELECTEDCOUNT, 0, 0);
            if (hit >= 0 && selCount == 1)
            {
                int idx = ThreatDataIndex(hit);
                if (idx >= 0) ShowThreatDialogForIndex(h, idx);
            }
            return 0;
        }
        if (nh->idFrom == IDC_LIST && nh->code == NM_DBLCLK)
        {
            int row = (int)SendMessageW(g_hList, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
            int idx = (row >= 0) ? ThreatDataIndex(row) : -1;
            if (idx >= 0)
            {
                std::wstring dir = DirNameOf(g_threats[idx].file);
                if (DirExistsW(dir)) OpenInExplorer(dir);
            }
            return 0;
        }
        break;
    }

    case WM_APP_BATCH:
    {
        std::wstring* p = (std::wstring*)lp;
        if (!p) return 0;
        std::vector<std::wstring> lines = SplitLines(*p);
        delete p;
        for (size_t i = 0; i < lines.size(); i++)
            OnOutputLine(lines[i]);
        return 0;
    }

    case WM_APP_DONE:
        OnJobFinished((DWORD)wp, (DWORD)lp);
        return 0;

    case WM_APP_VERINFO:
    {
        VerInfo* vi = (VerInfo*)lp;
        if (vi)
        {
            if (vi->ok)
            {
                g_scan.engine = vi->engine;
                if (!vi->sigs.empty()) g_scan.sigs = vi->sigs;
                if (!vi->sigDate.empty()) g_scan.sigDate = vi->sigDate;
                /* 7.0：探测结果写进 config\engine-state.ini（启动只读它，不再整份重写 settings.ini） */
                if (!vi->engine.empty())
                {
                    bool needSave = (g_eng.ver != vi->engine ||
                                     g_eng.sigs != g_scan.sigs ||
                                     g_eng.sigDate != g_scan.sigDate ||
                                     g_eng.arch != LocalArch() ||
                                     g_eng.capsHash != EngineCapsHash());
                    g_eng.ver      = vi->engine;
                    g_eng.sigs     = g_scan.sigs;
                    g_eng.sigDate  = g_scan.sigDate;
                    g_eng.arch     = LocalArch();
                    g_eng.dir      = EngineDirPath();
                    g_eng.capsHash = EngineCapsHash();
                    if (needSave) SaveEngineState();
                }
                /* 缓存到 settings.ini：下次启动立刻就能显示 */
                if (g_cfg.cacheEngine != g_scan.engine || g_cfg.cacheSigs != g_scan.sigs ||
                    g_cfg.cacheSigDate != g_scan.sigDate)
                {
                    g_cfg.cacheEngine = g_scan.engine;
                    g_cfg.cacheSigs = g_scan.sigs;
                    g_cfg.cacheSigDate = g_scan.sigDate;
                    SaveSettings();
                }
            }
            delete vi;
        }
        RefreshInfoPanel();
        return 0;
    }

    case WM_APP_LOGFLUSH:
        /* 7.6.7：工作线程把日志行塞进队列后请主线程来取 */
        LogDrainQueue();
        return 0;

    case WM_APP_MEMCHK:
    {
        if ((LONG)lp == -1)
        {
            LogLine(LS(L"[内存巡检] 无法采样 CPU 利用率，本轮跳过", L"[Memory check] cannot sample CPU usage, skipped"));
            return 0;
        }
        int cpu = (int)wp;
        if (cpu > g_cfg.memSchedCpuMax)
        {
            LogLine(LSW(L"[内存巡检] CPU ", L"[Memory check] CPU ") + WInt(cpu) +
                    LSW(L"% 超过阈值 ", L"% above threshold ") + WInt(g_cfg.memSchedCpuMax) +
                    LSW(L"%，本轮跳过", L"%, skipped this round"));
            return 0;
        }
        LogLine(LSW(L"[内存巡检] CPU ", L"[Memory check] CPU ") + WInt(cpu) +
                LSW(L"% 正常，开始扫描内存", L"%, within limit, scanning memory"));
        ScanMemory();
        return 0;
    }

    case WM_APP_RT:
    {
        RtEvent* ev = (RtEvent*)lp;
        if (!ev) return 0;
        if (ev->kind == RT_EV_STARTED)
        {
            LogLine(LS(L"[实时] 实时防护已启动，监视目录：", L"[RT] Real-time protection started, watching: ") + ev->file +
                    LS(L" 个", L" folder(s)"));
            if (g_cfg.rtAction == 1)
                LogLine(LS(L"[实时] 命中策略：自动隔离（同时记入查杀列表与日志）",
                           L"[RT] Policy: auto-quarantine (also logged to the result list)"));
            else if (g_cfg.rtAction == 2)
                LogLine(LS(L"[实时] 命中策略：自动删除（同时记入查杀列表与日志）",
                           L"[RT] Policy: auto-delete (also logged to the result list)"));
            else
                LogLine(LS(L"[实时] 命中策略：只提示不处理（记录进查杀列表，由用户决定处置）",
                           L"[RT] Policy: report only (findings go to the result list for you to handle)"));
            RefreshInfoPanel();
            InvalidateRect(h, NULL, FALSE);
            g_trayRtfail = 0;           /* 7.3：起来了，清掉"启动失败"标记 */
            TrayApplyState(false);      /* 7.3：实时防护启动 → 托盘转绿 */
        }
        else if (ev->kind == RT_EV_HIT)
        {
            ThreatItem it;
            it.file = ev->file;
            it.name = ev->name;
            it.src = LS(L"实时监控", L"Real-time");
            it.action = L"";
            it.foundAt = NowString(L"%H:%M:%S");   /* 7.5：发现时间列 */
            int hitIdx = -1;
            AddThreatItem(it, &hitIdx);            /* 7.8.2：软上限；溢出时只计数、无法自动处置该条 */
            LogLine(LS(L"[实时][威胁] ", L"[RT][Threat] ") + ev->name + L"  " + ev->file);
            /* 设置里选了"自动隔离/自动删除"才动手；默认"只提示"，等用户自己点 */
            if (hitIdx >= 0 && (g_cfg.rtAction == 1 || g_cfg.rtAction == 2))
                ApplyOneThreat(h, hitIdx, g_cfg.rtAction);

            /* 气泡：5 秒内只弹一次，多条合并成"等 N 项" */
            static DWORD s_lastBalloon = 0;
            static int   s_pending = 0;
            s_pending++;
            DWORD now = GetTickCount();
            if (s_lastBalloon == 0 || (DWORD)(now - s_lastBalloon) > 5000)
            {
                s_lastBalloon = now;
                std::wstring body = ev->name + L"\n" + FileNameOf(ev->file);
                if (s_pending > 1)
                    body += LSW(L"\n（另有 ", L"\n(plus ") + WInt(s_pending - 1) +
                            LSW(L" 项待处理）", L" more)");
                s_pending = 0;
                /* 记下这一批里最新那条的行号：用户点气泡就跳到它 */
                TrayBalloon(LS(L"实时防护发现威胁", L"Real-time protection alert"), body, NIIF_WARNING,
                            (int)g_threats.size() - 1);
            }

            /* 状态栏只报防护状态，不报数量（数量在查杀结果里一眼可见） */
            SetStatusPart(0, LS(L"防护状态：安全 · 威胁已记入查杀清单",
                                L"Protection: safe - threat added to the result list"));
            RefreshInfoPanel();
            InvalidateRect(h, NULL, FALSE);
            TrayNotifyThreat();        /* 7.3：命中 → 托盘转红，至少保持 3 分钟 */
        }
        else if (ev->kind == RT_EV_ERROR)
        {
            LogLine(LS(L"[实时][错误] ", L"[RT][Error] ") +
                    (ev->file.empty() ? std::wstring(L"") : (ev->file + L"  ")) + ev->name);
            TrayBalloon(LS(L"实时防护提示", L"Real-time protection"), ev->name, NIIF_ERROR, -1);
            /* 7.3：起不来的错误（没目录可监视 / 目录全打不开 / clamd 挂掉）要立刻放弃绿色，
               否则会出现"图标绿着、实际没在防护"这种最危险的情况 */
            if (!RtIsActive())
            {
                g_trayRtfail = GetTickCount();
                if (!g_trayRtfail) g_trayRtfail = 1;   /* 0 留作"没失败"的标记 */
            }
            TrayApplyState(false);
            RefreshInfoPanel();
            InvalidateRect(h, NULL, FALSE);
        }
        delete ev;
        return 0;
    }

    case WM_APP_RT_DONE:
        RefreshInfoPanel();
        InvalidateRect(h, NULL, FALSE);
        return 0;

    case WM_APP_TRAY:
    {
        if (lp == WM_LBUTTONDBLCLK) ShowMainWindow();
        else if (lp == NIN_BALLOONUSERCLICK)
        {
            /* 点了气泡：打开主界面，并定位到气泡里说的那条查杀记录 */
            int row = g_balloonThreat;
            g_balloonThreat = -1;
            FocusThreatRow(row);
        }
        else if (lp == WM_RBUTTONUP)
        {
            POINT pt;
            GetCursorPos(&pt);
            HMENU pm = CreatePopupMenu();
            AppendMenuW(pm, MF_STRING, IDM_TRAY_SHOW, LS(L"显示主界面", L"Show main window"));
            AppendMenuW(pm, MF_STRING, IDM_TRAY_SCAN, LS(L"快速扫描", L"Quick scan"));
            if (ScanWinIsOpen())
                AppendMenuW(pm, MF_STRING, IDM_TRAY_SCANWIN, LS(L"显示扫描窗口", L"Show scan window"));
            AppendMenuW(pm, MF_STRING, IDM_TRAY_UPDATE, LS(L"更新病毒库", L"Update database"));
            AppendMenuW(pm, MF_SEPARATOR, 0, NULL);
            AppendMenuW(pm, MF_STRING, IDM_TRAY_EXIT, LS(L"退出", L"Exit"));
            SetForegroundWindow(h);
            int cmd = (int)TrackPopupMenu(pm, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                          pt.x, pt.y, 0, h, NULL);
            DestroyMenu(pm);
            if (cmd > 0) OnCommand(h, cmd, 0);
        }
        return 0;
    }

    case WM_TIMER:
        OnTimerTick(h, wp);
        return 0;

    case WM_CLOSE:
        LogLine(LS(L"[调试] 收到 WM_CLOSE", L"[Debug] WM_CLOSE received"));
        if (!g_exiting && g_cfg.minimizeToTray && g_trayAdded)
        {
            ShowWindow(h, SW_HIDE);
            /* 8.0：主界面收进托盘时，扫描窗口一并收走，别让它单独悬在桌面上；
               8.0 修订：用 HideForTray 记一笔，主界面回来时把结果窗也带回来 */
            if (ScanWinIsShown()) ScanWinHideForTray();
            return 0;
        }
        if (JobRunning())
        {
            if (MessageBoxW(h, LS(L"任务正在运行，确定要退出吗？\n退出将强制结束当前任务。", L"A scan is running. Exit anyway?\nThe running task will be stopped."),
                            APP_NAME, MB_ICONWARNING | MB_YESNO) != IDYES)
                return 0;
            StopJob();
        }
        DestroyWindow(h);
        return 0;

    case WM_DESTROY:
        LogLine(LS(L"[调试] 主窗口 WM_DESTROY", L"[Debug] main window WM_DESTROY"));
        g_hMain = NULL;
        g_hUi = g_hHost;         /* 界面没了，后台消息回到宿主窗 */
        ShutdownApp();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* 把 exe 名里的 "-x64" 抹掉：ClamAVGuard-x64.exe 与 ClamAVGuard.exe 视作同一个程序。
   32 位与 64 位两个产物并存同一目录时，这样才不会各自开一个实例。 */
static void NormalizeExeIdentity(const wchar_t* in, wchar_t* out, int cch)
{
    if (cch <= 0) return;
    wcsncpy(out, in, (size_t)cch - 1);
    out[cch - 1] = 0;

    wchar_t* base = wcsrchr(out, L'\\');
    base = base ? base + 1 : out;
    wchar_t* dot = wcsrchr(base, L'.');
    if (!dot) return;
    if ((dot - base) > 4 && _wcsnicmp(dot - 4, L"-x64", 4) == 0)
        memmove(dot - 4, dot, (wcslen(dot) + 1) * sizeof(wchar_t));
}

/* 每个 exe 目录一套独立身份：不同目录的副本互不抢占单实例 */
static std::wstring InstanceTag()
{
    wchar_t path[MAX_PATH * 2];
    path[0] = 0;
    GetModuleFileNameW(NULL, path, MAX_PATH * 2 - 1);

    wchar_t norm[MAX_PATH * 2];
    NormalizeExeIdentity(path, norm, MAX_PATH * 2);

    unsigned int h = 2166136261u;
    for (const wchar_t* p = norm; *p; p++)
    {
        h ^= (unsigned int)(*p & 0xFFFF);
        h *= 16777619u;
    }
    wchar_t buf[16];
    wsprintfW(buf, L"%08X", h);
    return std::wstring(buf);
}

static std::wstring MainClass()
{
    return L"ClamAVGuardMain_" + InstanceTag();
}

/* 内存里是否已经有一个同名进程（不含自己）；x86/x64 两份产物算同一个名字 */
static bool FindSameProcess(DWORD* outPid)
{
    wchar_t self[MAX_PATH * 2];
    self[0] = 0;
    GetModuleFileNameW(NULL, self, MAX_PATH * 2 - 1);

    wchar_t norm[MAX_PATH * 2];
    NormalizeExeIdentity(self, norm, MAX_PATH * 2);
    const wchar_t* base = wcsrchr(norm, L'\\');
    base = base ? base + 1 : norm;

    bool found = false;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe;
    ZeroMemory(&pe, sizeof(pe));
    pe.dwSize = sizeof(pe);
    DWORD selfPid = GetCurrentProcessId();
    if (Process32FirstW(snap, &pe))
    {
        do
        {
            if (pe.th32ProcessID == selfPid) continue;
            wchar_t other[MAX_PATH];
            NormalizeExeIdentity(pe.szExeFile, other, MAX_PATH);
            if (_wcsicmp(other, base) != 0) continue;
            if (outPid) *outPid = pe.th32ProcessID;
            found = true;
            break;
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

/* ==================================================================
   按需创建主界面（6.5）
   ------------------------------------------------------------------
   只在"用户真的要看"时才建：/main 启动、托盘点开、二次启动叫出、托盘菜单命令。
   建完立即把静默期攒下的日志与实时命中补进界面，再交给 ShowMainWindow 预热首帧。
   ================================================================== */
bool EnsureMainWindow()
{
    if (g_hMain && IsWindow(g_hMain)) return true;

    int winW = S(1080);
    int winH = g_uiBmp ? S(675) : S(720);
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int px = wa.left + ((wa.right - wa.left) - winW) / 2;
    int py = wa.top + ((wa.bottom - wa.top) - winH) / 2;
    if (px < wa.left) px = wa.left;
    if (py < wa.top) py = wa.top;

    DWORD stStyle = g_uiBmp ? (DWORD)(WS_POPUP | WS_CLIPCHILDREN)
                            : (DWORD)(WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN);
    HWND h = CreateWindowExW(g_uiBmp ? WS_EX_APPWINDOW : 0,
        g_clsMain.c_str(), LS(APP_TITLE, APP_TITLE_EN),
        stStyle,
        px, py, winW, winH, NULL, NULL, g_hInst, NULL);
    if (!h) return false;

    g_hMain = h;
    g_hUi = h;                       /* 后台线程的消息从此投给主界面 */
    if (g_uiBmp) ApplyMainRoundRgn(h);

    /* 静默期攒下的日志与实时命中，一次性补进界面 */
    FlushLogRing(g_hLog);
    RebuildThreatList();
    RefreshInfoPanel();
    return true;
}

/* ==================================================================
   宿主窗过程（静默启动时唯一存在的窗口）
   ------------------------------------------------------------------
   它 0 尺寸、在屏幕外、从不 ShowWindow，只做三件事：
   收后台消息、跑定时器、挂托盘图标。主界面什么时候建由用户决定。
   ================================================================== */
static LRESULT CALLBACK HostProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_CREATE) return 0;

    /* 二次启动/托盘广播：把主界面叫出来（静默启动后唯一的人工出口） */
    if (g_wmShowMain && msg == g_wmShowMain)
    {
        LogLine(L"[宿主] 收到广播：请求显示主界面");
        ShowMainWindow();
        return 0;
    }

    switch (msg)
    {
    case WM_TIMER:
    case WM_APP_TRAY:
    case WM_APP_BATCH:
    case WM_APP_DONE:
    case WM_APP_VERINFO:
    case WM_APP_MEMCHK:
    case WM_APP_LOGFLUSH:
    case WM_APP_RT:
    case WM_APP_RT_DONE:
    case WM_COMMAND:
        /* 主界面已经在：原样交给主界面的窗口过程，行为与此前完全一致；
           主界面还没建：就地处理——这些处理函数对"界面不存在"都有守卫 */
        if (g_hMain) return WndProc(g_hMain, msg, wp, lp);
        return WndProc(h, msg, wp, lp);

    case WM_CLOSE:
        LogLine(L"[宿主] 收到 WM_CLOSE，退出");
        ShutdownApp();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* ==================================================================
   入口
   ================================================================== */
int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmdLine, int nShow)
{
    (void)hPrev; (void)cmdLine;
    g_hInst = hInst;
    g_bootTick = GetTickCount();      /* 7.6.2：首帧耗时的计时起点 */
    SetUiThreadId();                  /* 7.6.7：登记主线程号，日志据此区分"入队"还是"直写" */
    CpuPercentWindow();               /* 7.6.5：先登记 CPU 取样基准（首次返回 -1） */
    /* 注册"请把主界面叫出来"的消息号：必须在单实例判断之前，
       否则运行中的实例没登记这个消息号，新进程广播过来会对不上 */
    g_wmShowMain = RegisterWindowMessageW(L"ClamAVGuardShowMain");

    /* 启动前先查内存里有没有自己的进程：有就交给它，本进程直接退出。
       顺手广播一句"请把主界面叫出来"——运行中的那个实例会按需建窗。
       静默启动（无 /main）就不广播，安静退出，绝不替用户把界面顶出来。 */
    {
        DWORD otherPid = 0;
        if (FindSameProcess(&otherPid))
        {
            if (CmdLineWantsMain())
            {
                if (!g_wmShowMain) g_wmShowMain = RegisterWindowMessageW(L"ClamAVGuardShowMain");
                if (g_wmShowMain) PostMessageW(HWND_BROADCAST, g_wmShowMain, 0, 0);
            }
            return 0;   /* 已有实例在跑（含 32/64 另一架构），本进程不再建任何窗口 */
        }
    }

    /* 单实例：同一个程序只留一份 */
    {
        std::wstring mtx = L"ClamAVGuard_SI_" + InstanceTag();
        HANDLE hMutex = CreateMutexW(NULL, TRUE, mtx.c_str());
        if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS)
        {
            if (CmdLineWantsMain())
            {
                if (!g_wmShowMain) g_wmShowMain = RegisterWindowMessageW(L"ClamAVGuardShowMain");
                if (g_wmShowMain) PostMessageW(HWND_BROADCAST, g_wmShowMain, 0, 0);
            }
            CloseHandle(hMutex);
            return 0;
        }
    }

    /* DPI 感知（老系统调用失败也无妨） */
    {
        HDC hdc = GetDC(NULL);
        g_dpi = GetDeviceCaps(hdc, LOGPIXELSY);
        ReleaseDC(NULL, hdc);
        if (g_dpi < 96) g_dpi = 96;
    }

    CoInitialize(NULL);
    InitKillJob();          /* 子进程守护：本进程一退出，clamscan/freshclam/clamd 一起收掉 */
    LoadSettings();
    DbRecoverInterruptedSwap();   /* 7.8.4：上次升级若在换库中途被强杀，先把库恢复回来 */
    InitCrashHandler();     /* 7.6.7：崩溃时落 minidump（logs\crash-*.dmp） */
    CheckLastCrash();       /* 7.6.7：上次崩过就在日志里明确记一行 */
    RtRefreshCfg();         /* 7.6.7：先建好实时防护的只读配置快照，再让任何线程碰防护 */
    /* 先用上次探测的引擎/库信息填上顶栏，避免启动时显示 “-” */
    if (!g_cfg.cacheEngine.empty()) g_scan.engine = g_cfg.cacheEngine;
    if (!g_cfg.cacheSigs.empty()) g_scan.sigs = g_cfg.cacheSigs;
    if (!g_cfg.cacheSigDate.empty()) g_scan.sigDate = g_cfg.cacheSigDate;
    /* 自启动项若指向旧目录（程序被复制/移动过），自动改写为当前路径 */
    if (g_cfg.autoStart) ApplyAutoStart(true);

    /* 告诉 Windows：系统"重启后恢复应用"时也用静默方式启动（6.5：无参数即静默） */
    {
        typedef HRESULT (WINAPI *PFN_RegRestart)(PCWSTR, DWORD);
        HMODULE hShell = LoadLibraryW(L"shell32.dll");
        if (hShell)
        {
            PFN_RegRestart pfn = (PFN_RegRestart)GetProcAddress(hShell, "RegisterApplicationRestart");
            if (pfn) pfn(L"", 0);
            FreeLibrary(hShell);
        }
    }
    /* 直接从库文件头 / exe 版本资源读取，启动第一帧就有版本信息 */
    LoadOfflineVerInfo();
    CreateFonts();

    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_PROGRESS_CLASS | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    /* 优先用资源里的真彩色图标（res\app.ico），取不到时退回自绘盾牌 */
    g_hIconBig = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    g_hIconSmall = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                     GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    if (!g_hIconBig) g_hIconBig = MakeShieldIcon(32);
    if (!g_hIconSmall) g_hIconSmall = MakeShieldIcon(16);

    /* 7.3：由上面这份图标现场着色出绿/红两套，切换时 NIM_MODIFY 换句柄即可 */
    g_hIconOn    = MakeTintedIcon(g_hIconSmall, 32, 132.0);   /* 绿 */
    g_hIconAlert = MakeTintedIcon(g_hIconSmall, 32, 355.0);   /* 红 */

    /* 类名必须存在一个生命周期覆盖注册与建窗的变量里：
       直接写 MainClass().c_str() 会让临时 wstring 在语句结束时析构，
       wc.lpszClassName 变成悬空指针（32 位靠栈未覆盖侥幸可用，64 位必然失败）。
       6.5 起类名放在文件级 g_clsMain / g_clsHost，因为主界面是后来按需创建的。 */
    g_clsMain = MainClass();
    g_clsHost = L"ClamAVGuardHost_" + InstanceTag();

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hIcon = g_hIconBig ? g_hIconBig : LoadIconW(NULL, IDI_APPLICATION);
    wc.hIconSm = g_hIconSmall ? g_hIconSmall : LoadIconW(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    /* 7.6.2：类背景刷给底图边缘的浅蓝，不再留 NULL。
       平时 WM_ERASEBKGND 自己返回 1（底图整幅覆盖，不需要系统擦），
       但"窗口刚创建、DWM 还没拿到首帧"这类边缘时刻，系统的默认擦除会露白底——
       给它一个和底图同色的刷子，最坏情况也只是浅蓝，不会白。 */
    {
        static HBRUSH s_clsBrush = NULL;
        if (!s_clsBrush) s_clsBrush = CreateSolidBrush(RGB(176, 226, 252));
        wc.hbrBackground = s_clsBrush;
    }
    wc.lpszClassName = g_clsMain.c_str();
    if (!RegisterClassExW(&wc))
    {
        MessageBoxW(NULL, LS(L"窗口类注册失败。", L"Failed to register the window class."), APP_NAME, MB_ICONERROR);
        return 1;
    }
    /* 宿主窗类：永不显示，只负责收消息、跑定时器、挂托盘 */
    WNDCLASSEXW hc;
    ZeroMemory(&hc, sizeof(hc));
    hc.cbSize = sizeof(hc);
    hc.lpfnWndProc = HostProc;
    hc.hInstance = hInst;
    hc.hIcon = wc.hIcon;
    hc.hIconSm = wc.hIconSm;
    hc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    hc.hbrBackground = NULL;
    hc.lpszClassName = g_clsHost.c_str();
    if (!RegisterClassExW(&hc))
    {
        MessageBoxW(NULL, LS(L"宿主窗口类注册失败。", L"Failed to register the host window class."), APP_NAME, MB_ICONERROR);
        return 1;
    }

    /* 先把皮肤准备好，才能决定窗口是无边框（底图自带标题栏）还是系统边框 */
    SkinInit(hInst);
    g_uiBmp = SkinReady() && SkinHas(SKIN_FULL);

    /* 6.5：**先只建宿主窗**。主界面要不要建、什么时候建，由启动参数和用户操作决定。 */
    g_hHost = CreateWindowExW(0, g_clsHost.c_str(), L"", WS_POPUP,
                              -32000, -32000, 1, 1, NULL, NULL, hInst, NULL);
    if (!g_hHost) return 1;
    g_hUi = g_hHost;

    TrayAdd(g_hHost);
    LogLine(g_trayAdded ? LS(L"[启动] 托盘图标已挂载", L"[Startup] tray icon added")
                        : LS(L"[启动] 托盘图标挂载失败（可稍后右键任务栏重试）", L"[Startup] failed to add tray icon"));
    SetTimer(g_hHost, 1, 1000, NULL);          /* 主循环：计时/调度 */
    if (g_cfg.rtEnabled) SetTimer(g_hHost, 11, 10000, NULL);   /* 实时防护延时 10 秒 */
    ArmMemSchedTimer();                        /* 定时内存巡检 */
    if (GetEnvironmentVariableW(L"CLAMV_MEMCHK_NOW", NULL, 0) > 0)
    {
        KillTimer(g_hHost, 12);
        SetTimer(g_hHost, 12, 5000, NULL);
    }

    /* 启动日志：记下"哪一份程序、以什么模式起来"，排查时只看这一行 */
    {
        wchar_t self[MAX_PATH * 2];
        self[0] = 0;
        GetModuleFileNameW(NULL, self, MAX_PATH * 2 - 1);
        LogLine(std::wstring(L"##### ") + LS(APP_NAME, APP_TITLE_EN) + L" " + APP_VER + LS(L" 已启动", L" started"));
        LogLine(std::wstring(L"[启动] 程序=") + self
            + (CmdLineWantsMain() ? L" ；模式=显示主界面(/main)"
                                  : L" ；模式=静默（不创建任何窗口，仅托盘驻留）"));
        /* 7.0：引擎标识写进会话头，排障时一眼看出"这次是哪个引擎出的问题" */
        LogLine(std::wstring(L"[引擎] ") + EngineSummaryLine()
            + L" ；clamscan=" + g_cfg.clamscanPath
            + L" ；库=" + g_cfg.dbDir);
    }

    RefreshVersionInfoAsync();
    /* 启动时自动升级：静默进行，不弹任何提示窗口 */
    if (g_cfg.updateOnStart && FileExistsW(g_cfg.freshclamPath))
    {
        g_silentJob = true;
        UpdateDatabase();
    }

    /* 调试开关：CLAMV_FAKE_THREAT=1 造一条"实时监控"命中记录并把它挂到气泡上，
       用于离屏核对"点气泡 → 打开主界面 → 定位到该条记录"的整条链路。
       必须写在建主界面之前，否则列表已经填过、这条不会再出现。 */
    if (GetEnvironmentVariableW(L"CLAMV_FAKE_THREAT", NULL, 0) > 0)
    {
        ThreatItem it;
        it.file = L"D:\\Tools\\Clamav\\ClamAVGuard\\quarantine\\eicar-test.txt";
        it.name = L"Eicar-Test-Signature";
        it.src = LS(L"实时监控", L"Real-time");
        it.foundAt = NowString(L"%H:%M:%S");
        g_threats.push_back(it);
        g_balloonThreat = 0;
        LogLine(L"[调试] 已注入 1 条假的实时命中记录（CLAMV_FAKE_THREAT）");
    }

    /* 调试开关：CLAMV_FAKE_LIST=N 造 N 条假结果（名称/来源/时间各不相同，部分已处理），
       用于离屏核对 7.5 的排序、筛选、多选批量、汇总条与 CSV 导出。 */
    {
        wchar_t buf[32];
        DWORD n = GetEnvironmentVariableW(L"CLAMV_FAKE_LIST", buf, 32);
        int cnt = (n > 0) ? _wtoi(buf) : 0;
        if (cnt > 0)
        {
            const wchar_t* fams[6] = {
                L"Win.Virus.Expiro-1001592-0", L"Win.Trojan.Emotet-9874110-0",
                L"Eicar-Test-Signature",       L"Win.Malware.Agent-7045677-0",
                L"Win.PUA.Optional-6698442-0", L"Unix.Trojan.Mirai-6882361-0"
            };
            const wchar_t* dirs[3] = { L"D:\\Temp", L"C:\\Users\\sshqy\\Downloads", L"C:\\Users\\sshqy\\桌面" };
            int k;
            for (k = 0; k < cnt; k++)
            {
                ThreatItem it;
                wchar_t fn[128];
                wsprintfW(fn, L"\\sample-%02d.exe", k + 1);
                it.file = std::wstring(dirs[k % 3]) + fn;
                it.name = fams[k % 6];
                it.src = (k % 4 == 0) ? LS(L"实时监控", L"Real-time") : LS(L"扫描", L"Scan");
                it.foundAt = NowString(L"%H:%M:%S");
                if (k % 5 == 4) it.action = LS(L"已隔离", L"Quarantined");   /* 造几条"已处理"给筛选看 */
                g_threats.push_back(it);
            }
            LogLine(LSW(L"[调试] 已注入 ", L"[Debug] injected ") + WInt(cnt) +
                    LS(L" 条假查杀结果（CLAMV_FAKE_LIST）", L" fake result rows (CLAMV_FAKE_LIST)"));
        }
    }

    /* 只有显式 /main（或 /show）才在启动时把主界面亮出来 */
    if (CmdLineWantsMain()) ShowMainWindow();

    /* 调试开关：CLAMV_CSV_TEST=<路径> 时，界面就绪后自动导一次 CSV（离屏核对内容/编码） */
    if (g_hMain && GetEnvironmentVariableW(L"CLAMV_CSV_TEST", NULL, 0) > 0)
        SetTimer(g_hMain, 17, 1200, NULL);

    /* 调试开关：CLAMV_THREAT_DLG=1 启动后自动弹出第一条记录的处置对话框（离屏核对按钮布局）。
       走定时器而不是直接调用：等主消息循环跑起来再弹，和真实点击的时序一致。 */
    if (g_hMain && !g_threats.empty() &&
        (GetEnvironmentVariableW(L"CLAMV_THREAT_DLG", NULL, 0) > 0 ||
         GetEnvironmentVariableW(L"CLAMV_EXCL_TEST", NULL, 0) > 0))
        SetTimer(g_hMain, 14, 900, NULL);

    /* 调试开关：CLAMV_OPEN_SETTINGS=1 启动后自动打开选项设置（离屏核对用） */
    if (g_hMain && GetEnvironmentVariableW(L"CLAMV_OPEN_SETTINGS", NULL, 0) > 0)
        SetTimer(g_hMain, 10, 900, NULL);
    if (g_hMain && GetEnvironmentVariableW(L"CLAMV_OPEN_QUAR", NULL, 0) > 0)
        SetTimer(g_hMain, 15, 900, NULL);
    if (g_hMain && GetEnvironmentVariableW(L"CLAMV_OPEN_CONF", NULL, 0) > 0)
        SetTimer(g_hMain, 16, 900, NULL);

    /* 调试开关：CLAMV_UPD_NOW=1 启动后自动跑一次在线升级（离屏核对升级窗口用） */
    if (g_hMain && GetEnvironmentVariableW(L"CLAMV_UPD_NOW", NULL, 0) > 0)
    {
        LogLine(L"[调试] 自动执行一次在线升级（CLAMV_UPD_NOW）");
        SetTimer(g_hMain, TMR_DBG_UPD, 1200, NULL);
    }

    /* 支持命令行直接扫描： ClamAVGuard.exe /scan "D:\某目录"  或  ClamAVGuard.exe "D:\某文件" */
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv)
        {
            std::wstring target;
            if (argc >= 2)
            {
                std::wstring a1 = argv[1];
                if (a1 == L"/scan" || a1 == L"-scan" || a1 == L"/s")
                {
                    if (argc >= 3) target = argv[2];
                }
                else if (!a1.empty() && a1[0] != L'/' && a1[0] != L'-') target = a1;
            }
            LocalFree(argv);
            if (!target.empty())
            {
                if (DirExistsW(target))
                {
                    std::vector<std::wstring> t;
                    t.push_back(target);
                    ScanFolder(target);
                }
                else if (FileExistsW(target))
                {
                    std::vector<std::wstring> f;
                    f.push_back(target);
                    ScanFiles(f);
                }
            }
        }
    }

    g_taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0)
    {
        /* 资源管理器重启后托盘图标会丢，重新挂回宿主窗 */
        if (g_taskbarMsg && msg.message == g_taskbarMsg)
        {
            g_trayAdded = false;
            TrayAdd(g_hHost ? g_hHost : g_hMain);
            continue;
        }
        if (g_hAccel && g_hMain && TranslateAcceleratorW(g_hMain, g_hAccel, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    return (int)msg.wParam;
}











