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
/* 8.2.0：老 SDK（GCC 3.4 自带的 MinGW 头）里没有 CS_DROPSHADOW，值来自 winuser.h */
#ifndef CS_DROPSHADOW
#define CS_DROPSHADOW 0x00020000
#endif
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <string>
#include <vector>

#define APP_NAME    L"ClamAV Guard"
#define APP_TITLE   L"ClamAV Guard 8.2.4  -  ClamAV 图形前端"
#define APP_TITLE_EN L"ClamAV Guard 8.2.4  -  Antivirus Frontend"
#define APP_VER     L"8.2.4"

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
#define WM_APP_DONE     (WM_APP + 2)   /* WPARAM = 退出码，LPARAM = 任务号（8.2.0 起） */
#define WM_APP_VERINFO  (WM_APP + 3)   /* LPARAM = new VerInfo */
#define WM_APP_TRAY     (WM_APP + 4)
#define WM_APP_RT       (WM_APP + 5)   /* LPARAM = new RtEvent（实时防护事件） */
#define WM_APP_RT_DONE  (WM_APP + 6)   /* 实时防护启动/重启线程结束 */
#define WM_APP_MEMCHK   (WM_APP + 7)   /* WPARAM = 采样到的 CPU 利用率（百分比） */
#define WM_APP_QUIET_HIDE (WM_APP + 8) /* 隐藏模式下"把主界面收回去"的内部请求 */
#define WM_APP_ENGPROG (WM_APP + 9)   /* WPARAM = 百分比，LPARAM = new std::wstring 阶段说明 */
#define WM_APP_ENGDONE (WM_APP + 10)  /* LPARAM = new EngineSwitchResult */
#define WM_APP_ENGCHK  (WM_APP + 11)  /* LPARAM = new std::wstring 官方版本检查结果 */
/* 7.6.7：工作线程写日志的搬运通知（无参数，主线程收到后把队列里的行刷到日志框） */
#define WM_APP_LOGFLUSH (WM_APP + 12)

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
/* 7.6.8：在线升级进度条用（老 SDK 头文件里可能没有） */
#ifndef PBM_SETPOS
#define PBM_SETPOS (WM_USER + 2)
#endif
#ifndef PBM_SETRANGE32
#define PBM_SETRANGE32 (WM_USER + 6)
#endif
#ifndef PBM_SETSTATE
#define PBM_SETSTATE (WM_USER + 16)
#endif
#ifndef PBM_SETBARCOLOR
#define PBM_SETBARCOLOR (WM_USER + 9)
#endif
#ifndef PBST_NORMAL
#define PBST_NORMAL 0x0001
#define PBST_ERROR  0x0002
#define PBST_PAUSED 0x0003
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

    /* 7.5：查杀结果区 —— 汇总条 / 筛选 / 一键处置 / 空态引导 */
    IDC_SUM_INFO = 1040,
    IDC_FLT_BTN,
    IDC_TREAT_BTN,
    IDC_EMPTY_HINT,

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
    IDM_TOOL_VIEWLOG,       /* 7.5.2：主界面不再嵌日志窗口，改为打开当日日志文件 */
    IDM_HELP_ABOUT,

    IDM_TRAY_SHOW = 2101,
    IDM_TRAY_SCAN,
    IDM_TRAY_SCANWIN,       /* 8.0：把后台扫描的详情窗口叫回来 */
    IDM_TRAY_UPDATE,
    IDM_TRAY_EXIT,

    IDM_SCAN_MEM = 2200,

    /* 7.2：引擎管理器（独立窗口，不进「选项设置」） */
    IDM_ENGINE_MGR = 2300,

    /* 7.5：查杀结果导出 / 筛选 */
    IDM_EXPORT_CSV = 2400,
    IDM_FLT_ALL,
    IDM_FLT_PENDING,
    IDM_FLT_DONE,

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
    std::wstring foundAt;  /* 7.5：发现时间（HH:MM:SS），排序与导出用 */
    int row;               /* 废弃：7.5 起列表行号与下标解耦，改用 ThreatDataIndex() */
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
    /* 7.6.8 在线升级阶段进度：freshclam 没有字节级进度，按它固定的处理顺序
       （连接 → daily → main → bytecode → 收尾）映射成 0..100 的总体百分比 */
    int   updPct;          /* 0..100 */
    int   updStage;        /* 0 连接 / 1 daily / 2 main / 3 bytecode / 4 收尾 */
    DWORD updTick;         /* 最近一次有进展的时刻：久无输出时进度条转"不确定"流动条 */
    std::wstring updText;  /* 当前阶段文字，例如「正在下载 daily 病毒库（1/3）」 */
    /* 7.6.9 升级确认页的总结数据：升级前快照 + freshclam 各库结果 */
    std::wstring updOldVer;     /* 升级前的 daily 版本号 */
    int   updOldTotal;          /* 升级前特征总数（读库文件头，取不到用 CacheKnown） */
    int   updDbStatus[3];       /* 0 未见结果 / 1 已是最新 / 2 已更新（daily/main/bytecode） */
    int   updDbSigs[3];         /* 各库 sigs 数 */
    bool  updAnyUpdated;        /* 本次是否至少更新了一个库 */
    /* 8.0 扫描窗口的实时统计。
       注意与 scannedFiles 的分工：scannedFiles 最终以 clamscan 的汇总行为准，
       下面这几个只是"扫描过程中给界面看的"，不参与结果统计。 */
    std::wstring curFile;       /* 引擎刚刚报告的那个文件 */
    int   skippedFiles;         /* 清单统计时被排除规则挡掉的文件数 */
    DWORD loadMs;               /* 从启动 clamscan 到第一个文件结果的耗时（≈引擎+库载入） */
};

