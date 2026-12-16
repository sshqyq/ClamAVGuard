/* ------------------------------------------------------------------
   engine.cpp : 7.0 多引擎支持
   - 引擎目录 / 状态缓存（config\engine-state.ini）
   - 路径单点化：所有 ClamAV 可执行文件一律走 ToolPath()，engine\ 优先
   - 本机架构识别、包名解析、版本能力表与判定
   设计约束：
     1) 本文件里不允许启动任何进程（启动性能硬要求），只做文件与字符串处理
     2) 缓存为空 / 版本未知时，能力判定一律返回 true（不置灰，避免误伤）
   ------------------------------------------------------------------ */
#include "app.h"
#include <stdio.h>

EngineState g_eng;

/* imagent 常量：老 SDK 头里没有 ARM64 */
#ifndef IMAGE_FILE_MACHINE_ARM64
#define IMAGE_FILE_MACHINE_ARM64 0xAA64
#endif
#ifndef IMAGE_FILE_MACHINE_AMD64
#define IMAGE_FILE_MACHINE_AMD64 0x8664
#endif
#ifndef IMAGE_FILE_MACHINE_I386
#define IMAGE_FILE_MACHINE_I386  0x014C
#endif
#ifndef IMAGE_FILE_MACHINE_ARM
#define IMAGE_FILE_MACHINE_ARM   0x01C0
#endif
#ifndef PROCESSOR_ARCHITECTURE_ARM64
#define PROCESSOR_ARCHITECTURE_ARM64 12
#endif
#ifndef PROCESSOR_ARCHITECTURE_AMD64
#define PROCESSOR_ARCHITECTURE_AMD64 9
#endif

/* ==================================================================
   目录
   ================================================================== */
std::wstring ConfigDirPath()      { return JoinPath(AppRootDir(), L"config"); }
std::wstring EngineDirPath()      { return JoinPath(AppRootDir(), L"engine"); }
std::wstring EnginePkgDirPath()   { return JoinPath(AppRootDir(), L"engine-packages"); }
std::wstring EngineStagingPath()  { return JoinPath(EngineDirPath(), L".staging"); }
std::wstring EngineBackupDirPath(){ return JoinPath(AppRootDir(), L"engine-backups"); }
std::wstring EngineTempDirPath()  { return JoinPath(AppRootDir(), L"temp"); }
std::wstring CertsDirPath()       { return JoinPath(AppRootDir(), L"certs"); }

std::wstring EngineStatePath()    { return JoinPath(ConfigDirPath(), L"engine-state.ini"); }
std::wstring EngineUpdatePath()   { return JoinPath(ConfigDirPath(), L"engine-update.ini"); }
std::wstring EngineHistoryPath()  { return JoinPath(ConfigDirPath(), L"engine-history.tsv"); }
/* 7.1：切换进行中的标记文件，正常结束时删除；启动时若仍存在 = 上次被中断 */
static std::wstring SwitchingFlagPath() { return JoinPath(ConfigDirPath(), L"engine-switching.flag"); }
static bool g_engInterrupted = false;

/* 幂等建目录：只在缺失时创建，全是 FileExists 级开销，启动可以放心调用 */
void EnsureEngineDirs()
{
    std::wstring dirs[] = {
        ConfigDirPath(),
        EngineDirPath(),
        EngineStagingPath(),
        EnginePkgDirPath(),
        EngineBackupDirPath(),
        EngineTempDirPath(),
        CertsDirPath()
    };
    for (int i = 0; i < (int)(sizeof(dirs) / sizeof(dirs[0])); i++)
        EnsureDirW(dirs[i]);
}

/* ==================================================================
   本机原生架构（不看进程位数）
   ================================================================== */
typedef BOOL (WINAPI *PFN_IsWow64Process2)(HANDLE, USHORT*, USHORT*);

std::wstring LocalArch()
{
    /* ① Win10 1709+ 的 IsWow64Process2：能直接拿到"原生"架构 */
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (k32)
    {
        PFN_IsWow64Process2 fn = (PFN_IsWow64Process2)
            GetProcAddress(k32, "IsWow64Process2");
        if (fn)
        {
            USHORT proc = 0, native = 0;
            if (fn(GetCurrentProcess(), &proc, &native) && native != 0)
            {
                if (native == IMAGE_FILE_MACHINE_AMD64) return L"x64";
                if (native == IMAGE_FILE_MACHINE_ARM64) return L"arm64";
                if (native == IMAGE_FILE_MACHINE_I386)  return L"win32";
            }
        }
    }

    /* ② 回退：GetNativeSystemInfo 的处理器架构 */
    SYSTEM_INFO si;
    ZeroMemory(&si, sizeof(si));
    GetNativeSystemInfo(&si);
    if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64) return L"x64";
    if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64) return L"arm64";
    return L"win32";
}

/* ==================================================================
   能力表：功能键 -> 最低引擎版本
   （7.0 实际生效项只有 CVDCertsDirectory，其余是为将来 1.6/2.x 预留）
   ================================================================== */
struct EngineCap {
    const wchar_t* key;
    const wchar_t* minVer;
    const wchar_t* label;
};

static const EngineCap kCaps[] = {
    { L"CVDCertsDirectory", L"1.5.0", L"升级配置：证书目录" },
    { L"ScanArchive",       L"0.103.0", L"实时防护：扫描压缩包" },
    { L"MaxScanSize",       L"0.97.0",  L"实时防护：扫描体积上限" },
    { 0, 0, 0 }
};

/* 1.5.5 vs 1.5.0 / 1.10 vs 1.9 —— 按数字段比较，绝不按字符串 */
bool EngineVerAtLeast(const std::wstring& have, const wchar_t* need)
{
    if (have.empty() || !need) return false;
    int a[4] = { 0, 0, 0, 0 };
    int b[4] = { 0, 0, 0, 0 };
    int idx = 0;
    for (size_t i = 0; i < have.size() && idx < 4; i++)
    {
        wchar_t c = have[i];
        if (c >= L'0' && c <= L'9') a[idx] = a[idx] * 10 + (c - L'0');
        else if (c == L'.') idx++;
        else break;
    }
    idx = 0;
    for (size_t i = 0; need[i] && idx < 4; i++)
    {
        if (need[i] >= L'0' && need[i] <= L'9') b[idx] = b[idx] * 10 + (need[i] - L'0');
        else if (need[i] == L'.') idx++;
        else break;
    }
    for (int i = 0; i < 4; i++)
    {
        if (a[i] > b[i]) return true;
        if (a[i] < b[i]) return false;
    }
    return true;
}

bool EngineSupports(const wchar_t* capKey)
{
    /* 版本未知（首启、刚切换完、探测失败）时不拦截：宁可多给一个可编辑项，
       也不要因为读不到版本号把整个设置页锁死 */
    if (g_eng.ver.empty()) return true;
    for (int i = 0; kCaps[i].key; i++)
        if (_wcsicmp(kCaps[i].key, capKey) == 0)
            return EngineVerAtLeast(g_eng.ver, kCaps[i].minVer);
    return true;   /* 表里没有的键不做限制 */
}

