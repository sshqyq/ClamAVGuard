/* =====================================================================
   skin.cpp —— 位图皮肤（GDI+ 贴图，纯运行时动态加载，不依赖 gdiplus 头文件）
   Dev-C++ 自带 MinGW 3.4.2 没有 gdiplus.h / libgdiplus.a，
   所以这里只用 LoadLibrary("gdiplus.dll") + GetProcAddress 调用平 API。
   ===================================================================== */
#include "skin.h"
#include <string>
#include <windows.h>
#include <ole2.h>

/* ---------------- GDI+ 平 API 声明（手写） ---------------- */
typedef int   GpStatus;
typedef void* GpGraphics;
typedef void* GpImage;
typedef ULONG_PTR GpToken;

struct GdiplusStartupInput_
{
    UINT32 GdiplusVersion;
    void*  DebugEventCallback;
    BOOL   SuppressBackgroundThread;
    BOOL   SuppressExternalCodecs;
};

typedef GpStatus (__stdcall *PFN_Startup)(GpToken*, GdiplusStartupInput_*, void**);
typedef void     (__stdcall *PFN_Shutdown)(GpToken);
typedef GpStatus (__stdcall *PFN_CreateFromHDC)(HDC, GpGraphics*);
typedef GpStatus (__stdcall *PFN_DeleteGraphics)(GpGraphics);
typedef GpStatus (__stdcall *PFN_BitmapFromFile)(const WCHAR*, GpImage*);
typedef GpStatus (__stdcall *PFN_BitmapFromStream)(IStream*, GpImage*);
typedef GpStatus (__stdcall *PFN_DisposeImage)(GpImage);
typedef GpStatus (__stdcall *PFN_GetImageWidth)(GpImage, UINT*);
typedef GpStatus (__stdcall *PFN_GetImageHeight)(GpImage, UINT*);
typedef GpStatus (__stdcall *PFN_SetInterp)(GpGraphics, int);
typedef GpStatus (__stdcall *PFN_SetPixelOffset)(GpGraphics, int);
typedef GpStatus (__stdcall *PFN_DrawRectRectI)(GpGraphics, GpImage,
        INT, INT, INT, INT, INT, INT, INT, INT, int, void*, void*, void*);
typedef GpStatus (__stdcall *PFN_DrawRectI)(GpGraphics, GpImage, INT, INT, INT, INT);

/* --- 旋转放大镜需要的一组绘图 API --- */
typedef void* GpPen;
typedef void* GpBrush;
typedef GpStatus (__stdcall *PFN_CreatePen)(DWORD, float, int, GpPen*);
typedef GpStatus (__stdcall *PFN_DeletePen)(GpPen);
typedef GpStatus (__stdcall *PFN_CreateSolidFill)(DWORD, GpBrush*);
typedef GpStatus (__stdcall *PFN_DeleteBrush)(GpBrush);
typedef GpStatus (__stdcall *PFN_FillEllipseI)(GpGraphics, GpBrush, INT, INT, INT, INT);
typedef GpStatus (__stdcall *PFN_DrawEllipseI)(GpGraphics, GpPen, INT, INT, INT, INT);
typedef GpStatus (__stdcall *PFN_DrawLineI)(GpGraphics, GpPen, INT, INT, INT, INT);
typedef GpStatus (__stdcall *PFN_DrawArcI)(GpGraphics, GpPen, INT, INT, INT, INT, float, float);
typedef GpStatus (__stdcall *PFN_SetSmoothing)(GpGraphics, int);
typedef GpStatus (__stdcall *PFN_SetPenCap)(GpPen, int);
typedef GpStatus (__stdcall *PFN_TranslateWT)(GpGraphics, float, float, int);
typedef GpStatus (__stdcall *PFN_RotateWT)(GpGraphics, float, int);
typedef GpStatus (__stdcall *PFN_SaveG)(GpGraphics, UINT*);
typedef GpStatus (__stdcall *PFN_RestoreG)(GpGraphics, UINT);

/* --- 整图半透明叠加需要的一组 GDI+ 图像属性 API --- */
typedef void* GpImageAttr;
typedef GpStatus (__stdcall *PFN_CreateIA)(GpImageAttr*);
typedef GpStatus (__stdcall *PFN_SetIACM)(GpImageAttr, int, BOOL, const void*, const void*, int);
typedef GpStatus (__stdcall *PFN_DisposeIA)(GpImageAttr);

