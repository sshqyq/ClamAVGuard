/* ------------------------------------------------------------------
   ClamAV Guard  -  ClamAV 图形化前端
   app.h : 公共声明（设置结构、全局变量、对外函数）
   编译环境 : Dev-C++ (GCC 3.4.2 / MinGW32)，仅依赖 Win32 API
   ------------------------------------------------------------------ */
#ifndef CLAMAVGUI_APP_H
#define CLAMAVGUI_APP_H

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#ifndef WINVER
#define WINVER 0x0501
#endif
#ifndef _WIN32_IE
#define _WIN32_IE 0x0501
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <string>
#include <vector>

#define APP_NAME    L"ClamAV Guard"
#define APP_TITLE   L"ClamAV Guard 6.6  -  ClamAV 图形前端"
#define APP_TITLE_EN L"ClamAV Guard 6.6  -  Antivirus Frontend"
#define APP_VER     L"6.6.0"

/* ---------------- 界面语言 ---------------- */
#define LANG_ZH  0
#define LANG_EN  1
extern int g_lang;                 /* 0 = 简体中文，1 = English */

/* 双语文案选择：中文在前，英文在后 */
inline const wchar_t* LS(const wchar_t* zh, const wchar_t* en)
{
    return (g_lang == LANG_EN) ? en : zh;
}
inline std::wstring LSW(const std::wstring& zh, const std::wstring& en)
{
    return (g_lang == LANG_EN) ? en : zh;
}

/* ---------------- 自定义消息 ---------------- */
#define WM_APP_BATCH    (WM_APP + 1)   /* LPARAM = new std::wstring (多行输出) */
#define WM_APP_DONE     (WM_APP + 2)   /* WPARAM = 进程退出码 */
#define WM_APP_VERINFO  (WM_APP + 3)   /* LPARAM = new VerInfo */
#define WM_APP_TRAY     (WM_APP + 4)
#define WM_APP_RT       (WM_APP + 5)   /* LPARAM = new RtEvent（实时防护事件） */
#define WM_APP_RT_DONE  (WM_APP + 6)   /* 实时防护启动/重启线程结束 */
#define WM_APP_MEMCHK   (WM_APP + 7)   /* WPARAM = 采样到的 CPU 利用率（百分比） */
#define WM_APP_QUIET_HIDE (WM_APP + 8) /* 隐藏模式下"把主界面收回去"的内部请求 */

/* 老 MinGW（GCC 3.4.2 那套 shellapi.h）没有这几个气泡通知码，自己补 */
#ifndef NIN_BALLOONUSERCLICK
#define NIN_BALLOONUSERCLICK (WM_USER + 5)   /* 用户点击了气泡 */
#endif
#ifndef NIN_BALLOONTIMEOUT
#define NIN_BALLOONTIMEOUT   (WM_USER + 4)   /* 气泡超时自动消失 */
#endif

/* 实时防护 -> 主线程的事件 */
enum {
    RT_EV_STARTED = 0,   /* file = 监视目录数 */
    RT_EV_HIT     = 1,   /* file = 路径，name = 病毒名 */
    RT_EV_ERROR   = 2,   /* file = 附带路径，name = 错误说明 */
    RT_EV_STOPPED = 3
};
struct RtEvent {
    int kind;
    std::wstring file;
    std::wstring name;
};

/* ---------------- 老 SDK 常量补丁 ---------------- */
#ifndef CLEARTYPE_QUALITY
#define CLEARTYPE_QUALITY 5
#endif
#ifndef ANTIALIASED_QUALITY
#define ANTIALIASED_QUALITY 4
#endif
#ifndef PBS_MARQUEE
#define PBS_MARQUEE 0x08
#endif
#ifndef PBM_SETMARQUEE
#define PBM_SETMARQUEE (WM_USER + 10)
#endif
#ifndef LVS_EX_DOUBLEBUFFER
#define LVS_EX_DOUBLEBUFFER 0x00010000
#endif
#ifndef LVS_EX_GRIDLINES
#define LVS_EX_GRIDLINES 0x00000001
#endif
#ifndef ICC_PROGRESS_CLASS
#define ICC_PROGRESS_CLASS 0x00000020
#endif
#ifndef BIF_NEWDIALOGSTYLE
#define BIF_NEWDIALOGSTYLE 0x0040
#endif
#ifndef NIF_INFO
#define NIF_INFO 0x00000010
#endif
#ifndef EM_SETREADONLY
#define EM_SETREADONLY (WM_USER + 31)
#endif
#ifndef TVS_HASBUTTONS
#define TVS_HASBUTTONS 0x0001
#endif

