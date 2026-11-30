#include "theme.h"
#include <dwmapi.h>
#include <stdlib.h>

#define NATIVE_ENTRY(key, r, g, b, roles) {RGB(r, g, b), roles},
static const struct {
    COLORREF color;
    unsigned roles;
} colors[] = {NATIVE_PALETTE(NATIVE_ENTRY)};
static HFONT fonts[FONT_COUNT];

COLORREF native_color(NativeColor key) {
    return colors[key].color;
}
HFONT native_font(NativeFont key) {
    return fonts[key];
}

int native_theme_init(void) {
    const int sizes[] = {NATIVE_BASE_PX,  NATIVE_META_PX, NATIVE_SECTION_PX,
                         NATIVE_TITLE_PX, NATIVE_KPI_PX,  NATIVE_MONO_PX};
    for (int i = 0; i < FONT_COUNT; ++i) {
        int weight = i >= FONT_SECTION && i <= FONT_KPI ? FW_SEMIBOLD : FW_NORMAL;
        fonts[i] =
            CreateFontW(-sizes[i], 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, NATIVE_FONT_QUALITY, DEFAULT_PITCH,
                        i == FONT_MONO ? NATIVE_MONO_FAMILY : NATIVE_UI_FAMILY);
        if (!fonts[i]) {
            native_theme_close();
            return 0;
        }
    }
    return 1;
}
void native_theme_close(void) {
    for (int i = 0; i < FONT_COUNT; ++i) {
        DeleteObject(fonts[i]);
        fonts[i] = NULL;
    }
}
void native_caption(HWND window) {
    BOOL dark = TRUE;
    (void)DwmSetWindowAttribute(window, 20, &dark, sizeof dark);
}
void native_field_direction(HWND child, int ltr, int rtl) {
    LONG_PTR style = GetWindowLongPtrW(child, GWL_EXSTYLE);
    style &= ~(WS_EX_LAYOUTRTL | WS_EX_RTLREADING | WS_EX_RIGHT | WS_EX_LEFTSCROLLBAR);
    style |= WS_EX_NOINHERITLAYOUT;
    if (!ltr && rtl)
        style |= WS_EX_RTLREADING | WS_EX_RIGHT | WS_EX_LEFTSCROLLBAR;
    SetWindowLongPtrW(child, GWL_EXSTYLE, style);
    SendMessageW(child, WM_SETFONT, (WPARAM)native_font(ltr ? FONT_MONO : FONT_BODY), FALSE);
    SetWindowPos(child, NULL, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}
static int grid(int n) {
    return n > 0 ? n / NATIVE_UNIT * NATIVE_UNIT : 0;
}
void native_place(HWND child, int x, int y, int width, int height) {
    MoveWindow(child, grid(x), grid(y), grid(width), grid(height), TRUE);
}
NativeBuffer native_buffer(HDC target, RECT rect) {
    NativeBuffer b = {0};
    b.target = b.dc = target;
    b.bounds = rect;
    int w = rect.right - rect.left, h = rect.bottom - rect.top;
    if (w <= 0 || h <= 0)
        return b;
    HDC mem = CreateCompatibleDC(target);
    if (!mem)
        return b;
    b.bitmap = CreateCompatibleBitmap(target, w, h);
    if (!b.bitmap) {
        DeleteDC(mem);
        return b;
    }
    b.old = SelectObject(mem, b.bitmap);
    SetLayout(mem, GetLayout(target));
    SetWindowOrgEx(mem, rect.left, rect.top, NULL);
    b.dc = mem;
    return b;
}
void native_present(NativeBuffer *b) {
    if (b->dc == b->target)
        return;
    RECT r = b->bounds;
    BitBlt(b->target, r.left, r.top, r.right - r.left, r.bottom - r.top, b->dc, r.left, r.top,
           SRCCOPY);
    SelectObject(b->dc, b->old);
    DeleteObject(b->bitmap);
    DeleteDC(b->dc);
}
void native_fill(HDC dc, RECT r, NativeColor key) {
    SetDCBrushColor(dc, native_color(key));
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}
static void rounded(HDC dc, RECT r, COLORREF fill, COLORREF edge, int radius) {
    HGDIOBJ oldbrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    HGDIOBJ oldpen = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, edge);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, 2 * radius, 2 * radius);
    SelectObject(dc, oldpen);
    SelectObject(dc, oldbrush);
}
void native_card(HDC dc, RECT r, NativeColor fill) {
    rounded(dc, r, native_color(fill), native_color(NATIVE_LINE), NATIVE_CARD_RADIUS);
}
static void ring(HDC dc, RECT r, COLORREF color) {
    HGDIOBJ brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    HGDIOBJ pen = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCPenColor(dc, color);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, 2 * NATIVE_CARD_RADIUS, 2 * NATIVE_CARD_RADIUS);
    SelectObject(dc, pen);
    SelectObject(dc, brush);
}
void native_text(HDC dc, RECT r, const wchar_t *text, NativeFont font, NativeColor ink, UINT align,
                 int rtl) {
    int saved = SaveDC(dc);
    if (GetLayout(dc) & LAYOUT_RTL) {
        POINT p[2] = {{r.left, r.top}, {r.right, r.bottom}};
        LPtoDP(dc, p, 2);
        SetLayout(dc, 0);
        SetWindowOrgEx(dc, 0, 0, NULL);
        r = (RECT){p[1].x + 1, p[0].y, p[0].x + 1, p[1].y};
        if (!(align & DT_CENTER))
            align ^= DT_RIGHT;
    }
    SelectObject(dc, native_font(font));
    SetTextColor(dc, native_color((colors[ink].roles & NATIVE_TEXT) ? ink : NATIVE_INK));
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text, -1, &r,
              align | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX |
                  (rtl ? DT_RTLREADING : 0));
    RestoreDC(dc, saved);
}
LRESULT native_ltr_cell(HWND list, NMLVCUSTOMDRAW *d, const wchar_t *text, UINT align) {
    RECT r;
    int row = (int)d->nmcd.dwItemSpec;
    if (!ListView_GetSubItemRect(list, row, d->iSubItem, LVIR_BOUNDS, &r))
        return CDRF_DODEFAULT;
    if (d->iSubItem == 0)
        r.right = r.left + ListView_GetColumnWidth(list, 0);
    int selected = (ListView_GetItemState(list, row, LVIS_SELECTED) != 0);
    native_fill(d->nmcd.hdc, r, selected ? NATIVE_ACCENT : NATIVE_CARD);
    InflateRect(&r, -4, 0);
    native_text(d->nmcd.hdc, r, text, FONT_MONO, selected ? NATIVE_CHROME_TEXT : NATIVE_INK, align,
                0);
    return CDRF_SKIPDEFAULT;
}
void native_pill(HDC dc, RECT r, const wchar_t *label, NativeColor bg, NativeColor fg, int rtl) {
    rounded(dc, r, native_color(bg), native_color(bg), (r.bottom - r.top) / 2);
    native_text(dc, r, label, FONT_BODY, fg, DT_CENTER, rtl);
}
HBRUSH native_surface(HDC dc, NativeColor bg, NativeColor ink) {
    SetTextColor(dc, native_color(ink));
    SetBkColor(dc, native_color(bg));
    SetDCBrushColor(dc, native_color(bg));
    return (HBRUSH)GetStockObject(DC_BRUSH);
}

