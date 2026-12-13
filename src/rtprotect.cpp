/* rtprotect.cpp : 实时防护
   Windows 上 ClamAV 没有内核级 on-access 能力，这里做的是"准实时"：
   1) ReadDirectoryChangesW（异步重叠 IO，一个线程盯全部监视根）发现文件写入；
   2) 等文件大小/时间稳定（写完才扫），去抖、去重；
   3) 用常驻 clamd + clamdscan 单文件扫描（实测 20ms 级，比每次重载库的 clamscan 快 600 倍）；
   4) 命中后把结果 post 给主线程：主界面查杀列表新增一行（来源标"实时监控"）、
      托盘气泡提示、运行日志记录；处置动作交给用户，默认只提示不处理。
   本文件只做"发现"，所有 UI 与处置都在主线程。 */
#include <winsock2.h>
#include "app.h"
#include <deque>
#include <map>

#define RT_WATCH_MAX     16
#define RT_QUEUE_MAX     256
#define RT_BUF_SIZE      (64 * 1024)
#define RT_PROBE_TIMEOUT 30000

/* ---------------- 内部状态 ---------------- */
struct RtDir {
    HANDLE h;
    HANDLE ev;
    OVERLAPPED ov;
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

static CRITICAL_SECTION g_rtCs;
static bool   g_rtCsReady = false;
static std::deque<std::wstring> g_rtQ;
static RtDir  g_rtDirs[RT_WATCH_MAX];
static int    g_rtDirCount = 0;

static HANDLE g_rtClamd = NULL;           /* 自己起的 clamd 进程（复用的为 NULL） */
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
        if (RtUnder(path, g_cfg.excludeDirs[i])) return true;
    return false;
}