std::wstring EngineCapsHash()
{
    /* FNV-1a，够用且不引入依赖；表变了 hash 就变，用来触发 prepared 重建 */
    unsigned int h = 2166136261u;
    for (int i = 0; kCaps[i].key; i++)
    {
        const wchar_t* s = kCaps[i].key;
        while (*s) { h ^= (unsigned int)(unsigned short)(*s++); h *= 16777619u; }
        h ^= (unsigned int)'=';
        h *= 16777619u;
        s = kCaps[i].minVer;
        while (*s) { h ^= (unsigned int)(unsigned short)(*s++); h *= 16777619u; }
        h ^= (unsigned int)';';
        h *= 16777619u;
    }
    wchar_t buf[16];
    _snwprintf(buf, 15, L"%08x", h);
    buf[15] = 0;
    return std::wstring(buf);
}

/* ==================================================================
   状态缓存 config\engine-state.ini
   ================================================================== */
static bool ParseKv(const std::wstring& text, const wchar_t* key, std::wstring& out)
{
    std::vector<std::wstring> lines = SplitLines(text);
    std::wstring k(key);
    for (size_t i = 0; i < lines.size(); i++)
    {
        std::wstring l = TrimW(lines[i]);
        if (l.empty() || l[0] == L'#') continue;
        size_t eq = l.find(L'=');
        if (eq == std::wstring::npos) continue;
        if (TrimW(l.substr(0, eq)) == k) { out = TrimW(l.substr(eq + 1)); return true; }
    }
    return false;
}

void LoadEngineState()
{
    g_eng.dir.clear();
    g_eng.ver.clear();
    g_eng.arch.clear();
    g_eng.sigs.clear();
    g_eng.sigDate.clear();
    g_eng.known.clear();
    g_eng.pkg.clear();
    g_eng.installedAt.clear();
    g_eng.capsHash.clear();

    std::wstring p = EngineStatePath();
    if (FileExistsW(p))
    {
        std::wstring txt = ReadTextFileW(p);
        ParseKv(txt, L"EngineDir",   g_eng.dir);
        ParseKv(txt, L"EngineVer",   g_eng.ver);
        ParseKv(txt, L"EngineArch",  g_eng.arch);
        ParseKv(txt, L"EngineSigs",  g_eng.sigs);
        ParseKv(txt, L"SigDate",     g_eng.sigDate);
        ParseKv(txt, L"KnownCount",  g_eng.known);
        ParseKv(txt, L"PkgName",     g_eng.pkg);
        ParseKv(txt, L"InstalledAt", g_eng.installedAt);
        ParseKv(txt, L"CapsHash",    g_eng.capsHash);
    }
    if (g_eng.dir.empty()) g_eng.dir = EngineDirPath();
    if (g_eng.sigDate.size()) g_eng.sigDate = NormalizeDateW(g_eng.sigDate);
    /* 缓存里的版本只做显示；真正在用哪份引擎由 engine\ 目录决定 */

    /* 7.1：上次切换是否被强行中断（进程被杀 / 断电），engine\ 可能停在半新半旧 */
    g_engInterrupted = FileExistsW(SwitchingFlagPath());
}

bool EngineInterrupted() { return g_engInterrupted; }

/* 7.4：切换进行中的内存态。文件标记只在下次启动时被读到，
   进程内要不要拦扫描/拦实时防护启动，得有一个能立刻查到的标记。 */
static LONG g_engSwitching = 0;

bool EngineSwitchingNow()
{
    return InterlockedCompareExchange(&g_engSwitching, 1, 1) != 0;
}

void EngineSetSwitching(bool on)
{
    InterlockedExchange(&g_engSwitching, on ? 1 : 0);
    std::wstring p = SwitchingFlagPath();
    if (on)
    {
        EnsureDirW(ConfigDirPath());
        WriteTextFileW(p, NowString(L"%Y-%m-%d %H:%M:%S") + L"\r\n");
    }
    else
    {
        DeleteFileW(p.c_str());
    }
}

bool SaveEngineState()
{
    EnsureDirW(ConfigDirPath());
    std::wstring t;
    t += L"# ClamAV Guard 引擎状态缓存（程序自动维护，请勿手工编辑）\r\n";
    t += L"# 启动时只读本文件，不启动任何进程\r\n";
    t += L"EngineDir=" + g_eng.dir + L"\r\n";
    t += L"EngineVer=" + g_eng.ver + L"\r\n";
    t += L"EngineArch=" + g_eng.arch + L"\r\n";
    t += L"EngineSigs=" + g_eng.sigs + L"\r\n";
    t += L"SigDate=" + g_eng.sigDate + L"\r\n";
    t += L"KnownCount=" + g_eng.known + L"\r\n";
    t += L"PkgName=" + g_eng.pkg + L"\r\n";
    t += L"InstalledAt=" + g_eng.installedAt + L"\r\n";
    t += L"CapsHash=" + g_eng.capsHash + L"\r\n";
    return WriteTextFileW(EngineStatePath(), t);
}

/* ==================================================================
   路径单点化（A1：engine\ 优先，回落旧配置）
   ================================================================== */
bool EngineInUseDir()
{
    std::wstring cs = JoinPath(EngineDirPath(), L"clamscan.exe");
    unsigned __int64 sz = 0;
    if (!FileSizeW(cs, &sz)) return false;
    /* clamscan.exe 本体只有 290 KB 左右，这里只挡 0 字节占位文件，
       阈值不能按 MB 取，否则正常引擎会被判成"外部路径" */
    return sz > 50000;
}

void ApplyEnginePaths(Settings& s)
{
    std::wstring ed = EngineDirPath();
    std::wstring cs = JoinPath(ed, L"clamscan.exe");

    if (FileExistsW(cs))
    {
        s.clamavDir    = ed;
        s.clamscanPath = cs;
        std::wstring fc = JoinPath(ed, L"freshclam.exe");
        if (FileExistsW(fc)) s.freshclamPath = fc;
    }

    /* 病毒库：程序目录优先（7.0 起库跟着程序走，跨引擎共用一份） */
    std::wstring db = JoinPath(AppRootDir(), L"database");
    if (DirExistsW(db)) s.dbDir = db;
    else if (s.dbDir.empty() || !DirExistsW(s.dbDir))
    {
        /* 两边都没有时仍指程序目录：7.0 不再把库放到引擎安装目录里 */
        s.dbDir = db;
    }

    /* 升级配置：集中到 config\ */
    if (s.freshclamConf.empty()) s.freshclamConf = JoinPath(ConfigDirPath(), L"freshclam.conf");
}

