/* rtprotect.cpp : 实时防护
   Windows 上 ClamAV 没有内核级 on-access 能力，这里做的是"准实时"：
   1) ReadDirectoryChangesW（异步重叠 IO，一个线程盯全部监视根）发现文件写入；
   2) 等文件大小/时间稳定（写完才扫），去抖、去重；
   3) 用常驻 clamd + clamdscan 单文件扫描（实测 20ms 级，比每次重载库的 clamscan 快 600 倍）；
   4) 命中后把结果 post 给主线程：主界面查杀列表新增一行（来源标"实时监控"）、
      托盘气泡提示、运行日志记录；处置动作交给用户，默认只提示不处理。
   本文件只做"发现"，所有 UI 与处置都在主线程。 */
#include <winsock2.h>
#include <iphlpapi.h>
#include "app.h"
#include "notify.h"
#include <deque>
#include <map>

#define RT_WATCH_MAX     16
#define RT_QUEUE_MAX     512	/* 7.8.2：256→512，批量写入时先兜住一波再丢 */
#define RT_SCAN_THREADS  2	/* 7.8.2：两个消费者。以前单线程，一个慢文件就把整条队列堵住 */
#define RT_BUF_SIZE      (64 * 1024)
#define RT_REPLY_MAX     8192	/* 7.8.2：应答上限 4096→8192，长病毒名不再把尾部 FOUND 截掉 */
#define RT_PROBE_TIMEOUT 30000
#define RT_SCAN_MIN_MS   30000	/* 应答基础预算 */
#define RT_SCAN_MAX_MS   300000	/* 单个文件应答预算上限（5 分钟） */
#define RT_SETTLE_TRIES  8	/* 落盘稳定探测次数（每次间隔 120ms） */
#define RT_DEBOUNCE_MS   1000	/* 同一路径 1 秒内的多次事件合并成一次扫描 */
#define RT_BOOT_JOIN_MS  3000	/* RtStop 等后台启动线程收尾的上限（7.6.7：8s→3s） */
#define RT_MIN_FREE_MB   1500	/* 起 clamd 前的最低可用物理内存（单实例实测约 960MB） */

/* 每个监视目录的上下文改成堆上的独立对象（7.4）：
   以前放在进程全局数组里，RtStop 等不到线程超时后仍然会 clear 缓冲区并复用这个槽位，
   而线程可能还在 ReadDirectoryChangesW 里用这块内存 → 释放后使用。
   现在对象的生命周期只由 RtStop / RtStart 管，线程只读不释放；超时就宁可不回收也不复用。 */
struct RtDir {
    HANDLE h;
    HANDLE th;          /* 该目录自己的监视线程 */
    std::vector<char> buf;
    std::wstring root;
};

/* 注意：这里不能用 volatile LONG —— GCC 3.4.2 的 Interlocked* 原型只接受 LONG*，
   加了 volatile 会编译不过；跨线程读写一律走 Interlocked*（本身带内存屏障） */
static LONG g_rtActive   = 0;   /* 1 = 监视+扫码线程都在跑 */
static LONG g_rtStopping = 0;   /* 8.2.0：1 = 正在收尾（RtStop 中途），期间不算"已开启" */
static LONG g_rtStop     = 0;
static LONG g_rtHits     = 0;
static LONG g_rtEngineOk = 0;   /* 1 = clamd 可用 */

static HANDLE g_rtStopEv  = NULL;
static HANDLE g_rtWorkEv  = NULL;
static HANDLE g_rtWatchTh = NULL;
static HANDLE g_rtScanTh  = NULL;
static HANDLE g_rtScanTh2 = NULL;	/* 7.8.2：第二个消费者线程 */

/* 启动/重启的单飞控制：同一时刻只允许一个后台启动线程。
   7.4：重复请求不再用"再来一遍"的布尔标记（那个标记存在丢请求的窗口：
   在检查完之后、把 busy 清零之前到的请求会被永久丢掉），改成代次计数——
   线程跑完一轮后比较代次是否变化，变了就再跑一轮，请求绝不丢。 */
static HANDLE g_rtBootTh   = NULL;
static DWORD  g_rtBootTid  = 0;
static LONG   g_rtBootBusy = 0;	/* 1 = 已有启动线程在跑 */
static LONG   g_rtReqGen   = 0;	/* 重启请求代次：每次请求 +1 */
static LONG   g_rtStopGen  = 0;	/* 停止代次：RtStop 每调用一次 +1。RtRestart 用它判断
                                   自己刚做完 RtStop 时有没有被别人抢着停了，抢停就别再启动 */
static bool   g_rtStartAfterScan = false;	/* 扫描进行中被推迟的开启请求 */
static bool   g_rtBusyDeferred   = false;	/* 7.6.5：CPU 超过阈值、暂缓加载防护 */

/* 7.6.5：加载实时防护的 CPU 门槛（整机占用，百分比）。
   clamd 启动时要读一遍病毒库，本身就是一份 CPU/磁盘开销；机器已经忙的时候
   再压上去，用户的感受是"开了防护更卡"。超过这个值就先不加载，等空闲再拉。 */
#define RT_CPU_GATE 20

/* 门槛默认 20%，调试开关 CLAMV_RT_CPU_GATE=<0..100> 可覆盖（只读一次）。
   用处：手工回归这条分支时不必真把机器压到 20% 以上。 */
static int RtCpuGate()
{
    static int s_gate = -1;
    if (s_gate < 0)
    {
        s_gate = RT_CPU_GATE;
        wchar_t b[32];
        b[0] = 0;
        DWORD n = GetEnvironmentVariableW(L"CLAMV_RT_CPU_GATE", b, 32);
        if (n > 0 && n < 32)
        {
            int v = _wtoi(b);
            if (v >= 0 && v <= 100) s_gate = v;
        }
    }
    return s_gate;
}

static CRITICAL_SECTION g_rtCs;
static bool   g_rtCsReady = false;
static std::deque<std::wstring> g_rtQ;
static std::map<std::wstring, DWORD> g_rtLastTick;	/* 去抖：path -> 上次入队 tick */
static std::map<std::wstring, DWORD> g_rtLastTickOld;	/* 7.8.2：上一代去抖表（超阈值时换代，不清空） */
static int    g_rtDropped = 0;			/* 队列满被丢弃的次数 */
static RtDir* g_rtDirs[RT_WATCH_MAX];
static int    g_rtDirCount = 0;

static HANDLE g_rtClamd = NULL;           /* 自己起的 clamd 进程（复用的为 NULL） */
static LONG   g_rtClamdForeign = 0;       /* 1 = 3310 上的 clamd 不是本进程拉起来的（遗留的） */
static std::wstring g_rtClamdConf;        /* clamd 配置 */
static bool   g_rtWsa = false;
static int    g_rtPort = 3310;
static std::map<std::wstring, std::wstring> g_rtSeen;     /* path -> size:mtime */
static std::map<std::wstring, std::wstring> g_rtSeenOld;  /* 7.8.2：上一代去重表 */

/* ------------------------------------------------------------------
   7.6.7：实时防护工作线程的"只读配置快照"
   ------------------------------------------------------------------
   以前监视线程 / 扫描线程直接读 g_cfg（std::wstring、std::vector）：
   RtSkipPath 每处理一个文件都要遍历 excludeDirs / excludeFiles，而用户在
   「选项设置」里保存时，SaveSettings 会先 clear() 再 push_back 这几个容器。
   容器一旦重新分配，工作线程手里的引用就是野指针 —— "保存设置时正好有文件
   落盘"就有机会崩，而且极难复现。

   现在改成：
     · UI 线程在"设置保存后""请求启动防护前"调 RtRefreshCfg()，在锁内把
       g_cfg 里实时防护要用的字段整体拷进 s_cfg；
     · 工作线程只在锁内读 s_cfg，不再碰 g_cfg；
     · 锁只在两条极短的临界区里争用（拷贝 / 逐条比对），不进任何 I/O。
   由于重建快照的动作全部发生在 UI 线程（顺序可保证），也就不会出现
   "两条线程同时读 g_cfg 拷贝出一份半新半旧配置"的情况。 */
struct RtCfg
{
    std::wstring logDir, quarantineDir, clamavDir, dbDir, clamscanPath;
    std::vector<std::wstring> excludeDirs, excludeFiles, rtDirs;
    int  maxFileSizeMB;
    bool rtScanArchive;
    bool valid;
    RtCfg() : maxFileSizeMB(100), rtScanArchive(false), valid(false) {}
};

static CRITICAL_SECTION s_cfgCs;
static bool             s_cfgCsReady = false;
static RtCfg            s_cfg;

static void RtCfgEnsure()
{
    if (!s_cfgCsReady)
    {
        static LONG init = 0;
        if (InterlockedCompareExchange(&init, 1, 0) == 0)
        {
            InitializeCriticalSection(&s_cfgCs);
            s_cfgCsReady = true;
        }
        else
        {
            /* 8.2.0：同上，别空转烧 CPU */
    while (!s_cfgCsReady) SwitchToThread();
        }
    }
}