static HMODULE            g_gdip = NULL;static PFN_Startup        pStartup = NULL;
static PFN_Shutdown       pShutdown = NULL;
static PFN_CreateFromHDC  pFromHDC = NULL;
static PFN_DeleteGraphics pDelG = NULL;
static PFN_BitmapFromFile pFromFile = NULL;
static PFN_BitmapFromStream pFromStream = NULL;
static PFN_DisposeImage   pDispImg = NULL;
static PFN_GetImageWidth  pImgW = NULL;
static PFN_GetImageHeight pImgH = NULL;
static PFN_SetInterp      pInterp = NULL;
static PFN_SetPixelOffset pPixel = NULL;
static PFN_DrawRectRectI  pDrawRR = NULL;
static PFN_DrawRectI      pDrawR = NULL;

/* 半透明叠加 API（缺了就不画升级箭头，不影响其它功能） */
static PFN_CreateIA   pCrIA = NULL;
static PFN_SetIACM    pSetIACM = NULL;
static PFN_DisposeIA  pDelIA = NULL;

/* 放大镜绘图 API（缺任何一个就只是不画放大镜，不影响皮肤功能） */
static PFN_CreatePen       pCrPen = NULL;
static PFN_DeletePen       pDelPen = NULL;
static PFN_CreateSolidFill pCrFill = NULL;
static PFN_DeleteBrush     pDelBrush = NULL;
static PFN_FillEllipseI    pFillEl = NULL;
static PFN_DrawEllipseI    pDrawEl = NULL;
static PFN_DrawLineI       pDrawLine = NULL;
static PFN_DrawArcI        pDrawArc = NULL;
static PFN_SetSmoothing    pSetSmooth = NULL;
static PFN_SetPenCap       pSetCap = NULL;
static PFN_TranslateWT     pTransWT = NULL;
static PFN_RotateWT        pRotWT = NULL;
static PFN_SaveG           pSaveG = NULL;
static PFN_RestoreG        pRestoreG = NULL;

static GpToken g_token = 0;
static bool    g_ok = false;

static GpImage g_img[SKIN_COUNT];
static int     g_imgW[SKIN_COUNT];
static int     g_imgH[SKIN_COUNT];
static bool    g_resTried[SKIN_COUNT];
static HINSTANCE g_hInst = NULL;
static std::wstring g_dir;

/* 目标机器 DPI 缩放（96 基准）。DPI 在进程生命周期里不会变，
   这里只查一次并缓存：原来每次 SkinDraw9/SkinS 都要 GetDC(NULL)+GetDeviceCaps 一趟 */
static int g_skinDpi = 0;
static int SkinDpi()
{
    if (g_skinDpi > 0) return g_skinDpi;
    HDC hdc = GetDC(NULL);
    int dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(NULL, hdc);
    if (dpi <= 0) dpi = 96;
    g_skinDpi = dpi;
    return dpi;
}

static int SkinS(int v)
{
    return (int)((double)v * SkinDpi() / 96.0 + 0.5);
}

static const WCHAR* SkinFile(SkinId id)
{
    switch (id)
    {
    case SKIN_TITLEBAR:   return L"titlebar.png";
    case SKIN_PANEL:      return L"panel.png";
    case SKIN_BAND:       return L"band.png";
    case SKIN_ROW:        return L"row-normal.png";
    case SKIN_ROW_DOWN:   return L"row-down.png";
    case SKIN_BIG:        return L"big-normal.png";
    case SKIN_BIG_DOWN:   return L"big-down.png";
    case SKIN_SMALL:      return L"small-normal.png";
    case SKIN_SMALL_DOWN: return L"small-down.png";
    case SKIN_TAB_ACTIVE: return L"tab-active.png";
    case SKIN_TAB_NORMAL: return L"tab-normal.png";
    case SKIN_ART:        return L"art.png";
    case SKIN_TOP:        return L"toparea.png";
    case SKIN_FULL:       return L"full.png";
    case SKIN_BADGE_ON:   return L"badge-on.png";
    case SKIN_BADGE_OFF:  return L"badge-off.png";
    case SKIN_SPINNER:    return L"spinner.png";
    case SKIN_LEAF_RED:   return L"leaf-red.png";
    case SKIN_ARROW_UP:   return L"arrow-up.png";
    case SKIN_BTN_GLOW:   return L"btn-glow.png";
    case SKIN_LIFT_PC:    return L"lift-pc.png";
    case SKIN_LIFT_DOC:   return L"lift-doc.png";
    case SKIN_LIFT_MEM:   return L"lift-mem.png";
    case SKIN_LIFT_CUS:   return L"lift-cus.png";
    case SKIN_LIFT_UPD:   return L"lift-upd.png";
    case SKIN_LIFT_STOP:  return L"lift-stop.png";
    case SKIN_TAB_SHEEN:  return L"tab-sheen.png";
    case SKIN_LIFT_MAG:   return L"lift-mag.png";
    case SKIN_LIFT_BADGE_ON:  return L"lift-badge-on.png";
    case SKIN_LIFT_BADGE_OFF: return L"lift-badge-off.png";
    }
    return L"";
}