/* ---------------- 控件 ID ---------------- */
enum {
    IDC_BTN_QUICK = 1001,
    IDC_BTN_FULL,
    IDC_BTN_CUSTOM,
    IDC_BTN_FILE,
    IDC_BTN_UPDATE,
    IDC_BTN_STOP,
    IDC_GRP_INFO,
    IDC_LBL_STATE,
    IDC_LBL_DB,
    IDC_LBL_ENG,
    IDC_LBL_SIGVER,
    IDC_LBL_PATH,
    IDC_LBL_ACTION,
    IDC_LIST,
    IDC_LBL_LOG,
    IDC_LOG,
    IDC_STATUS,
    IDC_PROGRESS,

    IDC_BTN_MEM = 1030,

    IDC_NAV_FIRST = 1100,   /* 左侧导航：查杀/升级/隔离区/日志/设置/关于 */
    IDC_NAV_SCAN = 1100,
    IDC_NAV_UPDATE,
    IDC_NAV_QUAR,
    IDC_NAV_LOG,
    IDC_NAV_SETTINGS,
    IDC_NAV_ABOUT,

    /* 3.0：标签页 + 主查杀大按钮 */
    IDC_TAB_MAIN = 1200,
    IDC_TAB_DB,
    IDC_TAB_QUAR,
    IDC_SUBTAB_LIST = 1210,
    IDC_SUBTAB_LOG,
    IDC_BTN_BIG = 1031,
    IDC_AUTO_START = 1032,

    IDM_SCAN_FILE = 2001,
    IDM_EXIT,
    IDM_SCAN_QUICK,
    IDM_SCAN_FULL,
    IDM_SCAN_FOLDER,
    IDM_SCAN_STOP,
    IDM_UPD_NOW,
    IDM_UPD_CONF,
    IDM_UPD_OPENDB,
    IDM_QUAR_OPEN,
    IDM_QUAR_CLEAR,
    IDM_TOOL_SETTINGS,
    IDM_TOOL_OPENLOG,
    IDM_TOOL_CLEARLOG,
    IDM_HELP_ABOUT,

    IDM_TRAY_SHOW = 2101,
    IDM_TRAY_SCAN,
    IDM_TRAY_UPDATE,
    IDM_TRAY_EXIT,

    IDM_SCAN_MEM = 2200,

    /* 设置 / freshclam / 隔离区 对话框内部 ID */
    IDC_SET_BASE = 3000
};

/* ---------------- 设置 ---------------- */
struct Settings {
    std::wstring clamavDir;      /* ClamAV 安装目录            */
    std::wstring clamscanPath;   /* clamscan.exe               */
    std::wstring freshclamPath;  /* freshclam.exe              */
    std::wstring dbDir;          /* 病毒库目录                 */
    std::wstring freshclamConf;  /* freshclam.conf 路径        */
    std::wstring quarantineDir;  /* 隔离区目录                 */
    std::wstring logDir;         /* 日志目录                   */
    int  lang;                   /* 界面语言 0=中文 1=英文      */
    int  action;                 /* 0=仅报告 1=自动隔离 2=自动删除 */
    int  maxFileSizeMB;          /* 0 = 不限制                 */
    bool recursive;              /* 扫描子目录                 */
    bool heuristic;              /* --heuristic-alerts         */
    bool detectPua;              /* --detect-pua               */
    bool updateOnStart;          /* 启动时自动升级病毒库       */
    bool minimizeToTray;         /* 关闭窗口最小化到托盘       */
    bool autoStart;              /* 开机自动启动（写注册表 Run）*/
    std::wstring cacheEngine;    /* 上次探测到的引擎版本（启动即显示）*/
    std::wstring cacheSigs;      /* 上次探测到的病毒库版本      */
    std::wstring cacheSigDate;   /* 上次探测到的库文件时间      */
    std::wstring cacheKnown;     /* 上次扫描得到的特征总数      */
    bool schedEnabled;           /* 定时扫描开关               */
    int  schedHour;
    int  schedMin;
    int  schedMode;              /* 0=快速 1=全盘              */
    std::vector<std::wstring> excludeDirs;
    std::vector<std::wstring> excludeFiles;   /* 单个文件级排除（对话框里"排除此文件"写入） */