struct VerInfo {
    std::wstring engine;
    std::wstring sigs;
    std::wstring sigDate;
    std::wstring raw;
    bool ok;
};

/* ---------------- 引擎状态（7.0：多引擎切换的缓存与能力判定） ---------------- */
struct EngineState {
    std::wstring dir;          /* 在用引擎目录（一般就是 <程序目录>\engine） */
    std::wstring ver;          /* 1.5.5 这种纯版本号，空 = 未知 */
    std::wstring arch;         /* x64 / win32 / arm64 */
    std::wstring sigs;         /* 病毒库版本号 */
    std::wstring sigDate;      /* 病毒库时间 */
    std::wstring known;        /* 特征总数 */
    std::wstring pkg;          /* 来源包名或 manual-copy 标记 */
    std::wstring installedAt;
    std::wstring capsHash;     /* 生成 prepared 配置时用的能力表哈希 */
};
extern EngineState g_eng;      /* 启动只读本缓存，不启动任何进程 */

struct EnginePkg {
    std::wstring file;         /* 文件名 */
    std::wstring ver;          /* 解析出的版本 */
    std::wstring arch;         /* x64 / win32 / arm64 / ? */
    std::wstring line;         /* LTS / Latest / 预发布 */
    unsigned __int64 size;     /* 字节 */
    bool         usable;       /* 架构与本机一致 */
    bool         osOk;         /* 系统版本满足 1.x 要求 */
    std::wstring note;         /* 状态说明 */
};

/* ---------------- 全局 ---------------- */
extern Settings g_cfg;
extern bool g_silentJob;   /* 后台静默任务：不弹任何提示窗口 */
extern ScanStats g_scan;
extern std::vector<ThreatItem> g_threats;
extern int g_threatOverflow;      /* 7.8.2：超出显示上限、只计数的条数 */
extern HWND g_hMain;               /* 主界面：静默启动时为 NULL */
extern HWND g_hHost;               /* 宿主窗：静默启动时唯一存在的窗口 */
extern HWND g_hUi;                 /* = g_hMain ? g_hMain : g_hHost，后台消息投这里 */
bool EnsureMainWindow();           /* 按需创建主界面 */
extern HWND g_hList;
extern HWND g_hLog;
extern HWND g_hStatus;
extern HWND g_hProgress;
extern HWND g_hProgressPct;
extern HINSTANCE g_hInst;
extern HFONT g_fUI;
extern HFONT g_fBold;
extern HFONT g_fBig;
extern HFONT g_fMono;