static void RtPost(int kind, const std::wstring& a, const std::wstring& b)
{
    if (!g_hMain) return;
    RtEvent* ev = new RtEvent;
    ev->kind = kind;
    ev->file = a;
    ev->name = b;
    if (!PostMessageW(g_hMain, WM_APP_RT, 0, (LPARAM)ev)) delete ev;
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
    std::wstring tmp = GetEnvW(L"TEMP");
    RtAddDir(v, tmp);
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
    EnsureDirW(g_cfg.logDir);
    g_rtClamdConf = JoinPath(g_cfg.logDir, L"clamd-rt.conf");

    /* clamd 的配置解析器不认 UTF-8 BOM（会把首行读成 "﻿XX" 然后报 Unknown option），
       所以这里一律写成纯 ASCII 无 BOM，注释也用英文 */
    std::string c;
    c += "# ClamAV Guard real-time protection, auto generated, do not edit\r\n";
    /* Windows 版 clamd 只认 TCPSocket，写 TCPServer 会直接报 Unknown option */
    c += "TCPSocket 3310\r\n";
    c += "DatabaseDirectory " + NarrowW(g_cfg.dbDir) + "\r\n";
    c += "MaxThreads 4\r\n";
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
        /* 已经有可用的 clamd（可能是上次没退干净的，或用户自己起的）：直接复用 */
        InterlockedExchange(&g_rtEngineOk, 1);
        return true;
    }

    std::wstring clamd = JoinPath(RtClamDir(), L"clamd.exe");
    if (!FileExistsW(clamd))
    {
        err = L"找不到 clamd.exe（实时防护需要它常驻扫描）";
        return false;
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

static void RtClamdStop()
{
    if (g_rtClamd)
    {
        TerminateProcess(g_rtClamd, 0);
        WaitForSingleObject(g_rtClamd, 3000);
        CloseHandle(g_rtClamd);
        g_rtClamd = NULL;
    }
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
    RtDbg(L"enqueue " + path);
    EnterCriticalSection(&g_rtCs);
    if (g_rtQ.size() < RT_QUEUE_MAX) g_rtQ.push_back(path);
    LeaveCriticalSection(&g_rtCs);
    SetEvent(g_rtWorkEv);
}

/* ---------------- 线程 ---------------- */
static DWORD WINAPI RtWatchThread(LPVOID)
{
    HANDLE evs[RT_WATCH_MAX + 1];
    evs[0] = g_rtStopEv;
    for (int i = 0; i < g_rtDirCount; i++) evs[i + 1] = g_rtDirs[i].ev;

    for (;;)
    {
        DWORD w = WaitForMultipleObjects((DWORD)g_rtDirCount + 1, evs, FALSE, INFINITE);
        if (w == WAIT_OBJECT_0 || w == WAIT_FAILED) break;
        int idx = (int)w - WAIT_OBJECT_0 - 1;
        if (idx < 0 || idx >= g_rtDirCount) break;

        RtDir* d = &g_rtDirs[idx];
        DWORD bytes = 0;
        BOOL ok = GetOverlappedResult(d->h, &d->ov, &bytes, FALSE);
        if (ok && bytes > 0)
        {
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

        ResetEvent(d->ev);
        ZeroMemory(&d->ov, sizeof(d->ov));
        d->ov.hEvent = d->ev;
        ReadDirectoryChangesW(d->h, &d->buf[0], (DWORD)d->buf.size(), TRUE,
                              FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE |
                              FILE_NOTIFY_CHANGE_LAST_WRITE,
                              NULL, &d->ov, NULL);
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
    if (RtIsActive()) return true;
    /* 命中策略完全由设置里的 RTAction 决定（默认 0 = 只提示不处理），这里不得强行改写 */
    InterlockedExchange(&g_rtStop, 0);
    InterlockedExchange(&g_rtEngineOk, 0);

    if (!g_rtCsReady) { InitializeCriticalSection(&g_rtCs); g_rtCsReady = true; }
    EnterCriticalSection(&g_rtCs);
    g_rtQ.clear();
    g_rtSeen.clear();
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
        RtPost(RT_EV_ERROR, L"", err);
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
                               FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
        if (h == INVALID_HANDLE_VALUE) continue;
        RtDir* d = &g_rtDirs[g_rtDirCount];
        d->h = h;
        d->root = dirs[i];
        d->buf.resize(RT_BUF_SIZE);
        d->ev = CreateEventW(NULL, TRUE, FALSE, NULL);
        ZeroMemory(&d->ov, sizeof(d->ov));
        d->ov.hEvent = d->ev;
        if (!ReadDirectoryChangesW(h, &d->buf[0], (DWORD)d->buf.size(), TRUE,
                                   FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE |
                                   FILE_NOTIFY_CHANGE_LAST_WRITE,
                                   NULL, &d->ov, NULL))
        {
            CloseHandle(d->ev);
            CloseHandle(h);
            continue;
        }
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
    g_rtWatchTh = CreateThread(NULL, 0, RtWatchThread, NULL, 0, &tid);
    g_rtScanTh  = CreateThread(NULL, 0, RtScanThread, NULL, 0, &tid);
    InterlockedExchange(&g_rtActive, 1);

    RtPost(RT_EV_STARTED, WInt(g_rtDirCount), L"");
    return true;
}

void RtStop()
{
    InterlockedExchange(&g_rtStop, 1);   /* 先叫停：启动中的 clamd 等待循环会立即退出 */
    if (!RtIsActive() && g_rtDirCount == 0 && !g_rtClamd)
    {
        InterlockedExchange(&g_rtStop, 0);
        return;
    }

    InterlockedExchange(&g_rtActive, 0);
    if (g_rtStopEv) SetEvent(g_rtStopEv);
    if (g_rtWorkEv) SetEvent(g_rtWorkEv);

    if (g_rtWatchTh) { WaitForSingleObject(g_rtWatchTh, 3000); CloseHandle(g_rtWatchTh); g_rtWatchTh = NULL; }
    if (g_rtScanTh)  { WaitForSingleObject(g_rtScanTh, 5000);  CloseHandle(g_rtScanTh);  g_rtScanTh = NULL; }

    for (int i = 0; i < g_rtDirCount; i++)
    {
        CancelIo(g_rtDirs[i].h);
        CloseHandle(g_rtDirs[i].ev);
        CloseHandle(g_rtDirs[i].h);
        g_rtDirs[i].buf.clear();
    }
    g_rtDirCount = 0;

    if (g_rtStopEv) { CloseHandle(g_rtStopEv); g_rtStopEv = NULL; }
    if (g_rtWorkEv) { CloseHandle(g_rtWorkEv); g_rtWorkEv = NULL; }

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

/* clamd 载库要十几秒，启动/重启都放到后台线程，别把界面卡住 */
static DWORD WINAPI RtBootThread(LPVOID)
{
    RtRestart();
    if (g_hMain) PostMessageW(g_hMain, WM_APP_RT_DONE, 0, 0);
    return 0;
}

void RtRestartAsync()
{
    DWORD tid = 0;
    HANDLE th = CreateThread(NULL, 0, RtBootThread, NULL, 0, &tid);
    if (th) CloseHandle(th);
}
