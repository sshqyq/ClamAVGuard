/* proc.cpp : 子进程执行（异步带输出回传 / 同步捕获输出） */
#include "app.h"
#include <tlhelp32.h>
#include <stdio.h>

static CRITICAL_SECTION g_cs;
static bool     g_csReady = false;
static HANDLE   g_hProc = NULL;      /* 当前异步任务进程句柄 */
static LONG     g_running = 0;
static HANDLE   g_killJob = NULL;    /* 子进程守护 Job（KILL_ON_JOB_CLOSE） */

/* 8.2.0：每个任务发一个号。
   以前"任务结束"只是一个不带参数的 WM_APP_DONE，谁先到就按谁收尾；
   一旦上一个任务的收尾消息迟到（线程刚把 g_running 清 0、消息还没投出去，
   用户已经点了新的扫描），新任务会被上一条 DONE 提前"结算"掉：
   界面以为空闲、s_jobKind 被清空，新任务的输出和结果全部落空。
   现在 StartJob 发号、DONE 带号、UI 按号核对，号不对的完成消息直接忽略。 */
static LONG     g_jobSeq = 0;        /* 任务号自增器 */
static LONG     g_jobCur = 0;        /* 当前在跑的任务号（0 = 没有） */
static DWORD    g_lastSpawnErr = 0;  /* 最近一次 CreateProcess 失败的错误码 */

/* 32 位的 Dev-C++ 头文件（Win2000 时代）里没有 Job Object 的声明与常量，
   这里自带一份结构 + 从 kernel32 动态取函数，两套工具链都能编、都不依赖导入库 */
#ifndef JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
#define JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE 0x00002000
#endif
#ifndef JobObjectExtendedLimitInformation
#define JobObjectExtendedLimitInformation 9
#endif

struct CgJobBasicLimit
{
    LARGE_INTEGER PerProcessUserTimeLimit;
    LARGE_INTEGER PerJobUserTimeLimit;
    DWORD         LimitFlags;
    SIZE_T        MinimumWorkingSetSize;
    SIZE_T        MaximumWorkingSetSize;
    DWORD         ActiveProcessLimit;
    ULONG_PTR     Affinity;
    DWORD         PriorityClass;
    DWORD         SchedulingClass;
};
struct CgJobExtendedLimit
{
    CgJobBasicLimit BasicLimitInformation;
    IO_COUNTERS     IoInfo;
    SIZE_T          ProcessMemoryLimit;
    SIZE_T          JobMemoryLimit;
    SIZE_T          PeakProcessMemoryUsed;
    SIZE_T          PeakJobMemoryUsed;
};
typedef HANDLE (WINAPI *PFN_CreateJobObjectW)(LPSECURITY_ATTRIBUTES, LPCWSTR);
typedef BOOL   (WINAPI *PFN_SetInformationJobObject)(HANDLE, int, LPVOID, DWORD);
typedef BOOL   (WINAPI *PFN_AssignProcessToJobObject)(HANDLE, HANDLE);

static PFN_CreateJobObjectW        pfnCreateJob = NULL;
static PFN_SetInformationJobObject pfnSetJobInfo = NULL;
static PFN_AssignProcessToJobObject pfnAssignJob = NULL;
static bool g_jobApiReady = false;

static void LoadJobApi()
{
    if (g_jobApiReady) return;
    HMODULE k = GetModuleHandleW(L"kernel32.dll");
    if (k)
    {
        pfnCreateJob   = (PFN_CreateJobObjectW)GetProcAddress(k, "CreateJobObjectW");
        pfnSetJobInfo  = (PFN_SetInformationJobObject)GetProcAddress(k, "SetInformationJobObject");
        pfnAssignJob   = (PFN_AssignProcessToJobObject)GetProcAddress(k, "AssignProcessToJobObject");
    }
    g_jobApiReady = true;
}

/* 进程守护 Job：本程序无论怎么退出（正常退出、退出时崩溃、被任务管理器强杀），
   只要进程句柄关掉，Job 里挂的所有子进程都会被系统一起收掉，
   不会留下 clamscan / freshclam / clamd 在后台吃内存。 */
void InitKillJob()
{
    if (g_killJob) return;
    LoadJobApi();
    if (!pfnCreateJob || !pfnSetJobInfo) return;
    g_killJob = pfnCreateJob(NULL, NULL);
    if (!g_killJob) return;
    CgJobExtendedLimit li;
    ZeroMemory(&li, sizeof(li));
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    pfnSetJobInfo(g_killJob, JobObjectExtendedLimitInformation, &li, sizeof(li));
}