/* ==================================================================
   8.2.4 skinui.cpp：设置 / 引擎管理 / 升级配置 / 隔离区 / 引擎进度
   这五个窗口原来是系统标题栏 + COLOR_BTNFACE + 原生控件的"系统对话框"，
   和主界面、扫描窗、升级窗的蓝色皮肤完全两个风格。
   这里把公共的画法抽出来：渐变、圆角面板、标题条、按钮、输入框边框、
   页签条、列表美化，以及**每类窗口自己的左上角图标**。
   坐标一律由调用方按 DPI 换算好再传进来（和 main.cpp 的 S() 同一套）。
   ================================================================== */
enum {
    SKIN_IC_SHIELD = 0,   /* 盾牌：主界面品牌 */
    SKIN_IC_SETTINGS,     /* 滑杆：选项设置 */
    SKIN_IC_ENGINE,       /* 六角螺母：引擎管理器 */
    SKIN_IC_SWAP,         /* 循环箭头：引擎切换/安装进度 */
    SKIN_IC_DOC,          /* 文档：升级配置 */
    SKIN_IC_FOLDER,       /* 文件夹：隔离区 */
    SKIN_IC_DOWNLOAD,     /* 下载箭头：病毒库升级 */
    SKIN_IC_SEARCH,       /* 放大镜：扫描详情 */
    SKIN_IC_INFO,         /* 圈 i */
    SKIN_IC_WARN,         /* 三角 ! */
    SKIN_IC_QUESTION,     /* 圈 ? */
    SKIN_IC_ERROR         /* 圈 × */
};
enum { SKIN_BTN_PRIMARY = 0, SKIN_BTN_SECONDARY, SKIN_BTN_DANGER };
enum { SKIN_ST_NORMAL = 0, SKIN_ST_HOT, SKIN_ST_DOWN, SKIN_ST_DISABLED };

void SkinGradRect(HDC dc, const RECT& rc, COLORREF top, COLORREF bottom);
void SkinRoundBox(HDC dc, const RECT& rc, int rad, COLORREF fill, COLORREF border);
void SkinPanel(HDC dc, const RECT& rc, int rad);
void SkinTitleBar(HDC dc, const RECT& rc, int icon, const wchar_t* title,
                  HFONT font, bool closeHot, int radTop);
void SkinIcon(HDC dc, int x, int y, int size, int icon, COLORREF col);
void SkinButton(HDC dc, const RECT& rc, const wchar_t* text, int kind, int state,
                HFONT font, int rad);
void SkinFieldFrame(HDC dc, const RECT& rc, int rad, bool focused);
int  SkinTabStrip(HDC dc, int x, int y, int h, const wchar_t* const* labels, int n,
                  int active, HFONT font);
int  SkinTabHit(int x, int y, int h, const wchar_t* const* labels, int n,
                HFONT font, int px, int py);
void SkinStyleList(HWND lv);
bool SkinListHeaderDraw(LPNMLVCUSTOMDRAW cd);
void SkinRoundWindow(HWND h, int w, int hgt, int rad);
HDC  SkinPaintBegin(HWND h);
void SkinPaintEnd(HWND h);
void SkinPaintEndTo(HWND h, HDC target);
void SkinPaintFree(HWND h);
void SkinSetCloseHot(HWND h, bool hot);
bool SkinGetCloseHot(HWND h);

