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
#include <deque>
#include <map>

#define RT_WATCH_MAX     16
#define RT_QUEUE_MAX     256
#define RT_BUF_SIZE      (64 * 1024)
#define RT_PROBE_TIMEOUT 30000
#define RT_DEBOUNCE_MS   1000	/* 同一路径 1 秒内的多次事件合并成一次扫描 */
#define RT_MIN_FREE_MB   1500	/* 起 clamd 前的最低可用物理内存（单实例实测约 960MB） */

/* ---------------- 内部状态 ---------------- */
struct RtDir {
    HANDLE h;
    HANDLE th;          /* 该目录自己的监视线程 */
    std::vector<char> buf;
    std::wstring root;
};

/* 注意：这里不能用 volatile LONG —— GCC 3.4.2 的 Interlocked* 原型只接受 LONG*，
   加了 volatile 会编译不过；跨线程读写一律走 Interlocked*（本身带内存屏障） */
static LONG g_rtActive   = 0;   /* 1 = 监视+扫码线程都在跑 */
static LONG g_rtStop     = 0;
static LONG g_rtHits     = 0;
static LONG g_rtEngineOk = 0;   /* 1 = clamd 可用 */

static HANDLE g_rtStopEv  = NULL;
static HANDLE g_rtWorkEv  = NULL;
static HANDLE g_rtWatchTh = NULL;
static HANDLE g_rtScanTh  = NULL;

/* 启动/重启的单飞控制：同一时刻只允许一个后台启动线程，重复请求合并成"再来一遍"。
   以前每点一次徽章就新开一个线程跑 RtStop+RtStart，连点会把多个 clamd 一起拉起来。 */
static HANDLE g_rtBootTh   = NULL;
static DWORD  g_rtBootTid  = 0;
static LONG   g_rtBootBusy = 0;	/* 1 = 已有启动线程在跑 */
static LONG   g_rtBootAgain = 0;	/* 1 = 跑完当前这轮后再来一次 */

static CRITICAL_SECTION g_rtCs;
static bool   g_rtCsReady = false;
static std::deque<std::wstring> g_rtQ;
static std::map<std::wstring, DWORD> g_rtLastTick;	/* 去抖：path -> 上次入队 tick */
static int    g_rtDropped = 0;			/* 队列满被丢弃的次数 */
static RtDir  g_rtDirs[RT_WATCH_MAX];
static int    g_rtDirCount = 0;

static HANDLE g_rtClamd = NULL;           /* 自己起的 clamd 进程（复用的为 NULL） */
static LONG   g_rtClamdForeign = 0;       /* 1 = 3310 上的 clamd 不是本进程拉起来的（遗留的） */
static std::wstring g_rtClamdConf;        /* clamd 配置 */
static bool   g_rtWsa = false;
static int    g_rtPort = 3310;
static std::map<std::wstring, std::wstring> g_rtSeen;  /* path -> size:mtime */

/* ---------------- 调试（CLAMV_RT_DEBUG=1 时把明细写进 logs\rt-debug.log） ---------------- */
static void RtDbg(const std::wstring& s)
{
    static int on = -1;
    if (on < 0) on = (GetEnvironmentVariableW(L"CLAMV_RT_DEBUG", NULL, 0) > 0) ? 1 : 0;
    if (!on) return;
    std::wstring p = JoinPath(g_cfg.logDir, L"rt-debug.log");
    AppendTextFileW(p, NowString(L"%H:%M:%S") + L"  " + s + L"\r\n");
}

/* ---------------- 小工具 ---------------- */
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

/* 自身目录、日志、隔离区、排除目录都不扫，避免自己咬自己的日志 */
static bool RtSkipPath(const std::wstring& path)
{
    if (!g_cfg.logDir.empty()        && RtUnder(path, g_cfg.logDir))        return true;
    if (!g_cfg.quarantineDir.empty() && RtUnder(path, g_cfg.quarantineDir)) return true;
    if (!g_cfg.clamavDir.empty()     && RtUnder(path, g_cfg.clamavDir))     return true;
    if (!g_cfg.dbDir.empty()         && RtUnder(path, g_cfg.dbDir))         return true;
    for (size_t i = 0; i < g_cfg.excludeDirs.size(); i++)
        if (RtUnder(path, g_cfg.excludeDirs[i]))
        {
            RtDbg(L"EXCL dir skip " + path);
            return true;
        }
    /* 文件级排除：只认这一条路径（不区分大小写） */
    {
        std::wstring lp = RtLower(path);
        for (size_t i = 0; i < g_cfg.excludeFiles.size(); i++)
            if (lp == RtLower(g_cfg.excludeFiles[i]))
            {
                RtDbg(L"EXCL file skip " + path);
                return true;
            }
    }
    return false;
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
    if (!DirExistsW(d)) return;
    for (size_t i = 0; i < v.size(); i++)
        if (RtLower(v[i]) == RtLower(d)) return;
    v.push_back(d);
}

