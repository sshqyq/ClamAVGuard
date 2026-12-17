/* skinui.cpp : 8.2.2 公共皮肤
   ------------------------------------------------------------------
   设置 / 引擎管理 / 引擎进度 / 升级配置 / 隔离区，这五个窗口以前是纯系
   统对话框：系统标题栏、COLOR_BTNFACE 灰底、方形按钮、凸起页签。
   和主界面、扫描窗、升级窗放在一起，一眼就能看出"两个软件"。

   这里只做"外壳"：渐变底色、白色圆角面板、自绘标题条、自绘按钮、
   输入框边框、页签条、列表表头，以及每类窗口各自的图标。
   控件内核（EDIT / COMBOBOX / LISTVIEW）保持原生 —— 输入法、右键菜单、
   复制粘贴、无障碍都还走系统，把自绘风险压在"外观"这一层。

   坐标约定：全部由调用方按 DPI 换算成像素后传入。
   ================================================================== */
#include "app.h"

#define SK_T1   RGB(104, 176, 234)     /* 标题条渐变上端 */
#define SK_T2   RGB( 32, 112, 184)     /* 标题条渐变下端 */
#define SK_BG1  RGB(228, 241, 253)     /* 窗口底色上端 */
#define SK_BG2  RGB(252, 254, 255)     /* 窗口底色下端 */
#define SK_LINE RGB(214, 229, 245)     /* 面板描边 */
#define SK_FIELD RGB(201, 216, 234)    /* 输入框描边 */
#define SK_FOCUS RGB( 47, 128, 237)    /* 输入框聚焦描边 */
#define SK_DARK RGB( 30,  52,  84)
#define SK_TEXT RGB( 51,  71,  91)
#define SK_GRAY RGB(107, 127, 148)
#define SK_BLUE RGB( 34, 100, 176)
#define SK_RED  RGB(200,  52,  60)

/* ==================================================================
   1. 基础绘制
   ================================================================== */

void SkinGradRect(HDC dc, const RECT& rc, COLORREF top, COLORREF bottom)
{
    int hgt = rc.bottom - rc.top;
    if (hgt <= 0) return;
    HGDIOBJ ob = SelectObject(dc, GetStockObject(DC_BRUSH));
    int i;
    for (i = 0; i < hgt; i++)
    {
        double t = (hgt > 1) ? (double)i / (hgt - 1) : 0;
        int r = (int)(GetRValue(top) + (GetRValue(bottom) - GetRValue(top)) * t);
        int g = (int)(GetGValue(top) + (GetGValue(bottom) - GetGValue(top)) * t);
        int b = (int)(GetBValue(top) + (GetBValue(bottom) - GetBValue(top)) * t);
        SetDCBrushColor(dc, RGB(r, g, b));
        RECT l;
        l.left = rc.left; l.right = rc.right;
        l.top = rc.top + i; l.bottom = l.top + 1;
        FillRect(dc, &l, (HBRUSH)GetStockObject(DC_BRUSH));
    }
    SelectObject(dc, ob);
}

void SkinRoundBox(HDC dc, const RECT& rc, int rad, COLORREF fill, COLORREF border)
{
    HGDIOBJ ob = SelectObject(dc, GetStockObject(DC_BRUSH));
    HGDIOBJ op = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, border);
    RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, rad * 2, rad * 2);
    SelectObject(dc, op);
    SelectObject(dc, ob);
}

void SkinPanel(HDC dc, const RECT& rc, int rad)
{
    /* 一点点"浮起来"的感觉：面板外一圈浅色描边即可，不做多层阴影（重绘代价高） */
    SkinRoundBox(dc, rc, rad, RGB(255, 255, 255), SK_LINE);
}

