#ifndef CLAMAVGUARD_SKIN_H
#define CLAMAVGUARD_SKIN_H

#include <windows.h>

/* 皮肤贴图 ID：文件名固定，放在 exe 同目录的 skin 子目录 */
enum SkinId
{
    SKIN_TITLEBAR = 0,
    SKIN_PANEL,
    SKIN_BAND,
    SKIN_ROW,
    SKIN_ROW_DOWN,
    SKIN_BIG,
    SKIN_BIG_DOWN,
    SKIN_SMALL,
    SKIN_SMALL_DOWN,
    SKIN_TAB_ACTIVE,
    SKIN_TAB_NORMAL,
    SKIN_ART,
    SKIN_TOP,          /* 效果图裁出的上半部整图（logo + 标签条 + 扫描带 + 大按钮） */
    SKIN_FULL,         /* 整窗效果图底图（1942x1214，含标题栏/菜单条/页签/扫描带/白面板/状态栏） */
    SKIN_BADGE_ON,     /* 开机自启动开关：绿色对勾徽章 */
    SKIN_BADGE_OFF,    /* 开机自启动开关：红色叉号徽章 */
    SKIN_SPINNER,      /* 扫描中的旋转放大镜（半透明，取自大按钮图标） */
    SKIN_LEAF_RED,     /* 关闭自启动时：书本上那束绿叶的红色版本（覆盖底图绿叶） */
    SKIN_ARROW_UP,     /* 升级病毒库时：屏幕上层层上浮的蓝色向上箭头 */
    SKIN_BTN_GLOW,     /* 大按钮周边的白色霓虹亮边：默认不画，鼠标悬停时覆盖回去 */
    SKIN_LIFT_PC,      /* 行按钮悬停：我的电脑图标放大 + 边缘羽化版 */
    SKIN_LIFT_DOC,     /* 行按钮悬停：我的文档 */
    SKIN_LIFT_MEM,     /* 行按钮悬停：我的内存 */
    SKIN_LIFT_CUS,     /* 行按钮悬停：自定义扫描 */
    SKIN_LIFT_UPD,     /* 行按钮悬停：在线升级 */
    SKIN_LIFT_STOP,    /* 行按钮悬停：停止 */
    SKIN_TAB_SHEEN,    /* 顶部页签悬停：掠过表面的一道柔光（带透明通道） */
    SKIN_LIFT_MAG,     /* 大按钮悬停：左侧放大镜图标放大 + 边缘羽化版（只含图标，无背景） */
    SKIN_LIFT_BADGE_ON,  /* 插画徽章悬停（开启态=绿对勾）：放大 + 边缘羽化版 */
    SKIN_LIFT_BADGE_OFF, /* 插画徽章悬停（关闭态=红叉，含红叶）：放大 + 边缘羽化版 */
    SKIN_COUNT
};

/* 初始化：定位 exe\skin 目录、启动 GDI+、加载全部 PNG。
   返回 false 表示贴图不可用，调用方应退回纯自绘。 */
bool SkinInit(HINSTANCE hInst);
void SkinShutdown();
bool SkinReady();

/* 整图拉伸绘制 */
void SkinDrawStretch(HDC hdc, SkinId id, const RECT& rc);

/* 九宫格绘制（边角不拉伸，只拉伸中间），margin 以源图像素计 */
void SkinDraw9(HDC hdc, SkinId id, const RECT& rc, int margin);

/* 便捷：按当前 DPI 自动换算 margin 的九宫格 */
void SkinDrawBox(HDC hdc, SkinId id, const RECT& rc, int margin96);

/* 某张贴图是否加载成功 */
bool SkinHas(SkinId id);

/* 取贴图原始像素尺寸 */
bool SkinSize(SkinId id, int* w, int* h);

/* 扫描中的旋转放大镜：以 (cx,cy) 为圆心、d 为直径直接画在当前 hdc 上，
   angleDeg 为旋转角（度），alpha 为整体不透明度 0-255（半透明叠加）。 */
void SkinDrawSpinner(HDC hdc, int cx, int cy, int d, float angleDeg, int alpha);

/* 带整体不透明度的居中拉伸绘制（用于升级动画里的箭头） */
void SkinDrawAlpha(HDC hdc, SkinId id, int cx, int cy, int w, int h, int alpha);

/* 只画贴图的一块：src 为源图像素矩形，dst 为目标客户区矩形（用于行按钮悬停放大图标） */
void SkinDrawPart(HDC hdc, SkinId id, const RECT& dst, const RECT& src);

/* 同上，但带整体不透明度（0-255），用来把贴块边缘叠成柔和过渡 */
void SkinDrawPartAlpha(HDC hdc, SkinId id, const RECT& dst, const RECT& src, int alpha);

/* 柔和的椭圆投影：由外向内多层叠加，中心最深、边缘渐隐（行按钮悬停时图标下方的阴影） */
void SkinSoftEllipse(HDC hdc, int cx, int cy, int rx, int ry, int alphaMax);

#endif
