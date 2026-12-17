/* dialogs.cpp : 选项设置、freshclam.conf 编辑、隔离区、关于
   说明：全部用 Win32 控件动态创建（不依赖资源文件/对话框模板） */
#include "app.h"
#include <stdio.h>
#include <stdlib.h>

static int g_dpi = 96;
static int S(int v) { return MulDiv(v, g_dpi, 96); }

/* ==================================================================
   8.2.0：对话框里的提示统一改成本程序自绘的提示框
   ------------------------------------------------------------------
   问题：引擎管理、设置、隔离区这些窗口是自绘/贴图风格（圆角、渐变、
   微软雅黑），中间却弹出一个系统 MessageBox —— 按钮是 Win95 的方块、
   字体是宋体、标题栏是系统蓝条，全局最"掉价"的就是这一下。
   做法：定义 CgMsgBox 模拟 MessageBoxW 的调用形态（同样的四个参数、
   同样的 IDYES/IDNO 返回值），然后在本文件把 MessageBoxW 宏指过去。
   这样 30 多处调用一行都不用改，风格一次性统一。
   例外：超长文本（"关于"里的许可说明）继续用系统框，避免自绘框装不下。
   ================================================================== */
typedef int (WINAPI *PFN_SYSMB)(HWND, LPCWSTR, LPCWSTR, UINT);

static PFN_SYSMB SysMsgBox()
{
    /* 不能直接写 MessageBoxW：下面是同名宏，会自我递归 */
    static PFN_SYSMB p = NULL;
    if (!p)
    {
        HMODULE u = GetModuleHandleW(L"user32.dll");
        if (u) p = (PFN_SYSMB)GetProcAddress(u, "MessageBoxW");
    }
    return p;
}

static UINT CgMsgBox(HWND h, const wchar_t* text, const wchar_t* caption, UINT type)
{
    const bool warn = (type & MB_ICONERROR) || (type & MB_ICONWARNING) || (type & MB_ICONSTOP);
    const bool ask  = ((type & MB_YESNO) == MB_YESNO) || ((type & MB_OKCANCEL) == MB_OKCANCEL);
    std::wstring body = text ? std::wstring(text) : std::wstring();
    const wchar_t* cap = (caption && caption[0]) ? caption : APP_NAME;

    if (body.size() > 700)                     /* 许可/关于这类长文，交给系统框 */
    {
        PFN_SYSMB p = SysMsgBox();
        return p ? (UINT)p(h, text, caption, type) : IDOK;
    }
    if (ask)
    {
        /* MB_DEFBUTTON2 表示"默认落在否"（删除/清空这类不可撤销操作），
           这里原样传下去，回车不会变成"我确定" */
        bool ok = ShowConfirm(h, cap, body, NULL, NULL, (type & MB_DEFBUTTON2) != 0);
        if ((type & MB_OKCANCEL) == MB_OKCANCEL) return ok ? IDOK : IDCANCEL;
        return ok ? IDYES : IDNO;
    }
    ShowNotice(h, cap, body, warn);
    return IDOK;
}

#define MessageBoxW CgMsgBox

/* ---------------- 公共小工具 ---------------- */
static void DlgDpi()
{
    HDC hdc = GetDC(NULL);
    g_dpi = GetDeviceCaps(hdc, LOGPIXELSY);
    ReleaseDC(NULL, hdc);
    if (g_dpi < 96) g_dpi = 96;
}

/* 8.2.2：五个"系统对话框"的公共外壳变量（声明要早于 DlgCtl） */
static int s_offX = 0;
static int s_offY = 0;
static void SkinAttachButton(HWND b);

static HWND DlgCtl(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style,
                   int x, int y, int w, int h, int id, HFONT font)
{
    /* 8.2.2：控件统一偏移 —— 自绘标题条和页签条占了顶部，内容整体下移 */
    x += s_offX;
    y += s_offY;

    bool isEdit = (lstrcmpiW(cls, L"EDIT") == 0);
    bool isList = (lstrcmpiW(cls, L"LISTBOX") == 0);
    bool isLv   = (lstrcmpiW(cls, L"SysListView32") == 0);
    if (isEdit || isList || isLv)
    {
        /* 8.2.2：输入框保留系统 1px 边框（内层内核不动，输入法 / 拖选 / 右键菜单都是系统的），
           白底白字由 CTLCOLOR 统一给，视觉上就是"白面板上的细线框" */
        style |= WS_BORDER;
    }

    DWORD type = style & 0x0F;
    if (lstrcmpiW(cls, L"BUTTON") == 0 && type == BS_GROUPBOX)
    {
        /* 8.2.2：GROUPBOX 的立体刻线框在白面板上很"Windows 95"，
           改成一行粗体小标题，分组靠间距表达 */
        cls = L"STATIC";
        style = SS_LEFT | SS_NOPREFIX;
        font = g_fBold;
    }
    else if (lstrcmpiW(cls, L"BUTTON") == 0 && (type == BS_PUSHBUTTON || type == BS_DEFPUSHBUTTON))
    {
        /* 普通按钮改 owner-draw，外观由 SkinButton 统一画 */
        style = (style & ~(DWORD)0x0F) | BS_OWNERDRAW;
    }

    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                             S(x), S(y), S(w), S(h), parent, (HMENU)(INT_PTR)id, g_hInst, NULL);
    if (font) SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
    if (lstrcmpiW(cls, L"BUTTON") == 0 && (style & 0x0F) == BS_OWNERDRAW)
        SkinAttachButton(c);
    return c;
}

/* ==================================================================
   8.2.2：五个"系统对话框"统一换皮
   ------------------------------------------------------------------
   标题条自绘、底色渐变、白色圆角面板、按钮 owner-draw、输入框圆角边、
   页签自绘。窗口类不再带 WS_CAPTION，拖动交给 WM_NCHITTEST 返回 HTCAPTION。
   ================================================================== */
#define SK_TITLE_H 54

static RECT R4(int l, int t, int r, int b)
{
    RECT x;
    x.left = l; x.top = t; x.right = r; x.bottom = b;
    return x;
}

/* 按钮悬停：owner-draw 按钮不会自己告诉我们鼠标在不在上面。
   老 comctl32 导入库没有 DefSubclassProc，所以用经典的 GWLP_WNDPROC 换过程 +
   GWLP_USERDATA 存旧过程，转发时走 CallWindowProcW。 */
static LRESULT CALLBACK SkinBtnSub(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    /* 8.2.4：这里原来用 GetWindowLongW 取旧过程。它在 64 位下只返回 32 位 LONG，
       指针被截断后再 CallWindowProcW 就是跳到野地址 —— 64 位版一打开任何换皮窗口
       （选项设置/隔离区/引擎管理器/升级配置）就 0xC000041D 崩掉。必须用 *Ptr 版本。 */
    WNDPROC old = (WNDPROC)(INT_PTR)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (msg)
    {
    case WM_MOUSEMOVE:
        if (!GetPropW(h, L"CgHot"))
        {
            SetPropW(h, L"CgHot", (HANDLE)1);
            TRACKMOUSEEVENT t;
            t.cbSize = sizeof(t);
            t.dwFlags = TME_LEAVE;
            t.hwndTrack = h;
            t.dwHoverTime = 0;
            TrackMouseEvent(&t);
            InvalidateRect(h, NULL, FALSE);
        }
        break;
    case WM_MOUSELEAVE:
        RemovePropW(h, L"CgHot");
        InvalidateRect(h, NULL, FALSE);
        break;
    }
    return old ? CallWindowProcW(old, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

static void SkinAttachButton(HWND b)
{
    if (!b) return;
    WNDPROC old = (WNDPROC)(INT_PTR)SetWindowLongPtrW(b, GWLP_WNDPROC, (LONG_PTR)(INT_PTR)SkinBtnSub);
    SetWindowLongPtrW(b, GWLP_USERDATA, (LONG_PTR)(INT_PTR)old);
}

/* R4 返回的是临时对象，取不了地址，包一层 */
static void InvalR(HWND h, int l, int t, int r, int b)
{
    RECT rc = R4(l, t, r, b);
    InvalidateRect(h, &rc, FALSE);
}

static void SkinBtnKind(HWND b, int kind)
{
    if (b) SetPropW(b, L"CgBtnKind", (HANDLE)(INT_PTR)(kind + 1));   /* +1：0 也可能是有效类型，不能拿 NULL 当"未设置" */
}

/* 各窗口自己的装饰（页签条、状态卡等）在面板之后画 */
typedef void (*SkinDeco)(HWND h, HDC dc, int W, int H);

static void SkinShellPaint(HWND h, HDC dc, int icon, const wchar_t* title, SkinDeco deco)
{
    RECT rc;
    GetClientRect(h, &rc);
    int W = rc.right, H = rc.bottom;

    SkinGradRect(dc, R4(0, 0, W, H), RGB(228, 241, 253), RGB(252, 254, 255));
    SkinTitleBar(dc, R4(0, 0, W, S(SK_TITLE_H)), icon, title, g_fBold,
                 SkinGetCloseHot(h), S(10));
    SkinPanel(dc, R4(S(14), S(66), W - S(14), H - S(14)), S(10));

    if (deco) deco(h, dc, W, H);
}

static bool SkinCloseHit(int x, int y, int W)
{
    RECT cr = R4(W - S(40), S(15), W - S(16), S(39));
    return (x >= cr.left && x <= cr.right && y >= cr.top && y <= cr.bottom);
}

static void SkinTrackClose(HWND h, int x, int y)
{
    RECT rc;
    GetClientRect(h, &rc);
    bool hot = SkinCloseHit(x, y, rc.right);
    if (hot != SkinGetCloseHot(h))
    {
        SkinSetCloseHot(h, hot);
        InvalR(h, rc.right - S(44), S(11), rc.right - S(12), S(43));
    }
}

/* 通用外壳消息。返回 true 表示这条消息已经处理完，调用方直接返回 *res。 */
static bool SkinShellMsg(HWND h, UINT msg, WPARAM wp, LPARAM lp, LRESULT* res,
                         int icon, const wchar_t* title, SkinDeco deco)
{
    *res = 0;
    switch (msg)
    {
    case WM_ERASEBKGND:
        return true;

    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc0 = BeginPaint(h, &ps);
        HDC dc = SkinPaintBegin(h);
        SkinShellPaint(h, dc, icon, title, deco);
        SkinPaintEndTo(h, dc0);          /* 走 BeginPaint 的裁剪区，子窗口不会被盖住 */
        EndPaint(h, &ps);
        return true;
    }

    case WM_NCHITTEST:
    {
        POINT p;
        p.x = (short)LOWORD(lp);
        p.y = (short)HIWORD(lp);
        ScreenToClient(h, &p);
        RECT rc;
        GetClientRect(h, &rc);
        if (p.y < S(SK_TITLE_H) && !SkinCloseHit(p.x, p.y, rc.right))
            *res = HTCAPTION;
        else
            *res = HTCLIENT;
        return true;
    }

    case WM_NCLBUTTONDBLCLK:
        return true;                     /* 双击标题条不最大化 */

    case WM_MOUSEMOVE:
        SkinTrackClose(h, (short)LOWORD(lp), (short)HIWORD(lp));
        if (!GetPropW(h, L"CgTrack"))
        {
            SetPropW(h, L"CgTrack", (HANDLE)1);
            TRACKMOUSEEVENT t;
            t.cbSize = sizeof(t);
            t.dwFlags = TME_LEAVE;
            t.hwndTrack = h;
            t.dwHoverTime = 0;
            TrackMouseEvent(&t);
        }
        return true;

    case WM_MOUSELEAVE:
        RemovePropW(h, L"CgTrack");
        if (SkinGetCloseHot(h))
        {
            SkinSetCloseHot(h, false);
            InvalidateRect(h, NULL, FALSE);
        }
        return true;

    case WM_LBUTTONDOWN:
    {
        RECT rc;
        GetClientRect(h, &rc);
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        if (SkinCloseHit(x, y, rc.right))
        {
            PostMessageW(h, WM_CLOSE, 0, 0);
            return true;
        }
        return false;                    /* 页签点击留给各窗口自己判断 */
    }

    case WM_KEYDOWN:
        if (wp == VK_ESCAPE)
        {
            PostMessageW(h, WM_CLOSE, 0, 0);
            return true;
        }
        if (wp == VK_RETURN)
        {
            HWND b = (HWND)GetPropW(h, L"CgDefBtn");
            if (b && IsWindow(b))
            {
                SendMessageW(b, BM_CLICK, 0, 0);
                return true;
            }
        }
        return false;

    case WM_DRAWITEM:
    {
        LPDRAWITEMSTRUCT dis = (LPDRAWITEMSTRUCT)lp;
        if (!dis || dis->CtlType != ODT_BUTTON) return false;
        INT_PTR kv = (INT_PTR)GetPropW(dis->hwndItem, L"CgBtnKind");
        int kind = (kv > 0) ? (int)(kv - 1) : SKIN_BTN_SECONDARY;   /* 未登记的按钮一律次要样式 */
        int st = SKIN_ST_NORMAL;
        if (dis->itemState & ODS_DISABLED) st = SKIN_ST_DISABLED;
        else if (dis->itemState & ODS_SELECTED) st = SKIN_ST_DOWN;
        else if (GetPropW(dis->hwndItem, L"CgHot")) st = SKIN_ST_HOT;
        wchar_t txt[256];
        txt[0] = 0;
        GetWindowTextW(dis->hwndItem, txt, 255);
        SkinButton(dis->hDC, dis->rcItem, txt, kind, st, g_fUI, S(7));
        return true;
    }

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    {
        HDC dc = (HDC)wp;
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(51, 71, 91));
        static HBRUSH wb = NULL;
        if (!wb) wb = CreateSolidBrush(RGB(255, 255, 255));
        /* 8.2.2：画在浅蓝状态卡上的文字（CgOnCard=1）底色要跟卡片一致，
           否则每行都会是一块白条，卡片看起来像被切成几段 */
        static HBRUSH cb = NULL;
        if (!cb) cb = CreateSolidBrush(RGB(240, 247, 255));
        if (GetPropW((HWND)lp, L"CgOnCard")) { *res = (LRESULT)cb; return true; }
        *res = (LRESULT)wb;
        return true;
    }

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
    {
        HDC dc = (HDC)wp;
        SetBkColor(dc, RGB(255, 255, 255));
        SetTextColor(dc, RGB(31, 42, 58));
        static HBRUSH eb = NULL;
        if (!eb) eb = CreateSolidBrush(RGB(255, 255, 255));
        *res = (LRESULT)eb;
        return true;
    }

    case WM_DESTROY:
        SkinPaintFree(h);
        return false;
    }
    return false;
}