/* 标题条：渐变 + 图标 + 标题 + 右上角关闭（hot 时红底白叉） */
void SkinTitleBar(HDC dc, const RECT& rc, int icon, const wchar_t* title,
                  HFONT font, bool closeHot, int radTop)
{
    int W = rc.right, H = rc.bottom - rc.top;
    RECT bar;
    bar.left = rc.left; bar.right = rc.right; bar.top = rc.top; bar.bottom = rc.bottom;
    SkinGradRect(dc, bar, SK_T1, SK_T2);

    /* 底部一条亮线，和升级窗/扫描窗保持一致 */
    {
        RECT l;
        l.left = rc.left; l.right = rc.right;
        l.top = rc.bottom - 1; l.bottom = rc.bottom;
        HBRUSH b = CreateSolidBrush(RGB(240, 248, 255));
        FillRect(dc, &l, b);
        DeleteObject(b);
    }

    int pad = MulDiv(H, 16, 54);
    if (pad < 8) pad = 8;
    int isz = MulDiv(H, 28, 54);
    if (isz < 16) isz = 16;
    SkinIcon(dc, rc.left + pad, rc.top + (H - isz) / 2, isz, icon, RGB(252, 254, 255));

    HGDIOBJ of = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    RECT tr;
    tr.left = rc.left + pad + isz + MulDiv(H, 10, 54);
    tr.right = rc.right - MulDiv(H, 46, 54);
    tr.top = rc.top;
    tr.bottom = rc.bottom - 1;
    DrawTextW(dc, title ? title : L"", -1, &tr,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(dc, of);

    /* 关闭按钮 */
    {
        int bs = MulDiv(H, 24, 54);
        int bx = rc.right - pad - bs;
        int by = rc.top + (H - bs) / 2;
        RECT br;
        br.left = bx; br.right = bx + bs; br.top = by; br.bottom = by + bs;
        if (closeHot)
            SkinRoundBox(dc, br, 5, RGB(226, 86, 86), RGB(226, 86, 86));
        HPEN pen = CreatePen(PS_SOLID, 2, closeHot ? RGB(255, 255, 255) : RGB(206, 226, 246));
        HGDIOBJ op = SelectObject(dc, pen);
        int m = bs / 2;
        int d = bs / 4;
        MoveToEx(dc, bx + m - d, by + m - d, NULL);
        LineTo(dc, bx + m + d, by + m + d);
        MoveToEx(dc, bx + m + d, by + m - d, NULL);
        LineTo(dc, bx + m - d, by + m + d);
        SelectObject(dc, op);
        DeleteObject(pen);
    }
    (void)radTop;
}

/* ==================================================================
   2. 图标（每类窗口各一个，全部用 GDI 画，不依赖图片资源）
   ================================================================== */
void SkinIcon(HDC dc, int x, int y, int s, int icon, COLORREF col)
{
    if (s <= 0) return;
    int pw = (s >= 22) ? 2 : 1;
    HPEN pen = CreatePen(PS_SOLID, pw, col);
    HGDIOBJ open = SelectObject(dc, pen);
    HGDIOBJ obr = SelectObject(dc, GetStockObject(NULL_BRUSH));
    HBRUSH br = CreateSolidBrush(col);

#define IX(f) (x + (int)((f) * s + 0.5f))
#define IY(f) (y + (int)((f) * s + 0.5f))

    switch (icon)
    {
    case SKIN_IC_SHIELD:
    {
        POINT p[6];
        p[0].x = IX(0.50f); p[0].y = IY(0.05f);
        p[1].x = IX(0.92f); p[1].y = IY(0.21f);
        p[2].x = IX(0.92f); p[2].y = IY(0.53f);
        p[3].x = IX(0.50f); p[3].y = IY(0.95f);
        p[4].x = IX(0.08f); p[4].y = IY(0.53f);
        p[5].x = IX(0.08f); p[5].y = IY(0.21f);
        Polygon(dc, p, 6);
        MoveToEx(dc, IX(0.29f), IY(0.48f), NULL);
        LineTo(dc, IX(0.44f), IY(0.64f));
        LineTo(dc, IX(0.72f), IY(0.33f));
        break;
    }
    case SKIN_IC_SETTINGS:      /* 三条滑杆 */
    {
        float ly[3];
        float kx[3];
        int i;
        ly[0] = 0.30f; ly[1] = 0.50f; ly[2] = 0.70f;
        kx[0] = 0.34f; kx[1] = 0.66f; kx[2] = 0.46f;
        for (i = 0; i < 3; i++)
        {
            MoveToEx(dc, IX(0.12f), IY(ly[i]), NULL);
            LineTo(dc, IX(0.88f), IY(ly[i]));
            HGDIOBJ op2 = SelectObject(dc, GetStockObject(NULL_PEN));
            HGDIOBJ ob2 = SelectObject(dc, br);
            Ellipse(dc, IX(kx[i] - 0.085f), IY(ly[i] - 0.085f),
                        IX(kx[i] + 0.085f), IY(ly[i] + 0.085f));
            SelectObject(dc, ob2);
            SelectObject(dc, op2);
        }
        break;
    }
    case SKIN_IC_ENGINE:        /* 六角螺母 */
    {
        /* 半径 0.40、从正上方起每 60° 一个点（预置系数，避免老工具链拉 libm） */
        static const float hx[6] = { 0.000f, 0.346f, 0.346f, 0.000f, -0.346f, -0.346f };
        static const float hy[6] = { -0.400f, -0.200f, 0.200f, 0.400f, 0.200f, -0.200f };
        POINT p[6];
        int i;
        for (i = 0; i < 6; i++)
        {
            p[i].x = x + (int)(s * (0.5f + hx[i]) + 0.5f);
            p[i].y = y + (int)(s * (0.5f + hy[i]) + 0.5f);
        }
        Polygon(dc, p, 6);
        Ellipse(dc, IX(0.36f), IY(0.36f), IX(0.64f), IY(0.64f));
        break;
    }
    case SKIN_IC_SWAP:          /* 一上一下两个箭头 = 切换 */
    {
        MoveToEx(dc, IX(0.20f), IY(0.36f), NULL);
        LineTo(dc, IX(0.66f), IY(0.36f));
        MoveToEx(dc, IX(0.80f), IY(0.64f), NULL);
        LineTo(dc, IX(0.34f), IY(0.64f));
        POINT a1[3], a2[3];
        a1[0].x = IX(0.86f); a1[0].y = IY(0.36f);
        a1[1].x = IX(0.66f); a1[1].y = IY(0.26f);
        a1[2].x = IX(0.66f); a1[2].y = IY(0.46f);
        a2[0].x = IX(0.14f); a2[0].y = IY(0.64f);
        a2[1].x = IX(0.34f); a2[1].y = IY(0.54f);
        a2[2].x = IX(0.34f); a2[2].y = IY(0.74f);
        SelectObject(dc, GetStockObject(NULL_PEN));
        SelectObject(dc, br);
        Polygon(dc, a1, 3);
        Polygon(dc, a2, 3);
        SelectObject(dc, open);
        SelectObject(dc, GetStockObject(NULL_BRUSH));
        break;
    }
    case SKIN_IC_DOC:           /* 文档：折角 + 三条线 */
    {
        POINT p[5];
        p[0].x = IX(0.28f); p[0].y = IY(0.10f);
        p[1].x = IX(0.60f); p[1].y = IY(0.10f);
        p[2].x = IX(0.76f); p[2].y = IY(0.26f);
        p[3].x = IX(0.76f); p[3].y = IY(0.90f);
        p[4].x = IX(0.28f); p[4].y = IY(0.90f);
        Polygon(dc, p, 5);
        MoveToEx(dc, IX(0.60f), IY(0.10f), NULL);
        LineTo(dc, IX(0.60f), IY(0.26f));
        LineTo(dc, IX(0.76f), IY(0.26f));
        MoveToEx(dc, IX(0.38f), IY(0.44f), NULL);
        LineTo(dc, IX(0.66f), IY(0.44f));
        MoveToEx(dc, IX(0.38f), IY(0.58f), NULL);
        LineTo(dc, IX(0.66f), IY(0.58f));
        MoveToEx(dc, IX(0.38f), IY(0.72f), NULL);
        LineTo(dc, IX(0.56f), IY(0.72f));
        break;
    }
    case SKIN_IC_FOLDER:        /* 文件夹：带一个小的隔离条 */
    {
        POINT p[6];
        p[0].x = IX(0.10f); p[0].y = IY(0.74f);
        p[1].x = IX(0.10f); p[1].y = IY(0.30f);
        p[2].x = IX(0.42f); p[2].y = IY(0.30f);
        p[3].x = IX(0.50f); p[3].y = IY(0.40f);
        p[4].x = IX(0.90f); p[4].y = IY(0.40f);
        p[5].x = IX(0.90f); p[5].y = IY(0.74f);
        Polygon(dc, p, 6);
        MoveToEx(dc, IX(0.10f), IY(0.74f), NULL);
        LineTo(dc, IX(0.90f), IY(0.74f));
        MoveToEx(dc, IX(0.30f), IY(0.52f), NULL);
        LineTo(dc, IX(0.70f), IY(0.52f));
        MoveToEx(dc, IX(0.30f), IY(0.63f), NULL);
        LineTo(dc, IX(0.58f), IY(0.63f));
        break;
    }
    case SKIN_IC_DOWNLOAD:      /* 下载箭头 + 托盘 */
    {
        MoveToEx(dc, IX(0.50f), IY(0.10f), NULL);
        LineTo(dc, IX(0.50f), IY(0.54f));
        POINT a[3];
        a[0].x = IX(0.50f); a[0].y = IY(0.70f);
        a[1].x = IX(0.36f); a[1].y = IY(0.50f);
        a[2].x = IX(0.64f); a[2].y = IY(0.50f);
        SelectObject(dc, GetStockObject(NULL_PEN));
        SelectObject(dc, br);
        Polygon(dc, a, 3);
        SelectObject(dc, open);
        SelectObject(dc, GetStockObject(NULL_BRUSH));
        MoveToEx(dc, IX(0.18f), IY(0.66f), NULL);
        LineTo(dc, IX(0.18f), IY(0.86f));
        LineTo(dc, IX(0.82f), IY(0.86f));
        LineTo(dc, IX(0.82f), IY(0.66f));
        break;
    }
    case SKIN_IC_SEARCH:        /* 放大镜 */
    {
        Ellipse(dc, IX(0.12f), IY(0.10f), IX(0.66f), IY(0.64f));
        MoveToEx(dc, IX(0.60f), IY(0.60f), NULL);
        LineTo(dc, IX(0.88f), IY(0.88f));
        break;
    }
    case SKIN_IC_INFO:
    {
        Ellipse(dc, IX(0.10f), IY(0.10f), IX(0.90f), IY(0.90f));
        HGDIOBJ op2 = SelectObject(dc, GetStockObject(NULL_PEN));
        HGDIOBJ ob2 = SelectObject(dc, br);
        Ellipse(dc, IX(0.45f), IY(0.26f), IX(0.55f), IY(0.36f));
        SelectObject(dc, ob2);
        SelectObject(dc, op2);
        MoveToEx(dc, IX(0.50f), IY(0.44f), NULL);
        LineTo(dc, IX(0.50f), IY(0.74f));
        break;
    }
    case SKIN_IC_WARN:
    {
        POINT p[3];
        p[0].x = IX(0.50f); p[0].y = IY(0.08f);
        p[1].x = IX(0.94f); p[1].y = IY(0.88f);
        p[2].x = IX(0.06f); p[2].y = IY(0.88f);
        Polygon(dc, p, 3);
        MoveToEx(dc, IX(0.50f), IY(0.36f), NULL);
        LineTo(dc, IX(0.50f), IY(0.62f));
        {
            HGDIOBJ op2 = SelectObject(dc, GetStockObject(NULL_PEN));
            HGDIOBJ ob2 = SelectObject(dc, br);
            Ellipse(dc, IX(0.455f), IY(0.70f), IX(0.545f), IY(0.79f));
            SelectObject(dc, ob2);
            SelectObject(dc, op2);
        }
        break;
    }
    case SKIN_IC_QUESTION:
    case SKIN_IC_ERROR:
    {
        Ellipse(dc, IX(0.10f), IY(0.10f), IX(0.90f), IY(0.90f));
        if (icon == SKIN_IC_ERROR)
        {
            MoveToEx(dc, IX(0.32f), IY(0.32f), NULL);
            LineTo(dc, IX(0.68f), IY(0.68f));
            MoveToEx(dc, IX(0.68f), IY(0.32f), NULL);
            LineTo(dc, IX(0.32f), IY(0.68f));
        }
        else
        {
            /* 问号直接用字体画，笔画形状比手搓路径可靠 */
            HFONT f = CreateFontW(-MulDiv(s, 68, 100), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
            HGDIOBJ of = SelectObject(dc, f);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, col);
            RECT qr;
            qr.left = IX(0.18f); qr.right = IX(0.82f);
            qr.top = IY(0.14f); qr.bottom = IY(0.88f);
            DrawTextW(dc, L"?", -1, &qr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, of);
            DeleteObject(f);
        }
        break;
    }
    default:
        break;
    }

#undef IX
#undef IY

    SelectObject(dc, obr);
    SelectObject(dc, open);
    DeleteObject(br);
    DeleteObject(pen);
}

/* ==================================================================
   3. 按钮（owner-draw）
   ================================================================== */
void SkinButton(HDC dc, const RECT& rc, const wchar_t* text, int kind, int state,
                HFONT font, int rad)
{
    RECT r = rc;
    COLORREF border, fill1, fill2, txt;

    if (state == SKIN_ST_DISABLED)
    {
        fill1 = fill2 = RGB(243, 246, 250);
        border = RGB(224, 232, 242);
        txt = RGB(158, 170, 184);
    }
    else if (kind == SKIN_BTN_PRIMARY)
    {
        fill1 = (state == SKIN_ST_DOWN) ? RGB(26, 92, 178) : RGB(58, 140, 245);
        fill2 = (state == SKIN_ST_DOWN) ? RGB(20, 76, 150) : RGB(28, 96, 186);
        border = RGB(24, 86, 168);
        txt = RGB(255, 255, 255);
    }
    else if (kind == SKIN_BTN_DANGER)
    {
        fill1 = (state == SKIN_ST_DOWN) ? RGB(252, 232, 234) : (state == SKIN_ST_HOT ? RGB(255, 245, 246) : RGB(255, 255, 255));
        fill2 = fill1;
        border = RGB(233, 199, 201);
        txt = SK_RED;
    }
    else
    {
        fill1 = (state == SKIN_ST_DOWN) ? RGB(226, 238, 252) : (state == SKIN_ST_HOT ? RGB(240, 247, 255) : RGB(255, 255, 255));
        fill2 = fill1;
        border = (state == SKIN_ST_HOT) ? RGB(150, 186, 226) : RGB(198, 214, 232);
        txt = SK_TEXT;
    }

    if (fill1 == fill2)
        SkinRoundBox(dc, r, rad, fill1, border);
    else
    {
        HRGN rgn = CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, rad * 2, rad * 2);
        if (rgn)
        {
            int saved = SaveDC(dc);
            ExtSelectClipRgn(dc, rgn, RGN_COPY);
            SkinGradRect(dc, r, fill1, fill2);
            RestoreDC(dc, saved);
            DeleteObject(rgn);
        }
        else
            SkinGradRect(dc, r, fill1, fill2);

        /* 只描边，不填充 */
        HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
        HGDIOBJ op = SelectObject(dc, GetStockObject(DC_PEN));
        SetDCPenColor(dc, border);
        RoundRect(dc, r.left, r.top, r.right, r.bottom, rad * 2, rad * 2);
        SelectObject(dc, op);
        SelectObject(dc, ob);
    }

    HGDIOBJ of = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, txt);
    RECT tr = r;
    if (state == SKIN_ST_DOWN) OffsetRect(&tr, 0, 1);
    DrawTextW(dc, text ? text : L"", -1, &tr,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(dc, of);
}

