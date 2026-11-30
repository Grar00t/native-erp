#define COBJMACROS
#include "win.h"
#include "recovery.h"
#include "orderwin.h"
#include "dashboard.h"
#include <shlobj.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include <string.h>
#include <fpdfview.h>
#ifdef _MSC_VER
#pragma comment(                                                                                   \
    linker,                                                                                        \
    "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif

int ar = 1;
HINSTANCE instance;
HFONT ui_font;
static Store db;
static wchar_t database[MAX_PATH];
static int selected_file;
enum { PAGE_OVERVIEW, PAGE_REGISTER, PAGE_POST };
enum { NAV_HOME = 70, NAV_REGISTER, NAV_POST, NAV_COLLAPSE, CREATE_FIRST };
static const struct {
    int id;
    NativeIcon icon;
    const wchar_t *name[2];
} navigation[] = {{NAV_HOME, ICON_HOME, {L"Dashboard", L"لوحة المعلومات"}},
                  {NAV_REGISTER, ICON_REGISTER, {L"Register", L"سجل الشركة"}},
                  {NAV_POST, ICON_POST, {L"Transactions", L"المعاملات"}},
                  {63, ICON_ORDER, {L"Order reconciliation", L"تسوية أوامر الشراء"}},
                  {30, ICON_PDF, {L"PDF workspace", L"مستندات PDF"}},
                  {33, ICON_IMAGE, {L"Process image", L"معالجة الصور"}},
                  {61, ICON_RESTORE, {L"Restore workspace", L"استعادة مساحة العمل"}},
                  {31, ICON_SUPPORT, {L"Quick Assist", L"المساعدة السريعة"}}};
enum { NAV_ITEMS = sizeof navigation / sizeof navigation[0] };
static HWND root, company, search, scope, table, action, labels[5], inputs[4], submit, status, head,
    connection, language, rail[NAV_ITEMS], collapse, section, subtitle, list_title, create_first,
    tips;
static RECT list_card, form_card;
static Dashboard dashboard;
static char *current;
static int page, collapsed, rail_width, rebuilding, refreshing_workspace;
static void layout(void);
static void set_page(int next);
static const wchar_t *operations[][2] = {{L"Create company", L"إنشاء شركة"},
                                         {L"Register contract", L"تسجيل عقد"},
                                         {L"Activate contract", L"تفعيل عقد"},
                                         {L"Close contract", L"إغلاق عقد"},
                                         {L"Purchase order", L"أمر شراء"},
                                         {L"Receive goods", L"استلام بضاعة"},
                                         {L"Match vendor invoice", L"مطابقة فاتورة مورد"},
                                         {L"Post journal entry", L"ترحيل قيد"}};
static const wchar_t *scopes[][2] = {{L"All records", L"كل السجلات"},
                                     {L"Contracts", L"العقود"},
                                     {L"Purchase orders", L"أوامر الشراء"},
                                     {L"Receipts", L"الاستلام"},
                                     {L"Invoices", L"الفواتير"},
                                     {L"Ledger", L"اليومية"},
                                     {L"History", L"سجل الحركات"}};
static const wchar_t *columns[][2] = {
    {L"Register", L"السجل"},           {L"Reference", L"المرجع"}, {L"Description", L"البيان"},
    {L"State / UTC", L"الحالة / UTC"}, {L"Qty", L"الكمية"},       {L"Amount¹", L"المبلغ¹"}};
static const wchar_t *form[][4][2] = {
    {{L"Company code", L"رمز الشركة"}, {L"Company name", L"اسم الشركة"}},
    {{L"Contract reference", L"رقم العقد"},
     {L"Title", L"موضوع العقد"},
     {NULL, NULL},
     {L"Value in halalas (SAR)", L"قيمة العقد بالهللات"}},
    {{L"Draft contract reference", L"رقم العقد المسودة"}},
    {{L"Active contract reference", L"رقم العقد الساري"}},
    {{L"Order reference", L"رقم أمر الشراء"},
     {L"Item or service", L"الصنف أو الخدمة"},
     {L"Quantity", L"الكمية"},
     {L"Unit price in halalas", L"سعر الوحدة بالهللات"}},
    {{L"Receipt reference", L"رقم الاستلام"},
     {L"Purchase order reference", L"رقم أمر الشراء"},
     {L"Received quantity", L"الكمية المستلمة"}},
    {{L"Invoice reference", L"رقم الفاتورة"},
     {L"Purchase order reference", L"رقم أمر الشراء"},
     {L"Invoiced quantity", L"كمية الفاتورة"},
     {L"Unit price in halalas", L"سعر الوحدة بالهللات"}},
    {{L"Entry reference", L"رقم القيد"},
     {L"Debit account", L"الحساب المدين"},
     {L"Credit account", L"الحساب الدائن"},
     {L"Amount in halalas", L"المبلغ بالهللات"}}};
