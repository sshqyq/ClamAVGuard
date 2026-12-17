/* settings.cpp : 设置读写（UTF-8 INI）、ClamAV 路径探测、freshclam.conf 生成 */
#include "app.h"
#include <stdio.h>

Settings g_cfg;
bool g_silentJob = false;
int  g_lang = LANG_ZH;

/* ==================================================================
   极简 INI（UTF-8，key=value，# 开头为注释）
   ================================================================== */
struct IniFile
{
    std::vector<std::pair<std::wstring, std::wstring> > kv;

    std::wstring Get(const wchar_t* key, const wchar_t* def) const
    {
        for (size_t i = 0; i < kv.size(); i++)
            if (kv[i].first == key) return kv[i].second;
        return std::wstring(def ? def : L"");
    }
    int GetInt(const wchar_t* key, int def) const
    {
        std::wstring v = Get(key, L"");
        if (v.empty()) return def;
        return _wtoi(v.c_str());
    }
    void Set(const wchar_t* key, const std::wstring& v)
    {
        for (size_t i = 0; i < kv.size(); i++)
            if (kv[i].first == key) { kv[i].second = v; return; }
        kv.push_back(std::make_pair(std::wstring(key), v));
    }
    bool Load(const std::wstring& path)
    {
        kv.clear();
        std::wstring text = ReadTextFileW(path);
        std::vector<std::wstring> lines = SplitLines(text);
        for (size_t i = 0; i < lines.size(); i++)
        {
            std::wstring l = TrimW(lines[i]);
            if (l.empty() || l[0] == L'#') continue;
            size_t eq = l.find(L'=');
            if (eq == std::wstring::npos) continue;
            kv.push_back(std::make_pair(TrimW(l.substr(0, eq)), TrimW(l.substr(eq + 1))));
        }
        return true;
    }
    bool Save(const std::wstring& path) const
    {
        std::wstring out;
        out += L"# ClamAV Guard 配置文件（请勿手工修改格式）\r\n";
        for (size_t i = 0; i < kv.size(); i++)
            out += kv[i].first + L"=" + kv[i].second + L"\r\n";

        /* 7.6.2 原子写：先写同目录的 .tmp，再一次性替换。
           直接覆盖原文件时，一旦写到一半断电 / 被结束进程，settings.ini 就成了半截文件，
           下次启动整份配置回落默认值。替换式写入只有"旧的"和"新的"两种结果，不会半截。 */
        std::wstring tmp = path + L".tmp";
        if (!WriteTextFileW(tmp, out)) return WriteTextFileW(path, out);  /* 临时文件写不了就退回直写 */
        if (MoveFileExW(tmp.c_str(), path.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return true;
        /* 替换失败（被同步盘/杀软短暂占用）：原文件仍在，清掉临时文件后直写兜底 */
        DeleteFileW(tmp.c_str());
        return WriteTextFileW(path, out);
    }
};

/* 设置文件：<exe 目录>\config\settings.ini（exe 目录不可写时退回 %APPDATA%\ClamAVGuard） */
std::wstring SettingsPath()
{
    return JoinPath(JoinPath(AppRootDir(), L"config"), L"settings.ini");
}

/* 排除清单专用文件（6.6 起从 settings.ini 拆出来，便于手工维护和备份） */
std::wstring ExclusionsPath()
{
    return JoinPath(JoinPath(AppRootDir(), L"config"), L"exclusions.ini");
}

/* ==================================================================
   默认值 / 路径探测
   ================================================================== */
static void Defaults(Settings& s)
{
    s.clamavDir      = L"";
    s.clamscanPath   = L"";
    s.freshclamPath  = L"";
    s.dbDir          = L"";
    s.freshclamConf  = L"";
    s.quarantineDir  = JoinPath(AppRootDir(), L"quarantine");
    s.logDir         = JoinPath(AppRootDir(), L"logs");
    s.lang           = LANG_ZH;
    s.action         = 0;
    s.maxFileSizeMB  = 100;
    s.recursive      = true;
    s.heuristic      = true;
    s.detectPua      = false;
    s.updateOnStart  = false;
    s.minimizeToTray = true;
    s.autoStart      = false;
    s.cacheEngine.clear();
    s.cacheSigs.clear();
    s.cacheSigDate.clear();
    s.cacheKnown.clear();
    s.schedEnabled   = false;
    s.schedHour      = 3;
    s.schedMin       = 0;
    s.schedMode      = 0;
    s.excludeDirs.clear();
    s.rtEnabled      = false;
    s.rtDirs.clear();
    s.rtAction       = 0;   /* 默认只提示不处理，由用户在查杀列表里自行选择 */
    s.rtAutoDevice   = true;
    s.rtScanArchive  = false;  /* 默认不展开压缩包：解包扫描的 CPU / 内存开销成倍增加 */
    s.memSchedEnabled = false; /* 定时内存扫描默认关，由用户显式打开 */
    s.memSchedMin     = 60;
    s.memSchedCpuMax  = 20;
}

/* 在常见位置查找 ClamAV */
void DetectClamAV(Settings& s)
{
    if (!s.clamscanPath.empty() && FileExistsW(s.clamscanPath)) return;

    /* 1) 当前 exe 同级目录（绿色版常见） */
    std::wstring self = GetModuleDir();
    std::vector<std::wstring> dirs;
    if (!self.empty()) dirs.push_back(self);

    /* 2) 常见安装目录 */
    dirs.push_back(L"C:\\Program Files\\ClamAV");
    dirs.push_back(L"C:\\Program Files (x86)\\ClamAV");
    dirs.push_back(L"C:\\ClamAV");
    dirs.push_back(L"C:\\clamav");
    dirs.push_back(L"D:\\Tools\\Clamav");
    dirs.push_back(L"D:\\Tools\\ClamAV");
    dirs.push_back(L"D:\\ClamAV");

    /* 3) 之前记录的安装目录 */
    if (!s.clamavDir.empty()) dirs.insert(dirs.begin(), s.clamavDir);

    /* 4) PATH 里找 */
    wchar_t found[MAX_PATH * 2];
    found[0] = 0;
    if (SearchPathW(NULL, L"clamscan.exe", NULL, MAX_PATH * 2 - 1, found, NULL) > 0)
    {
        std::wstring dir = DirNameOf(std::wstring(found));
        if (!dir.empty()) dirs.insert(dirs.begin(), dir);
    }

    for (size_t i = 0; i < dirs.size(); i++)
    {
        std::wstring cs = JoinPath(dirs[i], L"clamscan.exe");
        if (!FileExistsW(cs)) continue;
        s.clamavDir = dirs[i];
        s.clamscanPath = cs;
        std::wstring fc = JoinPath(dirs[i], L"freshclam.exe");
        if (FileExistsW(fc)) s.freshclamPath = fc;
        else s.freshclamPath = L"";
        std::wstring db = JoinPath(dirs[i], L"database");
        if (s.dbDir.empty() || !DirExistsW(s.dbDir)) s.dbDir = db;
        std::wstring conf = JoinPath(dirs[i], L"freshclam.conf");
        if (s.freshclamConf.empty()) s.freshclamConf = conf;
        return;
    }

    /* 找不到也给出合理默认，用户可手工指定 */
    if (s.clamavDir.empty()) s.clamavDir = L"C:\\Program Files\\ClamAV";
    if (s.clamscanPath.empty()) s.clamscanPath = JoinPath(s.clamavDir, L"clamscan.exe");
    if (s.freshclamPath.empty()) s.freshclamPath = JoinPath(s.clamavDir, L"freshclam.exe");
    if (s.dbDir.empty()) s.dbDir = JoinPath(s.clamavDir, L"database");
    if (s.freshclamConf.empty()) s.freshclamConf = JoinPath(s.clamavDir, L"freshclam.conf");
}

/* ==================================================================
   排除清单（config\exclusions.ini）

   格式（UTF-8，带 BOM，记事本可直接编辑）：
       # 注释
       [Files]
       C:\完整\文件路径.exe
       [Dirs]
       D:\整个目录
   实时防护与手动扫描都从同一个内存列表判断，命中即不送扫描引擎。
   ================================================================== */
static bool ExclHasFile(const std::wstring& p)
{
    for (size_t i = 0; i < g_cfg.excludeFiles.size(); i++)
        if (_wcsicmp(g_cfg.excludeFiles[i].c_str(), p.c_str()) == 0) return true;
    return false;
}

static bool ExclHasDir(const std::wstring& p)
{
    std::wstring t = p;
    while (!t.empty() && (t[t.size() - 1] == L'\\' || t[t.size() - 1] == L'/')) t.erase(t.size() - 1);
    for (size_t i = 0; i < g_cfg.excludeDirs.size(); i++)
    {
        std::wstring d = g_cfg.excludeDirs[i];
        while (!d.empty() && (d[d.size() - 1] == L'\\' || d[d.size() - 1] == L'/')) d.erase(d.size() - 1);
        if (_wcsicmp(d.c_str(), t.c_str()) == 0) return true;
    }
    return false;
}

void LoadExclusions()
{
    std::wstring p = ExclusionsPath();

    if (!FileExistsW(p))
    {
        /* 首次升级：settings.ini 里可能还有旧的 ExcludeDirs / ExcludeFiles，
           直接落成专用文件，之后 settings.ini 不再作为排除项来源 */
        if (!g_cfg.excludeFiles.empty() || !g_cfg.excludeDirs.empty()) SaveExclusions();
        else WriteTextFileAtomicW(p, L"");   /* 占位，保证文件始终存在 */
        return;
    }

    std::wstring txt = ReadTextFileW(p);
    std::vector<std::wstring> lines = SplitW(txt, L'\n');
    std::vector<std::wstring> files, dirs;
    int sec = 1;   /* 1=Files 2=Dirs；没写节名时按文件处理 */
    for (size_t i = 0; i < lines.size(); i++)
    {
        std::wstring ln = lines[i];
        if (!ln.empty() && ln[ln.size() - 1] == L'\r') ln.erase(ln.size() - 1);
        ln = TrimW(ln);
        if (ln.empty()) continue;
        if (ln[0] == L'#' || ln[0] == L';') continue;
        if (ln[0] == L'[')
        {
            std::wstring low = ln;
            for (size_t k = 0; k < low.size(); k++)
                if (low[k] >= L'A' && low[k] <= L'Z') low[k] = (wchar_t)(low[k] + 32);
            sec = (low.find(L"dir") != std::wstring::npos) ? 2 : 1;
            continue;
        }
        if (sec == 2) { if (!ExclHasDir(ln)) dirs.push_back(ln); }
        else          { if (!ExclHasFile(ln)) files.push_back(ln); }
    }
    g_cfg.excludeFiles = files;
    g_cfg.excludeDirs  = dirs;
    LogLine(LSW(L"[排除] 已加载清单：", L"[EXCL] loaded list: ")
            + WInt((int)g_cfg.excludeFiles.size()) + LSW(L" 个文件 / ", L" file(s) / ")
            + WInt((int)g_cfg.excludeDirs.size()) + LSW(L" 个目录  <- ", L" dir(s)  <- ")
            + p);
}

void SaveExclusions()
{
    std::wstring p = ExclusionsPath();
    EnsureDirW(DirNameOf(p));

    std::wstring t;
    t += L"# ClamAV Guard 排除清单（UTF-8，可用记事本编辑）\r\n";
    t += L"# 由「选项设置 → 排除文件」维护；每行一条，支持 # 或 ; 开头的注释。\r\n";
    t += L"# 文件必须写完整路径；目录会连同其下所有子目录一起跳过。\r\n";
    t += L"# 清单里的项目在手动扫描和实时防护中都不会被送交扫描引擎。\r\n\r\n";
    t += L"[Files]\r\n";
    for (size_t i = 0; i < g_cfg.excludeFiles.size(); i++)
        t += g_cfg.excludeFiles[i] + L"\r\n";
    t += L"\r\n[Dirs]\r\n";
    for (size_t i = 0; i < g_cfg.excludeDirs.size(); i++)
        t += g_cfg.excludeDirs[i] + L"\r\n";
    WriteTextFileAtomicW(p, t);      /* 7.6.7：半截的排除清单会让扫描"多扫/漏扫"，必须原子写 */
    LogLine(LSW(L"[排除] 已保存清单：", L"[EXCL] saved list: ")
            + WInt((int)g_cfg.excludeFiles.size()) + LSW(L" 个文件 / ", L" file(s) / ")
            + WInt((int)g_cfg.excludeDirs.size()) + LSW(L" 个目录", L" dir(s)"));
}

/* 7.8.2：配置钳位的唯一入口。
   以前"加载"和"设置对话框"各钳一套，而且两套要求不一样：对话框里
   MaxFileSizeMB 只钳了下界，没有上界。用户在界面上填 999999，本次会话
   就按"几乎无上限"跑，重启后又被加载逻辑压回 4096 —— 同一份配置两次运行
   行为不同，排查时极易误判。
   现在统一成一处：加载后、保存前都过一遍（SaveSettings 入口会调用），
   对话框点"确定"也会经过 SaveSettings，因此三个入口自然一致。 */
void ClampConfig()
{
    if (g_cfg.action < 0 || g_cfg.action > 2) g_cfg.action = 0;
    if (g_cfg.rtAction < 0 || g_cfg.rtAction > 2) g_cfg.rtAction = 0;
    if (g_cfg.lang != LANG_EN) g_cfg.lang = LANG_ZH;

    if (g_cfg.maxFileSizeMB < 0) g_cfg.maxFileSizeMB = 0;
    if (g_cfg.maxFileSizeMB > 4096) g_cfg.maxFileSizeMB = 4096;   /* 4GB：再大 clamd 也吃不下 */

    if (g_cfg.schedHour < 0 || g_cfg.schedHour > 23) g_cfg.schedHour = 3;
    if (g_cfg.schedMin < 0 || g_cfg.schedMin > 59) g_cfg.schedMin = 0;
    if (g_cfg.schedMode < 0 || g_cfg.schedMode > 1) g_cfg.schedMode = 0;

    /* 7.6.7：定时内存巡检的周期/阈值必须钳位。
       memSchedMin = 0 会让 SetTimer(...,0) 变成"消息队列一空就触发"的高频定时器，
       直接把一个核吃满；用户手改 settings.ini 或文件被写坏时就会踩到。 */
    if (g_cfg.memSchedMin < 5 || g_cfg.memSchedMin > 1440) g_cfg.memSchedMin = 60;
    if (g_cfg.memSchedCpuMax < 0 || g_cfg.memSchedCpuMax > 100) g_cfg.memSchedCpuMax = 20;
    g_lang = g_cfg.lang;
}

void LoadSettings()
{
    Defaults(g_cfg);
    IniFile ini;
    std::wstring path = SettingsPath();
    bool existed = FileExistsW(path);
    if (existed) ini.Load(path);

    /* 7.6.2 配置治理：
       文件在、却一条键都读不出来 —— 只可能是写坏了（半截文件 / 编码被改）。
       这时候先留证据（.bad 副本）再回落默认值，避免"配置莫名全丢、还查不到原因"。
       读得出来就顺手留一份 .bak，用户改坏了随时能对照恢复。 */
    if (existed && ini.kv.empty())
    {
        std::wstring bad = path + L".bad";
        CopyFileW(path.c_str(), bad.c_str(), FALSE);
        LogLine(LS(L"[配置] settings.ini 无可用内容，已另存为 .bad 并回落默认值",
                   L"[Config] settings.ini unreadable, saved as .bad and fell back to defaults"));
    }
    else if (existed)
    {
        std::wstring bak = path + L".bak";
        CopyFileW(path.c_str(), bak.c_str(), FALSE);
    }

    g_cfg.clamavDir      = ini.Get(L"ClamAVDir", g_cfg.clamavDir.c_str());
    g_cfg.clamscanPath   = ini.Get(L"ClamscanPath", g_cfg.clamscanPath.c_str());
    g_cfg.freshclamPath  = ini.Get(L"FreshclamPath", g_cfg.freshclamPath.c_str());
    g_cfg.dbDir          = ini.Get(L"DatabaseDir", g_cfg.dbDir.c_str());
    g_cfg.freshclamConf  = ini.Get(L"FreshclamConf", g_cfg.freshclamConf.c_str());
    g_cfg.quarantineDir  = ini.Get(L"QuarantineDir", g_cfg.quarantineDir.c_str());
    g_cfg.logDir         = ini.Get(L"LogDir", g_cfg.logDir.c_str());
    g_cfg.lang           = ini.GetInt(L"Language", g_cfg.lang);
    g_cfg.action         = ini.GetInt(L"ThreatAction", g_cfg.action);
    g_cfg.maxFileSizeMB  = ini.GetInt(L"MaxFileSizeMB", g_cfg.maxFileSizeMB);
    g_cfg.recursive      = ini.GetInt(L"Recursive", g_cfg.recursive ? 1 : 0) != 0;
    g_cfg.heuristic      = ini.GetInt(L"Heuristic", g_cfg.heuristic ? 1 : 0) != 0;
    g_cfg.detectPua      = ini.GetInt(L"DetectPUA", g_cfg.detectPua ? 1 : 0) != 0;
    g_cfg.updateOnStart  = ini.GetInt(L"UpdateOnStart", g_cfg.updateOnStart ? 1 : 0) != 0;
    g_cfg.minimizeToTray = ini.GetInt(L"MinimizeToTray", g_cfg.minimizeToTray ? 1 : 0) != 0;
    g_cfg.autoStart      = ini.GetInt(L"AutoStart", g_cfg.autoStart ? 1 : 0) != 0;
    g_cfg.cacheEngine    = ini.Get(L"CacheEngine", L"");
    g_cfg.cacheSigs      = ini.Get(L"CacheSigs", L"");
    g_cfg.cacheSigDate   = NormalizeDateW(ini.Get(L"CacheSigDate", L""));
    g_cfg.cacheKnown     = ini.Get(L"CacheKnown", L"");
    g_cfg.schedEnabled   = ini.GetInt(L"SchedEnabled", g_cfg.schedEnabled ? 1 : 0) != 0;
    g_cfg.schedHour      = ini.GetInt(L"SchedHour", g_cfg.schedHour);
    g_cfg.schedMin       = ini.GetInt(L"SchedMin", g_cfg.schedMin);
    g_cfg.schedMode      = ini.GetInt(L"SchedMode", g_cfg.schedMode);

    g_cfg.excludeDirs.clear();
    std::wstring ex = ini.Get(L"ExcludeDirs", L"");
    std::vector<std::wstring> parts = SplitW(ex, L'|');
    for (size_t i = 0; i < parts.size(); i++)
    {
        std::wstring t = TrimW(parts[i]);
        if (!t.empty()) g_cfg.excludeDirs.push_back(t);
    }

    g_cfg.excludeFiles.clear();
    std::wstring exf = ini.Get(L"ExcludeFiles", L"");
    std::vector<std::wstring> fparts = SplitW(exf, L'|');
    for (size_t i = 0; i < fparts.size(); i++)
    {
        std::wstring t = TrimW(fparts[i]);
        if (!t.empty()) g_cfg.excludeFiles.push_back(t);
    }

    g_cfg.rtEnabled    = ini.GetInt(L"RTEnabled", g_cfg.rtEnabled ? 1 : 0) != 0;
    g_cfg.rtAction     = ini.GetInt(L"RTAction", g_cfg.rtAction);
    g_cfg.rtAutoDevice = ini.GetInt(L"RTAutoDevice", g_cfg.rtAutoDevice ? 1 : 0) != 0;
    g_cfg.rtScanArchive = ini.GetInt(L"RTScanArchive", g_cfg.rtScanArchive ? 1 : 0) != 0;
    g_cfg.memSchedEnabled = ini.GetInt(L"MemSchedEnabled", g_cfg.memSchedEnabled ? 1 : 0) != 0;
    g_cfg.memSchedMin     = ini.GetInt(L"MemSchedMin", g_cfg.memSchedMin);
    g_cfg.memSchedCpuMax  = ini.GetInt(L"MemSchedCpuMax", g_cfg.memSchedCpuMax);

    g_cfg.rtDirs.clear();
    std::wstring rtd = ini.Get(L"RTDirs", L"");
    std::vector<std::wstring> rparts = SplitW(rtd, L'|');
    for (size_t i = 0; i < rparts.size(); i++)
    {
        std::wstring t = TrimW(rparts[i]);
        if (!t.empty()) g_cfg.rtDirs.push_back(t);
    }

    DetectClamAV(g_cfg);

    /* 7.0：目录自建 + 读引擎状态缓存（都只碰文件，不启动进程）+ 路径单点化。
       applyEnginePaths 必须放在 DetectClamAV 之后，保证 engine\ 优先于外部探测结果 */
    EnsureEngineDirs();
    LoadEngineState();
    ApplyEnginePaths(g_cfg);    /* 未配置时默认放在 exe 同级目录；用户自定义过就尊重配置 */
    {
        std::wstring root = AppRootDir();
        if (g_cfg.logDir.empty())        g_cfg.logDir        = JoinPath(root, L"logs");
        if (g_cfg.quarantineDir.empty()) g_cfg.quarantineDir = JoinPath(root, L"quarantine");
    }
    /* 7.8.2：所有取值钳位收敛到 ClampConfig 一处（见其上方注释） */
    ClampConfig();
    EnsureDirW(g_cfg.quarantineDir);
    EnsureDirW(g_cfg.logDir);

    /* 排除项以 config\exclusions.ini 为准（上面从 settings.ini 读的旧键仅用于首次迁移） */
    LoadExclusions();
}

void SaveSettings()
{
    ClampConfig();          /* 7.8.2：写盘前统一钳位，内存里的 g_cfg 也一并纠正 */
    IniFile ini;
    std::wstring path = SettingsPath();
    if (FileExistsW(path)) ini.Load(path);

    ini.Set(L"ClamAVDir", g_cfg.clamavDir);
    ini.Set(L"ClamscanPath", g_cfg.clamscanPath);
    ini.Set(L"FreshclamPath", g_cfg.freshclamPath);
    ini.Set(L"DatabaseDir", g_cfg.dbDir);
    ini.Set(L"FreshclamConf", g_cfg.freshclamConf);
    ini.Set(L"QuarantineDir", g_cfg.quarantineDir);
    ini.Set(L"LogDir", g_cfg.logDir);
    ini.Set(L"Language", WInt(g_cfg.lang));
    ini.Set(L"ThreatAction", WInt(g_cfg.action));
    ini.Set(L"MaxFileSizeMB", WInt(g_cfg.maxFileSizeMB));
    ini.Set(L"Recursive", g_cfg.recursive ? L"1" : L"0");
    ini.Set(L"Heuristic", g_cfg.heuristic ? L"1" : L"0");
    ini.Set(L"DetectPUA", g_cfg.detectPua ? L"1" : L"0");
    ini.Set(L"UpdateOnStart", g_cfg.updateOnStart ? L"1" : L"0");
    ini.Set(L"MinimizeToTray", g_cfg.minimizeToTray ? L"1" : L"0");
    ini.Set(L"AutoStart", g_cfg.autoStart ? L"1" : L"0");
    ini.Set(L"CacheEngine", g_cfg.cacheEngine);
    ini.Set(L"CacheSigs", g_cfg.cacheSigs);
    ini.Set(L"CacheSigDate", g_cfg.cacheSigDate);
    ini.Set(L"CacheKnown", g_cfg.cacheKnown);
    ini.Set(L"SchedEnabled", g_cfg.schedEnabled ? L"1" : L"0");
    ini.Set(L"SchedHour", WInt(g_cfg.schedHour));
    ini.Set(L"SchedMin", WInt(g_cfg.schedMin));
    ini.Set(L"SchedMode", WInt(g_cfg.schedMode));

    std::wstring ex;
    for (size_t i = 0; i < g_cfg.excludeDirs.size(); i++)
    {
        if (!ex.empty()) ex += L"|";
        ex += g_cfg.excludeDirs[i];
    }
    ini.Set(L"ExcludeDirs", ex);

    std::wstring exf;
    for (size_t i = 0; i < g_cfg.excludeFiles.size(); i++)
    {
        if (!exf.empty()) exf += L"|";
        exf += g_cfg.excludeFiles[i];
    }
    ini.Set(L"ExcludeFiles", exf);

    ini.Set(L"RTEnabled", g_cfg.rtEnabled ? L"1" : L"0");
    ini.Set(L"RTAction", WInt(g_cfg.rtAction));
    ini.Set(L"RTAutoDevice", g_cfg.rtAutoDevice ? L"1" : L"0");
    ini.Set(L"RTScanArchive", g_cfg.rtScanArchive ? L"1" : L"0");
    ini.Set(L"MemSchedEnabled", g_cfg.memSchedEnabled ? L"1" : L"0");
    ini.Set(L"MemSchedMin", WInt(g_cfg.memSchedMin));
    ini.Set(L"MemSchedCpuMax", WInt(g_cfg.memSchedCpuMax));
    std::wstring rtd;
    for (size_t i = 0; i < g_cfg.rtDirs.size(); i++)
    {
        if (!rtd.empty()) rtd += L"|";
        rtd += g_cfg.rtDirs[i];
    }
    ini.Set(L"RTDirs", rtd);
    ini.Save(path);
    /* settings.ini 里的 ExcludeDirs/ExcludeFiles 只为向下兼容保留；权威副本写进专用文件 */
    SaveExclusions();
    EnsureDirW(g_cfg.quarantineDir);
    EnsureDirW(g_cfg.logDir);
    /* 7.6.7：配置落盘后立刻刷新实时防护的只读快照。
       必须在这里（UI 线程、g_cfg 刚被写完整）做，工作线程才不会读到
       "正在被 clear()/push_back() 的容器"。 */
    RtRefreshCfg();
}

/* ==================================================================
   开机自动启动（HKCU\...\Run）
   ================================================================== */
static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kRunVal = L"ClamAVGuard";

void ApplyAutoStart(bool on)
{
    HKEY k = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, NULL, 0,
                        KEY_SET_VALUE | KEY_QUERY_VALUE, NULL, &k, NULL) != ERROR_SUCCESS)
        return;

