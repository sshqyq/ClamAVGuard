/* dialogs.cpp : 选项设置、freshclam.conf 编辑、隔离区、关于
   说明：全部用 Win32 控件动态创建（不依赖资源文件/对话框模板） */
#include "app.h"
#include <stdio.h>
#include <stdlib.h>

static int g_dpi = 96;
static int S(int v) { return MulDiv(v, g_dpi, 96); }

/* ---------------- 公共小工具 ---------------- */
static void DlgDpi()
{
    HDC hdc = GetDC(NULL);
    g_dpi = GetDeviceCaps(hdc, LOGPIXELSY);
    ReleaseDC(NULL, hdc);
    if (g_dpi < 96) g_dpi = 96;
}

static HWND DlgCtl(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style,
                   int x, int y, int w, int h, int id, HFONT font)
{
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                             S(x), S(y), S(w), S(h), parent, (HMENU)(INT_PTR)id, g_hInst, NULL);
    if (font) SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
    return c;
}

static std::wstring GetTxt(HWND h)
{
    if (!h) return std::wstring();
    int n = GetWindowTextLengthW(h);
    if (n <= 0) return std::wstring();
    std::vector<wchar_t> b((size_t)n + 1);
    GetWindowTextW(h, &b[0], n + 1);
    return std::wstring(&b[0], (size_t)n);
}

static void SetTxt(HWND h, const std::wstring& s)
{
    if (h) SetWindowTextW(h, s.c_str());
}

static void CenterDialog(HWND hDlg, HWND owner, int w, int h)
{
    RECT ro;
    if (owner) GetWindowRect(owner, &ro);
    else { ro.left = 0; ro.top = 0; ro.right = GetSystemMetrics(SM_CXSCREEN); ro.bottom = GetSystemMetrics(SM_CYSCREEN); }
    int x = ro.left + ((ro.right - ro.left) - S(w)) / 2;
    int y = ro.top + ((ro.bottom - ro.top) - S(h)) / 2;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    SetWindowPos(hDlg, NULL, x, y, S(w), S(h), SWP_NOZORDER);
}

/* 按"客户区尺寸"居中：w/h 是控件坐标系里的可用区域，自动补上标题栏与边框，
   避免底部控件被非客户区吃掉（选项设置窗口就是这样被裁掉保存/取消的） */
static void CenterDialogClient(HWND hDlg, HWND owner, int w, int h)
{
    RECT r;
    r.left = 0; r.top = 0; r.right = S(w); r.bottom = S(h);
    AdjustWindowRectEx(&r, (DWORD)GetWindowLongW(hDlg, GWL_STYLE), FALSE,
                       (DWORD)GetWindowLongW(hDlg, GWL_EXSTYLE));
    int ww = r.right - r.left;
    int wh = r.bottom - r.top;
    RECT ro;
    if (owner) GetWindowRect(owner, &ro);
    else { ro.left = 0; ro.top = 0; ro.right = GetSystemMetrics(SM_CXSCREEN); ro.bottom = GetSystemMetrics(SM_CYSCREEN); }
    int x = ro.left + ((ro.right - ro.left) - ww) / 2;
    int y = ro.top + ((ro.bottom - ro.top) - wh) / 2;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    SetWindowPos(hDlg, NULL, x, y, ww, wh, SWP_NOZORDER);
}

