/* main.cpp : 主窗口、界面布局、菜单、托盘、日志、定时器 */
#include "app.h"
#include "skin.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <tlhelp32.h>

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
HWND g_hProgress = NULL;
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

void LogLine(const std::wstring& s)
{
    LogRotateByDay();

    /* 无界面期间（静默启动、用户还没打开主界面）先攒进环形缓冲 */
    if (!g_hLog)
    {
        if (s_logRing.size() >= 800) s_logRing.erase(s_logRing.begin());
        s_logRing.push_back(s);
        if (!g_logFile.empty()) LogFileAppend(g_logFile, s + L"\r\n", false);
        return;
    }

    std::wstring t = s + L"\r\n";
    /* 字符数自己维护，不再每行 WM_GETTEXTLENGTH 把整串数一遍 */
    SendMessageW(g_hLog, EM_SETSEL, (WPARAM)g_logChars, (LPARAM)g_logChars);
    SendMessageW(g_hLog, EM_REPLACESEL, FALSE, (LPARAM)t.c_str());
    if (IsWindowVisible(g_hLog)) SendMessageW(g_hLog, EM_SCROLLCARET, 0, 0);
    g_logChars += (int)s.size() + 2;
    if (g_logChars > 260000) LogTrim();
    if (!g_logFile.empty())
    {
        /* 段落标题/分隔行是关键位置，立刻落盘，崩溃后也能看到上下文 */
        bool key = (s.find(L"====") != std::wstring::npos) ||
                   (s.find(L"-----") != std::wstring::npos);
        LogFileAppend(g_logFile, t, key);
    }
}