/* 列表表头自绘：NM_CUSTOMDRAW 的通用转发 */
static LRESULT SkinListCustomDraw(LPARAM lp)
{
    LPNMLVCUSTOMDRAW cd = (LPNMLVCUSTOMDRAW)lp;
    if (!cd) return CDRF_DODEFAULT;
    if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    if (SkinListHeaderDraw(cd)) return CDRF_SKIPDEFAULT;
    return CDRF_DODEFAULT;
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

/* 8.2.0：模态嵌套上限。工程里确实有合法的两层（引擎管理 → 安装进度），
   所以不能一刀切成"只许一层"；但历史上有过重复触发叠出三四层、
   关窗顺序一反就卡死的情况。这里限深 3 层，超了直接拒绝并关掉新窗口。 */
/* 注意：不能加 volatile —— GCC 3.4 的 Interlocked* 原型只吃 LONG*（同 rtprotect.cpp） */
static LONG s_modalDepth = 0;

struct ModalGuard
{
    bool ok;
    ModalGuard()
    {
        ok = (InterlockedIncrement(&s_modalDepth) <= 3);
        if (!ok) InterlockedDecrement(&s_modalDepth);
    }
    ~ModalGuard() { if (ok) InterlockedDecrement(&s_modalDepth); }
};

static void RunModal(HWND hDlg, HWND owner)
{
    ModalGuard guard;
    if (!guard.ok)
    {
        /* 已经有一层模态在跑：不要再开第二个消息循环 */
        DestroyWindow(hDlg);
        return;
    }
    EnableWindow(owner, FALSE);
    /* 8.2.5：模态窗口要自己抢到前台与激活。以前只 ShowWindow + SetFocus，
       进程前台权还在主窗体身上，弹窗只是"画在前面"，键盘和第一次点击
       都还给主窗体 —— 用户看到的就是"弹出设置后主窗体还是焦点"。 */
    SetForegroundWindow(hDlg);
    SetActiveWindow(hDlg);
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

/* 供其它模块查询：当前是否已有模态窗口在跑（升级窗/扫描窗据此避免抢焦点与叠加弹框） */
bool AnyModalActive()
{
    return s_modalDepth > 0;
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
    IDS_OK, IDS_CANCEL,
    /* 7.0 引擎页 */
    IDS_ENG_LIST = 4300, IDS_ENG_INSTALL, IDS_ENG_OPENPKG, IDS_ENG_REFRESH,
    IDS_ENG_CHECK, IDS_ENG_HIST, IDS_ENG_L1, IDS_ENG_L2, IDS_ENG_L3, IDS_ENG_WARN, IDS_ENG_HINT
};

struct SetUi {
    HWND dir, clamscan, freshclam, db, conf, quar, logdir;
    HWND chkRec, chkHeur, chkPua, maxsize, excl, exclFile;
    HWND exList, exAdd, exDel, exClr;
    HWND action, chkUpd, chkTray, chkSched, schedTime, schedMode, lang, autoStart;
    HWND memSched, memMin, memCpu, memL1, memL2, memL3, memL4;
    HWND rtEnable, rtDirs, rtAction, rtDevice, rtArchive;
    HWND tab;
    /* 7.0 引擎页 */
    HWND engList, engInstall, engOpenPkg, engRefresh, engCheck, engHist;
    HWND engL1, engL2, engL3, engWarn, engHint;
};
static SetUi* g_su = NULL;

/* ---- 选项设置只放配置，5 个页签：0=程序与目录 1=扫描设置 2=自动化 3=实时防护 4=排除文件
       7.2：引擎安装/切换/备份/历史已拆到独立「引擎管理器」窗口 ---- */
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

/* 8.2.5：设置窗句柄，供切页后统一请子控件重画用 */
static HWND g_setWnd = NULL;
static HWND g_confWnd = NULL;
static HWND g_mgrWnd = NULL;

/* 切页后把整页子控件真正重画一遍。
   ShowWindow + InvalidateRect 只是"挂个待重画"，碰上父窗口的贴图正好排在
   这条 WM_PAINT 前面，子控件就被白底盖住，要等鼠标移进去才现出来。
   RDW_ALLCHILDREN | RDW_UPDATENOW 是同步把每个子窗口都画掉，不再留给消息队列。 */
static void PageRepaintAll(HWND h)
{
    if (!h || !IsWindow(h)) return;
    RedrawWindow(h, NULL, NULL,
                 RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

static void SettingsShowPage(int page)
{
    if (page < 0 || page >= SET_PAGES) return;
    g_pgCur = page;
    for (int p = 0; p < SET_PAGES; p++)
    {
        BOOL show = (p == page);
        for (size_t i = 0; i < g_pgCtl[p].size(); i++)
        {
            ShowWindow(g_pgCtl[p][i], show ? SW_SHOW : SW_HIDE);
            /* 刚亮出来的控件先请它重画一遍：只 ShowWindow 的话，输入框/列表框
               偶尔会等鼠标移进去才现出来（父窗口的贴图盖过一次，它自己没人叫重绘） */
            if (show) InvalidateRect(g_pgCtl[p][i], NULL, TRUE);
        }
    }
    /* 8.2.5：排除文件页的列表框压到最上层。
       这一页开头有个"分组框"（实为铺白底的 STATIC），它比列表框先建、却排在
       z 序前面，某些机器上会整块盖住列表框，看上去就是"这一页只有一个空白框"。 */
    if (page == 4 && g_setWnd)
    {
        HWND lb = GetDlgItem(g_setWnd, IDS_EXLIST);
        if (lb) SetWindowPos(lb, HWND_TOP, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    PageRepaintAll(g_setWnd);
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

/* ==================================================================
   7.0 引擎页：在用引擎状态 / 包列表 / 安装切换进度
   ================================================================== */
static std::vector<EnginePkg> g_engPkgs;
static EngineSwitchResult*    g_engRes = NULL;
static HWND g_engBar = NULL, g_engLbl = NULL;

static void LvSetText(HWND lv, int row, int col, const std::wstring& s)
{
    LVITEMW it;
    ZeroMemory(&it, sizeof(it));
    it.iSubItem = col;
    it.pszText = (LPWSTR)s.c_str();
    SendMessageW(lv, LVM_SETITEMTEXTW, (WPARAM)row, (LPARAM)&it);
}

static bool EngIsCurrent(const EnginePkg& p)
{
    return !g_eng.ver.empty() && p.ver == g_eng.ver && p.arch == g_eng.arch;
}

static void LvSelectRow(HWND lv, int row)
{
    LVITEMW it;
    ZeroMemory(&it, sizeof(it));
    it.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
    it.state = LVIS_SELECTED | LVIS_FOCUSED;
    SendMessageW(lv, LVM_SETITEMSTATE, (WPARAM)row, (LPARAM)&it);
    SendMessageW(lv, LVM_ENSUREVISIBLE, (WPARAM)row, FALSE);
}

static void EngReloadList(HWND lv)
{
    if (!lv) return;
    SendMessageW(lv, LVM_DELETEALLITEMS, 0, 0);
    g_engPkgs = EngineListPackages();
    for (size_t i = 0; i < g_engPkgs.size(); i++)
    {
        const EnginePkg& p = g_engPkgs[i];
        std::wstring st = p.note;
        if (EngIsCurrent(p)) st = LS(L"当前使用", L"in use");
        LVITEMW it;
        ZeroMemory(&it, sizeof(it));
        it.mask = LVIF_TEXT;
        it.iItem = (int)i;
        it.iSubItem = 0;
        it.pszText = (LPWSTR)p.ver.c_str();
        int row = (int)SendMessageW(lv, LVM_INSERTITEMW, 0, (LPARAM)&it);
        if (row < 0) continue;
        LvSetText(lv, row, 1, p.arch);
        LvSetText(lv, row, 2, p.line);
        LvSetText(lv, row, 3, HumanSize(p.size));
        LvSetText(lv, row, 4, st);
    }
}

static void EngFillState(SetUi* u)
{
    /* 7.2：状态卡搬到引擎管理器（EngFillMgr），设置窗里不再有引擎页 */
    (void)u;
}

/* 按在用引擎的能力置灰：低版本不支持的功能点直接不给点，
   避免"界面能点、一用就 Unknown option 退出" */
static void EngApplyGate(SetUi* u)
{
    if (!u) return;
    if (u->rtArchive)
    {
        BOOL ok = EngineSupports(L"ScanArchive") ? TRUE : FALSE;
        EnableWindow(u->rtArchive, ok);
        if (!ok) SendMessageW(u->rtArchive, BM_SETCHECK, BST_UNCHECKED, 0);
    }
}

/* ==================================================================
   7.2 引擎管理器：从「选项设置」里独立出来，三个子页
        0 = 引擎包   1 = 备份   2 = 历史
   ================================================================== */
#define IDG_BASE 4400
enum {
    IDG_TAB = IDG_BASE, IDG_L1, IDG_L2, IDG_L3, IDG_CHECK, IDG_WARN, IDG_HINT, IDG_INFO, IDG_CLOSE,
    IDG_PKG_LIST = IDG_BASE + 20, IDG_PKG_INSTALL, IDG_PKG_OPEN, IDG_PKG_RESCAN, IDG_PKG_NOTE,
    IDG_BAK_LIST = IDG_BASE + 40, IDG_BAK_ROLLBACK, IDG_BAK_DEL, IDG_BAK_CLEAN,
    IDG_BAK_OPEN, IDG_BAK_KEEP, IDG_BAK_NOTE,
    IDG_HIS_LIST = IDG_BASE + 60, IDG_HIS_ROLLBACK, IDG_HIS_REFRESH, IDG_HIS_OPEN,
    IDG_MINFO = IDG_BASE + 80
};

#define MGR_PAGES 3
static HWND g_mgr = NULL;
static HWND g_mgrL1 = NULL, g_mgrL2 = NULL, g_mgrL3 = NULL, g_mgrWarn = NULL, g_mgrHint = NULL;
static HWND g_mgrInfo = NULL;
static HWND g_mgrPkgList = NULL, g_mgrBakList = NULL, g_mgrHistList = NULL;
static HWND g_mgrKeep = NULL;
static std::vector<HWND> g_mgrPg[MGR_PAGES];
static int  g_mgrPgCur = 0;
static std::vector<EngineBackupInfo> g_bakInfos;

static HWND MgrCtl(int page, HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style,
                   int x, int y, int w, int h, int id, HFONT font)
{
    HWND c = DlgCtl(parent, cls, text, style, x, y, w, h, id, font);
    if (page >= 0 && page < MGR_PAGES)
    {
        g_mgrPg[page].push_back(c);
        if (page != g_mgrPgCur) ShowWindow(c, SW_HIDE);
    }
    return c;
}

static void MgrShowPage(int page)
{
    if (page < 0 || page >= MGR_PAGES) return;
    g_mgrPgCur = page;
    for (int p = 0; p < MGR_PAGES; p++)
    {
        BOOL show = (p == page) ? TRUE : FALSE;
        for (size_t i = 0; i < g_mgrPg[p].size(); i++)
        {
            ShowWindow(g_mgrPg[p][i], show ? SW_SHOW : SW_HIDE);
            if (show) InvalidateRect(g_mgrPg[p][i], NULL, TRUE);
        }
    }
    PageRepaintAll(g_mgrWnd);
}

/* 顶部状态卡：只读缓存，不启动任何进程，打开窗口是即时的 */
static std::wstring BakStampText(const std::wstring& s)
{
    /* 20261214-115147 -> 2026-12-14 11:51:47 */
    if (s.size() != 15 || s[8] != L'-') return s;
    return s.substr(0, 4) + L"-" + s.substr(4, 2) + L"-" + s.substr(6, 2) + L" " +
           s.substr(9, 2) + L":" + s.substr(11, 2) + L":" + s.substr(13, 2);
}

static void EngFillMgr()
{
    if (!g_mgr) return;

    std::wstring v = g_eng.ver.empty() ? LS(L"未知（还没探测到）", L"unknown") : g_eng.ver;
    std::wstring a = g_eng.arch.empty() ? LocalArch() : g_eng.arch;
    std::wstring where = EngineInUseDir() ? L"engine\\" : LS(L"外部路径", L"external path");
    std::wstring l1 = LS(L"当前引擎：", L"Engine: ") + v + L"  ·  " + a + L"  ·  " + where;
    if (!g_eng.pkg.empty()) l1 += L"  ·  " + g_eng.pkg;
    SetTxt(g_mgrL1, l1);

    std::wstring lib = g_eng.sigs.empty() ? LS(L"未探测", L"unknown") : g_eng.sigs;
    if (!g_eng.sigDate.empty()) lib += L"  ·  " + g_eng.sigDate;
    if (!g_eng.known.empty())
        lib += L"  ·  " + std::wstring(LS(L"特征 ", L"sigs ")) + FormatThousands(_wtoi(g_eng.known.c_str()));
    SetTxt(g_mgrL2, LS(L"病毒库：", L"Database: ") + lib);

    std::vector<EngineBackupInfo> bk = EngineBackupList();
    unsigned __int64 bsz = 0;
    for (size_t i = 0; i < bk.size(); i++) bsz += bk[i].size;
    std::wstring l3 = (bk.empty() ? LS(L"暂无备份", L"no backup yet")
                                  : (LS(L"备份 ", L"Backups ") + WInt((int)bk.size()) + LS(L" 份 · ", L" · ") + HumanSize(bsz)));
    l3 += LS(L"      安装时间：", L"      Installed: ") +
          (g_eng.installedAt.empty() ? std::wstring(L"-") : g_eng.installedAt);
    SetTxt(g_mgrL3, l3);

    std::wstring warn;
    if (EngineInterrupted())
        warn += LS(L"！上次切换未完成（进程被中断），engine\\ 可能不完整，请重新安装或回退  ",
                   L"! previous switch was interrupted, engine\\ may be incomplete — reinstall or roll back  ");
    std::wstring noCap = EngineCapList(true);
    if (!noCap.empty())
        warn += LS(L"！引擎 ", L"! engine ") + g_eng.ver + LS(L" 不支持：", L" lacks: ") + noCap +
                 LS(L"（相关开关已置灰）", L" (greyed out)");
    SetTxt(g_mgrWarn, warn);

    std::wstring hint = EngineUpdateCacheRead();
    if (hint.empty())
        hint = LS(L"包来源：engine-packages\\ —— 官网下载 clamav-<版本>.win.<架构>.zip 放进去即可",
                  L"Packages: engine-packages\\ — drop clamav-<ver>.win.<arch>.zip there");
    SetTxt(g_mgrHint, hint);

    if (g_mgrInfo)
    {
        int n = (int)g_engPkgs.size(), usable = 0;
        for (size_t i = 0; i < g_engPkgs.size(); i++) if (g_engPkgs[i].usable) usable++;
        SetTxt(g_mgrInfo, LS(L"引擎目录：", L"Engine folder: ") + EngineDirPath() +
               L"     " + LS(L"包 ", L"packages ") + WInt(n) + L" / " +
               LS(L"可用 ", L"usable ") + WInt(usable) + L" (" + LocalArch() + L")");
    }
}

static void EngReloadBakList()
{
    if (!g_mgrBakList) return;
    SendMessageW(g_mgrBakList, LVM_DELETEALLITEMS, 0, 0);
    g_bakInfos = EngineBackupList();
    for (size_t i = 0; i < g_bakInfos.size(); i++)
    {
        const EngineBackupInfo& b = g_bakInfos[i];
        LVITEMW it;
        ZeroMemory(&it, sizeof(it));
        it.mask = LVIF_TEXT;
        it.iItem = (int)i;
        it.iSubItem = 0;
        it.pszText = (LPWSTR)b.name.c_str();
        int row = (int)SendMessageW(g_mgrBakList, LVM_INSERTITEMW, 0, (LPARAM)&it);
        if (row < 0) continue;
        LvSetText(g_mgrBakList, row, 1, b.ver);
        LvSetText(g_mgrBakList, row, 2, b.arch);
        LvSetText(g_mgrBakList, row, 3, BakStampText(b.stamp));
        LvSetText(g_mgrBakList, row, 4, HumanSize(b.size));
        std::wstring st;
        if (b.ver == g_eng.ver && b.arch == g_eng.arch) st = LS(L"与当前引擎同版本", L"same version as current");
        else if (b.arch != LocalArch()) st = LS(L"架构不适用", L"wrong architecture");
        else st = LS(L"可回退", L"rollback ready");
        LvSetText(g_mgrBakList, row, 5, st);
    }
    if (!g_bakInfos.empty()) LvSelectRow(g_mgrBakList, 0);
}

static void EngFillMgr();
static void EngReloadBakList();
static void HistReload();

/* 8.2.2：进度条不再用 msctls_progress32（系统主题下改不了颜色，和蓝皮肤打架），
   改成外壳自绘一条；g_engPct 是唯一的状态源 */
static int g_engPct = 0;

static void EngProgDeco(HWND h, HDC dc, int W, int H)
{
    (void)h; (void)W; (void)H;
    RECT r = R4(S(20), S(50), S(460), S(68));
    SkinRoundBox(dc, r, S(6), RGB(232, 242, 252), RGB(214, 229, 245));
    int inner = r.right - r.left - S(4);
    int w = inner * (g_engPct < 0 ? 0 : (g_engPct > 100 ? 100 : g_engPct)) / 100;
    if (g_engPct > 0 && w < S(10)) w = S(10);
    if (w > 0)
    {
        RECT f = R4(r.left + S(2), r.top + S(2), r.left + S(2) + w, r.bottom - S(2));
        SkinRoundBox(dc, f, S(4), RGB(34, 100, 176), RGB(34, 100, 176));
    }

    wchar_t pb[16];
    wsprintfW(pb, L"%d%%", g_engPct < 0 ? 0 : (g_engPct > 100 ? 100 : g_engPct));
    SetBkMode(dc, TRANSPARENT);
    RECT tr = R4(r.left, r.top, r.right - S(10), r.bottom);
    SetTextColor(dc, (w > inner - S(46)) ? RGB(255, 255, 255) : RGB(107, 127, 148));
    DrawTextW(dc, pb, -1, &tr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
}

static LRESULT CALLBACK EngProgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    LRESULT skr;
    if (SkinShellMsg(h, msg, wp, lp, &skr, SKIN_IC_SWAP,
                     LS(L"切换引擎", L"Switch engine"), EngProgDeco))
        return skr;

    switch (msg)
    {
    case WM_CREATE:
        g_engLbl = DlgCtl(h, L"STATIC", LS(L"准备…", L"Preparing..."), SS_LEFT | SS_NOPREFIX,
                          20, 6, 440, 40, -1, g_fUI);
        g_engBar = NULL;
        DlgCtl(h, L"STATIC", LS(L"切换前会先停止扫描与实时防护；校验不通过会自动回滚到原引擎。",
                               L"Scan and real-time protection are stopped first; on failure it rolls back."),
               SS_LEFT, 20, 74, 440, 20, -1, g_fUI);
        return 0;

    case WM_APP_ENGPROG:
    {
        std::wstring* s = (std::wstring*)lp;
        if (s)
        {
            SetWindowTextW(g_engLbl, s->c_str());
            delete s;
        }
        g_engPct = (int)wp;
        InvalR(h, S(16), S(46), S(464), S(72));
        return 0;
    }

    case WM_APP_ENGDONE:
        g_engRes = (EngineSwitchResult*)lp;
        DestroyWindow(h);
        return 0;

    case WM_CLOSE:
        return 0;   /* 切换过程中不允许关窗，避免"以为取消了其实还在写文件" */
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* mode 0 = 从 engine-packages 的 zip 装；mode 1 = 从 engine-backups 的目录回退 */
static void EngRunSwitch(HWND h, int mode, const std::wstring& pathOrDir, const std::wstring& label)
{
    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_DROPSHADOW;
    wc.lpfnWndProc = EngProgProc;
    wc.hInstance = g_hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"ClamAVGuardEngProg";
    RegisterClassExW(&wc);

    g_engRes = NULL;
    g_engBar = NULL;
    g_engLbl = NULL;
    g_engPct = 0;
    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"ClamAVGuardEngProg",
        (mode == 1) ? LS(L"回退引擎", L"Roll back engine") : LS(L"切换引擎", L"Switch engine"),
        WS_POPUP | WS_CLIPCHILDREN, 0, 0, S(480), S(170), h, NULL, g_hInst, NULL);
    if (!dlg) return;
    CenterDialog(dlg, h, 480, 170);
    SkinRoundWindow(dlg, S(480), S(170), S(10));
    ShowWindow(dlg, SW_SHOW);

    if (mode == 1) EngineRollbackAsync(dlg, pathOrDir, label);
    else           EngineInstallAsync(dlg, pathOrDir, label);
    RunModal(dlg, h);

    if (g_engRes)
    {
        EngineSwitchResult* r = g_engRes;
        g_engRes = NULL;
        bool rollback = (r->action == L"回退");
        if (r->ok)
        {
            EngineApplySwitchResult(*r);
            LogLine(LSW(L"[引擎] 已切换到 ", L"[ENGINE] switched to ") + r->ver + L" (" + r->arch +
                    LSW(L")，包 ", L"), package ") + r->pkg + LSW(L"，耗时 ", L", cost ") + r->cost);
            std::wstring body = (rollback ? LS(L"引擎已回退到 ", L"Engine rolled back to ")
                                          : LS(L"引擎已切换到 ", L"Engine switched to ")) +
                                r->ver + L" (" + r->arch + L")\r\n" +
                                LS(L"病毒库：", L"Database: ") + r->sigs +
                                (r->sigDate.empty() ? std::wstring() : L" · " + r->sigDate) + L"\r\n" +
                                LS(L"耗时：", L"Cost: ") + r->cost;
            ShowNotice(h, rollback ? LS(L"引擎回退完成", L"Engine rolled back")
                                   : LS(L"引擎切换完成", L"Engine switched"), body, false);
            RtRestartAsync();
            RefreshVersionInfoAsync();
        }
        else
        {
            EngineHistoryAppend(r->action.empty() ? LS(L"切换", L"switch") : r->action, r->fromVer,
                                std::wstring(), label, r->cost,
                                LS(L"失败", L"failed"), r->msg);
            LogLine(LSW(L"[引擎] 切换失败：", L"[ENGINE] switch failed: ") + r->msg);
            MessageBoxW(h, r->msg.c_str(), rollback ? LS(L"引擎回退失败", L"Rollback failed")
                                                    : LS(L"引擎切换失败", L"Engine switch failed"), MB_ICONERROR);
        }
        delete r;
    }

    /* 切换/回退结束后刷新引擎管理器的三张表 */
    if (g_mgr && IsWindow(g_mgr))
    {
        EngReloadList(g_mgrPkgList);
        EngReloadBakList();
        HistReload();
        EngFillMgr();
    }
    /* 设置窗若开着，按新引擎能力重新置灰一遍 */
    {
        HWND s = FindWindowW(L"ClamAVGuardSettings", NULL);
        if (s) PostMessageW(s, WM_APP_ENGCHK, 0, 0);
    }
}

static void EngDoInstall(HWND h, const EnginePkg& pkg)
{
    EngRunSwitch(h, 0, JoinPath(EnginePkgDirPath(), pkg.file), pkg.file);
}

/* ==================================================================
   7.1 引擎切换历史：表格 + 回退
   ================================================================== */
#define IDH_BASE 4350
enum { IDH_LIST = IDH_BASE, IDH_ROLLBACK, IDH_OPENBAK, IDH_REFRESH, IDH_CLOSE, IDH_INFO, IDH_HINT };

static HWND g_histList = NULL;
static HWND g_histInfo = NULL;

/* 历史行取列，越界返回空串 */
static std::wstring HistCell(const std::vector<std::wstring>& row, int i)
{
    return (i >= 0 && i < (int)row.size()) ? row[i] : std::wstring();
}

static std::vector<std::vector<std::wstring> > g_histRows;

static void HistReload()
{
    if (!g_histList) return;
    SendMessageW(g_histList, LVM_DELETEALLITEMS, 0, 0);
    g_histRows = EngineHistoryRows();          /* 最新在最后一行 */
    for (size_t i = 0; i < g_histRows.size(); i++)
    {
        const std::vector<std::wstring>& r = g_histRows[i];
        LVITEMW it;
        ZeroMemory(&it, sizeof(it));
        it.mask = LVIF_TEXT;
        it.iItem = (int)i;
        it.iSubItem = 0;
        it.pszText = (LPWSTR)HistCell(r, 0).c_str();
        int row = (int)SendMessageW(g_histList, LVM_INSERTITEMW, 0, (LPARAM)&it);
        if (row < 0) continue;
        LvSetText(g_histList, row, 1, HistCell(r, 1));
        LvSetText(g_histList, row, 2, HistCell(r, 2));
        LvSetText(g_histList, row, 3, HistCell(r, 3));
        LvSetText(g_histList, row, 4, HistCell(r, 4));
        LvSetText(g_histList, row, 5, HistCell(r, 5));
        LvSetText(g_histList, row, 6, HistCell(r, 6));
        LvSetText(g_histList, row, 7, HistCell(r, 8));    /* 结果（跳过 sigs 列） */
        LvSetText(g_histList, row, 8, HistCell(r, 9));    /* 说明 */
    }
    /* 默认选中最后一条（最近一次） */
    if (!g_histRows.empty()) LvSelectRow(g_histList, (int)g_histRows.size() - 1);

    if (g_histInfo)
    {
        std::vector<std::wstring> bd = EngineBackupDirs();
        unsigned __int64 sz = 0;
        for (size_t i = 0; i < bd.size(); i++)
        {
            std::wstring d = JoinPath(EngineBackupDirPath(), bd[i]);
            WIN32_FIND_DATAW fd;
            HANDLE hf = FindFirstFileW(JoinPath(d, L"*").c_str(), &fd);
            if (hf == INVALID_HANDLE_VALUE) continue;
            do
            {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                sz += (unsigned __int64)fd.nFileSizeLow + ((unsigned __int64)fd.nFileSizeHigh << 32);
            } while (FindNextFileW(hf, &fd));
            FindClose(hf);
        }
        std::wstring s = LS(L"共 ", L"") + WInt((int)g_histRows.size()) + LS(L" 条记录；备份 ", L" records; backups ") +
                         WInt((int)bd.size()) + LS(L" 份，占用 ", L", ") + HumanSize(sz);
        SetWindowTextW(g_histInfo, s.c_str());
    }
}

/* ==================================================================
   7.2 引擎管理器窗口（替代 7.1 的「引擎」设置页 + 独立历史窗）
   ================================================================== */
static void MgrLayout(HWND h)
{
    int W = 820;

    /* ---- 顶部：在用引擎状态卡（框线由 MgrDeco 自绘，这里只要三行文字） ---- */
    g_mgrL1 = MgrCtl(-1, h, L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 30, 26, 600, 18, IDG_L1, g_fUI);
    g_mgrL2 = MgrCtl(-1, h, L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 30, 46, 600, 18, IDG_L2, g_fUI);
    g_mgrL3 = MgrCtl(-1, h, L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 30, 66, 600, 18, IDG_L3, g_fUI);
    MgrCtl(-1, h, L"BUTTON", LS(L"检查官方版本", L"Check official version"),
           WS_TABSTOP | BS_PUSHBUTTON, 642, 34, 150, 28, IDG_CHECK, g_fUI);
    g_mgrWarn = MgrCtl(-1, h, L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 16, 94, W - 32, 18, IDG_WARN, g_fUI);
    /* 卡片底色是浅蓝，这三行要跟着卡片走（CTLCOLORSTATIC 里按这个标记换刷子） */
    SetPropW(g_mgrL1, L"CgOnCard", (HANDLE)1);
    SetPropW(g_mgrL2, L"CgOnCard", (HANDLE)1);
    SetPropW(g_mgrL3, L"CgOnCard", (HANDLE)1);

    /* ---- 中部：三个子页（8.2.2：页签改为自绘，见 MgrDeco） ---- */
    int LW = W - 64;   /* 列表宽 756 */

    /* ---- 子页 0：引擎包 ---- */
    {
        int P = 0;
        g_mgrPkgList = MgrCtl(P, h, L"SysListView32", L"",
            WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            28, 148, LW, 246, IDG_PKG_LIST, g_fUI);
        struct { const wchar_t* t; int w; } cols[] = {
            { LS(L"版本", L"Version"),  100 },
            { LS(L"架构", L"Arch"),      64 },
            { LS(L"线路", L"Line"),      72 },
            { LS(L"大小", L"Size"),      84 },
            { LS(L"状态", L"Status"),   420 }
        };
        LVCOLUMNW lc;
        for (int c = 0; c < 5; c++)
        {
            ZeroMemory(&lc, sizeof(lc));
            lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            lc.pszText = (LPWSTR)cols[c].t;
            lc.cx = S(cols[c].w);
            lc.iSubItem = c;
            SendMessageW(g_mgrPkgList, LVM_INSERTCOLUMNW, (WPARAM)c, (LPARAM)&lc);
        }
        SendMessageW(g_mgrPkgList, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);

        MgrCtl(P, h, L"BUTTON", LS(L"安装并切换", L"Install & switch"),
               WS_TABSTOP | BS_DEFPUSHBUTTON, 28, 398, 150, 30, IDG_PKG_INSTALL, g_fUI);
        MgrCtl(P, h, L"BUTTON", LS(L"打开包目录", L"Open package folder"),
               WS_TABSTOP | BS_PUSHBUTTON, 186, 398, 140, 30, IDG_PKG_OPEN, g_fUI);
        MgrCtl(P, h, L"BUTTON", LS(L"重新扫描包", L"Rescan packages"),
               WS_TABSTOP | BS_PUSHBUTTON, 334, 398, 120, 30, IDG_PKG_RESCAN, g_fUI);
        MgrCtl(P, h, L"STATIC", LS(L"包名形如 clamav-1.5.5.win.x64.zip", L"Name pattern: clamav-1.5.5.win.x64.zip"),
               SS_LEFT | SS_NOPREFIX, 462, 404, 322, 20, IDG_PKG_NOTE, g_fUI);
    }

    /* ---- 子页 1：备份（可回退、可删、可按策略清理） ---- */
    {
        int P = 1;
        g_mgrBakList = MgrCtl(P, h, L"SysListView32", L"",
            WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            28, 148, LW, 220, IDG_BAK_LIST, g_fUI);
        struct { const wchar_t* t; int w; } cols[] = {
            { LS(L"备份目录", L"Backup folder"), 236 },
            { LS(L"版本", L"Version"),            76 },
            { LS(L"架构", L"Arch"),               60 },
            { LS(L"时间", L"Time"),              132 },
            { LS(L"大小", L"Size"),               92 },
            { LS(L"状态", L"Status"),            150 }
        };
        LVCOLUMNW lc;
        for (int c = 0; c < 6; c++)
        {
            ZeroMemory(&lc, sizeof(lc));
            lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            lc.pszText = (LPWSTR)cols[c].t;
            lc.cx = S(cols[c].w);
            lc.iSubItem = c;
            SendMessageW(g_mgrBakList, LVM_INSERTCOLUMNW, (WPARAM)c, (LPARAM)&lc);
        }
        SendMessageW(g_mgrBakList, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);

        MgrCtl(P, h, L"BUTTON", LS(L"回退到此备份", L"Roll back to this backup"),
               WS_TABSTOP | BS_DEFPUSHBUTTON, 28, 374, 150, 30, IDG_BAK_ROLLBACK, g_fUI);
        MgrCtl(P, h, L"BUTTON", LS(L"删除选中", L"Delete selected"),
               WS_TABSTOP | BS_PUSHBUTTON, 186, 374, 120, 30, IDG_BAK_DEL, g_fUI);
        MgrCtl(P, h, L"BUTTON", LS(L"打开备份目录", L"Open backup folder"),
               WS_TABSTOP | BS_PUSHBUTTON, 314, 374, 140, 30, IDG_BAK_OPEN, g_fUI);

        MgrCtl(P, h, L"STATIC", LS(L"保留最近", L"Keep last"), SS_LEFT, 28, 414, 64, 20, -1, g_fUI);
        g_mgrKeep = MgrCtl(P, h, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                           94, 408, 62, 200, IDG_BAK_KEEP, g_fUI);
        for (int k = 1; k <= 8; k++)
            SendMessageW(g_mgrKeep, CB_ADDSTRING, 0, (LPARAM)(WInt(k) + LS(L" 份", L"")).c_str());
        MgrCtl(P, h, L"BUTTON", LS(L"立即清理", L"Clean up now"),
               WS_TABSTOP | BS_PUSHBUTTON, 166, 408, 110, 28, IDG_BAK_CLEAN, g_fUI);
        MgrCtl(P, h, L"STATIC",
               LS(L"删除进回收站，可恢复；每次切换成功后自动按该数量清理。",
                  L"Deleted backups go to the Recycle Bin; pruned after every successful switch."),
               SS_LEFT | SS_NOPREFIX, 286, 414, 498, 20, IDG_BAK_NOTE, g_fUI);
    }

    /* ---- 子页 2：历史（表格 + 回退） ---- */
    {
        int P = 2;
        g_histList = MgrCtl(P, h, L"SysListView32", L"",
            WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            28, 148, LW, 210, IDG_HIS_LIST, g_fUI);
        g_mgrHistList = g_histList;
        struct { const wchar_t* t; int w; } cols[] = {
            { LS(L"时间", L"Time"),        132 },
            { LS(L"动作", L"Action"),       48 },
            { LS(L"从版本", L"From"),       64 },
            { LS(L"到版本", L"To"),         64 },
            { LS(L"架构", L"Arch"),         50 },
            { LS(L"包名", L"Package"),     150 },
            { LS(L"耗时", L"Cost"),         64 },
            { LS(L"结果", L"Result"),       46 },
            { LS(L"说明", L"Note"),        124 }
        };
        LVCOLUMNW lc;
        for (int c = 0; c < 9; c++)
        {
            ZeroMemory(&lc, sizeof(lc));
            lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            lc.pszText = (LPWSTR)cols[c].t;
            lc.cx = S(cols[c].w);
            lc.iSubItem = c;
            SendMessageW(g_histList, LVM_INSERTCOLUMNW, (WPARAM)c, (LPARAM)&lc);
        }
        SendMessageW(g_histList, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);

        MgrCtl(P, h, L"BUTTON", LS(L"回退到此版本", L"Roll back to this version"),
               WS_TABSTOP | BS_DEFPUSHBUTTON, 28, 364, 150, 30, IDG_HIS_ROLLBACK, g_fUI);
        MgrCtl(P, h, L"BUTTON", LS(L"刷新", L"Refresh"),
               WS_TABSTOP | BS_PUSHBUTTON, 186, 364, 100, 30, IDG_HIS_REFRESH, g_fUI);
        MgrCtl(P, h, L"BUTTON", LS(L"打开备份目录", L"Open backup folder"),
               WS_TABSTOP | BS_PUSHBUTTON, 294, 364, 140, 30, IDG_HIS_OPEN, g_fUI);
        g_histInfo = MgrCtl(P, h, L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 28, 402, 700, 20, IDG_INFO, g_fUI);
    }

    /* ---- 底部 ---- */
    g_mgrInfo = MgrCtl(-1, h, L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 16, 472, 640, 20, IDG_MINFO, g_fUI);
    MgrCtl(-1, h, L"BUTTON", LS(L"关闭", L"Close"),
           WS_TABSTOP | BS_PUSHBUTTON, W - 108, 468, 92, 30, IDG_CLOSE, g_fUI);
}

static int MgrSelRow(HWND lv)
{
    return (int)SendMessageW(lv, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
}

/* 引擎管理器：状态卡 + 三页签全部自绘 */
static void MgrDeco(HWND h, HDC dc, int W, int H)
{
    (void)h; (void)H;
    RECT card = R4(S(16), S(74), W - S(16), S(158));
    SkinRoundBox(dc, card, S(8), RGB(240, 247, 255), RGB(214, 229, 245));

    HGDIOBJ of = SelectObject(dc, g_fBold);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(34, 100, 176));
    RECT tr = R4(S(30), S(76), S(300), S(92));
    DrawTextW(dc, LS(L"在用引擎", L"Engine in use"), -1, &tr,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, of);

    const wchar_t* tabs[MGR_PAGES];
    tabs[0] = LS(L"引擎包", L"Packages");
    tabs[1] = LS(L"备份", L"Backups");
    tabs[2] = LS(L"历史", L"History");
    SkinTabStrip(dc, S(32), S(176), S(38), tabs, MGR_PAGES, g_mgrPgCur, g_fUI);
}

static LRESULT CALLBACK MgrProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    LRESULT skr;
    if (SkinShellMsg(h, msg, wp, lp, &skr, SKIN_IC_ENGINE,
                     LS(L"引擎管理器", L"Engine manager"), MgrDeco))
        return skr;

    switch (msg)
    {
    case WM_CREATE:
    {
        g_mgr = h;
        g_mgrWnd = h;
        for (int p = 0; p < MGR_PAGES; p++) g_mgrPg[p].clear();
        g_mgrPgCur = 0;
        g_mgrL1 = g_mgrL2 = g_mgrL3 = g_mgrWarn = g_mgrInfo = NULL;
        g_mgrPkgList = g_mgrBakList = g_histList = NULL;
        g_mgrKeep = NULL;
        g_histInfo = NULL;

        MgrLayout(h);

        SendMessageW(g_mgrKeep, CB_SETCURSEL, 2, 0);      /* 默认保留 3 份 */
        EngReloadList(g_mgrPkgList);
        EngReloadBakList();
        HistReload();
        EngFillMgr();
        MgrShowPage(0);

        /* 自动化测试用：CLAMV_PKG_SEL=行号，预选一个包（跨进程没法安全发 LVM_SETITEMSTATE） */
        {
            wchar_t sb[16];
            DWORD n = GetEnvironmentVariableW(L"CLAMV_PKG_SEL", sb, 16);
            if (n > 0 && n < 16)
            {
                int r = (int)wcstol(sb, NULL, 10);
                if (r >= 0 && r < (int)g_engPkgs.size()) LvSelectRow(g_mgrPkgList, r);
            }
        }

        /* 截图/调试：CLAMV_MGR_PAGE=0..2 */
        {
            wchar_t pgb[16];
            DWORD n = GetEnvironmentVariableW(L"CLAMV_MGR_PAGE", pgb, 16);
            if (n > 0 && n < 16)
            {
                int pg = (int)wcstol(pgb, NULL, 10);
                if (pg >= 0 && pg < MGR_PAGES)
                    MgrShowPage(pg);
            }
        }
        /* 列表统一成白底浅蓝表头 */
        SkinStyleList(g_mgrPkgList);
        SkinStyleList(g_mgrBakList);
        SkinStyleList(g_histList);
        SkinBtnKind(GetDlgItem(h, IDG_PKG_INSTALL), SKIN_BTN_PRIMARY);
        SkinBtnKind(GetDlgItem(h, IDG_BAK_ROLLBACK), SKIN_BTN_PRIMARY);
        SkinBtnKind(GetDlgItem(h, IDG_HIS_ROLLBACK), SKIN_BTN_PRIMARY);
        SkinBtnKind(GetDlgItem(h, IDG_BAK_DEL), SKIN_BTN_DANGER);
        SetPropW(h, L"CgDefBtn", (HANDLE)GetDlgItem(h, IDG_PKG_INSTALL));
        return 0;
    }

    case WM_NOTIFY:
    {
        LPNMHDR nh = (LPNMHDR)lp;
        if (nh && nh->code == NM_CUSTOMDRAW)
        {
            /* 表头也会发 NM_CUSTOMDRAW（hwndFrom = 表头，父 = 列表），
               只接管表头那一条，列表本体的绘制仍交给系统 */
            HWND par = GetParent(nh->hwndFrom);
            wchar_t pc[40];
            pc[0] = 0;
            if (par) GetClassNameW(par, pc, 40);
            if (lstrcmpiW(pc, L"SysListView32") == 0)
                return SkinListCustomDraw(lp);
        }
        break;
    }

    case WM_LBUTTONDOWN:
    {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        const wchar_t* tabs[MGR_PAGES];
        tabs[0] = LS(L"引擎包", L"Packages");
        tabs[1] = LS(L"备份", L"Backups");
        tabs[2] = LS(L"历史", L"History");
        int hit = SkinTabHit(S(32), S(176), S(38), tabs, MGR_PAGES, g_fUI, x, y);
        if (hit >= 0)
        {
            MgrShowPage(hit);
            InvalR(h, S(24), S(168), S(560), S(218));
        }
        return 0;
    }

    case WM_COMMAND:
    {
        int id = LOWORD(wp);

        if (id == IDG_CLOSE) { DestroyWindow(h); return 0; }

        if (id == IDG_CHECK)
        {
            EnableWindow(GetDlgItem(h, IDG_CHECK), FALSE);
            SetTxt(GetDlgItem(h, IDG_CHECK), LS(L"检查中…", L"Checking..."));
            EngineOfficialCheckAsync(h);
            return 0;
        }

        /* ---------- 引擎包 ---------- */
        if (id == IDG_PKG_OPEN)
        {
            EnsureDirW(EnginePkgDirPath());
            ShellExecuteW(h, L"open", EnginePkgDirPath().c_str(), NULL, NULL, SW_SHOWNORMAL);
            return 0;
        }
        if (id == IDG_PKG_RESCAN)
        {
            EngReloadList(g_mgrPkgList);
            EngFillMgr();
            return 0;
        }
        if (id == IDG_PKG_INSTALL)
        {
            int sel = MgrSelRow(g_mgrPkgList);
            if (sel < 0 || sel >= (int)g_engPkgs.size())
            {
                MessageBoxW(h, LS(L"请先在列表里选中一个引擎包。", L"Select a package first."),
                            APP_NAME, MB_ICONINFORMATION);
                return 0;
            }
            EnginePkg pkg = g_engPkgs[sel];
            if (EngIsCurrent(pkg))
            {
                MessageBoxW(h, LS(L"这个包就是当前在用的引擎，不需要重复安装。",
                                  L"This package is already the engine in use."),
                            APP_NAME, MB_ICONINFORMATION);
                return 0;
            }
            if (!pkg.usable)
            {
                MessageBoxW(h, (LS(L"这个包不能装在这台机器上：", L"This package cannot run here: ") + pkg.note).c_str(),
                            APP_NAME, MB_ICONWARNING);
                return 0;
            }
            std::wstring body = LS(L"将把引擎切换到 ", L"Switch engine to ") + pkg.ver + L" (" + pkg.arch + L")？\r\n\r\n"
                + LS(L"· 会先停止正在进行的扫描与实时防护\r\n"
                     L"· 新引擎会做四道校验，不通过自动回滚\r\n"
                     L"· 只安装运行时文件，不再带 pdb / 头文件等开发文件\r\n"
                     L"· 病毒库、排除清单、隔离区都不受影响",
                     L"· running scan and real-time protection are stopped\r\n"
                     L"· the new engine gets 4 checks and rolls back on failure\r\n"
                     L"· only runtime files are installed (no pdb / headers)\r\n"
                     L"· database, exclusions and quarantine are untouched");
            if (!ShowConfirm(h, LS(L"切换引擎", L"Switch engine"), body,
                             LS(L"开始切换", L"Switch"), LS(L"取消", L"Cancel")))
                return 0;

            if (g_scan.running) StopScan();
            /* 7.6.7：实时防护不再在 UI 线程里同步停（最坏要等几十秒，窗口会"未响应"）。
               改成由引擎切换线程在 EngineSetSwitching(true) 之后自己停，
               顺序仍然是"先停防护、再动引擎目录"。 */
            EngDoInstall(h, pkg);
            return 0;
        }

        /* ---------- 备份 ---------- */
        if (id == IDG_BAK_OPEN)
        {
            EnsureDirW(EngineBackupDirPath());
            ShellExecuteW(h, L"open", EngineBackupDirPath().c_str(), NULL, NULL, SW_SHOWNORMAL);
            return 0;
        }
        if (id == IDG_BAK_ROLLBACK)
        {
            int row = MgrSelRow(g_mgrBakList);
            if (row < 0 || row >= (int)g_bakInfos.size())
            {
                MessageBoxW(h, LS(L"先在表里选中一份备份。", L"Select a backup first."),
                            APP_NAME, MB_ICONINFORMATION);
                return 0;
            }
            const EngineBackupInfo b = g_bakInfos[row];
            if (b.ver == g_eng.ver && b.arch == g_eng.arch)
            {
                MessageBoxW(h, LS(L"这份备份与当前引擎同版本，回退没有意义。",
                                  L"This backup is the same version as the current engine."),
                            APP_NAME, MB_ICONINFORMATION);
                return 0;
            }
            if (b.arch != LocalArch())
            {
                MessageBoxW(h, (LS(L"这份备份是 ", L"Backup architecture is ") + b.arch +
                                LS(L" 架构，与本机不一致，不能回退。", L", which does not match this machine.")).c_str(),
                            APP_NAME, MB_ICONWARNING);
                return 0;
            }
            std::wstring dir = JoinPath(EngineBackupDirPath(), b.name);
            std::wstring body = LS(L"将把在用引擎回退到 ", L"Roll the engine back to ") + b.ver + L" (" + b.arch + L")？\r\n\r\n"
                + LS(L"· 会先停止正在进行的扫描与实时防护\r\n"
                     L"· 回退前仍会做四道校验，不通过自动回滚\r\n"
                     L"· 病毒库、排除清单、隔离区都不受影响\r\n",
                     L"· running scan and real-time protection are stopped\r\n"
                     L"· the backup gets the same 4 checks, auto rollback on failure\r\n"
                     L"· database, exclusions and quarantine are untouched\r\n")
                + LS(L"备份来源：", L"Source: ") + dir;
            if (!ShowConfirm(h, LS(L"回退引擎", L"Roll back engine"), body,
                             LS(L"开始回退", L"Roll back"), LS(L"取消", L"Cancel")))
                return 0;
            if (g_scan.running) StopScan();
            /* 7.6.7：实时防护不再在 UI 线程里同步停（最坏要等几十秒，窗口会"未响应"）。
               改成由引擎切换线程在 EngineSetSwitching(true) 之后自己停，
               顺序仍然是"先停防护、再动引擎目录"。 */
            EngRunSwitch(h, 1, dir, b.ver + L" (" + b.arch + L")");
            return 0;
        }
        if (id == IDG_BAK_DEL)
        {
            int row = MgrSelRow(g_mgrBakList);
            if (row < 0 || row >= (int)g_bakInfos.size())
            {
                MessageBoxW(h, LS(L"先在表里选中一份备份。", L"Select a backup first."),
                            APP_NAME, MB_ICONINFORMATION);
                return 0;
            }
            const EngineBackupInfo b = g_bakInfos[row];
            std::wstring body = LS(L"删除这份引擎备份？\r\n\r\n", L"Delete this engine backup?\r\n\r\n") + b.name +
                                L"\r\n" + HumanSize(b.size) +
                                LS(L"\r\n\r\n删除后进回收站，可以从系统回收站恢复；但历史里的「回退到此版本」会失效。",
                                   L"\r\n\r\nIt goes to the Recycle Bin and can be restored, but \"roll back to this version\" will stop working.");
            if (!ShowConfirm(h, LS(L"删除备份", L"Delete backup"), body,
                             LS(L"删除", L"Delete"), LS(L"取消", L"Cancel")))
                return 0;
            std::wstring err;
            if (!EngineDeleteBackup(b.name, err))
                MessageBoxW(h, err.c_str(), APP_NAME, MB_ICONERROR);
            EngReloadBakList();
            EngFillMgr();
            HistReload();
            return 0;
        }
        if (id == IDG_BAK_CLEAN)
        {
            int keep = (int)SendMessageW(g_mgrKeep, CB_GETCURSEL, 0, 0) + 1;
            if (keep < 1) keep = 3;
            std::vector<std::wstring> rm;
            int n = EnginePruneBackups(keep, rm);
            EngReloadBakList();
            EngFillMgr();
            HistReload();
            std::wstring body = (n == 0)
                ? LS(L"没有需要清理的备份。", L"Nothing to clean up.")
                : (LS(L"已清理 ", L"Cleaned up ") + WInt(n) + LS(L" 份旧备份（进回收站，保留最近 ", L", kept last ") +
                   WInt(keep) + LS(L" 份）。", L"."));
            ShowNotice(h, LS(L"清理备份", L"Clean up backups"), body, false);
            return 0;
        }

        /* ---------- 历史 ---------- */
        if (id == IDG_HIS_REFRESH) { HistReload(); EngFillMgr(); return 0; }
        if (id == IDG_HIS_OPEN)
        {
            EnsureDirW(EngineBackupDirPath());
            ShellExecuteW(h, L"open", EngineBackupDirPath().c_str(), NULL, NULL, SW_SHOWNORMAL);
            return 0;
        }
        if (id == IDG_HIS_ROLLBACK)
        {
            int row = MgrSelRow(g_histList);
            if (row < 0 || row >= (int)g_histRows.size())
            {
                MessageBoxW(h, LS(L"先在表里选中一条记录。", L"Select a row first."), APP_NAME, MB_ICONINFORMATION);
                return 0;
            }
            const std::vector<std::wstring>& r = g_histRows[row];
            std::wstring fromVer = HistCell(r, 2);
            std::wstring arch    = HistCell(r, 4);
            if (fromVer.empty() || fromVer == L"-")
            {
                MessageBoxW(h, LS(L"这条是首次安装 / 初始化记录，没有可回退的目标版本。",
                                  L"This is the first-install record; nothing to roll back to."),
                            APP_NAME, MB_ICONINFORMATION);
                return 0;
            }
            if (g_eng.ver == fromVer)
            {
                MessageBoxW(h, (LS(L"当前引擎已经是 ", L"Current engine is already ") + fromVer + L"。").c_str(),
                            APP_NAME, MB_ICONINFORMATION);
                return 0;
            }
            std::wstring bak = EngineBackupForVer(fromVer, arch);
            if (bak.empty())
            {
                MessageBoxW(h, (LS(L"找不到 ", L"No backup found for ") + fromVer + L" (" + arch +
                                LS(L") 的引擎备份，可能已被清理。\r\n可以改用「打开备份目录」手工确认，或从 engine-packages 里的包重新安装。",
                                   L"). It may have been deleted. Check the backup folder, or reinstall from engine-packages.")).c_str(),
                            APP_NAME, MB_ICONWARNING);
                return 0;
            }
            std::wstring body = LS(L"将把在用引擎回退到 ", L"Roll the engine back to ") + fromVer + L" (" + arch + L")？\r\n\r\n"
                + LS(L"· 会先停止正在进行的扫描与实时防护\r\n"
                   L"· 备份会先做四道校验，不通过自动回滚\r\n"
                   L"· 病毒库、排除清单、隔离区都不受影响\r\n",
                   L"· running scan and real-time protection will be stopped\r\n"
                   L"· the backup gets the same 4 checks, auto rollback on failure\r\n"
                   L"· database, exclusions and quarantine are untouched\r\n")
                + LS(L"备份来源：", L"Source: ") + bak;
            if (!ShowConfirm(h, LS(L"回退引擎", L"Roll back engine"), body,
                             LS(L"开始回退", L"Roll back"), LS(L"取消", L"Cancel")))
                return 0;

            if (g_scan.running) StopScan();
            /* 7.6.7：实时防护不再在 UI 线程里同步停（最坏要等几十秒，窗口会"未响应"）。
               改成由引擎切换线程在 EngineSetSwitching(true) 之后自己停，
               顺序仍然是"先停防护、再动引擎目录"。 */
            EngRunSwitch(h, 1, bak, fromVer + L" (" + arch + L")");
            HistReload();
            return 0;
        }
        return 0;
    }

    case WM_APP_ENGCHK:
    {
        std::wstring* s = (std::wstring*)lp;
        EnableWindow(GetDlgItem(h, IDG_CHECK), TRUE);
        SetTxt(GetDlgItem(h, IDG_CHECK), LS(L"检查官方版本", L"Check official version"));
        EngFillMgr();
        if (s)
        {
            MessageBoxW(h, s->c_str(), LS(L"官方引擎版本", L"Official engine version"), MB_ICONINFORMATION);
            delete s;
        }
        return 0;
    }

    case WM_CLOSE:
        DestroyWindow(h);
        return 0;

    case WM_DESTROY:
        g_mgr = NULL;
        g_histList = NULL;
        g_histInfo = NULL;
        g_mgrPkgList = g_mgrBakList = NULL;
        g_mgrL1 = g_mgrL2 = g_mgrL3 = g_mgrWarn = g_mgrInfo = NULL;
        g_mgrKeep = NULL;
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void ShowEngineManagerPage(HWND owner, int page)
{
    if (FindWindowW(L"ClamAVGuardEngMgr", NULL))
    {
        SetForegroundWindow(FindWindowW(L"ClamAVGuardEngMgr", NULL));
        return;
    }
    DlgDpi();

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_DROPSHADOW;
    wc.lpfnWndProc = MgrProc;
    wc.hInstance = g_hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"ClamAVGuardEngMgr";
    RegisterClassExW(&wc);

    /* 8.2.2：内容坐标整体下移 66px（54 标题条 + 12 内边），窗口高度同步加高 */
    s_offX = 0;
    s_offY = 66;
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"ClamAVGuardEngMgr",
        LS(L"引擎管理器", L"Engine manager"),
        WS_POPUP | WS_CLIPCHILDREN, 0, 0, S(820), S(600), owner, NULL, g_hInst, NULL);
    s_offX = 0;
    s_offY = 0;
    if (!h) return;

    if (page > 0 && g_mgr) MgrShowPage(page);
    CenterDialog(h, owner, 820, 600);
    SkinRoundWindow(h, S(820), S(600), S(10));
    ShowWindow(h, SW_SHOW);
    RunModal(h, owner);
}

void ShowEngineManagerDialog(HWND owner)
{
    ShowEngineManagerPage(owner, 0);
}

void ShowEngineHistoryDialog(HWND owner)
{
    /* 7.2：历史并进引擎管理器的第三个子页 */
    ShowEngineManagerPage(owner, 2);
}

static void SettingsTabNames(const wchar_t* out[SET_PAGES])
{
    out[0] = LS(L"程序与目录", L"Program && folders");
    out[1] = LS(L"扫描设置", L"Scan settings");
    out[2] = LS(L"自动化", L"Automation");
    out[3] = LS(L"实时防护", L"Real-time protection");
    out[4] = LS(L"排除文件", L"Exclusions");
}

static void SettingsDeco(HWND h, HDC dc, int W, int H)
{
    (void)h; (void)H;
    const wchar_t* tabs[SET_PAGES];
    SettingsTabNames(tabs);
    SkinTabStrip(dc, S(24), S(80), S(38), tabs, SET_PAGES, g_pgCur, g_fUI);
    (void)W;
}

static LRESULT CALLBACK SettingsProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    LRESULT skr;
    if (SkinShellMsg(h, msg, wp, lp, &skr, SKIN_IC_SETTINGS,
                     LS(L"选项设置", L"Options"), SettingsDeco))
        return skr;

    switch (msg)
    {
    case WM_CREATE:
    {
        SetUi* u = g_su;
        g_setWnd = h;
        int W = 660;
        for (int p = 0; p < SET_PAGES; p++) g_pgCtl[p].clear();
        g_pgCur = 0;
        /* 8.2.2：页签改为 SettingsDeco 自绘，这里不再创建 Tab 控件 */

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
        SkinBtnKind(GetDlgItem(h, IDS_OK), SKIN_BTN_PRIMARY);
        SkinBtnKind(GetDlgItem(h, IDS_EXDEL), SKIN_BTN_DANGER);
        SkinBtnKind(GetDlgItem(h, IDS_EXCLR), SKIN_BTN_DANGER);
        SetPropW(h, L"CgDefBtn", (HANDLE)GetDlgItem(h, IDS_OK));

        /* 7.2：引擎页已拆到引擎管理器；这里只按在用引擎的能力给「扫压缩包」置灰 */
        EngApplyGate(u);
        SettingsShowPage(0);
        /* 调试/截图辅助：环境变量 CLAMV_SETTINGS_PAGE=0..3 可直接打开指定页签 */
        {
            wchar_t pgb[16];
            DWORD n = GetEnvironmentVariableW(L"CLAMV_SETTINGS_PAGE", pgb, 16);
            if (n > 0 && n < 16)
            {
                int pg = (int)wcstol(pgb, NULL, 10);
                if (pg >= 0 && pg < SET_PAGES) SettingsShowPage(pg);
            }
        }
        return 0;
    }

    case WM_LBUTTONDOWN:
    {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        const wchar_t* tabs[SET_PAGES];
        SettingsTabNames(tabs);
        int hit = SkinTabHit(S(24), S(80), S(38), tabs, SET_PAGES, g_fUI, x, y);
        if (hit >= 0)
        {
            SettingsShowPage(hit);
            InvalR(h, S(16), S(72), S(676), S(124));
        }
        return 0;
    }

    case WM_NOTIFY:
        break;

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

    case WM_APP_ENGCHK:
    {
        /* 7.2：引擎管理器换了引擎 → 设置窗重新按能力置灰；lp 为空表示只是通知刷新 */
        if (g_su) EngApplyGate(g_su);
        std::wstring* s = (std::wstring*)lp;
        if (s)
        {
            MessageBoxW(h, s->c_str(), LS(L"官方引擎版本", L"Official engine version"), MB_ICONINFORMATION);
            delete s;
        }
        return 0;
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
    wc.style = CS_DROPSHADOW;
    wc.lpfnWndProc = SettingsProc;
    wc.hInstance = g_hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"ClamAVGuardSettings";
    RegisterClassExW(&wc);

    SetUi u;
    ZeroMemory(&u, sizeof(u));
    g_su = &u;

    /* 8.2.2：内容整体下移 86px（54 标题条 + 页签条 32），窗口加宽到 680 给面板留白 */
    s_offX = 6;
    s_offY = 86;
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"ClamAVGuardSettings", LS(L"选项设置", L"Options"),
        WS_POPUP | WS_CLIPCHILDREN, 0, 0, S(680), S(456), owner, NULL, g_hInst, NULL);
    s_offX = 0;
    s_offY = 0;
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

    CenterDialog(h, owner, 680, 456);
    SkinRoundWindow(h, S(680), S(456), S(10));
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);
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
    /* 6.6：页签（第 1 页在线升级配置 / 第 2 页离线更新） */
    HWND tab, dlg;
    HWND offDir, offBr, offChk, offApply, offResult, offState, offHint, offClose;
    HWND p1[48]; int n1;
    HWND p2[16]; int n2;
    int  page;
};
static ConfUi* g_cu = NULL;

/* ---- 离线更新：校验结果 ---- */
#define IDC_CONF_TAB  4229
#define IDF_OFF_BASE  4230
enum {
    IDF_OFF_DIR = IDF_OFF_BASE, IDF_OFF_BR, IDF_OFF_CHK, IDF_OFF_APPLY,
    IDF_OFF_RESULT, IDF_OFF_STATE, IDF_OFF_CLOSE, IDF_OFF_HINT, IDF_OFF_LABEL
};

struct OffItem {
    std::wstring name, path, when, msg;
    int  ver, sigs;
    bool ok;
};
static std::vector<OffItem> g_offItems;
static bool g_offReady = false;
static std::wstring g_offDir;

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

/* ---------------- 离线更新：校验与安装 ---------------- */
static std::wstring OffTool(const wchar_t* exe)
{
    std::wstring d = g_cfg.clamavDir;
    if (d.empty() && !g_cfg.clamscanPath.empty()) d = DirNameOf(g_cfg.clamscanPath);
    return JoinPath(d, exe);
}

/* 解析 sigtool --info 的输出：Version / Signatures / Build time / Verification */
static void OffParse(const std::wstring& out, OffItem& it)
{
    bool verified = false;
    std::vector<std::wstring> lines = SplitLines(out);
    for (size_t i = 0; i < lines.size(); i++)
    {
        std::wstring l = TrimW(lines[i]);
        if (StartsWithW(l, L"Version: ")) it.ver = _wtoi(TrimW(l.substr(9)).c_str());
        else if (StartsWithW(l, L"Signatures: ")) it.sigs = _wtoi(TrimW(l.substr(12)).c_str());
        else if (StartsWithW(l, L"Build time: ")) it.when = TrimW(l.substr(12));
        else if (ContainsW(l, L"Verification OK")) verified = true;
        else if ((ContainsW(l, L"ERROR") || ContainsW(l, L"Corrupted") || ContainsW(l, L"Not a CVD")) && it.msg.empty())
            it.msg = l;
    }
    if (verified) { it.ok = true; it.msg = LS(L"签名校验通过", L"signature verified"); }
    else
    {
        it.ok = false;
        if (it.msg.empty()) it.msg = LS(L"未通过签名校验（可能下载不完整）", L"signature check failed");
    }
}

/* 校验单个库文件：名字必须是 main / daily / bytecode，再交给 sigtool 验签 */
static void OffCheckOne(const std::wstring& path, OffItem& it)
{
    it.name = FileNameOf(path);
    it.path = path;
    it.ver = 0;
    it.sigs = 0;
    it.ok = false;
    it.when.clear();
    it.msg.clear();

    std::wstring ext = ExtOf(it.name);
    std::wstring stem = ext.empty() ? it.name : it.name.substr(0, it.name.size() - ext.size() - 1);
    if (_wcsicmp(ext.c_str(), L"cvd") != 0 && _wcsicmp(ext.c_str(), L"cld") != 0)
    { it.msg = LS(L"不是 .cvd / .cld 库文件", L"not a .cvd / .cld database"); return; }
    if (_wcsicmp(stem.c_str(), L"main") != 0 && _wcsicmp(stem.c_str(), L"daily") != 0 &&
        _wcsicmp(stem.c_str(), L"bytecode") != 0)
    { it.msg = LS(L"文件名必须是 main / daily / bytecode", L"file name must be main / daily / bytecode"); return; }

    std::wstring out;
    DWORD ec = 0;
    if (!RunCapture(OffTool(L"sigtool.exe"), L"--info \"" + path + L"\"", out, 120000, &ec))
    { it.msg = LS(L"无法运行 sigtool.exe（检查 ClamAV 目录设置）", L"cannot run sigtool.exe"); return; }
    OffParse(out, it);
}

static void OffScanDir(const std::wstring& dir)
{
    g_offItems.clear();
    g_offReady = false;
    g_offDir = dir;
    if (dir.empty() || !DirExistsW(dir)) return;

    WIN32_FIND_DATAW fd;
    HANDLE fh = FindFirstFileW(JoinPath(dir, L"*").c_str(), &fd);
    if (fh == INVALID_HANDLE_VALUE) return;
    do
    {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring n = fd.cFileName;
        std::wstring ext = ExtOf(n);
        if (_wcsicmp(ext.c_str(), L"cvd") != 0 && _wcsicmp(ext.c_str(), L"cld") != 0) continue;
        OffItem it;
        OffCheckOne(JoinPath(dir, n), it);
        g_offItems.push_back(it);
    } while (FindNextFileW(fh, &fd));
    FindClose(fh);

    g_offReady = !g_offItems.empty();
    for (size_t i = 0; i < g_offItems.size(); i++)
        if (!g_offItems[i].ok) g_offReady = false;
}

static std::wstring OffReport()
{
    std::wstring s;
    if (g_offDir.empty())
        return LS(L"还没有选择目录。点“浏览…”挑一个放着 main.cvd / daily.cvd 的文件夹，再点“校验”。\r\n",
                  L"Choose a folder with main.cvd / daily.cvd first, then click Verify.\r\n");
    if (g_offItems.empty())
        return LS(L"该目录下没有 .cvd / .cld 文件：\r\n", L"No .cvd / .cld files in:\r\n") + g_offDir + L"\r\n";

    for (size_t i = 0; i < g_offItems.size(); i++)
    {
        const OffItem& it = g_offItems[i];
        s += it.ok ? L"[通过] " : L"[失败] ";
        s += it.name;
        s += L"    ";
        if (it.ok)
        {
            s += LS(L"版本 ", L"version ") + WInt(it.ver);
            s += L"  ·  " + FormatThousands(it.sigs) + LS(L" 个签名", L" sigs");
            if (!it.when.empty()) s += L"  ·  " + it.when;
        }
        else
        {
            s += it.msg;
        }
        s += L"\r\n";
    }

    s += L"\r\n";
    s += LS(L"本地库：", L"Local database: ");
    s += g_scan.sigs.empty() ? std::wstring(L"-") : g_scan.sigs;
    s += LS(L" 个签名", L" sigs");
    if (!g_scan.sigDate.empty()) s += L"  ·  " + g_scan.sigDate;
    s += L"\r\n";
    s += g_offReady ? LS(L"结论：校验通过，可以执行更新。", L"Result: verified, ready to apply.")
                    : LS(L"结论：有文件没通过校验，先换一份离线包。", L"Result: verification failed.");
    return s;
}

/* 覆盖本地库 + 让 clamd 重新加载 */
static bool OffApply(std::wstring& err)
{
    if (!g_offReady) return false;
    /* 库目录：优先用设置里的病毒库目录，没配置就退回 ClamAV 安装目录下的 database */
    std::wstring db = g_cfg.dbDir;
    if (db.empty())
    {
        std::wstring cd0 = g_cfg.clamavDir;
        if (cd0.empty() && !g_cfg.clamscanPath.empty()) cd0 = DirNameOf(g_cfg.clamscanPath);
        if (!cd0.empty() && DirExistsW(JoinPath(cd0, L"database"))) db = JoinPath(cd0, L"database");
    }
    if (db.empty())
    { err = LS(L"找不到病毒库目录：请在选项设置里填写病毒库目录。", L"Database folder not found: set it in Options."); return false; }
    EnsureDirW(db);

    for (size_t i = 0; i < g_offItems.size(); i++)
    {
        const OffItem& it = g_offItems[i];
        if (!it.ok) continue;
        std::wstring dst = JoinPath(db, it.name);
        std::wstring bak = dst + L".old";
        if (FileExistsW(bak)) DeleteFileW(bak.c_str());
        if (FileExistsW(dst) && !MoveFileExW(dst.c_str(), bak.c_str(), MOVEFILE_REPLACE_EXISTING))
        { err = LS(L"旧库改名失败：", L"Cannot rename the old database: ") + dst; return false; }
        if (!CopyFileW(it.path.c_str(), dst.c_str(), FALSE))
        { err = LS(L"复制失败：", L"Copy failed: ") + it.path; return false; }
    }

    /* 让 clamd 用上新库：实时防护在跑就重启它（clamd 启动时才读库），
       否则试一下 clamdscan --reload（没有 clamd 在跑时它只会报错，无害） */
    if (RtIsActive())
    {
        LogLine(LS(L"[离线] 实时防护重新启动以加载新库", L"[Offline] restarting realtime protection to load the new database"));
        RtRestartAsync();
    }
    else
    {
        std::wstring cd = OffTool(L"clamdscan.exe");
        if (FileExistsW(cd))
        {
            std::wstring out;
            DWORD ec = 0;
            std::wstring conf = JoinPath(g_cfg.logDir, L"clamd-rt.conf");
            std::wstring args = FileExistsW(conf) ? (L"--config=\"" + conf + L"\" --reload") : std::wstring(L"--reload");
            RunCapture(cd, args, out, 30000, &ec);
        }
    }
    RefreshVersionInfoAsync();
    return true;
}

/* 页签初始化：第 2 页控件、第 1 页整体下移、分组 */
static void ConfBuildPages(ConfUi* u, HWND h)
{
    u->n1 = 0;
    u->n2 = 0;

    /* ---- 第 2 页：离线更新 ---- */
    u->offHint = DlgCtl(h, L"STATIC",
        LS(L"离线更新：选一个放着离线库文件的目录（daily.cvd / main.cvd，或 .cld）。程序先用 sigtool 验签与读版本，全部通过后才能覆盖本地库；覆盖后会让 clamd 重新加载，实时防护立即用上新库。",
           L"Offline update: pick a folder with daily.cvd / main.cvd (or .cld). Files are verified with sigtool first; only a fully verified set can replace the local database, then clamd is reloaded."),
        SS_LEFT, 16, 46, 748, 40, IDF_OFF_HINT, g_fUI);

    DlgCtl(h, L"STATIC", LS(L"离线库目录", L"Folder"), SS_LEFT, 22, 96, 92, 20, IDF_OFF_LABEL, g_fUI);
    u->offDir = DlgCtl(h, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 116, 92, 540, 24, IDF_OFF_DIR, g_fUI);
    u->offBr = DlgCtl(h, L"BUTTON", LS(L"浏览…", L"Browse..."), WS_TABSTOP | BS_PUSHBUTTON, 664, 90, 96, 28, IDF_OFF_BR, g_fUI);

    u->offChk = DlgCtl(h, L"BUTTON", LS(L"校验离线库", L"Verify"), WS_TABSTOP | BS_PUSHBUTTON, 16, 126, 150, 30, IDF_OFF_CHK, g_fUI);
    u->offApply = DlgCtl(h, L"BUTTON", LS(L"校验并更新", L"Apply update"), WS_TABSTOP | BS_PUSHBUTTON, 176, 126, 150, 30, IDF_OFF_APPLY, g_fUI);
    EnableWindow(u->offApply, FALSE);

    DlgCtl(h, L"STATIC", LS(L"校验结果", L"Verification result"), SS_LEFT, 16, 168, 300, 20, IDF_OFF_LABEL, g_fUI);
    u->offResult = DlgCtl(h, L"EDIT", L"",
        WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
        16, 190, 748, 380, IDF_OFF_RESULT, g_fMono);
    u->offState = DlgCtl(h, L"STATIC", LS(L"状态：未校验", L"Status: not verified"), SS_LEFT, 16, 582, 620, 22, IDF_OFF_STATE, g_fUI);
    u->offClose = DlgCtl(h, L"BUTTON", LS(L"关闭", L"Close"), WS_TABSTOP | BS_PUSHBUTTON, 664, 576, 96, 30, IDF_OFF_CLOSE, g_fUI);

    /* ---- 分组：第 2 页单列，其余归第 1 页 ----
       8.2.2：页签挪进标题下方（ConfDeco 自绘），内容整体已由 s_offY 下移，
       这里不再额外抬 36px，否则第一页会离页签过远 */
    for (HWND c = GetWindow(h, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT))
    {
        int id = GetDlgCtrlID(c);
        if (id == IDC_CONF_TAB) continue;
        if (id >= IDF_OFF_BASE)
        {
            if (u->n2 < 16) u->p2[u->n2++] = c;
            continue;
        }
        if (u->n1 < 48) u->p1[u->n1++] = c;
    }

    /* 第 1 页的内容框缩短一点，给“关闭”留位置（宽度必须显式给，否则会被设成 0 而看不见）
       8.2.5：宽度从 780-32 收到 780-44，右侧不再压在白色卡片边缘上
       （原来文本框的竖滚动条正好贴着卡片右边，看起来像"内容溢出到卡片外面"） */
    if (u->text) SetWindowPos(u->text, NULL, 0, 0, S(780 - 44), S(236), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void ConfShowPage(ConfUi* u, int page)
{
    if (!u) return;
    u->page = page;
    for (int i = 0; i < u->n1; i++)
    {
        ShowWindow(u->p1[i], page == 0 ? SW_SHOW : SW_HIDE);
        if (page == 0) InvalidateRect(u->p1[i], NULL, TRUE);
    }
    for (int i = 0; i < u->n2; i++)
    {
        ShowWindow(u->p2[i], page == 1 ? SW_SHOW : SW_HIDE);
        if (page == 1) InvalidateRect(u->p2[i], NULL, TRUE);
    }
    PageRepaintAll(g_confWnd);
}

static void ConfTabNames(const wchar_t* out[2])
{
    out[0] = LS(L"在线升级配置", L"Online update");
    out[1] = LS(L"离线更新", L"Offline update");
}

static void ConfDeco(HWND h, HDC dc, int W, int H)
{
    (void)h; (void)H; (void)W;
    const wchar_t* tabs[2];
    ConfTabNames(tabs);
    SkinTabStrip(dc, S(24), S(66), S(34), tabs, 2, g_cu ? g_cu->page : 0, g_fUI);
}

static LRESULT CALLBACK ConfProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    LRESULT skr;
    if (SkinShellMsg(h, msg, wp, lp, &skr, SKIN_IC_DOWNLOAD,
                     LS(L"升级配置（freshclam.conf）", L"Update settings (freshclam.conf)"), ConfDeco))
        return skr;

    switch (msg)
    {
    case WM_CREATE:
    {
        ConfUi* u = g_cu;
        g_confWnd = h;
        int W = 780;
        u->dlg = h;
        u->page = 0;

        /* 8.2.2：页签改为 ConfDeco 自绘，原先压在提示行上的原生 Tab 去掉了 */
        DlgCtl(h, L"STATIC", LS(L"修改下表后点击“应用表单到文本”，确认下方配置内容无误再“保存配置”。",
                                 L"Edit the fields, click \"Apply form to text\", then check the text and click \"Save config\"."),
               SS_LEFT, 20, 10, W - 40, 20, -1, g_fUI);

        /* 8.2.5：这个"常用参数"分组框会降级成 STATIC 铺底色，原来给的是 10..W-10，
           比白色卡片（14..W-14）还宽，右侧就露出一条压在卡片圆角外面的色块。
           往里收 10px，和卡片留出余量。 */
        DlgCtl(h, L"BUTTON", LS(L" 常用参数 ", L" Common settings "), BS_GROUPBOX, 20, 34, W - 40, 292, -1, g_fUI);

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
        DlgCtl(h, L"BUTTON", LS(L"保存配置", L"Save config"), WS_TABSTOP | BS_DEFPUSHBUTTON, W - 252, 288, 120, 30, IDF_SAVE, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"关闭", L"Close"), WS_TABSTOP | BS_PUSHBUTTON, W - 124, 288, 100, 30, IDF_CLOSE, g_fUI);

        DlgCtl(h, L"STATIC", LS(L"配置文件内容（可直接编辑）：", L"freshclam.conf content (editable):"), SS_LEFT, 16, 338, 300, 20, -1, g_fUI);
        u->text = DlgCtl(h, L"EDIT", L"",
            WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_HSCROLL | ES_AUTOHSCROLL,
            16, 360, W - 32, 240, IDF_TEXT, g_fMono);

        ConfBuildPages(u, h);
        ConfShowPage(u, 0);
        SkinBtnKind(GetDlgItem(h, IDF_SAVE), SKIN_BTN_PRIMARY);
        SkinBtnKind(GetDlgItem(h, IDF_OFF_APPLY), SKIN_BTN_PRIMARY);
        SetPropW(h, L"CgDefBtn", (HANDLE)GetDlgItem(h, IDF_SAVE));
        /* 调试开关：CLAMV_CONF_PAGE=1 直接切到离线更新页（离屏核对用） */
        {
            wchar_t buf[8];
            if (GetEnvironmentVariableW(L"CLAMV_CONF_PAGE", buf, 8) > 0 && _wtoi(buf) == 1)
                ConfShowPage(u, 1);
            if (GetEnvironmentVariableW(L"CLAMV_CONF_DIR", buf, 0) > 0 && g_offDir.empty() && u->offDir)
            {
                wchar_t dir[MAX_PATH * 2];
                if (GetEnvironmentVariableW(L"CLAMV_CONF_DIR", dir, MAX_PATH * 2) > 0)
                    SetTxt(u->offDir, dir);
            }
        }
        return 0;
    }

    case WM_COMMAND:
    {
        int id = LOWORD(wp);
        ConfUi* u = g_cu;
        if (!u) break;

        /* ---- 离线更新页 ---- */
        if (id == IDF_OFF_BR)
        {
            std::wstring d = PickFolder(h, LS(L"选择离线库目录", L"Select offline database folder"));
            if (!d.empty())
            {
                SetTxt(u->offDir, d);
                SetTxt(u->offResult, OffReport());
            }
            return 0;
        }
        if (id == IDF_OFF_CHK)
        {
            std::wstring dir = TrimW(GetTxt(u->offDir));
            if (dir.empty())
            {
                MessageBoxW(h, LS(L"请先选择存放离线库文件的目录。", L"Choose the folder with the offline database first."),
                            APP_NAME, MB_ICONINFORMATION);
                return 0;
            }
            if (!DirExistsW(dir))
            {
                MessageBoxW(h, (LS(L"目录不存在：\n", L"Folder not found:\n") + dir).c_str(), APP_NAME, MB_ICONWARNING);
                return 0;
            }
            HCURSOR old = SetCursor(LoadCursorW(NULL, IDC_WAIT));
            OffScanDir(dir);
            SetTxt(u->offResult, OffReport());
            EnableWindow(u->offApply, g_offReady ? TRUE : FALSE);
            SetTxt(u->offState, g_offReady
                   ? LS(L"状态：校验通过，可以执行更新", L"Status: verified, ready to apply")
                   : LS(L"状态：校验未通过，未做任何改动", L"Status: verification failed, nothing changed"));
            LogLine(LS(L"[离线] 校验目录 ", L"[Offline] verified folder ") + dir +
                    (g_offReady ? LS(L"：通过", L": OK") : LS(L"：未通过", L": FAILED")));
            SetCursor(old);
            return 0;
        }
        if (id == IDF_OFF_APPLY)
        {
            if (!g_offReady)
            {
                MessageBoxW(h, LS(L"先点“校验离线库”，全部通过后才能更新。", L"Verify the files first."), APP_NAME, MB_ICONINFORMATION);
                return 0;
            }
            if (MessageBoxW(h, LS(L"将用校验通过的离线库覆盖本地病毒库，并让 clamd 重新加载。\n继续吗？",
                                  L"Replace the local database with the verified files and reload clamd?\nContinue?"),
                            APP_NAME, MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON1) != IDYES) return 0;

            std::wstring err;
            HCURSOR old = SetCursor(LoadCursorW(NULL, IDC_WAIT));
            bool done = OffApply(err);
            SetCursor(old);
            if (!done)
            {
                MessageBoxW(h, (LS(L"更新失败：", L"Update failed: ") + err).c_str(), APP_NAME, MB_ICONWARNING);
                LogLine(LS(L"[离线] 更新失败：", L"[Offline] failed: ") + err);
                return 0;
            }
            LogLine(LS(L"[离线] 已用离线库更新：", L"[Offline] applied: ") + g_offDir);
            SetTxt(u->offResult, OffReport() +
                   LS(L"\r\n\r\n已更新。旧库留在病毒库目录里，文件名后缀 .old。",
                      L"\r\n\r\nDone. The previous database is kept as *.old in the database folder."));
            SetTxt(u->offState, LS(L"状态：已更新，实时防护已换用新库", L"Status: applied, realtime protection reloaded"));
            MessageBoxW(h, LS(L"离线库已更新，版本信息稍后刷新。", L"Offline database applied; version info will refresh shortly."),
                        APP_NAME, MB_ICONINFORMATION);
            return 0;
        }
        if (id == IDF_OFF_CLOSE) { DestroyWindow(h); return 0; }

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

    case WM_LBUTTONDOWN:
    {
        if (!g_cu) return 0;
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        const wchar_t* tabs[2];
        ConfTabNames(tabs);
        int hit = SkinTabHit(S(24), S(66), S(34), tabs, 2, g_fUI, x, y);
        if (hit >= 0)
        {
            ConfShowPage(g_cu, hit);
            InvalR(h, S(16), S(58), S(770), S(106));
        }
        return 0;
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
    wc.style = CS_DROPSHADOW;
    wc.lpfnWndProc = ConfProc;
    wc.hInstance = g_hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"ClamAVGuardFreshclam";
    RegisterClassExW(&wc);

    ConfUi u;
    ZeroMemory(&u, sizeof(u));
    g_cu = &u;

    /* 8.2.2：内容下移 100px（54 标题条 + 页签条 46） */
    s_offX = 0;
    s_offY = 100;
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"ClamAVGuardFreshclam", LS(L"升级配置（freshclam.conf）", L"Update settings (freshclam.conf)"),
        WS_POPUP | WS_CLIPCHILDREN, 0, 0, S(780), S(744), owner, NULL, g_hInst, NULL);
    s_offX = 0;
    s_offY = 0;
    if (!h) { g_cu = NULL; return; }

    std::wstring text = ReadTextFileW(g_cfg.freshclamConf);
    if (TrimW(text).empty()) text = BuildFreshclamConf(g_cfg);
    SetTxt(u.text, NormalizeNewlinesW(text));
    ConfFillUi(text);
    if (TrimW(GetTxt(u.db)).empty()) SetTxt(u.db, g_cfg.dbDir);
    if (TrimW(GetTxt(u.log)).empty()) SetTxt(u.log, JoinPath(g_cfg.logDir, L"freshclam.log"));

    CenterDialog(h, owner, 780, 744);
    SkinRoundWindow(h, S(780), S(744), S(10));
    ShowWindow(h, SW_SHOW);
    RunModal(h, owner);
    g_cu = NULL;
}

/* ==================================================================
   3. 隔离区
   ================================================================== */
#define IDQ_BASE 4400
enum { IDQ_LIST = IDQ_BASE, IDQ_RESTORE, IDQ_DELETE, IDQ_REFRESH, IDQ_OPEN, IDQ_CLEAR, IDQ_CLOSE, IDQ_INFO, IDQ_RESTEXCL };

static HWND g_qList = NULL;
static HWND g_qInfo = NULL;

static void QuarReload()
{
    if (!g_qList) return;
    /* 8.2.0：隔离区条目多时（几百个）原来是"删一条插一条、每条都重画"，
       打开窗口会白一下再逐行冒出来。现在冻结重绘 + 预先告知行数，最后一次性刷。
       统计占用大小顺手在同一次循环里做完，不再单独再遍历一遍。 */
    SendMessageW(g_qList, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_qList, LVM_DELETEALLITEMS, 0, 0);
    std::vector<QuarEntry> v = LoadQuarantine();
    SendMessageW(g_qList, LVM_SETITEMCOUNT, (WPARAM)v.size(), 0);
    unsigned __int64 total = 0;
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
        unsigned __int64 sz = 0;
        if (FileSizeW(JoinPath(g_cfg.quarantineDir, v[i].id + L".qtn"), &sz)) total += sz;
    }
    SendMessageW(g_qList, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_qList, NULL, TRUE);
    if (g_qInfo)
    {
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

/* 把隔离区里恢复出来的文件加入排除清单（去重，大小写不敏感），返回是否新增 */
static bool QuarAddExclude(const std::wstring& path)
{
    if (path.empty()) return false;
    for (size_t i = 0; i < g_cfg.excludeFiles.size(); i++)
        if (_wcsicmp(g_cfg.excludeFiles[i].c_str(), path.c_str()) == 0) return false;
    g_cfg.excludeFiles.push_back(path);
    SaveSettings();
    return true;
}
static LRESULT CALLBACK QuarProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    LRESULT skr;
    if (SkinShellMsg(h, msg, wp, lp, &skr, SKIN_IC_FOLDER,
                     LS(L"隔离区", L"Quarantine"), NULL))
        return skr;

    switch (msg)
    {
    case WM_CREATE:
    {
        g_qList = DlgCtl(h, WC_LISTVIEWW, L"",
            WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            16, 16, 888, 270, IDQ_LIST, g_fUI);
        SendMessageW(g_qList, LVM_SETEXTENDEDLISTVIEWSTYLE,
                     LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER,
                     LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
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
        SkinStyleList(g_qList);

        g_qInfo = DlgCtl(h, L"STATIC", L"", SS_LEFT, 16, 292, 640, 22, IDQ_INFO, g_fUI);

        DlgCtl(h, L"BUTTON", LS(L"恢复选中文件", L"Restore"), WS_TABSTOP | BS_PUSHBUTTON, 16, 318, 130, 32, IDQ_RESTORE, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"恢复并排除", L"Restore + exclude"), WS_TABSTOP | BS_PUSHBUTTON, 156, 318, 130, 32, IDQ_RESTEXCL, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"删除选中文件", L"Delete file"), WS_TABSTOP | BS_PUSHBUTTON, 296, 318, 130, 32, IDQ_DELETE, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"刷新", L"Refresh"), WS_TABSTOP | BS_PUSHBUTTON, 436, 318, 80, 32, IDQ_REFRESH, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"打开隔离区目录", L"Open folder"), WS_TABSTOP | BS_PUSHBUTTON, 526, 318, 140, 32, IDQ_OPEN, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"清空隔离区", L"Clear all"), WS_TABSTOP | BS_PUSHBUTTON, 676, 318, 100, 32, IDQ_CLEAR, g_fUI);
        DlgCtl(h, L"BUTTON", LS(L"关闭", L"Close"), WS_TABSTOP | BS_PUSHBUTTON, 814, 318, 90, 32, IDQ_CLOSE, g_fUI);

        SkinBtnKind(GetDlgItem(h, IDQ_RESTORE), SKIN_BTN_PRIMARY);
        SkinBtnKind(GetDlgItem(h, IDQ_DELETE), SKIN_BTN_DANGER);
        SkinBtnKind(GetDlgItem(h, IDQ_CLEAR), SKIN_BTN_DANGER);
        SetPropW(h, L"CgDefBtn", (HANDLE)GetDlgItem(h, IDQ_CLOSE));

        return 0;
    }

    case WM_NOTIFY:
    {
        LPNMHDR nh = (LPNMHDR)lp;
        if (nh && nh->code == NM_CUSTOMDRAW)
        {
            HWND par = GetParent(nh->hwndFrom);
            wchar_t pc[40];
            pc[0] = 0;
            if (par) GetClassNameW(par, pc, 40);
            if (lstrcmpiW(pc, L"SysListView32") == 0)
                return SkinListCustomDraw(lp);
        }
        break;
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
        if (id == IDQ_RESTEXCL)
        {
            std::wstring id2 = QuarSelectedId();
            if (id2.empty()) { MessageBoxW(h, LS(L"请先选择一个文件。", L"Select a file first."), APP_NAME, MB_ICONINFORMATION); return 0; }
            std::wstring orig;
            {
                std::vector<QuarEntry> v = LoadQuarantine();
                for (size_t i = 0; i < v.size(); i++) if (v[i].id == id2) orig = v[i].origPath;
            }
            std::wstring err;
            if (!RestoreQuarantine(id2, err))
            {
                MessageBoxW(h, (LS(L"恢复失败：", L"Restore failed: ") + err).c_str(), APP_NAME, MB_ICONWARNING);
                return 0;
            }
            bool added = QuarAddExclude(orig);
            LogLine(LS(L"[隔离区] 已恢复并排除 ", L"[Quarantine] restored + excluded ") + id2 + L" -> " + orig);
            QuarReload();
            std::wstring m = added ? LS(L"已恢复文件，并加入排除清单：\n", L"File restored and added to the exclusion list:\n")
                                   : LS(L"已恢复文件（该路径本来就在排除清单里）：\n", L"File restored (path was already excluded):\n");
            MessageBoxW(h, (m + orig).c_str(), APP_NAME, MB_ICONINFORMATION);
            return 0;
        }        if (id == IDQ_DELETE)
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
    wc.style = CS_DROPSHADOW;
    wc.lpfnWndProc = QuarProc;
    wc.hInstance = g_hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"ClamAVGuardQuarantine";
    RegisterClassExW(&wc);

    EnsureDirW(g_cfg.quarantineDir);
    /* 8.2.2：内容下移 66px，列表压到 270 高，窗口不再占满屏幕 */
    s_offX = 0;
    s_offY = 66;
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"ClamAVGuardQuarantine", LS(L"隔离区", L"Quarantine"),
        WS_POPUP | WS_CLIPCHILDREN, 0, 0, S(920), S(470), owner, NULL, g_hInst, NULL);
    s_offX = 0;
    s_offY = 0;
    if (!h) return;

    CenterDialog(h, owner, 920, 470);
    SkinRoundWindow(h, S(920), S(470), S(10));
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