/* ==================================================================
   引擎包列举（只读目录，不解压不校验）
   ================================================================== */
static std::wstring LowerW(const std::wstring& s)
{
    std::wstring r = s;
    for (size_t i = 0; i < r.size(); i++)
        if (r[i] >= L'A' && r[i] <= L'Z') r[i] = (wchar_t)(r[i] + 32);
    return r;
}

/* clamav-1.5.5.win.x64.zip -> ver=1.5.5 arch=x64 */
static bool ParsePkgName(const std::wstring& name, std::wstring& ver,
                         std::wstring& arch, bool& hasWin, bool& pre)
{
    std::wstring low = LowerW(name);
    ver.clear(); arch.clear(); hasWin = false; pre = false;

    if (low.find(L"rc") != std::wstring::npos ||
        low.find(L"beta") != std::wstring::npos ||
        low.find(L"alpha") != std::wstring::npos) pre = true;

    size_t p = low.find(L"clamav-");
    if (p == std::wstring::npos) return false;
    p += 7;
    size_t e = p;
    while (e < low.size() && ((low[e] >= L'0' && low[e] <= L'9') || low[e] == L'.')) e++;
    ver = low.substr(p, e - p);
    /* 官方包名形如 clamav-1.5.5.win.x64.zip：这里的数字段会连着吃掉后面的点，
       所以要把尾部的 '.' 去掉再判空 */
    while (!ver.empty() && ver[ver.size() - 1] == L'.') ver.erase(ver.size() - 1);
    if (ver.empty()) return false;

    if (low.find(L".win.") != std::wstring::npos) hasWin = true;

    if (low.find(L"x64")   != std::wstring::npos ||
        low.find(L"amd64") != std::wstring::npos ||
        low.find(L"win64") != std::wstring::npos) arch = L"x64";
    else if (low.find(L"arm64")   != std::wstring::npos ||
             low.find(L"aarch64") != std::wstring::npos) arch = L"arm64";
    else if (low.find(L"win32") != std::wstring::npos ||
             low.find(L"x86")   != std::wstring::npos ||
             low.find(L"i386")  != std::wstring::npos ||
             low.find(L"i686")  != std::wstring::npos) arch = L"win32";
    return true;
}