/* 只在 UI 线程调用（设置保存后、请求启动防护前） */
void RtRefreshCfg()
{
    RtCfgEnsure();
    EnterCriticalSection(&s_cfgCs);
    s_cfg.logDir         = g_cfg.logDir;
    s_cfg.quarantineDir  = g_cfg.quarantineDir;
    s_cfg.clamavDir      = g_cfg.clamavDir;
    s_cfg.dbDir          = g_cfg.dbDir;
    s_cfg.clamscanPath   = g_cfg.clamscanPath;
    s_cfg.excludeDirs    = g_cfg.excludeDirs;
    s_cfg.excludeFiles   = g_cfg.excludeFiles;
    s_cfg.rtDirs         = g_cfg.rtDirs;
    s_cfg.maxFileSizeMB  = g_cfg.maxFileSizeMB;
    s_cfg.rtScanArchive  = g_cfg.rtScanArchive;
    s_cfg.valid          = true;
    LeaveCriticalSection(&s_cfgCs);
}

/* ---------------- 调试（CLAMV_RT_DEBUG=1 时把明细写进 logs\rt-debug.log） ---------------- */
static void RtDbg(const std::wstring& s)
{
    static int on = -1;
    if (on < 0) on = (GetEnvironmentVariableW(L"CLAMV_RT_DEBUG", NULL, 0) > 0) ? 1 : 0;
    if (!on) return;
    std::wstring logDir;
    RtCfgEnsure();
    EnterCriticalSection(&s_cfgCs);
    logDir = s_cfg.logDir;
    LeaveCriticalSection(&s_cfgCs);
    if (logDir.empty()) return;
    std::wstring p = JoinPath(logDir, L"rt-debug.log");
    AppendTextFileW(p, NowString(L"%H:%M:%S") + L"  " + s + L"\r\n");
}

/* ---------------- 小工具 ---------------- */

/* 7.8.2：实时防护里"用户应该知道"的事件（引擎不可用、扫描没跑完、目录读不到）
   以前只进 RtDbg（默认关闭），出问题时日志里一个字都没有。这里统一走常规日志，
   并且 60 秒内最多一条，避免大量文件失败时把日志刷爆。 */
static void RtImportantLog(const std::wstring& s)
{
    static DWORD s_last = 0;
    DWORD now = GetTickCount();
    if (s_last && (DWORD)(now - s_last) < 60000) return;
    s_last = now;
    LogLine(s);
}

/* 7.8.2：独占打开探测 —— 写入方还占着文件时必然失败，静态文件一次就能过。
   用来替代以前"连续两次 200ms 大小不变"的固定等待（静态文件白等 200~1600ms）。 */
static bool RtCanOpenExclusive(const std::wstring& path)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, 0, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

/* 7.8.2：扫描失败分成三类。以前只有一句"clamd 没有返回结果"，
   上层看到字符串里有 clamd 就把整个引擎判死（一次大文件超时 = 本次会话防护全停）。
     CONN    连不上/中途断开 → 引擎确实不可用
     TIMEOUT 连上了但预算内没扫完 → 只是这个文件没结论，引擎还好
     OPENERR 文件打不开（写入方还占着）→ 稍后重试
   其余（PROTO:xxx）是协议层异常应答。 */
static bool RtErrIs(const std::wstring& e, const wchar_t* tag)
{
    int n = lstrlenW(tag);
    return (int)e.size() >= n && lstrcmpiW(e.substr(0, n).c_str(), tag) == 0;
}
static std::wstring RtErrText(const std::wstring& e)
{
    size_t p = e.find(L':');
    return (p == std::wstring::npos) ? e : e.substr(p + 1);
}
static bool RtErrConn(const std::wstring& e)    { return RtErrIs(e, L"CONN"); }
static bool RtErrTimeout(const std::wstring& e) { return RtErrIs(e, L"TIMEOUT"); }
static bool RtErrOpen(const std::wstring& e)    { return RtErrIs(e, L"OPENERR"); }
static std::wstring RtLower(const std::wstring& s)
{
    std::wstring t = s;
    for (size_t i = 0; i < t.size(); i++)
        if (t[i] >= L'A' && t[i] <= L'Z') t[i] = (wchar_t)(t[i] + 32);
    return t;
}

static bool RtUnder(const std::wstring& path, const std::wstring& dir)
{
    if (dir.size() < 3) return false;
    std::wstring p = RtLower(path), d = RtLower(dir);
    if (p.size() < d.size()) return false;
    if (p.compare(0, d.size(), d) != 0) return false;
    if (p.size() == d.size()) return true;
    /* 必须是整段目录匹配，避免 C:\Temp 命中 C:\TempX */
    return p[d.size()] == L'\\' || d[d.size() - 1] == L'\\';
}

static bool RtSkipExt(const std::wstring& path)
{
    std::wstring e = RtLower(ExtOf(path));
    static const wchar_t* skip[] = {
        L".tmp", L".temp", L".part", L".partial", L".crdownload", L".download",
        L".!ut", L".opdownload", L".swp", L".lock", L".log", NULL
    };
    for (int i = 0; skip[i]; i++)
        if (e == skip[i]) return true;
    std::wstring name = RtLower(FileNameOf(path));
    if (name.size() >= 2 && name[0] == L'~' && name[1] == L'$') return true;
    return false;
}

/* 自身目录、日志、隔离区、排除目录都不扫，避免自己咬自己的日志。
   7.6.7：只读 s_cfg 快照（锁内比对、锁外记日志），不再碰 g_cfg。 */
static bool RtSkipPath(const std::wstring& path)
{
    RtCfgEnsure();
    int hit = 0;    /* 1=日志 2=隔离区 3=引擎目录 4=病毒库 5=排除目录 6=排除文件 */
    EnterCriticalSection(&s_cfgCs);
    if (s_cfg.valid)
    {
        if (!s_cfg.logDir.empty() && RtUnder(path, s_cfg.logDir)) hit = 1;
        else if (!s_cfg.quarantineDir.empty() && RtUnder(path, s_cfg.quarantineDir)) hit = 2;
        else if (!s_cfg.clamavDir.empty() && RtUnder(path, s_cfg.clamavDir)) hit = 3;
        else if (!s_cfg.dbDir.empty() && RtUnder(path, s_cfg.dbDir)) hit = 4;
        else
        {
            for (size_t i = 0; i < s_cfg.excludeDirs.size(); i++)
                if (RtUnder(path, s_cfg.excludeDirs[i])) { hit = 5; break; }
            if (!hit)
            {
                /* 文件级排除：只认这一条路径（不区分大小写） */
                std::wstring lp = RtLower(path);
                for (size_t i = 0; i < s_cfg.excludeFiles.size(); i++)
                    if (lp == RtLower(s_cfg.excludeFiles[i])) { hit = 6; break; }
            }
        }
    }
    LeaveCriticalSection(&s_cfgCs);

    if (hit == 5) RtDbg(L"EXCL dir skip " + path);
    else if (hit == 6) RtDbg(L"EXCL file skip " + path);
    return hit != 0;
}

static void RtPost(int kind, const std::wstring& a, const std::wstring& b)
{
    if (!g_hUi) return;
    RtEvent* ev = new RtEvent;
    ev->kind = kind;
    ev->file = a;
    ev->name = b;
    if (!PostMessageW(g_hUi, WM_APP_RT, 0, (LPARAM)ev)) delete ev;
}

/* ---------------- 监视目录 ---------------- */
static void RtAddDir(std::vector<std::wstring>& v, const std::wstring& d)
{
    if (d.size() < 3) return;
    if (!DirExistsW(d)) { RtDbg(L"skip missing dir " + d); return; }   /* 7.4：不再静默丢弃 */
    for (size_t i = 0; i < v.size(); i++)
        if (RtLower(v[i]) == RtLower(d)) return;
    v.push_back(d);
}

/* 7.4：默认目录不再用 "%USERPROFILE%\Desktop" 这种英文硬拼路径。
   桌面被 OneDrive 接管后真实路径是 %USERPROFILE%\OneDrive\Desktop，
   硬拼的三个路径全都打不开，监视列表为空 → 实时防护"开着但什么都不扫"。
   这里先问系统要已知文件夹（SHGetKnownFolderPath），拿不到再按候选路径回退。
   32 位的老头文件里没有这个 API 和 GUID，所以动态取函数 + 自带 GUID。 */
struct CgGuid { DWORD d1; WORD d2, d3; BYTE d4[8]; };

typedef HRESULT (WINAPI *PFN_SHKnownFolder)(const CgGuid*, DWORD, HANDLE, LPWSTR*);
typedef void (WINAPI *PFN_CoTaskMemFree)(LPVOID);

static std::wstring RtKnownFolder(const CgGuid& id)
{
    static PFN_SHKnownFolder pfn = NULL;
    static PFN_CoTaskMemFree pfnFree = NULL;
    static bool tried = false;
    if (!tried)
    {
        tried = true;
        HMODULE sh = LoadLibraryW(L"shell32.dll");
        if (sh) pfn = (PFN_SHKnownFolder)GetProcAddress(sh, "SHGetKnownFolderPath");
        HMODULE ol = LoadLibraryW(L"ole32.dll");
        if (ol) pfnFree = (PFN_CoTaskMemFree)GetProcAddress(ol, "CoTaskMemFree");
    }
    if (!pfn) return std::wstring();
    LPWSTR p = NULL;
    if (FAILED(pfn(&id, 0, NULL, &p)) || !p) return std::wstring();
    std::wstring r = p;
    if (pfnFree) pfnFree(p);
    return r;
}