/* ---------------- engine.cpp（7.0 引擎目录 / 状态 / 能力） ---------------- */
std::wstring EngineDirPath();        /* <程序目录>\engine            */
std::wstring EnginePkgDirPath();     /* <程序目录>\engine-packages   */
std::wstring EngineStagingPath();    /* <程序目录>\engine\.staging   */
std::wstring EngineBackupDirPath();  /* <程序目录>\engine-backups    */
std::wstring EngineTempDirPath();    /* <程序目录>\temp              */
std::wstring CertsDirPath();         /* <程序目录>\certs             */
std::wstring ConfigDirPath();        /* <程序目录>\config            */
void EnsureEngineDirs();             /* 幂等建目录，纯 FileExists 级开销 */
std::wstring EngineStatePath();      /* config\engine-state.ini      */
std::wstring EngineUpdatePath();     /* config\engine-update.ini     */
std::wstring EngineHistoryPath();    /* config\engine-history.tsv    */
void LoadEngineState();              /* 只读文件，不跑进程 */
bool SaveEngineState();
std::wstring LocalArch();            /* 本机原生架构 x64 / win32 / arm64 */
bool  EngineInUseDir();              /* engine\ 下确有 clamscan.exe */
void  ApplyEnginePaths(Settings& s); /* 路径单点化：engine\ 优先 */
bool  EngineVerAtLeast(const std::wstring& have, const wchar_t* need);
bool  EngineSupports(const wchar_t* capKey);   /* 未知版本一律返回 true */
std::wstring EngineCapsHash();
std::wstring EngineSummaryLine();    /* 写日志/状态栏用的一行摘要 */
std::vector<EnginePkg> EngineListPackages();
void  EngineHistoryAppend(const std::wstring& action, const std::wstring& from,
                          const std::wstring& to, const std::wstring& pkg,
                          const std::wstring& cost, const std::wstring& result,
                          const std::wstring& note);

/* ---- 7.0：安装 / 切换（后台线程 + 进度消息） ---- */
struct EngineSwitchResult {
    bool ok;
    std::wstring ver, arch, sigs, sigDate, pkg, msg, cost;
    std::wstring fromVer;
    std::wstring action;        /* 历史里的动作名：切换 / 回退 */
};

/* 7.2：引擎备份清单（供「备份」子页展示与清理） */
struct EngineBackupInfo {
    std::wstring name;      /* 目录名 <版本>_<架构>_<YYYYmmdd-HHMMSS> */
    std::wstring ver, arch, stamp;
    unsigned __int64 size;
};
std::vector<EngineBackupInfo> EngineBackupList();          /* 按时间倒序 */
bool EngineDeleteBackup(const std::wstring& name, std::wstring& err);   /* 删到回收站 */
int  EnginePruneBackups(int keep, std::vector<std::wstring>& removed); /* 保留最近 keep 份 */