/* 输入框外框：白色圆角 + 1px 描边（聚焦变蓝）。
   控件本身 2px 内缩，所以这圈边框不会被控件盖住。 */
void SkinFieldFrame(HDC dc, const RECT& rc, int rad, bool focused)
{
    SkinRoundBox(dc, rc, rad, RGB(255, 255, 255), focused ? SK_FOCUS : SK_FIELD);
}

/* ==================================================================
   4. 页签条（替代 SysTabControl32）
   ================================================================== */
static int TabTextW(HDC dc, HFONT font, const wchar_t* s)
{
    HGDIOBJ of = SelectObject(dc, font);
    SIZE sz;
    sz.cx = 0; sz.cy = 0;
    if (s) GetTextExtentPoint32W(dc, s, (int)wcslen(s), &sz);
    SelectObject(dc, of);
    return sz.cx;
}

int SkinTabStrip(HDC dc, int x, int y, int h, const wchar_t* const* labels, int n,
                 int active, HFONT font)
{
    int cx = x;
    int i;
    for (i = 0; i < n; i++)
    {
        int tw = TabTextW(dc, font, labels[i]) + 10;
        HGDIOBJ of = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, (i == active) ? SK_BLUE : SK_GRAY);
        RECT tr;
        tr.left = cx; tr.right = cx + tw;
        tr.top = y; tr.bottom = y + h - 3;
        DrawTextW(dc, labels[i], -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, of);

        if (i == active)
        {
            HBRUSH b = CreateSolidBrush(SK_FOCUS);
            RECT ur;
            ur.left = cx - 1; ur.right = cx + tw - 4;
            ur.top = y + h - 3; ur.bottom = y + h;
            FillRect(dc, &ur, b);
            DeleteObject(b);
        }
        cx += tw + 16;
    }
    return cx;
}

