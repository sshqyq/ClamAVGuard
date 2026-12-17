/* scan.cpp : 扫描任务、输出解析、威胁处理、隔离区、版本探测 */
#include "app.h"
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <winver.h>
#include <process.h>

#ifndef TH32CS_SNAPMODULE32
#define TH32CS_SNAPMODULE32 0x00000010
#endif

ScanStats g_scan;
std::vector<ThreatItem> g_threats;

static int s_jobKind = 0;   /* 1=扫描 2=升级 */
/* 8.2.0：本次任务的号。完成消息回来时先对号，号不对说明是上一条迟到的收尾 */
static DWORD s_curJobId = 0;

/* 全面查杀：第 1 步（内存检查）结束后自动接第 2 步（全盘）。
   中途被用户停止或任务出错时置 false，就不再往下走。 */
static bool s_chainAfterMem = false;
/* 8.0：本次任务是不是被用户按"停止"叫停的（结束语要说"已停止"而不是"出错"） */
static bool s_userStopped = false;
/* 链式扫描时，上一步已经扫过的文件数（"Scanned files:" 是赋值不是累加，用它在解析时补基数） */
static int  s_baseScanned = 0;

/* ---------------- 运行日志：逐文件 / 逐进程明细 ----------------
   s_fileLogCount 控制明细条数，超上限后只记威胁与结论，避免日志被
   全盘扫描的几十万行撑爆（界面与日志文件都会变慢）。
   s_allProc* 保存"进程映像路径 -> 进程名 (PID)"，s_proc* 只保留本次
   真正要扫的那些映像。 */
static int  s_fileLogCount = 0;
static bool s_fileLogCapped = false;
static const int kFileLogMax = 5000;

/* 8.0：给扫描窗口用的实时计数。s_fileLogCount 只负责"日志限流"，
   有 5000 条上限；这里不受限，界面上的"已扫描"始终是真实数字。 */
static int  s_liveFiles = 0;
static bool s_firstFileSeen = false;

static std::vector<std::wstring> s_allProcPath;
static std::vector<std::wstring> s_allProcDesc;
static std::vector<std::wstring> s_procPath;
static std::vector<std::wstring> s_procDesc;

/* 内存扫描用：把进程映像路径去重收集（大小写不敏感） */
static void MemoryAddImage(std::vector<std::wstring>& v, const std::wstring& p)
{
    if (p.empty()) return;
    size_t a = 0, b = p.size();
    while (a < b && p[a] == L'"') a++;
    while (b > a && (p[b - 1] == L'"' || p[b - 1] == L'\r' || p[b - 1] == L'\n')) b--;
    std::wstring path = p.substr(a, b - a);
    if (path.empty()) return;

    for (size_t i = 0; i < v.size(); i++)
        if (lstrcmpiW(v[i].c_str(), path.c_str()) == 0) return;
    v.push_back(path);
}

/* ==================================================================
   小工具
   ================================================================== */
std::wstring Win32ErrText(DWORD code)
{
    wchar_t* buf = NULL;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                             FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code, 0, (LPWSTR)&buf, 0, NULL);
    std::wstring out;
    if (n && buf)
    {
        out.assign(buf, n);
        out = TrimW(out);
    }
    LocalFree(buf);
    if (out.empty()) out = LS(L"错误码 ", L"Error code ") + WInt((int)code);
    return out;
}

static std::wstring EscapeRegex(const std::wstring& s)
{
    std::wstring r;
    for (size_t i = 0; i < s.size(); i++)
    {
        wchar_t c = s[i];
        if (c == L'\\') { r += L"[\\\\/]"; continue; }
        if (c == L'/' ) { r += L"[\\\\/]"; continue; }
        if (c == L'.' || c == L'+' || c == L'(' || c == L')' || c == L'[' || c == L']' ||
            c == L'{' || c == L'}' || c == L'^' || c == L'$' || c == L'|' || c == L'?' || c == L'*')
            r += L'\\';
        r += c;
    }
    return r;
}

/* ==================================================================
   逐文件结果行解析
   ================================================================== */
/* 运行日志里的进程名只显示英文字符：中文等非 ASCII 字符一律换成空格再压紧。
   过滤后只剩扩展名（“微信.exe” 变成 “.exe”）或什么都不剩时，用 unknown.exe 兜底，
   避免日志里出现半个空名字。 */
static std::wstring AsciiProcName(const std::wstring& s)
{
    std::wstring t;
    bool sp = false;
    for (size_t i = 0; i < s.size(); i++)
    {
        wchar_t c = s[i];
        if (c > 0x20 && c < 0x7F)
        {
            t += c;
            sp = false;
        }
        else if (!sp && !t.empty())
        {
            t += L' ';
            sp = true;
        }
    }
    while (!t.empty() && t[t.size() - 1] == L' ') t.erase(t.size() - 1);

    size_t dot = t.rfind(L'.');
    std::wstring stem = (dot == std::wstring::npos) ? t : t.substr(0, dot);
    while (!stem.empty() && stem[stem.size() - 1] == L' ') stem.erase(stem.size() - 1);
    if (stem.empty())
        t = (dot == std::wstring::npos) ? L"unknown.exe" : (L"unknown" + t.substr(dot));
    return t;
}

static bool ProcDescOf(const std::wstring& path, std::wstring& desc)
{
    for (size_t i = 0; i < s_procPath.size(); i++)
    {
        if (lstrcmpiW(s_procPath[i].c_str(), path.c_str()) == 0)
        {
            desc = s_procDesc[i];
            return true;
        }
    }
    return false;
}

/* <path>: OK / <path>: <错误> / <path>: <病毒名> FOUND
   用"含路径分隔符"来区分文件结果行与 "Scanned files: 12" 这类汇总行 */
static bool TryFileResultLine(const std::wstring& t)
{
    size_t p = t.rfind(L": ");
    if (p == std::wstring::npos || p < 2) return false;

    std::wstring file = t.substr(0, p);
    if (file.find(L'\\') == std::wstring::npos && file.find(L'/') == std::wstring::npos)
        return false;

    std::wstring verdict = TrimW(t.substr(p + 2));
    if (verdict.empty()) return false;

    /* 8.0：逐文件实时计数（给扫描窗口用，不设上限）。
       第一条文件结果出现的时刻 ≈ clamscan 把引擎和病毒库都载好了，
       这个耗时对用户判断"为什么还没开始扫"很有用。 */
    if (!s_firstFileSeen)
    {
        s_firstFileSeen = true;
        g_scan.loadMs = GetTickCount() - g_scan.startTick;
    }
    s_liveFiles++;
    g_scan.scannedFiles = s_baseScanned + s_liveFiles;
    g_scan.curFile = file;

    std::wstring pd;
    bool isProc = ProcDescOf(file, pd);

    if (EndsWithW(verdict, L"FOUND"))
    {
        std::wstring name = TrimW(verdict.substr(0, verdict.size() - 5));
        ThreatItem it;
        it.file = file;
        it.name = name;
        it.src = LS(L"扫描", L"Scan");
        it.action = L"";
        it.foundAt = NowString(L"%H:%M:%S");   /* 7.5：发现时间列 */
        AddThreatItem(it, NULL);               /* 7.8.2：走软上限，溢出只计数 */
        g_scan.infectedFiles = (int)g_threats.size() + ThreatOverflowCount();
        LogLine(LS(L"[威胁] ", L"[Threat] ") + name + L"  " +
                (isProc ? (pd + L"  ") : L"") + file);
        return true;
    }

    if (s_fileLogCount < kFileLogMax)
    {
        s_fileLogCount++;
        if (isProc)
            LogLine(LS(L"[进程] ", L"[Process] ") + pd + L"  " + file);
        else if (verdict == L"OK")
            LogLine(LS(L"[正常] ", L"[OK] ") + file);
        else
            LogLine(LS(L"[注意] ", L"[Note] ") + file + L" - " + verdict);
    }
    else if (!s_fileLogCapped)
    {
        s_fileLogCapped = true;
        LogLine(LS(L"[提示] 文件明细已记录 ", L"[Info] File details logged: ") + WInt(s_fileLogCount) +
                LS(L" 条，其余不再逐条列出，最终数量见扫描汇总。", L" entries; the rest are not listed individually. See the scan summary."));
    }
    return true;
}

/* ==================================================================
   8.0：扫描窗口的"文件清单"统计
   ------------------------------------------------------------------
   clamscan 只在结束时吐出 "Scanned files: N"，扫描过程中界面拿不到
   "一共有多少个"。这里另起一个只读线程，按同样的目标与排除规则数一遍，
   8 秒到点就停（全盘扫描通常数不完，数到的当"预计总数"）。
   只计数、不建表，内存占用是常数；线程只读目标快照，不碰 g_cfg。
   ================================================================== */
static HANDLE s_listTh = NULL;
static LONG s_listStop = 0;
static LONG s_listFiles = 0;
static LONG s_listDirs = 0;
static LONG s_listState = 3;   /* 0 统计中 1 完成 2 到时限停止 3 未统计 */
static LONG s_listGen = 0;     /* 代数：上一轮线程还没退干净时不污染新一轮计数 */
static DWORD s_listT0 = 0;

struct ScanListJob {
    std::vector<std::wstring> roots;
    std::vector<std::wstring> excl;
    std::wstring fileList;
    int gen;
};