    if (on)
    {
        wchar_t exe[MAX_PATH * 2];
        exe[0] = 0;
        GetModuleFileNameW(NULL, exe, MAX_PATH * 2 - 1);
        std::wstring v = L"\"";
        v += exe;
        /* 6.5 起：不带参数即静默（只在托盘驻留），所以自启项不需要再加 /tray */
        v += L"\"";
        RegSetValueExW(k, kRunVal, 0, REG_SZ, (const BYTE*)v.c_str(),
                       (DWORD)((v.size() + 1) * sizeof(wchar_t)));
    }
    else
    {
        RegDeleteValueW(k, kRunVal);
    }
    RegCloseKey(k);
}

bool QueryAutoStart()
{
    HKEY k = NULL;
    bool on = false;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &k) == ERROR_SUCCESS)
    {
        wchar_t buf[MAX_PATH * 2];
        DWORD cb = sizeof(buf);
        DWORD type = 0;
        if (RegQueryValueExW(k, kRunVal, NULL, &type, (BYTE*)buf, &cb) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ))
            on = true;
        RegCloseKey(k);
    }
    return on;
}

/* ==================================================================
   freshclam.conf 生成
   ================================================================== */
static std::wstring ToConfPath(const std::wstring& p)
{
    /* 配置里用正斜杠，避免反斜杠转义问题 */
    std::wstring r;
    for (size_t i = 0; i < p.size(); i++)
        r += (p[i] == L'\\') ? L'/' : p[i];
    return r;
}

