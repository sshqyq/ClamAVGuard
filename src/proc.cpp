/* proc.cpp : 子进程执行（异步带输出回传 / 同步捕获输出） */
#include "app.h"
#include <stdio.h>

static CRITICAL_SECTION g_cs;
static bool     g_csReady = false;
static HANDLE   g_hProc = NULL;      /* 当前异步任务进程句柄 */
static LONG     g_running = 0;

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
            while (!g_csReady) Sleep(0);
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
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr;
    si.hStdError  = wr;
    si.hStdInput  = NULL;

    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));

    std::wstring cmd = QuoteArgW(exe);
    if (!args.empty()) cmd += L" " + args;

    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);

    BOOL ok = CreateProcessW(exe.c_str(), &buf[0], NULL, NULL, TRUE,
                             CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(wr);
    if (!ok)
    {
        CloseHandle(rd);
        return false;
    }
    CloseHandle(pi.hThread);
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
};

static DWORD WINAPI ReaderThread(LPVOID param)
{
    ReadCtx* c = (ReadCtx*)param;
    std::string acc;
    char buf[4096];
    for (;;)
    {
        DWORD got = 0;
        BOOL ok = ReadFile(c->hPipe, buf, sizeof(buf), &got, NULL);
        if (!ok || got == 0) break;
        acc.append(buf, got);
        std::wstring batch;
        FlushLines(acc, batch);
        if (!batch.empty() && g_hMain)
        {
            /* PostMessage 可能因为消息队列满而失败，那样这块堆内存就没人收——
               失败时自己删掉，避免长时间大输出把内存堆着涨 */
            std::wstring* msg = new std::wstring(batch);
            if (!PostMessageW(g_hMain, WM_APP_BATCH, 0, (LPARAM)msg)) delete msg;
        }
    }
    if (!acc.empty())
    {
        std::wstring rest = AutoWiden(acc);
        if (g_hMain)
        {
            std::wstring* msg = new std::wstring(rest + L"\n");
            if (!PostMessageW(g_hMain, WM_APP_BATCH, 0, (LPARAM)msg)) delete msg;
        }
    }

    DWORD code = 0;
    if (c->hProc)
    {
        WaitForSingleObject(c->hProc, INFINITE);
        GetExitCodeProcess(c->hProc, &code);
    }
    CloseHandle(c->hPipe);

    EnterCriticalSection(&g_cs);
    if (g_hProc == c->hProc) g_hProc = NULL;
    if (c->hProc) CloseHandle(c->hProc);
    InterlockedExchange(&g_running, 0);
    LeaveCriticalSection(&g_cs);

    if (g_hMain) PostMessageW(g_hMain, WM_APP_DONE, (WPARAM)code, 0);
    delete c;
    return 0;
}

bool StartJob(const std::wstring& exe, const std::wstring& args)
{
    if (JobRunning()) return false;
    EnsureCs();
    HANDLE rd = NULL, proc = NULL;
    if (!Spawn(exe, args, &rd, &proc)) return false;

    EnterCriticalSection(&g_cs);
    g_hProc = proc;
    InterlockedExchange(&g_running, 1);
    LeaveCriticalSection(&g_cs);

    ReadCtx* ctx = new ReadCtx;
    ctx->hPipe = rd;
    ctx->hProc = proc;
    DWORD tid = 0;
    HANDLE th = CreateThread(NULL, 0, ReaderThread, ctx, 0, &tid);
    if (!th)
    {
        delete ctx;
        TerminateProcess(proc, 1);
        CloseHandle(rd);
        EnterCriticalSection(&g_cs);
        g_hProc = NULL;
        InterlockedExchange(&g_running, 0);
        LeaveCriticalSection(&g_cs);
        return false;
    }
    CloseHandle(th);
    return true;
}

void StopJob()
{
    EnsureCs();
    EnterCriticalSection(&g_cs);
    if (g_hProc)
    {
        TerminateProcess(g_hProc, 1);
    }
    LeaveCriticalSection(&g_cs);
}

/* ------------------------------------------------------------------
   同步执行并捕获输出（用于 clamscan --version 之类的短命令）
   ------------------------------------------------------------------ */
bool RunCapture(const std::wstring& exe, const std::wstring& args,
                std::wstring& output, DWORD timeoutMs, DWORD* exitCode)
{
    output.clear();
    if (exitCode) *exitCode = 0;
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
            TerminateProcess(proc, 1);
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