    /* ---- 实时防护 ---- */
    bool rtEnabled;              /* 实时防护总开关             */
    std::vector<std::wstring> rtDirs;  /* 监视目录（空 = 默认目录）  */
    int  rtAction;               /* 命中动作 0=仅报告 1=隔离 2=删除 */
    bool rtAutoDevice;           /* 插入可移动盘自动纳入监视   */
    bool rtScanArchive;          /* 实时防护是否展开压缩包扫描（默认关） */

    /* ---- 定时内存扫描（依赖实时防护开启） ---- */
    bool memSchedEnabled;        /* 是否按间隔自动扫描内存（默认关）   */
    int  memSchedMin;            /* 间隔（分钟，默认 60）              */
    int  memSchedCpuMax;         /* CPU 利用率阈值（%，默认 20，超过则跳过本次） */
};

/* ---------------- 扫描 / 威胁 ---------------- */
struct ThreatItem {
    std::wstring file;
    std::wstring name;
    std::wstring src;      /* 来源：实时监控 / 扫描 */
    std::wstring action;
    int row;
};

struct ScanStats {
    bool  running;
    int   mode;            /* 0待机 1快速 2全盘 3目录 4文件 5更新病毒库 */
    std::wstring target;
    int   scannedFiles;
    int   infectedFiles;
    int   errorCount;
    int   knownViruses;
    DWORD startTick;
    std::wstring engine;
    std::wstring sigs;
    std::wstring sigDate;
    std::wstring lastSummary;
};

struct VerInfo {
    std::wstring engine;
    std::wstring sigs;
    std::wstring sigDate;
    std::wstring raw;
    bool ok;
};

/* ---------------- 全局 ---------------- */
extern Settings g_cfg;
extern bool g_silentJob;   /* 后台静默任务：不弹任何提示窗口 */
extern ScanStats g_scan;
extern std::vector<ThreatItem> g_threats;
extern HWND g_hMain;               /* 主界面：静默启动时为 NULL */
extern HWND g_hHost;               /* 宿主窗：静默启动时唯一存在的窗口 */
extern HWND g_hUi;                 /* = g_hMain ? g_hMain : g_hHost，后台消息投这里 */
bool EnsureMainWindow();           /* 按需创建主界面 */
extern HWND g_hList;
extern HWND g_hLog;
extern HWND g_hStatus;
extern HWND g_hProgress;
extern HINSTANCE g_hInst;
extern HFONT g_fUI;
extern HFONT g_fBold;
extern HFONT g_fBig;
extern HFONT g_fMono;

/* ---------------- util.cpp ---------------- */
std::wstring WidenA(const std::string& s);
std::wstring Utf8ToWide(const std::string& s);
std::wstring AutoWiden(const std::string& bytes);
std::string  NarrowW(const std::wstring& s);
std::string  WideToUtf8(const std::wstring& s);
std::wstring WInt(int v);
std::wstring WFloat(double v, int dec);
std::wstring FormatThousands(int v);
std::wstring Pad2(int v);
std::wstring FormatDuration(DWORD secs);
std::wstring TrimW(const std::wstring& s);
std::wstring NormalizeNewlinesW(const std::wstring& s);
bool StartsWithW(const std::wstring& s, const wchar_t* p);
bool EndsWithW(const std::wstring& s, const wchar_t* p);
bool ContainsW(const std::wstring& s, const wchar_t* p);
std::vector<std::wstring> SplitLines(const std::wstring& s);
std::vector<std::wstring> SplitW(const std::wstring& s, wchar_t sep);
bool FileExistsW(const std::wstring& p);
bool DirExistsW(const std::wstring& p);
bool EnsureDirW(const std::wstring& p);
std::wstring JoinPath(const std::wstring& a, const std::wstring& b);
std::wstring FileNameOf(const std::wstring& p);
std::wstring DirNameOf(const std::wstring& p);
std::wstring ExtOf(const std::wstring& p);
std::string  ReadFileBytes(const std::wstring& p);
bool WriteFileBytes(const std::wstring& p, const std::string& data);
std::wstring ReadTextFileW(const std::wstring& p);
bool WriteTextFileW(const std::wstring& p, const std::wstring& text);
bool AppendTextFileW(const std::wstring& p, const std::wstring& text);
std::wstring FormatFileTimeW(const FILETIME& ft);
std::wstring NowString(const wchar_t* fmt);
std::wstring StampString();
std::wstring GetEnvW(const wchar_t* name);
std::wstring QuoteArgW(const std::wstring& s);
std::wstring GetAppDataDir();
std::wstring AppRootDir();
std::wstring GetModuleDir();
bool FileSizeW(const std::wstring& p, unsigned __int64* out);
std::wstring HumanSize(unsigned __int64 bytes);
std::vector<std::wstring> FixedDrives();