static bool LoadGdiPlus()
{
    g_gdip = LoadLibraryW(L"gdiplus.dll");
    if (!g_gdip) return false;

    pStartup  = (PFN_Startup)GetProcAddress(g_gdip, "GdiplusStartup");
    pShutdown = (PFN_Shutdown)GetProcAddress(g_gdip, "GdiplusShutdown");
    pFromHDC  = (PFN_CreateFromHDC)GetProcAddress(g_gdip, "GdipCreateFromHDC");
    pDelG     = (PFN_DeleteGraphics)GetProcAddress(g_gdip, "GdipDeleteGraphics");
    pFromFile = (PFN_BitmapFromFile)GetProcAddress(g_gdip, "GdipCreateBitmapFromFile");
    pFromStream = (PFN_BitmapFromStream)GetProcAddress(g_gdip, "GdipCreateBitmapFromStream");
    pDispImg  = (PFN_DisposeImage)GetProcAddress(g_gdip, "GdipDisposeImage");
    pImgW     = (PFN_GetImageWidth)GetProcAddress(g_gdip, "GdipGetImageWidth");
    pImgH     = (PFN_GetImageHeight)GetProcAddress(g_gdip, "GdipGetImageHeight");
    pInterp   = (PFN_SetInterp)GetProcAddress(g_gdip, "GdipSetInterpolationMode");
    pPixel    = (PFN_SetPixelOffset)GetProcAddress(g_gdip, "GdipSetPixelOffsetMode");
    pDrawRR   = (PFN_DrawRectRectI)GetProcAddress(g_gdip, "GdipDrawImageRectRectI");
    pDrawR    = (PFN_DrawRectI)GetProcAddress(g_gdip, "GdipDrawImageRectI");

    /* 半透明叠加可选组件 */
    pCrIA     = (PFN_CreateIA)GetProcAddress(g_gdip, "GdipCreateImageAttributes");
    pSetIACM  = (PFN_SetIACM)GetProcAddress(g_gdip, "GdipSetImageAttributesColorMatrix");
    pDelIA    = (PFN_DisposeIA)GetProcAddress(g_gdip, "GdipDisposeImageAttributes");

    if (!pStartup || !pShutdown || !pFromHDC || !pDelG || !pFromFile ||
        !pDispImg || !pImgW || !pImgH || !pInterp || !pPixel || !pDrawRR || !pDrawR)
        return false;

    /* 放大镜可选组件 */
    pCrPen    = (PFN_CreatePen)GetProcAddress(g_gdip, "GdipCreatePen1");
    pDelPen   = (PFN_DeletePen)GetProcAddress(g_gdip, "GdipDeletePen");
    pCrFill   = (PFN_CreateSolidFill)GetProcAddress(g_gdip, "GdipCreateSolidFill");
    pDelBrush = (PFN_DeleteBrush)GetProcAddress(g_gdip, "GdipDeleteBrush");
    pFillEl   = (PFN_FillEllipseI)GetProcAddress(g_gdip, "GdipFillEllipseI");
    pDrawEl   = (PFN_DrawEllipseI)GetProcAddress(g_gdip, "GdipDrawEllipseI");
    pDrawLine = (PFN_DrawLineI)GetProcAddress(g_gdip, "GdipDrawLineI");
    pDrawArc  = (PFN_DrawArcI)GetProcAddress(g_gdip, "GdipDrawArcI");
    pSetSmooth= (PFN_SetSmoothing)GetProcAddress(g_gdip, "GdipSetSmoothingMode");
    pSetCap   = (PFN_SetPenCap)GetProcAddress(g_gdip, "GdipSetPenStartCap");
    pTransWT  = (PFN_TranslateWT)GetProcAddress(g_gdip, "GdipTranslateWorldTransform");
    pRotWT    = (PFN_RotateWT)GetProcAddress(g_gdip, "GdipRotateWorldTransform");
    pSaveG    = (PFN_SaveG)GetProcAddress(g_gdip, "GdipSaveGraphics");
    pRestoreG = (PFN_RestoreG)GetProcAddress(g_gdip, "GdipRestoreGraphics");

    GdiplusStartupInput_ in;
    in.GdiplusVersion = 1;
    in.DebugEventCallback = NULL;
    in.SuppressBackgroundThread = FALSE;
    in.SuppressExternalCodecs = FALSE;
    return pStartup(&g_token, &in, NULL) == 0;
}