int SkinTabHit(int x, int y, int h, const wchar_t* const* labels, int n,
               HFONT font, int px, int py)
{
    if (py < y - 4 || py > y + h + 4) return -1;
    HDC dc = GetDC(NULL);
    int cx = x;
    int i, hit = -1;
    for (i = 0; i < n; i++)
    {
        int tw = TabTextW(dc, font, labels[i]) + 10;
        if (px >= cx - 6 && px <= cx + tw) { hit = i; break; }
        cx += tw + 16;
    }
    ReleaseDC(NULL, dc);
    return hit;
}

/* ==================================================================
   5. 列表：白底 + 浅蓝表头
   ================================================================== */
void SkinStyleList(HWND lv)
{
    if (!lv) return;
    ListView_SetBkColor(lv, RGB(255, 255, 255));
    ListView_SetTextBkColor(lv, RGB(255, 255, 255));
    ListView_SetTextColor(lv, SK_TEXT);
    SendMessageW(lv, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_DOUBLEBUFFER);
}

bool SkinListHeaderDraw(LPNMLVCUSTOMDRAW cd)
{
    if (!cd) return false;
    if (cd->nmcd.dwDrawStage != CDDS_ITEMPREPAINT) return false;

    HWND hd = cd->nmcd.hdr.hwndFrom;
    RECT rc = cd->nmcd.rc;
    HDC dc = cd->nmcd.hdc;

    HBRUSH b = CreateSolidBrush(RGB(238, 245, 253));
    FillRect(dc, &rc, b);
    DeleteObject(b);

    /* 右侧竖分隔线 */
    {
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(224, 236, 249));
        HGDIOBJ op = SelectObject(dc, pen);
        MoveToEx(dc, rc.right - 1, rc.top + 6, NULL);
        LineTo(dc, rc.right - 1, rc.bottom - 6);
        SelectObject(dc, op);
        DeleteObject(pen);
    }

    wchar_t buf[128];
    buf[0] = 0;
    HDITEMW it;
    ZeroMemory(&it, sizeof(it));
    it.mask = HDI_TEXT;
    it.pszText = buf;
    it.cchTextMax = 128;
    if (Header_GetItem(hd, (int)cd->nmcd.dwItemSpec, &it))
    {
        HGDIOBJ of = SelectObject(dc, g_fBold ? g_fBold : g_fUI);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, SK_TEXT);
        RECT tr = rc;
        tr.left += 10;
        DrawTextW(dc, buf, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(dc, of);
    }
    return true;   /* 已自绘，调用方返回 CDRF_SKIPDEFAULT */
}