std::wstring BuildFreshclamConf(const Settings& s)
{
    std::wstring c;
    c += L"##\r\n";
    c += L"##  freshclam.conf  -  由 ClamAV Guard 生成\r\n";
    c += L"##  生成时间: " + NowString(L"%Y-%m-%d %H:%M") + L"\r\n";
    c += L"##\r\n\r\n";

    c += L"# 病毒库目录\r\n";
    c += L"DatabaseDirectory \"" + ToConfPath(s.dbDir) + L"\"\r\n\r\n";

    /* 7.0：证书目录是 1.5 才有的配置项，1.4.x 写了会直接
       "ERROR: Parse error ... Unknown option CVDCertsDirectory" 并以退出码 2 结束，
       所以按在用引擎的能力表决定写不写 */
    if (EngineSupports(L"CVDCertsDirectory"))
    {
        std::wstring certs = CertsDirPath();
        c += L"# CVD 验签证书目录（1.5 及以上引擎）\r\n";
        c += L"CVDCertsDirectory \"" + ToConfPath(certs) + L"\"\r\n\r\n";
    }
    else
    {
        c += L"# 当前引擎 " + g_eng.ver + L" 不支持 CVDCertsDirectory，已跳过该项\r\n\r\n";
    }

    c += L"# 升级日志\r\n";
    c += L"UpdateLogFile \"" + ToConfPath(JoinPath(s.logDir, L"freshclam.log")) + L"\"\r\n\r\n";

    c += L"# 是否写日志时间戳 / 详细日志\r\n";
    c += L"LogTime yes\r\n";
    c += L"LogVerbose no\r\n\r\n";

    c += L"# 官方镜像（可按需增加国内镜像）\r\n";
    c += L"DatabaseMirror database.clamav.net\r\n\r\n";

    c += L"# 每天检查更新次数\r\n";
    c += L"Checks 12\r\n\r\n";

    c += L"# 下载失败重试次数\r\n";
    c += L"MaxAttempts 5\r\n\r\n";

    c += L"# 连接超时（秒）\r\n";
    c += L"ConnectTimeout 30\r\n";
    c += L"ReceiveTimeout 60\r\n\r\n";

    c += L"# 是否检查新版本提醒（0 表示关闭）\r\n";
    c += L"NotifyClamd no\r\n\r\n";

    c += L"# 若需要代理，取消下面两行注释并填写\r\n";
    c += L"#HTTPProxyServer proxy.example.com\r\n";
    c += L"#HTTPProxyPort 8080\r\n";
    c += L"#HTTPProxyUsername user\r\n";
    c += L"#HTTPProxyPassword pass\r\n";
    return c;
}

bool EnsureFreshclamConf(bool overwrite)
{
    if (g_cfg.freshclamConf.empty()) return false;
    if (!overwrite && FileExistsW(g_cfg.freshclamConf)) return true;
    EnsureDirW(DirNameOf(g_cfg.freshclamConf));
    std::wstring text = BuildFreshclamConf(g_cfg);
    /* 配置文件必须是 ANSI/UTF-8 无 BOM 才能被 freshclam 正确读取 */
    return WriteFileBytes(g_cfg.freshclamConf, WideToUtf8(text));
}