void RtDefaultDirs(std::vector<std::wstring>& v)
{
    std::wstring home = GetEnvW(L"USERPROFILE");
    if (!home.empty())
    {
        RtAddDir(v, JoinPath(home, L"Desktop"));
        RtAddDir(v, JoinPath(home, L"Downloads"));
        RtAddDir(v, JoinPath(home, L"Documents"));
    }
    /* %TEMP% 不再默认递归监视：系统进程往临时目录高频写文件，会把扫描队列打满、
       让 clamd 长时间占着 CPU/磁盘。需要的话由用户在设置里手工添加。 */
}

void RtWatchedDirs(std::vector<std::wstring>& v)
{
    v.clear();
    if (g_cfg.rtDirs.empty()) RtDefaultDirs(v);
    else
        for (size_t i = 0; i < g_cfg.rtDirs.size(); i++) RtAddDir(v, g_cfg.rtDirs[i]);
}

/* ---------------- clamd 托管 ---------------- */
static std::wstring RtClamDir()
{
    std::wstring d = DirNameOf(g_cfg.clamscanPath);
    if (!d.empty()) return d;
    return g_cfg.clamavDir;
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

/* 读一行应答（clamd 每条命令以 \0 结尾） */
static std::string RtReadReply(SOCKET s)
{
    std::string out;
    char c = 0;
    for (;;)
    {
        int n = recv(s, &c, 1, 0);
        if (n <= 0) break;
        if (c == 0) break;
        out += c;
        if (out.size() > 4096) break;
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

/* 用 zINSTREAM 扫一个文件：返回 true 表示扫完且拿到结论
   verdict 里是病毒名（未命中则为空） */
static bool RtScanFile(const std::wstring& path, std::wstring& verdict, std::wstring& err)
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

    SOCKET s = RtConnect(15000);
    if (s == INVALID_SOCKET)
    {
        CloseHandle(f);
        err = L"连不上 clamd（127.0.0.1:" + WInt(g_rtPort) + L"）";
        return false;
    }

    bool ok = RtSendAll(s, "zINSTREAM\0", 10);
    std::vector<char> buf(64 * 1024);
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
    if (ok) ok = RtSendAll(s, "\0\0\0\0", 4);

    std::string reply;
    if (ok) reply = RtReadReply(s);
    closesocket(s);
    if (!ok || reply.empty()) { err = L"clamd 没有返回结果"; return false; }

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
        err = Utf8ToWide(reply);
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

    /* clamd 的配置解析器不认 UTF-8 BOM（会把首行读成 "﻿XX" 然后报 Unknown option），
       所以这里一律写成纯 ASCII 无 BOM，注释也用英文 */
    std::string c;
    c += "# ClamAV Guard real-time protection, auto generated, do not edit\r\n";
    /* Windows 版 clamd 只认 TCPSocket，写 TCPServer 会直接报 Unknown option */
    c += "TCPSocket 3310\r\n";
    c += "DatabaseDirectory " + NarrowW(g_cfg.dbDir) + "\r\n";
    /* 7.0：1.5+ 的 clamd 加载签名 CVD 时需要根证书目录，缺了会直接
       "Failed to create a new code-signature verifier ... 系统找不到指定的文件" 然后退出(1)。
       1.4.x 不接受这个键，所以按能力表决定写不写 */
    if (EngineSupports(L"CVDCertsDirectory"))
        c += "CVDCertsDirectory " + NarrowW(CertsDirPath()) + "\r\n";
    c += "MaxThreads 4\r\n";
    /* 压缩包不展开：实时防护只看"这个文件本身"，展开会成倍放大 CPU 与内存占用 */
    /* 压缩包：默认不展开（ScanArchive no）。开启后 clamd 会把 zip/rar/7z 解包再扫，
       CPU 与内存开销成倍增加，由用户在「设置 → 实时防护」里自行决定 */
    c += g_cfg.rtScanArchive ? "ScanArchive yes\r\n" : "ScanArchive no\r\n";
    c += "StreamMaxLength 100M\r\n";
    c += "MaxScanSize 100M\r\n";
    c += "MaxFileSize 100M\r\n";
    WriteFileBytes(g_rtClamdConf, c);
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
static void RtProcessFile(const std::wstring& path)
{
    if (InterlockedCompareExchange(&g_rtStop, 0, 0)) return;
    if (RtSkipPath(path)) return;
    if (RtSkipExt(path)) return;

    unsigned __int64 sz = 0;
    if (!FileSizeW(path, &sz)) return;

    /* 等写入结束：连续两次探测大小不变才认为落盘完成（下载中的文件会一直变大） */
    for (int i = 0; i < 8; i++)
    {
        if (InterlockedCompareExchange(&g_rtStop, 0, 0)) return;
        Sleep(200);
        unsigned __int64 sz2 = 0;
        if (!FileSizeW(path, &sz2)) return;
        if (sz2 == sz) break;
        sz = sz2;
    }
    if (sz == 0) return;
    if (g_cfg.maxFileSizeMB > 0 &&
        sz > (unsigned __int64)g_cfg.maxFileSizeMB * 1024ULL * 1024ULL)
        return;

    /* 去重：同一路径 + 同样大小 + 同样修改时间只扫一次 */
    WIN32_FILE_ATTRIBUTE_DATA fa;
    ZeroMemory(&fa, sizeof(fa));
    std::wstring key;
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa))
    {
        key = WInt((int)(sz / 1024)) + L":" +
              WInt((int)(fa.ftLastWriteTime.dwLowDateTime & 0x7FFFFFFF));
        if (g_rtSeen.size() > 4096) g_rtSeen.clear();
        std::map<std::wstring, std::wstring>::iterator it = g_rtSeen.find(path);
        if (it != g_rtSeen.end() && it->second == key) return;
        g_rtSeen[path] = key;
    }

    if (!InterlockedCompareExchange(&g_rtEngineOk, 1, 1)) { RtDbg(L"engine down, skip " + path); return; }

    std::wstring verdict, err;
    bool ok = false;
    for (int attempt = 0; attempt < 4; attempt++)
    {
        if (attempt) Sleep(350);
        ok = RtScanFile(path, verdict, err);
        if (ok) break;
        RtDbg(L"scan try " + WInt(attempt) + L" fail: " + err);
        if (!StartsWithW(err, L"OPENERR")) break;   /* 只有"打不开"才值得重试 */
    }
    if (!ok)
    {
        /* 连接层面的失败才报错；单纯"文件被占用"之类不打扰用户 */
        if (ContainsW(err, L"clamd"))
        {
            InterlockedExchange(&g_rtEngineOk, 0);
            RtPost(RT_EV_ERROR, path, err + L"，实时防护暂停扫描");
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
    if (g_rtLastTick.size() > 8192) g_rtLastTick.clear();
    g_rtLastTick[path] = now;

    if (g_rtQ.size() < RT_QUEUE_MAX)
    {
        g_rtQ.push_back(path);
    }
    else
    {
        /* 队列满：直接丢弃并计数，宁可漏扫也不让内存和 CPU 无限堆积 */
        g_rtDropped++;
        if (g_rtDropped % 100 == 1) dropLog = true;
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
static void RtParseNotify(RtDir* d, DWORD bytes)
{
    if (!bytes) return;
    BYTE* p = (BYTE*)&d->buf[0];
    for (;;)
    {
        FILE_NOTIFY_INFORMATION* fni = (FILE_NOTIFY_INFORMATION*)p;
        if (fni->Action == FILE_ACTION_ADDED ||
            fni->Action == FILE_ACTION_MODIFIED ||
            fni->Action == FILE_ACTION_RENAMED_NEW_NAME)
        {
            std::wstring rel(fni->FileName, fni->FileNameLength / sizeof(WCHAR));
            if (!rel.empty() && rel[0] == L'\\') rel.erase(0, 1);
            RtEnqueue(JoinPath(d->root, rel));
        }
        if (fni->NextEntryOffset == 0) break;
        p += fni->NextEntryOffset;
    }
}

/* 每个被监视目录一个线程，直接同步阻塞在 ReadDirectoryChangesW 上。
   不用 OVERLAPPED + 事件：实测那条路径会出现"事件已置位但 GetOverlappedResult
   返回 ERROR_OPERATION_ABORTED(995)/IO_INCOMPLETE"，之后目录再也收不到通知，
   表现为实时防护看着在跑、实际整批文件被漏掉。同步阻塞没有这些状态，停止时
   由 RtStop 关闭目录句柄把阻塞的调用顶回来。 */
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
        RtProcessFile(path);
    }
    return 0;
}

/* ---------------- 对外接口 ---------------- */
bool RtIsActive()
{
    return InterlockedCompareExchange(&g_rtActive, 1, 1) != 0;
}

bool RtEngineReady()
{
    return InterlockedCompareExchange(&g_rtEngineOk, 1, 1) != 0;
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
    if (!RtClamdEnsure(err))
    {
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
        if (h == INVALID_HANDLE_VALUE) continue;
        RtDir* d = &g_rtDirs[g_rtDirCount];
        d->h = h;
        d->th = NULL;
        d->root = dirs[i];
        d->buf.resize(RT_BUF_SIZE);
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
        g_rtDirs[i].th = CreateThread(NULL, 0, RtDirThread, &g_rtDirs[i], 0, &tid);
    g_rtWatchTh = NULL;
    g_rtScanTh  = CreateThread(NULL, 0, RtScanThread, NULL, 0, &tid);
    InterlockedExchange(&g_rtActive, 1);

    RtPost(RT_EV_STARTED, WInt(g_rtDirCount), L"");
    return true;
}

void RtStop()
{
    RtDbg(L"RtStop enter active=" + WInt((int)InterlockedCompareExchange(&g_rtActive, 0, 0)) +
          L" dirCount=" + WInt(g_rtDirCount));
    InterlockedExchange(&g_rtStop, 1);   /* 先叫停：启动中的 clamd 等待循环会立即退出 */

    /* 有后台启动线程在跑（正在载库或正在建线程）：等它自己收尾再动手，
       否则两边同时 CloseHandle / ReadDirectoryChangesW 会用已关闭的句柄。
       自己就是那个线程（RtRestart 里调进来）时不能等自己。 */
    {
        HANDLE bt = g_rtBootTh;
        if (bt && g_rtBootTid != GetCurrentThreadId())
            WaitForSingleObject(bt, 15000);
    }

    if (!RtIsActive() && g_rtDirCount == 0 && !g_rtClamd)
    {
        InterlockedExchange(&g_rtStop, 0);
        return;
    }

    InterlockedExchange(&g_rtActive, 0);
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
        if (th) { WaitForSingleObject(th, 5000); CloseHandle(th); }
    }

    /* 每个目录一个监视线程，且是同步阻塞在 ReadDirectoryChangesW 上：
       先关句柄把阻塞的调用顶回来，再等线程退出（顺序不能反，否则会等 5 秒超时）。 */
    for (int i = 0; i < g_rtDirCount; i++)
    {
        if (g_rtDirs[i].h) { CloseHandle(g_rtDirs[i].h); g_rtDirs[i].h = NULL; }
    }
    for (int i = 0; i < g_rtDirCount; i++)
    {
        HANDLE th = g_rtDirs[i].th;
        g_rtDirs[i].th = NULL;
        if (th) { WaitForSingleObject(th, 5000); CloseHandle(th); }
        g_rtDirs[i].buf.clear();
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

    RtClamdStop();
    if (g_rtWsa) { WSACleanup(); g_rtWsa = false; }
    InterlockedExchange(&g_rtStop, 0);
}

/* 设置保存后重启：先停再起，起不来就只是没有实时防护，不影响其它功能 */
void RtRestart()
{
    RtStop();
    if (g_cfg.rtEnabled) RtStart();
}

/* clamd 载库要十几秒，启动/重启都放到后台线程，别把界面卡住。
   单飞：同一时刻只有一个启动线程；期间再来的请求合并成"跑完这轮再来一遍"，
   绝不叠加（以前每点一次就多一个线程，会把多个 clamd 一起拉起来）。 */
static DWORD WINAPI RtBootThread(LPVOID)
{
    for (;;)
    {
        InterlockedExchange(&g_rtBootAgain, 0);
        RtRestart();
        if (!InterlockedCompareExchange(&g_rtBootAgain, 0, 0)) break;
    }
    InterlockedExchange(&g_rtBootBusy, 0);
    if (g_hUi) PostMessageW(g_hUi, WM_APP_RT_DONE, 0, 0);

    /* 线程自己关掉自己的句柄（句柄由创建者存进 g_rtBootTh） */
    {
        HANDLE self = g_rtBootTh;
        g_rtBootTh = NULL;
        g_rtBootTid = 0;
        if (self) CloseHandle(self);
    }
    return 0;
}

void RtRestartAsync()
{
    if (InterlockedCompareExchange(&g_rtBootBusy, 1, 0) != 0)
    {
        InterlockedExchange(&g_rtBootAgain, 1);   /* 已有线程在跑：登记一次"再来一遍" */
        return;
    }
    /* 先挂起创建，把句柄/线程号存进全局再放行，避免线程抢在赋值之前就跑完 */
    DWORD tid = 0;
    HANDLE th = CreateThread(NULL, 0, RtBootThread, NULL, CREATE_SUSPENDED, &tid);
    if (!th)
    {
        InterlockedExchange(&g_rtBootBusy, 0);
        return;
    }
    g_rtBootTh  = th;
    g_rtBootTid = tid;
    ResumeThread(th);
}