/* 资源 ID：SKIN_FULL 用 1000，其余用 2000 + SkinId（见 res\app.rc） */
static WORD SkinResId(SkinId id)
{
    return (id == SKIN_FULL) ? (WORD)1000 : (WORD)(2000 + (int)id);
}

/* 把内存里的 PNG 解码成 GDI+ 图像 */
static bool DecodePng(const void* data, DWORD size, GpImage* out)
{
    if (!data || size == 0) return false;

    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!hMem) return false;
    void* dst = GlobalLock(hMem);
    if (!dst) { GlobalFree(hMem); return false; }
    memcpy(dst, data, size);
    GlobalUnlock(hMem);

    IStream* st = NULL;
    if (FAILED(CreateStreamOnHGlobal(hMem, TRUE, &st)) || !st)
    {
        GlobalFree(hMem);
        return false;
    }
    GpImage img = NULL;
    GpStatus s = pFromStream(st, &img);
    st->Release();
    if (s != 0 || !img) return false;
    *out = img;
    return true;
}

/* 从 exe 资源里读一张贴图，全部界面图都打包在 exe 内，不再依赖 skin 目录 */
static bool LoadFromRes(HINSTANCE hInst, SkinId id)
{
    if (!hInst || !pFromStream || !pImgW || !pImgH) return false;

    HRSRC hr = FindResourceW(hInst, MAKEINTRESOURCEW(SkinResId(id)), (LPCWSTR)RT_RCDATA);
    if (!hr) return false;
    DWORD size = SizeofResource(hInst, hr);
    HGLOBAL hRes = LoadResource(hInst, hr);
    if (!hRes || size == 0) return false;
    const void* pData = LockResource(hRes);
    if (!pData) return false;

    GpImage img = NULL;
    if (!DecodePng(pData, size, &img)) return false;

    UINT w = 0, h = 0;
    pImgW(img, &w);
    pImgH(img, &h);
    g_img[id] = img;
    g_imgW[id] = (int)w;
    g_imgH[id] = (int)h;
    return true;
}

/* 回退：从 exe 同目录的 skin 子目录读 */
static bool LoadFromFile(SkinId id)
{
    if (!pFromFile || !pImgW || !pImgH) return false;
    std::wstring f = g_dir + SkinFile(id);
    if (GetFileAttributesW(f.c_str()) == INVALID_FILE_ATTRIBUTES) return false;

    GpImage img = NULL;
    if (pFromFile(f.c_str(), &img) != 0 || !img) return false;

    UINT w = 0, h = 0;
    pImgW(img, &w);
    pImgH(img, &h);
    g_img[id] = img;
    g_imgW[id] = (int)w;
    g_imgH[id] = (int)h;
    return true;
}

/* 贴图懒加载：第一次被用到时才解码，成功失败都只试一次。
   底图模式下只有 SKIN_FULL 会在启动时解码，其余按需取，启动不受拖累。 */