static void RunModal(HWND hDlg, HWND owner)
{
    EnableWindow(owner, FALSE);
    MSG msg;
    while (IsWindow(hDlg) && GetMessageW(&msg, NULL, 0, 0) > 0)
    {
        if (msg.message == WM_QUIT) { PostQuitMessage((int)msg.wParam); break; }
        if (!IsDialogMessageW(hDlg, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(owner, TRUE);
    SetActiveWindow(owner);
}

static std::wstring PickFolder(HWND owner, const wchar_t* title)
{
    BROWSEINFOW bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.hwndOwner = owner;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return std::wstring();
    wchar_t path[MAX_PATH * 2];
    path[0] = 0;
    std::wstring out;
    if (SHGetPathFromIDListW(pidl, path)) out = path;
    CoTaskMemFree(pidl);
    return out;
}

static std::wstring PickFile(HWND owner, const wchar_t* title, const wchar_t* filter, const std::wstring& init)
{
    std::vector<wchar_t> buf(MAX_PATH * 2);
    buf[0] = 0;
    if (!init.empty()) lstrcpynW(&buf[0], init.c_str(), MAX_PATH * 2 - 1);
    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = &buf[0];
    ofn.nMaxFile = (DWORD)buf.size();
    ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle = title;
    if (!GetOpenFileNameW(&ofn)) return std::wstring();
    return std::wstring(&buf[0]);
}

/* ==================================================================
   1. 选项设置
   ================================================================== */
#define IDS_BASE 4000
enum {
    IDS_DIR = IDS_BASE, IDS_CLAMSCAN, IDS_FRESHCLAM, IDS_DB, IDS_CONF, IDS_QUAR, IDS_LOGDIR,
    IDS_BR_DIR, IDS_BR_CLAMSCAN, IDS_BR_FRESHCLAM, IDS_BR_DB, IDS_BR_CONF, IDS_BR_QUAR, IDS_BR_LOGDIR,
    IDS_CHK_REC, IDS_CHK_HEUR, IDS_CHK_PUA, IDS_MAXSIZE, IDS_EXCL, IDS_EXCLFILE,
    IDS_EXLIST, IDS_EXADD, IDS_EXDEL, IDS_EXCLR,
    IDS_ACTION, IDS_CHK_UPD, IDS_CHK_TRAY, IDS_CHK_SCHED, IDS_SCHEDTIME, IDS_SCHEDMODE,
    IDS_LANG, IDS_AUTO_START,
    IDS_RT_ENABLE, IDS_RT_DIRS, IDS_RT_ACTION, IDS_RT_DEVICE, IDS_RT_ARCHIVE,
    IDS_MEM_SCHED, IDS_MEM_MIN, IDS_MEM_CPU,
    IDS_TAB,
    IDS_OK, IDS_CANCEL
};

struct SetUi {
    HWND dir, clamscan, freshclam, db, conf, quar, logdir;
    HWND chkRec, chkHeur, chkPua, maxsize, excl, exclFile;
    HWND exList, exAdd, exDel, exClr;
    HWND action, chkUpd, chkTray, chkSched, schedTime, schedMode, lang, autoStart;
    HWND memSched, memMin, memCpu, memL1, memL2, memL3, memL4;
    HWND rtEnable, rtDirs, rtAction, rtDevice, rtArchive;
    HWND tab;
};
static SetUi* g_su = NULL;

/* ---- 选项设置分成 4 个页签：0=程序与目录 1=扫描设置 2=自动化 3=实时防护 ---- */
#define SET_PAGES 5
static std::vector<HWND> g_pgCtl[SET_PAGES];
static int  g_pgCur = 0;

/* 带页签归属的控件创建：创建后登记、非当前页立即隐藏 */
static HWND PCtl(int page, HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style,
                 int x, int y, int w, int h, int id, HFONT font)
{
    HWND c = DlgCtl(parent, cls, text, style, x, y, w, h, id, font);
    if (page >= 0 && page < SET_PAGES)
    {
        g_pgCtl[page].push_back(c);
        if (page != g_pgCur) ShowWindow(c, SW_HIDE);
    }
    return c;
}

static void SettingsShowPage(int page)
{
    if (page < 0 || page >= SET_PAGES) return;
    g_pgCur = page;
    for (int p = 0; p < SET_PAGES; p++)
    {
        BOOL show = (p == page);
        for (size_t i = 0; i < g_pgCtl[p].size(); i++)
            ShowWindow(g_pgCtl[p][i], show ? SW_SHOW : SW_HIDE);
    }
}

static void SettingsRow(int page, HWND h, const wchar_t* label, int y, int idEdit, int idBrowse, HWND* outEdit)
{
    PCtl(page, h, L"STATIC", label, SS_LEFT, 18, y + 4, 118, 20, -1, g_fUI);
    *outEdit = PCtl(page, h, L"EDIT", L"",
        WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 142, y, 404, 24, idEdit, g_fUI);
    if (idBrowse > 0)
        PCtl(page, h, L"BUTTON", LS(L"浏览…", L"Browse..."), WS_TABSTOP | BS_PUSHBUTTON, 556, y - 2, 74, 28, idBrowse, g_fUI);
}

/* 定时内存巡检依赖实时防护：实时防护未启用时，整块设置置灰不可编辑 */
static void MemSchedEnableSync(bool rtOn)
{
    SetUi* u = g_su;
    if (!u) return;
    BOOL en = rtOn ? TRUE : FALSE;
    EnableWindow(u->memSched, en);
    EnableWindow(u->memMin, en);
    EnableWindow(u->memCpu, en);
    EnableWindow(u->memL1, en);
    EnableWindow(u->memL2, en);
    EnableWindow(u->memL3, en);
    EnableWindow(u->memL4, en);
}

/* 排除文件列表：加一条，重复（不区分大小写）就跳过 */
static void ExListAdd(HWND lb, const std::wstring& path)
{
    if (!lb) return;
    std::wstring p = TrimW(path);
    if (p.empty()) return;
    int n = (int)SendMessageW(lb, LB_GETCOUNT, 0, 0);
    for (int i = 0; i < n; i++)
    {
        int len = (int)SendMessageW(lb, LB_GETTEXTLEN, (WPARAM)i, 0);
        if (len <= 0) continue;
        std::vector<wchar_t> t(len + 1);
        SendMessageW(lb, LB_GETTEXT, (WPARAM)i, (LPARAM)&t[0]);
        if (_wcsicmp(&t[0], p.c_str()) == 0) return;
    }
    SendMessageW(lb, LB_ADDSTRING, 0, (LPARAM)p.c_str());
}

static LRESULT CALLBACK SettingsProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_CREATE:
    {
        SetUi* u = g_su;
        int W = 660;
        for (int p = 0; p < SET_PAGES; p++) g_pgCtl[p].clear();
        g_pgCur = 0;

        /* 页签：把"程序与目录 / 扫描设置 / 自动化 / 实时防护"分成四页 */
        u->tab = DlgCtl(h, WC_TABCONTROLW, L"", WS_TABSTOP | TCS_FOCUSNEVER, 10, 6, W - 20, 292, IDS_TAB, g_fUI);
        {
            const wchar_t* names[SET_PAGES] = {
                LS(L"程序与目录", L"Program && folders"),
                LS(L"扫描设置", L"Scan settings"),
                LS(L"自动化", L"Automation"),
                LS(L"实时防护", L"Real-time protection"),
                LS(L"排除文件", L"Exclusions")
            };
            for (int p = 0; p < SET_PAGES; p++)
            {
                TCITEMW it;
                ZeroMemory(&it, sizeof(it));
                it.mask = TCIF_TEXT;
                it.pszText = (LPWSTR)names[p];
                SendMessageW(u->tab, TCM_INSERTITEMW, (WPARAM)p, (LPARAM)&it);
            }
        }

        /* ---------- 页 0：ClamAV 程序与目录 ---------- */
        {
            int P = 0;
            PCtl(P, h, L"BUTTON", LS(L" ClamAV 程序与目录 ", L" ClamAV program and folders "), BS_GROUPBOX, 10, 42, W - 20, 244, -1, g_fUI);
            SettingsRow(P, h, LS(L"ClamAV 目录", L"ClamAV folder"), 60, IDS_DIR, IDS_BR_DIR, &u->dir);
            SettingsRow(P, h, L"clamscan.exe", 92, IDS_CLAMSCAN, IDS_BR_CLAMSCAN, &u->clamscan);
            SettingsRow(P, h, L"freshclam.exe", 124, IDS_FRESHCLAM, IDS_BR_FRESHCLAM, &u->freshclam);
            SettingsRow(P, h, LS(L"病毒库目录", L"Virus DB folder"), 156, IDS_DB, IDS_BR_DB, &u->db);
            SettingsRow(P, h, L"freshclam.conf", 188, IDS_CONF, IDS_BR_CONF, &u->conf);
            SettingsRow(P, h, LS(L"隔离区目录", L"Quarantine folder"), 220, IDS_QUAR, IDS_BR_QUAR, &u->quar);
            SettingsRow(P, h, LS(L"日志目录", L"Log folder"), 252, IDS_LOGDIR, IDS_BR_LOGDIR, &u->logdir);
        }

        /* ---------- 页 1：扫描设置 ---------- */
        {
            int P = 1;
            PCtl(P, h, L"BUTTON", LS(L" 扫描选项 ", L" Scan options "), BS_GROUPBOX, 10, 42, W - 20, 244, -1, g_fUI);
            u->chkRec  = PCtl(P, h, L"BUTTON", LS(L"递归扫描子目录（-r）", L"Scan subfolders recursively  (-r)"), BS_AUTOCHECKBOX | WS_TABSTOP, 26, 66, 300, 22, IDS_CHK_REC, g_fUI);
            u->chkHeur = PCtl(P, h, L"BUTTON", LS(L"启用启发式检测（--heuristic-alerts）", L"Enable heuristic alerts  (--heuristic-alerts)"), BS_AUTOCHECKBOX | WS_TABSTOP, 26, 92, 340, 22, IDS_CHK_HEUR, g_fUI);
            u->chkPua  = PCtl(P, h, L"BUTTON", LS(L"检测 PUA/广告软件（--detect-pua）", L"Detect PUA / adware  (--detect-pua)"), BS_AUTOCHECKBOX | WS_TABSTOP, 26, 118, 340, 22, IDS_CHK_PUA, g_fUI);

            PCtl(P, h, L"STATIC", LS(L"最大单文件 (MB)：", L"Max file size (MB):"), SS_LEFT, 380, 68, 120, 20, -1, g_fUI);
            u->maxsize = PCtl(P, h, L"EDIT", L"", WS_BORDER | ES_NUMBER | ES_AUTOHSCROLL, 500, 64, 60, 24, IDS_MAXSIZE, g_fUI);
            PCtl(P, h, L"STATIC", LS(L"0 表示不限制", L"0 = no limit"), SS_LEFT, 566, 68, 90, 20, -1, g_fUI);

            PCtl(P, h, L"STATIC", LS(L"排除目录（每行一个）：", L"Excluded folders (one per line):"), SS_LEFT, 26, 144, 340, 20, -1, g_fUI);
            u->excl = PCtl(P, h, L"EDIT", L"",
                WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_TABSTOP,
                26, 164, W - 52, 72, IDS_EXCL, g_fUI);

            PCtl(P, h, L"STATIC", LS(L"单个文件的排除请到「排除文件」页签添加/删除。",
                                    L"To exclude single files, use the Exclusions tab."),
                 SS_LEFT, 26, 244, W - 52, 20, -1, g_fUI);
        }

        /* ---------- 页 2：威胁处理与自动化 ---------- */
        {
            int P = 2;
            PCtl(P, h, L"BUTTON", LS(L" 威胁处理与自动化 ", L" Threat handling and automation "), BS_GROUPBOX, 10, 42, W - 20, 244, -1, g_fUI);
            PCtl(P, h, L"STATIC", LS(L"发现威胁时：", L"When a threat is found:"), SS_LEFT, 26, 70, 100, 20, -1, g_fUI);
            u->action = PCtl(P, h, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                             130, 66, 180, 200, IDS_ACTION, g_fUI);
            SendMessageW(u->action, CB_ADDSTRING, 0, (LPARAM)LS(L"仅报告（不做处理）", L"Report only (do nothing)"));
            SendMessageW(u->action, CB_ADDSTRING, 0, (LPARAM)LS(L"自动隔离到隔离区", L"Quarantine the file"));
            SendMessageW(u->action, CB_ADDSTRING, 0, (LPARAM)LS(L"自动删除文件", L"Delete the file"));

            u->chkUpd  = PCtl(P, h, L"BUTTON", LS(L"程序启动时自动检查病毒库更新", L"Check for database updates at startup"), BS_AUTOCHECKBOX | WS_TABSTOP, 26, 102, 330, 22, IDS_CHK_UPD, g_fUI);
            u->chkTray = PCtl(P, h, L"BUTTON", LS(L"关闭主窗口时最小化到系统托盘", L"Minimize to tray when window is closed"), BS_AUTOCHECKBOX | WS_TABSTOP, 26, 128, 330, 22, IDS_CHK_TRAY, g_fUI);

            u->chkSched = PCtl(P, h, L"BUTTON", LS(L"定时扫描", L"Scheduled scan"), BS_AUTOCHECKBOX | WS_TABSTOP, 380, 102, 110, 22, IDS_CHK_SCHED, g_fUI);
            PCtl(P, h, L"STATIC", LS(L"时间", L"Time"), SS_LEFT, 380, 132, 34, 20, -1, g_fUI);
            u->schedTime = PCtl(P, h, L"EDIT", L"03:00", WS_BORDER | ES_AUTOHSCROLL, 418, 128, 60, 24, IDS_SCHEDTIME, g_fUI);
            u->schedMode = PCtl(P, h, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                486, 128, 130, 120, IDS_SCHEDMODE, g_fUI);
            SendMessageW(u->schedMode, CB_ADDSTRING, 0, (LPARAM)LS(L"快速扫描", L"Quick scan"));
            SendMessageW(u->schedMode, CB_ADDSTRING, 0, (LPARAM)LS(L"全盘扫描", L"Full scan"));

            PCtl(P, h, L"STATIC", LS(L"界面语言：", L"Language:"), SS_LEFT, 26, 162, 100, 20, -1, g_fUI);
            u->lang = PCtl(P, h, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                           130, 158, 180, 200, IDS_LANG, g_fUI);
            SendMessageW(u->lang, CB_ADDSTRING, 0, (LPARAM)L"简体中文");
            SendMessageW(u->lang, CB_ADDSTRING, 0, (LPARAM)L"English");
            PCtl(P, h, L"STATIC", LS(L"（重启程序后生效）", L"(takes effect after restarting)"), SS_LEFT, 322, 162, 220, 20, -1, g_fUI);

            /* ---- 定时内存巡检（依赖实时防护） ---- */
            u->memSched = PCtl(P, h, L"BUTTON", LS(L"定时扫描内存（需先开启实时防护）", L"Scheduled memory scan (needs RT on)"),
                BS_AUTOCHECKBOX | WS_TABSTOP, 26, 194, 320, 22, IDS_MEM_SCHED, g_fUI);
            u->memL1 = PCtl(P, h, L"STATIC", LS(L"每", L"every"), SS_LEFT, 356, 196, 24, 20, -1, g_fUI);
            u->memMin = PCtl(P, h, L"EDIT", L"", WS_BORDER | ES_NUMBER | ES_AUTOHSCROLL, 382, 192, 46, 24, IDS_MEM_MIN, g_fUI);
            u->memL2 = PCtl(P, h, L"STATIC", LS(L"分钟", L"min"), SS_LEFT, 434, 196, 60, 20, -1, g_fUI);
            u->memL3 = PCtl(P, h, L"STATIC", LS(L"CPU ≥", L"CPU ≥"), SS_LEFT, 26, 226, 50, 20, -1, g_fUI);
            u->memCpu = PCtl(P, h, L"EDIT", L"", WS_BORDER | ES_NUMBER | ES_AUTOHSCROLL, 78, 222, 46, 24, IDS_MEM_CPU, g_fUI);
            u->memL4 = PCtl(P, h, L"STATIC", LS(L"% 时跳过本次内存扫描", L"% -> skip this round"), SS_LEFT, 130, 226, 300, 20, -1, g_fUI);

            /* ---- 开机自动启动（与右下角徽章同一个开关） ---- */
            u->autoStart = PCtl(P, h, L"BUTTON",
                LS(L"开机时自动启动（静默驻留系统托盘，不弹出主界面）", L"Start with Windows (silently to tray, no main window)"),
                BS_AUTOCHECKBOX | WS_TABSTOP, 26, 252, W - 52, 22, IDS_AUTO_START, g_fUI);
        }

        /* ---------- 页 3：实时防护 ---------- */
        {
            int P = 3;
            PCtl(P, h, L"BUTTON", LS(L" 实时防护 ", L" Real-time protection "), BS_GROUPBOX, 10, 42, W - 20, 244, -1, g_fUI);
            u->rtEnable = PCtl(P, h, L"BUTTON",
                LS(L"启用实时防护（监视目录内的文件写入完成后立即扫描）",
                   L"Enable real-time protection (scan files right after they are written)"),
                BS_AUTOCHECKBOX | WS_TABSTOP, 26, 66, 560, 22, IDS_RT_ENABLE, g_fUI);
            PCtl(P, h, L"STATIC", LS(L"监视目录（每行一个，留空 = 桌面、下载、文档）：",
                                   L"Watched folders (one per line, empty = Desktop, Downloads, Documents):"),
                    SS_LEFT, 26, 94, W - 52, 20, -1, g_fUI);
            u->rtDirs = PCtl(P, h, L"EDIT", L"",
                WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_TABSTOP,
                26, 114, W - 52, 52, IDS_RT_DIRS, g_fUI);
            PCtl(P, h, L"STATIC", LS(L"命中威胁时：", L"On threat found:"), SS_LEFT, 26, 180, 100, 20, -1, g_fUI);
            u->rtAction = PCtl(P, h, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                               130, 176, 180, 200, IDS_RT_ACTION, g_fUI);
            SendMessageW(u->rtAction, CB_ADDSTRING, 0, (LPARAM)LS(L"仅报告（不做处理）", L"Report only (do nothing)"));
            SendMessageW(u->rtAction, CB_ADDSTRING, 0, (LPARAM)LS(L"自动隔离到隔离区", L"Quarantine the file"));
            SendMessageW(u->rtAction, CB_ADDSTRING, 0, (LPARAM)LS(L"自动删除文件", L"Delete the file"));
            u->rtDevice = PCtl(P, h, L"BUTTON", LS(L"插入 U 盘 / 移动硬盘时自动纳入监视", L"Watch removable drives automatically"),
                BS_AUTOCHECKBOX | WS_TABSTOP, 330, 178, 320, 22, IDS_RT_DEVICE, g_fUI);
            u->rtArchive = PCtl(P, h, L"BUTTON",
                LS(L"同时扫描压缩包内的文件（ZIP / RAR / 7Z 等；默认关闭，开启后 CPU 与内存占用明显增加）",
                   L"Also scan inside archives (ZIP/RAR/7Z; off by default, uses noticeably more CPU and memory)"),
                BS_AUTOCHECKBOX | WS_TABSTOP, 26, 206, W - 52, 22, IDS_RT_ARCHIVE, g_fUI);
        }

        /* ---------- 页 4：排除文件（不在查杀结果里也能手工维护） ---------- */
        {
            int P = 4;
            PCtl(P, h, L"BUTTON", LS(L" 排除文件（扫描与实时防护都会跳过） ", L" Excluded files (skipped by scan and real-time protection) "),
                 BS_GROUPBOX, 10, 42, W - 20, 244, -1, g_fUI);
            u->exList = PCtl(P, h, L"LISTBOX", L"",
                WS_BORDER | WS_VSCROLL | WS_HSCROLL | ES_AUTOHSCROLL | WS_TABSTOP |
                LBS_NOINTEGRALHEIGHT | LBS_EXTENDEDSEL | LBS_NOTIFY,
                26, 68, W - 200, 168, IDS_EXLIST, g_fUI);
            u->exAdd = PCtl(P, h, L"BUTTON", LS(L"添加文件…", L"Add files..."), WS_TABSTOP | BS_PUSHBUTTON,
                W - 164, 68, 138, 30, IDS_EXADD, g_fUI);
            u->exDel = PCtl(P, h, L"BUTTON", LS(L"删除选中", L"Remove selected"), WS_TABSTOP | BS_PUSHBUTTON,
                W - 164, 104, 138, 30, IDS_EXDEL, g_fUI);
            u->exClr = PCtl(P, h, L"BUTTON", LS(L"清空列表", L"Clear all"), WS_TABSTOP | BS_PUSHBUTTON,
                W - 164, 140, 138, 30, IDS_EXCLR, g_fUI);
            PCtl(P, h, L"STATIC", LS(L"保存后立即生效；清单另存为 config\\exclusions.ini。",
                                    L"Applies after saving; list kept in config\\exclusions.ini."),
                 SS_LEFT, 26, 244, W - 52, 20, -1, g_fUI);
            for (size_t i = 0; i < g_cfg.excludeFiles.size(); i++)
                ExListAdd(u->exList, g_cfg.excludeFiles[i]);
        }

        DlgCtl(h, L"BUTTON", LS(L"保存", L"Save"), WS_TABSTOP | BS_DEFPUSHBUTTON, W - 226, 310, 96, 30, IDS_OK, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"取消", L"Cancel"), WS_TABSTOP | BS_PUSHBUTTON, W - 120, 310, 96, 30, IDS_CANCEL, g_fUI);
        SettingsShowPage(0);
        /* 调试/截图辅助：环境变量 CLAMV_SETTINGS_PAGE=0..3 可直接打开指定页签 */
        {
            wchar_t pgb[16];
            DWORD n = GetEnvironmentVariableW(L"CLAMV_SETTINGS_PAGE", pgb, 16);
            if (n > 0 && n < 16)
            {
                int pg = (int)wcstol(pgb, NULL, 10);
                if (pg >= 0 && pg < SET_PAGES)
                {
                    SendMessageW(u->tab, TCM_SETCURSEL, (WPARAM)pg, 0);
                    SettingsShowPage(pg);
                }
            }
        }
        return 0;
    }

    case WM_NOTIFY:
    {
        LPNMHDR nh = (LPNMHDR)lp;
        if (nh && nh->idFrom == IDS_TAB && nh->code == TCN_SELCHANGE)
        {
            int sel = (int)SendMessageW(g_su ? g_su->tab : NULL, TCM_GETCURSEL, 0, 0);
            if (sel >= 0) SettingsShowPage(sel);
            return 0;
        }
        break;
    }

    case WM_COMMAND:
    {
        int id = LOWORD(wp);
        SetUi* u = g_su;
        if (!u) break;

        if (id == IDS_BR_DIR) { std::wstring d = PickFolder(h, LS(L"选择 ClamAV 安装目录", L"Select ClamAV folder")); if (!d.empty()) SetTxt(u->dir, d); return 0; }
        if (id == IDS_BR_CLAMSCAN) { std::wstring f = PickFile(h, LS(L"选择 clamscan.exe", L"Select clamscan.exe"), LS(L"可执行文件\0*.exe\0所有文件\0*.*\0", L"Executable\0*.exe\0All files\0*.*\0"), GetTxt(u->clamscan)); if (!f.empty()) SetTxt(u->clamscan, f); return 0; }
        if (id == IDS_BR_FRESHCLAM) { std::wstring f = PickFile(h, LS(L"选择 freshclam.exe", L"Select freshclam.exe"), LS(L"可执行文件\0*.exe\0所有文件\0*.*\0", L"Executable\0*.exe\0All files\0*.*\0"), GetTxt(u->freshclam)); if (!f.empty()) SetTxt(u->freshclam, f); return 0; }
        if (id == IDS_BR_DB) { std::wstring d = PickFolder(h, LS(L"选择病毒库目录", L"Select virus database folder")); if (!d.empty()) SetTxt(u->db, d); return 0; }
        if (id == IDS_BR_CONF) { std::wstring f = PickFile(h, LS(L"选择 freshclam.conf", L"Select freshclam.conf"), LS(L"配置文件\0*.conf\0所有文件\0*.*\0", L"Config files\0*.conf\0All files\0*.*\0"), GetTxt(u->conf)); if (!f.empty()) SetTxt(u->conf, f); return 0; }
        if (id == IDS_BR_QUAR) { std::wstring d = PickFolder(h, LS(L"选择隔离区目录", L"Select quarantine folder")); if (!d.empty()) SetTxt(u->quar, d); return 0; }
        if (id == IDS_BR_LOGDIR) { std::wstring d = PickFolder(h, LS(L"选择日志目录", L"Select log folder")); if (!d.empty()) SetTxt(u->logdir, d); return 0; }

        if (id == IDS_RT_ENABLE)
        {
            if (HIWORD(wp) == BN_CLICKED)
                MemSchedEnableSync(SendMessageW(u->rtEnable, BM_GETCHECK, 0, 0) == BST_CHECKED);
            return 0;
        }

        if (id == IDS_CANCEL) { DestroyWindow(h); return 0; }

        /* ---- 排除文件列表：添加 / 删除选中 / 清空 ---- */
        if (id == IDS_EXADD)
        {
            std::vector<wchar_t> buf(32768);
            ZeroMemory(&buf[0], sizeof(wchar_t) * buf.size());
            OPENFILENAMEW ofn;
            ZeroMemory(&ofn, sizeof(ofn));
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = h;
            ofn.lpstrFilter = LS(L"所有文件\0*.*\0", L"All files\0*.*\0");
            ofn.lpstrFile = &buf[0];
            ofn.nMaxFile = (DWORD)buf.size();
            ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_ALLOWMULTISELECT;
            ofn.lpstrTitle = LS(L"选择要排除的文件（可多选）", L"Select files to exclude (multi-select allowed)");
            if (GetOpenFileNameW(&ofn))
            {
                /* 多选时：首段是目录，后面每段是文件名，双 \0 结束 */
                const wchar_t* p = &buf[0];
                std::wstring first = p;
                p += first.size() + 1;
                if (*p == 0)
                {
                    ExListAdd(u->exList, first);           /* 只选了一个文件 */
                }
                else
                {
                    while (*p)
                    {
                        std::wstring name = p;
                        p += name.size() + 1;
                        std::wstring full = first;
                        if (!full.empty() && full[full.size() - 1] != L'\\') full += L"\\";
                        full += name;
                        ExListAdd(u->exList, full);
                    }
                }
            }
            return 0;
        }
        if (id == IDS_EXDEL || id == IDS_EXCLR)
        {
            if (id == IDS_EXCLR) SendMessageW(u->exList, LB_RESETCONTENT, 0, 0);
            else
            {
                int n = (int)SendMessageW(u->exList, LB_GETCOUNT, 0, 0);
                /* 从后往前删，避免索引错位 */
                for (int i = n - 1; i >= 0; i--)
                    if (SendMessageW(u->exList, LB_GETSEL, (WPARAM)i, 0) > 0)
                        SendMessageW(u->exList, LB_DELETESTRING, (WPARAM)i, 0);
            }
            return 0;
        }

        if (id == IDS_OK)
        {
            g_cfg.clamavDir     = TrimW(GetTxt(u->dir));
            g_cfg.clamscanPath  = TrimW(GetTxt(u->clamscan));
            g_cfg.freshclamPath = TrimW(GetTxt(u->freshclam));
            g_cfg.dbDir         = TrimW(GetTxt(u->db));
            g_cfg.freshclamConf = TrimW(GetTxt(u->conf));
            g_cfg.quarantineDir = TrimW(GetTxt(u->quar));
            g_cfg.logDir        = TrimW(GetTxt(u->logdir));
            g_cfg.action        = (int)SendMessageW(u->action, CB_GETCURSEL, 0, 0);
            if (g_cfg.action < 0) g_cfg.action = 0;
            g_cfg.maxFileSizeMB = _wtoi(GetTxt(u->maxsize).c_str());
            if (g_cfg.maxFileSizeMB < 0) g_cfg.maxFileSizeMB = 0;
            g_cfg.recursive  = SendMessageW(u->chkRec, BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_cfg.heuristic  = SendMessageW(u->chkHeur, BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_cfg.detectPua  = SendMessageW(u->chkPua, BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_cfg.updateOnStart  = SendMessageW(u->chkUpd, BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_cfg.minimizeToTray = SendMessageW(u->chkTray, BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_cfg.schedEnabled   = SendMessageW(u->chkSched, BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_cfg.schedMode      = (int)SendMessageW(u->schedMode, CB_GETCURSEL, 0, 0);
            if (g_cfg.schedMode < 0) g_cfg.schedMode = 0;
            g_cfg.lang           = (int)SendMessageW(u->lang, CB_GETCURSEL, 0, 0);
            if (g_cfg.lang != LANG_EN) g_cfg.lang = LANG_ZH;

            {
                bool asOn = SendMessageW(u->autoStart, BM_GETCHECK, 0, 0) == BST_CHECKED;
                if (asOn != g_cfg.autoStart)
                {
                    g_cfg.autoStart = asOn;
                    ApplyAutoStart(asOn);
                    LogLine(asOn ? LS(L"[设置] 已开启开机自动启动", L"[Settings] autostart enabled")
                                 : LS(L"[设置] 已关闭开机自动启动", L"[Settings] autostart disabled"));
                }
            }

            g_cfg.rtEnabled = SendMessageW(u->rtEnable, BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_cfg.rtAction  = (int)SendMessageW(u->rtAction, CB_GETCURSEL, 0, 0);
            if (g_cfg.rtAction < 0 || g_cfg.rtAction > 2) g_cfg.rtAction = 1;
            g_cfg.rtAutoDevice = SendMessageW(u->rtDevice, BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_cfg.rtScanArchive = SendMessageW(u->rtArchive, BM_GETCHECK, 0, 0) == BST_CHECKED;

            g_cfg.memSchedEnabled = SendMessageW(u->memSched, BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_cfg.memSchedMin = _wtoi(GetTxt(u->memMin).c_str());
            if (g_cfg.memSchedMin < 5) g_cfg.memSchedMin = 5;
            if (g_cfg.memSchedMin > 1440) g_cfg.memSchedMin = 1440;
            g_cfg.memSchedCpuMax = _wtoi(GetTxt(u->memCpu).c_str());
            if (g_cfg.memSchedCpuMax < 1) g_cfg.memSchedCpuMax = 1;
            if (g_cfg.memSchedCpuMax > 100) g_cfg.memSchedCpuMax = 100;
            g_cfg.rtDirs.clear();
            {
                std::vector<std::wstring> rl = SplitLines(GetTxt(u->rtDirs));
                for (size_t i = 0; i < rl.size(); i++)
                {
                    std::wstring t = TrimW(rl[i]);
                    if (!t.empty()) g_cfg.rtDirs.push_back(t);
                }
            }

            std::wstring tm = TrimW(GetTxt(u->schedTime));
            int hh = 3, mm = 0;
            size_t c = tm.find(L':');
            if (c != std::wstring::npos)
            {
                hh = _wtoi(tm.substr(0, c).c_str());
                mm = _wtoi(tm.substr(c + 1).c_str());
            }
            if (hh < 0 || hh > 23) hh = 3;
            if (mm < 0 || mm > 59) mm = 0;
            g_cfg.schedHour = hh;
            g_cfg.schedMin = mm;

            g_cfg.excludeDirs.clear();
            std::wstring ex = GetTxt(u->excl);
            ex.erase(0, 0);
            std::vector<std::wstring> lines = SplitLines(ex);
            for (size_t i = 0; i < lines.size(); i++)
            {
                std::wstring t = TrimW(lines[i]);
                if (!t.empty()) g_cfg.excludeDirs.push_back(t);
            }

            g_cfg.excludeFiles.clear();
            {
                int n = (int)SendMessageW(u->exList, LB_GETCOUNT, 0, 0);
                for (int i = 0; i < n; i++)
                {
                    int len = (int)SendMessageW(u->exList, LB_GETTEXTLEN, (WPARAM)i, 0);
                    if (len <= 0) continue;
                    std::vector<wchar_t> t(len + 1);
                    SendMessageW(u->exList, LB_GETTEXT, (WPARAM)i, (LPARAM)&t[0]);
                    std::wstring p = TrimW(&t[0]);
                    if (!p.empty()) g_cfg.excludeFiles.push_back(p);
                }
            }

            if (g_cfg.clamscanPath.empty() || !FileExistsW(g_cfg.clamscanPath))
                MessageBoxW(h, LS(L"提示：指定的 clamscan.exe 不存在，请检查路径。",
                                  L"Note: the specified clamscan.exe does not exist."), APP_NAME, MB_ICONWARNING);

            EnsureDirW(g_cfg.quarantineDir);
            EnsureDirW(g_cfg.logDir);
            SaveSettings();
            if (!g_cfg.freshclamConf.empty() && !FileExistsW(g_cfg.freshclamConf))
                EnsureFreshclamConf(false);
            RefreshInfoPanel();
            RefreshVersionInfoAsync();
            RtRestartAsync();   /* 实时防护开关/目录/策略变了：后台重启，不卡对话框 */
            ArmMemSchedTimer(); /* 定时内存巡检的开关/间隔可能也变了：重排定时器 */
            DestroyWindow(h);
            return 0;
        }
        break;
    }

    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void ShowSettingsDialog(HWND owner)
{
    if (FindWindowW(L"ClamAVGuardSettings", NULL))
    {
        SetForegroundWindow(FindWindowW(L"ClamAVGuardSettings", NULL));
        return;
    }
    DlgDpi();

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = SettingsProc;
    wc.hInstance = g_hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"ClamAVGuardSettings";
    RegisterClassExW(&wc);

    SetUi u;
    ZeroMemory(&u, sizeof(u));
    g_su = &u;

    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"ClamAVGuardSettings", LS(L"选项设置", L"Options"),
        WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 0, S(660), S(352), owner, NULL, g_hInst, NULL);
    if (!h) { g_su = NULL; return; }

    /* 填入当前值 */
    SetTxt(u.dir, g_cfg.clamavDir);
    SetTxt(u.clamscan, g_cfg.clamscanPath);
    SetTxt(u.freshclam, g_cfg.freshclamPath);
    SetTxt(u.db, g_cfg.dbDir);
    SetTxt(u.conf, g_cfg.freshclamConf);
    SetTxt(u.quar, g_cfg.quarantineDir);
    SetTxt(u.logdir, g_cfg.logDir);
    SetTxt(u.maxsize, WInt(g_cfg.maxFileSizeMB));
    SendMessageW(u.action, CB_SETCURSEL, (WPARAM)g_cfg.action, 0);
    SendMessageW(u.chkRec, BM_SETCHECK, g_cfg.recursive ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(u.chkHeur, BM_SETCHECK, g_cfg.heuristic ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(u.chkPua, BM_SETCHECK, g_cfg.detectPua ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(u.chkUpd, BM_SETCHECK, g_cfg.updateOnStart ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(u.chkTray, BM_SETCHECK, g_cfg.minimizeToTray ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(u.chkSched, BM_SETCHECK, g_cfg.schedEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(u.schedMode, CB_SETCURSEL, (WPARAM)g_cfg.schedMode, 0);
    SendMessageW(u.lang, CB_SETCURSEL, (WPARAM)(g_cfg.lang == LANG_EN ? 1 : 0), 0);
    SetTxt(u.schedTime, Pad2(g_cfg.schedHour) + L":" + Pad2(g_cfg.schedMin));

    std::wstring ex;
    for (size_t i = 0; i < g_cfg.excludeDirs.size(); i++)
    {
        if (i) ex += L"\r\n";
        ex += g_cfg.excludeDirs[i];
    }
    SetTxt(u.excl, ex);


    /* 实时防护 */
    SendMessageW(u.rtEnable, BM_SETCHECK, g_cfg.rtEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(u.rtAction, CB_SETCURSEL, (WPARAM)(g_cfg.rtAction < 0 ? 1 : g_cfg.rtAction), 0);
    SendMessageW(u.rtDevice, BM_SETCHECK, g_cfg.rtAutoDevice ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(u.rtArchive, BM_SETCHECK, g_cfg.rtScanArchive ? BST_CHECKED : BST_UNCHECKED, 0);

    SendMessageW(u.memSched, BM_SETCHECK, g_cfg.memSchedEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SetTxt(u.memMin, WInt(g_cfg.memSchedMin));
    SetTxt(u.memCpu, WInt(g_cfg.memSchedCpuMax));
    SendMessageW(u.autoStart, BM_SETCHECK, g_cfg.autoStart ? BST_CHECKED : BST_UNCHECKED, 0);
    MemSchedEnableSync(g_cfg.rtEnabled);
    {
        std::wstring rd;
        for (size_t i = 0; i < g_cfg.rtDirs.size(); i++)
        {
            if (i) rd += L"\r\n";
            rd += g_cfg.rtDirs[i];
        }
        SetTxt(u.rtDirs, rd);
    }

    CenterDialogClient(h, owner, 660, 352);
    ShowWindow(h, SW_SHOW);
    SetFocus(u.clamscan);
    RunModal(h, owner);
    g_su = NULL;
    /* 设置里可能改了「启用实时防护」：主窗的徽章、状态栏都是按 g_cfg 画的，
       对话框一关就整窗重绘，避免徽章还停在旧颜色（绿勾/红叉） */
    if (owner && IsWindow(owner))
    {
        RefreshInfoPanel();
        InvalidateRect(owner, NULL, FALSE);
    }
}

/* ==================================================================
   2. freshclam.conf 配置
   ================================================================== */
#define IDF_BASE 4200
enum {
    IDF_DB = IDF_BASE, IDF_LOG, IDF_MIRROR, IDF_CHECKS, IDF_ATTEMPTS,
    IDF_PROXY, IDF_PORT, IDF_PUSER, IDF_PPASS, IDF_CHK_TIME, IDF_CHK_VERBOSE,
    IDF_APPLY, IDF_RELOAD, IDF_SAVE, IDF_CLOSE, IDF_BR_DB, IDF_BR_LOG, IDF_TEXT
};

struct ConfUi {
    HWND db, log, mirror, checks, attempts, proxy, port, puser, ppass;
    HWND chkTime, chkVerbose, text;
};
static ConfUi* g_cu = NULL;

static std::wstring ConfValue(const std::wstring& text, const wchar_t* key)
{
    std::vector<std::wstring> lines = SplitLines(text);
    size_t klen = wcslen(key);
    for (size_t i = 0; i < lines.size(); i++)
    {
        std::wstring l = TrimW(lines[i]);
        if (l.size() <= klen) continue;
        if (l.compare(0, klen, key) != 0) continue;
        std::wstring v = TrimW(l.substr(klen));
        if (v.size() >= 2 && v[0] == L'"' && v[v.size() - 1] == L'"')
            v = v.substr(1, v.size() - 2);
        return v;
    }
    return std::wstring();
}

static bool ConfFlag(const std::wstring& text, const wchar_t* key)
{
    std::wstring v = ConfValue(text, key);
    return v == L"yes" || v == L"1" || v == L"true";
}

static void ConfFillUi(const std::wstring& text)
{
    ConfUi* u = g_cu;
    if (!u) return;
    SetTxt(u->db, ConfValue(text, L"DatabaseDirectory"));
    SetTxt(u->log, ConfValue(text, L"UpdateLogFile"));
    SetTxt(u->mirror, ConfValue(text, L"DatabaseMirror"));
    SetTxt(u->checks, ConfValue(text, L"Checks"));
    SetTxt(u->attempts, ConfValue(text, L"MaxAttempts"));
    SetTxt(u->proxy, ConfValue(text, L"HTTPProxyServer"));
    SetTxt(u->port, ConfValue(text, L"HTTPProxyPort"));
    SetTxt(u->puser, ConfValue(text, L"HTTPProxyUsername"));
    SetTxt(u->ppass, ConfValue(text, L"HTTPProxyPassword"));
    SendMessageW(u->chkTime, BM_SETCHECK, ConfFlag(text, L"LogTime") ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(u->chkVerbose, BM_SETCHECK, ConfFlag(text, L"LogVerbose") ? BST_CHECKED : BST_UNCHECKED, 0);
}

static std::wstring ToFwd(const std::wstring& p)
{
    std::wstring r;
    for (size_t i = 0; i < p.size(); i++) r += (p[i] == L'\\') ? L'/' : p[i];
    return r;
}

static std::wstring ConfBuildFromUi()
{
    ConfUi* u = g_cu;
    std::wstring c;
    c += L"##\r\n##  freshclam.conf  -  由 ClamAV Guard 生成\r\n";
    c += L"##  " + NowString(L"%Y-%m-%d %H:%M:%S") + L"\r\n##\r\n\r\n";

    c += L"DatabaseDirectory \"" + ToFwd(TrimW(GetTxt(u->db))) + L"\"\r\n";
    c += L"UpdateLogFile \"" + ToFwd(TrimW(GetTxt(u->log))) + L"\"\r\n\r\n";
    c += L"LogTime " + std::wstring(SendMessageW(u->chkTime, BM_GETCHECK, 0, 0) == BST_CHECKED ? L"yes" : L"no") + L"\r\n";
    c += L"LogVerbose " + std::wstring(SendMessageW(u->chkVerbose, BM_GETCHECK, 0, 0) == BST_CHECKED ? L"yes" : L"no") + L"\r\n\r\n";

    std::wstring mirrors = TrimW(GetTxt(u->mirror));
    if (mirrors.empty()) mirrors = L"database.clamav.net";
    std::vector<std::wstring> ml = SplitLines(mirrors);
    for (size_t i = 0; i < ml.size(); i++)
    {
        std::wstring m = TrimW(ml[i]);
        if (!m.empty()) c += L"DatabaseMirror " + m + L"\r\n";
    }
    c += L"\r\n";

    std::wstring checks = TrimW(GetTxt(u->checks));
    std::wstring att = TrimW(GetTxt(u->attempts));
    c += L"Checks " + (checks.empty() ? std::wstring(L"12") : checks) + L"\r\n";
    c += L"MaxAttempts " + (att.empty() ? std::wstring(L"5") : att) + L"\r\n";
    c += L"ConnectTimeout 30\r\nReceiveTimeout 60\r\n\r\n";

    std::wstring proxy = TrimW(GetTxt(u->proxy));
    if (!proxy.empty())
    {
        c += L"HTTPProxyServer " + proxy + L"\r\n";
        std::wstring port = TrimW(GetTxt(u->port));
        if (!port.empty()) c += L"HTTPProxyPort " + port + L"\r\n";
        std::wstring pu = TrimW(GetTxt(u->puser));
        std::wstring pp = TrimW(GetTxt(u->ppass));
        if (!pu.empty()) c += L"HTTPProxyUsername " + pu + L"\r\n";
        if (!pp.empty()) c += L"HTTPProxyPassword " + pp + L"\r\n";
        c += L"\r\n";
    }

    c += L"# 若使用 clamd 服务，可改为 NotifyClamd /path/to/clamd.conf\r\n";
    c += L"NotifyClamd no\r\n";
    return c;
}

static LRESULT CALLBACK ConfProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_CREATE:
    {
        ConfUi* u = g_cu;
        int W = 780;
        DlgCtl(h, L"STATIC", LS(L"修改下表后点击“应用表单到文本”，确认下方配置内容无误再“保存配置”。",
                                 L"Edit the fields, click \"Apply form to text\", then check the text and click \"Save config\"."),
               SS_LEFT, 16, 10, W - 32, 20, -1, g_fUI);

        DlgCtl(h, L"BUTTON", LS(L" 常用参数 ", L" Common settings "), BS_GROUPBOX, 10, 34, W - 20, 292, -1, g_fUI);

        DlgCtl(h, L"STATIC", LS(L"病毒库目录", L"Database"), SS_LEFT, 22, 62, 92, 20, -1, g_fUI);
        u->db = DlgCtl(h, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 116, 58, 540, 24, IDF_DB, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"浏览…", L"Browse..."), WS_TABSTOP | BS_PUSHBUTTON, 664, 56, 96, 28, IDF_BR_DB, g_fUI);

        DlgCtl(h, L"STATIC", LS(L"升级日志", L"Update log"), SS_LEFT, 22, 92, 92, 20, -1, g_fUI);
        u->log = DlgCtl(h, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 116, 88, 540, 24, IDF_LOG, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"浏览…", L"Browse..."), WS_TABSTOP | BS_PUSHBUTTON, 664, 86, 96, 28, IDF_BR_LOG, g_fUI);

        DlgCtl(h, L"STATIC", LS(L"更新镜像\r\n(每行一个)", L"Mirrors\r\n(one per line)"), SS_LEFT, 22, 122, 92, 40, -1, g_fUI);
        u->mirror = DlgCtl(h, L"EDIT", L"database.clamav.net",
            WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN,
            116, 118, 540, 52, IDF_MIRROR, g_fUI);

        DlgCtl(h, L"STATIC", LS(L"每天检查次数", L"Checks/day"), SS_LEFT, 22, 182, 92, 20, -1, g_fUI);
        u->checks = DlgCtl(h, L"EDIT", L"12", WS_BORDER | ES_NUMBER | ES_AUTOHSCROLL, 116, 178, 60, 24, IDF_CHECKS, g_fUI);
        DlgCtl(h, L"STATIC", LS(L"重试次数", L"Retries"), SS_LEFT, 200, 182, 70, 20, -1, g_fUI);
        u->attempts = DlgCtl(h, L"EDIT", L"5", WS_BORDER | ES_NUMBER | ES_AUTOHSCROLL, 274, 178, 60, 24, IDF_ATTEMPTS, g_fUI);
        u->chkTime = DlgCtl(h, L"BUTTON", LS(L"日志记录时间戳", L"Log timestamps"), BS_AUTOCHECKBOX | WS_TABSTOP, 380, 180, 150, 22, IDF_CHK_TIME, g_fUI);
        u->chkVerbose = DlgCtl(h, L"BUTTON", LS(L"详细日志", L"Verbose log"), BS_AUTOCHECKBOX | WS_TABSTOP, 540, 180, 130, 22, IDF_CHK_VERBOSE, g_fUI);

        DlgCtl(h, L"STATIC", LS(L"代理服务器", L"Proxy"), SS_LEFT, 22, 216, 92, 20, -1, g_fUI);
        u->proxy = DlgCtl(h, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 116, 212, 240, 24, IDF_PROXY, g_fUI);
        DlgCtl(h, L"STATIC", LS(L"端口", L"Port"), SS_LEFT, 372, 216, 40, 20, -1, g_fUI);
        u->port = DlgCtl(h, L"EDIT", L"", WS_BORDER | ES_NUMBER | ES_AUTOHSCROLL, 412, 212, 70, 24, IDF_PORT, g_fUI);

        DlgCtl(h, L"STATIC", LS(L"代理用户名", L"Proxy user"), SS_LEFT, 22, 250, 92, 20, -1, g_fUI);
        u->puser = DlgCtl(h, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 116, 246, 200, 24, IDF_PUSER, g_fUI);
        DlgCtl(h, L"STATIC", LS(L"密码", L"Password"), SS_LEFT, 330, 250, 40, 20, -1, g_fUI);
        u->ppass = DlgCtl(h, L"EDIT", L"", WS_BORDER | ES_PASSWORD | ES_AUTOHSCROLL, 374, 246, 160, 24, IDF_PPASS, g_fUI);
        DlgCtl(h, L"STATIC", LS(L"（不需要代理请留空）", L"(leave empty for no proxy)"), SS_LEFT, 546, 250, 200, 20, -1, g_fUI);

        DlgCtl(h, L"BUTTON", LS(L"应用表单到文本", L"Apply form to text"), WS_TABSTOP | BS_PUSHBUTTON, 22, 288, 150, 30, IDF_APPLY, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"从文件重新载入", L"Reload from file"), WS_TABSTOP | BS_PUSHBUTTON, 180, 288, 140, 30, IDF_RELOAD, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"保存配置", L"Save config"), WS_TABSTOP | BS_DEFPUSHBUTTON, W - 240, 288, 110, 30, IDF_SAVE, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"关闭", L"Close"), WS_TABSTOP | BS_PUSHBUTTON, W - 120, 288, 96, 30, IDF_CLOSE, g_fUI);

        DlgCtl(h, L"STATIC", LS(L"配置文件内容（可直接编辑）：", L"freshclam.conf content (editable):"), SS_LEFT, 16, 338, 300, 20, -1, g_fUI);
        u->text = DlgCtl(h, L"EDIT", L"",
            WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_HSCROLL | ES_AUTOHSCROLL,
            16, 360, W - 32, 270, IDF_TEXT, g_fMono);
        return 0;
    }

    case WM_COMMAND:
    {
        int id = LOWORD(wp);
        ConfUi* u = g_cu;
        if (!u) break;

        if (id == IDF_BR_DB || id == IDF_BR_LOG)
        {
            std::wstring d = PickFolder(h, LS(L"选择目录", L"Select folder"));
            if (!d.empty()) SetTxt(id == IDF_BR_DB ? u->db : u->log, d);
            return 0;
        }
        if (id == IDF_APPLY)
        {
            SetTxt(u->text, ConfBuildFromUi());
            return 0;
        }
        if (id == IDF_RELOAD)
        {
            std::wstring text = ReadTextFileW(g_cfg.freshclamConf);
            if (text.empty()) text = BuildFreshclamConf(g_cfg);
            SetTxt(u->text, NormalizeNewlinesW(text));
            ConfFillUi(text);
            return 0;
        }
        if (id == IDF_SAVE)
        {
            std::wstring text = GetTxt(u->text);
            if (g_cfg.freshclamConf.empty())
            {
                MessageBoxW(h, LS(L"请先在“选项设置”里指定 freshclam.conf 路径。", L"Set the freshclam.conf path in Options first."), APP_NAME, MB_ICONWARNING);
                return 0;
            }
            if (!WriteFileBytes(g_cfg.freshclamConf, WideToUtf8(NormalizeNewlinesW(text))))
            {
                MessageBoxW(h, LS(L"写入配置文件失败，请检查路径与权限。", L"Cannot write the config file. Check the path and permissions."), APP_NAME, MB_ICONERROR);
                return 0;
            }
            MessageBoxW(h, (LS(L"配置已保存：\n", L"Config saved:\n") + g_cfg.freshclamConf).c_str(), APP_NAME, MB_ICONINFORMATION);
            return 0;
        }
        if (id == IDF_CLOSE) { DestroyWindow(h); return 0; }
        break;
    }

    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void ShowFreshclamDialog(HWND owner)
{
    if (FindWindowW(L"ClamAVGuardFreshclam", NULL))
    {
        SetForegroundWindow(FindWindowW(L"ClamAVGuardFreshclam", NULL));
        return;
    }
    DlgDpi();

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = ConfProc;
    wc.hInstance = g_hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"ClamAVGuardFreshclam";
    RegisterClassExW(&wc);

    ConfUi u;
    ZeroMemory(&u, sizeof(u));
    g_cu = &u;

    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"ClamAVGuardFreshclam", LS(L"freshclam.conf 升级配置", L"freshclam.conf - Update settings"),
        WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 0, S(780), S(676), owner, NULL, g_hInst, NULL);
    if (!h) { g_cu = NULL; return; }

    std::wstring text = ReadTextFileW(g_cfg.freshclamConf);
    if (TrimW(text).empty()) text = BuildFreshclamConf(g_cfg);
    SetTxt(u.text, NormalizeNewlinesW(text));
    ConfFillUi(text);
    if (TrimW(GetTxt(u.db)).empty()) SetTxt(u.db, g_cfg.dbDir);
    if (TrimW(GetTxt(u.log)).empty()) SetTxt(u.log, JoinPath(g_cfg.logDir, L"freshclam.log"));

    CenterDialog(h, owner, 780, 676);
    ShowWindow(h, SW_SHOW);
    RunModal(h, owner);
    g_cu = NULL;
}

/* ==================================================================
   3. 隔离区
   ================================================================== */
#define IDQ_BASE 4400
enum { IDQ_LIST = IDQ_BASE, IDQ_RESTORE, IDQ_DELETE, IDQ_REFRESH, IDQ_OPEN, IDQ_CLEAR, IDQ_CLOSE, IDQ_INFO };

static HWND g_qList = NULL;
static HWND g_qInfo = NULL;

static void QuarReload()
{
    if (!g_qList) return;
    SendMessageW(g_qList, LVM_DELETEALLITEMS, 0, 0);
    std::vector<QuarEntry> v = LoadQuarantine();
    for (size_t i = 0; i < v.size(); i++)
    {
        LVITEMW it;
        ZeroMemory(&it, sizeof(it));
        it.mask = LVIF_TEXT;
        it.iItem = (int)i;
        it.pszText = (LPWSTR)v[i].id.c_str();
        int row = (int)SendMessageW(g_qList, LVM_INSERTITEMW, 0, (LPARAM)&it);
        if (row < 0) continue;
        ListView_SetItemText(g_qList, row, 1, (LPWSTR)v[i].origPath.c_str());
        ListView_SetItemText(g_qList, row, 2, (LPWSTR)v[i].threat.c_str());
        ListView_SetItemText(g_qList, row, 3, (LPWSTR)v[i].when.c_str());
    }
    if (g_qInfo)
    {
        unsigned __int64 total = 0;
        for (size_t i = 0; i < v.size(); i++)
        {
            unsigned __int64 sz = 0;
            if (FileSizeW(JoinPath(g_cfg.quarantineDir, v[i].id + L".qtn"), &sz)) total += sz;
        }
        std::wstring info = LS(L"共 ", L"") + WInt((int)v.size()) + LS(L" 个文件，占用 ", L" file(s), ") + HumanSize(total);
        SetWindowTextW(g_qInfo, info.c_str());
    }
}

static std::wstring QuarSelectedId()
{
    int row = (int)SendMessageW(g_qList, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
    if (row < 0) return std::wstring();
    wchar_t buf[128];
    buf[0] = 0;
    LVITEMW it;
    ZeroMemory(&it, sizeof(it));
    it.mask = LVIF_TEXT;
    it.iItem = row;
    it.pszText = buf;
    it.cchTextMax = 127;
    SendMessageW(g_qList, LVM_GETITEMW, 0, (LPARAM)&it);
    return std::wstring(buf);
}

static LRESULT CALLBACK QuarProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_CREATE:
    {
        g_qList = DlgCtl(h, WC_LISTVIEWW, L"",
            WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            16, 16, 788, 330, IDQ_LIST, g_fUI);
        SendMessageW(g_qList, LVM_SETEXTENDEDLISTVIEWSTYLE,
                     LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES,
                     LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);
        const wchar_t* heads[4] = { LS(L"编号", L"ID"), LS(L"原始路径", L"Original path"), LS(L"威胁名称", L"Threat name"), LS(L"隔离时间", L"Quarantined") };
        int widths[4] = { 120, g_lang == LANG_EN ? 330 : 350, g_lang == LANG_EN ? 190 : 160, 140 };
        for (int i = 0; i < 4; i++)
        {
            LVCOLUMNW col;
            ZeroMemory(&col, sizeof(col));
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            col.pszText = (LPWSTR)heads[i];
            col.cx = S(widths[i]);
            col.iSubItem = i;
            SendMessageW(g_qList, LVM_INSERTCOLUMNW, (WPARAM)i, (LPARAM)&col);
        }

        g_qInfo = DlgCtl(h, L"STATIC", L"", SS_LEFT, 16, 356, 400, 22, IDQ_INFO, g_fUI);

        DlgCtl(h, L"BUTTON", LS(L"恢复选中文件", L"Restore"), WS_TABSTOP | BS_PUSHBUTTON, 16, 388, 130, 32, IDQ_RESTORE, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"删除选中文件", L"Delete file"), WS_TABSTOP | BS_PUSHBUTTON, 156, 388, 130, 32, IDQ_DELETE, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"刷新", L"Refresh"), WS_TABSTOP | BS_PUSHBUTTON, 296, 388, 80, 32, IDQ_REFRESH, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"打开隔离区目录", L"Open folder"), WS_TABSTOP | BS_PUSHBUTTON, 386, 388, 140, 32, IDQ_OPEN, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"清空隔离区", L"Clear all"), WS_TABSTOP | BS_PUSHBUTTON, 536, 388, 120, 32, IDQ_CLEAR, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"关闭", L"Close"), WS_TABSTOP | BS_DEFPUSHBUTTON, 714, 388, 90, 32, IDQ_CLOSE, g_fUI);

        return 0;
    }

    case WM_COMMAND:
    {
        int id = LOWORD(wp);
        if (id == IDQ_CLOSE) { DestroyWindow(h); return 0; }
        if (id == IDQ_REFRESH) { QuarReload(); return 0; }
        if (id == IDQ_OPEN) { ShellExecuteW(h, L"open", g_cfg.quarantineDir.c_str(), NULL, NULL, SW_SHOWNORMAL); return 0; }

        if (id == IDQ_RESTORE)
        {
            std::wstring id2 = QuarSelectedId();
            if (id2.empty()) { MessageBoxW(h, LS(L"请先选择一个文件。", L"Select a file first."), APP_NAME, MB_ICONINFORMATION); return 0; }
            std::wstring err;
            if (RestoreQuarantine(id2, err)) { LogLine(LS(L"[隔离区] 已恢复 ", L"[Quarantine] restored ") + id2); QuarReload(); }
            else MessageBoxW(h, (LS(L"恢复失败：", L"Restore failed: ") + err).c_str(), APP_NAME, MB_ICONWARNING);
            return 0;
        }
        if (id == IDQ_DELETE)
        {
            std::wstring id2 = QuarSelectedId();
            if (id2.empty()) { MessageBoxW(h, LS(L"请先选择一个文件。", L"Select a file first."), APP_NAME, MB_ICONINFORMATION); return 0; }
            if (MessageBoxW(h, LS(L"确定永久删除该文件吗？此操作不可恢复。", L"Permanently delete this file? This cannot be undone."), APP_NAME,
                            MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES) return 0;
            std::wstring err;
            if (DeleteQuarantine(id2, err)) { LogLine(LS(L"[隔离区] 已删除 ", L"[Quarantine] deleted ") + id2); QuarReload(); }
            else MessageBoxW(h, (LS(L"删除失败：", L"Delete failed: ") + err).c_str(), APP_NAME, MB_ICONWARNING);
            return 0;
        }
        if (id == IDQ_CLEAR)
        {
            std::vector<QuarEntry> v = LoadQuarantine();
            if (v.empty()) { MessageBoxW(h, LS(L"隔离区已经是空的。", L"The quarantine is already empty."), APP_NAME, MB_ICONINFORMATION); return 0; }
            std::wstring m = LS(L"确定清空隔离区吗？\n共 ", L"Clear the quarantine?\n") + WInt((int)v.size()) + LS(L" 个文件将被永久删除。", L" file(s) will be permanently deleted.");
            if (MessageBoxW(h, m.c_str(), APP_NAME, MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES) return 0;
            ClearQuarantine();
            QuarReload();
            return 0;
        }
        break;
    }

    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void ShowQuarantineDialog(HWND owner)
{
    if (FindWindowW(L"ClamAVGuardQuarantine", NULL))
    {
        SetForegroundWindow(FindWindowW(L"ClamAVGuardQuarantine", NULL));
        return;
    }
    DlgDpi();

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = QuarProc;
    wc.hInstance = g_hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"ClamAVGuardQuarantine";
    RegisterClassExW(&wc);

    EnsureDirW(g_cfg.quarantineDir);
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"ClamAVGuardQuarantine", LS(L"隔离区", L"Quarantine"),
        WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 0, S(820), S(470), owner, NULL, g_hInst, NULL);
    if (!h) return;

    CenterDialog(h, owner, 820, 470);
    ShowWindow(h, SW_SHOW);
    QuarReload();
    RunModal(h, owner);
    g_qList = NULL;
    g_qInfo = NULL;
}

/* ==================================================================
   4. 关于
   ================================================================== */
void ShowAboutDialog(HWND owner)
{
    const bool en = (g_lang == LANG_EN);
    std::wstring unset = LS(L"未设置", L"(not set)");
    std::wstring s;
    s += en ? APP_TITLE_EN : APP_TITLE;
    s += L"\n\n";
    if (en)
    {
        s += L"A Windows front end for ClamAV. Features:\n";
        s += L"  . Quick / full / folder / file scanning\n";
        s += L"  . Online virus database update (freshclam) with GUI config\n";
        s += L"  . Threat list and quarantine (restore / delete / clear)\n";
        s += L"  . Scheduled scan, tray mode, run log\n\n";
    }
    else
    {
        s += L"一个 ClamAV 的 Windows 图形前端，功能包括：\n";
        s += L"  · 快速 / 全盘 / 指定文件夹 / 指定文件扫描\n";
        s += L"  · 病毒库在线升级（freshclam）与图形化配置\n";
        s += L"  · 威胁列表、隔离区（恢复 / 删除 / 清空）\n";
        s += L"  · 定时扫描、托盘运行、运行日志\n\n";
    }
    s += LS(L"ClamAV 目录：", L"ClamAV folder: ") + (g_cfg.clamavDir.empty() ? unset : g_cfg.clamavDir) + L"\n";
    s += L"clamscan: " + (g_cfg.clamscanPath.empty() ? unset : g_cfg.clamscanPath) + L"\n";
    s += LS(L"病毒库目录：", L"Virus DB folder: ") + (g_cfg.dbDir.empty() ? unset : g_cfg.dbDir) + L"\n";
    {
        wchar_t exePath[MAX_PATH * 2];
        exePath[0] = 0;
        GetModuleFileNameW(NULL, exePath, MAX_PATH * 2 - 1);
        s += LS(L"程序文件：", L"Program file: ") + std::wstring(exePath) + L"\n";
    }
    s += LS(L"程序数据目录：", L"Program data: ") + AppRootDir() + L"\n";
    s += LS(L"  配置：", L"  Config: ") + SettingsPath() + L"\n";
    s += LS(L"  日志：", L"  Logs: ") + g_cfg.logDir + L"\n";
    s += LS(L"  隔离区：", L"  Quarantine: ") + g_cfg.quarantineDir + L"\n\n";
    s += en ? L"This program is only a GUI shell for the ClamAV command line;\nscanning is done by ClamAV (GPLv2)."
            : L"本程序仅是 ClamAV 命令行的图形外壳，\n病毒查杀由 ClamAV（GPLv2）完成。";
    MessageBoxW(owner, s.c_str(), en ? L"About " L"ClamAV Guard" : L"关于 " APP_NAME, MB_ICONINFORMATION);
}