HANDLE KillJobHandle()
{
    return g_killJob;
}

/* 把刚创建的子进程挂进守护 Job；挂失败不影响功能，只是少了兜底 */
static void AssignKillJob(HANDLE proc)
{
    LoadJobApi();
    if (g_killJob && proc && pfnAssignJob) pfnAssignJob(g_killJob, proc);
}

bool AssignToKillJob(HANDLE proc)
{
    LoadJobApi();
    if (!g_killJob || !proc || !pfnAssignJob) return false;
    return pfnAssignJob(g_killJob, proc) != 0;
}

static void EnsureCs()
{
    if (!g_csReady)
    {
        /* 两个线程同时首次调用时只允许初始化一次，避免把已初始化的
           临界区再初始化一遍（内存重复分配） */
        static LONG init = 0;
        if (InterlockedCompareExchange(&init, 1, 0) == 0)
        {
            InitializeCriticalSection(&g_cs);
            g_csReady = true;
        }
        else
        {
            /* 8.2.0：同上，别空转烧 CPU */
    while (!g_csReady) SwitchToThread();
        }
    }
}

bool JobRunning()
{
    return InterlockedCompareExchange(&g_running, 1, 1) != 0;
}

/* ------------------------------------------------------------------
   启动进程，stdout+stderr 合并到一个匿名管道
   ------------------------------------------------------------------ */
static bool Spawn(const std::wstring& exe, const std::wstring& args,
                  HANDLE* outRead, HANDLE* outProc)
{
    EnsureCs();
    HANDLE rd = NULL, wr = NULL;
    SECURITY_ATTRIBUTES sa;
    ZeroMemory(&sa, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = NULL;

    if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    /* 7.6.7：给了 STARTF_USESTDHANDLES 就得给三个"有效"句柄。
       以前 hStdInput 传 NULL，子进程拿到的是无效 stdin；个别工具会因此直接
       异常退出（表现为"点了升级没反应"）。这里挂一个 NUL 设备，读就返回 EOF。 */
    HANDLE hNul = CreateFileW(L"NUL", GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                              OPEN_EXISTING, 0, NULL);

    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr;
    si.hStdError  = wr;
    si.hStdInput  = (hNul != INVALID_HANDLE_VALUE) ? hNul : NULL;

    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));

    std::wstring cmd = QuoteArgW(exe);
    if (!args.empty()) cmd += L" " + args;

    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);

    BOOL ok = CreateProcessW(exe.c_str(), &buf[0], NULL, NULL, TRUE,
                             CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    if (hNul != INVALID_HANDLE_VALUE) CloseHandle(hNul);
    CloseHandle(wr);
    if (!ok)
    {
        /* 8.2.0：把失败原因留下来。以前只回 false，界面上是一句
           "无法启动 clamscan，请检查路径与权限"，命令行过长、句柄耗尽、
           exe 被占用看起来一模一样，排查全靠猜 */
        g_lastSpawnErr = GetLastError();
        CloseHandle(rd);
        return false;
    }
    CloseHandle(pi.hThread);
    AssignKillJob(pi.hProcess);
    *outRead = rd;
    *outProc = pi.hProcess;
    return true;
}

/* 把字节流按行拆开并转成宽字符（\r 和 \n 都当行分隔：
   clamscan 的 "Loading:/Compiling:" 进度条是用 \r 原地刷新的） */
static void FlushLines(std::string& acc, std::wstring& batch)
{
    size_t pos = 0;
    for (;;)
    {
        size_t nl = acc.find_first_of("\r\n", pos);
        if (nl == std::string::npos) break;
        std::string line = acc.substr(pos, nl - pos);
        if (!line.empty())
        {
            batch += AutoWiden(line);
            batch += L"\n";
        }
        pos = nl + 1;
    }
    if (pos > 0) acc.erase(0, pos);
}

struct ReadCtx
{
    HANDLE hPipe;
    HANDLE hProc;
    DWORD  id;        /* 8.2.0：本任务的号，收尾时按号清状态 */
};

/* 7.6.7：把"阻塞 ReadFile"换成"先问有没有数据、没有就短睡"。
   原因有两个：
     1) 子进程如果又拉起了孙子进程、而孙子继承了管道的写端，管道永远等不到 EOF，
        阻塞的 ReadFile 会把这条线程钉死，g_running 永远是 1 ——此后所有扫描都
        提示"任务进行中"，只能重启程序；
     2) 用户点"停止"时，我们希望这条线程能尽快看见退出请求，而不是等管道。
   轮询间隔 50ms，正常扫描时 CPU 开销可以忽略（每 50ms 一次 PeekNamedPipe）。 */