/* ==================================================================
   6. 双缓冲与圆角窗口
   ================================================================== */
struct SkinBuf
{
    HDC dc;
    HBITMAP bmp;
    HGDIOBJ old;
    int w, h;
};
static const wchar_t* kBufProp = L"CgSkinBuf";
static const wchar_t* kHotProp = L"CgSkinHot";

HDC SkinPaintBegin(HWND h)
{
    RECT rc;
    GetClientRect(h, &rc);
    int w = rc.right, hgt = rc.bottom;
    if (w < 1) w = 1;
    if (hgt < 1) hgt = 1;

    SkinBuf* b = (SkinBuf*)GetPropW(h, kBufProp);
    if (!b)
    {
        b = new SkinBuf;
        b->dc = NULL; b->bmp = NULL; b->old = NULL; b->w = 0; b->h = 0;
        SetPropW(h, kBufProp, (HANDLE)b);
    }
    if (!b->dc)
    {
        HDC sc = GetDC(h);
        b->dc = CreateCompatibleDC(sc);
        ReleaseDC(h, sc);
    }
    if (b->w != w || b->h != hgt)
    {
        if (b->bmp)
        {
            SelectObject(b->dc, b->old);
            DeleteObject(b->bmp);
            b->bmp = NULL;
        }
        HDC sc = GetDC(h);
        b->bmp = CreateCompatibleBitmap(sc, w, hgt);
        ReleaseDC(h, sc);
        b->old = SelectObject(b->dc, b->bmp);
        b->w = w; b->h = hgt;
    }
    return b->dc;
}