typedef struct {
    NativeButton style;
    NativeIcon icon;
    int compact, hover, down, start, alpha, target, is_default;
    ULONGLONG since;
    UINT duration;
} ButtonPaint;

static int sample(ButtonPaint *s, ULONGLONG now) {
    ULONGLONG elapsed = now - s->since;
    if (elapsed >= s->duration)
        return s->target;
    double k = 1.0 - (double)elapsed / s->duration;
    return s->target + (int)((s->start - s->target) * k * k * k);
}
static void animate(HWND h, ButtonPaint *s) {
    int target = s->down ? 255 : s->hover ? 144 : 0;
    if (s->target == target)
        return;
    ULONGLONG now = GetTickCount64();
    int was_pressed = s->target == 255;
    s->start = s->alpha = sample(s, now);
    s->target = target;
    s->since = now;
    s->duration = (s->down || was_pressed) ? NATIVE_PRESS_MS : NATIVE_HOVER_MS;
    if (!SetTimer(h, 1, NATIVE_TICK_MS, NULL))
        s->alpha = target;
    InvalidateRect(h, NULL, FALSE);
}
static LRESULT CALLBACK button_proc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id,
                                    DWORD_PTR data) {
    ButtonPaint *s = (ButtonPaint *)data;
    switch (m) {
    case WM_GETDLGCODE:
        return (DefSubclassProc(h, m, w, l) & ~(DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON)) |
               (s->is_default ? DLGC_DEFPUSHBUTTON : DLGC_UNDEFPUSHBUTTON);
    case BM_SETSTYLE:
        if ((w & BS_TYPEMASK) == BS_DEFPUSHBUTTON || (w & BS_TYPEMASK) == BS_PUSHBUTTON) {
            s->is_default = (w & BS_TYPEMASK) == BS_DEFPUSHBUTTON;
            return DefSubclassProc(h, m, (w & ~BS_TYPEMASK) | BS_OWNERDRAW, l);
        }
        break;
    case WM_MOUSEMOVE:
        if (!s->hover) {
            TRACKMOUSEEVENT track = {sizeof track, TME_LEAVE, h, 0};
            TrackMouseEvent(&track);
            s->hover = 1;
            animate(h, s);
        }
        break;
    case WM_MOUSELEAVE:
        s->hover = 0;
        animate(h, s);
        break;
    case WM_KEYDOWN:
        if (w != VK_SPACE)
            break;
        /* fall through */
    case WM_LBUTTONDOWN:
        s->down = 1;
        animate(h, s);
        break;
    case WM_KEYUP:
        if (w != VK_SPACE)
            break;
        /* fall through */
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
    case WM_CANCELMODE:
        s->down = 0;
        animate(h, s);
        break;
    case WM_TIMER:
        if (w != 1)
            break;
        s->alpha = sample(s, GetTickCount64());
        if (GetTickCount64() - s->since >= s->duration) {
            s->alpha = s->target;
            KillTimer(h, 1);
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_NCDESTROY:
        KillTimer(h, 1);
        RemoveWindowSubclass(h, button_proc, id);
        free(s);
        break;
    }
    return DefSubclassProc(h, m, w, l);
}
void native_button(HWND h, NativeButton style, NativeIcon icon, int compact) {
    DWORD_PTR data = 0;
    if (!GetWindowSubclass(h, button_proc, 1, &data)) {
        ButtonPaint *s = calloc(1, sizeof *s);
        if (!s)
            return;
        if (!SetWindowSubclass(h, button_proc, 1, (DWORD_PTR)s)) {
            free(s);
            return;
        }
        data = (DWORD_PTR)s;
        s->is_default = (GetWindowLongPtrW(h, GWL_STYLE) & BS_TYPEMASK) == BS_DEFPUSHBUTTON;
        SendMessageW(h, BM_SETSTYLE, BS_OWNERDRAW, FALSE);
    }
    ButtonPaint *s = (ButtonPaint *)data;
    s->style = style;
    s->icon = icon;
    s->compact = compact;
    InvalidateRect(h, NULL, FALSE);
}
static COLORREF blend(COLORREF a, COLORREF b, int t) {
    return RGB((GetRValue(a) * (255 - t) + GetRValue(b) * t) / 255,
               (GetGValue(a) * (255 - t) + GetGValue(b) * t) / 255,
               (GetBValue(a) * (255 - t) + GetBValue(b) * t) / 255);
}
static void stroke(HDC dc, int x, int y, int a, int b) {
    MoveToEx(dc, x, y, NULL);
    LineTo(dc, a, b);
}
void native_icon(HDC dc, NativeIcon icon, int x, int y, NativeColor color) {
    int save = SaveDC(dc);
    OffsetWindowOrgEx(dc, -x, -y, NULL);
    HPEN pen = CreatePen(PS_SOLID, 2, native_color(color));
    SelectObject(dc, pen);
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    switch (icon) {
    case ICON_HOME: {
        POINT p[] = {{1, 10}, {10, 2}, {19, 10}, {16, 10}, {16, 18}, {5, 18}, {5, 10}, {1, 10}};
        Polyline(dc, p, 8);
        break;
    }
    case ICON_REGISTER:
        Rectangle(dc, 2, 3, 19, 17);
        stroke(dc, 3, 8, 18, 8);
        stroke(dc, 7, 3, 7, 17);
        break;
    case ICON_POST:
        Rectangle(dc, 3, 3, 18, 18);
        stroke(dc, 6, 10, 15, 10);
        stroke(dc, 10, 6, 10, 15);
        break;
    case ICON_ORDER:
        Rectangle(dc, 4, 2, 17, 18);
        stroke(dc, 7, 7, 14, 7);
        stroke(dc, 7, 11, 14, 11);
        break;
    case ICON_PDF: {
        POINT p[] = {{4, 2}, {12, 2}, {17, 7}, {17, 18}, {4, 18}, {4, 2}};
        Polyline(dc, p, 6);
        stroke(dc, 7, 12, 14, 12);
        break;
    }
    case ICON_IMAGE: {
        POINT p[] = {{3, 15}, {8, 9}, {11, 12}, {14, 8}, {18, 13}};
        Rectangle(dc, 2, 3, 19, 17);
        Polyline(dc, p, 5);
        break;
    }
    case ICON_RESTORE:
        Arc(dc, 3, 3, 18, 18, 3, 10, 7, 3);
        stroke(dc, 2, 5, 2, 11);
        stroke(dc, 2, 11, 8, 11);
        break;
    case ICON_SUPPORT:
        Arc(dc, 2, 2, 18, 18, 18, 10, 2, 10);
        Rectangle(dc, 2, 10, 6, 16);
        Rectangle(dc, 14, 10, 18, 16);
        break;
    case ICON_COMPANY:
        Rectangle(dc, 3, 3, 16, 18);
        stroke(dc, 6, 7, 9, 7);
        stroke(dc, 11, 7, 14, 7);
        stroke(dc, 6, 11, 9, 11);
        stroke(dc, 11, 11, 14, 11);
        break;
    case ICON_RECEIPT:
        stroke(dc, 10, 2, 10, 13);
        stroke(dc, 5, 8, 10, 13);
        stroke(dc, 10, 13, 15, 8);
        stroke(dc, 2, 14, 2, 18);
        stroke(dc, 2, 18, 18, 18);
        stroke(dc, 18, 18, 18, 14);
        break;
    case ICON_INVOICE:
        Rectangle(dc, 4, 2, 17, 18);
        stroke(dc, 7, 6, 14, 6);
        stroke(dc, 7, 10, 14, 10);
        stroke(dc, 10, 14, 14, 14);
        break;
    case ICON_EVENT:
        Ellipse(dc, 2, 2, 18, 18);
        stroke(dc, 10, 5, 10, 10);
        stroke(dc, 10, 10, 14, 12);
        break;
    case ICON_COLLAPSE:
    case ICON_EXPAND: {
        int a = icon == ICON_COLLAPSE ? 12 : 7, b = 19 - a;
        stroke(dc, a, 4, b, 10);
        stroke(dc, b, 10, a, 16);
        break;
    }
    default:
        break;
    }
    RestoreDC(dc, save);
    DeleteObject(pen);
}
int native_draw_button(DRAWITEMSTRUCT *d, int rtl) {
    DWORD_PTR data = 0;
    if (d->CtlType != ODT_BUTTON || !GetWindowSubclass(d->hwndItem, button_proc, 1, &data))
        return 0;
    ButtonPaint *s = (ButtonPaint *)data;
    NativeBuffer b = native_buffer(d->hDC, d->rcItem);
    HDC dc = b.dc;
    int dark = s->style == BTN_RAIL || s->style == BTN_ACTIVE || s->style == BTN_CHROME;
    int active = s->style == BTN_PRIMARY || s->style == BTN_ACTIVE;
    NativeColor base = active ? NATIVE_ACCENT : dark ? NATIVE_CHROME : NATIVE_CARD;
    NativeColor fg = active ? NATIVE_CHROME_TEXT : dark ? NATIVE_RAIL_IDLE : NATIVE_INK;
    int disabled = (d->itemState & ODS_DISABLED) != 0;
    if (disabled) {
        base = NATIVE_CANVAS;
        fg = NATIVE_INK2;
    }
    native_fill(dc, d->rcItem, dark ? NATIVE_CHROME : NATIVE_CANVAS);
    COLORREF fill =
        blend(native_color(base), native_color(dark && !active ? NATIVE_CARD : NATIVE_CHROME),
              disabled ? 0 : s->alpha / 10);
    COLORREF edge = active || dark ? fill : native_color(NATIVE_INK2);
    RECT r = d->rcItem;
    rounded(dc, r, fill, edge, NATIVE_CARD_RADIUS);
    if (s->hover && !disabled)
        ring(dc, r,
             blend(edge, native_color(active ? NATIVE_CHROME_TEXT : NATIVE_ACCENT), s->alpha));
    if ((d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT)) {
        RECT focus = r;
        InflateRect(&focus, -3, -3);
        ring(dc, focus, native_color(dark || active ? NATIVE_CHROME_TEXT : NATIVE_ACCENT));
    }
    UINT align = DT_CENTER;
    if (s->icon != ICON_NONE) {
        native_icon(dc, s->icon, s->compact ? (r.right - 20) / 2 : 12, (r.bottom - 20) / 2, fg);
        r.left += 44;
        align = DT_LEFT;
    }
    if (!s->compact) {
        wchar_t label[192];
        GetWindowTextW(d->hwndItem, label, 192);
        native_text(dc, r, label, FONT_BODY, fg, align, rtl);
    }
    native_present(&b);
    return 1;
}
int native_panel_message(UINT m, WPARAM w, LPARAM l, int rtl, LRESULT *result) {
    switch (m) {
    case WM_ERASEBKGND: {
        RECT clip;
        if (GetClipBox((HDC)w, &clip) != ERROR)
            native_fill((HDC)w, clip, NATIVE_CANVAS);
        *result = 1;
        return 1;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
        *result = (LRESULT)native_surface((HDC)w, NATIVE_CANVAS, NATIVE_INK);
        return 1;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        *result = (LRESULT)native_surface((HDC)w, NATIVE_CARD, NATIVE_INK);
        return 1;
    case WM_DRAWITEM:
        if (native_draw_button((DRAWITEMSTRUCT *)l, rtl)) {
            *result = TRUE;
            return 1;
        }
        break;
    }
    return 0;
}