static bool EnsureSkin(SkinId id)
{
    if (id < 0 || id >= SKIN_COUNT) return false;
    if (g_img[id]) return true;
    if (g_resTried[id]) return false;
    g_resTried[id] = true;
    if (LoadFromRes(g_hInst, id)) return true;
    return LoadFromFile(id);
}

bool SkinInit(HINSTANCE hInst)
{
    if (g_ok) return true;

    g_hInst = hInst;

    /* exe 所在目录 + \skin（仅在资源缺失时作为回退） */
    WCHAR buf[MAX_PATH];
    GetModuleFileNameW(hInst, buf, MAX_PATH);
    WCHAR* p = wcsrchr(buf, L'\\');
    if (p) *p = 0;
    g_dir = buf;
    g_dir += L"\\skin\\";

    if (!LoadGdiPlus())
        return false;

    /* 首选：整窗底图直接从 exe 资源读。取到就说明资源齐全，
       其余贴图交给 EnsureSkin 懒加载，启动阶段只解这一张。 */
    if (EnsureSkin(SKIN_FULL))
    {
        g_ok = true;
        return true;
    }

    /* 回退：没有资源时从 skin 目录整套加载 */
    int i;
    for (i = 0; i < SKIN_COUNT; i++)
        EnsureSkin((SkinId)i);

    /* 关键图缺一张就放弃贴图，避免界面半残 */
    if (!g_img[SKIN_TITLEBAR] || !g_img[SKIN_PANEL] || !g_img[SKIN_ROW] ||
        !g_img[SKIN_BIG] || !g_img[SKIN_SMALL] || !g_img[SKIN_TAB_ACTIVE] ||
        !g_img[SKIN_TAB_NORMAL])
    {
        for (i = 0; i < SKIN_COUNT; i++)
            if (g_img[i]) { pDispImg(g_img[i]); g_img[i] = NULL; }
        return false;
    }

    g_ok = true;
    return true;
}

void SkinShutdown()
{
    int i;
    for (i = 0; i < SKIN_COUNT; i++)
        if (g_img[i]) { pDispImg(g_img[i]); g_img[i] = NULL; }
    if (g_ok && pShutdown) pShutdown(g_token);
    g_ok = false;
    /* 顺带把 gdiplus.dll 和各种函数指针清干净，重复初始化（例如换语言重建界面）时不会叠加引用计数 */
    for (i = 0; i < SKIN_COUNT; i++) g_resTried[i] = false;
    if (g_gdip) { FreeLibrary(g_gdip); g_gdip = NULL; }
    pStartup = NULL; pShutdown = NULL; pFromHDC = NULL; pDelG = NULL;
    pFromFile = NULL; pFromStream = NULL; pDispImg = NULL;
    pImgW = NULL; pImgH = NULL; pInterp = NULL; pPixel = NULL;
    pDrawRR = NULL; pDrawR = NULL;
    pCrIA = NULL; pSetIACM = NULL; pDelIA = NULL;
    pCrPen = NULL; pDelPen = NULL; pCrFill = NULL; pDelBrush = NULL;
    pFillEl = NULL; pDrawEl = NULL; pDrawLine = NULL; pDrawArc = NULL;
    pSetSmooth = NULL; pSetCap = NULL; pTransWT = NULL; pRotWT = NULL;
    pSaveG = NULL; pRestoreG = NULL;
    g_skinDpi = 0;
}

bool SkinReady()
{
    return g_ok;
}

void SkinDrawStretch(HDC hdc, SkinId id, const RECT& rc)
{
    if (!g_ok || !EnsureSkin(id)) return;
    GpGraphics g = NULL;
    if (pFromHDC(hdc, &g) != 0 || !g) return;
    pInterp(g, 7);      /* HighQualityBicubic */
    pPixel(g, 2);       /* HighQuality */
    pDrawR(g, g_img[id], rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top);
    pDelG(g);
}

