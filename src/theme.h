#ifndef NATIVE_ERP_THEME_H
#define NATIVE_ERP_THEME_H

enum { NATIVE_FILL = 1, NATIVE_TEXT = 2, NATIVE_GRAPHIC = 4 };
#define NATIVE_PALETTE(X)                                                                          \
    X(CHROME, 0x0B, 0x16, 0x26, NATIVE_FILL)                                                       \
    X(CHROME_TEXT, 0xFF, 0xFF, 0xFF, NATIVE_TEXT)                                                  \
    X(RAIL_IDLE, 0xC9, 0xD4, 0xE3, NATIVE_TEXT)                                                    \
    X(CANVAS, 0xF4, 0xF7, 0xFB, NATIVE_FILL)                                                       \
    X(CARD, 0xFF, 0xFF, 0xFF, NATIVE_FILL)                                                         \
    X(INK, 0x10, 0x18, 0x28, NATIVE_TEXT)                                                          \
    X(INK2, 0x5D, 0x6B, 0x7E, NATIVE_TEXT)                                                         \
    X(LINE, 0xD7, 0xDF, 0xE9, NATIVE_GRAPHIC)                                                      \
    X(ACCENT, 0x16, 0x68, 0xDC, NATIVE_FILL | NATIVE_TEXT | NATIVE_GRAPHIC)                        \
    X(AZURE_REF, 0x1D, 0x7A, 0xEC, NATIVE_GRAPHIC)                                                 \
    X(PILL_OK_BG, 0xDC, 0xFC, 0xE7, NATIVE_FILL)                                                   \
    X(PILL_OK_TEXT, 0x16, 0x65, 0x34, NATIVE_TEXT)                                                 \
    X(PILL_WARN_BG, 0xFE, 0xF3, 0xC7, NATIVE_FILL)                                                 \
    X(PILL_WARN_TEXT, 0x92, 0x40, 0x0E, NATIVE_TEXT)                                               \
    X(PILL_BAD_BG, 0xFE, 0xE2, 0xE2, NATIVE_FILL)                                                  \
    X(PILL_BAD_TEXT, 0xB9, 0x1C, 0x1C, NATIVE_TEXT)                                                \
    X(KPI_PENDING_BG, 0xFF, 0xF7, 0xE0, NATIVE_FILL)                                               \
    X(CHART_CYAN, 0x0E, 0x9D, 0xB8, NATIVE_GRAPHIC)                                                \
    X(CHART_PURPLE, 0x7C, 0x3A, 0xED, NATIVE_GRAPHIC)                                              \
    X(CHART_AMBER, 0xD9, 0x77, 0x06, NATIVE_GRAPHIC)                                               \
    X(CHART_SLATE, 0x64, 0x74, 0x8B, NATIVE_GRAPHIC)
#define NATIVE_KEY(key, r, g, b, roles) NATIVE_##key,
typedef enum { NATIVE_PALETTE(NATIVE_KEY) NATIVE_COLOR_COUNT } NativeColor;
#undef NATIVE_KEY

#define NATIVE_GRID_METRICS(X)                                                                     \
    X(TOPBAR_H, 56)                                                                                \
    X(RAIL_W, 232) X(RAIL_COLLAPSED_W, 64) X(RAIL_ITEM_H, 44) X(ROW_H, 40) X(CARD_RADIUS, 8)       \
        X(GUTTER, 16) X(CARD_PAD, 16)
#define NATIVE_GRID_KEY(key, value) NATIVE_##key = value,
enum {
    NATIVE_UNIT = 4,
    NATIVE_GRID_METRICS(NATIVE_GRID_KEY) NATIVE_BORDER = 1,
    NATIVE_HOVER_RING = 1,
    NATIVE_FOCUS_RING = 1,
    NATIVE_META_PX = 11,
    NATIVE_BASE_PX = 14,
    NATIVE_SECTION_PX = 18,
    NATIVE_TITLE_PX = 22,
    NATIVE_KPI_PX = 27,
    NATIVE_MONO_PX = 12,
    NATIVE_HOVER_MS = 120,
    NATIVE_PRESS_MS = 100,
    NATIVE_TICK_MS = 16
};
#undef NATIVE_GRID_KEY
#define NATIVE_TYPE_RATIO 1.25
#define NATIVE_UI_FAMILY L"Segoe UI"
#define NATIVE_MONO_FAMILY L"Consolas"

#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#define NATIVE_FONT_QUALITY CLEARTYPE_QUALITY
typedef enum {
    FONT_BODY,
    FONT_META,
    FONT_SECTION,
    FONT_TITLE,
    FONT_KPI,
    FONT_MONO,
    FONT_COUNT
} NativeFont;
typedef enum { BTN_PLAIN, BTN_PRIMARY, BTN_RAIL, BTN_ACTIVE, BTN_CHROME } NativeButton;
typedef enum {
    ICON_NONE,
    ICON_HOME,
    ICON_REGISTER,
    ICON_POST,
    ICON_ORDER,
    ICON_PDF,
    ICON_IMAGE,
    ICON_RESTORE,
    ICON_SUPPORT,
    ICON_COLLAPSE,
    ICON_EXPAND,
    ICON_COMPANY,
    ICON_RECEIPT,
    ICON_INVOICE,
    ICON_EVENT
} NativeIcon;
typedef struct {
    HDC dc, target;
    HBITMAP bitmap;
    HGDIOBJ old;
    RECT bounds;
} NativeBuffer;

int native_theme_init(void);
void native_theme_close(void);
COLORREF native_color(NativeColor key);
HFONT native_font(NativeFont key);
void native_caption(HWND window);
void native_field_direction(HWND field, int ltr, int rtl);
void native_place(HWND child, int x, int y, int width, int height);
NativeBuffer native_buffer(HDC dc, RECT rect);
void native_present(NativeBuffer *buffer);
void native_fill(HDC dc, RECT rect, NativeColor key);
void native_icon(HDC dc, NativeIcon icon, int x, int y, NativeColor color);
void native_card(HDC dc, RECT rect, NativeColor fill);
void native_text(HDC dc, RECT rect, const wchar_t *text, NativeFont font, NativeColor color,
                 UINT alignment, int rtl_reading);
LRESULT native_ltr_cell(HWND list, NMLVCUSTOMDRAW *draw, const wchar_t *text, UINT align);
void native_pill(HDC dc, RECT rect, const wchar_t *text, NativeColor bg, NativeColor fg, int rtl);
void native_button(HWND button, NativeButton style, NativeIcon icon, int compact);
int native_draw_button(DRAWITEMSTRUCT *draw, int rtl);
HBRUSH native_surface(HDC dc, NativeColor bg, NativeColor ink);
int native_panel_message(UINT msg, WPARAM w, LPARAM l, int rtl, LRESULT *result);
#endif
#endif