wchar_t *widen(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    wchar_t *v = n ? calloc((size_t)n, sizeof *v) : NULL;
    if (v)
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, v, n);
    return v;
}
char *utf8(const wchar_t *w) {
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, -1, NULL, 0, NULL, NULL);
    char *v = n ? malloc((size_t)n) : NULL;
    if (v)
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, -1, v, n, NULL, NULL);
    return v;
}
char *field(HWND h) {
    int n = GetWindowTextLengthW(h);
    wchar_t *w = calloc((size_t)n + 1, sizeof *w);
    if (!w)
        return NULL;
    GetWindowTextW(h, w, n + 1);
    char *v = utf8(w);
    free(w);
    return v;
}
HWND control(HWND h, const wchar_t *cls, const wchar_t *label, DWORD style, int id) {
    DWORD ex = (!wcscmp(cls, L"EDIT") ? WS_EX_CLIENTEDGE : 0);
    HWND c = CreateWindowExW(ex, cls, label, WS_CHILD | WS_VISIBLE | style, 0, 0, 1, 1, h,
                             (HMENU)(INT_PTR)id, instance, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)ui_font, TRUE);
    if (c && !wcscmp(cls, L"BUTTON") &&
        ((style & BS_TYPEMASK) == BS_PUSHBUTTON || (style & BS_TYPEMASK) == BS_DEFPUSHBUTTON))
        native_button(c, (style & BS_TYPEMASK) == BS_DEFPUSHBUTTON ? BTN_PRIMARY : BTN_PLAIN,
                      ICON_NONE, 0);
    if (c && !wcscmp(cls, L"EDIT") && (style & ES_NUMBER))
        native_field_direction(c, 1, ar);
    if (c && !wcscmp(cls, WC_LISTVIEWW)) {
        ListView_SetBkColor(c, native_color(NATIVE_CARD));
        ListView_SetTextColor(c, native_color(NATIVE_INK));
        ListView_SetTextBkColor(c, native_color(NATIVE_CARD));
    }
    return c;
}
void notice(HWND h, const wchar_t *s) {
    MessageBoxW(h, s, L"Native ERP", MB_OK | MB_ICONINFORMATION | (ar ? MB_RTLREADING : 0));
}
int choose_file(HWND owner, int save, const wchar_t *filter, const wchar_t *ext,
                wchar_t path[MAX_PATH]) {
    OPENFILENAMEW o = {0};
    o.lStructSize = sizeof o;
    o.hwndOwner = owner;
    o.lpstrFilter = filter;
    o.lpstrFile = path;
    o.nMaxFile = MAX_PATH;
    o.lpstrDefExt = ext;
    o.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
              (save ? OFN_NOREADONLYRETURN : OFN_FILEMUSTEXIST);
    return save ? GetSaveFileNameW(&o) : GetOpenFileNameW(&o);
}
static void error_db(void) {
    const wchar_t *msg = NULL;
    if (strstr(db.error, "UNIQUE"))
        msg = T(L"This reference already exists.", L"الرقم مسجل مسبقًا.");
    else if (strstr(db.error, "FOREIGN KEY") || strstr(db.error, "STATE_OR_REFERENCE"))
        msg = T(L"Check the reference and its current state.", L"تحقق من الرقم وحالة السجل.");
    else if (strstr(db.error, "RECEIPT_LIMIT"))
        msg =
            T(L"Receipt exceeds the open order quantity.", L"الكمية تتجاوز المتبقي من أمر الشراء.");
    else if (strstr(db.error, "MATCH_FAILED"))
        msg = T(L"Check the order price and the received, unbilled quantity.",
                L"راجع سعر أمر الشراء والكمية المستلمة التي لم تفوتر.");
    else if (strstr(db.error, "INVALID") || strstr(db.error, "MISSING") ||
             strstr(db.error, "OVERFLOW"))
        msg = T(L"Check required fields and integer amounts.",
                L"تحقق من الحقول المطلوبة وأدخل المبلغ بعدد صحيح من الهللات.");
    wchar_t *detail = widen(db.error);
    notice(root, msg ? msg : detail);
    free(detail);
}
static int op_index(void) {
    int i = (int)SendMessageW(action, CB_GETCURSEL, 0, 0);
    return i < 0 ? 0 : i;
}
static void form_update(void) {
    int op = op_index();
    for (int i = 0; i < 4; i++) {
        const wchar_t *name = form[op][i][ar];
        SetWindowTextW(labels[i], name ? name : L"");
        int identifier = i == 0 || i >= 2 || (i == 1 && (op == RECEIVE || op == INVOICE));
        native_field_direction(inputs[i], identifier, ar);
    }
    SetWindowTextW(submit, operations[op][ar]);
    if (status)
        layout();
}
static int company_row(void *unused, int n, const char **v) {
    (void)n;
    (void)unused;
    wchar_t *code = widen(v[0]), *name = widen(v[1]);
    if (!code || !name) {
        free(code);
        free(name);
        return 0;
    }
    wchar_t display[700];
    swprintf(display, 700, L"%ls  ·  %ls", code, name);
    free(name);
    LRESULT i = SendMessageW(company, CB_ADDSTRING, 0, (LPARAM)display);
    if (i < 0) {
        free(code);
        return 0;
    }
    SendMessageW(company, CB_SETITEMDATA, i, (LPARAM)code);
    if (current && !strcmp(current, v[0]))
        SendMessageW(company, CB_SETCURSEL, i, 0);
    return 1;
}
static void clear_companies(void) {
    int n = (int)SendMessageW(company, CB_GETCOUNT, 0, 0);
    for (int i = 0; i < n; i++)
        free((void *)SendMessageW(company, CB_GETITEMDATA, i, 0));
    SendMessageW(company, CB_RESETCONTENT, 0, 0);
}
static void select_company(void) {
    free(current);
    current = NULL;
    int i = (int)SendMessageW(company, CB_GETCURSEL, 0, 0);
    if (i >= 0)
        current = utf8((wchar_t *)SendMessageW(company, CB_GETITEMDATA, i, 0));
}
static void companies(void) {
    clear_companies();
    if (!store_companies(&db, company_row, NULL))
        error_db();
    if (SendMessageW(company, CB_GETCURSEL, 0, 0) < 0)
        SendMessageW(company, CB_SETCURSEL, 0, 0);
    select_company();
}
const wchar_t *translated(const char *s) {
    const char *keys[] = {"DRAFT", "ACTIVE",   "CLOSED",  "COMPANY", "CONTRACT", "ACTIVATE",
                          "CLOSE", "PURCHASE", "RECEIVE", "INVOICE", "JOURNAL"};
    const wchar_t *val[] = {L"مسودة",     L"ساري",      L"مغلق",      L"إنشاء شركة",
                            L"تسجيل عقد", L"تفعيل عقد", L"إغلاق عقد", L"أمر شراء",
                            L"استلام",    L"فاتورة",    L"قيد"};
    if (ar)
        for (size_t i = 0; i < sizeof keys / sizeof *keys; i++)
            if (!strcmp(s, keys[i]))
                return val[i];
    return NULL;
}
static int grid_row(void *ctx, int n, const char **v) {
    int64_t *count = ctx;
    if ((*count)++ >= 500)
        return 1;
    int kind = atoi(v[0]);
    LVITEMW row = {0};
    row.mask = LVIF_TEXT | LVIF_PARAM;
    row.lParam = kind;
    row.iItem = (int)*count - 1;
    row.pszText = (wchar_t *)scopes[kind][ar];
    int k = ListView_InsertItem(table, &row);
    for (int i = 1; i < n; i++) {
        wchar_t *w = widen(v[i]);
        const wchar_t *label = ((kind == HISTORY && i == 2) || (kind == CONTRACTS && i == 3))
                                   ? translated(v[i])
                                   : NULL;
        ListView_SetItemText(table, k, i, (wchar_t *)(label ? label : w));
        free(w);
    }
    return 1;
}
/* SQLite advances data_version on this connection when another connection commits.
   Returning from a modal window must preserve the selected row in an unchanged register. */