void SkinDraw9(HDC hdc, SkinId id, const RECT& rc, int margin)
{
    if (!g_ok || !EnsureSkin(id)) return;
    int sw = g_imgW[id], sh = g_imgH[id];
    int dw = rc.right - rc.left, dh = rc.bottom - rc.top;
    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;

    int m = margin;
    if (m * 2 >= sw) m = sw / 2 - 1;
    if (m * 2 >= sh) m = sh / 2 - 1;
    if (m < 1) m = 1;

    /* 源图是 2x 设计稿：目标边角 = 源边角 × (dpi/96) / 2，不能随目标宽度拉伸，
       否则宽面板的圆角会被放大到几百像素 */
    int dpi = SkinDpi();

    int mx = (int)((double)m * dpi / 96.0 / 2.0 + 0.5);
    int my = mx;
    if (mx * 2 > dw) mx = dw / 2;
    if (my * 2 > dh) my = dh / 2;
    if (mx < 1) mx = 1;
    if (my < 1) my = 1;

    GpGraphics g = NULL;
    if (pFromHDC(hdc, &g) != 0 || !g) return;
    pInterp(g, 7);
    pPixel(g, 2);

    /* 源/目标 3x3 分段 */
    int sx[4], sy[4], dx[4], dy[4];
    sx[0] = 0; sx[1] = m; sx[2] = sw - m; sx[3] = sw;
    sy[0] = 0; sy[1] = m; sy[2] = sh - m; sy[3] = sh;
    dx[0] = rc.left; dx[1] = rc.left + mx; dx[2] = rc.right - mx; dx[3] = rc.right;
    dy[0] = rc.top;  dy[1] = rc.top + my;  dy[2] = rc.bottom - my; dy[3] = rc.bottom;

    int r, c;
    for (r = 0; r < 3; r++)
    {
        for (c = 0; c < 3; c++)
        {
            int swid = sx[c + 1] - sx[c];
            int shei = sy[r + 1] - sy[r];
            int dwid = dx[c + 1] - dx[c];
            int dhei = dy[r + 1] - dy[r];
            if (swid <= 0 || shei <= 0 || dwid <= 0 || dhei <= 0) continue;

            /* 相邻块各向外多取 1px 源像素并重叠 1px 目标，避免插值造成接缝 */
            int rx0 = sx[c], ry0 = sy[r], rx1 = sx[c + 1], ry1 = sy[r + 1];
            int qx0 = dx[c], qy0 = dy[r], qx1 = dx[c + 1], qy1 = dy[r + 1];
            if (c > 0) { rx0 -= 1; qx0 -= 1; }
            if (c < 2) { rx1 += 1; qx1 += 1; }
            if (r > 0) { ry0 -= 1; qy0 -= 1; }
            if (r < 2) { ry1 += 1; qy1 += 1; }

            pDrawRR(g, g_img[id], qx0, qy0, qx1 - qx0, qy1 - qy0,
                    rx0, ry0, rx1 - rx0, ry1 - ry0, 2 /*UnitPixel*/, NULL, NULL, NULL);
        }
    }
    pDelG(g);
}

void SkinDrawBox(HDC hdc, SkinId id, const RECT& rc, int margin96)
{
    if (!g_ok || !g_img[id]) return;
    /* margin96 是 96dpi 下的设计边距；源图是 2x 设计，所以直接乘 2 */
    int m = margin96 * 2;
    SkinDraw9(hdc, id, rc, m);
    (void)SkinS;
}

bool SkinHas(SkinId id)
{
    if (id < 0 || id >= SKIN_COUNT) return false;
    if (!g_ok) return false;
    return EnsureSkin(id);
}

bool SkinSize(SkinId id, int* w, int* h)
{
    if (!SkinHas(id)) return false;
    if (w) *w = g_imgW[id];
    if (h) *h = g_imgH[id];
    return true;
}

/* ------------------------------------------------------------------
   带整体不透明度的居中拉伸绘制：升级动画的上浮箭头用它做淡出。
   alpha 0-255；缺 ImageAttributes 时就退化成不透明绘制。
   ------------------------------------------------------------------ */