static wchar_t ListLower(wchar_t c)
{
    return (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
}

/* 与 --exclude-dir 的语义在这个粒度上对齐：大小写不敏感的路径片段匹配 */
static bool ListPathExcluded(const std::wstring& p, const std::vector<std::wstring>& ex)
{
    for (size_t i = 0; i < ex.size(); i++)
    {
        if (ex[i].empty()) continue;
        std::wstring a = p, b = ex[i];
        for (size_t k = 0; k < a.size(); k++) a[k] = ListLower(a[k]);
        for (size_t k = 0; k < b.size(); k++) b[k] = ListLower(b[k]);
        if (a.find(b) != std::wstring::npos) return true;
    }
    return false;
}

static bool ListCapped(DWORD t0)
{
    return (int)(GetTickCount() - t0) > 8000;
}

static unsigned __stdcall ScanListThread(void* param)
{
    ScanListJob* j = (ScanListJob*)param;
    std::vector<std::wstring> stack;
    size_t i;

    for (i = 0; i < j->roots.size(); i++)
    {
        std::wstring r = j->roots[i];
        while (r.size() > 1 && (r[r.size() - 1] == L'\\' || r[r.size() - 1] == L'/')) r.erase(r.size() - 1);
        if (r.empty()) continue;
        DWORD at = GetFileAttributesW(r.c_str());
        if (at == INVALID_FILE_ATTRIBUTES) continue;
        if (at & FILE_ATTRIBUTE_DIRECTORY) { stack.push_back(r); InterlockedIncrement(&s_listDirs); }
        else InterlockedIncrement(&s_listFiles);
    }

    bool capped = false;
    while (!stack.empty())
    {
        if (s_listStop || j->gen != s_listGen) break;
        if (ListCapped(s_listT0)) { capped = true; break; }

        std::wstring d = stack.back();
        stack.pop_back();

        std::wstring pat = d + L"\\*";
        WIN32_FIND_DATAW fd;
        HANDLE hf = FindFirstFileW(pat.c_str(), &fd);
        if (hf == INVALID_HANDLE_VALUE) continue;
        do
        {
            if (fd.cFileName[0] == L'.' &&
                (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
            /* 重解析点（符号链接 / 挂载点）不跟，避免被链成环 */
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;

            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            {
                std::wstring full = d + L"\\" + fd.cFileName;
                if (ListPathExcluded(full, j->excl)) continue;
                InterlockedIncrement(&s_listDirs);
                stack.push_back(full);
            }
            else
                InterlockedIncrement(&s_listFiles);

            if (ListCapped(s_listT0)) { capped = true; break; }
            if (s_listStop || j->gen != s_listGen) break;
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
        if (capped) break;
    }

    if (!j->fileList.empty() && !s_listStop && j->gen == s_listGen)
    {
        /* --file-list 清单：直接数换行，不必再走目录 */
        HANDLE h = CreateFileW(j->fileList.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE)
        {
            char buf[8192];
            DWORD got = 0;
            int lines = 0;
            while (ReadFile(h, buf, sizeof(buf), &got, NULL) && got > 0)
                for (DWORD k = 0; k < got; k++) if (buf[k] == '\n') lines++;
            CloseHandle(h);
            if (lines > 0) InterlockedExchange(&s_listFiles, lines);
        }
    }

    if (j->gen == s_listGen)
        InterlockedExchange(&s_listState, capped ? 2 : 1);
    delete j;
    return 0;
}

void ScanListBegin(const std::vector<std::wstring>& roots, const std::wstring& fileList)
{
    ScanListEnd();
    if (roots.empty() && fileList.empty()) return;

    InterlockedIncrement(&s_listGen);
    InterlockedExchange(&s_listFiles, 0);
    InterlockedExchange(&s_listDirs, 0);
    InterlockedExchange(&s_listStop, 0);
    InterlockedExchange(&s_listState, 0);
    s_listT0 = GetTickCount();

    ScanListJob* j = new ScanListJob;
    j->roots = roots;
    j->excl = g_cfg.excludeDirs;
    j->fileList = fileList;
    j->gen = (int)s_listGen;

    unsigned id = 0;
    uintptr_t h = _beginthreadex(NULL, 0, ScanListThread, j, 0, &id);
    if (h == 0)
    {
        delete j;
        InterlockedExchange(&s_listState, 3);
        return;
    }
    if (s_listTh) CloseHandle(s_listTh);
    s_listTh = (HANDLE)h;
}

/* 只发"停"信号并放开线程句柄：线程自己检查信号后退出并 delete 任务块，
   不等它 —— 扫描收尾不能被一次目录遍历拖住 */
void ScanListEnd()
{
    InterlockedExchange(&s_listStop, 1);
    if (s_listTh) { CloseHandle(s_listTh); s_listTh = NULL; }
}

int ScanListFiles()   { return (int)s_listFiles; }
int ScanListDirs()    { return (int)s_listDirs; }
int ScanListState()   { return (int)s_listState; }
int ScanListMs()      { return s_listT0 ? (int)(GetTickCount() - s_listT0) : 0; }

/* ==================================================================
   命令行构造
   ================================================================== */
static std::wstring BuildScanArgs(const std::vector<std::wstring>& targets)
{
    std::wstring a;
    a += L"--database=\"" + g_cfg.dbDir + L"\"";
    /* 7.0 关键项：1.5+ 的引擎在加载带签名的 CVD 时必须能找到根证书，
       否则库会被静默丢弃（Known viruses: 0、扫描 0 个文件、退出码 2），
       表现为"扫了但什么都没发现"，比报错更危险 */
    if (EngineSupports(L"CVDCertsDirectory"))
        a += L" --cvdcertsdir=\"" + CertsDirPath() + L"\"";
    /* 不再加 --infected：需要把引擎逐个扫描的文件结果都写进运行日志 */
    if (g_cfg.recursive) a += L" -r";
    if (g_cfg.heuristic) a += L" --heuristic-alerts";
    if (g_cfg.detectPua) a += L" --detect-pua";
    if (g_cfg.maxFileSizeMB > 0) a += L" --max-filesize=" + WInt(g_cfg.maxFileSizeMB) + L"M";
    for (size_t i = 0; i < g_cfg.excludeDirs.size(); i++)
        a += L" --exclude-dir=\"" + EscapeRegex(g_cfg.excludeDirs[i]) + L"\"";
    /* 单个文件的排除：锚定整条路径，避免误伤同名前缀的其它文件 */
    for (size_t i = 0; i < g_cfg.excludeFiles.size(); i++)
        a += L" --exclude=\"^" + EscapeRegex(g_cfg.excludeFiles[i]) + L"$\"";
    for (size_t i = 0; i < targets.size(); i++)
        a += L" " + QuoteArgW(targets[i]);
    return a;
}

/* ==================================================================
   启动扫描
   ================================================================== */
static bool CheckClamscan()
{
    if (FileExistsW(g_cfg.clamscanPath)) return true;
    std::wstring msg = LS(L"未找到 clamscan.exe：\n\n", L"clamscan.exe was not found:\n\n") + g_cfg.clamscanPath +
                       LS(L"\n\n是否现在设置 ClamAV 路径？", L"\n\nSet the ClamAV path now?");
    if (ShowConfirm(g_hUi, LS(L"未找到 clamscan", L"clamscan not found"), msg, LS(L"去设置…", L"Open settings..."), LS(L"取消", L"Cancel")))
        ShowSettingsDialog(g_hUi);
    return FileExistsW(g_cfg.clamscanPath);
}

/* chain = true 表示"接着上一步继续扫"：不清空威胁列表、不清日志、统计继续累加 */
static void StartScan(int mode, const std::wstring& desc, const std::vector<std::wstring>& targets,
                      const std::wstring& fileList = std::wstring(), bool chain = false)
{
    if (!chain && JobRunning())
    {
        ShowNotice(g_hUi, LS(L"任务进行中", L"Task in progress"), LS(L"当前有任务正在运行，请先停止任务。", L"Another task is running. Stop it first."), false);
        return;
    }
    if (!chain && NoticeActive()) return;
    /* 7.4：引擎正在被替换，扫描会读到半新半旧的引擎/病毒库；等切换结束再扫 */
    if (!chain && EngineSwitchingNow())
    {
        ShowNotice(g_hUi, LS(L"正在切换引擎", L"Engine switch in progress"),
                   LS(L"引擎正在切换，请等切换结束后再开始扫描。", L"The engine is being switched. Start the scan after it finishes."), false);
        return;
    }
    if (!CheckClamscan()) return;
    if (targets.empty() && fileList.empty()) return;

    if (!DirExistsW(g_cfg.dbDir) || !FileExistsW(JoinPath(g_cfg.dbDir, L"daily.cld")))
    {
        if (!FileExistsW(JoinPath(g_cfg.dbDir, L"daily.cvd")) &&
            !FileExistsW(JoinPath(g_cfg.dbDir, L"main.cvd")) &&
            !FileExistsW(JoinPath(g_cfg.dbDir, L"main.cld")))
        {
            if (ShowConfirm(g_hUi, LS(L"缺少病毒库", L"Virus database missing"),
                            LS(L"病毒库目录中还没有病毒库文件，扫描将失败。\n是否先升级病毒库？", L"No virus database files were found. The scan would fail.\nUpdate the database first?"),
                            LS(L"先升级病毒库", L"Update first"), LS(L"仍然继续", L"Continue anyway")))
            {
                UpdateDatabase();
                return;
            }
        }
    }

    g_scan.running = true;
    g_scan.mode = mode;
    g_scan.target = desc;

    /* 逐文件明细重新计数；非内存扫描时清掉进程映射 */
    s_fileLogCount = 0;
    s_fileLogCapped = false;
    if (mode != 6)
    {
        s_procPath.clear();
        s_procDesc.clear();
    }

    s_jobKind = 1;
    if (chain)
    {
        /* 第 2 步：保留第 1 步的威胁清单与已扫文件数，用时按总时长算 */
        s_baseScanned = g_scan.scannedFiles;
        LogLine(L"");
        LogLine(LS(L"==== 继续下一步 ====", L"==== Next step ===="));
    }
    else
    {
        g_threats.clear();
        ClearThreats();
        g_threatOverflow = 0;          /* 7.8.2：新一轮扫描重新计数 */
        g_scan.scannedFiles = 0;
        g_scan.infectedFiles = 0;
        g_scan.errorCount = 0;
        g_scan.knownViruses = 0;
        g_scan.startTick = GetTickCount();
        g_scan.lastSummary.clear();
        s_baseScanned = 0;
        LogBeginSession(desc);
        LogLine(LS(L"==== 开始扫描 ====", L"==== Scan started ===="));
    }
    LogLine(LS(L"目标：", L"Target: ") + desc);

    /* 8.2.0：命令行长度预算。
       CreateProcessW 的命令行上限是 32767 个字符（含参数与结尾 0）。排除项
       和 targets 都是用户一条条加出来的，越用越长；一旦超限，进程根本起不
       来，而旧代码只回一个 false，界面写"请检查路径与权限"，看不出真因。
       这里的处理顺序：① 还能塞下 → 原样；② targets 太长 → 落成 --file-list
       临时文件（clamscan 本来就支持，进程映像查杀已经在用）；③ 光排除项就
       超了 → 直接告诉用户，并说明是"排除规则太多"。 */
    const int kCmdLineBudget = 30000;
    const int kCmdLineHardMax = 32000;
    std::vector<std::wstring> effTargets = targets;
    std::wstring effList = fileList;
    std::wstring args = BuildScanArgs(effTargets);
    if (!effList.empty()) args += L" --file-list=\"" + effList + L"\"";
    if ((int)args.size() > kCmdLineBudget && effList.empty() && !effTargets.empty())
    {
        std::wstring lf = JoinPath(GetEnvW(L"TEMP"), L"ClamAVGuard_scan.txt");
        std::string buf;
        for (size_t i = 0; i < effTargets.size(); i++)
        {
            buf += WideToUtf8(effTargets[i]);
            buf += "\r\n";
        }
        if (WriteFileBytes(lf, buf))
        {
            effTargets.clear();
            effList = lf;
            args = BuildScanArgs(effTargets);
            args += L" --file-list=\"" + effList + L"\"";
            LogLine(LS(L"[参数] 目标过多，命令行已超长，改用清单文件提交：", L"[Args] Too many targets; using a file list: ") + lf);
        }
    }
    if ((int)args.size() > kCmdLineHardMax)
    {
        LogLine(LS(L"[错误] 命令行仍然过长（", L"[Error] Command line still too long (") + WInt((int)args.size()) +
                LS(L" 字符），多半是排除规则太多。", L" chars); the exclusion list is probably too large."));
        g_scan.running = false;
        s_jobKind = 0;
        ShowNotice(g_hUi, LS(L"无法开始扫描", L"Cannot start the scan"),
                   LS(L"要传给引擎的参数太长（排除规则过多），Windows 不允许启动这样的命令行。\n\n"
                      L"请到「选项设置 → 排除」精简排除目录/文件后重试。",
                      L"The argument list passed to the engine is too long (too many exclusions) and Windows will not start it.\n\n"
                      L"Trim the exclusion list in Options and try again."), true);
        return;
    }
    LogLine(LS(L"参数：", L"Arguments: ") + args);

    /* 与 clamscan 启动时打印的信息对齐：先把引擎 / 病毒库版本写进运行日志 */
    LoadOfflineVerInfo();
    std::wstring eng = g_scan.engine.empty() ? g_cfg.cacheEngine : g_scan.engine;
    std::wstring sig = g_scan.sigs.empty() ? g_cfg.cacheSigs : g_scan.sigs;
    std::wstring dat = g_scan.sigDate.empty() ? g_cfg.cacheSigDate : g_scan.sigDate;
    if (!dat.empty()) dat = DateCn(dat);
    if (eng.empty()) eng = L"-";
    if (sig.empty()) sig = L"-";
    if (dat.empty()) dat = L"-";
    if (!g_cfg.cacheKnown.empty()) sig += LS(L"（", L" (") + g_cfg.cacheKnown + LS(L" 条特征）", L" signatures)");
    LogLine(LS(L"引擎版本：", L"Engine version: ") + eng);
    LogLine(LS(L"病毒库版本：", L"Virus DB version: ") + sig);
    LogLine(LS(L"病毒库更新时间：", L"Virus DB updated: ") + dat);

    /* 内存查杀：先把这次要检查的进程（名字 + PID + 映像路径）写进日志 */
    if (mode == 6 && !s_procPath.empty())
    {
        LogLine(LS(L"---- 本次检查的进程映像（", L"---- Process images checked (") + WInt((int)s_procPath.size()) + LS(L" 个）----", L") ----"));
        for (size_t i = 0; i < s_procPath.size(); i++)
            LogLine(LS(L"[进程] ", L"[Process] ") + s_procDesc[i] + L"  " + s_procPath[i]);
        LogLine(LS(L"---- 以下为引擎逐个文件的扫描结果 ----", L"---- Per-file scan results from the engine ----"));
    }

    /* 8.0：实时计数复位；手动扫描先开详情窗口，再并行数一遍文件清单 */
    s_liveFiles = 0;
    s_firstFileSeen = false;
    s_userStopped = false;
    if (!chain)
    {
        g_scan.curFile.clear();
        g_scan.loadMs = 0;
    }
    if (!g_silentJob && mode != 5)
    {
        if (!chain) ScanWinCreate(g_hUi);
        else ScanWinPhaseReset();      /* 8.0 修订：第二段把上一段的进度/结论清掉 */
        ScanWinRefresh();
        ScanListBegin(effTargets, effList);
    }
    else
        ScanListEnd();

    SetBusy(true);
    DWORD jid = 0;
    if (!StartJob(g_cfg.clamscanPath, args, &jid))
    {
        /* 8.2.0：把系统错误码翻成人话。命令行过长 / 句柄耗尽 / exe 被占用
           以前都长一个样，最费时间的就是这种"什么都没说"的失败 */
        DWORD se = JobLastError();
        std::wstring why = LS(L"无法启动 clamscan.exe：", L"Cannot start clamscan.exe: ");
        why += (se ? Win32ErrText(se) : LS(L"进程创建失败（未知原因）。", L"process creation failed (unknown reason)."));
        LogLine(LS(L"[错误] ", L"[Error] ") + why);
        g_scan.running = false;
        s_jobKind = 0;
        SetBusy(false);
        ScanListEnd();
        if (ScanWinIsOpen()) ScanWinFinish(false, false, why);
        else ShowNotice(g_hUi, LS(L"无法开始扫描", L"Cannot start the scan"), why, true);
    }
    else s_curJobId = jid;
}

void ScanQuick()
{
    std::vector<std::wstring> t;
    std::wstring up = GetEnvW(L"USERPROFILE");
    if (!up.empty())
    {
        const wchar_t* subs[] = { L"Desktop", L"Downloads", L"Documents", L"Pictures" };
        for (int i = 0; i < 4; i++)
        {
            std::wstring d = JoinPath(up, subs[i]);
            if (DirExistsW(d)) t.push_back(d);
        }
    }
    std::wstring tmp = GetEnvW(L"TEMP");
    if (!tmp.empty() && DirExistsW(tmp)) t.push_back(tmp);
    if (t.empty()) t.push_back(up);
    StartScan(1, LS(L"快速扫描（用户常用目录）", L"Quick scan (common user folders)"), t);
}

/* 枚举运行中进程的映像文件，写成 clamscan 的 --file-list（UTF-8，一行一个）。
   返回 false 只表示"取不到/写不了"这类硬错误（errMsg 是给用户看的原因）；
   返回 true 但 targetCount == 0 表示过滤之后没有可扫的文件，由调用方决定怎么提示。 */
static bool BuildMemImageList(std::wstring& listFile, int& procCount, int& imgCount,
                              int& targetCount, int& skipSys, int& skipBig,
                              std::wstring& errMsg)
{
    listFile.clear();
    procCount = imgCount = targetCount = skipSys = skipBig = 0;
    errMsg.clear();

    /* QueryFullProcessImageNameW 是 Vista 之后才有的，动态取，取不到就只靠模块快照 */
    typedef BOOL (WINAPI *PFN_QFIN)(HANDLE, DWORD, LPWSTR, PDWORD);
    static PFN_QFIN pQFIN = NULL;
    if (!pQFIN)
    {
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        if (k32) pQFIN = (PFN_QFIN)GetProcAddress(k32, "QueryFullProcessImageNameW");
    }
#ifndef PROCESS_QUERY_LIMITED_INFORMATION
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000
#endif

    std::vector<std::wstring> images;   /* 去重后的进程映像文件 */
    s_allProcPath.clear();
    s_allProcDesc.clear();
    s_procPath.clear();
    s_procDesc.clear();

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
    {
        errMsg = LS(L"无法枚举运行中的进程，请以管理员身份重试。", L"Cannot enumerate running processes. Try running as administrator.");
        return false;
    }

    PROCESSENTRY32W pe;
    ZeroMemory(&pe, sizeof(pe));
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe))
    {
        do
        {
            DWORD pid = pe.th32ProcessID;
            if (pid == 0 || pid == 4) continue;
            procCount++;

            /* 1) 进程主映像：可跨 32/64 位拿到完整路径 */
            if (pQFIN)
            {
                HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                if (hp)
                {
                    wchar_t buf[MAX_PATH * 2];
                    DWORD sz = MAX_PATH * 2 - 1;
                    buf[0] = 0;
                    if (pQFIN(hp, 0, buf, &sz) && buf[0])
                    {
                        std::wstring img(buf);
                        MemoryAddImage(images, img);
                        /* 记下"路径 -> 进程名 (PID)"，供运行日志展示 */
                        s_allProcPath.push_back(img);
                        s_allProcDesc.push_back(AsciiProcName(pe.szExeFile) +
                                                L" (PID " + WInt((int)pid) + L")");
                    }
                    CloseHandle(hp);
                }
            }

            /* 2) 已加载模块（同位数进程可拿到全部 DLL，跨位数会失败，忽略即可） */
            HANDLE ms = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
            if (ms != INVALID_HANDLE_VALUE)
            {
                MODULEENTRY32W me;
                ZeroMemory(&me, sizeof(me));
                me.dwSize = sizeof(me);
                if (Module32FirstW(ms, &me))
                {
                    do
                    {
                        MemoryAddImage(images, std::wstring(me.szExePath));
                    } while (Module32NextW(ms, &me));
                }
                CloseHandle(ms);
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    if (images.empty())
    {
        errMsg = LS(L"没有取到任何进程映像，请以管理员身份运行本程序后再试。", L"No process images were collected. Run this program as administrator and try again.");
        return false;
    }
    imgCount = (int)images.size();

    /* 过滤：跳过 Windows 系统目录里的模块（已受系统保护、扫起来极慢），
       再跳过体积过大的单体（大软件的主程序几百 MB，扫一个就要几十秒） */
    std::wstring sysRoot = GetEnvW(L"WINDIR");
    if (sysRoot.empty()) sysRoot = L"C:\\Windows";
    const unsigned __int64 kMaxPerFile = 32ULL * 1024ULL * 1024ULL;

    std::vector<std::wstring> targets;
    for (size_t i = 0; i < images.size(); i++)
    {
        if (!sysRoot.empty() && images[i].size() > sysRoot.size() &&
            lstrcmpiW(images[i].substr(0, sysRoot.size()).c_str(), sysRoot.c_str()) == 0)
        {
            skipSys++;
            continue;
        }
        unsigned __int64 sz = 0;
        if (!FileSizeW(images[i], &sz)) sz = 0;
        if (sz > kMaxPerFile) { skipBig++; continue; }
        targets.push_back(images[i]);
    }
    targetCount = (int)targets.size();
    if (targets.empty()) return true;

    /* 只保留真正要扫的映像对应的进程信息，日志里不会列出被跳过的系统模块 */
    for (size_t i = 0; i < targets.size(); i++)
    {
        for (size_t j = 0; j < s_allProcPath.size(); j++)
        {
            if (lstrcmpiW(s_allProcPath[j].c_str(), targets[i].c_str()) == 0)
            {
                s_procPath.push_back(targets[i]);
                s_procDesc.push_back(s_allProcDesc[j]);
                break;
            }
        }
    }

    /* 写成 clamscan 的 --file-list（UTF-8，一行一个） */
    std::wstring lf = JoinPath(GetEnvW(L"TEMP"), L"ClamAVGuard_mem.txt");
    std::string buf;
    for (size_t i = 0; i < targets.size(); i++)
    {
        buf += WideToUtf8(targets[i]);
        buf += "\r\n";
    }
    if (!WriteFileBytes(lf, buf))
    {
        errMsg = LS(L"写入进程清单失败，请检查临时目录权限。", L"Cannot write the process list. Check permissions on the temp folder.");
        return false;
    }
    listFile = lf;
    return true;
}

static std::wstring MemDescPrefix(int procCount, int imgCount, int targetCount, int skipSys, int skipBig)
{
    return WInt(procCount) + LS(L" 个进程，取到 ", L" processes, ") + WInt(imgCount) + LS(L" 个映像，待扫 ", L" images, to scan ") +
           WInt(targetCount) + LS(L" 个（跳过系统模块 ", L" (skipped system modules: ") + WInt(skipSys) +
           LS(L" 个、超大文件 ", L", oversized files: ") + WInt(skipBig) + L")";
}

void ScanMemory()
{
    if (JobRunning())
    {
        ShowNotice(g_hUi, LS(L"任务进行中", L"Task in progress"), LS(L"当前有任务正在运行，请先停止任务。", L"Another task is running. Stop it first."), false);
        return;
    }
    if (!CheckClamscan()) return;

    std::wstring listFile, err;
    int procCount = 0, imgCount = 0, targetCount = 0, skipSys = 0, skipBig = 0;
    if (!BuildMemImageList(listFile, procCount, imgCount, targetCount, skipSys, skipBig, err))
    {
        ShowNotice(g_hUi, LS(L"内存查杀", L"Memory scan"), err, true);
        return;
    }
    if (targetCount == 0)
    {
        ShowNotice(g_hUi, LS(L"内存查杀", L"Memory scan"), LS(L"过滤后没有需要扫描的进程映像。", L"No process images left to scan after filtering."), false);
        return;
    }

    std::wstring desc = LSW(L"扫描内存：", L"Memory scan: ") + MemDescPrefix(procCount, imgCount, targetCount, skipSys, skipBig);
    std::vector<std::wstring> none;
    StartScan(6, desc, none, listFile);
}

/* 一键全面查杀：第 1 步检查运行中的进程映像，结束后自动接着全盘扫描。
   与"我的文档（快速扫描）"的区别就在这里——那个只扫用户目录和临时目录。 */
void ScanAll()
{
    if (JobRunning())
    {
        ShowNotice(g_hUi, LS(L"任务进行中", L"Task in progress"), LS(L"当前有任务正在运行，请先停止任务。", L"Another task is running. Stop it first."), false);
        return;
    }
    if (!CheckClamscan()) return;

    std::vector<std::wstring> drives = FixedDrives();
    if (drives.empty()) drives.push_back(L"C:\\");

    std::wstring driveText;
    for (size_t i = 0; i < drives.size(); i++)
    {
        if (i) driveText += L"  ";
        driveText += drives[i];
    }

    std::wstring tip = LSW(L"全面查杀分两步执行：\n\n", L"The full scan runs in two steps:\n\n")
                       + LS(L"1) 检查当前运行中的程序（进程映像）\n", L"1) Check running programs (process images)\n")
                       + LS(L"2) 全盘扫描：", L"2) Scan all drives: ") + driveText + L"\n\n"
                       + LS(L"整个过程可能持续较长时间（取决于磁盘容量和文件数量），", L"This can take a long time depending on disk size and file count. ")
                       + LS(L"期间可以点「停止」中止。\n确定开始吗？", L"You can click Stop at any time.\nStart now?");
    if (!ShowConfirm(g_hUi, LS(L"全面查杀", L"Full scan"), tip, LS(L"开始查杀", L"Start"), LS(L"取消", L"Cancel"))) return;

    /* 先拿进程映像清单；取不到就退化成纯全盘，不影响第 2 步 */
    std::wstring listFile, err;
    int procCount = 0, imgCount = 0, targetCount = 0, skipSys = 0, skipBig = 0;
    bool memOk = BuildMemImageList(listFile, procCount, imgCount, targetCount, skipSys, skipBig, err);
    if (!memOk)
    {
        LogLine(LS(L"[全面查杀] 进程映像清单未取到（", L"[Full scan] Process image list unavailable (") + err + LS(L"），跳过第 1 步，直接全盘扫描。", L"), skipping step 1."));
        listFile.clear();
        targetCount = 0;
    }

    if (targetCount > 0)
    {
        s_chainAfterMem = true;
        std::wstring desc = LSW(L"全面查杀 1/2：进程映像（", L"Full scan 1/2: process images (") +
                            MemDescPrefix(procCount, imgCount, targetCount, skipSys, skipBig) + L")";
        std::vector<std::wstring> none;
        StartScan(6, desc, none, listFile);
        if (!JobRunning() && !g_scan.running) s_chainAfterMem = false;   /* 没起来就别往下链 */
    }
    else
    {
        LogLine(LS(L"[全面查杀] 没有需要扫描的进程映像，直接全盘扫描。", L"[Full scan] No process images to scan; going to full disk scan."));
        StartScan(2, LSW(L"全面查杀 2/2：全盘扫描（", L"Full scan 2/2: all drives (") + driveText + L")", drives);
    }
}

void ScanFull()
{
    std::vector<std::wstring> t = FixedDrives();
    if (t.empty()) t.push_back(L"C:\\");
    std::wstring desc = LS(L"全盘扫描（", L"Full scan (");
    for (size_t i = 0; i < t.size(); i++)
    {
        if (i) desc += L" ";
        desc += t[i];
    }
    desc += L")";
    if (!ShowConfirm(g_hUi, LS(L"全盘扫描", L"Full scan"),
                     LS(L"全盘扫描可能持续较长时间（视磁盘容量和文件数量而定），确定开始吗？", L"A full scan can take a long time depending on disk size and file count. Start now?"),
                     LS(L"开始扫描", L"Start scan"), LS(L"取消", L"Cancel"))) return;
    StartScan(2, desc, t);
}

void ScanFolder(const std::wstring& dir)
{
    if (dir.empty()) return;
    if (!DirExistsW(dir))
    {
        ShowNotice(g_hUi, LS(L"扫描目录", L"Scan folder"), LS(L"目录不存在。", L"The folder does not exist."), true);
        return;
    }
    std::vector<std::wstring> t;
    t.push_back(dir);
    StartScan(3, LSW(L"自定义目录：", L"Custom folder: ") + dir, t);
}

void ScanFiles(const std::vector<std::wstring>& files)
{
    if (files.empty()) return;
    std::wstring desc = (files.size() == 1) ? (LSW(L"单个文件：", L"Single file: ") + files[0])
                                            : (LSW(L"多个文件（", L"Multiple files (") + WInt((int)files.size()) + LS(L" 个）", L")"));
    StartScan(4, desc, files);
}

/* ==================================================================
   升级病毒库
   ================================================================== */
static int SnapshotDbTotalSigs();
static std::wstring CurrentDbDateFromHeader();
static bool ParseDbHeader(const std::wstring& path, std::wstring& ver,
                          std::wstring& timeStr, long long* epoch, int* sigsOut);

/* ==================================================================
   7.8.4：影子库目录 —— 升级不再动 live 病毒库
   ------------------------------------------------------------------
   实测结论（2026-12-17）：
     · freshclam 下载时先写 <datadir>\tmp.<hex>\，校验通过再 MoveFile 进 datadir，
       从不就地改写已有的库文件 —— 所以"给影子目录做硬链接种子"是安全的
       （硬链接的 200MB 库不占额外空间，改名覆盖时链接自然断开，live 不受影响）；
     · clamd 对 live 库的句柄允许被改名覆盖（不报 sharing violation），
       所以换库可以在 clamd 运行中做；
     · clamd 的 zRELOAD 在后台线程重载，重载期间照常用旧库应答扫描（实测 3~6ms），
       所以换库之后发一个 RELOAD 就够了，实时防护一秒都不用停。
   失败、中止、网络错误：影子目录删掉即可，live 库一个字节都没动。
   ================================================================== */
static bool s_updUsedStaging = false;   /* 本次升级是否走了影子目录 */

static std::wstring DbSiblingDir(const wchar_t* suffix)
{
    std::wstring d = g_cfg.dbDir;
    while (!d.empty() && (d[d.size() - 1] == L'\\' || d[d.size() - 1] == L'/')) d.erase(d.size() - 1);
    return d + suffix;
}
static std::wstring DbStagingDir() { return DbSiblingDir(L".stg"); }
static std::wstring DbBackupDir()  { return DbSiblingDir(L".bak"); }

struct DbStamp
{
    bool exists;
    unsigned __int64 size;
    FILETIME mtime;
};

static DbStamp DbStampOf(const std::wstring& p)
{
    DbStamp s;
    s.exists = false;
    s.size = 0;
    ZeroMemory(&s.mtime, sizeof(s.mtime));
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa)) return s;
    if (fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return s;
    s.exists = true;
    s.size = ((unsigned __int64)fa.nFileSizeHigh << 32) | (unsigned __int64)fa.nFileSizeLow;
    s.mtime = fa.ftLastWriteTime;
    return s;
}

/* 大小 + 修改时间都一样就认为"没变过"：影子目录里的硬链接直接共享同样的这两个值 */
static bool DbSameStamp(const DbStamp& a, const DbStamp& b)
{
    if (!a.exists || !b.exists) return false;
    return a.size == b.size &&
           a.mtime.dwLowDateTime == b.mtime.dwLowDateTime &&
           a.mtime.dwHighDateTime == b.mtime.dwHighDateTime;
}

static bool DbIsDbFile(const std::wstring& name)
{
    return StartsWithW(name, L"daily.") || StartsWithW(name, L"main.") ||
           StartsWithW(name, L"bytecode.");
}

/* 目录整棵删掉（不依赖 shell，失败就当没删干净，下次覆盖） */
static void DbRemoveTree(const std::wstring& dir)
{
    if (!DirExistsW(dir)) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(JoinPath(dir, L"*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            std::wstring p = JoinPath(dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            {
                DbRemoveTree(p);
            }
            else
            {
                SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
                if (!DeleteFileW(p.c_str()))
                {
                    /* clamd 可能还握着重载前的那份旧文件：留到下次再删 */
                }
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir.c_str());
}

/* 硬链接要动态取：老 MinGW 的 winbase.h 里没有声明，但 2000 以后都有实现 */
typedef BOOL (WINAPI *PFN_CreateHardLinkW)(LPCWSTR, LPCWSTR, LPSECURITY_ATTRIBUTES);
static bool DbHardLink(const std::wstring& dst, const std::wstring& src)
{
    static PFN_CreateHardLinkW pfn = NULL;
    static bool tried = false;
    if (!tried)
    {
        tried = true;
        HMODULE k = GetModuleHandleW(L"kernel32.dll");
        if (!k) k = LoadLibraryW(L"kernel32.dll");
        if (k) pfn = (PFN_CreateHardLinkW)GetProcAddress(k, "CreateHardLinkW");
    }
    if (!pfn) return false;
    return pfn(dst.c_str(), src.c_str(), NULL) != 0;
}

/* live → 影子：大库做硬链接（零拷贝），小文件复制一份
   （freshclam 对 *.dat / *.sign 这类小文件有时会原地改写，复制才不会碰到 live） */
static bool DbSeedStaging(std::wstring& err)
{
    err.clear();
    const std::wstring stg = DbStagingDir();
    DbRemoveTree(stg);
    if (!EnsureDirW(stg))
    {
        err = LS(L"无法创建影子目录 ", L"cannot create shadow folder ") + stg;
        return false;
    }

    int links = 0, copies = 0, fails = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(JoinPath(g_cfg.dbDir, L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE)
    {
        err = LS(L"读不到病毒库目录 ", L"cannot read database folder ") + g_cfg.dbDir;
        return false;
    }
    do
    {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring name = fd.cFileName;
        std::wstring src = JoinPath(g_cfg.dbDir, name);
        std::wstring dst = JoinPath(stg, name);
        unsigned __int64 sz = ((unsigned __int64)fd.nFileSizeHigh << 32) | (unsigned __int64)fd.nFileSizeLow;
        if (sz >= 1024ULL * 1024ULL && DbHardLink(dst, src)) { links++; continue; }
        if (CopyFileW(src.c_str(), dst.c_str(), FALSE)) copies++;
        else fails++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    LogLine(LS(L"[影子库] 已准备升级目录：", L"[Shadow] staging folder ready: ") + stg +
            LS(L"（硬链接 ", L" (hardlinks ") + WInt(links) +
            LS(L" 个，复制 ", L", copies ") + WInt(copies) +
            LS(L" 个，失败 ", L", failed ") + WInt(fails) + LS(L" 个）", L")"));
    /* 个别文件没拷进去不算致命：freshclam 会把它当"本地没有"整份下载，
       代价只是一次完整下载，不会影响 live 库 */
    return true;
}

/* 把影子目录里真正变了的库换进 live 目录。
   换之前先把 live 里同一基库的两种变体都挪进备份目录，换失败就挪回来。 */
static bool DbSwapOneBase(const std::wstring& base, int* applied, std::wstring& err,
                          std::vector<std::wstring>& movedOut, std::vector<std::wstring>& movedIn)
{
    const std::wstring stg = DbStagingDir();
    const std::wstring bak = DbBackupDir();
    const std::wstring sCld = JoinPath(stg, base + L".cld");
    const std::wstring sCvd = JoinPath(stg, base + L".cvd");
    DbStamp a = DbStampOf(sCld), b = DbStampOf(sCvd);
    std::wstring newFile;
    if (a.exists && b.exists)
        newFile = (CompareFileTime(&a.mtime, &b.mtime) >= 0) ? sCld : sCvd;
    else if (a.exists) newFile = sCld;
    else if (b.exists) newFile = sCvd;
    else return true;                       /* 影子目录里没有这个库：不动 live */

    const std::wstring newName = FileNameOf(newFile);
    const std::wstring lCld = JoinPath(g_cfg.dbDir, base + L".cld");
    const std::wstring lCvd = JoinPath(g_cfg.dbDir, base + L".cvd");
    DbStamp lc = DbStampOf(lCld), lv = DbStampOf(lCvd);

    /* 硬链接种子没被 freshclam 改动 -> 还是同一个文件，不用换 */
    DbStamp same = (newName == base + L".cld") ? lc : lv;
    if (DbSameStamp(DbStampOf(newFile), same)) return true;

    /* 先把 live 的旧变体挪走（备份），再把新文件挪进来。
       两次改名都在同一个卷上，各是微秒级；顺序保证任何时刻 live 里
       至少有一份可用的库，除非进程在这两步之间被强杀（启动时会恢复）。 */
    if (lc.exists)
    {
        if (!MoveFileW(lCld.c_str(), JoinPath(bak, base + L".cld").c_str()))
        {
            err = LS(L"无法备份旧库 ", L"cannot back up ") + FileNameOf(lCld);
            return false;
        }
        movedOut.push_back(lCld);
    }
    if (lv.exists)
    {
        if (!MoveFileW(lCvd.c_str(), JoinPath(bak, base + L".cvd").c_str()))
        {
            err = LS(L"无法备份旧库 ", L"cannot back up ") + FileNameOf(lCvd);
            return false;
        }
        movedOut.push_back(lCvd);
    }
    const std::wstring dst = JoinPath(g_cfg.dbDir, newName);
    if (!MoveFileW(newFile.c_str(), dst.c_str()))
    {
        err = LS(L"无法写入新库 ", L"cannot install ") + newName +
              LS(L"（文件被占用或磁盘只读）", L" (in use or read-only volume)");
        return false;
    }
    movedIn.push_back(dst);
    (*applied)++;
    return true;
}

/* 签名文件 / freshclam.dat 这类小文件：直接覆盖（几 KB，变没变都写一遍） */
static int DbCopyExtras()
{
    int n = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(JoinPath(DbStagingDir(), L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do
    {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring name = fd.cFileName;
        if (DbIsDbFile(name)) continue;      /* 库文件已经在 DbSwapOneBase 里换过 */
        std::wstring src = JoinPath(DbStagingDir(), name);
        std::wstring dst = JoinPath(g_cfg.dbDir, name);
        if (CopyFileW(src.c_str(), dst.c_str(), FALSE)) n++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

struct DbApplyInfo
{
    int applied;              /* 换进去的库文件数 */
    bool reloadOk;            /* clamd 收下了 RELOAD */
    bool rtActive;            /* 换库时实时防护是否在跑 */
    std::wstring clamdVer;    /* 重载后 clamd 报告的版本串 */
    std::wstring err;         /* 换库失败原因（已回滚） */
    DbApplyInfo() : applied(0), reloadOk(false), rtActive(false) {}
};

static DbApplyInfo DbApplyStaging()
{
    DbApplyInfo r;
    const std::wstring bak = DbBackupDir();
    DbRemoveTree(bak);
    EnsureDirW(bak);

    std::vector<std::wstring> movedOut, movedIn;
    std::wstring err;
    static const wchar_t* bases[3] = { L"daily", L"main", L"bytecode" };
    for (int i = 0; i < 3 && err.empty(); i++)
        DbSwapOneBase(bases[i], &r.applied, err, movedOut, movedIn);

    if (!err.empty())
    {
        /* 回滚：新文件退回影子目录，备份退回 live */
        for (size_t i = 0; i < movedIn.size(); i++)
            MoveFileW(movedIn[i].c_str(), JoinPath(DbStagingDir(), FileNameOf(movedIn[i])).c_str());
        for (size_t i = 0; i < movedOut.size(); i++)
            MoveFileW(JoinPath(bak, FileNameOf(movedOut[i])).c_str(), movedOut[i].c_str());
        r.applied = 0;
        r.err = err;
        LogLine(LS(L"[影子库] 换库失败，已回滚：", L"[Shadow] swap failed, rolled back: ") + err);
        return r;
    }

    int extras = DbCopyExtras();
    LogLine(LS(L"[影子库] 已换入 ", L"[Shadow] installed ") + WInt(r.applied) +
            LS(L" 个库文件，附带 ", L" database files, plus ") + WInt(extras) +
            LS(L" 个签名/状态文件", L" signature/state files"));

    /* 换完立刻让 clamd 重载：它后台载入新库，期间照常用旧库应答，防护不中断 */
    r.rtActive = RtIsActive();
    if (r.rtActive && r.applied > 0)
    {
        DWORD t0 = GetTickCount();
        r.reloadOk = RtReloadDatabase(&r.clamdVer);
        LogLine(LS(L"[实时防护] 已通知 clamd 重载病毒库（", L"[RT] asked clamd to reload the database (") +
                WInt((int)(GetTickCount() - t0)) + LS(L" ms，防护全程未停）", L" ms, protection never stopped)") +
                (r.reloadOk ? L"" : LS(L"：clamd 未应答，将在下次开启防护时生效", L": clamd did not answer; new database takes effect on next start")));
    }
    DbRemoveTree(bak);
    return r;
}

/* 7.8.5：磁盘上 daily 库的版本号（clamd 的 zVERSION 报的就是它的版本）。
   两代文件都在时以 .cld 为准（freshclam 拿到更新是一律写 .cld）。 */
static std::wstring DbDiskDailyVersion()
{
    static const wchar_t* names[2] = { L"daily.cld", L"daily.cvd" };
    for (int i = 0; i < 2; i++)
    {
        std::wstring p = JoinPath(g_cfg.dbDir, names[i]);
        if (!FileExistsW(p)) continue;
        std::wstring ver, tm;
        long long epoch = 0;
        if (ParseDbHeader(p, ver, tm, &epoch, NULL) && !TrimW(ver).empty()) return TrimW(ver);
    }
    return L"";
}

/* 7.8.5：本次没有换库时，确认 clamd 内存里的库和磁盘是同一版。
   --------------------------------------------------------------
   以前只看"换入文件数"：applied==0 就直接跳过重载。但上一次换库之后发的
   RELOAD 未必真的落地（clamd 忙、应答超时、载入失败都可能），那样磁盘是
   新库、内存还是旧库；此后每次升级都是"已是最新"，applied 永远 0，
   这个不一致就再也没人纠正，只能等 clamd 自己的 SelfCheck（默认 600 秒）
   或重启程序 —— 这中间是"看着在防护、其实用旧签名"的空窗。
   所以这里问一次 zVERSION（几毫秒，不发 RELOAD），版本不一致才补发一次。
   返回 true 表示确实补发过重载。 */
static bool DbReconcileClamdDb(std::wstring& note)
{
    note = LS(L"全程未中断（本次无需换库）", L"never interrupted (nothing to swap this time)");
    std::wstring disk = DbDiskDailyVersion();
    std::wstring mem;
    if (disk.empty() || !RtClamdDbVersion(&mem) || mem.empty())
    {
        LogLine(LS(L"[实时防护] 无法核对内存库版本（磁盘：", L"[RT] cannot verify in-memory database version (disk: ") +
                (disk.empty() ? std::wstring(L"-") : disk) + L"）");
        return false;
    }
    if (mem == disk)
    {
        LogLine(LS(L"[实时防护] 内存库与磁盘一致（", L"[RT] in-memory database matches disk (") + disk +
                LS(L"），跳过重载", L"), reload skipped"));
        return false;
    }

    LogLine(LS(L"[实时防护] 内存库 ", L"[RT] in-memory database ") + mem + LS(L" ≠ 磁盘 ", L" != disk ") + disk +
            LS(L"，补发一次重载", L"; reloading to catch up"));
    DWORD t0 = GetTickCount();
    std::wstring after;
    bool ok = RtReloadDatabase(&after);
    LogLine(LS(L"[实时防护] 补载入", L"[RT] catch-up reload ") +
            std::wstring(ok ? LS(L"已受理", L"accepted") : LS(L"未被接受", L"not accepted")) +
            LS(L"（", L" (") + WInt((int)(GetTickCount() - t0)) + LS(L" ms，防护未停）", L" ms, protection never stopped)"));
    note = ok ? LS(L"全程未中断，已补载入新库", L"never interrupted; missing reload applied")
              : LS(L"全程未中断（补载入未确认，clamd 自检会在 10 分钟内生效）",
                   L"never interrupted (catch-up reload unconfirmed; clamd SelfCheck applies it within 10 min)");
    return true;
}

/* 进程若在"旧库已挪走、新库还没挪进来"之间被强杀，live 会缺库。
   启动时把备份目录里还在的库恢复回来（正常情况下备份目录是空的）。 */
void DbRecoverInterruptedSwap()
{
    const std::wstring bak = DbBackupDir();
    if (!DirExistsW(bak)) return;

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(JoinPath(bak, L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    int restored = 0;
    do
    {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring name = fd.cFileName;
        if (!DbIsDbFile(name)) continue;
        std::wstring dst = JoinPath(g_cfg.dbDir, name);
        if (FileExistsW(dst)) continue;                 /* live 已经有同名库：备份是旧的，不用管 */
        if (MoveFileW(JoinPath(bak, name).c_str(), dst.c_str())) restored++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    if (restored > 0)
        LogLine(LS(L"[影子库] 上次升级在换库中途中断，已恢复 ", L"[Shadow] previous swap was interrupted; restored ") +
                WInt(restored) + LS(L" 个库文件", L" database files"));
    DbRemoveTree(bak);
}

void UpdateDatabase()
{
    /* 提示框开着的时候不要再起新任务：提示框的模态循环仍会派发托盘菜单消息，
       否则用户点"确定"之后会发现又有一个升级在后台跑 */
    if (NoticeActive()) return;
    if (JobRunning())
    {
        if (!g_silentJob)
            ShowNotice(g_hUi, LS(L"任务进行中", L"Task in progress"), LS(L"当前有任务正在运行，请先停止任务。", L"Another task is running. Stop it first."), false);
        else
            g_silentJob = false;
        return;
    }
    if (!FileExistsW(g_cfg.freshclamPath))
    {
        if (g_silentJob)
        {
            LogLine(LS(L"[提示] 未找到 freshclam.exe，跳过启动时自动升级。", L"[Info] freshclam.exe not found; skipping startup update."));
            g_silentJob = false;
            return;
        }
        std::wstring msg = LS(L"未找到 freshclam.exe：\n\n", L"freshclam.exe was not found:\n\n") + g_cfg.freshclamPath +
                           LS(L"\n\n是否现在设置 ClamAV 路径？", L"\n\nSet the ClamAV path now?");
        if (ShowConfirm(g_hUi, LS(L"未找到 freshclam", L"freshclam not found"), msg, LS(L"去设置…", L"Open settings..."), LS(L"取消", L"Cancel")))
            ShowSettingsDialog(g_hUi);
        return;
    }
    if (!FileExistsW(g_cfg.freshclamConf)) EnsureFreshclamConf(false);
    EnsureDirW(g_cfg.dbDir);
    DbRecoverInterruptedSwap();      /* 上次若在换库中途被强杀，先把备份里的库恢复回来 */

    /* 7.8.4：优先在影子目录里升级 —— live 库在整个下载/校验期间不动一个字节，
       实时防护照常查杀；只有在收尾换库时做两次改名 + 一次 RELOAD（不到一秒）。 */
    std::wstring dataDir = g_cfg.dbDir;
    s_updUsedStaging = false;
    {
        std::wstring stgErr;
        if (DbSeedStaging(stgErr))
        {
            s_updUsedStaging = true;
            dataDir = DbStagingDir();
        }
        else
        {
            LogLine(LS(L"[提示] 影子库目录不可用（", L"[Info] Shadow database folder unavailable (") + stgErr +
                    LS(L"），改为直接写入病毒库目录。", L"); writing the live database folder directly."));
        }
    }

    std::wstring args = L"--config=\"" + g_cfg.freshclamConf + L"\"";
    args += L" --datadir=\"" + dataDir + L"\"";

    g_scan.running = true;
    g_scan.mode = 5;
    g_scan.target = LS(L"升级病毒库", L"Update database");
    g_scan.startTick = GetTickCount();
    g_scan.errorCount = 0;   /* freshclam 输出的 ERROR / Can't 行计入这里，用来兜住"退出码 0 但其实失败" */
    /* 7.6.8：在线升级阶段进度（手动触发时底部进度条会按它显示；静默升级不显示） */
    g_scan.updPct = 1;
    g_scan.updStage = 0;
    g_scan.updTick = GetTickCount();
    g_scan.updText = LS(L"正在连接升级服务器…", L"Connecting to update server...");
    /* 7.6.9：升级前快照，供升级确认页做前后对比 */
    g_scan.updOldVer = g_scan.sigs.empty() ? g_cfg.cacheSigs : g_scan.sigs;
    g_scan.updOldTotal = SnapshotDbTotalSigs();
    if (g_scan.updOldTotal <= 0) g_scan.updOldTotal = _wtoi(g_cfg.cacheKnown.c_str());
    for (int i = 0; i < 3; i++) { g_scan.updDbStatus[i] = 0; g_scan.updDbSigs[i] = 0; }
    g_scan.updAnyUpdated = false;
    s_jobKind = 2;

    LogBeginSession(LS(L"升级病毒库", L"Update database"));
    LogLine(LS(L"==== 开始升级病毒库 ====", L"==== Database update started ===="));
    LogLine(LS(L"参数：", L"Arguments: ") + args);

    /* 7.8.3：手动升级开一个独立窗口（阶段打勾 / 打叉 + 中止按钮）。
       自动后台升级（启动 / 定时检查）不开窗，行为与 7.8.2 完全一致。 */
    bool uwOpen = (!g_silentJob) ? UpdWinCreate(g_hUi) : false;

    SetBusy(true);
    DWORD ujid = 0;
    if (!StartJob(g_cfg.freshclamPath, args, &ujid))
    {
        DWORD ue = JobLastError();
        LogLine(LS(L"[错误] 无法启动 freshclam.exe。", L"[Error] Cannot start freshclam.exe.") +
                (ue ? (LS(L"（", L" (") + Win32ErrText(ue) + L"）") : std::wstring()));
        g_scan.running = false;
        s_jobKind = 0;
        if (s_updUsedStaging) { DbRemoveTree(DbStagingDir()); s_updUsedStaging = false; }
        SetBusy(false);
        /* 启动失败也要给用户一个明确的提示（启动时的静默升级除外） */
        std::wstring msg = LS(L"无法启动 freshclam.exe，升级没有执行。\n\n程序路径：", L"Cannot start freshclam.exe; the update did not run.\n\nProgram path: ") +
                           g_cfg.freshclamPath +
                           LS(L"\n\n请检查文件是否存在、是否有执行权限，或到「工具 - 选项」里重新指定 ClamAV 路径。", L"\n\nCheck that the file exists and is executable, or set the ClamAV path again in Tools - Options.");
        if (!g_silentJob)
        {
            if (uwOpen)
            {
                /* 升级窗口已经开着：把失败写在窗口里（第一个阶段就红叉），不再叠一个提示框 */
                UpdateSummary none;
                UpdWinFinish(false, none, LS(L"无法启动 freshclam.exe，升级没有执行。\n\n请检查文件是否存在、是否有执行权限，或在「工具 → 选项设置」里重新指定 ClamAV 路径。",
                                            L"Cannot start freshclam.exe; the update did not run.\n\nCheck the file and permissions, or set the ClamAV path in Tools - Options."));
                UpdWinRun();
            }
            else
                ShowNotice(g_hUi, LS(L"病毒库升级未启动", L"Database update not started"), msg, true);
        }
        else
            LogLine(LS(L"[静默升级] 无法启动 freshclam.exe，已跳过。", L"[Silent update] Cannot start freshclam.exe; skipped."));
        g_silentJob = false;
        return;
    }
    s_curJobId = ujid;
    /* 升级已在跑：窗口进入自己的消息循环，直到用户点「关闭」。
       任务结束时 OnJobFinished 会把各阶段定格（成功全勾 / 失败红叉），不会关窗。 */
    if (uwOpen) UpdWinRun();
}

void StopScan()
{
    /* 7.8.3：升级的中止只走升级窗口里的按钮，主界面的停止/ Esc 一律不动升级 */
    if (g_scan.running && g_scan.mode == 5) return;
    if (!JobRunning()) return;
    s_chainAfterMem = false;   /* 用户主动停止：全面查杀不要再自动接全盘 */
    s_userStopped = true;
    LogLine(LS(L"[用户操作] 正在停止任务……", L"[User] Stopping the task..."));
    StopJob();
}

/* ==================================================================
   输出解析
   ================================================================== */
static int ParseIntAfter(const std::wstring& s, size_t pos)
{
    while (pos < s.size() && (s[pos] == L' ' || s[pos] == L':')) pos++;
    return _wtoi(s.c_str() + pos);
}

/* ------------------------------------------------------------------
   7.6.8：在线升级的阶段进度
   freshclam 固定按 daily → main → bytecode 的顺序处理病毒库，但输出里没有
   机器可读的字节级进度（CDN 也不保证 Content-Length），所以这里只按它明确
   说出的"在检查哪个库 / 正在下载 / 已是最新 / 已更新"推进阶段，把整段
   0..100 按固定比例切给各阶段；行里若自带 [ xx%]（下载 cvd 时会出现），
   就在该阶段区间内再细化。目的只是让用户看到"走到哪一步了"，不虚构字节数。
   ------------------------------------------------------------------ */
static int UpdLinePct(const std::wstring& t)
{
    size_t pct = t.find(L'%');
    if (pct == std::wstring::npos || pct == 0) return -1;
    size_t i = pct;
    while (i > 0 && t[i - 1] >= L'0' && t[i - 1] <= L'9') i--;
    if (i == pct) return -1;
    int v = _wtoi(t.substr(i, pct - i).c_str());
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    return v;
}

/* 把阶段 + 阶段文字落到 g_scan 上；真的变了才通知界面刷新（避免逐百分点重绘） */
static void UpdProgressSet(int stage, int innerPct, int full, const std::wstring& text)
{
    static const int base[5] = { 1, 6, 38, 72, 95 };   /* 连接 / daily / main / bytecode / 校验 */
    static const int span[5] = { 4, 32, 34, 23, 5 };
    if (stage < 0) stage = 0;
    if (stage > 4) stage = 4;
    int pct;
    if (full) pct = base[stage] + span[stage];
    else if (innerPct >= 0) pct = base[stage] + span[stage] * innerPct / 100;
    else pct = base[stage];
    if (pct < g_scan.updPct) pct = g_scan.updPct;     /* 进度只进不退 */
    if (pct > 100) pct = 100;
    bool changed = (pct != g_scan.updPct) || (text != g_scan.updText) || (stage != g_scan.updStage);
    g_scan.updPct = pct;
    g_scan.updStage = stage;
    g_scan.updText = text;
    g_scan.updTick = GetTickCount();
    if (changed && g_scan.running && g_scan.mode == 5 && !g_silentJob)
        UpdWinRefresh();      /* 7.8.3：进度画在独立的升级窗口里，主界面不再跟着刷 */
}

/* 升级输出里出现 daily / main / bytecode 三个库名之一时，给出阶段号 */
static int UpdStageOfLine(const std::wstring& t)
{
    if (t.find(L"daily.") != std::wstring::npos || t.find(L"daily-") != std::wstring::npos) return 1;
    if (t.find(L"main.") != std::wstring::npos || t.find(L"main-") != std::wstring::npos) return 2;
    if (t.find(L"bytecode.") != std::wstring::npos || t.find(L"bytecode-") != std::wstring::npos) return 3;
    return -1;
}

static void UpdProgressFromLine(const std::wstring& t)
{
    if (ContainsW(t, L"update process started"))
    {
        UpdProgressSet(0, -1, 0, LS(L"正在连接升级服务器…", L"Connecting to update server..."));
        return;
    }
    int stage = UpdStageOfLine(t);
    if (stage < 1) return;
    std::wstring name = (stage == 1) ? L"daily" : ((stage == 2) ? L"main" : L"bytecode");
    bool downloading = ContainsW(t, L"Downloading") || ContainsW(t, L"downloading");
    bool doneUpd = ContainsW(t, L"updated (");
    bool upToDate = ContainsW(t, L"up to date");

    std::wstring txt;
    if (g_lang == LANG_EN)
    {
        if (upToDate)          txt = name + L" database is up to date (" + WInt(stage) + L"/3)";
        else if (doneUpd)      txt = name + L" database updated (" + WInt(stage) + L"/3)";
        else if (downloading)  txt = L"Downloading " + name + L" database (" + WInt(stage) + L"/3)";
        else                   txt = L"Checking " + name + L" database (" + WInt(stage) + L"/3)";
    }
    else
    {
        if (upToDate)          txt = name + L" 病毒库已是最新（" + WInt(stage) + L"/3）";
        else if (doneUpd)      txt = name + L" 病毒库已更新（" + WInt(stage) + L"/3）";
        else if (downloading)  txt = L"正在下载 " + name + L" 病毒库（" + WInt(stage) + L"/3）";
        else                   txt = L"正在检查 " + name + L" 病毒库（" + WInt(stage) + L"/3）";
    }
    int inner = downloading ? UpdLinePct(t) : -1;
    bool full = upToDate || doneUpd;
    UpdProgressSet(stage, inner, full ? 1 : 0, txt);
    if (full && stage == 3)
        UpdProgressSet(4, -1, 0, LS(L"正在校验病毒库…", L"Verifying database..."));
}

static void ParseFreshclamLine(const std::wstring& t)
{
    /* daily.cld updated (version: 28212, sigs: 1234567, f-level: 90, builder: xxx)
       界面上的「病毒库版本」就是 daily 库的版本号。main.cvd（62）/ bytecode.cvd（335）
       的 version 字段是各自库的内部版本，位数完全不同，不能拿来覆盖，否则升级过程中
       顶部「病毒库」会从 28212 闪成 335 这种三位数（升级结束前一直停在那里）。 */
    size_t p = t.find(L"(version:");
    if (p != std::wstring::npos &&
        (t.find(L"daily.") != std::wstring::npos || t.find(L"daily-") != std::wstring::npos))
    {
        int v = ParseIntAfter(t, p + 9);
        if (v > 0) g_scan.sigs = WInt(v);
    }
    if (ContainsW(t, L"up to date")) g_scan.lastSummary = LS(L"病毒库已是最新", L"Virus database is up to date");
    if (ContainsW(t, L"updated (version")) g_scan.lastSummary = LS(L"病毒库已更新", L"Virus database updated");
    /* 7.6.9：记录 daily / main / bytecode 各自是「已是最新」还是「已更新」，以及 sigs 数 */
    {
        int idx = (t.find(L"daily.") != std::wstring::npos || t.find(L"daily-") != std::wstring::npos) ? 0 :
                  (t.find(L"main.") != std::wstring::npos || t.find(L"main-") != std::wstring::npos) ? 1 :
                  (t.find(L"bytecode.") != std::wstring::npos || t.find(L"bytecode-") != std::wstring::npos) ? 2 : -1;
        if (idx >= 0)
        {
            bool upToDate = ContainsW(t, L"up to date");
            bool upd = ContainsW(t, L"updated (version") || ContainsW(t, L"updated (");
            if (upToDate || upd)
            {
                g_scan.updDbStatus[idx] = upd ? 2 : 1;
                if (upd) g_scan.updAnyUpdated = true;
                size_t sp = t.find(L"sigs:");
                if (sp != std::wstring::npos)
                {
                    int n = ParseIntAfter(t, sp + 5);
                    if (n > 0) g_scan.updDbSigs[idx] = n;
                }
            }
        }
    }
    if (ContainsW(t, L"ERROR") || ContainsW(t, L"Can't")) g_scan.errorCount++;
    /* 7.6.8：阶段进度条 */
    UpdProgressFromLine(t);
}

/* ------------------------------------------------------------------
   clamscan 启动时的进度行：
   Loading:   10s, ETA:   0s [==============>] 3.63M/3.63M sigs
   Compiling:  2s, ETA:   0s [==============>]    41/41 tasks
   这些行用 \r 原地刷新，只把"进度跑满"的那一条写进运行日志
   ------------------------------------------------------------------ */
static bool ProgressDone(const std::wstring& t, const wchar_t* prefix,
                         const wchar_t* unit, const wchar_t* label)
{
    size_t plen = wcslen(prefix);
    size_t p = t.find(prefix);
    if (p == std::wstring::npos) return false;
    size_t u = t.find(unit, p + plen);
    if (u == std::wstring::npos) return false;

    std::wstring mid = t.substr(p + plen, u - p - plen);
    std::wstring cnt = mid;
    size_t br = mid.rfind(L']');
    if (br != std::wstring::npos) cnt = mid.substr(br + 1);
    cnt = TrimW(cnt);

    size_t sl = cnt.find(L'/');
    if (sl == std::wstring::npos) return false;
    std::wstring a = TrimW(cnt.substr(0, sl));
    std::wstring b = TrimW(cnt.substr(sl + 1));
    if (a.empty() || b.empty() || a != b) return false;   /* 还没跑满 */

    std::wstring dur;
    size_t comma = mid.find(L',');
    if (comma != std::wstring::npos) dur = TrimW(mid.substr(0, comma));

    std::wstring msg = LSW(L"", L"") + label + LS(L"：", L": ") + a + L"/" + b;
    if (!dur.empty()) msg += LS(L"（耗时 ", L" (") + dur + L")";
    LogLine(msg);
    return true;
}

/* 把 clamscan 输出里的常见英文行翻成中文（只用于显示，解析仍用原文） */
static std::wstring TranslateClamLine(const std::wstring& raw)
{
    std::wstring t = TrimW(raw);
    if (t.empty()) return raw;
    /* 英文界面：直接显示 clamscan 原文 */
    if (g_lang == LANG_EN) return raw;

    struct Pair { const wchar_t* en; const wchar_t* cn; };
    static const Pair map[] =
    {
        { L"----------- SCAN SUMMARY -----------", L"----------- 扫描结果汇总 -----------" },
        { L"Known viruses:",        L"已知病毒特征：" },
        { L"Engine version:",       L"引擎版本：" },
        { L"Scanned directories:",  L"扫描目录数：" },
        { L"Scanned files:",        L"已扫描文件：" },
        { L"Infected files:",       L"感染文件：" },
        { L"Data scanned:",         L"扫描数据量：" },
        { L"Data read:",            L"读取数据量：" },
        { L"Time:",                 L"耗时：" },
        { L"Start Date:",           L"开始时间：" },
        { L"End Date:",             L"结束时间：" },
        { L"Total errors:",         L"错误数：" },
    };
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
    {
        std::wstring k = map[i].en;
        if (t.size() >= k.size() && t.substr(0, k.size()) == k)
            return std::wstring(map[i].cn) + t.substr(k.size());
    }

    /* xxxx: OK / FOUND 行保持原样，方便和技术文档对照 */
    return raw;
}

void OnOutputLine(const std::wstring& line)
{
    /* 先截住进度条，避免几十条半成品刷屏；跑满时记一条可读日志 */
    if (ContainsW(line, L"Loading:") || ContainsW(line, L"Compiling:"))
    {
        if (!ProgressDone(line, L"Loading:", L"sigs", LS(L"病毒库加载", L"Loading virus database")))
            ProgressDone(line, L"Compiling:", L"tasks", LS(L"引擎编译", L"Compiling engine"));
        return;
    }
    std::wstring t = TrimW(line);
    if (t.empty()) return;

    /* 0) 逐文件结果（含进程映像）：/path/file: OK
                                /path/file: Win.Test.EICAR_HDB-1 FOUND
       这一行自己写日志（带 [扫描]/[进程]/[威胁] 前缀），不再走通用翻译 */
    if (TryFileResultLine(t)) return;

    LogLine(TranslateClamLine(line));

    /* 2) 扫描统计 */
    if (StartsWithW(t, L"Scanned files:"))     { g_scan.scannedFiles = s_baseScanned + ParseIntAfter(t, 14); return; }
    if (StartsWithW(t, L"Infected files:"))    { int n = ParseIntAfter(t, 15); if (n > g_scan.infectedFiles) g_scan.infectedFiles = n; return; }
    if (StartsWithW(t, L"Engine version:"))    { g_scan.engine = TrimW(t.substr(15)); return; }
    if (StartsWithW(t, L"Known viruses:"))     { g_scan.knownViruses = ParseIntAfter(t, 14); return; }
    if (StartsWithW(t, L"Total errors:"))      { g_scan.errorCount = ParseIntAfter(t, 13); return; }
    if (StartsWithW(t, L"Data scanned:"))      { g_scan.lastSummary = TrimW(t); return; }
    if (StartsWithW(t, L"Scanned directories:")) return;

    /* 3) 错误 */
    if (ContainsW(t, L"LibClamAV Error")) g_scan.errorCount++;

    /* 4) freshclam */
    if (s_jobKind == 2) ParseFreshclamLine(t);
}

/* ==================================================================
   任务结束
   ================================================================== */
void ApplyThreatActions(int forceAction /* -1 = 用设置里的默认方式 */)
{
    int mode = (forceAction >= 0) ? forceAction : g_cfg.action;
    if (g_threats.empty()) return;
    /* 7.6.7：自动隔离/删除可能一次命中几百条，逐条刷新会让界面长时间无响应 */
    BeginThreatBatch();
    QuarantineBatchBegin();
    for (size_t i = 0; i < g_threats.size(); i++)
    {
        if (!g_threats[i].action.empty()) continue;
        std::wstring act;
        if (mode == 1)
        {
            std::wstring err;
            if (QuarantineFile(g_threats[i].file, g_threats[i].name, err)) act = LS(L"已隔离", L"Quarantined");
            else act = LSW(L"隔离失败：", L"Quarantine failed: ") + err;
        }
        else if (mode == 2)
        {
            if (DeleteFileW(g_threats[i].file.c_str())) act = LS(L"已删除", L"Deleted");
            else act = LSW(L"删除失败：", L"Delete failed: ") + Win32ErrText(GetLastError());
        }
        else act = LS(L"仅报告", L"Reported");
        g_threats[i].action = act;
        UpdateThreatAction(g_threats[i].row, act);
        if (act != LS(L"仅报告", L"Reported")) LogLine(LS(L"[处理] ", L"[Action] ") + g_threats[i].file + L" -> " + act);
    }
    QuarantineBatchEnd();
    EndThreatBatch();
}

void OnJobFinished(DWORD exitCode, DWORD jobId)
{
    /* 8.2.0：完成消息按任务号核对。
       迟到的 DONE（上一任务刚被清掉、消息还在队列里）会把新任务提前结算，
       表现为"扫描还在跑、界面已经空闲"。号对不上就不收尾。 */
    if (jobId != 0 && s_curJobId != 0 && jobId != s_curJobId)
    {
        LogLine(LS(L"[任务] 忽略迟到的完成消息（任务号 ", L"[Job] Ignoring a stale completion message (job ") +
                WInt((int)jobId) + LS(L"，当前 ", L", current ") + WInt((int)s_curJobId) + L"）");
        return;
    }
    s_curJobId = 0;

    /* 8.2.0：主动中止的退出码是独立的，不再借 clamscan 的 1（= 发现威胁） */
    const bool procStopped = (exitCode == (DWORD)JOB_EXIT_STOPPED);
    bool wasScan = (s_jobKind == 1);
    bool wasUpdate = (s_jobKind == 2);
    bool userStopped = s_userStopped || (wasScan && procStopped);
    s_userStopped = false;
    s_jobKind = 0;
    g_scan.running = false;
    /* 8.0：清单统计随任务收尾，不再继续走目录 */
    ScanListEnd();
    /* 升级结束的提示框弹出期间，右下角的箭头动画继续播放，
       等用户点掉提示框再收工（见下面 wasUpdate 分支结尾的 SetBusy(false)） */
    if (!wasUpdate) SetBusy(false);
    /* 7.8.2：扫描期间汇总条是节流刷新的，收尾时补一次，保证显示的是最终数字 */
    FlushThreatSummary();

    DWORD elapsed = (GetTickCount() - g_scan.startTick) / 1000;

    if (wasScan)
    {
        /* 全面查杀的第 1 步（进程映像）结束了：不弹"查杀完成"，直接接第 2 步全盘。
           威胁清单和已扫文件数都保留，最后统一提示。 */
        if (s_chainAfterMem)
        {
            s_chainAfterMem = false;
            LogLine(LS(L"==== 第 1 步（进程映像）结束 ====", L"==== Step 1 (process images) finished ===="));
            LogLine(LS(L"用时：", L"Elapsed: ") + FormatDuration(elapsed));
            LogLine(LS(L"已扫描文件：", L"Files scanned: ") + WInt(g_scan.scannedFiles) +
                    LS(L"，发现威胁：", L", threats found: ") + WInt((int)g_threats.size()) +
                    LS(L"，错误：", L", errors: ") + WInt(g_scan.errorCount));

            std::vector<std::wstring> dv = FixedDrives();
            if (dv.empty()) dv.push_back(L"C:\\");
            std::wstring dt;
            for (size_t i = 0; i < dv.size(); i++)
            {
                if (i) dt += L"  ";
                dt += dv[i];
            }
            LogLine(LS(L"[全面查杀] 继续第 2 步：全盘扫描（", L"[Full scan] Step 2: all drives (") + dt + L")");
            SetStatusPart(0, LS(L"运行中", L"Working"));
            RefreshInfoPanel();
            StartScan(2, LSW(L"全面查杀 2/2：全盘扫描（", L"Full scan 2/2: all drives (") + dt + L")", dv, std::wstring(), true);
            return;
        }

        LogLine(LS(L"==== 扫描结束 ====", L"==== Scan finished ===="));
        LogLine(LS(L"用时：", L"Elapsed: ") + FormatDuration(elapsed));
        LogLine(LS(L"已扫描文件：", L"Files scanned: ") + WInt(g_scan.scannedFiles) +
                LS(L"，发现威胁：", L", threats found: ") + WInt((int)g_threats.size()) +
                LS(L"，错误：", L", errors: ") + WInt(g_scan.errorCount));
        /* 设置了"自动隔离/自动删除"时立刻处理；选"仅提示"时留给弹窗让用户选 */
        if (g_cfg.action == 1 || g_cfg.action == 2) ApplyThreatActions(-1);
        RefreshInfoPanel();

        /* 记住本次的特征总数，下次扫描开始时就能直接在日志里显示 */
        if (g_scan.knownViruses > 0)
        {
            std::wstring k = WInt(g_scan.knownViruses);
            if (g_cfg.cacheKnown != k)
            {
                g_cfg.cacheKnown = k;
                SaveSettings();
            }
        }

        std::wstring msg;
        bool warn = false;
        const bool hasThreats = (!g_threats.empty() || exitCode == 1);
        if (userStopped && !hasThreats)
        {
            /* 8.2.0：停止不再落进"发现威胁"分支。
               以前的判断顺序是 `exitCode == 1 || 有威胁`，而中止复用了退出码 1，
               于是按停止之后会写"扫描完成，发现 0 个威胁"，状态栏亮"发现威胁" */
            msg = LS(L"已按你的要求停止本次扫描。\n\n已扫描文件：", L"The scan was stopped at your request.\n\nFiles scanned: ") +
                  WInt(g_scan.scannedFiles) + LS(L"\n用时：", L"\nElapsed: ") + FormatDuration(elapsed);
        }
        else if (hasThreats)
        {
            msg = userStopped ? LS(L"扫描已停止，期间发现 ", L"Scan stopped; threats found:")
                              : LS(L"扫描完成，发现 ", L"Scan finished. Threats found: ");
            msg += WInt((int)g_threats.size()) + L".\n\n";
            int show = 0;
            for (size_t i = 0; i < g_threats.size() && show < 5; i++, show++)
                msg += L"- " + g_threats[i].name + L"\n  " + g_threats[i].file + L"\n";
            if ((int)g_threats.size() > show) msg += LS(L"…… 其余请在列表中查看。\n", L"... see the list for the rest.\n");
            warn = true;
        }
        else if (exitCode == 2)
        {
            msg = LS(L"扫描过程中出现错误，未能完成。\n请到日志中查看详情。", L"The scan could not complete due to errors.\nSee the log for details.");
            warn = true;
        }
        else
        {
            msg = LS(L"扫描完成，未发现威胁。\n\n已扫描文件：", L"Scan finished. No threats found.\n\nFiles scanned: ") + WInt(g_scan.scannedFiles) +
                  LS(L"\n用时：", L"\nElapsed: ") + FormatDuration(elapsed);
        }
        if (userStopped) SetStatusPart(0, LS(L"已停止", L"Stopped"));
        else SetStatusPart(0, hasThreats ? LS(L"发现威胁", L"Threats found") : LS(L"就绪", L"Ready"));
        if (warn && !g_threats.empty())
        {
            /* 有威胁时不弹窗：全部列在"查杀清单"里，点某一条再决定怎么处理 */
            LogLine(LS(L"[提示] 发现 ", L"[Info] Threats found: ") + WInt((int)g_threats.size()) +
                    LS(L" 个威胁，已在查杀清单中列出；点击清单条目可单独选择 隔离 / 删除 / 忽略。", L" - listed in the results. Click an entry to quarantine / delete / ignore it."));
            SetStatusPart(0, LSW(L"发现 ", L"Threats: ") + WInt((int)g_threats.size()) + LS(L" 个威胁，请在清单中处理", L" - handle them in the list"));
        }
        else if (!warn)
        {
            if (!ScanWinIsOpen())
                ShowNotice(g_hUi, userStopped ? LS(L"扫描已停止", L"Scan stopped") : LS(L"查杀完成", L"Scan finished"), msg, false);
        }
        else
        {
            if (!ScanWinIsOpen())
                ShowNotice(g_hUi, LS(L"查杀完成 · 出现问题", L"Scan finished with problems"), msg, true);
        }
        /* 8.0：有详情窗口时，结果统一呈现在窗口里（不再叠一个模态提示框） */
        if (ScanWinIsOpen())
            ScanWinFinish(exitCode != 2 || userStopped, userStopped,
                          (exitCode == 2 && !userStopped) ? msg : std::wstring());
        RefreshVersionInfoAsync();
    }
    else if (wasUpdate)
    {
        LogLine(LS(L"==== 升级结束 ====", L"==== Update finished ===="));
        LogLine(LS(L"用时：", L"Elapsed: ") + FormatDuration(elapsed));
        RefreshInfoPanel();
        RefreshDbFileInfo();
        std::wstring msg;
        /* 只看退出码会漏判：freshclam 遇到镜像连不上、部分库下载失败时
           仍可能返回 0，输出里却全是 ERROR / Can't download。
           这些行在 ParseFreshclamLine 里已经累计到 g_scan.errorCount，
           所以"退出码 0 + 有错误行"同样按升级失败提示。 */
        bool updFailed = (exitCode != 0) || (g_scan.errorCount > 0);
        /* 8.2.0：用户在升级窗口里点了"中止"——既不是成功也不是"出错"，
           文案要说清楚，也不要把内部退出码（0xE1）亮给用户看 */
        const bool updStopped = (exitCode == (DWORD)JOB_EXIT_STOPPED);
        UpdateSummary sum;
        std::wstring rtNote;          /* 7.8.4：结果页「实时防护」那一行 */
        std::wstring swapFailMsg;     /* 7.8.4：换库失败时的专用提示 */
        if (!updFailed)
        {
            /* 7.8.4：先换库再统计 —— 影子目录里的新库这时才进入 live 目录，
               clamd 收到 RELOAD 后在后台载入，实时防护全程没停过。 */
            DbApplyInfo ap;
            if (s_updUsedStaging)
            {
                g_scan.updText = LS(L"正在应用新病毒库（实时防护不中断）…",
                                    L"Installing the new database (protection stays on)...");
                DbApplyInfo ai = DbApplyStaging();
                ap = ai;
                if (!ap.err.empty())
                {
                    updFailed = true;
                    swapFailMsg = LS(L"新病毒库已下载并校验完成，但替换本机库文件失败：\n", L"The new database was downloaded and verified, but installing it failed:\n") +
                                  ap.err +
                                  LS(L"\n\n原有病毒库没有被改动。请关闭正在扫描的任务或重启程序后重试。",
                                     L"\n\nThe existing database was left untouched. Stop any running task or restart the app, then retry.");
                    msg = swapFailMsg;
                    LogLine(LS(L"[错误] 换库失败：", L"[Error] Installing the database failed: ") + ap.err);
                }
                else
                {
                    if (ap.applied == 0)
                    {
                        /* 7.8.5：没换库也要对数 —— 上次的重载可能没落地 */
                        if (ap.rtActive) DbReconcileClamdDb(rtNote);
                        else
                            rtNote = LS(L"未开启（新库将在下次开启防护时生效）", L"off (the new database loads when protection is next started)");
                    }
                    else if (!ap.rtActive)
                        rtNote = LS(L"未开启（切换到新库，下次开启防护时生效）",
                                    L"off (switched to the new database; active on next start)");
                    else if (ap.reloadOk)
                        rtNote = LS(L"全程未中断，已就地载入新库", L"never interrupted; new database loaded in place");
                    else
                        rtNote = LS(L"全程未中断（重载未确认，clamd 自检会在 10 分钟内生效）",
                                    L"never interrupted (reload unconfirmed; clamd SelfCheck applies it within 10 min)");
                }
            }
            else
            {
                /* 退回老做法（直接写 live 目录）时，这里至少让 clamd 重新载入一次 */
                ap.rtActive = RtIsActive();
                if (ap.rtActive) ap.reloadOk = RtReloadDatabase(&ap.clamdVer);
                rtNote = ap.rtActive
                    ? LS(L"已通知重新载入新库", L"asked to reload the new database")
                    : LS(L"未开启（新库将在下次开启防护时生效）", L"off (the new database loads when protection is next started)");
            }
        }
        if (!updFailed)
        {
            std::wstring ver = g_scan.sigs.empty() ? g_cfg.cacheSigs : g_scan.sigs;
            std::wstring oldVer = g_scan.updOldVer.empty() ? g_cfg.cacheSigs : g_scan.updOldVer;
            std::wstring dat = g_scan.sigDate.empty() ? g_cfg.cacheSigDate : g_scan.sigDate;
            /* 7.6.9：升级刚结束时异步探测可能还没回来，直接读一次新库文件头拿库时间 */
            std::wstring hdrDat = CurrentDbDateFromHeader();
            if (!hdrDat.empty()) dat = hdrDat;
            if (ver.empty()) ver = L"-";
            if (oldVer.empty()) oldVer = ver;
            if (dat.empty()) dat = L"-";

            int newTotal = 0;
            for (int i = 0; i < 3; i++) if (g_scan.updDbStatus[i] > 0) newTotal += g_scan.updDbSigs[i];
            /* 升级后以磁盘上的库文件头为准（和升级前的快照同源，delta 才可比） */
            int hdrTotal = SnapshotDbTotalSigs();
            if (hdrTotal > 0) newTotal = hdrTotal;
            if (newTotal <= 0) newTotal = g_scan.updOldTotal;
            int oldTotal = g_scan.updOldTotal;
            int delta = (oldTotal > 0 && newTotal > 0) ? (newTotal - oldTotal) : 0;
            if (delta < 0) delta = 0;
            bool anyUpdated = g_scan.updAnyUpdated;
            if (newTotal > 0)
            {
                std::wstring k = WInt(newTotal);
                if (g_cfg.cacheKnown != k) { g_cfg.cacheKnown = k; SaveSettings(); }
            }

            msg = LS(L"病毒库检查/更新完成，当前已是最新版本。\n\n病毒库版本：", L"Virus database is up to date.\n\nDatabase version: ") + ver +
                  LS(L"\n库更新时间：", L"\nUpdated: ") + dat;

            /* 结构化总结：升级确认页 */
            sum.title = LS(L"病毒库升级完成", L"Database update complete");
            sum.updated = anyUpdated;
            sum.hasVersionCard = true;
            sum.highlightFirst = anyUpdated && delta > 0;
            sum.oldVer = FormatThousands(_wtoi(oldVer.c_str()));
            sum.newVer = FormatThousands(_wtoi(ver.c_str()));
            if (sum.oldVer.empty() || sum.oldVer == L"0") sum.oldVer = oldVer;
            if (sum.newVer.empty() || sum.newVer == L"0") sum.newVer = ver;
            if (!anyUpdated)
                sum.deltaText = LS(L"±0 种", L"±0 sigs");
            else if (delta > 0)
                sum.deltaText = L"+" + FormatThousands(delta) + LS(L" 种", L" sigs");
            else
                sum.deltaText = LS(L"已更新", L"Updated");
            sum.headline = anyUpdated ? LS(L"病毒库已更新到最新版本", L"Virus database updated to the latest version")
                                      : LS(L"病毒库已是最新版本", L"Virus database is already up to date");
            sum.subline = anyUpdated
                ? LS(L"本次升级已通过官方镜像完成更新，新病毒库已立即生效。", L"Updated from the update source; the new database is active now.")
                : LS(L"已连接官方更新源检查完成，无需下载新内容。", L"Checked the update source; nothing needs to be downloaded.");

            UpdateSummaryRow r;
            /* 1) 新增查杀病毒（特征）数 */
            r.key = LS(L"新增查杀病毒", L"New signatures");
            if (oldTotal > 0 && newTotal > 0)
            {
                if (delta > 0)
                    r.val = L"+" + FormatThousands(delta) + LS(L" 种（本次新增可查杀病毒特征）", L" signatures (newly added detection signatures)");
                else if (anyUpdated)
                    r.val = LS(L"0 种（特征数量未变化）", L"0 signatures (count unchanged)");
                else
                    r.val = LS(L"0 种（病毒库已是最新）", L"0 signatures (database is already up to date)");
            }
            else
            {
                r.val = anyUpdated ? LS(L"已完成更新（无法获取升级前特征数）", L"Updated (previous signature count unavailable)")
                                   : LS(L"0 种（病毒库已是最新）", L"0 signatures (database is already up to date)");
            }
            sum.rows.push_back(r);

            /* 2) 实时防护：换库过程中有没有停过（7.8.4 的核心卖点） */
            r.key = LS(L"实时防护", L"Real-time protection");
            r.val = rtNote.empty() ? LS(L"-", L"-") : rtNote;
            sum.rows.push_back(r);

            /* 3) 各库状态 */
            r.key = LS(L"更新内容", L"Components");
            {
                static const wchar_t* dbn[3] = { L"daily.cvd", L"main.cvd", L"bytecode.cvd" };
                std::wstring line;
                for (int i = 0; i < 3; i++)
                {
                    if (g_scan.updDbStatus[i] <= 0) continue;
                    if (!line.empty()) line += L" · ";
                    line += dbn[i];
                    if (g_scan.updDbStatus[i] == 2) line += LS(L" 已更新", L" updated");
                    else line += LS(L" 已是最新", L" up to date");
                }
                if (line.empty()) line = LS(L"已连接更新源检查完成", L"Update source checked");
                r.val = line;
            }
            sum.rows.push_back(r);

            /* 4) 特征库总量 */
            r.key = LS(L"特征库总量", L"Total signatures");
            r.val = newTotal > 0 ? (FormatThousands(newTotal) + LS(L" 条", L" signatures")) : L"-";
            sum.rows.push_back(r);

            /* 5) 库更新时间 */
            r.key = LS(L"库更新时间", L"Database updated");
            r.val = DateCn(dat);
            sum.rows.push_back(r);

            /* 6) 扫描引擎 */
            r.key = LS(L"扫描引擎", L"Scan engine");
            r.val = L"ClamAV " + (g_scan.engine.empty() ? std::wstring(L"-") : g_scan.engine);
            sum.rows.push_back(r);

            /* 7) 升级用时 */
            r.key = LS(L"升级用时", L"Elapsed");
            r.val = FormatDuration(elapsed);
            sum.rows.push_back(r);

            sum.footer = LS(L"* 统计来自本次 freshclam 升级输出", L"* Figures from this freshclam update output");
        }
        else
        {
            if (updStopped)
            {
                msg = LS(L"已按你的要求中止本次升级。\n\n已下载的部分不会被启用，本机病毒库保持原样。",
                         L"The update was aborted at your request.\n\nAnything downloaded is discarded; the local database is unchanged.");
                g_scan.lastSummary = LS(L"升级已中止", L"Update aborted");
            }
            else
            {
                if (msg.empty())
                {
                    msg = LS(L"病毒库升级未成功", L"Database update failed");
                    if (exitCode != 0)
                        msg += LS(L"（退出码 ", L" (exit code ") + WInt((int)exitCode) + L"）";
                    msg += L"。\n\n";
                    if (g_scan.errorCount > 0)
                        msg += LS(L"本次升级日志中有 ", L"The update log contains ") + WInt(g_scan.errorCount) +
                               LS(L" 条错误/下载失败记录，通常是镜像地址无法访问或网络不通。\n", L" error/download-failure lines; the mirror is usually unreachable or the network is down.\n");
                    msg += LS(L"可尝试：\n1) 检查本机网络；\n2) 在「工具 - 升级病毒库 - 编辑 freshclam.conf」里换一个可用的镜像地址；\n3) 详细信息见运行日志。",
                              L"Try: \n1) Check the network;\n2) pick another mirror in Tools - Update - Edit freshclam.conf;\n3) see the run log for details.");
                }
                g_scan.lastSummary = LS(L"升级失败", L"Update failed");
            }
        }
        /* 失败时先把可能还在跑的 freshclam 结束掉：否则用户点掉提示框以后，
           后台还会继续下载/重试，看起来像"升级没有终止" */
        if (updFailed && JobRunning())
        {
            StopJob();
            LogLine(LS(L"[提示] 升级已失败，已终止仍在运行的 freshclam.exe。", L"[Info] Update failed; the running freshclam.exe was terminated."));
        }
        /* 7.6.8：收尾进度条——成功推到 100% 显示「升级完成」，失败也停在 100% 但标红
           7.8.3：主界面不再画进度条，这里只更新状态值供窗口取用 */
        int stopStage = g_scan.updStage;   /* 7.8.3：记下真实停在哪一阶段，窗口用它标叉 */
        g_scan.updPct = 100;
        g_scan.updStage = 4;
        g_scan.updText = updStopped ? LS(L"升级已中止", L"Update aborted")
                        : updFailed ? LS(L"升级失败", L"Update failed")
                                    : LS(L"病毒库升级完成", L"Database update complete");
        g_scan.updTick = GetTickCount();
        SetUpdateBarFailed(updFailed && !updStopped);
        RefreshUpdateProgressUi();
        /* 7.8.3：手动升级开着自己的窗口时，把结果定格在窗口里（勾/叉 + 关键数字），不再叠提示框；
           自动后台升级（没开窗）保持原来的行为：失败弹框，成功静默记日志。 */
        if (UpdWinIsOpen() && !g_silentJob)
        {
            std::wstring winMsg;
            if (updStopped)
            {
                winMsg = LS(L"已按你的要求中止本次升级。\n下载中的文件已丢弃，本机病毒库没有变动。",
                            L"The update was aborted at your request.\nPartial downloads were discarded; the local database is unchanged.");
            }
            else if (updFailed && !swapFailMsg.empty())
            {
                winMsg = swapFailMsg;
            }
            else if (updFailed)
            {
                winMsg = LS(L"升级没有完成", L"The update did not finish");
                if (exitCode != 0) winMsg += LS(L"（退出码 ", L" (exit code ") + WInt((int)exitCode) + L"）";
                winMsg += LS(L"。\n", L".\n");
                if (g_scan.errorCount > 0)
                    winMsg += LS(L"本次输出里有 ", L"The output contains ") + WInt(g_scan.errorCount) +
                               LS(L" 条错误 / 下载失败记录，通常是镜像地址不可用或网络不通。\n",
                                  L" error / download-failure lines; the mirror is usually unreachable or the network is down.\n");
                winMsg += LS(L"建议：检查网络，或在「更新 → 编辑 freshclam.conf」里换一个镜像；详细记录见今日日志。",
                             L"Try: check the network, or pick another mirror in Update - Edit freshclam.conf; see today's log for details.");
            }
            UpdWinFinish(!updFailed, sum, winMsg, stopStage);
        }
        else
        {
            /* 失败一律弹框：启动时的静默升级失败也要让人知道，
               否则用户会觉得"点了没反应"；成功时弹结构化升级总结确认页 */
            if (updFailed)
                ShowNotice(g_hUi, LS(L"病毒库升级未完成", L"Database update incomplete"), msg, true);
            else
                ShowUpdateSummaryNotice(g_hUi, sum);
        }
        if (g_silentJob)
            LogLine(LS(L"[静默升级] ", L"[Silent update] ") + msg);
        g_silentJob = false;
        /* 7.8.4：影子目录用完即删（成功时剩的是硬链接残骸，失败/中止时是半份下载） */
        if (s_updUsedStaging)
        {
            DbRemoveTree(DbStagingDir());
            DbRemoveTree(DbBackupDir());
            s_updUsedStaging = false;
        }
        /* 关掉提示框之后再确认一次空闲状态，避免界面残留"升级中" */
        g_scan.running = false;
        SetBusy(false);
        InvalidateRect(g_hUi, NULL, FALSE);
        RefreshDbFileInfo();
        RefreshVersionInfoAsync();
    }
    SetStatusPart(0, LS(L"就绪", L"Ready"));
    RefreshInfoPanel();

    /* 静默标记只在"后台自动任务"这一轮里有效，任务一结束就复位，
       否则后续手动操作的提示框会被它一直压住，出现"失败却不弹框" */
    g_silentJob = false;

    /* 7.6.7：扫描期间挂起的整表排序，到这里统一补一次 */
    ApplyPendingThreatSort();
}

/* ==================================================================
   版本 / 病毒库信息探测
   ================================================================== */
/* 7.6.7：版本探测的单飞/节流状态（定义必须早于探测线程） */
static LONG  s_verBusy = 0;
static DWORD s_verLast = 0;

struct ProbeCtx { int dummy; };

static DWORD WINAPI VersionProbeThread(LPVOID)
{
    VerInfo* vi = new VerInfo;
    vi->ok = false;
    std::wstring out;
    DWORD code = 0;
    bool ran = false;
    /* 启动瞬间 clamscan 可能还没准备好，最多尝试 3 次 */
    for (int attempt = 0; attempt < 3; attempt++)
    {
        if (attempt > 0) Sleep(1200);
        out.clear();
        /* 7.0：带上库与证书目录，--version 才会输出 "1.5.5/28210/时间"；
           否则引擎找不到库只回一行 "ClamAV 1.5.5"，签名数与库时间全空 */
        std::wstring vargs;
        if (!g_cfg.dbDir.empty()) vargs += L"--database=\"" + g_cfg.dbDir + L"\" ";
        if (EngineSupports(L"CVDCertsDirectory"))
            vargs += L"--cvdcertsdir=\"" + CertsDirPath() + L"\" ";
        vargs += L"--version";
        ran = RunCapture(g_cfg.clamscanPath, vargs, out, 20000, &code);
        if (!ran)
        {
            /* 退而求其次：用 freshclam 读取库版本 */
            ran = RunCapture(g_cfg.freshclamPath, L"--version", out, 20000, &code);
        }
        if (ran && !TrimW(out).empty()) break;
    }
    vi->raw = TrimW(out);
    if (ran && !vi->raw.empty())
    {
        std::wstring first = SplitLines(vi->raw).size() ? SplitLines(vi->raw)[0] : vi->raw;
        /* 形如： ClamAV 1.4.2/27555/Wed Dec 10 09:12:33 2025 */
        size_t sp = first.find(L' ');
        std::wstring rest = (sp == std::wstring::npos) ? first : first.substr(sp + 1);
        std::vector<std::wstring> parts = SplitW(rest, L'/');
        if (parts.size() >= 1) vi->engine = TrimW(parts[0]);
        if (parts.size() >= 2) vi->sigs = TrimW(parts[1]);
        if (parts.size() >= 3)
        {
            std::wstring d = TrimW(parts[2]);
            vi->sigDate = NormalizeDateW(d);
        }
        vi->ok = !vi->engine.empty();
    }
    if (g_hUi) PostMessageW(g_hUi, WM_APP_VERINFO, 0, (LPARAM)vi);
    else delete vi;
    InterlockedExchange(&s_verBusy, 0);      /* 7.6.7：放行下一次探测 */
    return 0;
}

/* 7.6.7：版本探测加单飞 + 最小间隔。
   以前每次调用都起一个线程跑 clamscan --version（每次要加载 3.6M 条特征，
   最多 3 次 ×20 秒重试）。而它在启动、扫描结束、升级结束、切引擎后都会被调，
   一旦连着触发，就是好几个 clamscan 同时在啃磁盘和内存。 */
void RefreshVersionInfoAsync()
{
    if (InterlockedCompareExchange(&s_verBusy, 1, 0) != 0) return;   /* 已有探测在跑 */
    DWORD now = GetTickCount();
    if (s_verLast != 0 && (DWORD)(now - s_verLast) < 3000)
    {
        InterlockedExchange(&s_verBusy, 0);    /* 刚探过，节流 */
        RefreshDbFileInfo();
        return;
    }
    s_verLast = now;

    DWORD tid = 0;
    HANDLE h = CreateThread(NULL, 0, VersionProbeThread, NULL, 0, &tid);
    if (h) CloseHandle(h);
    else InterlockedExchange(&s_verBusy, 0);
    RefreshDbFileInfo();
}

/* ------------------------------------------------------------------
   离线读取版本信息（不启动任何进程，启动瞬间就能显示）
   ------------------------------------------------------------------ */
static std::wstring ExeFileVersion(const std::wstring& path)
{
    std::wstring out;
    if (path.empty() || !FileExistsW(path)) return out;
    std::vector<wchar_t> pbuf(path.begin(), path.end());
    pbuf.push_back(0);
    DWORD dummy = 0;
    DWORD sz = GetFileVersionInfoSizeW(&pbuf[0], &dummy);
    if (sz == 0) return out;
    std::vector<BYTE> buf(sz);
    if (!GetFileVersionInfoW(&pbuf[0], 0, sz, &buf[0])) return out;
    VS_FIXEDFILEINFO* fi = NULL;
    UINT len = 0;
    if (!VerQueryValueW(&buf[0], L"\\", (void**)&fi, &len) || !fi) return out;
    if (fi->dwSignature != 0xFEEF04BD) return out;
    int a = (int)HIWORD(fi->dwFileVersionMS);
    int b = (int)LOWORD(fi->dwFileVersionMS);
    int c = (int)HIWORD(fi->dwFileVersionLS);
    out = WInt(a) + L"." + WInt(b) + L"." + WInt(c);
    return out;
}

/* 解析 CVD/CLD 文件头： ClamAV-VDB:10 Dec 2026 06-26 +0000:28207:355835:90:...:epoch */
static bool ParseDbHeader(const std::wstring& path, std::wstring& ver,
                          std::wstring& timeStr, long long* epoch, int* sigsOut)
{
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    char buf[512];
    ZeroMemory(buf, sizeof(buf));
    size_t n = fread(buf, 1, 511, f);
    fclose(f);
    if (n < 24) return false;
    if (strncmp(buf, "ClamAV-VDB:", 11) != 0) return false;

    /* 按 ':' 切分 */
    std::vector<std::string> f2;
    std::string cur;
    for (size_t i = 11; i < n; i++)
    {
        if (buf[i] == '\n' || buf[i] == '\r') break;
        if (buf[i] == ':') { f2.push_back(cur); cur.clear(); }
        else cur += buf[i];
    }
    if (!cur.empty()) f2.push_back(cur);
    if (f2.size() < 3) return false;

    std::wstring tm, vs;
    for (size_t i = 0; i < f2[0].size(); i++) tm += (wchar_t)f2[0][i];
    for (size_t i = 0; i < f2[1].size(); i++) vs += (wchar_t)f2[1][i];
    if (TrimW(vs).empty()) return false;

    ver = TrimW(vs);
    if (timeStr.empty()) timeStr = TrimW(tm);
    if (epoch && f2.size() >= 2)
    {
        std::string last = f2[f2.size() - 1];
        while (!last.empty() && (last[0] == ' ')) last.erase(0, 1);
        *epoch = _atoi64(last.c_str());
    }
    /* 7.6.9：第三个字段是库内特征（签名）数 */
    if (sigsOut)
    {
        *sigsOut = (f2.size() >= 3) ? atoi(f2[2].c_str()) : 0;
        if (*sigsOut < 0) *sigsOut = 0;
    }
    return true;
}

/* 7.6.9：升级前快照——读当前三个库文件头里的特征数并求和（读不到返回 0） */
static int SnapshotDbTotalSigs()
{
    static const wchar_t* groups[3][2] = {
        { L"daily.cld", L"daily.cvd" },
        { L"main.cld",  L"main.cvd"  },
        { L"bytecode.cld", L"bytecode.cvd" }
    };
    int total = 0;
    for (int g = 0; g < 3; g++)
    {
        for (int k = 0; k < 2; k++)
        {
            std::wstring p = JoinPath(g_cfg.dbDir, groups[g][k]);
            if (!FileExistsW(p)) continue;
            std::wstring ver, tm;
            long long epoch = 0;
            int sigs = 0;
            if (ParseDbHeader(p, ver, tm, &epoch, &sigs))
            {
                total += sigs;
                break;   /* 同一个库 .cld/.cvd 只算一次 */
            }
        }
    }
    return total;
}

/* 7.6.9：升级后重新读一次库文件头里的库时间（优先 daily 库） */
static std::wstring CurrentDbDateFromHeader()
{
    static const wchar_t* names[] = { L"daily.cld", L"daily.cvd", L"main.cld", L"main.cvd",
                                      L"bytecode.cvd", L"bytecode.cld" };
    for (int i = 0; i < 6; i++)
    {
        std::wstring p = JoinPath(g_cfg.dbDir, names[i]);
        if (!FileExistsW(p)) continue;
        std::wstring ver, tm;
        long long epoch = 0;
        if (!ParseDbHeader(p, ver, tm, &epoch, NULL)) continue;
        if (epoch > 0)
        {
            time_t t = (time_t)epoch;
            struct tm* lt = localtime(&t);
            if (lt)
            {
                wchar_t b[64];
                wcsftime(b, 64, L"%Y-%m-%d %H:%M", lt);
                return b;
            }
        }
        if (!tm.empty()) return tm;
    }
    return L"";
}

void LoadOfflineVerInfo()
{
    /* 引擎版本：读 clamscan.exe 的文件版本资源 */
    if (g_scan.engine.empty())
    {
        std::wstring v = ExeFileVersion(g_cfg.clamscanPath);
        if (v.empty()) v = ExeFileVersion(g_cfg.freshclamPath);
        if (!v.empty()) g_scan.engine = v;
    }

    /* 病毒库版本：读 daily/main 库文件头 */
    const wchar_t* names[] = { L"daily.cld", L"daily.cvd", L"main.cld", L"main.cvd",
                               L"bytecode.cvd", L"bytecode.cld" };
    for (int i = 0; i < 6; i++)
    {
        std::wstring p = JoinPath(g_cfg.dbDir, names[i]);
        if (!FileExistsW(p)) continue;
        std::wstring ver, tm;
        long long epoch = 0;
        if (!ParseDbHeader(p, ver, tm, &epoch, NULL)) continue;
        if (g_scan.sigs.empty()) g_scan.sigs = ver;
        if (g_scan.sigDate.empty())
        {
            if (epoch > 0)
            {
                time_t t = (time_t)epoch;
                struct tm* lt = localtime(&t);
                if (lt)
                {
                    wchar_t b[64];
                    wcsftime(b, 64, L"%Y-%m-%d %H:%M", lt);
                    g_scan.sigDate = b;
                }
            }
            if (g_scan.sigDate.empty()) g_scan.sigDate = tm;
        }
        if (!g_scan.sigs.empty() && !g_scan.sigDate.empty()) break;
    }
}

void RefreshDbFileInfo()
{    if (g_scan.sigDate.empty() || g_scan.sigDate == L"-")
    {
        const wchar_t* names[] = { L"daily.cld", L"daily.cvd", L"main.cvd", L"main.cld", L"bytecode.cvd" };
        FILETIME best;
        ZeroMemory(&best, sizeof(best));
        bool has = false;
        for (int i = 0; i < 5; i++)
        {
            std::wstring p = JoinPath(g_cfg.dbDir, names[i]);
            WIN32_FILE_ATTRIBUTE_DATA fad;
            if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) continue;
            if (!has || CompareFileTime(&fad.ftLastWriteTime, &best) > 0)
            {
                best = fad.ftLastWriteTime;
                has = true;
            }
        }
        if (has) g_scan.sigDate = FormatFileTimeW(best);
    }
}

/* ==================================================================
   隔离区
   ================================================================== */
static std::wstring QuarIndexPath()
{
    return JoinPath(g_cfg.quarantineDir, L"index.txt");
}

/* ------------------------------------------------------------------
   7.6.7：隔离区索引改成"内存副本 + 脏标记"
   ------------------------------------------------------------------
   以前每隔离一个文件都要：读整个 index.txt → 解析 → push_back → 整个重写。
   批量处置 N 个文件就是 N 次全量读写，500 个文件能把 UI 线程按住几十秒。
   现在：索引在内存里只有一份，改动只置脏；单次操作结束立刻落盘，
   批量处置时由 QuarantineBatchBegin/End 合并成一次写盘。
   写盘本身换成原子写（.tmp + MoveFileEx），断电不会把索引变成空文件。 */
static std::vector<QuarEntry> s_quarCache;
static bool   s_quarValid = false;
static bool   s_quarDirty = false;
static int    s_quarBatch = 0;
static std::wstring s_quarDirCached;   /* 隔离目录被改过就重新读盘 */

std::vector<QuarEntry> LoadQuarantine()
{
    if (s_quarValid && s_quarDirCached == g_cfg.quarantineDir) return s_quarCache;

    s_quarCache.clear();
    s_quarDirCached = g_cfg.quarantineDir;
    s_quarValid = true;
    s_quarDirty = false;

    std::wstring text = ReadTextFileW(QuarIndexPath());
    std::vector<std::wstring> lines = SplitLines(text);
    for (size_t i = 0; i < lines.size(); i++)
    {
        if (TrimW(lines[i]).empty()) continue;
        std::vector<std::wstring> f = SplitW(lines[i], L'\t');
        if (f.size() < 3) continue;          /* 半截行（断电/磁盘满）直接跳过，不影响其它条目 */
        QuarEntry e;
        e.id = f[0];
        e.origPath = f[1];
        e.threat = f[2];
        e.when = (f.size() > 3) ? f[3] : L"";
        s_quarCache.push_back(e);
    }
    return s_quarCache;
}

void FlushQuarantine()
{
    if (!s_quarDirty) return;
    EnsureDirW(g_cfg.quarantineDir);
    std::wstring text;
    for (size_t i = 0; i < s_quarCache.size(); i++)
    {
        text += s_quarCache[i].id + L"\t" + s_quarCache[i].origPath + L"\t" +
                s_quarCache[i].threat + L"\t" + s_quarCache[i].when + L"\r\n";
    }
    if (WriteFileBytesAtomic(QuarIndexPath(), WideToUtf8(text))) s_quarDirty = false;
}

void QuarantineBatchBegin() { s_quarBatch++; }

void QuarantineBatchEnd()
{
    if (s_quarBatch > 0) s_quarBatch--;
    if (s_quarBatch == 0) FlushQuarantine();
}

static std::wstring NewQuarId()
{
    std::wstring base = NowString(L"%Y%m%d-%H%M%S");
    std::wstring id = base;
    int n = 1;
    while (FileExistsW(JoinPath(g_cfg.quarantineDir, id + L".qtn")))
    {
        n++;
        id = base + L"-" + WInt(n);
    }
    return id;
}

bool QuarantineFile(const std::wstring& file, const std::wstring& threat, std::wstring& err)
{
    err.clear();
    if (!FileExistsW(file)) { err = LS(L"文件不存在", L"File not found"); return false; }
    if (!EnsureDirW(g_cfg.quarantineDir)) { err = LS(L"无法创建隔离区目录", L"Cannot create the quarantine folder"); return false; }

    std::wstring id = NewQuarId();
    std::wstring dest = JoinPath(g_cfg.quarantineDir, id + L".qtn");
    if (!MoveFileExW(file.c_str(), dest.c_str(), MOVEFILE_COPY_ALLOWED))
    {
        err = Win32ErrText(GetLastError());
        return false;
    }
    LoadQuarantine();                    /* 确保缓存已就绪（隔离目录变过会重读） */
    QuarEntry e;
    e.id = id;
    e.origPath = file;
    e.threat = threat;
    e.when = NowString(L"%Y-%m-%d %H:%M");
    s_quarCache.push_back(e);
    s_quarDirty = true;
    if (s_quarBatch == 0) FlushQuarantine();
    return true;
}

static bool FindQuar(const std::vector<QuarEntry>& v, const std::wstring& id, size_t* idx)
{
    for (size_t i = 0; i < v.size(); i++)
        if (v[i].id == id) { if (idx) *idx = i; return true; }
    return false;
}

bool RestoreQuarantine(const std::wstring& id, std::wstring& err)
{
    err.clear();
    std::vector<QuarEntry> v = LoadQuarantine();
    size_t idx = 0;
    if (!FindQuar(v, id, &idx)) { err = LS(L"记录不存在", L"Record not found"); return false; }
    std::wstring src = JoinPath(g_cfg.quarantineDir, id + L".qtn");
    std::wstring dst = v[idx].origPath;
    if (FileExistsW(dst)) dst += L".restored";
    EnsureDirW(DirNameOf(dst));
    if (!MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_COPY_ALLOWED))
    {
        err = Win32ErrText(GetLastError());
        return false;
    }
    s_quarCache.erase(s_quarCache.begin() + (int)idx);
    s_quarDirty = true;
    FlushQuarantine();
    return true;
}

bool DeleteQuarantine(const std::wstring& id, std::wstring& err)
{
    err.clear();
    std::vector<QuarEntry> v = LoadQuarantine();
    size_t idx = 0;
    if (!FindQuar(v, id, &idx)) { err = LS(L"记录不存在", L"Record not found"); return false; }
    std::wstring src = JoinPath(g_cfg.quarantineDir, id + L".qtn");
    if (FileExistsW(src) && !DeleteFileW(src.c_str()))
    {
        err = Win32ErrText(GetLastError());
        return false;
    }
    s_quarCache.erase(s_quarCache.begin() + (int)idx);
    s_quarDirty = true;
    FlushQuarantine();
    return true;
}

void ClearQuarantine()
{
    std::vector<QuarEntry> v = LoadQuarantine();
    for (size_t i = 0; i < v.size(); i++)
    {
        std::wstring src = JoinPath(g_cfg.quarantineDir, v[i].id + L".qtn");
        DeleteFileW(src.c_str());
    }
    s_quarCache.clear();
    s_quarDirty = true;
    FlushQuarantine();
}