static int workspace_changed(void) {
    static sqlite3_int64 last_version = -1;
    sqlite3_stmt *statement = NULL;
    int changed = 1;
    if (sqlite3_prepare_v2(db.db, "PRAGMA data_version", -1, &statement, NULL) == SQLITE_OK &&
        sqlite3_step(statement) == SQLITE_ROW) {
        sqlite3_int64 version = sqlite3_column_int64(statement, 0);
        changed = version != last_version;
        last_version = version;
    }
    sqlite3_finalize(statement);
    return changed;
}
static int showing_preview(void) {
    return page == PAGE_OVERVIEW && !GetWindowTextLengthW(search) &&
           SendMessageW(scope, CB_GETCURSEL, 0, 0) == ALL;
}
static void refresh(void) {
    SendMessageW(table, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(table);
    int64_t n = 0;
    char *q = field(search);
    int ok = q != NULL;
    if (current && q)
        ok = store_search(&db, current, (enum Scope)SendMessageW(scope, CB_GETCURSEL, 0, 0), q,
                          grid_row, &n);
    free(q);
    dashboard_register_height(table);
    SendMessageW(table, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(table, NULL, TRUE);
    if (!ok) {
        SetWindowTextW(status, T(L"Register read failed", L"تعذرت قراءة السجل"));
        error_db();
        return;
    }
    wchar_t text[240];
    swprintf(text, 240,
             T(L"%lld of %lld records   ·   ¹ SAR halalas; unit price on orders and invoices",
               L"%lld من %lld سجل   ·   ¹ المبالغ بالهللات، وسعر الوحدة للأوامر والفواتير"),
             (long long)(n > 500 ? 500 : n), (long long)n);
    if (showing_preview() && dashboard.available)
        swprintf(text, 240,
                 T(L"%d of %lld references  ·  %lld of %lld register records",
                   L"%d من %lld مرجع  ·  %lld من %lld سجل"),
                 dashboard.counts.shown, (long long)dashboard.counts.references,
                 (long long)(n > 500 ? 500 : n), (long long)n);
    else if (showing_preview())
        swprintf(text, 240, L"%ls", T(L"Dashboard read failed", L"تعذرت قراءة لوحة المعلومات"));
    SetWindowTextW(status, text);
}
static void posting_error(int op, const char *order_ref) {
    int receipt_limit = op == RECEIVE && strstr(db.error, "RECEIPT_LIMIT");
    int invoice_match = op == INVOICE && strstr(db.error, "MATCH_FAILED");
    if ((!receipt_limit && !invoice_match) || !order_ref || !current) {
        error_db();
        return;
    }
    char original[sizeof db.error];
    memcpy(original, db.error, sizeof original);
    OrderStatement *order = order_read(&db, current, order_ref);
    if (!order) {
        memcpy(db.error, original, sizeof original);
        error_db();
        return;
    }
    wchar_t *ref = widen(order->reference), message[480];
    if (receipt_limit)
        swprintf(
            message, 480,
            T(L"Order %ls\nRemaining to receive %lld", L"أمر الشراء %ls\nالمتبقي للاستلام %lld"),
            ref ? ref : L"", (long long)(order->ordered - order->received));
    else
        swprintf(
            message, 480,
            T(L"Order %ls\nReceived, unbilled quantity %lld\nOrder unit price %lld halalas",
              L"أمر الشراء %ls\nالكمية المستلمة المتاحة للفوترة %lld\nسعر وحدة الأمر %lld هللة"),
            ref ? ref : L"", (long long)(order->received - order->invoiced),
            (long long)order->unit_price);
    free(ref);
    order_free(order);
    notice(root, message);
}
static void save(void) {
    int op = op_index();
    if (op != COMPANY && !current) {
        notice(root, T(L"Create a company first.", L"أنشئ شركة أولًا."));
        return;
    }
    char *v[4];
    for (int i = 0; i < 4; i++)
        v[i] = field(inputs[i]);
    int ok = v[0] && v[1] && v[2] && v[3] &&
             store_write(&db, (enum Operation)op, op == COMPANY ? v[0] : current,
                         op == COMPANY ? v[1] : v[0], v[1], v[2], v[3]);
    if (ok) {
        for (int i = 0; i < 4; i++)
            SetWindowTextW(inputs[i], L"");
        if (op == COMPANY) {
            free(current);
            current = _strdup(v[0]);
            companies();
            SendMessageW(action, CB_SETCURSEL, CONTRACT, 0);
            form_update();
        }
        dashboard_update(&dashboard, &db, current);
        layout();
        refresh();
    } else
        posting_error(op, v[1]);
    for (int i = 0; i < 4; i++)
        free(v[i]);
}
int prepare_order_document(HWND review, enum Operation op, const OrderStatement *order) {
    if (!current || strcmp(current, order->company) || (op != RECEIVE && op != INVOICE))
        return 0;
    int64_t quantity =
        op == RECEIVE ? order->ordered - order->received : order->received - order->invoiced;
    if (quantity <= 0)
        return 0;
    wchar_t *ref = widen(order->reference);
    if (!ref)
        return 0;
    for (int i = 0; i < 4; ++i) {
        if (!GetWindowTextLengthW(inputs[i]))
            continue;
        if (MessageBoxW(review,
                        T(L"Replace the unposted form with this order?",
                          L"استبدال بيانات النموذج غير المرحّل ببيانات هذا الأمر؟"),
                        L"Native ERP",
                        MB_YESNO | MB_DEFBUTTON2 | (ar ? MB_RTLREADING : 0)) != IDYES) {
            free(ref);
            return 0;
        }
        break;
    }
    wchar_t qty[32], price[32] = L"";
    swprintf(qty, 32, L"%lld", (long long)quantity);
    if (op == INVOICE)
        swprintf(price, 32, L"%lld", (long long)order->unit_price);
    set_page(PAGE_POST);
    SendMessageW(action, CB_SETCURSEL, op, 0);
    form_update();
    SetWindowTextW(inputs[0], L"");
    SetWindowTextW(inputs[1], ref);
    SetWindowTextW(inputs[2], qty);
    SetWindowTextW(inputs[3], price);
    free(ref);
    return 1;
}

static void review_order(HWND h, int index, int selection_only) {
    if (!current) {
        if (!selection_only)
            notice(h, T(L"Select a company first.", L"اختر شركة أولًا."));
        return;
    }
    wchar_t ref[513] = L"";
    LVITEMW row = {0};
    row.mask = LVIF_PARAM;
    row.iItem = index;
    if (row.iItem >= 0 && ListView_GetItem(table, &row)) {
        if (row.lParam == ORDERS) {
            ListView_GetItemText(table, row.iItem, 1, ref, 513);
        } else if (row.lParam == RECEIPTS || row.lParam == INVOICES) {
            ListView_GetItemText(table, row.iItem, 2, ref, 513);
        }
    }
    if (!selection_only || ref[0])
        order_window(h, &db, current, ref);
}
static void visible(HWND h, int show) {
    ShowWindow(h, show ? SW_SHOWNA : SW_HIDE);
}
static void layout(void) {
    if (!status)
        return;
    RECT r;
    GetClientRect(root, &r);
    int w = r.right, height = r.bottom, gap = NATIVE_GUTTER;
    if (w < 1 || height < 1)
        return;
    rail_width = collapsed ? NATIVE_RAIL_COLLAPSED_W : NATIVE_RAIL_W;
    int x = rail_width + gap, width = w - x - gap, y = NATIVE_TOPBAR_H + gap;
    native_place(head, gap, 0, 148, NATIVE_TOPBAR_H);
    int search_x = rail_width > 180 ? rail_width + gap : 164;
    int search_width = w - search_x - 300;
    if (search_width > 480)
        search_width = 480;
    native_place(search, search_x, 12, search_width, 32);
    native_place(connection, w - 268, 12, 144, 32);
    native_place(language, w - 112, 12, 96, 32);
    for (int i = 0; i < NAV_ITEMS; ++i) {
        native_place(rail[i], 8, NATIVE_TOPBAR_H + 12 + i * (NATIVE_RAIL_ITEM_H + 4),
                     rail_width - 16, NATIVE_RAIL_ITEM_H);
        native_button(rail[i], i == page ? BTN_ACTIVE : BTN_RAIL, navigation[i].icon, collapsed);
    }
    native_place(collapse, 8, height - NATIVE_RAIL_ITEM_H - 8, rail_width - 16, NATIVE_RAIL_ITEM_H);
    native_button(collapse, BTN_RAIL, collapsed ? ICON_EXPAND : ICON_COLLAPSE, collapsed);
    int picker = width >= 760 ? 232 : 176;
    native_place(company, w - gap - picker, y, picker, 280);
    native_place(section, x, y, width - picker - gap, 28);
    native_place(subtitle, x, y + 28, width - picker - gap, 20);
    int top = y + 60, bottom = height - 48;
    int overview = page == PAGE_OVERVIEW, posting = page == PAGE_POST;
    RECT kpi_row = {x, top, x + width, top};
    RECT chart = {0};
    if (overview) {
        int chart_width = width / 3 / 4 * 4;
        if (chart_width > 336)
            chart_width = 336;
        chart.right = w - gap;
        chart.left = chart.right - chart_width;
        chart.bottom = bottom;
    }
    int after_kpis = dashboard_layout(&dashboard, overview, kpi_row, &chart);
    if (overview) {
        top += after_kpis + 8;
    }
    int side = posting ? (width >= 800 ? 300 : 236) : 0;
    list_card = (RECT){x, top,
                       overview  ? chart.left - gap
                       : posting ? w - gap - side - gap
                                 : w - gap,
                       bottom};
    native_place(list_title, x + gap, top + 12, list_card.right - x - 176, 32);
    int filter_w = list_card.right - x > 444 ? 152 : 112;
    native_place(scope, list_card.right - gap - filter_w, top + 12, filter_w, 256);
    int empty = dashboard.available && dashboard.counts.workspace[DASH_COMPANIES] == 0;
    visible(create_first, overview && empty);
    if (overview && empty) {
        native_place(create_first, x + gap, top + 52, 184, 36);
    }
    int table_y = top + (overview && empty ? 100 : 52);
    native_place(table, x + gap, table_y, list_card.right - x - gap * 2, bottom - table_y - gap);
    int preview = showing_preview();
    visible(table, !preview);
    visible(dashboard.preview, preview);
    SetWindowTextW(list_title, preview ? T(L"Recent references", L"أحدث المراجع")
                                       : T(L"Company register", L"سجل الشركة"));
    if (preview) {
        int pw = list_card.right - x - gap * 2;
        native_place(dashboard.preview, x + gap, table_y, pw, bottom - table_y - gap);
        pw -= GetSystemMetrics(SM_CXVSCROLL) + 4;
        ListView_SetColumnWidth(dashboard.preview, 0, pw * 42 / 100);
        ListView_SetColumnWidth(dashboard.preview, 1, pw * 38 / 100);
        ListView_SetColumnWidth(dashboard.preview, 2, pw * 20 / 100);
    }
    const int shares[] = {17, 18, 24, 17, 9, 15};
    int table_width = list_card.right - x - gap * 2 - GetSystemMetrics(SM_CXVSCROLL) - 4;
    for (int i = 0; i < 6; ++i)
        ListView_SetColumnWidth(table, i, table_width * shares[i] / 100);
    native_place(status, x, height - 40, width, 32);
    form_card = (RECT){w - gap - side, top, w - gap, bottom};
    visible(action, posting);
    visible(labels[4], posting);
    visible(submit, posting);
    int fx = form_card.left + gap, fw = side - 2 * gap;
    if (posting) {
        native_place(labels[4], fx, top + 12, fw, 24);
        native_place(action, fx, top + 40, fw, 260);
    }
    int field_y = top + 76, op = op_index();
    for (int i = 0; i < 4; ++i) {
        int show = posting && form[op][i][ar];
        visible(labels[i], show);
        visible(inputs[i], show);
        if (!show)
            continue;
        native_place(labels[i], fx, field_y, fw, 20);
        native_place(inputs[i], fx, field_y + 20, fw, 32);
        field_y += 60;
    }
    if (posting)
        native_place(submit, fx, field_y + 4, fw, 36);
    InvalidateRect(root, NULL, FALSE);
}
static void set_page(int next) {
    page = next;
    SetWindowTextW(section, navigation[page].name[ar]);
    SetWindowTextW(subtitle, page == PAGE_OVERVIEW ? T(L"Workspace totals", L"إجماليات مساحة العمل")
                                                   : T(L"Selected company", L"الشركة المحددة"));
    if (page == PAGE_OVERVIEW)
        dashboard_update(&dashboard, &db, current);
    layout();
}
static void open_activity(HWND owner, int index) {
    if (!current || !dashboard.available || index < 0 || index >= dashboard.counts.shown)
        return;
    const DashboardActivity *entry = &dashboard.counts.recent[index];
    wchar_t *ref = widen(entry->order_ref[0] ? entry->order_ref : entry->reference);
    if (!ref)
        return;
    if (entry->order_ref[0])
        order_window(owner, &db, current, ref);
    else {
        set_page(PAGE_REGISTER);
        SendMessageW(scope, CB_SETCURSEL, HISTORY, 0);
        SetWindowTextW(search, ref);
        refresh();
        SetFocus(table);
    }
    free(ref);
}
static void support(HWND owner) {
    wchar_t explorer[MAX_PATH];
    if (!GetWindowsDirectoryW(explorer, MAX_PATH - 15))
        return;
    wcscat_s(explorer, MAX_PATH, L"\\explorer.exe");
    HINSTANCE rc =
        ShellExecuteW(owner, L"open", explorer,
                      L"shell:AppsFolder\\MicrosoftCorporationII.QuickAssist_8wekyb3d8bbwe!App",
                      NULL, SW_SHOWNORMAL);
    if ((INT_PTR)rc <= 32)
        notice(owner,
               T(L"Windows could not open Quick Assist.", L"تعذر فتح المساعدة السريعة في ويندوز."));
}
static void add_tip(HWND owner, HWND item, const wchar_t *label) {
    TOOLINFOW tip = {0};
    tip.cbSize = sizeof tip;
    tip.hwnd = owner;
    tip.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    tip.uId = (UINT_PTR)item;
    tip.lpszText = (wchar_t *)label;
    SendMessageW(tips, TTM_ADDTOOLW, 0, (LPARAM)&tip);
}
static void create_controls(HWND h) {
    status = NULL;
    root = h;
    head = control(h, L"STATIC", L"Native ERP", SS_CENTERIMAGE, 0);
    SendMessageW(head, WM_SETFONT, (WPARAM)native_font(FONT_TITLE), TRUE);
    company = control(h, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 11);
    connection =
        control(h, L"STATIC", T(L"Local workspace", L"مساحة عمل محلية"), SS_CENTERIMAGE, 0);
    language = control(h, L"BUTTON", T(L"العربية", L"English"), WS_TABSTOP, 32);
    native_button(language, BTN_CHROME, ICON_NONE, 0);
    tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL, WS_POPUP | TTS_ALWAYSTIP,
                           CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, h, NULL,
                           instance, NULL);
    for (int i = 0; i < NAV_ITEMS; ++i) {
        rail[i] = control(h, L"BUTTON", navigation[i].name[ar], WS_TABSTOP, navigation[i].id);
        add_tip(h, rail[i], navigation[i].name[ar]);
    }
    collapse =
        control(h, L"BUTTON", T(L"Collapse navigation", L"طي القائمة"), WS_TABSTOP, NAV_COLLAPSE);
    add_tip(h, collapse, T(L"Toggle navigation width", L"تبديل عرض القائمة"));
    section = control(h, L"STATIC", L"", SS_CENTERIMAGE, 0);
    SendMessageW(section, WM_SETFONT, (WPARAM)native_font(FONT_TITLE), FALSE);
    subtitle = control(h, L"STATIC", L"", SS_CENTERIMAGE, 0);
    dashboard_create(&dashboard, h);
    list_title = control(h, L"STATIC", T(L"Company register", L"سجل الشركة"), SS_CENTERIMAGE, 0);
    SendMessageW(list_title, WM_SETFONT, (WPARAM)native_font(FONT_SECTION), FALSE);
    create_first =
        control(h, L"BUTTON", operations[COMPANY][ar], WS_TABSTOP | BS_DEFPUSHBUTTON, CREATE_FIRST);
    search = control(h, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 12);
    SendMessageW(search, EM_SETCUEBANNER, TRUE,
                 (LPARAM)T(L"Search records  (Ctrl+K)", L"البحث في السجلات  (Ctrl+K)"));
    scope = control(h, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 13);
    for (int i = 0; i < 7; i++)
        SendMessageW(scope, CB_ADDSTRING, 0, (LPARAM)scopes[i][ar]);
    SendMessageW(scope, CB_SETCURSEL, 0, 0);
    table = control(h, WC_LISTVIEWW, L"",
                    LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_BORDER | WS_TABSTOP, 14);
    ListView_SetExtendedListViewStyle(table,
                                      LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    for (int i = 0; i < 6; i++) {
        LVCOLUMNW c = {0};
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.cx = 90;
        c.pszText = (wchar_t *)columns[i][ar];
        ListView_InsertColumn(table, i, &c);
    }
    labels[4] = control(h, L"STATIC", T(L"Transaction", L"المعاملة"), 0, 0);
    action = control(h, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 15);
    for (int i = 0; i < 8; i++)
        SendMessageW(action, CB_ADDSTRING, 0, (LPARAM)operations[i][ar]);
    for (int i = 0; i < 4; i++) {
        labels[i] = control(h, L"STATIC", L"", 0, 0);
        inputs[i] = control(h, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, 40 + i);
        SendMessageW(inputs[i], EM_SETLIMITTEXT, 512, 0);
    }
    submit = control(h, L"BUTTON", L"", WS_TABSTOP | BS_DEFPUSHBUTTON, 20);
    status = control(h, L"STATIC", L"", SS_CENTERIMAGE, 21);
    dashboard_register_height(table);
    (void)workspace_changed();
    companies();
    SendMessageW(action, CB_SETCURSEL, current ? CONTRACT : COMPANY, 0);
    form_update();
    set_page(page);
    if (page != PAGE_OVERVIEW)
        dashboard_update(&dashboard, &db, current);
    refresh();
}
static HMENU menu_bar(void) {
    HMENU bar = CreateMenu(), files = CreatePopupMenu(), help = CreatePopupMenu();
    HMENU workspace = CreatePopupMenu();
    AppendMenuW(workspace, MF_STRING, 60, T(L"Back up workspace…", L"نسخ مساحة العمل احتياطيًا…"));
    AppendMenuW(workspace, MF_STRING, 61, T(L"Restore workspace…", L"استعادة مساحة العمل…"));
    AppendMenuW(workspace, MF_STRING, 62, T(L"Open existing workspace…", L"فتح مساحة عمل موجودة…"));
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)workspace, T(L"Workspace", L"مساحة العمل"));
    HMENU purchasing = CreatePopupMenu();
    AppendMenuW(purchasing, MF_STRING, 63, T(L"Order reconciliation…", L"تسوية أمر الشراء…"));
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)purchasing, T(L"Purchasing", L"المشتريات"));
    AppendMenuW(files, MF_STRING, 30, T(L"PDF workspace…", L"مساحة عمل PDF…"));
    AppendMenuW(files, MF_STRING, 33, T(L"Process image…", L"معالجة صورة…"));
    AppendMenuW(help, MF_STRING, 31, T(L"Quick Assist (internet)", L"المساعدة السريعة (إنترنت)"));
    AppendMenuW(help, MF_STRING, 36, T(L"Remote Desktop (RDP)…", L"سطح المكتب البعيد (RDP)…"));
    AppendMenuW(help, MF_STRING, 34,
                T(L"Windows Remote Assistance (invitation)", L"المساعدة عن بعد بدعوة ويندوز"));
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)files, T(L"Documents", L"المستندات"));
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)help, T(L"Support", L"الدعم"));
    return bar;
}
static HWND new_root(int show);
static void paint_shell(HWND h, HDC dc) {
    RECT r;
    GetClientRect(h, &r);
    NativeBuffer b = native_buffer(dc, r);
    native_fill(b.dc, r, NATIVE_CANVAS);
    native_fill(b.dc, (RECT){0, 0, r.right, NATIVE_TOPBAR_H}, NATIVE_CHROME);
    native_fill(b.dc, (RECT){0, NATIVE_TOPBAR_H, rail_width, r.bottom}, NATIVE_CHROME);
    native_card(b.dc, list_card, NATIVE_CARD);
    if (page == PAGE_POST)
        native_card(b.dc, form_card, NATIVE_CARD);
    native_present(&b);
}
static LRESULT CALLBACK window_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE:
        create_controls(h);
        return 0;
    case WM_SIZE:
        layout();
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        paint_shell(h, dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_PRINTCLIENT:
        paint_shell(h, (HDC)w);
        return 0;
    case WM_DRAWITEM:
        if (dashboard_draw(&dashboard, (DRAWITEMSTRUCT *)l) ||
            native_draw_button((DRAWITEMSTRUCT *)l, ar))
            return TRUE;
        break;
    case WM_CTLCOLORSTATIC: {
        HWND item = (HWND)l;
        if (item == head || item == connection)
            return (LRESULT)native_surface((HDC)w, NATIVE_CHROME, NATIVE_CHROME_TEXT);
        if (item == list_title || item == labels[4])
            return (LRESULT)native_surface((HDC)w, NATIVE_CARD, NATIVE_INK);
        for (int i = 0; i < 4; ++i)
            if (item == labels[i])
                return (LRESULT)native_surface((HDC)w, NATIVE_CARD, NATIVE_INK2);
        return (LRESULT)native_surface((HDC)w, NATIVE_CANVAS,
                                       item == section ? NATIVE_INK : NATIVE_INK2);
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return (LRESULT)native_surface((HDC)w, NATIVE_CARD, NATIVE_INK);
    case WM_ACTIVATE:
        if (LOWORD(w) != WA_INACTIVE && status && !rebuilding && !refreshing_workspace &&
            workspace_changed()) {
            refreshing_workspace = 1;
            companies();
            dashboard_update(&dashboard, &db, current);
            refresh();
            layout();
            refreshing_workspace = 0;
        }
        break;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)l)->ptMinTrackSize = (POINT){896, 624};
        return 0;
    case WM_NOTIFY: {
        NMHDR *event = (NMHDR *)l;
        if (event->hwndFrom == dashboard.preview) {
            if (event->code == NM_DBLCLK || event->code == NM_RETURN) {
                int row = event->code == NM_DBLCLK
                              ? ((NMITEMACTIVATE *)l)->iItem
                              : ListView_GetNextItem(dashboard.preview, -1, LVNI_FOCUSED);
                open_activity(h, row);
                return 0;
            }
            if (event->code == NM_CUSTOMDRAW) {
                NMLVCUSTOMDRAW *draw = (NMLVCUSTOMDRAW *)l;
                if (draw->nmcd.dwDrawStage == CDDS_PREPAINT)
                    return CDRF_NOTIFYITEMDRAW;
                if (draw->nmcd.dwDrawStage == CDDS_ITEMPREPAINT)
                    return CDRF_NOTIFYSUBITEMDRAW;
                if (draw->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM) &&
                    draw->iSubItem != 1 && dashboard.available) {
                    wchar_t value[128];
                    ListView_GetItemText(dashboard.preview, (int)draw->nmcd.dwItemSpec,
                                         draw->iSubItem, value, 128);
                    return native_ltr_cell(dashboard.preview, draw, value,
                                           draw->iSubItem == 2 ? DT_RIGHT : DT_LEFT);
                }
            }
        }
        if (event->hwndFrom == table && event->code == NM_CUSTOMDRAW)
            return dashboard_register_draw(table, (NMLVCUSTOMDRAW *)l);
        if (event->hwndFrom == table && event->code == NM_DBLCLK) {
            int clicked = ((NMITEMACTIVATE *)l)->iItem;
            if (clicked >= 0)
                review_order(h, clicked, 1);
            return 0;
        }
        if (event->hwndFrom == table && event->code == NM_RETURN) {
            review_order(h, ListView_GetNextItem(table, -1, LVNI_FOCUSED), 1);
            return 0;
        }
        break;
    }
    case WM_TIMER:
        KillTimer(h, 1);
        layout();
        refresh();
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(w), ev = HIWORD(w);
        if (id >= NAV_HOME && id <= NAV_POST) {
            set_page(id - NAV_HOME);
            refresh();
        }
        if (id == NAV_COLLAPSE) {
            collapsed = !collapsed;
            SetWindowTextW(collapse, collapsed ? T(L"Expand navigation", L"توسيع القائمة")
                                               : T(L"Collapse navigation", L"طي القائمة"));
            layout();
        }
        if (id == CREATE_FIRST) {
            SendMessageW(action, CB_SETCURSEL, COMPANY, 0);
            set_page(PAGE_POST);
            form_update();
            SetFocus(inputs[0]);
        }
        if (id == 12 && ev == EN_CHANGE)
            SetTimer(h, 1, 150, NULL);
        if (id == 11 && ev == CBN_SELCHANGE) {
            select_company();
            dashboard_update(&dashboard, &db, current);
            refresh();
            layout();
        }
        if (id == 13 && ev == CBN_SELCHANGE) {
            layout();
            refresh();
        }
        if (id == 15 && ev == CBN_SELCHANGE)
            form_update();
        if (id == 20)
            save();
        if (id == 60 || id == 61)
            recovery_window(h, id == 60 ? database : NULL, NULL);
        if (id == 63)
            review_order(h, ListView_GetNextItem(table, -1, LVNI_SELECTED), 0);
        if (id == 62)
            choose_workspace(h);
        if (id == 30)
            pdf_window(h);
        if (id == 31)
            support(h);
        if (id == 33)
            image_window(h);
        if (id == 36)
            rdp_window(h);
        if (id == 34) {
            wchar_t path[MAX_PATH];
            GetSystemDirectoryW(path, MAX_PATH - 12);
            wcscat_s(path, MAX_PATH, L"\\msra.exe");
            if ((INT_PTR)ShellExecuteW(h, L"open", path, NULL, NULL, SW_SHOWNORMAL) <= 32)
                notice(h, T(L"Remote Assistance is unavailable.", L"تعذر فتح المساعدة عن بعد."));
        }
        if (id == 32) {
            for (int i = 0; i < 4; i++)
                if (GetWindowTextLengthW(inputs[i]) &&
                    MessageBoxW(h,
                                T(L"Discard the current form and switch language?",
                                  L"تجاهل الحقول غير المحفوظة وتغيير اللغة؟"),
                                L"Native ERP", MB_YESNO) != IDYES)
                    return 0;
                else if (GetWindowTextLengthW(inputs[i]))
                    break;
            clear_companies();
            rebuilding = 1;
            DestroyWindow(h);
            ar = !ar;
            new_root(SW_SHOW);
            rebuilding = 0;
        }
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        RemovePropW(h, L"NativeERP.FirstPaintQpc");
        if (!rebuilding) {
            clear_companies();
            PostQuitMessage(0);
        }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static wchar_t ini_path[MAX_PATH];