/* ---------------- settings.cpp ---------------- */
std::wstring SettingsPath();
std::wstring ExclusionsPath();      /* config\exclusions.ini —— 排除清单专用文件 */
void LoadExclusions();              /* 读取清单到 g_cfg.excludeFiles / excludeDirs */
void SaveExclusions();              /* 把当前内存中的清单写回专用文件 */
void LoadSettings();
void SaveSettings();
void ApplyAutoStart(bool on);
bool QueryAutoStart();
void DetectClamAV(Settings& s);
std::wstring BuildFreshclamConf(const Settings& s);
bool EnsureFreshclamConf(bool overwrite);

/* ---------------- proc.cpp ---------------- */
bool RunCapture(const std::wstring& exe, const std::wstring& args,
                std::wstring& output, DWORD timeoutMs, DWORD* exitCode);
bool StartJob(const std::wstring& exe, const std::wstring& args);
void StopJob();
void KillClamResidue();      /* 退出兜底：清掉本程序的 ClamAV 子进程残留 */
bool JobRunning();
/* 进程守护 Job：进程一退出（含被强杀）就把所有子进程（clamscan / freshclam / clamd）一起收掉 */
void InitKillJob();
HANDLE KillJobHandle();
/* 把已创建的子进程挂进守护 Job（实时防护自己拉起的 clamd 用） */
bool AssignToKillJob(HANDLE proc);

/* ---------------- scan.cpp ---------------- */
void ArmMemSchedTimer();     /* 按当前配置（重新）布置定时内存扫描的定时器 */
void ScanQuick();
void ScanMemory();
void ScanAll();
void ScanFull();
void ScanFolder(const std::wstring& dir);
void ScanFiles(const std::vector<std::wstring>& files);
void UpdateDatabase();
void StopScan();
void OnOutputLine(const std::wstring& line);
void OnJobFinished(DWORD exitCode);
void ApplyThreatActions();
void RefreshVersionInfoAsync();
void LoadOfflineVerInfo();
void RefreshDbFileInfo();

struct QuarEntry {
    std::wstring id;
    std::wstring origPath;
    std::wstring threat;
    std::wstring when;
};
std::vector<QuarEntry> LoadQuarantine();
bool QuarantineFile(const std::wstring& file, const std::wstring& threat, std::wstring& err);
bool RestoreQuarantine(const std::wstring& id, std::wstring& err);
bool DeleteQuarantine(const std::wstring& id, std::wstring& err);
void ClearQuarantine();

/* ---------------- main.cpp（供其它模块调用） ---------------- */
void LogLine(const std::wstring& s);
void LogClear();
void LogBeginSession(const std::wstring& title);
void SetBusy(bool busy);
void RefreshInfoPanel();
void ShowNotice(HWND owner, const wchar_t* title, const std::wstring& body, bool warn);
bool NoticeActive();
bool ShowConfirm(HWND owner, const wchar_t* title, const std::wstring& body,
                 const wchar_t* okLabel, const wchar_t* cancelLabel);
int  AskThreatAction(HWND owner, const std::wstring& body);
void SetStatusPart(int idx, const std::wstring& s);
std::wstring Win32ErrText(DWORD err);
void ClearThreats();
std::wstring ThreatKindCn(const std::wstring& sig);
std::wstring ThreatFamily(const std::wstring& sig);
std::wstring NormalizeDateW(const std::wstring& in);
std::wstring DateCn(const std::wstring& s);
void AddThreatRow(const ThreatItem& t);
void UpdateThreatAction(int row, const std::wstring& action);
int  GetThreatRowCount();

/* ---------------- rtprotect.cpp（实时防护） ---------------- */
bool RtStart();
void RtStop();
void RtRestart();
void RtRestartAsync();
bool RtIsActive();
bool RtEngineReady();
int  RtHitCount();
void RtResetHitCount();
void RtWatchedDirs(std::vector<std::wstring>& v);
void RtDefaultDirs(std::vector<std::wstring>& v);

/* ---------------- dialogs.cpp ---------------- */
void ShowSettingsDialog(HWND owner);
void ShowFreshclamDialog(HWND owner);
void ShowQuarantineDialog(HWND owner);
void ShowAboutDialog(HWND owner);

#endif /* CLAMAVGUI_APP_H */