void RtDefaultDirs(std::vector<std::wstring>& v)
{
    /* FOLDERID_Desktop / FOLDERID_Downloads / FOLDERID_Documents */
    static const CgGuid kDesktop   = { 0xB4BFCC3A, 0xDB2C, 0x424C, { 0xB0, 0x29, 0x7F, 0xE9, 0x9A, 0x87, 0xC6, 0x41 } };
    static const CgGuid kDownloads = { 0x374DE290, 0x123F, 0x4565, { 0x91, 0x64, 0x39, 0xC4, 0x92, 0x5E, 0x46, 0x7B } };
    static const CgGuid kDocuments = { 0xFDD39AD0, 0x238F, 0x46AF, { 0xAD, 0xB4, 0x6C, 0x85, 0x48, 0x03, 0x69, 0xC7 } };

    std::wstring home = GetEnvW(L"USERPROFILE");

    std::wstring desk = RtKnownFolder(kDesktop);
    if (!desk.empty()) RtAddDir(v, desk);
    else if (!home.empty())
    {
        /* 回退：OneDrive 重定向后的位置 + 传统位置都试一遍（不存在的会被 RtAddDir 跳过并记日志） */
        RtAddDir(v, JoinPath(JoinPath(home, L"OneDrive"), L"Desktop"));
        RtAddDir(v, JoinPath(home, L"Desktop"));
    }

    std::wstring down = RtKnownFolder(kDownloads);
    if (!down.empty()) RtAddDir(v, down);
    else if (!home.empty())
    {
        RtAddDir(v, JoinPath(JoinPath(home, L"OneDrive"), L"Downloads"));
        RtAddDir(v, JoinPath(home, L"Downloads"));
    }

    std::wstring docs = RtKnownFolder(kDocuments);
    if (!docs.empty()) RtAddDir(v, docs);
    else if (!home.empty())
    {
        RtAddDir(v, JoinPath(JoinPath(home, L"OneDrive"), L"Documents"));
        RtAddDir(v, JoinPath(home, L"Documents"));
    }

    {
        std::wstring all;
        for (size_t i = 0; i < v.size(); i++) all += (i ? L" | " : L"") + v[i];
        RtDbg(L"RtDefaultDirs -> " + (all.empty() ? std::wstring(L"(空)") : all));
    }
    /* %TEMP% 不再默认递归监视：系统进程往临时目录高频写文件，会把扫描队列打满、
       让 clamd 长时间占着 CPU/磁盘。需要的话由用户在设置里手工添加。 */
}

void RtWatchedDirs(std::vector<std::wstring>& v)
{
    v.clear();
    /* 7.6.7：快照里取"用户配置的监视目录"，读不到就按默认三目录 */
    RtCfgEnsure();
    std::vector<std::wstring> configured;
    EnterCriticalSection(&s_cfgCs);
    if (s_cfg.valid) configured = s_cfg.rtDirs;
    LeaveCriticalSection(&s_cfgCs);

    if (configured.empty()) RtDefaultDirs(v);
    else
        for (size_t i = 0; i < configured.size(); i++) RtAddDir(v, configured[i]);
}

/* ---------------- clamd 托管 ---------------- */
static std::wstring RtClamDir()
{
    RtCfgEnsure();
    std::wstring cs, av;
    EnterCriticalSection(&s_cfgCs);
    cs = s_cfg.clamscanPath;
    av = s_cfg.clamavDir;
    LeaveCriticalSection(&s_cfgCs);
    std::wstring d = DirNameOf(cs);
    if (!d.empty()) return d;
    return av;
}

/* ---------------- clamd 通信（直连 INSTREAM，不用 clamdscan） ----------------
   实测这台机器上 clamdscan 客户端会一进就失败（0.002s、errors:1、不建连接），
   而直接用 clamd 的 TCP 协议（zPING / zINSTREAM）稳定可用，还省掉每个文件
   spawn 一个进程的开销，所以这里自己实现一个极简客户端。 */
static SOCKET RtConnect(DWORD timeoutMs)
{
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;

    DWORD t = timeoutMs;
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&t, sizeof(t));
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&t, sizeof(t));

    sockaddr_in a;
    ZeroMemory(&a, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)g_rtPort);
    a.sin_addr.s_addr = inet_addr("127.0.0.1");

    if (connect(s, (sockaddr*)&a, sizeof(a)) != 0)
    {
        closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

static bool RtSendAll(SOCKET s, const char* p, int n)
{
    while (n > 0)
    {
        int w = send(s, p, n, 0);
        if (w <= 0) return false;
        p += w;
        n -= w;
    }
    return true;
}

/* 读一条应答（clamd 每条命令以 \0 结尾）。
   7.8.2：以前逐字节 recv（一次系统调用读 1 字节），现在一次读 512 字节；
   上限也放大到 8192 —— 以前 4096 截断会把尾部 "FOUND" 切掉，
   命中被当成"格式不对"丢掉。 */
static std::string RtReadReply(SOCKET s)
{
    std::string out;
    char buf[512];
    for (;;)
    {
        int n = recv(s, buf, (int)sizeof(buf), 0);
        if (n <= 0) break;
        for (int i = 0; i < n; i++)
        {
            if (buf[i] == 0) return out;
            out += buf[i];
            if (out.size() >= RT_REPLY_MAX) return out;
        }
    }
    return out;
}

static bool RtPing(DWORD timeoutMs)
{
    SOCKET s = RtConnect(timeoutMs);
    if (s == INVALID_SOCKET) return false;
    bool ok = false;
    if (RtSendAll(s, "zPING\0", 6))
    {
        std::string r = RtReadReply(s);
        ok = (r.find("PONG") != std::string::npos);
    }
    closesocket(s);
    return ok;
}

/* ------------------------------------------------------------------
   7.8.4：给 clamd 发一条命令（\0 结尾），把应答读回来
   实时防护没开着的时候 Winsock 已经 WSACleanup 过，这里临时起一份再用完收掉，
   免得为了发一个 RELOAD 去动全局的 g_rtWsa（那是启动/停止线程的财产）。
   ------------------------------------------------------------------ */
static bool RtClamdCommand(const char* cmd, std::string& reply, DWORD timeoutMs)
{
    reply.clear();
    bool wsaLocal = false;
    if (!g_rtWsa)
    {
        WSADATA wd;
        ZeroMemory(&wd, sizeof(wd));
        if (WSAStartup(MAKEWORD(2, 2), &wd) != 0) return false;
        wsaLocal = true;
    }
    bool ok = false;
    SOCKET s = RtConnect(timeoutMs);
    if (s != INVALID_SOCKET)
    {
        int n = 0;
        while (cmd[n] != 0) n++;
        if (RtSendAll(s, cmd, n + 1))
        {
            reply = RtReadReply(s);
            ok = true;
        }
        closesocket(s);
    }
    if (wsaLocal) WSACleanup();
    return ok;
}

/* 换库之后调它：clamd 收下 RELOAD 后在后台线程重载，
   重载期间照常用旧库应答（实测 INSTREAM 仍是 3~6ms），防护一秒都不停。
   verOut 回填随后问到的 VERSION 串（clamd 还没换完时可能仍是旧版本号，
   这种情况调用方按"已在重载"处理即可）。 */
bool RtReloadDatabase(std::wstring* verOut)
{
    if (verOut) verOut->clear();
    std::string r;
    if (!RtClamdCommand("zRELOAD", r, 2000))
    {
        RtDbg(L"RtReloadDatabase: clamd 不应答，跳过重载");
        return false;
    }
    if (r.find("RELOADING") == std::string::npos)
    {
        RtDbg(L"RtReloadDatabase: 非预期应答 " + AutoWiden(r));
        return false;
    }
    /* 每 250ms 问一次版本，最多问 4 次（1 秒）。问不到新版本号也不算失败：
       clamd 的载库比这慢的时候很常见，库文件已经是新的了。 */
    for (int i = 0; i < 4; i++)
    {
        Sleep(250);
        std::string v;
        if (RtClamdCommand("zVERSION", v, 1200) && !v.empty() && verOut)
            *verOut = AutoWiden(v);
    }
    return true;
}

/* 7.8.5：只问版本，不重载。应答形如
     "ClamAV 1.5.5/28213/Wed Dec 16 14:28:45 2026"
   第二段就是 clamd 此刻内存里在用的库版本号。 */
bool RtClamdDbVersion(std::wstring* verOut)
{
    if (verOut) verOut->clear();
    std::string r;
    if (!RtClamdCommand("zVERSION", r, 1500)) return false;
    size_t a = r.find('/');
    if (a == std::string::npos) return false;
    size_t b = r.find('/', a + 1);
    std::string v = (b == std::string::npos) ? r.substr(a + 1) : r.substr(a + 1, b - a - 1);
    while (!v.empty() && (v[v.size() - 1] == '\r' || v[v.size() - 1] == '\n' ||
                          v[v.size() - 1] == ' ' || v[v.size() - 1] == '\0'))
        v.erase(v.size() - 1);
    if (v.empty()) return false;
    if (verOut) *verOut = AutoWiden(v);
    return true;
}

/* 用 zINSTREAM 扫一个文件：返回 true 表示扫完且拿到结论
   verdict 里是病毒名（未命中则为空）
   7.8.2：
     · buf 由调用线程复用（以前每个文件都新分配 64KB）；
     · 应答超时按文件大小给预算（以前固定 15 秒，压缩包/大安装包必然超时）；
     · 失败原因带 CONN/TIMEOUT/OPENERR/PROTO 前缀，上层据此区分
       "引擎挂了" 和 "这个文件没扫完"。 */
static bool RtScanFile(const std::wstring& path, std::wstring& verdict, std::wstring& err,
                       std::vector<char>& buf)
{
    verdict.clear();
    err.clear();

    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
    {
        /* 写入方可能还占着文件，用 OPENERR: 标记，让上层重试 */
        err = L"OPENERR:" + WInt((int)GetLastError());
        return false;
    }

    /* 先把大小拿到：用它算应答预算（老 SDK 头文件没有 GetFileSizeEx，用 GetFileSize） */
    unsigned __int64 fsz = 0;
    {
        DWORD hi = 0;
        DWORD lo = GetFileSize(f, &hi);
        if (!(lo == INVALID_FILE_SIZE && GetLastError() != 0))
            fsz = ((unsigned __int64)hi << 32) | (unsigned __int64)lo;
    }

    SOCKET s = RtConnect(15000);
    if (s == INVALID_SOCKET)
    {
        CloseHandle(f);
        err = L"CONN:连不上 clamd（127.0.0.1:" + WInt(g_rtPort) + L"）";
        return false;
    }

    bool ok = RtSendAll(s, "zINSTREAM\0", 10);
    if (buf.empty()) buf.resize(RT_BUF_SIZE);
    while (ok)
    {
        DWORD got = 0;
        if (!ReadFile(f, &buf[0], (DWORD)buf.size(), &got, NULL)) { ok = false; break; }
        if (got == 0) break;
        unsigned char len[4];
        len[0] = (unsigned char)((got >> 24) & 0xFF);
        len[1] = (unsigned char)((got >> 16) & 0xFF);
        len[2] = (unsigned char)((got >> 8) & 0xFF);
        len[3] = (unsigned char)(got & 0xFF);
        if (!RtSendAll(s, (const char*)len, 4) || !RtSendAll(s, &buf[0], (int)got)) { ok = false; break; }
    }
    CloseHandle(f);
    if (!ok)
    {
        closesocket(s);
        err = L"CONN:上传文件时与 clamd 断开";
        return false;
    }
    ok = RtSendAll(s, "\0\0\0\0", 4);
    if (!ok)
    {
        closesocket(s);
        err = L"CONN:上传结束时与 clamd 断开";
        return false;
    }

    /* 等结果的预算：30 秒 + 每 10MB 加 5 秒，上限 5 分钟。
       压缩包展开后体积可能远超原文件，所以这里只保证"给足时间"，
       真扫不完也不会把引擎判死，只记一条"未完成扫描"。 */
    DWORD budget = RT_SCAN_MIN_MS + (DWORD)(fsz / (10ULL * 1024ULL * 1024ULL)) * 5000;
    if (budget > RT_SCAN_MAX_MS) budget = RT_SCAN_MAX_MS;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&budget, sizeof(budget));

    std::string reply = RtReadReply(s);
    closesocket(s);
    if (reply.empty())
    {
        err = L"TIMEOUT:clamd 在 " + WInt((int)(budget / 1000)) + L" 秒内没有返回结果";
        return false;
    }

    /* stream: <病毒名> FOUND  /  stream: OK */
    std::string body = reply;
    size_t p = body.find(": ");
    if (p != std::string::npos) body = body.substr(p + 2);
    if (body.size() >= 5 && body.compare(body.size() - 5, 5, "FOUND") == 0)
    {
        std::string nm = body.substr(0, body.size() - 5);
        while (!nm.empty() && (nm[nm.size() - 1] == ' ' || nm[nm.size() - 1] == '\r')) nm.erase(nm.size() - 1);
        verdict = Utf8ToWide(nm);
    }
    else if (body.find("OK") == std::string::npos)
    {
        err = L"PROTO:" + Utf8ToWide(reply);
        return false;
    }
    return true;
}