void SkinPaintEnd(HWND h)
{
    SkinBuf* b = (SkinBuf*)GetPropW(h, kBufProp);
    if (!b || !b->dc) return;
    HDC sc = GetDC(h);
    BitBlt(sc, 0, 0, b->w, b->h, b->dc, 0, 0, SRCCOPY);
    ReleaseDC(h, sc);
}

/* 8.2.2 补：把缓冲贴到调用方给的 DC（WM_PAINT 里的 BeginPaint DC）。
   BeginPaint 的 DC 带着"只更新区 + 排除子窗口"的裁剪区，贴图不会盖住
   输入框/列表这些子窗口；以前整幅 BitBlt 到 GetDC，子窗口被偶发覆盖，
   要等鼠标移进去触发重绘才现出来。 */
void SkinPaintEndTo(HWND h, HDC target)
{
    SkinBuf* b = (SkinBuf*)GetPropW(h, kBufProp);
    if (!b || !b->dc || !target) return;
    BitBlt(target, 0, 0, b->w, b->h, b->dc, 0, 0, SRCCOPY);
}

void SkinPaintFree(HWND h)
{
    SkinBuf* b = (SkinBuf*)GetPropW(h, kBufProp);
    if (!b) return;
    if (b->bmp)
    {
        SelectObject(b->dc, b->old);
        DeleteObject(b->bmp);
    }
    if (b->dc) DeleteDC(b->dc);
    RemovePropW(h, kBufProp);
    delete b;
}

void SkinRoundWindow(HWND h, int w, int hgt, int rad)
{
    HRGN r = CreateRoundRectRgn(0, 0, w + 1, hgt + 1, rad * 2, rad * 2);
    if (r) SetWindowRgn(h, r, TRUE);
}

void SkinSetCloseHot(HWND h, bool hot)
{
    if (hot) SetPropW(h, kHotProp, (HANDLE)1);
    else RemovePropW(h, kHotProp);
}

bool SkinGetCloseHot(HWND h)
{
    return GetPropW(h, kHotProp) != NULL;
}