void EngineInstallAsync(HWND notify, const std::wstring& pkgPath, const std::wstring& pkgName);
void EngineRollbackAsync(HWND notify, const std::wstring& backupDir, const std::wstring& label);
void EngineApplySwitchResult(const EngineSwitchResult& r);   /* 只在 UI 线程调用 */
std::wstring EngineHistoryText(int maxLines);
/* 7.1：历史表（每行一条记录，列序与 TSV 表头一致）与备份目录枚举 */
std::vector<std::vector<std::wstring> > EngineHistoryRows();
std::vector<std::wstring> EngineBackupDirs();                /* 备份目录名，按时间倒序 */
std::wstring EngineBackupForVer(const std::wstring& ver, const std::wstring& arch);  /* 该版本+架构的最新备份；无则空 */
void EngineOfficialCheckAsync(HWND notify);
std::wstring EngineUpdateCacheRead();                        /* 读 config\engine-update.ini 摘要 */
bool EngineInterrupted();                                    /* 7.1：上次切换被强行中断 */
void EngineSetSwitching(bool on);                            /* 7.1：切换标记文件 */
bool EngineSwitchingNow();                                   /* 7.4：切换进行中的内存态（跨线程查询） */
void RtKickDeferred();                                       /* 7.4：扫描结束后补上被推迟的防护启动 */
bool RtStarting();                                           /* 7.4：后台启动线程是否在跑 */
bool EngineCertsFileOk();                                    /* certs\clamav.crt 是否可用 */
std::wstring EngineCapList(bool onlyUnsupported);            /* 能力表转文字 */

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
std::wstring LongPathW(const std::wstring& p);   /* 8.2.0：超长路径加 \\?\ 前缀 */
bool DirExistsW(const std::wstring& p);
bool EnsureDirW(const std::wstring& p);
std::wstring JoinPath(const std::wstring& a, const std::wstring& b);
std::wstring FileNameOf(const std::wstring& p);
std::wstring DirNameOf(const std::wstring& p);
std::wstring ExtOf(const std::wstring& p);
std::string  ReadFileBytes(const std::wstring& p);
bool WriteFileBytes(const std::wstring& p, const std::string& data);
/* 7.6.7：原子写（.tmp + MoveFileEx），用于配置/索引这类"写坏就丢数据"的文件 */
bool WriteFileBytesAtomic(const std::wstring& p, const std::string& data);
bool WriteTextFileAtomicW(const std::wstring& p, const std::wstring& text);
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
void ClampConfig();               /* 7.8.2：配置钳位唯一入口（加载后 / 保存前） */
void ApplyAutoStart(bool on);
bool QueryAutoStart();
void DetectClamAV(Settings& s);
std::wstring BuildFreshclamConf(const Settings& s);
bool EnsureFreshclamConf(bool overwrite);

/* ---------------- proc.cpp ---------------- */
/* 8.2.0：用户主动中止时子进程的退出码。
   必须与 clamscan 自己的 0/1/2 区分开：1 表示"发现威胁"，
   以前中止复用了 1，结果页会把"停止"写成"发现 0 个威胁" */
#define JOB_EXIT_STOPPED 0xE1u

bool RunCapture(const std::wstring& exe, const std::wstring& args,
                std::wstring& output, DWORD timeoutMs, DWORD* exitCode,
                bool* timedOut = NULL);
bool StartJob(const std::wstring& exe, const std::wstring& args, DWORD* jobId = NULL);
void StopJob();
DWORD JobLastError();        /* 8.2.0：最近一次启动子进程失败的系统错误码 */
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
/* 8.2.0：jobId 用来丢弃"迟到的完成消息"——号对不上就不收尾 */
void OnJobFinished(DWORD exitCode, DWORD jobId);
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
/* 7.6.7：批量处置时把索引落盘合并成一次；Begin/End 必须成对调用 */
void QuarantineBatchBegin();
void QuarantineBatchEnd();
void FlushQuarantine();
bool QuarantineFile(const std::wstring& file, const std::wstring& threat, std::wstring& err);
bool RestoreQuarantine(const std::wstring& id, std::wstring& err);
bool DeleteQuarantine(const std::wstring& id, std::wstring& err);
void ClearQuarantine();