static DWORD WINAPI ReaderThread(LPVOID param)
{
    ReadCtx* c = (ReadCtx*)param;
    std::string acc;
    char buf[4096];
    for (;;)
    {
        DWORD got = 0;
        DWORD avail = 0;
        if (!PeekNamedPipe(c->hPipe, NULL, 0, NULL, &avail, NULL)) break;   /* 管道已断 */
        if (avail == 0)
        {
            /* 没有数据：进程已退出且管道读空 → 收工；被要求停止 → 收工 */
            if (WaitForSingleObject(c->hProc, 0) == WAIT_OBJECT_0)
            {
                DWORD left = 0;
                if (!PeekNamedPipe(c->hPipe, NULL, 0, NULL, &left, NULL) || left == 0) break;
                continue;
            }
            if (InterlockedCompareExchange(&g_running, 0, 0) == 0) break;
            Sleep(50);
            continue;
        }
        BOOL ok = ReadFile(c->hPipe, buf, sizeof(buf), &got, NULL);
        if (!ok || got == 0) break;
        acc.append(buf, got);
        std::wstring batch;
        FlushLines(acc, batch);
        if (!batch.empty() && g_hUi)
        {
            /* PostMessage 可能因为消息队列满而失败，那样这块堆内存就没人收——
               失败时自己删掉，避免长时间大输出把内存堆着涨 */
            std::wstring* msg = new std::wstring(batch);
            if (!PostMessageW(g_hUi, WM_APP_BATCH, 0, (LPARAM)msg)) delete msg;
        }
    }
    if (!acc.empty())
    {
        std::wstring rest = AutoWiden(acc);
        if (g_hUi)
        {
            std::wstring* msg = new std::wstring(rest + L"\n");
            if (!PostMessageW(g_hUi, WM_APP_BATCH, 0, (LPARAM)msg)) delete msg;
        }
    }

    DWORD code = 0;
    if (c->hProc)
    {
        /* 7.6.7：最多等 5 秒取退出码；等不到就按 0 处理，不要为了一条收尾信息无限挂住线程 */
        WaitForSingleObject(c->hProc, 5000);
        GetExitCodeProcess(c->hProc, &code);
    }
    CloseHandle(c->hPipe);

    EnterCriticalSection(&g_cs);
    if (g_hProc == c->hProc) g_hProc = NULL;
    if (c->hProc) CloseHandle(c->hProc);
    /* 8.2.0：只有"还是我这一号"才把当前任务号清掉；
       g_running 是"有任务在跑"的单槽标记，本线程就是它的持有者，直接清 */
    if ((DWORD)InterlockedCompareExchange(&g_jobCur, 0, 0) == c->id)
        InterlockedExchange(&g_jobCur, 0);
    InterlockedExchange(&g_running, 0);
    LeaveCriticalSection(&g_cs);

    /* 8.2.0：完成消息带上任务号，UI 端按号核对后才收尾 */
    if (g_hUi) PostMessageW(g_hUi, WM_APP_DONE, (WPARAM)code, (LPARAM)c->id);
    delete c;
    return 0;
}

bool StartJob(const std::wstring& exe, const std::wstring& args, DWORD* jobId)
{
    if (JobRunning()) return false;
    EnsureCs();
    g_lastSpawnErr = 0;
    const DWORD id = (DWORD)InterlockedIncrement(&g_jobSeq);
    HANDLE rd = NULL, proc = NULL;
    if (!Spawn(exe, args, &rd, &proc)) return false;

    EnterCriticalSection(&g_cs);
    g_hProc = proc;
    InterlockedExchange(&g_jobCur, (LONG)id);
    InterlockedExchange(&g_running, 1);
    LeaveCriticalSection(&g_cs);

    ReadCtx* ctx = new ReadCtx;
    ctx->hPipe = rd;
    ctx->hProc = proc;
    ctx->id = id;
    DWORD tid = 0;
    HANDLE th = CreateThread(NULL, 0, ReaderThread, ctx, 0, &tid);
    if (!th)
    {
        delete ctx;
        TerminateProcess(proc, 1);
        CloseHandle(proc);          /* 7.6.7：原来漏了这一句，失败路径会漏一个进程句柄 */
        CloseHandle(rd);
        EnterCriticalSection(&g_cs);
        g_hProc = NULL;
        InterlockedExchange(&g_jobCur, 0);
        InterlockedExchange(&g_running, 0);
        LeaveCriticalSection(&g_cs);
        return false;
    }
    CloseHandle(th);
    if (jobId) *jobId = id;
    return true;
}