std::vector<EnginePkg> EngineListPackages()
{
    std::vector<EnginePkg> out;
    std::wstring dir = EnginePkgDirPath();
    if (!DirExistsW(dir)) return out;

    std::wstring local = LocalArch();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do
    {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring name = fd.cFileName;
        std::wstring low = LowerW(name);
        if (low.size() < 5) continue;
        std::wstring ext = low.substr(low.size() - 4);
        if (ext != L".zip" && ext != L".msi") continue;

        EnginePkg pk;
        pk.file = name;
        pk.size = ((unsigned __int64)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        pk.usable = false;
        pk.osOk = true;
        bool hasWin = false, pre = false;
        bool named = ParsePkgName(name, pk.ver, pk.arch, hasWin, pre);

        if (ext == L".msi")
        {
            pk.arch = pk.arch.empty() ? L"?" : pk.arch;
            pk.line = L"-";
            pk.note = L"安装器格式，程序不直接安装";
        }
        else if (!named || pk.arch.empty())
        {
            pk.arch = L"?";
            pk.line = L"-";
            pk.note = L"无法识别架构";
        }
        else if (!hasWin)
        {
            pk.line = L"-";
            pk.note = L"非 Windows 包";
        }
        else
        {
            /* 版本线：1.4 是 LTS，1.5+ 是 Latest（ClamAV 1.x 的官方分线） */
            pk.line = (pk.ver.size() >= 3 && pk.ver.substr(0, 3) == L"1.4") ? L"LTS" : L"Latest";
            if (pre) { pk.line = L"预发布"; pk.note = L"预发布版本，不建议"; }
            else if (pk.arch != local)
            {
                pk.note = (pk.arch == L"x64" && local == L"arm64")
                        ? L"可用 · 模拟运行（性能有风险）"
                        : (L"不可用 · 本机 " + local);
                pk.usable = (pk.arch == L"x64" && local == L"arm64");
            }
            else
            {
                pk.usable = true;
                pk.note = L"可选";
            }
        }
        out.push_back(pk);
    }
    while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

/* ==================================================================
   一行摘要 + 切换历史
   ================================================================== */
std::wstring EngineSummaryLine()
{
    std::wstring v = g_eng.ver.empty() ? L"未知" : g_eng.ver;
    std::wstring a = g_eng.arch.empty() ? LocalArch() : g_eng.arch;
    std::wstring s = L"引擎 " + v + L" · " + a;
    if (!g_eng.sigs.empty())
    {
        s += L" · 库 ";
        s += g_eng.sigs;
        if (!g_eng.sigDate.empty()) s += L" (" + g_eng.sigDate + L")";
    }
    s += L" · ";
    s += EngineInUseDir() ? L"engine\\" : L"外部路径";
    return s;
}

void EngineHistoryAppend(const std::wstring& action, const std::wstring& from,
                         const std::wstring& to, const std::wstring& pkg,
                         const std::wstring& cost, const std::wstring& result,
                         const std::wstring& note)
{
    std::wstring p = EngineHistoryPath();
    std::wstring line;
    if (!FileExistsW(p))
        line += L"时间\t动作\t从版本\t到版本\t架构\t包名\t耗时\tsigs\t结果\t说明\r\n";

    std::wstring n = note;
    /* Tab / 换行会毁掉 TSV 结构，一律换成空格 */
    for (size_t i = 0; i < n.size(); i++)
        if (n[i] == L'\t' || n[i] == L'\r' || n[i] == L'\n') n[i] = L' ';

    line += NowString(L"%Y-%m-%d %H:%M:%S") + L"\t" + action + L"\t" +
            (from.empty() ? L"-" : from) + L"\t" + (to.empty() ? L"-" : to) + L"\t" +
            LocalArch() + L"\t" + (pkg.empty() ? L"-" : pkg) + L"\t" +
            (cost.empty() ? L"-" : cost) + L"\t" +
            (g_eng.sigs.empty() ? L"-" : g_eng.sigs) + L"\t" + result + L"\t" + n + L"\r\n";
    AppendTextFileW(p, line);
}

/* ==================================================================
   7.0 安装 / 切换流水线
   设计：本文件的"启动路径"（LoadEngineState 等）绝不启动进程；
   只有用户点「安装并切换」才会走到下面这些函数，全部在后台线程里跑。
   ================================================================== */
static std::wstring DoubleNul(const std::wstring& s)
{
    std::wstring r = s;
    r.push_back(L'\0');
    r.push_back(L'\0');
    return r;
}

static void PostProg(HWND h, int pct, const std::wstring& s)
{
    if (!h) return;
    std::wstring* m = new std::wstring(s);
    if (!PostMessageW(h, WM_APP_ENGPROG, (WPARAM)pct, (LPARAM)m)) delete m;
}

/* SHFileOperation 的 pFrom/pTo 必须是"双 \0 结尾"的路径串 */
static bool ShCopy(const std::wstring& from, const std::wstring& to, std::wstring& err)
{
    std::wstring f = from;
    if (f.empty() || f[f.size() - 1] != L'\\') f += L'\\';
    f += L'*';
    std::wstring nf = DoubleNul(f), nt = DoubleNul(to);
    SHFILEOPSTRUCTW op;
    ZeroMemory(&op, sizeof(op));
    op.wFunc = FO_COPY;
    op.pFrom = nf.c_str();
    op.pTo   = nt.c_str();
    op.fFlags = FOF_SILENT | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_NOCONFIRMMKDIR;
    int r = SHFileOperationW(&op);
    if (r != 0 || op.fAnyOperationsAborted) { err = L"复制失败（代码 " + WInt(r) + L"）"; return false; }
    return true;
}

static bool ShDelete(const std::wstring& what)
{
    if (what.empty() || !DirExistsW(what)) return true;
    std::wstring nf = DoubleNul(what);
    SHFILEOPSTRUCTW op;
    ZeroMemory(&op, sizeof(op));
    op.wFunc = FO_DELETE;
    op.pFrom = nf.c_str();
    op.fFlags = FOF_SILENT | FOF_NOCONFIRMATION | FOF_NOERRORUI;
    return SHFileOperationW(&op) == 0;
}

/* ------------------------------------------------------------------
   7.2：运行时白名单。官方 zip 里有 .pdb/.lib/include/UserManual，
   加起来约 1.6 GB，程序一个都用不到；装包/回退只拷下面这些。
   ------------------------------------------------------------------ */
static bool IsRuntimeFile(const std::wstring& n)
{
    const wchar_t* skip[] = { L".pdb", L".lib", L".a", L".h", L".hpp", L".def",
                              L".exp", L".obj", L".o", L".cpp", L".c" };
    const wchar_t* keep[] = { L".exe", L".dll", L".conf", L".crt", L".md", L".txt" };
    std::wstring ext;
    size_t dot = n.rfind(L'.');
    if (dot != std::wstring::npos) ext = n.substr(dot);
    for (int i = 0; i < 10; i++)
        if (_wcsicmp(ext.c_str(), skip[i]) == 0) return false;
    if (_wcsicmp(n.c_str(), L"COPYING") == 0 || _wcsicmp(n.c_str(), L"COPYING.txt") == 0) return true;
    for (int i = 0; i < 6; i++)
        if (_wcsicmp(ext.c_str(), keep[i]) == 0) return true;
    return false;
}

static bool CopyRuntimeFiles(const std::wstring& src, const std::wstring& dst, std::wstring& err)
{
    EnsureDirW(dst);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((src + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) { err = L"读不到目录 " + src; return false; }
    bool ok = true;
    do
    {
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            /* 只递归 certs\（1.4.x 只认引擎目录下的证书），其余子目录全是开发文件 */
            if (_wcsicmp(n.c_str(), L"certs") == 0 && CopyRuntimeFiles(JoinPath(src, n), JoinPath(dst, n), err) == false)
                ok = false;
            continue;
        }
        if (!IsRuntimeFile(n)) continue;
        if (!CopyFileW(JoinPath(src, n).c_str(), JoinPath(dst, n).c_str(), FALSE))
        {
            err = L"复制 " + n + L" 失败";
            ok = false;
        }
    }
    while (ok && FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}

/* 目录总大小（只往下两层足够覆盖 certs\） */
static unsigned __int64 DirSizeOf(const std::wstring& d, int depth)
{
    unsigned __int64 sz = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(JoinPath(d, L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do
    {
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            if (depth > 0) sz += DirSizeOf(JoinPath(d, fd.cFileName), depth - 1);
            continue;
        }
        sz += (unsigned __int64)fd.nFileSizeLow + ((unsigned __int64)fd.nFileSizeHigh << 32);
    }
    while (FindNextFileW(h, &fd));
    FindClose(h);
    return sz;
}

/* 清空 engine\ 下的实际引擎文件，但保留 .staging（暂存区就在里面） */
static bool ClearEngineDir(std::wstring& err)
{
    std::wstring dir = EngineDirPath();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return true;
    bool ok = true;
    do
    {
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (_wcsicmp(n.c_str(), L".staging") == 0) continue;
        std::wstring full = JoinPath(dir, n);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            if (!ShDelete(full)) { ok = false; err = L"无法删除目录 " + n; }
        }
        else
        {
            SetFileAttributesW(full.c_str(), FILE_ATTRIBUTE_NORMAL);
            if (!DeleteFileW(full.c_str())) { ok = false; err = L"无法删除 " + n + L"（可能仍被占用）"; }
        }
    }
    while (FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}

/* 备份 engine\：跳过 .staging，避免把几百 MB 暂存也拷一遍 */
static bool BackupEngineTo(const std::wstring& dst, std::wstring& err)
{
    std::wstring src = EngineDirPath();
    EnsureDirW(dst);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((src + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return true;
    bool ok = true;
    do
    {
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (_wcsicmp(n.c_str(), L".staging") == 0) continue;
        std::wstring s = JoinPath(src, n), d = JoinPath(dst, n);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            EnsureDirW(d);
            if (!ShCopy(s, d, err)) ok = false;
        }
        else if (!CopyFileW(s.c_str(), d.c_str(), FALSE))
        {
            ok = false;
            err = L"备份 " + n + L" 失败";
        }
    }
    while (ok && FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}

/* ------------------------------------------------------------------
   7.2 备份管理：列表 / 删除（到回收站）/ 按策略清理
   ------------------------------------------------------------------ */
std::vector<EngineBackupInfo> EngineBackupList()
{
    std::vector<EngineBackupInfo> v;
    std::vector<std::wstring> dirs = EngineBackupDirs();      /* 名字倒序 = 时间倒序 */
    std::wstring base = EngineBackupDirPath();
    for (size_t i = 0; i < dirs.size(); i++)
    {
        EngineBackupInfo bi;
        bi.name = dirs[i];
        size_t p2 = dirs[i].rfind(L'_');
        if (p2 != std::wstring::npos)
        {
            bi.stamp = dirs[i].substr(p2 + 1);
            std::wstring left = dirs[i].substr(0, p2);
            size_t p1 = left.rfind(L'_');
            if (p1 != std::wstring::npos) { bi.ver = left.substr(0, p1); bi.arch = left.substr(p1 + 1); }
            else bi.ver = left;
        }
        else bi.ver = dirs[i];
        bi.size = DirSizeOf(JoinPath(base, dirs[i]), 2);
        v.push_back(bi);
    }
    return v;
}

bool EngineDeleteBackup(const std::wstring& name, std::wstring& err)
{
    std::wstring p = JoinPath(EngineBackupDirPath(), name);
    if (!DirExistsW(p)) { err = LS(L"备份不存在：", L"No such backup: ") + name; return false; }
    std::wstring nf = DoubleNul(p);
    SHFILEOPSTRUCTW op;
    ZeroMemory(&op, sizeof(op));
    op.wFunc = FO_DELETE;
    op.pFrom = nf.c_str();
    op.fFlags = FOF_SILENT | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_ALLOWUNDO;  /* 进回收站，可恢复 */
    int r = SHFileOperationW(&op);
    if (r != 0 || op.fAnyOperationsAborted)
    {
        err = LS(L"删除失败（代码 ", L"Delete failed (code ") + WInt(r) + L"）";
        return false;
    }
    return true;
}

int EnginePruneBackups(int keep, std::vector<std::wstring>& removed)
{
    removed.clear();
    if (keep < 1) keep = 1;
    std::vector<std::wstring> dirs = EngineBackupDirs();
    int n = 0;
    for (size_t i = (size_t)keep; i < dirs.size(); i++)
    {
        std::wstring e;
        if (EngineDeleteBackup(dirs[i], e)) { removed.push_back(dirs[i]); n++; }
        LogLine(LS(L"[引擎] 清理旧备份 ", L"[Engine] pruned backup ") + dirs[i] +
                (e.empty() ? std::wstring() : LS(L" 失败：", L" failed: ") + e));
    }
    return n;
}

/* 读 PE 头里的 Machine 字段：包名可以骗人，exe 头不会 */
static std::wstring PeArchOf(const std::wstring& path)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return std::wstring();
    BYTE hdr[1024];
    DWORD got = 0;
    BOOL rok = ReadFile(f, hdr, sizeof(hdr), &got, NULL);
    CloseHandle(f);
    if (!rok || got < 0x40) return std::wstring();

    unsigned int off = (unsigned int)hdr[0x3C] | ((unsigned int)hdr[0x3D] << 8) |
                       ((unsigned int)hdr[0x3E] << 16) | ((unsigned int)hdr[0x3F] << 24);
    if (off + 26 > got) return std::wstring();
    if (hdr[off] != 'P' || hdr[off + 1] != 'E' || hdr[off + 2] != 0 || hdr[off + 3] != 0)
        return std::wstring();
    unsigned int machine = (unsigned int)hdr[off + 4] | ((unsigned int)hdr[off + 5] << 8);
    if (machine == IMAGE_FILE_MACHINE_AMD64) return L"x64";
    if (machine == IMAGE_FILE_MACHINE_ARM64) return L"arm64";
    if (machine == IMAGE_FILE_MACHINE_I386)  return L"win32";
    return std::wstring();
}

/* "ClamAV 1.5.5/28210/Sun Dec 13 14:26:32 2026" -> ver / sigs / date */
static bool ParseVerOut(const std::wstring& out, std::wstring& ver,
                        std::wstring& sigs, std::wstring& date)
{
    ver.clear(); sigs.clear(); date.clear();
    std::vector<std::wstring> lines = SplitLines(out);
    for (size_t i = 0; i < lines.size(); i++)
    {
        std::wstring l = TrimW(lines[i]);
        size_t p = l.find(L"ClamAV ");
        if (p == std::wstring::npos) continue;
        std::wstring r = l.substr(p + 7);
        std::wstring v;
        size_t k = 0;
        while (k < r.size() && ((r[k] >= L'0' && r[k] <= L'9') || r[k] == L'.')) { v += r[k]; k++; }
        if (v.empty()) continue;
        ver = v;
        if (k < r.size() && r[k] == L'/')
        {
            size_t e = r.find(L'/', k + 1);
            if (e == std::wstring::npos) sigs = TrimW(r.substr(k + 1));
            else
            {
                sigs = TrimW(r.substr(k + 1, e - k - 1));
                date = TrimW(r.substr(e + 1));
            }
        }
        return true;
    }
    return false;
}

/* 解压 zip：优先系统自带 tar.exe（Win10 1803+），退回 PowerShell Expand-Archive */
static bool ExtractZip(const std::wstring& zip, const std::wstring& dst, std::wstring& err)
{
    std::wstring sysroot = GetEnvW(L"SystemRoot");
    if (sysroot.empty()) sysroot = L"C:\\Windows";
    std::wstring out;
    DWORD code = 0;

    std::wstring tar = JoinPath(JoinPath(sysroot, L"System32"), L"tar.exe");
    if (FileExistsW(tar))
    {
        if (RunCapture(tar, L"-xf " + QuoteArgW(zip) + L" -C " + QuoteArgW(dst), out, 300000, &code) && code == 0)
            return true;
    }

    std::wstring ps = JoinPath(JoinPath(sysroot, L"System32\\WindowsPowerShell\\v1.0"), L"powershell.exe");
    if (FileExistsW(ps))
    {
        std::wstring cmd = L"-NoProfile -NonInteractive -Command \"Expand-Archive -LiteralPath '" + zip +
                           L"' -DestinationPath '" + dst + L"' -Force\"";
        out.clear();
        if (RunCapture(ps, cmd, out, 600000, &code) && code == 0) return true;
    }
    err = TrimW(out);
    if (err.empty()) err = L"没有可用的解压工具（tar.exe / PowerShell）";
    return false;
}

static std::wstring FindEngineRoot(const std::wstring& d)
{
    if (FileExistsW(JoinPath(d, L"clamscan.exe"))) return d;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((d + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return std::wstring();
    std::wstring found;
    do
    {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        std::wstring sub = JoinPath(d, n);
        if (FileExistsW(JoinPath(sub, L"clamscan.exe"))) { found = sub; break; }
    }
    while (FindNextFileW(h, &fd));
    FindClose(h);
    return found;
}

/* ------------------------------------------------------------------
   四道校验：核心文件齐全 / PE 架构与本机一致 / 能报出版本 / 能加载当前库
   最后一条最关键：缺证书目录时 clamscan 会"不报错但 0 个特征"，
   所以必须要求 --version 里带回真实签名数。
   ------------------------------------------------------------------ */
static bool VerifyEngine(const std::wstring& dir, std::wstring& ver,
                         std::wstring& sigs, std::wstring& date, std::wstring& err)
{
    std::wstring cs = JoinPath(dir, L"clamscan.exe");
    if (!FileExistsW(cs)) { err = L"缺少 clamscan.exe"; return false; }

    const wchar_t* need[] = { L"clamd.exe", L"freshclam.exe", L"libclamav.dll" };
    for (int i = 0; i < 3; i++)
        if (!FileExistsW(JoinPath(dir, need[i])))
        { err = std::wstring(L"缺少核心文件 ") + need[i]; return false; }

    std::wstring pa = PeArchOf(cs);
    std::wstring la = LocalArch();
    if (!pa.empty() && pa != la)
    {
        err = L"包内 clamscan.exe 是 " + pa + L" 架构，与本机 " + la + L" 不一致";
        return false;
    }

    std::wstring db = g_cfg.dbDir;
    std::wstring args = L"--database=\"" + db + L"\"";
    std::wstring out;
    DWORD code = 0;
    if (!RunCapture(cs, args + L" --version", out, 30000, &code))
    { err = L"无法启动包内的 clamscan.exe"; return false; }
    if (!ParseVerOut(out, ver, sigs, date))
    { err = L"读不出引擎版本：" + TrimW(out); return false; }

    if (EngineVerAtLeast(ver, L"1.5.0"))
    {
        std::wstring a2 = args + L" --cvdcertsdir=\"" + CertsDirPath() + L"\" --version";
        out.clear();
        std::wstring v2, s2, d2;
        if (!RunCapture(cs, a2, out, 30000, &code))
        { err = L"带证书目录启动 clamscan.exe 失败"; return false; }
        if (!ParseVerOut(out, v2, s2, d2) || s2.empty() || s2 == L"0")
        {
            err = L"引擎无法加载当前病毒库（特征数为 0）。请检查 certs\\clamav.crt 与 database\\ 是否完整";
            return false;
        }
        ver = v2; sigs = s2; date = d2;
    }
    else if (sigs.empty())
    {
        err = L"引擎 " + ver + L" 没能报出病毒库版本，请确认 database\\ 内有 main/daily 库";
        return false;
    }
    return true;
}

struct SwitchJob
{
    HWND notify;
    std::wstring pkgPath;
    std::wstring pkgName;
    int mode;               /* 0 = 从 zip 包安装，1 = 从 engine-backups 里的目录回退 */
};

static bool DoSwitch(SwitchJob* job, EngineSwitchResult* r, std::wstring& err)
{
    std::wstring stage = EngineStagingPath();

    if (job->mode == 0)
    {
        PostProg(job->notify, 4, L"清理暂存目录…");
        ShDelete(stage);
        EnsureDirW(stage);

        PostProg(job->notify, 12, L"解压引擎包…");
        if (!ExtractZip(job->pkgPath, stage, err)) { err = L"解压失败：" + err; return false; }
    }
    else
    {
        PostProg(job->notify, 10, L"读取引擎备份…");
        if (!DirExistsW(job->pkgPath)) { err = L"备份目录不存在：" + job->pkgPath; return false; }
    }

    std::wstring root = (job->mode == 0) ? FindEngineRoot(stage) : job->pkgPath;
    if (root.empty()) { err = L"包内没有找到 clamscan.exe"; return false; }
    if (job->mode == 1 && !FileExistsW(JoinPath(root, L"clamscan.exe")))
    { err = L"备份里没有 clamscan.exe，可能已被手工删除"; return false; }

    PostProg(job->notify, 32, L"校验核心文件与架构…");
    std::wstring ver, sigs, sdate;
    if (!VerifyEngine(root, ver, sigs, sdate, err)) return false;
    r->ver = ver;

    /* 备份当前在用引擎（首次安装时 engine\ 为空，跳过） */
    std::wstring bk;
    if (EngineInUseDir())
    {
        PostProg(job->notify, 46, L"备份当前引擎…");
        std::wstring tag = g_eng.ver.empty() ? std::wstring(L"unknown") : g_eng.ver;
        bk = JoinPath(EngineBackupDirPath(), tag + L"_" + LocalArch() + L"_" + NowString(L"%Y%m%d-%H%M%S"));
        if (!BackupEngineTo(bk, err)) { err = L"备份失败（未改动任何文件）：" + err; return false; }
    }

    PostProg(job->notify, 58, L"替换引擎文件…");
    if (!ClearEngineDir(err)) return false;
    if (!CopyRuntimeFiles(root, EngineDirPath(), err))
    {
        if (!bk.empty()) { ClearEngineDir(err); CopyRuntimeFiles(bk, EngineDirPath(), err); }
        err = L"写入新引擎失败，已回滚：" + err;
        return false;
    }

    /* 顺手把证书放进引擎目录：1.4.x 没有 --cvdcertsdir，只认自己目录下的 certs\ */
    {
        std::wstring crt = JoinPath(CertsDirPath(), L"clamav.crt");
        std::wstring ec  = JoinPath(EngineDirPath(), L"certs");
        if (FileExistsW(crt))
        {
            EnsureDirW(ec);
            CopyFileW(crt.c_str(), JoinPath(ec, L"clamav.crt").c_str(), FALSE);
        }
    }

    PostProg(job->notify, 82, L"复验新引擎…");
    std::wstring v2, s2, d2, err2;
    if (!VerifyEngine(EngineDirPath(), v2, s2, d2, err2))
    {
        if (!bk.empty())
        {
            std::wstring e3;
            ClearEngineDir(e3);
            CopyRuntimeFiles(bk, EngineDirPath(), e3);
            err = L"新引擎复验失败，已回滚到 " +
                  (g_eng.ver.empty() ? std::wstring(L"原状态") : g_eng.ver) + L"：" + err2;
        }
        else
        {
            err = L"新引擎复验失败：" + err2;
        }
        return false;
    }

    /* 7.2：解压出来的整包（含 pdb / lib / UserManual）用完即删，别留在 engine\.staging 里占地方 */
    PostProg(job->notify, 90, L"清理暂存目录…");
    if (job->mode == 0) ShDelete(stage);

    /* 7.2：备份按策略保留最近 3 份，多的删到回收站（切换失败时不动，保证回滚有据可查） */
    {
        std::vector<std::wstring> rm;
        EnginePruneBackups(3, rm);
    }

    PostProg(job->notify, 94, L"写入引擎状态…");
    r->ver = v2;
    r->arch = LocalArch();
    r->sigs = s2;
    r->sigDate = NormalizeDateW(d2);
    r->pkg = job->pkgName;
    return true;
}

static DWORD WINAPI SwitchThread(LPVOID param)
{
    SwitchJob* job = (SwitchJob*)param;
    /* 7.6.7：这个线程会通过 SHFileOperation 删旧备份（进回收站），
       而 SHFileOperation 属于 Shell API，工作线程必须先初始化 COM，
       否则可能直接失败或长时间阻塞。 */
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    EngineSwitchResult* r = new EngineSwitchResult;
    r->ok = false;
    r->fromVer = g_eng.ver;
    r->action = (job->mode == 1) ? L"回退" : L"切换";
    DWORD t0 = GetTickCount();
    std::wstring err;
    EngineSetSwitching(true);            /* 中途被杀也能在下次启动时被发现 */
    /* 7.6.7：实时防护的收尾放在这个后台线程里做（以前由 UI 线程同步 RtStop，
       最坏要等几十秒，窗口直接"未响应"）。顺序仍是：先停防护，再动引擎目录，
       否则 clamd 正在用的文件会被 msvcrt 占着、覆盖必然失败。 */
    RtStop();
    r->ok = DoSwitch(job, r, err);
    EngineSetSwitching(false);
    if (!r->ok) r->msg = err;
    r->cost = FormatDuration((GetTickCount() - t0) / 1000);
    PostProg(job->notify, 100, r->ok ? L"完成" : L"失败");
    if (job->notify)
    {
        if (!PostMessageW(job->notify, WM_APP_ENGDONE, r->ok ? 1 : 0, (LPARAM)r))
        {
            delete r;
        }
    }
    else
    {
        delete r;
    }
    delete job;
    CoUninitialize();
    return 0;
}

void EngineInstallAsync(HWND notify, const std::wstring& pkgPath, const std::wstring& pkgName)
{
    SwitchJob* job = new SwitchJob;
    job->notify = notify;
    job->pkgPath = pkgPath;
    job->pkgName = pkgName;
    job->mode = 0;
    DWORD tid = 0;
    HANDLE th = CreateThread(NULL, 0, SwitchThread, job, 0, &tid);
    if (!th)
    {
        delete job;
        if (notify) PostMessageW(notify, WM_APP_ENGDONE, 0, 0);
        return;
    }
    CloseHandle(th);
}

/* 7.1：从 engine-backups\<版本>_<架构>_<时间戳> 直接还原（不经过 zip 解压） */
void EngineRollbackAsync(HWND notify, const std::wstring& backupDir, const std::wstring& label)
{
    SwitchJob* job = new SwitchJob;
    job->notify = notify;
    job->pkgPath = backupDir;
    job->pkgName = label;
    job->mode = 1;
    DWORD tid = 0;
    HANDLE th = CreateThread(NULL, 0, SwitchThread, job, 0, &tid);
    if (!th)
    {
        delete job;
        if (notify) PostMessageW(notify, WM_APP_ENGDONE, 0, 0);
        return;
    }
    CloseHandle(th);
}

/* ------------------------------------------------------------------
   只调整 freshclam.conf 里的证书目录这一行：
   换到 1.4.x 要整行注释掉（否则 freshclam 直接 Unknown option 退出），
   换回 1.5+ 再补回来。其余用户改过的镜像/代理设置一律不动。
   ------------------------------------------------------------------ */
static std::wstring FwdPath(const std::wstring& p)
{
    std::wstring r;
    for (size_t i = 0; i < p.size(); i++) r += (p[i] == L'\\') ? L'/' : p[i];
    return r;
}

static void PatchCertsLine()
{
    std::wstring p = g_cfg.freshclamConf;
    if (p.empty() || !FileExistsW(p)) return;
    std::wstring txt = ReadTextFileW(p);
    std::vector<std::wstring> lines = SplitW(txt, L'\n');
    bool need = EngineSupports(L"CVDCertsDirectory");
    std::wstring want = L"CVDCertsDirectory \"" + FwdPath(CertsDirPath()) + L"\"";
    bool done = false;
    std::wstring out;
    for (size_t i = 0; i < lines.size(); i++)
    {
        std::wstring ln = lines[i];
        std::wstring cr;
        if (!ln.empty() && ln[ln.size() - 1] == L'\r') cr = L"\r";
        std::wstring core = cr.empty() ? ln : ln.substr(0, ln.size() - 1);
        std::wstring t = TrimW(core);
        if (StartsWithW(t, L"CVDCertsDirectory") || StartsWithW(t, L"#CVDCertsDirectory") ||
            StartsWithW(t, L"# CVDCertsDirectory"))
        {
            /* 只保留一条：已经写过就丢掉重复行，避免配置里出现第二个同名字段 */
            if (need)
            {
                if (!done) { out += want + L"\r\n"; done = true; }
            }
            else if (!StartsWithW(t, L"#")) out += L"# " + core + L"\r\n";
            else out += core + L"\r\n";
            continue;
        }
        out += core + L"\r\n";
        if (!done && need && StartsWithW(t, L"DatabaseDirectory"))
        {
            out += want + L"\r\n";
            done = true;
        }
    }
    WriteFileBytes(p, WideToUtf8(out));
}

void EngineApplySwitchResult(const EngineSwitchResult& r)
{
    g_eng.dir         = EngineDirPath();
    g_eng.ver         = r.ver;
    g_eng.arch        = r.arch;
    g_eng.sigs        = r.sigs;
    g_eng.sigDate     = r.sigDate;
    g_eng.pkg         = r.pkg;
    g_eng.installedAt = NowString(L"%Y-%m-%d %H:%M");
    g_eng.capsHash    = EngineCapsHash();
    SaveEngineState();

    /* 版本缓存同步到 settings.ini，下次启动标题区直接是对的 */
    g_cfg.cacheEngine  = r.ver;
    g_cfg.cacheSigs    = r.sigs;
    g_cfg.cacheSigDate = r.sigDate;
    SaveSettings();

    /* 路径单点化重算一次（新引擎的 freshclam.exe 可能换了位置） */
    ApplyEnginePaths(g_cfg);
    PatchCertsLine();

    EngineHistoryAppend(r.action.empty() ? L"切换" : r.action, r.fromVer, r.ver, r.pkg, r.cost,
                        L"成功", L"engine\\ 已替换");
}

/* 7.1：历史表 —— 每行一条记录，列：时间/动作/从版本/到版本/架构/包名/耗时/sigs/结果/说明 */
std::vector<std::vector<std::wstring> > EngineHistoryRows()
{
    std::vector<std::vector<std::wstring> > rows;
    std::wstring p = EngineHistoryPath();
    if (!FileExistsW(p)) return rows;
    std::vector<std::wstring> lines = SplitLines(ReadTextFileW(p));
    for (size_t i = 0; i < lines.size(); i++)
    {
        std::wstring l = lines[i];
        if (!l.empty() && l[l.size() - 1] == L'\r') l = l.substr(0, l.size() - 1);
        if (TrimW(l).empty()) continue;
        if (i == 0 && StartsWithW(TrimW(l), L"时间")) continue;   /* 表头 */
        rows.push_back(SplitW(l, L'\t'));
    }
    return rows;
}

/* 7.1：engine-backups 下的备份目录（按目录名里的时间戳倒序，最新在前）。
   命名规则 <版本>_<架构>_<YYYYmmdd-HHMMSS> */
std::vector<std::wstring> EngineBackupDirs()
{
    std::vector<std::wstring> names;
    std::wstring dir = EngineBackupDirPath();
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW(JoinPath(dir, L"*").c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) return names;
    do
    {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            std::wstring n = fd.cFileName;
            if (n == L"." || n == L"..") continue;
            names.push_back(n);
        }
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);

    /* 按时间戳倒序。注意不能直接比整个目录名：名字以版本号开头，
       1.4.7 的目录名永远排在 1.5.5 后面，按名字清理会把"上一个版本"的备份先删掉 */
    for (size_t i = 0; i + 1 < names.size(); i++)
        for (size_t k = 0; k + 1 < names.size() - i; k++)
        {
            size_t p1 = names[k].rfind(L'_'), p2 = names[k + 1].rfind(L'_');
            std::wstring s1 = (p1 == std::wstring::npos) ? names[k] : names[k].substr(p1 + 1);
            std::wstring s2 = (p2 == std::wstring::npos) ? names[k + 1] : names[k + 1].substr(p2 + 1);
            if (s1 < s2) { std::wstring t = names[k]; names[k] = names[k + 1]; names[k + 1] = t; }
        }
    return names;
}

std::wstring EngineBackupForVer(const std::wstring& ver, const std::wstring& arch)
{
    if (ver.empty() || ver == L"-") return std::wstring();
    std::vector<std::wstring> dirs = EngineBackupDirs();
    std::wstring pre = ver + L"_";
    std::wstring want = arch.empty() ? LocalArch() : arch;
    for (size_t i = 0; i < dirs.size(); i++)
    {
        /* 倒序，第一个命中的就是同版本同架构的最新备份 */
        if (!StartsWithW(dirs[i], pre.c_str())) continue;
        if (!want.empty() && dirs[i].find(L"_" + want + L"_") == std::wstring::npos) continue;
        return JoinPath(EngineBackupDirPath(), dirs[i]);
    }
    return std::wstring();
}

std::wstring EngineHistoryText(int maxLines)
{
    std::wstring p = EngineHistoryPath();
    if (!FileExistsW(p)) return L"（还没有切换记录）";
    std::vector<std::wstring> lines = SplitLines(ReadTextFileW(p));
    std::wstring out;
    int from = (int)lines.size() - maxLines;
    if (from < 0) from = 0;
    for (size_t i = 0; i < lines.size(); i++)
    {
        if ((int)i < from) continue;
        std::wstring l = lines[i];
        std::wstring r;
        for (size_t k = 0; k < l.size(); k++)
            r += (l[k] == L'\t') ? L' ' : l[k];
        out += r + L"\r\n";
    }
    return out;
}

/* ------------------------------------------------------------------
   官方版本检查：只在用户点按钮时联网，不参与启动
   ------------------------------------------------------------------ */
static std::wstring UpdateCachePath()
{
    return JoinPath(ConfigDirPath(), L"engine-update.ini");
}

std::wstring EngineUpdateCacheRead()
{
    std::wstring p = UpdateCachePath();
    if (!FileExistsW(p)) return std::wstring();
    std::wstring txt = ReadTextFileW(p), last, ver;
    ParseKv(txt, L"LastCheck", last);
    ParseKv(txt, L"OfficialVer", ver);
    if (ver.empty()) return std::wstring();
    return L"上次检查 " + last + L" · 官方最新 " + ver;
}

static DWORD WINAPI OfficialCheckThread(LPVOID param)
{
    HWND notify = (HWND)param;
    std::wstring sysroot = GetEnvW(L"SystemRoot");
    if (sysroot.empty()) sysroot = L"C:\\Windows";
    std::wstring ps = JoinPath(JoinPath(sysroot, L"System32\\WindowsPowerShell\\v1.0"), L"powershell.exe");

    std::wstring out;
    DWORD code = 0;
    std::wstring script =
        L"-NoProfile -NonInteractive -Command \"try{ $r=Invoke-WebRequest -UseBasicParsing -TimeoutSec 15 "
        L"'https://api.github.com/repos/Cisco-Talos/clamav/releases/latest'; "
        L"($r.Content | ConvertFrom-Json).tag_name } catch { 'ERR:' + $_.Exception.Message }\"";
    bool ran = FileExistsW(ps) && RunCapture(ps, script, out, 30000, &code);

    std::wstring tag = TrimW(out);
    std::vector<std::wstring> ls = SplitLines(tag);
    if (!ls.empty()) tag = TrimW(ls[0]);

    std::wstring ver;
    size_t p = tag.find(L"clamav-");
    if (p != std::wstring::npos) ver = TrimW(tag.substr(p + 7));

    std::wstring text;
    std::wstring note;
    if (ran && !ver.empty())
    {
        bool newer = false;
        if (!g_eng.ver.empty())
        {
            newer = EngineVerAtLeast(ver, g_eng.ver.c_str()) &&
                    !EngineVerAtLeast(g_eng.ver, ver.c_str());
        }
        if (g_eng.ver.empty())
            text = L"官方最新引擎：" + ver + L"\r\n本地未探测到在用引擎版本。";
        else if (newer)
            text = L"官方最新引擎：" + ver + L"，本地在用 " + g_eng.ver + L" —— 有新版可升级。\r\n"
                   L"请到 clamav.net 下载 clamav-" + ver + L".win." + LocalArch() +
                   L".zip，放进 engine-packages 目录后在「引擎」页签点「安装并切换」。";
        else
            text = L"官方最新引擎：" + ver + L"，本地在用 " + g_eng.ver + L" —— 已是最新。";

        std::wstring c;
        c += L"# ClamAV Guard 引擎更新检查缓存（程序自动维护）\r\n";
        c += L"LastCheck=" + NowString(L"%Y-%m-%d %H:%M") + L"\r\n";
        c += L"OfficialVer=" + ver + L"\r\n";
        c += L"LocalVer=" + g_eng.ver + L"\r\n";
        c += L"Source=github.com/Cisco-Talos/clamav\r\n";
        WriteTextFileW(UpdateCachePath(), c);
        note = text;
    }
    else
    {
        note = L"检查失败：" + (tag.empty() ? std::wstring(L"无法联网或 PowerShell 不可用") : tag);
        text = note + L"\r\n可以手动到 https://www.clamav.net/downloads 查看最新版本。";
    }

    if (notify)
    {
        std::wstring* m = new std::wstring(text);
        if (!PostMessageW(notify, WM_APP_ENGCHK, 0, (LPARAM)m)) delete m;
    }
    return 0;
}

void EngineOfficialCheckAsync(HWND notify)
{
    DWORD tid = 0;
    HANDLE th = CreateThread(NULL, 0, OfficialCheckThread, (LPVOID)notify, 0, &tid);
    if (th) CloseHandle(th);
}

bool EngineCertsFileOk()
{
    return FileExistsW(JoinPath(CertsDirPath(), L"clamav.crt"));
}

std::wstring EngineCapList(bool onlyUnsupported)
{
    std::wstring out;
    for (int i = 0; kCaps[i].key; i++)
    {
        bool ok = EngineVerAtLeast(g_eng.ver, kCaps[i].minVer);
        if (onlyUnsupported && ok) continue;
        if (!out.empty()) out += L"、";
        out += kCaps[i].label;
    }
    return out;
}