/* ---------------- main.cpp（供其它模块调用） ---------------- */
void LogLine(const std::wstring& s);
/* 7.6.7：日志线程模型（见 main.cpp 里 LogLine 上方的说明） */
void LogLineCore(const std::wstring& s);   /* 只允许主线程调用 */
void LogDrainQueue();                      /* 主线程：把工作线程排队的行刷出去 */
void SetUiThreadId();                      /* 启动时登记主线程号 */
bool IsUiThread();                         /* 当前是否主线程 */
void LogClear();
void LogBeginSession(const std::wstring& title);
void SetBusy(bool busy);
void RefreshInfoPanel();
/* 7.6.8：在线升级推进到新阶段（或百分比变化）时刷新进度条与底部状态文字；仅 UI 线程调用 */
void RefreshUpdateProgressUi();
/* 7.6.8：升级结束前设置进度条成败状态（true = 失败标红） */
void SetUpdateBarFailed(bool failed);
/* 7.6.9：升级确认页的结构化总结（标题栏 + 结论 + 版本变化卡片 + 键值行 + 脚注） */
struct UpdateSummaryRow {
    std::wstring key;
    std::wstring val;
};
struct UpdateSummary {
    std::wstring title;
    std::wstring headline;
    std::wstring subline;
    bool         hasVersionCard;
    bool         updated;        /* 本次有库被更新（决定徽章/首行配色） */
    bool         highlightFirst; /* 首行绿色高亮 */
    std::wstring oldVer;
    std::wstring newVer;
    std::wstring deltaText;
    std::vector<UpdateSummaryRow> rows;
    std::wstring footer;
};
void ShowUpdateSummaryNotice(HWND owner, const UpdateSummary& s);

/* 7.8.3：手动在线升级的独立阶段窗口。
   打开后各阶段逐个打勾 / 打叉，中止升级的按钮也在这个窗口里；
   主界面不再显示升级进度（自动后台升级仍走原来的静默路径，不开窗）。 */
bool UpdWinCreate(HWND owner);       /* 开窗并显示"正在连接"（失败返回 false，调用方退回旧提示） */
void UpdWinRun();                    /* 模态循环，窗口关掉后返回 */
void UpdWinRefresh();                /* 阶段/百分比推进时刷新（UI 线程） */
void UpdWinFinish(bool ok, const UpdateSummary& sum, const std::wstring& failMsg, int stageHint = -1);
bool UpdWinIsOpen();

void ShowNotice(HWND owner, const wchar_t* title, const std::wstring& body, bool warn);
bool NoticeActive();
bool ShowConfirm(HWND owner, const wchar_t* title, const std::wstring& body,
                 const wchar_t* okLabel, const wchar_t* cancelLabel, bool defaultCancel = false);
int  AskThreatAction(HWND owner, const std::wstring& body);
void SetStatusPart(int idx, const std::wstring& s);
std::wstring Win32ErrText(DWORD err);
void ClearThreats();
std::wstring ThreatKindCn(const std::wstring& sig);
std::wstring ThreatFamily(const std::wstring& sig);
std::wstring NormalizeDateW(const std::wstring& in);
std::wstring DateCn(const std::wstring& s);
void AddThreatRow(const ThreatItem& t, int dataIndex);
void UpdateThreatAction(int dataIndex, const std::wstring& action);
int  GetThreatRowCount();

/* 7.5：列表行号与 g_threats 下标解耦。排序/筛选之后两者不再相等，
   所有"按列表行取数据"的地方必须走这里换回数据下标（取不到返回 -1）。 */
int  ThreatDataIndex(int lvRow);
void RefreshThreatSummary();      /* 汇总条 + 空态提示（扫描/重建期间自动节流） */
void FlushThreatSummary();        /* 7.8.2：立刻按最终数字刷一次汇总 */
/* 7.8.2：结果表软上限（20000 条）。返回 false 表示"只计数、没进表"，
   此时 *outIndex = -1；调用方不要再拿尾部下标去取数据。 */
bool AddThreatItem(const ThreatItem& t, int* outIndex);
int  ThreatOverflowCount();
void RebuildThreatList();         /* 按当前筛选/排序重建列表 */
/* 7.6.7：批量处置期间抑制逐行刷新，结束时统一重建一次 */
void BeginThreatBatch();
void EndThreatBatch();
void ApplyPendingThreatSort();
void ExportThreatsCsv(HWND owner);/* 结果导出为 CSV */

/* 7.6.5：整机 CPU 占用（非阻塞）。取"距上次调用"这段窗口的占用率，
   第一次调用只登记基准并返回 -1。用于"忙的时候不加载实时防护"这类门控。 */