void LogBeginSession(const std::wstring& title)
{
    EnsureDirW(g_cfg.logDir);
    g_logFile.clear();
    LogFileClose();
    s_logRotTick = 0;              /* 新会话：强制重算日志文件，绕过 2 秒节流 */
    LogRotateByDay();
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

void RefreshInfoPanel()
{
    if (!g_hLblState) return;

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
    SetWindowTextW(g_hLblDb, db.c_str());

    std::wstring eng = g_scan.engine.empty() ? LSW(L"扫描引擎：未检测到", L"Engine: not found") : (LSW(L"扫描引擎：", L"Engine: ") + g_scan.engine);
    SetWindowTextW(g_hLblEng, eng.c_str());

    std::wstring sig = g_scan.sigDate.empty() ? LSW(L"库文件时间：-", L"Database date: -") : (LSW(L"库文件时间：", L"Database date: ") + DateCn(g_scan.sigDate));
    SetWindowTextW(g_hLblSig, sig.c_str());

    const wchar_t* act[3] = { LS(L"仅报告", L"Report only"), LS(L"自动隔离", L"Quarantine"), LS(L"自动删除", L"Delete") };
    int a = g_cfg.action;
    if (a < 0 || a > 2) a = 0;
    SetWindowTextW(g_hLblAction, (LSW(L"威胁处理：", L"Threat action: ") + act[a]).c_str());

    std::wstring p = LSW(L"ClamAV 路径：\r\n", L"ClamAV path:\r\n") + (g_cfg.clamavDir.empty() ? LSW(L"未设置", L"(not set)") : g_cfg.clamavDir);
    SetWindowTextW(g_hLblPath, p.c_str());

    SetStatusPart(0, g_scan.running ? LS(L"运行中", L"Working") : LS(L"就绪", L"Ready"));
    SetStatusPart(1, g_scan.running
        ? (LSW(L"已用时 ", L"Elapsed ") + FormatDuration((GetTickCount() - g_scan.startTick) / 1000))
        : (LSW(L"已扫描文件 ", L"Files scanned ") + WInt(g_scan.scannedFiles) + LS(L" 个", L"")));
    SetStatusPart(2, g_cfg.clamscanPath.empty() ? LS(L"未设置 clamscan.exe", L"clamscan.exe not set") : g_cfg.clamscanPath);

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

void SetBusy(bool busy)
{
    g_stopActive = busy;
    int i;
    for (i = 0; i < 5; i++) if (g_hBtn[i]) EnableWindow(g_hBtn[i], !busy);
    if (g_hBtn[5]) EnableWindow(g_hBtn[5], busy);
    /* 停止按钮的第二行随任务类型变化：升级病毒库时是"中止升级"，其余是"中止扫描" */
    if (g_hBtn[5])
    {
        const wchar_t* stopText = (busy && g_scan.mode == 5)
            ? LS(L"停止（中止升级）", L"Stop (Abort update)")
            : LS(L"停止（中止扫描）", L"Stop (Abort scan)");
        SetWindowTextW(g_hBtn[5], stopText);
        InvalidateRect(g_hBtn[5], NULL, FALSE);
    }
    /* 任务开始/结束时"停止"行的悬停资格随之变化：光标正停在该行上时立刻补/收效果 */
    if (g_hMain) { HoverForceRescan(); UpdateHoverByCursor(); }
    if (g_hBig) EnableWindow(g_hBig, !busy);
    if (g_hProgress)
    {
        /* 绿色进度条不再出现：任务进行中改用右下角插画屏幕上的旋转放大镜 */
        ShowWindow(g_hProgress, SW_HIDE);
        SendMessageW(g_hProgress, PBM_SETMARQUEE, 0, (LPARAM)30);
    }

    if (g_hMain)
    {
        /* 查杀中：屏幕上绕圈的公转放大镜；
           升级病毒库（mode 5）：同一块屏幕上浮三个由大到小的向上箭头 */
        bool spinWanted = busy && g_scan.running && g_scan.mode != 5;
        bool updWanted  = busy && g_scan.running && g_scan.mode == 5;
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

    HMENU m = GetMenu(g_hMain);
    if (m)
    {
        UINT f1 = MF_BYCOMMAND | (busy ? MF_GRAYED : MF_ENABLED);
        UINT f2 = MF_BYCOMMAND | (busy ? MF_ENABLED : MF_GRAYED);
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
void ClearThreats()
{
    if (g_hList) SendMessageW(g_hList, LVM_DELETEALLITEMS, 0, 0);
}

int GetThreatRowCount()
{
    if (!g_hList) return 0;
    return (int)SendMessageW(g_hList, LVM_GETITEMCOUNT, 0, 0);
}

static void SetColumnWidths()
{
    if (!g_hList) return;
    RECT rc;
    GetClientRect(g_hList, &rc);
    int w = rc.right - rc.left;
    SendMessageW(g_hList, LVM_SETCOLUMNWIDTH, 0, (LPARAM)(int)(w * 0.44));
    SendMessageW(g_hList, LVM_SETCOLUMNWIDTH, 1, (LPARAM)(int)(w * 0.26));
    SendMessageW(g_hList, LVM_SETCOLUMNWIDTH, 2, (LPARAM)(int)(w * 0.14));
    SendMessageW(g_hList, LVM_SETCOLUMNWIDTH, 3, (LPARAM)(w - (int)(w * 0.84) - S(4)));
}

void AddThreatRow(const ThreatItem& t)
{
    if (!g_hList) return;
    LVITEMW it;
    ZeroMemory(&it, sizeof(it));
    it.mask = LVIF_TEXT;
    it.iItem = GetThreatRowCount();
    it.iSubItem = 0;
    it.pszText = (LPWSTR)t.file.c_str();
    int row = (int)SendMessageW(g_hList, LVM_INSERTITEMW, 0, (LPARAM)&it);
    ListView_SetItemText(g_hList, row, 1, (LPWSTR)t.name.c_str());
    std::wstring src = t.src.empty() ? std::wstring(LS(L"扫描", L"Scan")) : t.src;
    ListView_SetItemText(g_hList, row, 2, (LPWSTR)src.c_str());
    ListView_SetItemText(g_hList, row, 3, (LPWSTR)LS(L"待处理", L"Pending"));
    SendMessageW(g_hList, LVM_ENSUREVISIBLE, (WPARAM)row, FALSE);
}

void UpdateThreatAction(int row, const std::wstring& action)
{
    if (!g_hList) return;
    ListView_SetItemText(g_hList, row, 3, (LPWSTR)action.c_str());
}

/* 6.5：静默启动期间实时监控已经抓到的威胁只进了 g_threats，没有列表可写；
   主界面一建好就把它们按原顺序补进查杀列表（来源列仍然是"实时监控"）。 */
static void RebuildThreatList()
{
    if (!g_hList) return;
    SendMessageW(g_hList, LVM_DELETEALLITEMS, 0, 0);
    size_t i;
    for (i = 0; i < g_threats.size(); i++)
    {
        g_threats[i].row = (int)i;
        AddThreatRow(g_threats[i]);
        if (!g_threats[i].action.empty())
            ListView_SetItemText(g_hList, (int)i, 3, (LPWSTR)g_threats[i].action.c_str());
    }
}

/* 处理单条威胁：1 = 隔离，2 = 删除 */
static void ApplyOneThreat(HWND h, int row, int act)
{
    if (row < 0 || row >= (int)g_threats.size()) return;
    std::wstring f = g_threats[row].file;
    std::wstring out;
    if (act == 1)
    {
        std::wstring err;
        if (QuarantineFile(f, g_threats[row].name, err)) out = LS(L"已隔离", L"Quarantined");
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

    g_threats[row].action = out;
    UpdateThreatAction(row, out);
    LogLine(LS(L"[处理] ", L"[Action] ") +
            (g_threats[row].src.empty() ? std::wstring(LS(L"扫描 ", L"Scan ")) : (g_threats[row].src + L" ")) +
            f + L" -> " + out);
    if (g_hStatus) SetStatusPart(1, LSW(L"已完成 ", L"Done: ") + out);
    InvalidateRect(h, NULL, FALSE);
    TrayApplyState(false);      /* 7.3：处置完一条，若已无待处理项就回到绿色 */
}

/* 点清单某一条 -> 弹出该文件的处理对话框（隔离 / 删除 / 忽略 / 排除此文件） */
static void ShowThreatDialogForRow(HWND h, int row)
{
    if (row < 0 || row >= (int)g_threats.size()) return;
    std::wstring body = LS(L"威胁名称：", L"Threat: ") + g_threats[row].name +
                        LS(L"\n特征家族：", L"\nFamily: ") + ThreatFamily(g_threats[row].name) +
                        LS(L"\n病毒类型：", L"\nType: ") + ThreatKindCn(g_threats[row].name) +
                        LS(L"\n发现来源：", L"\nSource: ") +
                        (g_threats[row].src.empty() ? std::wstring(LS(L"扫描", L"Scan")) : g_threats[row].src) +
                        LS(L"\n\n文件路径：", L"\n\nFile: ") + g_threats[row].file +
                        LS(L"\n\n当前状态：", L"\n\nStatus: ") +
                        (g_threats[row].action.empty() ? LSW(L"待处理", L"Pending")
                                                       : g_threats[row].action);
    int act = AskThreatAction(h, body);
    if (act == 1 || act == 2 || act == 3) ApplyOneThreat(h, row, act);
}

/* ==================================================================
   菜单
   ================================================================== */
static void BuildMenu(HWND h)
{
    HMENU mb = CreateMenu();

    HMENU mFile = CreatePopupMenu();
    AppendMenuW(mFile, MF_STRING, IDM_SCAN_FILE, LS(L"扫描文件(&F)…\tCtrl+O", L"&Scan File...\tCtrl+O"));
    AppendMenuW(mFile, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mFile, MF_STRING, IDM_EXIT, LS(L"退出(&X)", L"E&xit"));
    AppendMenuW(mb, MF_POPUP | MF_STRING, (UINT_PTR)mFile, LS(L"文件(&F)", L"&File"));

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

    HMENU mQ = CreatePopupMenu();
    AppendMenuW(mQ, MF_STRING, IDM_QUAR_OPEN, LS(L"打开隔离区(&Q)…", L"&Open Quarantine..."));
    AppendMenuW(mQ, MF_STRING, IDM_QUAR_CLEAR, LS(L"清空隔离区", L"&Clear Quarantine"));
    AppendMenuW(mb, MF_POPUP | MF_STRING, (UINT_PTR)mQ, LS(L"隔离区(&Q)", L"&Quarantine"));

    HMENU mTool = CreatePopupMenu();
    AppendMenuW(mTool, MF_STRING, IDM_ENGINE_MGR, LS(L"引擎管理器(&E)…", L"&Engine manager..."));
    AppendMenuW(mTool, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mTool, MF_STRING, IDM_TOOL_SETTINGS, LS(L"选项设置(&O)…", L"&Options..."));
    AppendMenuW(mTool, MF_STRING, IDM_TOOL_OPENLOG, LS(L"打开日志目录", L"Open log folder"));
    AppendMenuW(mTool, MF_STRING, IDM_TOOL_CLEARLOG, LS(L"清空日志窗口", L"Clear log window"));
    AppendMenuW(mb, MF_POPUP | MF_STRING, (UINT_PTR)mTool, LS(L"工具(&T)", L"&Tools"));

    HMENU mHelp = CreatePopupMenu();
    AppendMenuW(mHelp, MF_STRING, IDM_HELP_ABOUT, LS(L"关于(&A)", L"&About"));
    AppendMenuW(mb, MF_POPUP | MF_STRING, (UINT_PTR)mHelp, LS(L"帮助(&H)", L"&Help"));

    SetMenu(h, mb);
    g_hMenuBar = mb;
    if (g_uiBmp) SetMenu(h, NULL);
}

/* 底图模式：自绘菜单条点击后弹出对应下拉菜单 */
static void PopupMenuAt(HWND h, int idx, int cx, int cy)
{
    if (!g_hMenuBar || idx < 0 || idx > 5) return;
    HMENU sub = GetSubMenu(g_hMenuBar, idx);
    if (!sub) return;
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
static HWND g_trayHwnd = NULL;
static int  g_trayState = -1;            /* 0=原色 1=绿 2=红 */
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
    return n;
}

static int TrayCalcState()
{
    /* 截图/联调用：CLAMV_TRAY_FORCE=0|1|2 直接指定状态 */
    wchar_t fb[8];
    DWORD fn = GetEnvironmentVariableW(L"CLAMV_TRAY_FORCE", fb, 8);
    if (fn > 0 && fn < 8) return (int)wcstol(fb, NULL, 10);

    if (!RtIsActive())
    {
        /* 用户把实时防护打开了，但 clamd 载库要十几秒 —— 这段"启动中"按已开启算绿色，
           否则点了开启图标不动，看着就像没生效；真起不来（收到启动失败）才回蓝 */
        if (g_cfg.rtEnabled && !g_trayRtfail) return 1;
        return 0;
    }
    if (TrayPendingThreats() > 0) return 2;           /* 还有没处理的 → 红 */
    if (g_trayAlertUntil && (long)(GetTickCount() - g_trayAlertUntil) < 0) return 2;
    return 1;                                         /* 正常防护 → 绿 */
}

static HICON TrayIconForState(int st)
{
    if (st == 1 && g_hIconOn)    return g_hIconOn;
    if (st == 2 && g_hIconAlert) return g_hIconAlert;
    return g_hIconSmall;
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
    return tip;
}

static void TrayApplyState(bool force)
{
    int st = TrayCalcState();
    if (!force && st == g_trayState) return;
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
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

/* 实时防护命中：立刻转红，自动处置的情况下也保持 3 分钟，避免一闪而过 */
static void TrayNotifyThreat()
{
    g_trayAlertUntil = GetTickCount() + 180000;
    TrayApplyState(false);
}

static HDC     g_preDC = NULL;static HBITMAP g_preBmp = NULL;
static int     g_preW = 0, g_preH = 0;

static void PrewarmUI(HWND h);   /* 先声明：唤出前先把完整首帧画出 */
static void RepaintAll(HWND h);  /* 先声明：唤出后统一做"整窗真重绘" */
static void FlushLogRing(HWND h);/* 先声明：把静默期攒下的日志灌进日志框 */
static void RebuildThreatList(); /* 先声明：把静默期攒下的威胁条目补进列表 */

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

    /* 首帧预热：底图 + 全部子控件（文字/表头/状态栏）一次合成 */
    if (g_uiBmp && !g_preDC) PrewarmUI(h);
    ShowWindow(h, SW_SHOW);
    ShowWindow(h, SW_RESTORE);
    SetForegroundWindow(h);
    g_shownTick = GetTickCount();
    HoverForceRescan();      /* 窗口刚显示：控件矩形重新问一遍 */
    /* 唤出就是"真重绘"的时刻：父窗与全部子控件一起作废重画，快照不完整也会被纠正 */
    RepaintAll(h);
    /* 一次性自愈：900ms 后再整窗校一次，补偿首帧快照可能的缺项 */
    SetTimer(h, 13, 900, NULL);
    LogLine(LS(L"[启动] 显示主界面（按需创建 + 整窗重绘）", L"[Startup] main window created on demand and fully repainted"));
    /* 若还没有库信息，补探一次 */
    if (g_scan.engine.empty()) RefreshVersionInfoAsync();
}

/* ------------------------------------------------------------------ */
static BOOL CALLBACK InvalidateChildProc(HWND c, LPARAM lp)
{
    (void)lp;
    InvalidateRect(c, NULL, TRUE);
    return TRUE;
}

/* 强制整窗真重绘：父窗 + 全部子控件一起作废，再同步刷出来。
   首帧快照只要有一处不对（尺寸不符、子控件当时还没就位），这一步都会纠正，
   不会留下"窗口在、字没有"的僵死画面。 */
static void RepaintAll(HWND h)
{
    if (!h || !IsWindow(h)) return;
    InvalidateRect(h, NULL, TRUE);
    EnumChildWindows(h, InvalidateChildProc, 0);
    RedrawWindow(h, NULL, NULL,
        RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
}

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

static void UpdateHoverByCursor(){
    POINT pt;
    pt.x = 0; pt.y = 0;
    if (!GetCursorPos(&pt)) return;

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

static void NtPaint(HWND h)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);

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

    if (g_ntWarn) DrawWarnIcon(hdc, S(16), S(13), S(26));
    else          DrawShieldSmooth(hdc, S(16), S(12), S(28));

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));
    RECT tr;
    tr.left = S(54); tr.right = rc.right - S(44); tr.top = 0; tr.bottom = S(52);
    HGDIOBJ of = SelectObject(hdc, g_fBold);
    DrawTextW(hdc, g_ntTitle.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* 关闭按钮 × */
    SelectObject(hdc, g_fUI);
    SetTextColor(hdc, RGB(226, 238, 252));
    DrawTextW(hdc, L"×", -1, &g_ntCloseRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* 正文面板 */
    RECT panel;
    panel.left = S(14); panel.right = rc.right - S(14);
    panel.top = S(62); panel.bottom = rc.bottom - S(56);
    DrawPanel(hdc, panel);

    SetTextColor(hdc, RGB(34, 56, 88));
    SelectObject(hdc, g_fUI);
    RECT body = g_ntTextRect;
    DrawTextW(hdc, g_ntBody.c_str(), -1, &body, DT_LEFT | DT_TOP | DT_WORDBREAK);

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
    EndPaint(h, &ps);
}

static LRESULT CALLBACK NoticeProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
        NtPaint(h);
        return 0;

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
    g_ntTitle = title ? title : LS(L"提示", L"Notice");
    g_ntBody = body;
    g_ntWarn = warn;
    g_ntBtnN = (labelN < 1) ? 1 : (labelN > 4 ? 4 : labelN);
    for (int i = 0; i < g_ntBtnN; i++) g_ntBtnT[i] = labels[i] ? labels[i] : LS(L"确定", L"OK");
    g_ntPrimary = (primary >= 0 && primary < g_ntBtnN) ? primary : 0;
    g_ntEscIdx = (escIdx >= 0 && escIdx < g_ntBtnN) ? escIdx : 0;
    g_ntHover = -1;
    g_ntResult = g_ntEscIdx;

    /* 先量正文高度，决定窗口大小 */
    int W = S(600);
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
    int txtTop = S(62) + S(16);
    int H = txtTop + textH + S(22) + S(56);
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    if (H > wa.bottom - wa.top - S(40)) H = wa.bottom - wa.top - S(40);

    static bool clsDone = false;
    if (!clsDone)
    {
        WNDCLASSEXW wc;
        ZeroMemory(&wc, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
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
    return g_ntResult;
}

void ShowNotice(HWND owner, const wchar_t* title, const std::wstring& body, bool warn)
{
    const wchar_t* labels[1] = { LS(L"确定", L"OK") };
    ShowNoticeEx(owner, title, body, warn, labels, 1, 0, 0);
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
                 const wchar_t* okLabel, const wchar_t* cancelLabel)
{
    const wchar_t* labels[2] = { cancelLabel ? cancelLabel : LS(L"取消", L"Cancel"),
                                 okLabel ? okLabel : LS(L"确定", L"OK") };
    int r = ShowNoticeEx(owner, title, body, false, labels, 2, 1, 0);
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

static const wchar_t* kMenuText[6] = { L"文件", L"扫描", L"更新", L"隔离区", L"工具", L"帮助" };
static const wchar_t* kMenuTextEn[6] = { L"File", L"Scan", L"Update", L"Quarantine", L"Tools", L"Help" };
static const wchar_t* MT(int i) { return (g_lang == LANG_EN) ? kMenuTextEn[i] : kMenuText[i]; }
static int g_menuHitL[6] = { 0,0,0,0,0,0 };
static int g_menuHitR[6] = { 0,0,0,0,0,0 };
static int g_menuHot = -1;   /* 悬停中的菜单项下标，-1 = 没有 */

/* 右侧插画里那枚圆形徽章（底图原本画的绿对勾）：合并成「开机自动启动 + 实时防护」的
   双开关。两个都开 = 绿对勾；只要有一个没开 = 红叉（细节看悬停提示）。
   点一下两个一起翻：没全开就全开，全开就全关。悬停时左侧浮出三行提示。 */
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

    /* 悬停提示：徽章同时管两个开关，所以分三行——状态两行 + 点击后果一行 */
    const wchar_t* l1 = g_cfg.autoStart
        ? LS(L"开机自启：已开启", L"Start with Windows: ON")
        : LS(L"开机自启：已关闭", L"Start with Windows: OFF");
    const wchar_t* l2 = g_cfg.rtEnabled
        ? LS(L"实时防护：已开启", L"Real-time protection: ON")
        : LS(L"实时防护：已关闭", L"Real-time protection: OFF");
    const wchar_t* l3 = BadgeAllOn()
        ? LS(L"点击：两个都关闭", L"Click: turn both OFF")
        : LS(L"点击：两个都开启", L"Click: turn both ON");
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
    for (i = 0; i < 6; i++)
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
        if (g_scan.running) prot = LS(L"正在扫描", L"Scanning");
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
        UITextPx(hdc, st, DK(150), DKY(1126), W - DK(150), DKY(1222),
                 DK(26), RGB(44, 92, 148), false, DT_LEFT);
    }

    /* 右下角插画上的徽章：开机自动启动开关 */
    DrawAutoBadge(hdc);
}

/* 启动预热：在窗口还没显示的时候，把首帧要画的全部内容先画进内存双缓冲，
   再复制一份"首帧快照"。这样底图缩放、字体度量、文字排版这些一次性开销都发生在
   用户看不见的时候，窗口第一次出现就是完整画面，不会再出现底图先出、文字表格后补的分段刷新。
   WinMain 在 ShowWindow 之前调用；首帧 WM_PAINT 直接用快照贴图。 */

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

    /* 关键一步：把子控件（扫描项、标签页、查杀清单、日志框、大按钮）一起画进
       "同一张"快照。WM_PRINT 会让系统按各控件的位置和大小，逐个调用它们的
       WM_PRINTCLIENT / 自绘流程，owner-draw 按钮的标题与说明文字也就一起上来了。
       这样首帧贴出去的就是完整画面：文字、图标、表格全在，而不是先出一整张
       空底图、再等子控件一个个把字补上去。 */
    SendMessageW(h, WM_PRINT, (WPARAM)dc,
                 PRF_CLIENT | PRF_CHILDREN | PRF_ERASEBKGND);

    g_preDC = dc;
    g_preBmp = bmp;
    g_preW = W;
    g_preH = H;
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
    if (rgn && !SetWindowRgn(h, rgn, TRUE)) DeleteObject(rgn);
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

    /* 顶部三个标签热区，压在底图的标签形状上 */
    {
        const int tx[3] = { 76, 347, 645 };
        const int tw[3] = { 271, 284, 284 };
        int i;
        for (i = 0; i < 3; i++)
            MoveWindow(g_hTab[i], DK(tx[i]), DKY(334), DK(tw[i]), DKY(90), TRUE);
    }

    /* 四个扫描目标：两行两列，与底图左列四个图标对齐。
       热区比底图行大一圈（上行顶 429、下行顶 535；第一列左 134、第三列左 863）：
       悬停时图标放大 1.1 倍需要这点余量，否则放大后的图标会被控件自身裁出平边。
       文字位置由 DrawRowButton 内的 ROW_TEXT_DY / ROW_TEXT_DX 补回，与底图行完全对齐。 */
    MoveWindow(g_hBtn[1], DK(124), DKY(435), DK(376), DKY(127), TRUE);  /* 我的电脑 */
    MoveWindow(g_hBtn[0], DK(124), DKY(541), DK(376), DKY(133), TRUE);  /* 我的文档 */
    MoveWindow(g_hBtn[3], DK(505), DKY(435), DK(360), DKY(127), TRUE);  /* 我的内存 */
    MoveWindow(g_hBtn[2], DK(505), DKY(541), DK(360), DKY(133), TRUE);  /* 自定义扫描 */

    /* 大按钮：文字贴在底图玻璃按钮上 */
    MoveWindow(g_hBig, DK(1248), DKY(490), DK(548), DKY(166), TRUE);

    /* 白面板下部：子页签 + 复选框 + 列表 + 底部功能按钮 */
    {
        MoveWindow(g_hSubTab[0], DK(62), DKY(700), DK(160), DKY(44), TRUE);
        MoveWindow(g_hSubTab[1], DK(230), DKY(700), DK(160), DKY(44), TRUE);

        int cx = DK(62);
        int cy = DKY(752);
        int cw = DK(1180);
        int ch = DKY(336);
        if (ch < DK(80)) ch = DK(80);
        MoveWindow(g_hList, cx, cy, cw, ch, TRUE);
        MoveWindow(g_hLog, cx, cy, cw, ch, TRUE);
        ShowWindow(g_hList, g_subSel == 0 ? SW_SHOW : SW_HIDE);
        ShowWindow(g_hLog, g_subSel == 1 ? SW_SHOW : SW_HIDE);
        /* 刚显示出来的控件必须自己重画一遍，否则那块会一直留着底图像素 */
        {
            HWND shown = (g_subSel == 0) ? g_hList : g_hLog;
            InvalidateRect(shown, NULL, TRUE);
            UpdateWindow(shown);
        }

        MoveWindow(g_hBtn[4], DK(852), DKY(435), DK(378), DKY(127), TRUE);  /* 在线升级 */
        MoveWindow(g_hBtn[5], DK(852), DKY(541), DK(378), DKY(133), TRUE);  /* 停止 */

        MoveWindow(g_hProgress, cx, DKY(1092), cw, DKY(8), TRUE);   /* 与查杀结果列表等宽 */
    }

    g_cardRect = g_p1 = g_p2 = g_p3;
    g_p1.left = DK(44); g_p1.right = W - DK(44);
    g_p1.top = DKY(400); g_p1.bottom = DKY(1105);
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

    /* ---- 标签条：3 个标签 ---- */
    int tabW = S(112);
    int tabY = hdrH + S(2);
    int ti;
    for (ti = 0; ti < 3; ti++)
        MoveWindow(g_hTab[ti], m + S(6) + ti * (tabW + S(2)), tabY, tabW, tabH - S(2), TRUE);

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
        MoveWindow(g_hSubTab[1], stX + stW + S(2), stY, stW, stH, TRUE);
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
        ShowWindow(g_hList, g_subSel == 0 ? SW_SHOW : SW_HIDE);
        ShowWindow(g_hLog, g_subSel == 1 ? SW_SHOW : SW_HIDE);
        /* 刚显示出来的控件必须自己重画一遍，否则那块会一直留着底图像素 */
        {
            HWND shown = (g_subSel == 0) ? g_hList : g_hLog;
            InvalidateRect(shown, NULL, TRUE);
            UpdateWindow(shown);
        }
    }

    g_cardRect = g_p1;
    SetColumnWidths();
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

    /* 开机自动启动：不再放复选框，改成点右下角插画里的徽章（见 DrawAutoBadge） */

    /* 顶部标签页 */
    const wchar_t* tabText[3] = {
        LS(L"安全中心", L"Security Center"),
        LS(L"升级配置", L"Update settings"),
        LS(L"隔离区", L"Quarantine")
    };
    for (i = 0; i < 3; i++) g_hTab[i] = MkButton(h, tabText[i], IDC_TAB_MAIN + i);

    /* 面板内的两个子页签 */
    g_hSubTab[0] = MkButton(h, LS(L"查杀结果", L"Results"), IDC_SUBTAB_LIST);
    g_hSubTab[1] = MkButton(h, LS(L"运行日志", L"Scan Log"), IDC_SUBTAB_LOG);

    /* 面板二、三的标题由自绘完成（不建静态控件） */

    g_hProgress = CreateWindowExW(0, PROGRESS_CLASSW, NULL,
        WS_CHILD | PBS_MARQUEE, 0, 0, 10, 10, h,
        (HMENU)(INT_PTR)IDC_PROGRESS, g_hInst, NULL);

    g_hList = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
        0, 0, 10, 10, h, (HMENU)(INT_PTR)IDC_LIST, g_hInst, NULL);
    SendMessageW(g_hList, WM_SETFONT, (WPARAM)g_fUI, TRUE);
    SendMessageW(g_hList, LVM_SETEXTENDEDLISTVIEWSTYLE,
                 LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES,
                 LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);

    LVCOLUMNW col;
    const wchar_t* heads[4] = {
        LS(L"文件", L"File"),
        LS(L"威胁名称", L"Threat name"),
        LS(L"来源", L"Source"),
        LS(L"处理", L"Action")
    };
    int widths[4] = { 400, 240, 120, 120 };
    for (i = 0; i < 4; i++)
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

    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"",
        WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, h,
        (HMENU)(INT_PTR)IDC_STATUS, g_hInst, NULL);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_fUI, TRUE);
    int parts[3];
    parts[0] = S(160);
    parts[1] = S(360);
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
    if (st.wHour != g_cfg.schedHour || st.wMinute != g_cfg.schedMin) return;
    int today = st.wYear * 10000 + st.wMonth * 100 + st.wDay;
    if (g_lastSchedDate == today) return;
    g_lastSchedDate = today;
    if (g_cfg.schedMode == 1) ScanFull();
    else ScanQuick();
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

    /* 面板内子页签：查杀结果 / 运行日志 */
    if (id == IDC_SUBTAB_LIST || id == IDC_SUBTAB_LOG)
    {
        int idx = (id == IDC_SUBTAB_LOG) ? 1 : 0;
        if (idx != g_subSel)
        {
            g_subSel = idx;
            ShowWindow(g_hList, idx == 0 ? SW_SHOW : SW_HIDE);
            ShowWindow(g_hLog,  idx == 1 ? SW_SHOW : SW_HIDE);
            HoverForceRescan();          /* 控件显隐变了，悬停矩形必须重算 */
            /* 让其立刻自绘，避免被底图覆盖后一直不刷新（运行日志看起来“空白”） */
            {
                HWND shown = (idx == 0) ? g_hList : g_hLog;
                InvalidateRect(shown, NULL, TRUE);
                UpdateWindow(shown);
            }
            InvalidateRect(g_hSubTab[0], NULL, FALSE);
            InvalidateRect(g_hSubTab[1], NULL, FALSE);
            /* 只失效列表所在的那块区域、并且不擦背景，避免整窗重绘时闪一下 */
            {
                RECT lr;
                GetWindowRect(g_hList, &lr);
                MapWindowPoints(NULL, h, (POINT*)&lr, 2);
                InflateRect(&lr, S(6), S(6));
                InvalidateRect(h, &lr, FALSE);
                if (g_hProgress)
                {
                    RECT pr;
                    GetWindowRect(g_hProgress, &pr);
                    MapWindowPoints(NULL, h, (POINT*)&pr, 2);
                    InflateRect(&pr, S(6), S(6));
                    InvalidateRect(h, &pr, FALSE);
                }
            }
        }
        return;
    }

    /* 顶部标签页 */
    if (id >= IDC_TAB_MAIN && id <= IDC_TAB_QUAR)
    {
        int idx = id - IDC_TAB_MAIN;
        int old = g_tabSel;
        g_tabSel = idx;
        HoverForceRescan();
        /* 页签自己会整块重画（底图 + 文字），不需要擦背景，避免闪一下白 */
        InvalidateRect(g_hTab[old], NULL, FALSE);
        InvalidateRect(g_hTab[idx], NULL, FALSE);
        UpdateWindow(g_hTab[idx]);

        int i;
        if (idx == 1) ShowFreshclamDialog(h);        /* 升级配置（freshclam.conf）窗口 */
        else if (idx == 2) ShowQuarantineDialog(h);  /* 隔离区 */
        g_tabSel = 0;
        for (i = 0; i < 3; i++) if (g_hTab[i]) InvalidateRect(g_hTab[i], NULL, FALSE);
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

    case IDM_HELP_ABOUT:   ShowAboutDialog(h); break;

    case IDM_TRAY_SHOW:    ShowMainWindow(); break;
    case IDM_TRAY_SCAN:    ScanQuick(); break;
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
   定时内存巡检（依赖实时防护开启）
   ------------------------------------------------------------------
   自程序启动起，每 N 分钟（默认 60）做一次内存检查。检查前先采样整机
   CPU 利用率，超过阈值（默认 20%）就跳过本轮 —— 用户正在忙的时候不要
   再压一份扫描上去。采样放在后台线程里做，主界面不会被 400ms 的采样卡住。
   ================================================================== */
static LONG g_memCpuBusy = 0;   /* 1 = 已有采样线程在跑，防重入 */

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
    LogFileClose();          /* 退出前把日志缓冲落盘并关句柄 */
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

    /* 先切回「查杀结果」子页签：面板可能正停在「运行日志」上 */
    if (g_subSel != 0 && g_hList && g_hLog)
    {
        g_subSel = 0;
        ShowWindow(g_hList, SW_SHOW);
        ShowWindow(g_hLog, SW_HIDE);
        HoverForceRescan();      /* 控件显隐变了，悬停矩形必须重算 */
        if (g_hSubTab[0]) InvalidateRect(g_hSubTab[0], NULL, FALSE);
        if (g_hSubTab[1]) InvalidateRect(g_hSubTab[1], NULL, FALSE);
    }

    ShowMainWindow();            /* 建窗 + 预热首帧 + 整窗重绘（已存在则只唤出） */
    if (!g_hList) return;
    if (row < 0 || row >= (int)g_threats.size()) return;

    /* 清掉原有选中/焦点，再点中目标行并滚到可见处 */
    LVITEMW it;
    ZeroMemory(&it, sizeof(it));
    it.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
    it.state = 0;
    SendMessageW(g_hList, LVM_SETITEMSTATE, (WPARAM)(INT_PTR)-1, (LPARAM)&it);
    it.state = LVIS_SELECTED | LVIS_FOCUSED;
    SendMessageW(g_hList, LVM_SETITEMSTATE, (WPARAM)row, (LPARAM)&it);
    ListView_EnsureVisible(g_hList, row, FALSE);
    SetFocus(g_hList);

    LogLine(LS(L"[实时] 已从气泡跳转到查杀记录第 ", L"[RT] jumped from balloon to result row ")
            + WInt(row + 1) + LS(L" 行", L""));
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
            for (i = 0; i < 6; i++)
                if (mx >= g_menuHitL[i] && mx <= g_menuHitR[i])
                { PopupMenuAt(h, i, mx, my); return 0; }
        }
        /* 右下角徽章 = 开机自动启动 + 实时防护 双开关（没全开就全开，全开就全关） */
        if (HitBadge(mx, my))
        {
            bool turnOn = !BadgeAllOn();
            g_cfg.autoStart = turnOn;
            ApplyAutoStart(turnOn);
            g_cfg.rtEnabled = turnOn;
            SaveSettings();
            RtRestartAsync();      /* 后台重启实时防护，不卡界面 */
            ArmMemSchedTimer();    /* 实时防护开关变了，内存巡检定时器跟着重排 */
            LogLine(turnOn ? LS(L"[设置] 徽章点击：开机自启与实时防护已开启",
                                L"[Settings] badge: autostart and real-time protection ON")
                           : LS(L"[设置] 徽章点击：开机自启与实时防护已关闭",
                                L"[Settings] badge: autostart and real-time protection OFF"));
            RECT u;
            BadgeDirtyRect(&u);
            InvalidateRect(h, &u, FALSE);
            RefreshInfoPanel();
            return 0;
        }
        break;
    }

    case WM_MOUSEMOVE:
    {
        if (g_uiBmp)
        {
            int mx = (int)(short)LOWORD(lp);
            int my = (int)(short)HIWORD(lp);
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
                    for (i = 0; i < 6; i++)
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
        if (g_uiBmp && LOWORD(lp) == HTCLIENT)
        {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(h, &p);
            if (HitBadge(p.x, p.y))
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
            }
            /* 标题栏最小化 / 关闭按钮的悬停光带（画在父窗口上，不写进底图缓存） */
            DrawCapGlyph(hdc);
        }
        else PaintChrome3(hdc, rcAll.right, rcAll.bottom);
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
        if (nh->idFrom == IDC_LIST && nh->code == NM_RCLICK)
        {
            POINT pt;
            GetCursorPos(&pt);
            HMENU pm = CreatePopupMenu();
            AppendMenuW(pm, MF_STRING, 1, LS(L"隔离选中文件", L"Quarantine selected"));
            AppendMenuW(pm, MF_STRING, 2, LS(L"删除选中文件", L"Delete selected"));
            AppendMenuW(pm, MF_STRING, 3, LS(L"复制文件路径", L"Copy file path"));
            int cmd = (int)TrackPopupMenu(pm, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                          pt.x, pt.y, 0, h, NULL);
            DestroyMenu(pm);
            if (cmd > 0)
            {
                int row = (int)SendMessageW(g_hList, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
                if (row >= 0 && row < (int)g_threats.size())
                {
                    std::wstring f = g_threats[row].file;
                    if (cmd == 1 || cmd == 2)
                    {
                        ApplyOneThreat(h, row, cmd);
                    }
                    else if (cmd == 3)
                    {
                        if (OpenClipboard(h))
                        {
                            EmptyClipboard();
                            size_t sz = (f.size() + 1) * sizeof(wchar_t);
                            HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sz);
                            if (g)
                            {
                                void* dst = GlobalLock(g);
                                memcpy(dst, f.c_str(), sz);
                                GlobalUnlock(g);
                                SetClipboardData(CF_UNICODETEXT, g);
                            }
                            CloseClipboard();
                        }
                    }
                }
            }
            return 0;
        }
        if (nh->idFrom == IDC_LIST && nh->code == NM_CLICK)
        {
            /* 点清单里某一条 -> 弹出该文件的处理对话框（隔离 / 删除 / 忽略） */
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(g_hList, &pt);
            LVHITTESTINFO hti;
            ZeroMemory(&hti, sizeof(hti));
            hti.pt = pt;
            int hit = (int)SendMessageW(g_hList, LVM_SUBITEMHITTEST, 0, (LPARAM)&hti);
            if (hit < 0) hit = (int)SendMessageW(g_hList, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
            if (hit >= 0 && hit < (int)g_threats.size())
                ShowThreatDialogForRow(h, hit);
            return 0;
        }
        if (nh->idFrom == IDC_LIST && nh->code == NM_DBLCLK)
        {
            int row = (int)SendMessageW(g_hList, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
            if (row >= 0 && row < (int)g_threats.size())
            {
                std::wstring dir = DirNameOf(g_threats[row].file);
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
        OnJobFinished((DWORD)wp);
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
            /* 行号以数据模型为准：无界面期间列表还不存在，GetThreatRowCount() 恒为 0 */
            it.row = (int)g_threats.size();
            g_threats.push_back(it);
            AddThreatRow(g_threats[g_threats.size() - 1]);
            LogLine(LS(L"[实时][威胁] ", L"[RT][Threat] ") + ev->name + L"  " + ev->file);
            /* 设置里选了"自动隔离/自动删除"才动手；默认"只提示"，等用户自己点 */
            if (g_cfg.rtAction == 1 || g_cfg.rtAction == 2)
                ApplyOneThreat(h, (int)g_threats.size() - 1, g_cfg.rtAction);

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
        /* 7.3：每秒校正一次托盘图标。实时防护被停掉、威胁处理完、命中保持期满，
           都靠这里回到正确的颜色，不依赖事件是否齐全 */
        if (wp == 1) TrayApplyState(false);
        if (wp == 3)
        {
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
            return 0;
        }
        if (wp == 14)
        {
            /* 调试开关：CLAMV_THREAT_DLG=1 自动弹出处置对话框；CLAMV_EXCL_TEST=1 直接做一次"排除" */
            KillTimer(h, 14);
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
                    ShowThreatDialogForRow(h, 0);
                }
            }
            return 0;
        }
        if (wp == 10)
        {
            /* 调试开关：CLAMV_OPEN_SETTINGS=1 启动后自动打开设置窗口（离屏核对用） */
            KillTimer(h, 10);
            SendMessageW(h, WM_COMMAND, IDM_TOOL_SETTINGS, 0);
        return 0;
    }
    if (wp == 15)
    {
        /* 调试开关：CLAMV_OPEN_QUAR=1 启动后自动打开隔离区（离屏核对用） */
        KillTimer(h, 15);
        SendMessageW(h, WM_COMMAND, IDM_QUAR_OPEN, 0);
            return 0;
        }
        if (wp == 16)
        {
            /* 调试开关：CLAMV_OPEN_CONF=1 启动后自动打开升级配置（离屏核对用） */
            KillTimer(h, 16);
            SendMessageW(h, WM_COMMAND, IDM_UPD_CONF, 0);
            return 0;
        }
        if (wp == 2)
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
            return 0;
        }
        if (wp == 4)
        {
            if (!TabHoverTick()) KillTimer(h, 4);
            return 0;
        }
        if (wp == 1)
        {
            if (g_scan.running)
            {
                SetStatusPart(1, LSW(L"已用时 ", L"Elapsed ") + FormatDuration((GetTickCount() - g_scan.startTick) / 1000));
            }
            CheckScheduled();
        }
        if (wp == 13)
        {
            /* 唤出后的一次性自愈：900ms 再整窗校一次，补偿首帧快照可能的缺项 */
            KillTimer(h, 13);
            RepaintAll(h);
            return 0;
        }
        if (wp == 11)
        {
            /* 启动后的实时防护延时到点（10 秒）：这时界面早已就绪，再把 clamd 拉起来 */
            KillTimer(g_hHost, 11);
            if (g_cfg.rtEnabled && !g_exiting && !RtIsActive())
            {
                LogLine(LS(L"[实时] 启动延时结束，开始拉起实时防护", L"[RT] startup delay elapsed, starting real-time protection"));
                RtRestartAsync();
            }
            return 0;
        }
        if (wp == 12)
        {
            /* 定时内存巡检到点 */
            MemSchedTick(h);
            return 0;
        }
        return 0;

    case WM_CLOSE:
        LogLine(LS(L"[调试] 收到 WM_CLOSE", L"[Debug] WM_CLOSE received"));
        if (!g_exiting && g_cfg.minimizeToTray && g_trayAdded)
        {
            ShowWindow(h, SW_HIDE);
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

    HWND h = CreateWindowExW(g_uiBmp ? WS_EX_APPWINDOW : 0,
        g_clsMain.c_str(), LS(APP_TITLE, APP_TITLE_EN),
        g_uiBmp ? (WS_POPUP | WS_CLIPCHILDREN) : (WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN),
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
    wc.hbrBackground = NULL;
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
        it.row = 0;
        g_threats.push_back(it);
        g_balloonThreat = 0;
        LogLine(L"[调试] 已注入 1 条假的实时命中记录（CLAMV_FAKE_THREAT）");
    }

    /* 只有显式 /main（或 /show）才在启动时把主界面亮出来 */
    if (CmdLineWantsMain()) ShowMainWindow();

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