void SkinDrawAlpha(HDC hdc, SkinId id, int cx, int cy, int w, int h, int alpha)
{
    if (!g_ok || w <= 0 || h <= 0) return;
    if (!EnsureSkin(id)) return;
    if (!pFromHDC || !pDrawRR || !pDelG) return;

    if (alpha < 0) alpha = 0;
    if (alpha > 255) alpha = 255;
    if (alpha == 0) return;

    GpGraphics g = NULL;
    if (pFromHDC(hdc, &g) != 0 || !g) return;
    if (pInterp) pInterp(g, 7);
    if (pPixel) pPixel(g, 2);

    GpImageAttr ia = NULL;
    if (alpha < 255 && pCrIA && pSetIACM && pCrIA(&ia) == 0 && ia)
    {
        float cm[25] = { 0 };
        cm[0] = cm[6] = cm[12] = 1.0f;
        cm[18] = (float)alpha / 255.0f;     /* 第 4 行第 4 列 = alpha 缩放 */
        cm[24] = 1.0f;
        pSetIACM(ia, 0 /*ColorAdjustTypeDefault*/, TRUE, cm, NULL, 0);
    }

    int sw = g_imgW[id], sh = g_imgH[id];
    pDrawRR(g, g_img[id], cx - w / 2, cy - h / 2, w, h,
            0, 0, sw, sh, 2 /*UnitPixel*/, ia, NULL, NULL);

    if (ia && pDelIA) pDelIA(ia);
    pDelG(g);
}

/* ------------------------------------------------------------------
   只画贴图的一块：src 是源图像素坐标，dst 是目标客户区。
   行按钮悬停时，把图标连同周围一圈背景按原样放大贴回，做出"图标浮起"的效果。
   ------------------------------------------------------------------ */
void SkinDrawPart(HDC hdc, SkinId id, const RECT& dst, const RECT& src)
{
    if (!g_ok) return;
    if (!EnsureSkin(id)) return;
    if (!pFromHDC || !pDrawRR || !pDelG) return;

    int sw = src.right - src.left, sh = src.bottom - src.top;
    if (sw <= 0 || sh <= 0) return;
    if (dst.right - dst.left <= 0 || dst.bottom - dst.top <= 0) return;

    GpGraphics g = NULL;
    if (pFromHDC(hdc, &g) != 0 || !g) return;
    if (pInterp) pInterp(g, 7);
    if (pPixel) pPixel(g, 2);

    pDrawRR(g, g_img[id],
            dst.left, dst.top, dst.right - dst.left, dst.bottom - dst.top,
            src.left, src.top, sw, sh,
            2 /*UnitPixel*/, NULL, NULL, NULL);
    pDelG(g);
}

/* 同 SkinDrawPart，附加整体不透明度；用来把贴块边缘叠出渐变过渡，避免方块接缝 */
void SkinDrawPartAlpha(HDC hdc, SkinId id, const RECT& dst, const RECT& src, int alpha)
{
    if (!g_ok || !EnsureSkin(id)) return;
    if (!pFromHDC || !pDrawRR || !pDelG) return;
    int sw = src.right - src.left, sh = src.bottom - src.top;
    if (sw <= 0 || sh <= 0) return;
    if (dst.right - dst.left <= 0 || dst.bottom - dst.top <= 0) return;
    if (alpha <= 0) return;
    if (alpha > 255) alpha = 255;

    GpGraphics g = NULL;
    if (pFromHDC(hdc, &g) != 0 || !g) return;
    if (pInterp) pInterp(g, 7);
    if (pPixel) pPixel(g, 2);

    GpImageAttr ia = NULL;
    if (alpha < 255 && pCrIA && pSetIACM && pCrIA(&ia) == 0 && ia)
    {
        float cm[25] = { 0 };
        cm[0] = cm[6] = cm[12] = 1.0f;
        cm[18] = (float)alpha / 255.0f;
        cm[24] = 1.0f;
        pSetIACM(ia, 0, TRUE, cm, NULL, 0);
    }

    pDrawRR(g, g_img[id],
            dst.left, dst.top, dst.right - dst.left, dst.bottom - dst.top,
            src.left, src.top, sw, sh,
            2, ia, NULL, NULL);

    if (ia && pDelIA) pDelIA(ia);
    pDelG(g);
}

/* ------------------------------------------------------------------
   柔和椭圆投影：由大到小画多层半透明椭圆，叠出不透明度渐变，
   边缘自然收淡，避免一层死硬色的圆斑。
   ------------------------------------------------------------------ */