static HWND new_root(int show) {
    SetProcessDefaultLayout(ar ? LAYOUT_RTL : 0);
    RECT work;
    int width = 1280, height = 800;
    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        if (width > work.right - work.left)
            width = work.right - work.left;
        if (height > work.bottom - work.top)
            height = work.bottom - work.top;
    }
    HWND h = CreateWindowExW(ar ? WS_EX_LAYOUTRTL : 0, L"NativeERP.Main",
                             T(L"Native ERP · Company records", L"Native ERP · سجلات الشركات"),
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                             width, height, NULL, menu_bar(), instance, NULL);
    if (h) {
        native_caption(h);
        if (selected_file) {
            wchar_t title[MAX_PATH + 48];
            swprintf(title, MAX_PATH + 48,
                     T(L"Native ERP · Company records · %ls", L"Native ERP · سجلات الشركات · %ls"),
                     database);
            SetWindowTextW(h, title);
        }
        ShowWindow(h, show);
        UpdateWindow(h);
        /* Opt-in acceptance timestamp. QPC has the same time base in the harness process. */
        if (GetEnvironmentVariableW(L"NATIVE_ERP_MEASURE_PAINT", NULL, 0) && IsWindowVisible(h)) {
            LARGE_INTEGER stamp;
            RedrawWindow(h, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
            GdiFlush();
            if (QueryPerformanceCounter(&stamp))
                SetPropW(h, L"NativeERP.FirstPaintQpc", (HANDLE)(INT_PTR)stamp.QuadPart);
        }
    }
    return h;
}
int WINAPI wWinMain(HINSTANCE hi, HINSTANCE old, PWSTR command, int show) {
    (void)old;
    (void)command;
    instance = hi;
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(com))
        return 1;
    INITCOMMONCONTROLSEX cc = {sizeof cc, ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&cc);
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int recover = argv && argc == 2 && !wcscmp(argv[1], L"--recover");
    selected_file = argv && argc >= 2 && !wcscmp(argv[1], L"--workspace-file");
    wchar_t dir[MAX_PATH] = L"";
    DWORD alt = GetEnvironmentVariableW(L"NATIVE_ERP_WORKSPACE", dir, MAX_PATH);
    int has_dir = alt > 0 && alt < MAX_PATH - 40;
    if (!alt && SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, dir)) &&
        wcslen(dir) < MAX_PATH - 40) {
        wcscat_s(dir, MAX_PATH, L"\\NativeERP");
        has_dir = 1;
    }
    if (has_dir) {
        swprintf(ini_path, MAX_PATH, L"%ls\\preferences.ini", dir);
        wchar_t lang[10];
        GetPrivateProfileStringW(L"UI", L"language", L"ar", lang, 10, ini_path);
        ar = wcscmp(lang, L"en") != 0;
        if (!recover && !selected_file) {
            CreateDirectoryW(dir, NULL);
            swprintf(database, MAX_PATH, L"%ls\\records.sqlite3", dir);
        }
    }
    int valid_path = has_dir;
    if (selected_file) {
        DWORD n = argc == 3 && *argv[2] ? GetFullPathNameW(argv[2], MAX_PATH, database, NULL) : 0;
        valid_path = n > 0 && n < MAX_PATH;
    }
    const wchar_t *startup_error = NULL;
    if (!recover) {
        char *path = valid_path ? utf8(database) : NULL;
        int opened =
            path && (selected_file ? store_open_existing(&db, path) : store_open(&db, path));
        if (opened && selected_file && recovery_validate_open(db.db, NULL) != REC_OK) {
            store_close(&db);
            opened = 0;
        }
        free(path);
        if (!opened) {
            recover = 1;
            startup_error =
                T(L"Could not open the workspace. Select a backup to recover into a new file.",
                  L"تعذر فتح مساحة العمل. اختر نسخة احتياطية لاستعادتها إلى ملف جديد.");
        }
    }
    FPDF_InitLibrary();
    SetProcessDefaultLayout(ar ? LAYOUT_RTL : 0);
    if (!native_theme_init())
        return 1;
    ui_font = native_font(FONT_BODY);
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = window_proc;
    wc.hInstance = hi;
    wc.lpszClassName = L"NativeERP.Main";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hbrBackground = NULL;
    RegisterClassW(&wc);
    if (recover) {
        if (!recovery_window(NULL, NULL, startup_error))
            return 1;
    } else {
        if (!new_root(show))
            return 1;
        if (argv && argc == 2 && !selected_file)
            show_pdf_file(root, argv[1]);
    }
    if (argv)
        LocalFree(argv);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == 'K' && GetKeyState(VK_CONTROL) < 0 &&
            GetActiveWindow() == root) {
            SetFocus(search);
            SendMessageW(search, EM_SETSEL, 0, -1);
            continue;
        }
        if (!IsDialogMessageW(GetActiveWindow(), &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (ini_path[0] && !recover)
        WritePrivateProfileStringW(L"UI", L"language", ar ? L"ar" : L"en", ini_path);
    free(current);
    native_theme_close();
    FPDF_DestroyLibrary();
    store_close(&db);
    CoUninitialize();
    return 0;
}