int  CpuPercentWindow();
bool AppExiting();                /* 7.6.5：正在退出（各模块的延后/补开逻辑据此收手） */

/* ---------------- rtprotect.cpp（实时防护） ---------------- */
bool RtStart();
void RtStop();
void RtRestart();
void RtRestartAsync();
bool RtIsActive();
bool RtStopping();                           /* 8.2.0：RtStop 收尾中（不算已开启） */
bool RtEngineReady();
int  RtHitCount();
void RtResetHitCount();
void RtWatchedDirs(std::vector<std::wstring>& v);
void RtDefaultDirs(std::vector<std::wstring>& v);
/* 7.6.7：把实时防护要用的配置拷进只读快照。只在 UI 线程调用
   （设置保存后、请求启动防护前），工作线程只读快照，不再碰 g_cfg。 */
void RtRefreshCfg();
/* 7.8.4：让常驻的 clamd 就地重载病毒库（zRELOAD）。
   clamd 在后台线程里载入新库，期间照常用旧库应答扫描请求，
   所以换库不需要停防护。返回 false 表示 clamd 不在/不接受重载。 */
bool RtReloadDatabase(std::wstring* verOut);
/* 7.8.5：只问 clamd 当前内存里的库版本（zVERSION 的第二段，几毫秒），
   不触发重载。用来对账"磁盘上的新库"和"clamd 实际在用的库"是否同一版。
   verOut 回填纯版本号（如 28213）。返回 false 表示 clamd 不应答/应答看不懂。 */
bool RtClamdDbVersion(std::wstring* verOut);
/* 7.8.4：升级在影子目录里做，换库是"改名"，进程若在两次改名之间被强杀，
   下次启动用它把备份目录里的库恢复回来（不做就等于没有病毒库）。 */
void DbRecoverInterruptedSwap();

/* ---------------- 8.0 扫描详情窗口（main.cpp） ----------------
   手动扫描时弹出的非模态窗口：准备 / 扫描中 / 完成 三态，
   关掉窗口不等于停止扫描（转后台，主界面插画上的放大镜继续转）。 */
void ScanWinCreate(HWND owner);
bool ScanWinIsOpen();
bool ScanWinIsShown();
void ScanWinShow();
void ScanWinHideToBack();
void ScanWinHideForTray();
bool ScanWinWasTrayHidden();
void ScanWinPhaseReset();
void ScanWinRestore();
void ScanWinRefresh();
void ScanWinFinish(bool ok, bool stopped, const std::wstring& err);
void ScanWinClose();
void ScanWinAnimSync();

/* ---------------- 8.0 文件清单统计（scan.cpp） ----------------
   另起一个只读线程按目标数目录，8 秒到点就停，数到的当"预计总数"。 */
void ScanListBegin(const std::vector<std::wstring>& roots, const std::wstring& fileList);
void ScanListEnd();
int  ScanListFiles();     /* 已数到的文件数 */
int  ScanListDirs();      /* 已数到的子目录数 */
int  ScanListState();     /* 0 统计中 / 1 统计完成 / 2 到时限停止 / 3 未统计 */
int  ScanListMs();        /* 已用时（毫秒） */

/* ---------------- dialogs.cpp ---------------- */
void ShowSettingsDialog(HWND owner);
void ShowFreshclamDialog(HWND owner);
void ShowEngineHistoryDialog(HWND owner);   /* 7.1：切换历史表格 + 回退（7.2 起跳到管理器第 3 页） */
void ShowEngineManagerDialog(HWND owner);    /* 7.2：引擎管理器（引擎包 / 备份 / 历史） */
void ShowQuarantineDialog(HWND owner);
bool AnyModalActive();                       /* 8.2.0：当前是否有模态对话框在跑 */
void ShowAboutDialog(HWND owner);

#endif /* CLAMAVGUI_APP_H */