DWORD JobLastError()
{
    return g_lastSpawnErr;
}

void StopJob()
{
    EnsureCs();
    EnterCriticalSection(&g_cs);
    if (g_hProc)
    {
        /* 8.2.0：中止用独立退出码，不再复用 1。
           1 在 clamscan 里就是"发现威胁"，以前点了停止，结果页会写
           "扫描完成，发现 0 个威胁"、状态栏亮"发现威胁" */
        TerminateProcess(g_hProc, JOB_EXIT_STOPPED);
    }
    LeaveCriticalSection(&g_cs);
}

/* ------------------------------------------------------------------
   退出兜底：把"父进程是本程序"的 ClamAV 子进程再清一遍
   Job 对象（KILL_ON_JOB_CLOSE）本来就会在进程退出时收掉它们，但 Job 句柄
   释放和进程真正消失之间还有毫秒级窗口，这段时间里漏斗形的 clamd/clamscan
   可能在任务管理器里残留；这里按父 PID 再扫一遍，确保"退出即干净"。
   ------------------------------------------------------------------ */
void KillClamResidue()
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;

    const DWORD self = GetCurrentProcessId();
    std::vector<DWORD> victims;
    PROCESSENTRY32W pe;
    ZeroMemory(&pe, sizeof(pe));
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe))
    {
        do
        {
            if (pe.th32ProcessID == self) continue;
            if (pe.th32ParentProcessID != self) continue;   /* 只认自己的直接子进程 */
            std::wstring n = pe.szExeFile;
            for (size_t i = 0; i < n.size(); i++) n[i] = (wchar_t)towlower(n[i]);
            if (n == L"clamd.exe" || n == L"clamscan.exe" ||
                n == L"clamdscan.exe" || n == L"freshclam.exe")
                victims.push_back(pe.th32ProcessID);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    for (size_t i = 0; i < victims.size(); i++)
    {
        HANDLE p = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, victims[i]);
        if (!p) continue;
        TerminateProcess(p, 1);
        WaitForSingleObject(p, 3000);
        CloseHandle(p);
    }
}

/* ------------------------------------------------------------------
   同步执行并捕获输出（用于 clamscan --version 之类的短命令）
   ------------------------------------------------------------------ */
bool RunCapture(const std::wstring& exe, const std::wstring& args,
                std::wstring& output, DWORD timeoutMs, DWORD* exitCode, bool* timedOut)
{
    output.clear();
    if (exitCode) *exitCode = 0;
    if (timedOut) *timedOut = false;
    if (!FileExistsW(exe)) return false;

    HANDLE rd = NULL, proc = NULL;
    if (!Spawn(exe, args, &rd, &proc)) return false;

    std::string acc;
    std::wstring text;
    char buf[4096];
    DWORD start = GetTickCount();
    for (;;)
    {
        /* 先用 PeekNamedPipe 问"有没有数据可以说"，没有就短睡一下再问。
           原来是直接阻塞 ReadFile：子进程卡住不输出时，超时分支根本没机会执行
           （--version 这类短命令正常，但一条卡死的 clamscan 会把这个调用挂住）。 */
        DWORD avail = 0;
        if (!PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL)) break;   /* 管道已断 */
        if (avail > 0)
        {
            DWORD got = 0;
            if (!ReadFile(rd, buf, sizeof(buf), &got, NULL) || got == 0) break;
            acc.append(buf, got);
            std::wstring batch;
            FlushLines(acc, batch);
            text += batch;
            continue;
        }
        /* 没有新数据：进程已退出且管道读空 → 正常收工 */
        if (WaitForSingleObject(proc, 0) == WAIT_OBJECT_0)
        {
            DWORD left = 0;
            if (!PeekNamedPipe(rd, NULL, 0, NULL, &left, NULL) || left == 0) break;
            continue;
        }
        if (timeoutMs && (DWORD)(GetTickCount() - start) > timeoutMs)
        {
            /* 8.2.0：超时和"命令自己失败"必须能分开。
               以前都回 exitCode=1，版本探测把"卡住"读成"引擎不支持" */
            if (timedOut) *timedOut = true;
            TerminateProcess(proc, JOB_EXIT_STOPPED);
            break;
        }
        Sleep(10);
    }
    if (!acc.empty()) text += AutoWiden(acc);

    WaitForSingleObject(proc, 5000);
    DWORD code = 0;
    GetExitCodeProcess(proc, &code);
    CloseHandle(rd);
    CloseHandle(proc);
    output = text;
    if (exitCode) *exitCode = code;
    return true;
}