void SkinSoftEllipse(HDC hdc, int cx, int cy, int rx, int ry, int alphaMax)
{
    if (!g_ok || rx <= 0 || ry <= 0) return;
    if (!pFromHDC || !pCrFill || !pDelBrush || !pFillEl || !pSetSmooth || !pDelG) return;
    if (alphaMax <= 0) return;

    GpGraphics g = NULL;
    if (pFromHDC(hdc, &g) != 0 || !g) return;
    if (pSetSmooth) pSetSmooth(g, 4);   /* AntiAlias */

    const int N = 9;
    int i;
    for (i = 0; i < N; i++)
    {
        /* t=0 最大最淡，t→1 最小最深 */
        float t = (float)i / (float)(N - 1);
        float k = 1.0f - 0.55f * t;
        int a = (int)(alphaMax * (0.10f + 0.24f * t) + 0.5f);
        if (a < 1) a = 1;
        if (a > 255) a = 255;

        GpBrush br = NULL;
        if (pCrFill(((DWORD)a << 24) | (0x40u << 16) | (0x28u << 8) | 0x14u, &br) == 0 && br)
        {
            int w = (int)(rx * 2 * k + 0.5f);
            int h = (int)(ry * 2 * k + 0.5f);
            pFillEl(g, br, cx - w / 2, cy - h / 2, w, h);
            pDelBrush(br);
        }
    }
    pDelG(g);
}

/* ------------------------------------------------------------------
   扫描中的旋转放大镜：半透明放大镜 + 手柄，绕镜片中心旋转。
   直接叠加在当前 hdc 上（底图已经画好），所以看起来是"透过"界面的水印。
   ------------------------------------------------------------------ */
void SkinDrawSpinner(HDC hdc, int cx, int cy, int d, float angleDeg, int alpha)
{
    if (!g_ok || d <= 0) return;
    if (!pFromHDC || !pCrPen || !pDelPen || !pCrFill || !pDelBrush ||
        !pFillEl || !pDrawEl || !pDrawLine || !pDrawArc || !pSetSmooth ||
        !pSetCap || !pTransWT || !pRotWT || !pSaveG || !pRestoreG)
        return;

    GpGraphics g = NULL;
    if (pFromHDC(hdc, &g) != 0 || !g) return;

    pSetSmooth(g, 4);        /* AntiAlias */
    if (pInterp) pInterp(g, 7);
    if (pPixel) pPixel(g, 2);

    UINT st = 0;
    pSaveG(g, &st);
    pTransWT(g, (float)cx, (float)cy, 0);
    pRotWT(g, angleDeg, 0);

    float s  = (float)d;
    float r  = s * 0.32f;          /* 镜片半径 */
    float lw = s * 0.105f;         /* 圈线粗细（白色粗描边，与大按钮图标一致） */
    float lx = -s * 0.07f;         /* 镜片中心（右下留出手柄） */
    float ly = -s * 0.07f;

    int A = alpha;
    if (A < 0) A = 0;
    if (A > 255) A = 255;

    /* 手柄：白色粗线、圆头，从镜圈外侧斜向右下 */
    GpPen penH = NULL;
    if (pCrPen(((DWORD)A << 24) | (255u << 16) | (255u << 8) | 255u,
               lw * 1.05f, 2 /*UnitPixel*/, &penH) == 0 && penH)
    {
        pSetCap(penH, 2);   /* LineCapRound */
        pDrawLine(g, penH,
                  (INT)(lx + r * 0.78f), (INT)(ly + r * 0.78f),
                  (INT)(lx + r * 0.78f + s * 0.19f), (INT)(ly + r * 0.78f + s * 0.19f));
        pDelPen(penH);
    }

    /* 镜片内部：很淡的一层白，做出玻璃感 */
    GpBrush br = NULL;
    if (pCrFill(((DWORD)(A * 15 / 100) << 24) | (255u << 16) | (255u << 8) | 255u, &br) == 0 && br)
    {
        pFillEl(g, br, (INT)(lx - r), (INT)(ly - r), (INT)(r * 2), (INT)(r * 2));
        pDelBrush(br);
    }

    /* 镜圈：白色粗描边 */
    GpPen pen = NULL;
    if (pCrPen(((DWORD)A << 24) | (255u << 16) | (255u << 8) | 255u, lw, 2, &pen) == 0 && pen)
    {
        pDrawEl(g, pen, (INT)(lx - r), (INT)(ly - r), (INT)(r * 2), (INT)(r * 2));
        pDelPen(pen);
    }

    pRestoreG(g, st);
    pDelG(g);
}