static void RtWriteConf()
{
    /* 7.0：实时防护配置从 logs\ 挪到 config\（日志目录被误清不该等于配置丢失） */
    std::wstring cfgDir = ConfigDirPath();
    EnsureDirW(cfgDir);
    g_rtClamdConf = JoinPath(cfgDir, L"clamd-rt.conf");

    /* 7.6.7：库目录/是否展开压缩包从快照取，避免与设置保存并发 */
    std::wstring dbDir;
    bool scanArchive = false;
    RtCfgEnsure();
    EnterCriticalSection(&s_cfgCs);
    dbDir = s_cfg.dbDir;
    scanArchive = s_cfg.rtScanArchive;
    LeaveCriticalSection(&s_cfgCs);

    /* clamd 的配置解析器不认 UTF-8 BOM（会把首行读成 "﻿XX" 然后报 Unknown option），
       所以这里一律写成纯 ASCII 无 BOM，注释也用英文 */
    std::string c;
    c += "# ClamAV Guard real-time protection, auto generated, do not edit\r\n";
    /* Windows 版 clamd 只认 TCPSocket，写 TCPServer 会直接报 Unknown option */
    c += "TCPSocket 3310\r\n";
    c += "DatabaseDirectory " + NarrowW(dbDir) + "\r\n";
    /* 7.0：1.5+ 的 clamd 加载签名 CVD 时需要根证书目录，缺了会直接
       "Failed to create a new code-signature verifier ... 系统找不到指定的文件" 然后退出(1)。
       1.4.x 不接受这个键，所以按能力表决定写不写 */
    if (EngineSupports(L"CVDCertsDirectory"))
        c += "CVDCertsDirectory " + NarrowW(CertsDirPath()) + "\r\n";
    c += "MaxThreads 4\r\n";
    /* 压缩包不展开：实时防护只看"这个文件本身"，展开会成倍放大 CPU 与内存占用 */
    /* 压缩包：默认不展开（ScanArchive no）。开启后 clamd 会把 zip/rar/7z 解包再扫，
       CPU 与内存开销成倍增加，由用户在「设置 → 实时防护」里自行决定 */
    c += scanArchive ? "ScanArchive yes\r\n" : "ScanArchive no\r\n";
    c += "StreamMaxLength 100M\r\n";
    c += "MaxScanSize 100M\r\n";
    c += "MaxFileSize 100M\r\n";
    WriteFileBytesAtomic(g_rtClamdConf, c);   /* 7.6.7：写坏半截 clamd 会起不来 */
}

