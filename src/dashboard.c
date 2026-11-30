#include "dashboard.h"

#include "win.h"
#include <math.h>
#include <stdlib.h>
#include <wchar.h>

enum { FIRST_KPI = 400, CHART = FIRST_KPI + DASH_KPIS, ACTIVITY_PREVIEW };
static const wchar_t *const names[DASH_KPIS][2] = {
    {L"Companies", L"الشركات"},   {L"Contracts", L"العقود"},  {L"Orders", L"أوامر الشراء"},
    {L"Receipts", L"الاستلامات"}, {L"Invoices", L"الفواتير"}, {L"Journal entries", L"القيود"},
    {L"Events", L"الحركات"}};
static const NativeColor chart_colors[DASH_CATEGORIES] = {NATIVE_AZURE_REF, NATIVE_CHART_CYAN,
                                                          NATIVE_CHART_PURPLE, NATIVE_CHART_AMBER,
                                                          NATIVE_CHART_SLATE};

static void preview_rows(Dashboard *v) {
    HWND list = v->preview;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    for (int i = 0; i < (v->available ? v->counts.shown : 1); ++i) {
        const DashboardActivity *entry = &v->counts.recent[i];
        wchar_t *ref = v->available ? widen(entry->reference) : NULL;
        LVITEMW item = {0};
        item.mask = LVIF_TEXT;
        item.iItem = i;
        item.pszText = ref ? ref : (v->available ? L"—" : T(L"Read failed", L"تعذرت القراءة"));
        int row = ListView_InsertItem(list, &item);
        free(ref);
        if (!v->available)
            break;
        const wchar_t *action = translated(entry->action);
        wchar_t *raw = action ? NULL : widen(entry->action);
        wchar_t count[32];
        swprintf(count, 32, L"%lld", (long long)entry->events);
        ListView_SetItemText(list, row, 1, (wchar_t *)(action ? action : raw ? raw : L"—"));
        ListView_SetItemText(list, row, 2, count);
        free(raw);
    }
    dashboard_register_height(list);
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, NULL, TRUE);
}
void dashboard_create(Dashboard *v, HWND parent) {
    for (int i = 0; i < DASH_KPIS; ++i)
        v->kpis[i] = control(parent, L"STATIC", L"", SS_OWNERDRAW, FIRST_KPI + i);
    v->chart = control(parent, L"STATIC", L"", SS_OWNERDRAW, CHART);
    v->preview =
        control(parent, WC_LISTVIEWW, T(L"Recent references", L"أحدث المراجع"),
                LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, ACTIVITY_PREVIEW);
    ListView_SetExtendedListViewStyle(v->preview,
                                      LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    const wchar_t *labels[] = {T(L"Reference", L"المرجع"), T(L"Latest action", L"آخر إجراء"),
                               T(L"Events", L"الحركات")};
    for (int i = 0; i < 3; ++i) {
        LVCOLUMNW col = {0};
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = (wchar_t *)labels[i];
        col.cx = 120;
        ListView_InsertColumn(v->preview, i, &col);
    }
}
void dashboard_update(Dashboard *v, Store *store, const char *company) {
    v->available = dashboard_read(store, company, &v->counts);
    preview_rows(v);
    wchar_t text[512];
    for (int i = 0; i < DASH_KPIS; ++i) {
        if (v->available)
            swprintf(text, 512, L"%ls %lld", names[i][ar], (long long)v->counts.workspace[i]);
        else
            swprintf(text, 512, L"%ls · %ls", names[i][ar], T(L"Unavailable", L"غير متاح"));
        SetWindowTextW(v->kpis[i], text);
        InvalidateRect(v->kpis[i], NULL, FALSE);
    }
    int used =
        swprintf(text, 512, L"%ls", T(L"Company records by register", L"سجلات الشركة حسب النوع"));
    if (v->available) {
        for (int i = 0; i < DASH_CATEGORIES; ++i)
            used += swprintf(text + used, 512 - (size_t)used, L" · %ls %lld", names[i + 1][ar],
                             (long long)v->counts.company[i]);
    } else
        swprintf(text + used, 512 - (size_t)used, L" · %ls", T(L"Unavailable", L"غير متاح"));
    SetWindowTextW(v->chart, text);
    InvalidateRect(v->chart, NULL, FALSE);
}
static int columns_for(int width) {
    return width >= 7 * 108 + 6 * 8 ? 7 : 4;
}
int dashboard_layout(Dashboard *v, int show, RECT row, RECT *chart) {
    int width = row.right - row.left, cols = columns_for(width);
    for (int i = 0; i < DASH_KPIS; ++i) {
        if (show) {
            int col = i % cols, x = (width + 8) * col / cols;
            int end = (width + 8) * (col + 1) / cols - 8;
            native_place(v->kpis[i], row.left + x, row.top + (i / cols) * 80, end - x, 72);
        }
        ShowWindow(v->kpis[i], show ? SW_SHOWNA : SW_HIDE);
    }
    int height = ((DASH_KPIS + cols - 1) / cols) * 80;
    chart->top = row.top + height + 8;
    if (show)
        native_place(v->chart, chart->left, chart->top, chart->right - chart->left,
                     chart->bottom - chart->top);
    ShowWindow(v->chart, show ? SW_SHOWNA : SW_HIDE);
    return height;
}
static void kpi(HDC dc, RECT r, Dashboard *v, int i) {
    native_card(dc, r, NATIVE_CARD);
    RECT label = {r.left + 12, r.top + 8, r.right - 8, r.top + 28};
    native_text(dc, label, names[i][ar], FONT_BODY, NATIVE_INK2, DT_LEFT, ar);
    wchar_t count[32] = L"—";
    if (v->available)
        swprintf(count, 32, L"%lld", (long long)v->counts.workspace[i]);
    const NativeIcon icons[DASH_KPIS] = {ICON_COMPANY, ICON_ORDER,    ICON_POST, ICON_RECEIPT,
                                         ICON_INVOICE, ICON_REGISTER, ICON_EVENT};
    RECT value = {label.left, r.top + 28, label.right, r.bottom - 4};
    /* Preserve room for the complete integer on narrow cards. */
    if (wcslen(count) <= 5 && r.right - r.left >= 92) {
        native_icon(dc, icons[i], r.right - 32, r.bottom - 32, NATIVE_ACCENT);
        value.right = r.right - 36;
    }
    native_text(dc, value, count, FONT_KPI, NATIVE_INK, DT_LEFT, 0);
}
static void disc(HDC dc, RECT r, NativeColor color) {
    SetDCBrushColor(dc, native_color(color));
    Ellipse(dc, r.left, r.top, r.right, r.bottom);
}
static void breakdown(HDC dc, RECT r, Dashboard *v) {
    native_card(dc, r, NATIVE_CARD);
    InflateRect(&r, -NATIVE_CARD_PAD, -NATIVE_CARD_PAD);
    RECT title = {r.left, r.top, r.right, r.top + 28};
    native_text(dc, title, T(L"Records by register", L"السجلات حسب النوع"), FONT_SECTION,
                NATIVE_INK, DT_LEFT, ar);
    title.top += 28;
    title.bottom += 20;
    native_text(dc, title, T(L"Selected company", L"الشركة المحددة"), FONT_BODY, NATIVE_INK2,
                DT_LEFT, ar);
    if (!v->available) {
        r.top += 52;
        native_text(dc, r, T(L"Counts unavailable", L"تعذرت قراءة الأعداد"), FONT_BODY,
                    NATIVE_PILL_BAD_TEXT, DT_CENTER, ar);
        return;
    }
    int64_t total = 0;
    for (int i = 0; i < DASH_CATEGORIES; ++i)
        total += v->counts.company[i];
    int save = SaveDC(dc);
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(NULL_PEN));
    int top = r.top + 52;
    int diameter = (r.bottom - top - 5 * 24 - 8) / 4 * 4;
    if (diameter > 152)
        diameter = 152;
    if (diameter > r.right - r.left)
        diameter = r.right - r.left;
    if (diameter >= 48) {
        int cx = (r.left + r.right) / 2, rad = diameter / 2, cy = top + rad;
        RECT circle = {cx - rad, top, cx + rad, top + diameter};
        disc(dc, circle, NATIVE_LINE);
        const double tau = 6.2831853071795864769;
        double angle = -tau / 4;
        for (int i = 0; i < DASH_CATEGORIES; ++i) {
            int64_t count = v->counts.company[i];
            if (!count)
                continue;
            double end = angle + tau * ((double)count / (double)total);
            if (count == total)
                disc(dc, circle, chart_colors[i]);
            else {
                /* Sample the sector in logical coordinates. Mirroring then preserves its area. */
                POINT wedge[123];
                int steps = (int)ceil((end - angle) * 120 / tau);
                if (steps < 1)
                    steps = 1;
                if (steps > 120)
                    steps = 120;
                wedge[0] = (POINT){cx, cy};
                for (int j = 0; j <= steps; ++j) {
                    double a = angle + (end - angle) * j / steps;
                    wedge[j + 1] =
                        (POINT){cx + (LONG)lround(rad * cos(a)), cy + (LONG)lround(rad * sin(a))};
                }
                SetDCBrushColor(dc, native_color(chart_colors[i]));
                Polygon(dc, wedge, steps + 2);
            }
            angle = end;
        }
        RECT inner = circle;
        InflateRect(&inner, -diameter / 7, -diameter / 7);
        disc(dc, inner, NATIVE_CARD);
        wchar_t number[32];
        swprintf(number, 32, L"%lld", (long long)total);
        native_text(dc, inner, number, FONT_SECTION, NATIVE_INK, DT_CENTER, 0);
        top += diameter + 8;
    }
    for (int i = 0; i < DASH_CATEGORIES; ++i) {
        int y = top + i * 24;
        disc(dc, (RECT){r.left, y + 8, r.left + 8, y + 16}, chart_colors[i]);
        native_text(dc, (RECT){r.left + 16, y, r.right - 52, y + 24}, names[i + 1][ar], FONT_BODY,
                    NATIVE_INK, DT_LEFT, ar);
        wchar_t number[32];
        swprintf(number, 32, L"%lld", (long long)v->counts.company[i]);
        native_text(dc, (RECT){r.right - 56, y, r.right, y + 24}, number, FONT_MONO, NATIVE_INK,
                    DT_RIGHT, 0);
    }
    RestoreDC(dc, save);
}
int dashboard_draw(Dashboard *v, DRAWITEMSTRUCT *d) {
    if (d->CtlType != ODT_STATIC || d->CtlID < FIRST_KPI || d->CtlID > CHART)
        return 0;
    NativeBuffer b = native_buffer(d->hDC, d->rcItem);
    native_fill(b.dc, d->rcItem, NATIVE_CANVAS);
    if (d->CtlID == CHART)
        breakdown(b.dc, d->rcItem, v);
    else
        kpi(b.dc, d->rcItem, v, (int)d->CtlID - FIRST_KPI);
    native_present(&b);
    return 1;
}
void dashboard_register_height(HWND list) {
    HIMAGELIST images = ListView_GetImageList(list, LVSIL_SMALL);
    if (!images) {
        images = ImageList_Create(1, NATIVE_ROW_H, ILC_COLOR32, 1, 1);
        if (images)
            ListView_SetImageList(list, images, LVSIL_SMALL);
    }
    RECT row;
    int w, h;
    if (images && ListView_GetItemRect(list, 0, &row, LVIR_BOUNDS) &&
        ImageList_GetIconSize(images, &w, &h) && row.bottom - row.top != NATIVE_ROW_H) {
        int adjusted = h + NATIVE_ROW_H - (row.bottom - row.top);
        if (adjusted > 0) {
            ListView_SetImageList(list, NULL, LVSIL_SMALL);
            ImageList_SetIconSize(images, 1, adjusted);
            ListView_SetImageList(list, images, LVSIL_SMALL);
        }
    }
}
LRESULT dashboard_register_draw(HWND list, NMLVCUSTOMDRAW *v) {
    switch (v->nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT:
        v->clrText = native_color(NATIVE_INK);
        v->clrTextBk = native_color(NATIVE_CARD);
        return CDRF_NOTIFYSUBITEMDRAW;
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
        int col = v->iSubItem, row = (int)v->nmcd.dwItemSpec;
        int kind = (int)v->nmcd.lItemlParam;
        int pill = col == 3 && kind == CONTRACTS;
        int ltr = col == 1 || col >= 4 || (col == 3 && kind == HISTORY) ||
                  (col == 2 && (kind == RECEIPTS || kind == INVOICES));
        if (!pill && !ltr)
            return CDRF_DODEFAULT;
        wchar_t text[513];
        ListView_GetItemText(list, row, col, text, 513);
        if (ltr)
            return native_ltr_cell(list, v, text, col >= 4 ? DT_RIGHT : DT_LEFT);
        RECT cell;
        if (!ListView_GetSubItemRect(list, row, col, LVIR_BOUNDS, &cell))
            return CDRF_DODEFAULT;
        HDC dc = v->nmcd.hdc;
        int selected = ListView_GetItemState(list, row, LVIS_SELECTED) != 0;
        native_fill(dc, cell, selected ? NATIVE_ACCENT : NATIVE_CARD);
        InflateRect(&cell, -4, 0);
        if (pill && text[0]) {
            int draft = !wcscmp(text, L"DRAFT") || !wcscmp(text, L"مسودة");
            int active = !wcscmp(text, L"ACTIVE") || !wcscmp(text, L"ساري");
            int middle = (cell.top + cell.bottom) / 2;
            cell.top = middle - 12;
            cell.bottom = middle + 12;
            if (cell.right - cell.left > 88)
                cell.right = cell.left + 88;
            NativeColor bg = draft    ? NATIVE_PILL_WARN_BG
                             : active ? NATIVE_PILL_OK_BG
                                      : NATIVE_CANVAS;
            NativeColor fg = draft    ? NATIVE_PILL_WARN_TEXT
                             : active ? NATIVE_PILL_OK_TEXT
                                      : NATIVE_INK2;
            native_pill(dc, cell, text, bg, fg, ar);
        } else
            native_text(dc, cell, text, FONT_MONO, selected ? NATIVE_CHROME_TEXT : NATIVE_INK,
                        col >= 4 ? DT_RIGHT : DT_LEFT, 0);
        return CDRF_SKIPDEFAULT;
    }
    }
    return CDRF_DODEFAULT;
}