static bool RtClamdEnsure(std::wstring& err)
{
    RtWriteConf();

    if (RtPing(1500))
    {
        /* 已经有 clamd 在 3310 上应答（多半是上次异常退出遗留的）：复用它继续干活，
           但记下"这不是本进程拉起来的"，关掉实时防护时一样要清掉，否则会一直吃 1 GB 内存 */
        g_rtClamdForeign = 1;
        InterlockedExchange(&g_rtEngineOk, 1);
        return true;
    }

    std::wstring clamd = JoinPath(RtClamDir(), L"clamd.exe");
    if (!FileExistsW(clamd))
    {
        err = L"找不到 clamd.exe（实时防护需要它常驻扫描）";
        return false;
    }

    /* 内存闸门：一个 clamd 载库后实测约 960MB 工作集，可用物理内存不够就不拉，
       免得把整机拖进换页/无响应。
       32 位的 Dev-C++ 头文件没有 MEMORYSTATUSEX / GlobalMemoryStatusEx，
       这里自带结构 + 动态取函数（和上面 GetExtendedTcpTable 一样的处理）。 */
    {
        struct CgMemoryStatusEx
        {
            DWORD dwLength;
            DWORD dwMemoryLoad;
            unsigned __int64 ullTotalPhys;
            unsigned __int64 ullAvailPhys;
            unsigned __int64 ullTotalPageFile;
            unsigned __int64 ullAvailPageFile;
            unsigned __int64 ullTotalVirtual;
            unsigned __int64 ullAvailVirtual;
            unsigned __int64 ullAvailExtendedVirtual;
        };
        typedef BOOL (WINAPI *PFN_GlobalMemoryStatusEx)(CgMemoryStatusEx*);
        static PFN_GlobalMemoryStatusEx pfnMem = NULL;
        static bool triedMem = false;
        if (!triedMem)
        {
            triedMem = true;
            HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
            if (!k32) k32 = LoadLibraryW(L"kernel32.dll");
            if (k32) pfnMem = (PFN_GlobalMemoryStatusEx)GetProcAddress(k32, "GlobalMemoryStatusEx");
        }
        if (pfnMem)
        {
            CgMemoryStatusEx ms;
            ZeroMemory(&ms, sizeof(ms));
            ms.dwLength = sizeof(ms);
            if (pfnMem(&ms))
            {
                unsigned __int64 availMB = ms.ullAvailPhys / (1024ULL * 1024ULL);
                if (availMB < (unsigned __int64)RT_MIN_FREE_MB)
                {
                    err = L"可用内存不足（当前 " + WInt((int)availMB) + L" MB，至少需要 " +
                          WInt(RT_MIN_FREE_MB) + L" MB），本次未启动实时防护";
                    return false;
                }
            }
        }
    }

    std::wstring cmd = QuoteArgW(clamd) + L" -c " + QuoteArgW(g_rtClamdConf);
    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    if (!CreateProcessW(NULL, &buf[0], NULL, NULL, FALSE, CREATE_NO_WINDOW,
                        NULL, NULL, &si, &pi))
    {
        err = L"启动 clamd 失败：" + Win32ErrText(GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    g_rtClamd = pi.hProcess;
    InterlockedExchange(&g_rtClamdForeign, 0);   /* 这次是我们自己拉的，句柄在手 */
    AssignToKillJob(g_rtClamd);   /* 本程序一退出（含被强杀）就被系统收掉 */

    /* clamd 首次载入 3.6M 条特征要 10~15 秒，这里最多等 30 秒 */
    DWORD start = GetTickCount();
    for (;;)
    {
        if (InterlockedCompareExchange(&g_rtStop, 0, 0)) { err = L"已取消"; return false; }
        Sleep(700);
        if (RtPing(1000))
        {
            InterlockedExchange(&g_rtEngineOk, 1);
            return true;
        }
        DWORD code = 0;
        if (g_rtClamd && GetExitCodeProcess(g_rtClamd, &code) && code != STILL_ACTIVE)
        {
            CloseHandle(g_rtClamd);
            g_rtClamd = NULL;
            /* 典型情况：3310 端口上有上一个进程遗留的 clamd 先把端口占了，
               我们拉起来的这个抢不到端口就退出了。那就复用它，并标成"非本进程拉起"，
               关实时防护时按端口反查把它一起收掉，不留 1 GB 内存占着。 */
            if (RtPing(1000))
            {
                InterlockedExchange(&g_rtClamdForeign, 1);
                InterlockedExchange(&g_rtEngineOk, 1);
                return true;
            }
            err = L"clamd 启动后立即退出（" + WInt((int)code) + L"），请检查病毒库目录";
            return false;
        }
        if ((DWORD)(GetTickCount() - start) > RT_PROBE_TIMEOUT)
        {
            err = L"clamd 30 秒内没有就绪，请检查病毒库目录与 3310 端口";
            return false;
        }
    }
}

/* 3310 端口上的 clamd 是哪个进程：查 TCP 监听表拿到 PID 后强杀。
   用途只有一个：把"不是本进程拉起来、但是上一次遗留的" clamd 清掉，
   否则关掉实时防护后它会一直驻留（每个约 1 GB 内存）。
   32 位的 Dev-C++ 头文件没有 GetExtendedTcpTable 及 OWNER_PID 结构，
   这里自带结构 + 动态取函数，两套工具链都能用。 */
#ifndef TCP_TABLE_OWNER_PID_LISTENER
#define TCP_TABLE_OWNER_PID_LISTENER 3
#endif

struct CgTcpRowOwnerPid
{
    DWORD dwState;
    DWORD dwLocalAddr;
    DWORD dwLocalPort;
    DWORD dwRemoteAddr;
    DWORD dwRemotePort;
    DWORD dwOwningPid;
};
struct CgTcpTableOwnerPid
{
    DWORD dwNumEntries;
    CgTcpRowOwnerPid table[1];
};
typedef DWORD (WINAPI *PFN_GetExtendedTcpTable)(PVOID, PDWORD, BOOL, ULONG, ULONG, ULONG);

static bool RtKillClamdOnPort(int port)
{
    static PFN_GetExtendedTcpTable pfn = NULL;
    static bool tried = false;
    if (!tried)
    {
        tried = true;
        HMODULE ip = LoadLibraryW(L"iphlpapi.dll");
        if (ip) pfn = (PFN_GetExtendedTcpTable)GetProcAddress(ip, "GetExtendedTcpTable");
    }
    if (!pfn) return false;

    DWORD sz = 0;
    pfn(NULL, &sz, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
    if (sz == 0) return false;
    std::vector<BYTE> buf(sz + 1024);
    if (pfn(&buf[0], &sz, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0) != 0) return false;

    bool killed = false;
    CgTcpTableOwnerPid* tb = (CgTcpTableOwnerPid*)&buf[0];
    for (DWORD i = 0; i < tb->dwNumEntries; i++)
    {
        CgTcpRowOwnerPid* r = &tb->table[i];
        if ((int)ntohs((u_short)(r->dwLocalPort & 0xFFFF)) != port) continue;
        DWORD pid = r->dwOwningPid;
        if (!pid || pid == GetCurrentProcessId()) continue;
        HANDLE p = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
        if (!p) continue;
        if (TerminateProcess(p, 0)) { WaitForSingleObject(p, 3000); killed = true; }
        CloseHandle(p);
    }
    return killed;
}

static void RtClamdStop()
{
    /* 先把全局句柄摘下来再关，避免另一条线程在同一句柄上再 Terminate/Close 一次 */
    HANDLE c = g_rtClamd;
    g_rtClamd = NULL;
    if (c)
    {
        TerminateProcess(c, 0);
        WaitForSingleObject(c, 3000);
        CloseHandle(c);
    }
    /* 复用的遗留 clamd 没有进程句柄，按端口反查 PID 再收掉 */
    if (InterlockedCompareExchange(&g_rtClamdForeign, 1, 1))
    {
        if (RtKillClamdOnPort(g_rtPort))
            RtDbg(L"killed leftover clamd on port " + WInt(g_rtPort));
        InterlockedExchange(&g_rtClamdForeign, 0);
    }
    /* 兜底：不管走哪条路径，只要 3310 上还有 clamd 在应答（句柄丢了、
       自己起的那个抢端口失败、或别的会话遗留），一律按端口反查收掉 */
    if (RtPing(400) && RtKillClamdOnPort(g_rtPort))
        RtDbg(L"killed stray clamd on port " + WInt(g_rtPort));
    InterlockedExchange(&g_rtEngineOk, 0);
}

/* ---------------- 单文件扫描 ---------------- */
/* buf 是调用线程自己的 64KB 复用缓冲（7.8.2：以前每个文件都新分配一次） */
static void RtProcessFile(const std::wstring& path, std::vector<char>& buf)
{
    if (InterlockedCompareExchange(&g_rtStop, 0, 0)) return;
    if (RtSkipPath(path)) return;
    if (RtSkipExt(path)) return;

    unsigned __int64 sz = 0;
    if (!FileSizeW(path, &sz)) return;

    /* 等写入结束（7.8.2）：以前是"连续两次 200ms 大小不变"，静态文件也要白等
       200~1600ms，批量解压/编译时队列直接被拖爆。现在先用"独占打开"探测
       （写入方还占着文件时必然失败），能独占打开就认为已落盘完成 → 静态文件 0 等待；
       确实被占用的文件按 120ms 退避重试，最多 8 次（约 1 秒），到点照样去扫。 */
    for (int i = 0; i < RT_SETTLE_TRIES; i++)
    {
        if (InterlockedCompareExchange(&g_rtStop, 0, 0)) return;
        unsigned __int64 sz2 = 0;
        if (FileSizeW(path, &sz2)) sz = sz2;
        if (sz > 0 && RtCanOpenExclusive(path)) break;
        Sleep(120);
    }
    if (sz == 0) return;
    int maxMb = 0;
    EnterCriticalSection(&s_cfgCs);
    maxMb = s_cfg.maxFileSizeMB;
    LeaveCriticalSection(&s_cfgCs);
    if (maxMb > 0 && sz > (unsigned __int64)maxMb * 1024ULL * 1024ULL)
        return;

    /* 去重：同一路径 + 同样大小 + 同样修改时间只扫一次。
       7.8.2：以前超过 4096 条直接 clear()，清空瞬间"扫过的记忆"全丢，
       同一批文件被重扫，形成周期性 CPU/磁盘尖峰。现在换代：当前表降级成
       上一代只读用于命中判断，再往下一轮才丢弃。 */
    WIN32_FILE_ATTRIBUTE_DATA fa;
    ZeroMemory(&fa, sizeof(fa));
    std::wstring key;
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa))
    {
        key = WInt((int)(sz / 1024)) + L":" +
              WInt((int)(fa.ftLastWriteTime.dwLowDateTime & 0x7FFFFFFF));
        if (g_rtSeen.size() > 4096)
        {
            if (g_rtSeenOld.size() > 16384) g_rtSeenOld.clear();
            g_rtSeenOld.swap(g_rtSeen);          /* O(1)：旧表继续当"上一代"参与比对 */
            g_rtSeen.clear();
        }
        std::map<std::wstring, std::wstring>::iterator it = g_rtSeen.find(path);
        if (it != g_rtSeen.end() && it->second == key) return;
        it = g_rtSeenOld.find(path);
        if (it != g_rtSeenOld.end() && it->second == key) return;
        g_rtSeen[path] = key;
    }

    if (!InterlockedCompareExchange(&g_rtEngineOk, 1, 1))
    {
        /* 引擎确实不通：跳过扫描，但让看门狗（main.cpp）在 60 秒内把它拉回来，
           这里只留一条限流日志，避免每个文件刷一行 */
        RtImportantLog(LS(L"[实时][注意] 防护引擎当前不可用，文件暂未扫描：",
                          L"[RT][note] engine unavailable, file not scanned: ") + path);
        return;
    }

    std::wstring verdict, err;
    bool ok = false;
    for (int attempt = 0; attempt < 4; attempt++)
    {
        if (attempt) Sleep(350);
        ok = RtScanFile(path, verdict, err, buf);
        if (ok) break;
        RtDbg(L"scan try " + WInt(attempt) + L" fail: " + err);
        if (!RtErrOpen(err)) break;   /* 只有"打不开"才值得重试 */
    }
    if (!ok)
    {
        /* 7.8.2：只有连接层失败才算引擎挂了。
           超时（大文件/压缩包没扫完）以前也带 "clamd" 字样，会把整个引擎判死，
           结果一个 200MB 文件就让本次会话的实时防护全线静默失效。 */
        if (RtErrConn(err))
        {
            InterlockedExchange(&g_rtEngineOk, 0);
            RtPost(RT_EV_ERROR, path, RtErrText(err) + L"，实时防护暂停扫描");
            RtImportantLog(LS(L"[实时][错误] 与防护引擎的连接中断：", L"[RT][Error] engine connection lost: ")
                           + RtErrText(err));
        }
        else if (RtErrTimeout(err))
        {
            /* 不是命中，也不是 clean：明确记一条"未完成"，别当没事发生 */
            RtImportantLog(LS(L"[实时][注意] 文件未能在预算内扫完（未计入安全）：",
                              L"[RT][note] scan did not finish in budget: ")
                           + path + L"  " + RtErrText(err));
        }
        else if (!RtErrOpen(err))
        {
            RtImportantLog(LS(L"[实时][注意] 扫描失败：", L"[RT][note] scan failed: ")
                           + path + L"  " + RtErrText(err));
        }
        return;
    }
    if (!verdict.empty())
    {
        RtDbg(L"HIT " + path + L"  " + verdict);
        InterlockedIncrement(&g_rtHits);
        RtPost(RT_EV_HIT, path, verdict);
    }
    else RtDbg(L"clean " + path);
}

/* ---------------- 队列 ---------------- */

/* 7.8.2：队列满时优先保住"更像威胁"的扩展名。以前一律丢最新的，
   批量解压一结束，队列里可能剩一堆 .txt，而被丢掉的恰好是 .exe。 */
static bool RtRiskyExt(const std::wstring& path)
{
    std::wstring e = RtLower(ExtOf(path));
    static const wchar_t* risky[] = {
        L".exe", L".dll", L".scr", L".sys", L".com", L".cpl", L".ocx",
        L".js", L".jse", L".vbs", L".vbe", L".wsf", L".hta", L".ps1",
        L".bat", L".cmd", L".lnk", L".docm", L".xlsm", L".pptm",
        L".jar", L".zip", L".rar", L".7z", L".iso", NULL
    };
    for (int i = 0; risky[i]; i++)
        if (e == risky[i]) return true;
    return false;
}

static void RtEnqueue(const std::wstring& path)
{
    DWORD now = GetTickCount();
    bool  dropLog = false;
    EnterCriticalSection(&g_rtCs);
    /* 去抖：同一路径 1 秒内的多次 ADDED/MODIFIED 只排一次（浏览器、编译器等会
       对同一文件连续触发很多次写事件） */
    std::map<std::wstring, DWORD>::iterator it = g_rtLastTick.find(path);
    if (it != g_rtLastTick.end() && (DWORD)(now - it->second) < RT_DEBOUNCE_MS)
    {
        LeaveCriticalSection(&g_rtCs);
        return;
    }
    /* 7.8.2：超过上限不再 clear()（清空瞬间所有去抖记忆归零，事件风暴重来一遍），
       改成换代：当前表降级成"上一代"，只读参与判断，下一轮才丢 */
    if (g_rtLastTick.size() > 8192)
    {
        if (g_rtLastTickOld.size() > 16384) g_rtLastTickOld.clear();
        g_rtLastTickOld.swap(g_rtLastTick);
        g_rtLastTick.clear();
    }
    it = g_rtLastTickOld.find(path);
    if (it != g_rtLastTickOld.end() && (DWORD)(now - it->second) < RT_DEBOUNCE_MS)
    {
        LeaveCriticalSection(&g_rtCs);
        return;
    }
    g_rtLastTick[path] = now;

    if (g_rtQ.size() < RT_QUEUE_MAX)
    {
        g_rtQ.push_back(path);
    }
    else
    {
        /* 队列满：敏感扩展名进来时，从队尾往前找一条"不敏感"的挤掉（只看最后 64 条），
           其余的仍然丢弃并计数 —— 宁可漏扫也不让内存和 CPU 无限堆积 */
        bool took = false;
        if (RtRiskyExt(path))
        {
            int n = (int)g_rtQ.size();
            int from = (n > 64) ? n - 64 : 0;
            for (int i = n - 1; i >= from; i--)
            {
                if (!RtRiskyExt(g_rtQ[i]))
                {
                    g_rtQ.erase(g_rtQ.begin() + i);
                    g_rtQ.push_back(path);
                    took = true;
                    break;
                }
            }
        }
        if (!took)
        {
            g_rtDropped++;
            if (g_rtDropped % 100 == 1) dropLog = true;
        }
    }
    LeaveCriticalSection(&g_rtCs);
    if (dropLog)
    {
        RtDbg(L"queue full, dropped " + WInt(g_rtDropped));
        LogLine(LSW(L"[实时][注意] 待扫描文件过多，已跳过 ",
                    L"[RT][note] too many pending files, skipped ")
                + WInt(g_rtDropped)
                + LSW(L" 个（系统繁忙时的保护动作，可稍后手工扫描）",
                      L" file(s) while the system was busy"));
    }
    SetEvent(g_rtWorkEv);
}

/* ---------------- 线程 ---------------- */
/* 解析一次 ReadDirectoryChangesW 的结果。
   7.6.7：遍历本身交给 notify.h 的 NotifyWalkBuffer（带完整边界校验、可单测），
   这里只负责把"哪条路径变了"翻译成入队动作。以前是直接按 NextEntryOffset /
   FileNameLength 裸走，遇到截断或畸形缓冲就是越界读。 */
static void RtNotifyVisit(void* ctx, unsigned long action,
                          const wchar_t* name, unsigned long nameChars)
{
    RtDir* d = (RtDir*)ctx;
    if (action != FILE_ACTION_ADDED &&
        action != FILE_ACTION_MODIFIED &&
        action != FILE_ACTION_RENAMED_NEW_NAME) return;
    if (!name || !nameChars) return;

    std::wstring rel(name, nameChars);
    if (!rel.empty() && rel[0] == L'\\') rel.erase(0, 1);
    RtEnqueue(JoinPath(d->root, rel));
}

static void RtParseNotify(RtDir* d, DWORD bytes)
{
    if (!bytes || d->buf.empty()) return;
    unsigned long limit = (unsigned long)bytes;
    if (limit > (unsigned long)d->buf.size()) limit = (unsigned long)d->buf.size();
    NotifyWalkBuffer((const unsigned char*)&d->buf[0], limit, RtNotifyVisit, d);
}

static DWORD WINAPI RtDirThread(LPVOID param)
{
    RtDir* d = (RtDir*)param;
    RtDbg(L"dir thread start " + d->root + L" stop=" + WInt((int)InterlockedCompareExchange(&g_rtStop, 0, 0)) + L" ok=1" +
          L" stop=" + WInt((int)InterlockedCompareExchange(&g_rtStop, 0, 0)));
    for (;;)
    {
        if (InterlockedCompareExchange(&g_rtStop, 0, 0)) break;
        if (!d->h || d->h == INVALID_HANDLE_VALUE) break;
        DWORD bytes = 0;
        BOOL ok = ReadDirectoryChangesW(d->h, &d->buf[0], (DWORD)d->buf.size(), TRUE,
                                        FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE |
                                        FILE_NOTIFY_CHANGE_LAST_WRITE,
                                        &bytes, NULL, NULL);
        DWORD e = GetLastError();
        if (!ok)
        {
            if (InterlockedCompareExchange(&g_rtStop, 0, 0)) break;
            RtDbg(L"watch read fail " + d->root + L" err=" + WInt((int)e));
            /* 目录被删/改名/句柄失效：重开一次再挂上 */
            if (d->h && d->h != INVALID_HANDLE_VALUE) CloseHandle(d->h);
            d->h = CreateFileW(d->root.c_str(), FILE_LIST_DIRECTORY,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
            if (d->h == INVALID_HANDLE_VALUE) { d->h = NULL; Sleep(1000); continue; }
            continue;
        }
        RtDbg(L"wake " + d->root + L" bytes=" + WInt((int)bytes));
        RtParseNotify(d, bytes);
    }
    return 0;
}

static DWORD WINAPI RtScanThread(LPVOID)
{
    /* 7.8.2：每个消费者自带一块 64KB 复用缓冲，不再每个文件新分配 */
    std::vector<char> buf(RT_BUF_SIZE);
    for (;;)
    {
        if (InterlockedCompareExchange(&g_rtStop, 0, 0)) break;
        DWORD w = WaitForSingleObject(g_rtWorkEv, 500);
        if (w != WAIT_OBJECT_0) continue;

        std::wstring path;
        EnterCriticalSection(&g_rtCs);
        if (!g_rtQ.empty())
        {
            path = g_rtQ.front();
            g_rtQ.pop_front();
            if (!g_rtQ.empty()) SetEvent(g_rtWorkEv);   /* 队列还有活，保持信号 */
        }
        LeaveCriticalSection(&g_rtCs);
        if (path.empty()) continue;
        RtProcessFile(path, buf);
    }
    return 0;
}

/* ---------------- 对外接口 ---------------- */
bool RtIsActive()
{
    /* 8.2.0：收尾过程中一律按"未开启"回答。
       以前 g_rtActive 直到 RtStop 中段才清零，这几秒里界面仍显示绿色"已开启"，
       用户点了开启又没反应（RtStart 里看到 active 就直接 return true）。 */
    if (InterlockedCompareExchange(&g_rtStopping, 0, 0)) return false;
    return InterlockedCompareExchange(&g_rtActive, 1, 1) != 0;
}

/* 8.2.0：供界面区分"正在停止"，好显示成过渡态而不是显示成已开启 */
bool RtStopping()
{
    return InterlockedCompareExchange(&g_rtStopping, 0, 0) != 0;
}

bool RtEngineReady()
{
    return InterlockedCompareExchange(&g_rtEngineOk, 1, 1) != 0;
}

/* 7.4：后台启动线程是否在跑。主界面的"迟迟没起来就补一枪"必须先看这个，
   否则正好在载库中途补枪，会把正在正常启动的防护停掉重来（实测冷启动 11 秒就完成，
   而补枪阈值 20 秒，稍有波动就会被误杀一次）。 */
bool RtStarting()
{
    return InterlockedCompareExchange(&g_rtBootBusy, 0, 0) != 0;
}

int RtHitCount()
{
    return (int)InterlockedCompareExchange(&g_rtHits, 0, 0);
}

void RtResetHitCount()
{
    InterlockedExchange(&g_rtHits, 0);
}

bool RtStart()
{
    RtDbg(L"RtStart enter active=" + WInt((int)InterlockedCompareExchange(&g_rtActive, 0, 0)) +
          L" dirCount=" + WInt(g_rtDirCount));
    /* 8.2.0：正在收尾就别抢着起（以前会读到 active=1 直接 return，
       调用方以为起来了，实际随后被 RtStop 拆干净，界面停在"已开启"却没有任何监视）。
       这里等最多 5 秒，等到就正常起，等不到就明确回落，让上层按"未启动"处理。 */
    for (int i = 0; i < 100 && InterlockedCompareExchange(&g_rtStopping, 0, 0); i++)
        Sleep(50);
    if (InterlockedCompareExchange(&g_rtStopping, 0, 0))
    {
        RtDbg(L"RtStart refused: stop still in progress");
        RtPost(RT_EV_ERROR, L"", LS(L"实时防护正在停止，稍后会自动重试",
                                   L"Real-time protection is still stopping; will retry shortly"));
        return false;
    }
    if (RtIsActive()) return true;
    /* 命中策略完全由设置里的 RTAction 决定（默认 0 = 只提示不处理），这里不得强行改写 */
    InterlockedExchange(&g_rtStop, 0);
    InterlockedExchange(&g_rtEngineOk, 0);

    if (!g_rtCsReady) { InitializeCriticalSection(&g_rtCs); g_rtCsReady = true; }
    EnterCriticalSection(&g_rtCs);
    g_rtQ.clear();
    g_rtSeen.clear();
    g_rtLastTick.clear();
    g_rtDropped = 0;
    LeaveCriticalSection(&g_rtCs);

    std::vector<std::wstring> dirs;
    RtWatchedDirs(dirs);
    if (dirs.empty())
    {
        RtPost(RT_EV_ERROR, L"", LS(L"没有可监视的目录，实时防护未启动",
                                   L"No folders to watch, real-time protection is off"));
        return false;
    }

    std::wstring err;
    if (!g_rtWsa)
    {
        WSADATA wd;
        ZeroMemory(&wd, sizeof(wd));
        if (WSAStartup(MAKEWORD(2, 2), &wd) == 0) g_rtWsa = true;
    }
    RtDbg(L"RtStart clamd ensure begin");
    if (!RtClamdEnsure(err))
    {
        RtDbg(L"RtStart clamd ensure FAILED: " + err + L"  stop=" +
              WInt((int)InterlockedCompareExchange(&g_rtStop, 0, 0)));
        /* 启动途中用户已经关掉实时防护（徽章 / 设置里点了关闭）：这不是错误，
           不往运行日志里写红字，免得看起来像防护出故障 */
        if (!InterlockedCompareExchange(&g_rtStop, 0, 0))
            RtPost(RT_EV_ERROR, L"", err);
        return false;
    }

    /* 载库期间用户又关了：立刻收掉刚拉起来的 clamd，不再建线程 */
    if (InterlockedCompareExchange(&g_rtStop, 0, 0))
    {
        RtClamdStop();
        return false;
    }

    g_rtStopEv = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_rtWorkEv = CreateEventW(NULL, FALSE, FALSE, NULL);

    g_rtDirCount = 0;
    for (size_t i = 0; i < dirs.size() && g_rtDirCount < RT_WATCH_MAX; i++)
    {
        HANDLE h = CreateFileW(dirs[i].c_str(), FILE_LIST_DIRECTORY,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               NULL, OPEN_EXISTING,
                               FILE_FLAG_BACKUP_SEMANTICS, NULL);   /* 同步句柄，不用 OVERLAPPED */
        if (h == INVALID_HANDLE_VALUE)
        {
            RtDbg(L"watch open FAILED " + dirs[i] + L" err=" + WInt((int)GetLastError()));
            continue;
        }
        RtDir* d = new RtDir;
        d->h = h;
        d->th = NULL;
        d->root = dirs[i];
        d->buf.resize(RT_BUF_SIZE);
        g_rtDirs[g_rtDirCount] = d;
        g_rtDirCount++;
    }

    if (g_rtDirCount == 0)
    {
        RtPost(RT_EV_ERROR, L"", LS(L"监视目录全部打开失败，实时防护未启动",
                                   L"Cannot open watched folders, real-time protection is off"));
        CloseHandle(g_rtStopEv); g_rtStopEv = NULL;
        CloseHandle(g_rtWorkEv); g_rtWorkEv = NULL;
        return false;
    }

    DWORD tid = 0;
    for (int i = 0; i < g_rtDirCount; i++)
        g_rtDirs[i]->th = CreateThread(NULL, 0, RtDirThread, g_rtDirs[i], 0, &tid);
    g_rtWatchTh = NULL;
    g_rtScanTh  = CreateThread(NULL, 0, RtScanThread, NULL, 0, &tid);
    /* 7.8.2：第二个消费者。单线程时一个 3 秒的压缩包就把整条队列堵住，
       后面的文件只能等，等不到就丢。 */
    g_rtScanTh2 = CreateThread(NULL, 0, RtScanThread, NULL, 0, &tid);
    InterlockedExchange(&g_rtActive, 1);
    RtDbg(L"RtStart OK dirCount=" + WInt(g_rtDirCount));

    RtPost(RT_EV_STARTED, WInt(g_rtDirCount), L"");
    return true;
}

/* 取消挂起的目录监视 IO。CloseHandle 遇到"未完成的同步 ReadDirectoryChangesW"会一直
   阻塞（实测 OneDrive 重定向后的桌面目录能卡死在这里，整个启停链条就断在那一步），
   所以先 CancelIoEx 把挂起的读取消掉，再等线程退出，最后关句柄。 */
typedef BOOL (WINAPI *PFN_CancelIoEx)(HANDLE, LPOVERLAPPED);

static void RtCancelIo(HANDLE h)
{
    static PFN_CancelIoEx pfn = NULL;
    static bool tried = false;
    if (!tried)
    {
        tried = true;
        HMODULE k = GetModuleHandleW(L"kernel32.dll");
        if (k) pfn = (PFN_CancelIoEx)GetProcAddress(k, "CancelIoEx");
    }
    if (pfn) pfn(h, NULL);
    else CancelIo(h);   /* 老系统兜底（只对本线程发起的 IO 有效） */
}

/* 7.6.7：整段收尾共用一个时间预算。
   以前每个等待各自 3~8 秒，最坏叠加起来接近 64 秒（16 个目录线程 ×3s +
   扫描线程 5s + 启动线程 8s + clamd 3s）；调用方一旦是 UI 线程，窗口就是
   "未响应"。现在从进入 RtStop 起算总预算：正常停止 6 秒、退出过程 2.5 秒，
   超预算的线程/句柄直接放弃回收（本来就设计成"宁可不回收，也不挂住进程"）。 */
static DWORD RtRemain(DWORD startTick, DWORD totalMs)
{
    DWORD used = (DWORD)(GetTickCount() - startTick);
    return (used >= totalMs) ? 0 : (totalMs - used);
}

void RtStop()
{
    LONG gen = InterlockedIncrement(&g_rtStopGen);
    DWORD t0 = GetTickCount();
    const bool exiting = AppExiting();
    const DWORD budget = exiting ? 2500 : 6000;
    RtDbg(L"RtStop enter gen=" + WInt((int)gen) + L" active=" +
          WInt((int)InterlockedCompareExchange(&g_rtActive, 0, 0)) +
          L" dirCount=" + WInt(g_rtDirCount));
    InterlockedExchange(&g_rtStopping, 1);   /* 8.2.0：先进"正在停止"，界面立刻变成过渡态 */
    struct StopFlag { ~StopFlag() { InterlockedExchange(&g_rtStopping, 0); } } stopFlag;
    InterlockedExchange(&g_rtStop, 1);   /* 先叫停：启动中的 clamd 等待循环会立即退出 */

    /* 7.4：后台启动线程在跑就等它收尾（否则两边同时关句柄）。
       "自己就是那个线程"必须认准：线程号由线程自己在入口写入，不看创建者传出的值。
       7.6.7：退出过程中不等它——clamd 由守护 Job（KILL_ON_JOB_CLOSE）兜底收掉，
       没必要为了"确认它退出"让用户盯着一个关不掉的窗口。 */
    if (!exiting && InterlockedCompareExchange(&g_rtBootBusy, 0, 0) &&
        g_rtBootTid != GetCurrentThreadId())
    {
        DWORD joinUntil = GetTickCount() + RT_BOOT_JOIN_MS;
        while (InterlockedCompareExchange(&g_rtBootBusy, 0, 0))
        {
            if ((long)(GetTickCount() - joinUntil) >= 0)
            {
                RtDbg(L"RtStop boot join timeout, continue");
                break;
            }
            Sleep(50);
        }
    }

    if (!RtIsActive() && g_rtDirCount == 0 && !g_rtClamd)
    {
        InterlockedExchange(&g_rtStop, 0);
        RtDbg(L"RtStop nothing to do, return");
        return;
    }

    InterlockedExchange(&g_rtActive, 0);
    RtDbg(L"RtStop active cleared, joining threads");
    if (g_rtStopEv) SetEvent(g_rtStopEv);
    if (g_rtWorkEv) SetEvent(g_rtWorkEv);

    /* 句柄先摘下来再关：关完立刻把全局置空，杜绝二次 Close */
    {
        HANDLE th = g_rtWatchTh;
        g_rtWatchTh = NULL;
        if (th) { WaitForSingleObject(th, 3000); CloseHandle(th); }
    }
    {
        HANDLE th = g_rtScanTh;
        g_rtScanTh = NULL;
        if (th) { WaitForSingleObject(th, RtRemain(t0, budget)); CloseHandle(th); }
    }
    /* 7.8.2：第二个消费者同样按剩余预算回收 */
    {
        HANDLE th = g_rtScanTh2;
        g_rtScanTh2 = NULL;
        if (th) { WaitForSingleObject(th, RtRemain(t0, budget)); CloseHandle(th); }
    }

    /* 每个目录一个监视线程，同步阻塞在 ReadDirectoryChangesW 上。
       7.4 顺序改成：先 CancelIoEx 取消挂起的读 → 等线程退出 → 再关句柄。
       以前的"先关句柄再等线程"在 OneDrive 重定向目录上会让 CloseHandle 直接卡死。 */
    for (int i = 0; i < g_rtDirCount; i++)
        if (g_rtDirs[i] && g_rtDirs[i]->h) RtCancelIo(g_rtDirs[i]->h);

    for (int i = 0; i < g_rtDirCount; i++)
    {
        RtDir* d = g_rtDirs[i];
        g_rtDirs[i] = NULL;
        if (!d) continue;
        HANDLE th = d->th;
        d->th = NULL;
        bool gone = true;
        if (th)
        {
            gone = (WaitForSingleObject(th, RtRemain(t0, budget)) == WAIT_OBJECT_0);
            CloseHandle(th);
        }
        if (gone)
        {
            if (d->h) { CloseHandle(d->h); d->h = NULL; }
            delete d;                                        /* 线程已退出，上下文可以收掉 */
        }
        else
        {
            /* 线程还在里面：句柄一关就会阻塞，上下文一收就会被用到。
               两种都不做，宁可漏一个句柄 + 一小块内存，也不能把主线程挂在这儿。 */
            RtDbg(L"dir thread not joined, keep handle+ctx " + d->root);
        }
    }
    g_rtDirCount = 0;

    {
        HANDLE ev = g_rtStopEv;
        g_rtStopEv = NULL;
        if (ev) CloseHandle(ev);
    }
    {
        HANDLE ev = g_rtWorkEv;
        g_rtWorkEv = NULL;
        if (ev) CloseHandle(ev);
    }

    RtDbg(L"RtStop dir threads closed, stop clamd");
    RtClamdStop();
    RtDbg(L"RtStop clamd stopped, done");
    if (g_rtWsa) { WSACleanup(); g_rtWsa = false; }
    InterlockedExchange(&g_rtStop, 0);
}

/* 设置保存后重启：先停再起，起不来就只是没有实时防护，不影响其它功能。
   7.4：停的过程中如果又被别人抢停（用户关防护、切引擎会直接调 RtStop），
   就不再启动，避免"关掉之后又被后台重启回来"。 */
void RtRestart()
{
    LONG s0 = InterlockedCompareExchange(&g_rtStopGen, 0, 0);
    RtStop();
    if (!g_cfg.rtEnabled || EngineSwitchingNow())
    {
        RtDbg(L"RtRestart skip start (disabled or engine switching)");
        return;
    }
    if (InterlockedCompareExchange(&g_rtStopGen, 0, 0) != s0 + 1)
    {
        RtDbg(L"RtRestart skip start (stop taken over by another caller)");
        return;
    }
    RtStart();
}

/* clamd 载库要十几秒，启动/重启都放到后台线程，别把界面卡住。
   单飞：同一时刻只有一个启动线程。7.4 用代次计数合并重复请求——
   以前那个"再来一遍"的布尔标记在"检查完、清零前"会吞掉请求，
   表现为连点之后任务丢了、防护永远停在启动中。 */
static DWORD WINAPI RtBootThread(LPVOID)
{
    g_rtBootTid = GetCurrentThreadId();   /* 权威线程号：RtStop 靠它判断是不是自己 */
    for (;;)
    {
        Sleep(400);                       /* 7.4：连点时先让请求攒一下，把十几次开关合并成一两轮 */
        LONG gen = InterlockedCompareExchange(&g_rtReqGen, 0, 0);
        RtRestart();
        if (InterlockedCompareExchange(&g_rtReqGen, 0, 0) != gen) continue;   /* 期间有新请求 */
        InterlockedExchange(&g_rtBootBusy, 0);
        if (InterlockedCompareExchange(&g_rtReqGen, 0, 0) != gen)
        {
            /* 刚清完 busy 就有请求落进来：抢回 busy 自己接着干，抢不到说明已有新线程接手 */
            if (InterlockedCompareExchange(&g_rtBootBusy, 1, 0) == 0) continue;
        }
        break;
    }

    if (g_hUi) PostMessageW(g_hUi, WM_APP_RT_DONE, 0, 0);

    /* 线程自己关掉自己的句柄 */
    {
        HANDLE self = g_rtBootTh;
        g_rtBootTid = 0;
        g_rtBootTh = NULL;
        if (self) CloseHandle(self);
    }
    return 0;
}

void RtRestartAsync()
{
    if (EngineSwitchingNow())
    {
        RtDbg(L"RtRestartAsync skipped: engine switching");
        return;
    }
    /* 8.2.0：正在收尾时不要把请求丢进启动线程（那边会等 5 秒再放弃，
       白白占一个线程，界面还看不出来）。这里登记成"等扫描/收尾结束后再开"，
       由每秒的 RtKickDeferred 补上。 */
    if (InterlockedCompareExchange(&g_rtStopping, 0, 0))
    {
        g_rtStartAfterScan = true;
        RtDbg(L"RtRestartAsync deferred: stop in progress");
        return;
    }
    /* 7.4：扫描还在跑的时候不要拉 clamd —— 载库 + 并发扫描会把磁盘和 CPU 抢满，
       用户看到的就是"开了防护以后扫描卡住"。登记成"扫描结束后再开"。 */
    if (g_scan.running && !RtIsActive())
    {
        g_rtStartAfterScan = true;
        RtDbg(L"RtRestartAsync deferred: scan running");
        return;
    }

    /* 7.6.5：整机 CPU 超过阈值就别加载实时防护（clamd 载库本身要吃一份 CPU/IO，
       机器已经在忙的时候再压上去，用户的感觉就是"开了防护更卡"）。
       这里只是"暂缓"——每秒的定时器会通过 RtKickDeferred 再问一次，
       CPU 落回阈值以下就自动拉起来。 */
    if (g_cfg.rtEnabled && !RtIsActive())
    {
        int cpu = CpuPercentWindow();
        if (cpu >= 0 && cpu > RtCpuGate())
        {
            if (!g_rtBusyDeferred)
            {
                g_rtBusyDeferred = true;
                LogLine(LSW(L"[实时] CPU ", L"[RT] CPU ") + WInt(cpu) +
                        LSW(L"% 超过 ", L"% above ") + WInt(RtCpuGate()) +
                        LS(L"%，暂缓加载实时防护，空闲后自动拉起",
                           L"%; real-time protection is deferred until the CPU calms down"));
            }
            return;
        }
    }
    g_rtBusyDeferred = false;

    /* 7.6.7：启动/重启前刷新一次只读快照（调用方保证是 UI 线程） */
    RtRefreshCfg();

    InterlockedIncrement(&g_rtReqGen);   /* 先登记：即使已有线程在跑也不会丢请求 */
    if (InterlockedCompareExchange(&g_rtBootBusy, 1, 0) != 0) return;
    DWORD tid = 0;
    HANDLE th = CreateThread(NULL, 0, RtBootThread, NULL, CREATE_SUSPENDED, &tid);
    if (!th)
    {
        InterlockedExchange(&g_rtBootBusy, 0);
        return;
    }
    g_rtBootTh = th;
    ResumeThread(th);
}

/* 扫描结束后补上之前被推迟的开启请求（由主界面的 1 秒定时器调用）。
   7.6.5 起这里还负责"CPU 忙完再加载"的补开。 */
void RtKickDeferred()
{
    if (g_rtStartAfterScan)
    {
        /* 8.2.0：收尾没结束也不能起（否则一个请求进去白等 5 秒） */
        if (InterlockedCompareExchange(&g_rtStopping, 0, 0)) return;
        if (!g_scan.running)
        {
            if (!g_cfg.rtEnabled) g_rtStartAfterScan = false;
            else
            {
                g_rtStartAfterScan = false;
                RtDbg(L"deferred RT start: scan finished, starting");
                RtRestartAsync();
            }
        }
    }

    if (!g_rtBusyDeferred) return;
    if (!g_cfg.rtEnabled || AppExiting()) { g_rtBusyDeferred = false; return; }
    if (RtIsActive()) { g_rtBusyDeferred = false; return; }
    int cpu = CpuPercentWindow();
    if (cpu < 0 || cpu > RtCpuGate()) return;        /* 还忙，下一拍再说 */
    LogLine(LSW(L"[实时] CPU 已降到 ", L"[RT] CPU dropped to ") + WInt(cpu) +
            LS(L"%，开始加载实时防护", L"%; loading real-time protection now"));
    RtRestartAsync();                                 /* 进去会重新判一次，正好放行 */
}
