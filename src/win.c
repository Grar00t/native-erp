#define COBJMACROS
#include "win.h"
#include "recovery.h"
#include "orderwin.h"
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
static HWND root, company, search, scope, table, action, labels[5], inputs[4], submit, status, head,
    tools[3];
static char *current;
static HFONT title_font;
static HBRUSH header_brush, panel_brush, window_brush;
static void layout(void);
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
        ShowWindow(labels[i], name ? SW_SHOW : SW_HIDE);
        ShowWindow(inputs[i], name ? SW_SHOW : SW_HIDE);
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
static const wchar_t *translated(const char *s) {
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
    int *count = ctx;
    if ((*count)++ >= 500)
        return 1;
    int kind = atoi(v[0]);
    LVITEMW row = {0};
    row.mask = LVIF_TEXT | LVIF_PARAM;
    row.lParam = kind;
    row.iItem = *count - 1;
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
static void refresh(void) {
    SendMessageW(table, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(table);
    int n = 0;
    char *q = field(search);
    int ok = 1;
    if (current && q)
        ok = store_search(&db, current, (enum Scope)SendMessageW(scope, CB_GETCURSEL, 0, 0), q,
                          grid_row, &n);
    free(q);
    SendMessageW(table, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(table, NULL, TRUE);
    if (!ok) {
        error_db();
        return;
    }
    wchar_t text[240];
    swprintf(text, 240,
             T(L"%d of %d records   ·   ¹ SAR halalas; unit price on orders and invoices",
               L"%d من %d سجل   ·   ¹ المبالغ بالهللات، وسعر الوحدة للأوامر والفواتير"),
             n > 500 ? 500 : n, n);
    SetWindowTextW(
        status,
        current ? text : T(L"Create your first company to start.", L"أنشئ شركتك الأولى للبدء."));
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
        swprintf(message, 480, T(L"Order %ls\nRemaining to receive %lld",
                                 L"أمر الشراء %ls\nالمتبقي للاستلام %lld"),
                 ref ? ref : L"", (long long)(order->ordered - order->received));
    else
        swprintf(message, 480,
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
        refresh();
    } else
        posting_error(op, v[1]);
    for (int i = 0; i < 4; i++)
        free(v[i]);
}
int prepare_order_document(HWND review, enum Operation op, const OrderStatement *order) {
    if (!current || strcmp(current, order->company) || (op != RECEIVE && op != INVOICE))
        return 0;
    int64_t quantity = op == RECEIVE ? order->ordered - order->received
                                     : order->received - order->invoiced;
    if (quantity <= 0) return 0;
    wchar_t *ref = widen(order->reference);
    if (!ref) return 0;
    for (int i = 0; i < 4; ++i) {
        if (!GetWindowTextLengthW(inputs[i])) continue;
        if (MessageBoxW(review, T(L"Replace the unposted form with this order?",
                                  L"استبدال بيانات النموذج غير المرحّل ببيانات هذا الأمر؟"),
                        L"Native ERP", MB_YESNO | MB_DEFBUTTON2 | (ar ? MB_RTLREADING : 0)) != IDYES) {
            free(ref);
            return 0;
        }
        break;
    }
    wchar_t qty[32], price[32] = L"";
    swprintf(qty, 32, L"%lld", (long long)quantity);
    if (op == INVOICE) swprintf(price, 32, L"%lld", (long long)order->unit_price);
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
        if (!selection_only) notice(h, T(L"Select a company first.", L"اختر شركة أولًا."));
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
    if (!selection_only || ref[0]) order_window(h, &db, current, ref);
}
static void place(HWND c, int x, int y, int w, int h) {
    MoveWindow(c, x, y, w, h, TRUE);
}
static void layout(void) {
    RECT r;
    GetClientRect(root, &r);
    int w = r.right, h = r.bottom, side = w / 3;
    if (side > 360)
        side = 360;
    int mainw = w - side - 52, x = mainw + 34;
    place(head, 18, 14, 170, 28);
    place(company, 196, 12, w - 540, 320);
    for (int i = 0; i < 3; i++)
        place(tools[i], w - 330 + i * 104, 10, 100, 30);
    place(search, 18, 61, mainw - 180, 31);
    place(scope, mainw - 153, 61, 171, 290);
    place(table, 18, 107, mainw, h - 167);
    place(status, 18, h - 45, w - 36, 32);
    place(labels[4], x, 60, side, 24);
    place(action, x, 88, side, 290);
    int y = 139, op = op_index();
    for (int i = 0; i < 4; i++) {
        if (!form[op][i][ar])
            continue;
        place(labels[i], x, y, side, 22);
        place(inputs[i], x, y + 24, side, 31);
        y += 72;
    }
    place(submit, x, y + 6, side, 35);
    int shares[] = {17, 18, 24, 17, 9, 15};
    for (int i = 0; i < 6; i++)
        ListView_SetColumnWidth(table, i, (mainw - 20) * shares[i] / 100);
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
static void create_controls(HWND h) {
    status = NULL;
    root = h;
    head = control(h, L"STATIC", L"Native ERP", SS_CENTERIMAGE, 0);
    SendMessageW(head, WM_SETFONT, (WPARAM)title_font, TRUE);
    company = control(h, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 11);
    tools[0] = control(h, L"BUTTON", L"PDF", WS_TABSTOP, 30);
    tools[1] = control(h, L"BUTTON", T(L"Support", L"دعم عن بعد"), WS_TABSTOP, 31);
    tools[2] = control(h, L"BUTTON", T(L"العربية", L"English"), WS_TABSTOP, 32);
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
    status = control(h, L"STATIC", L"", 0, 0);
    companies();
    SendMessageW(action, CB_SETCURSEL, current ? CONTRACT : COMPANY, 0);
    form_update();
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
static int rebuilding;
static HWND new_root(int show);
static LRESULT CALLBACK window_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE:
        create_controls(h);
        return 0;
    case WM_SIZE:
        layout();
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_ERASEBKGND: {
        RECT frame;
        GetClientRect(h, &frame);
        HDC dc = (HDC)w;
        FillRect(dc, &frame, window_brush);
        int side = frame.right / 3;
        if (side > 360)
            side = 360;
        RECT pane = {frame.right - side - 29, 48, frame.right, frame.bottom - 51};
        FillRect(dc, &pane, panel_brush);
        RECT top = {0, 0, frame.right, 48};
        FillRect(dc, &top, header_brush);
        return 1;
    }
    case WM_CTLCOLORSTATIC: {
        HWND item = (HWND)l;
        HDC dc = (HDC)w;
        SetBkMode(dc, TRANSPARENT);
        HBRUSH brush = window_brush;
        COLORREF color = RGB(28, 49, 64);
        if (item == head) {
            brush = header_brush;
            color = RGB(255, 255, 255);
        }
        for (int i = 0; i < 5; i++)
            if (item == labels[i])
                brush = panel_brush;
        SetTextColor(dc, color);
        return (LRESULT)brush;
    }

    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)l)->ptMinTrackSize = (POINT){830, 580};
        return 0;
    case WM_NOTIFY: {
        NMHDR *event = (NMHDR *)l;
        if (event->hwndFrom == table && event->code == NM_DBLCLK) {
            int clicked = ((NMITEMACTIVATE *)l)->iItem;
            if (clicked >= 0) review_order(h, clicked, 1);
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
        refresh();
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(w), ev = HIWORD(w);
        if (id == 12 && ev == EN_CHANGE)
            SetTimer(h, 1, 150, NULL);
        if (id == 11 && ev == CBN_SELCHANGE) {
            select_company();
            refresh();
        }
        if (id == 13 && ev == CBN_SELCHANGE)
            refresh();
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
    HWND h = CreateWindowExW(ar ? WS_EX_LAYOUTRTL : 0, L"NativeERP.Main",
                             T(L"Native ERP · Company records", L"Native ERP · سجلات الشركات"),
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                             1180, 710, NULL, menu_bar(), instance, NULL);
    if (h) {
        if (selected_file) {
            wchar_t title[MAX_PATH + 48];
            swprintf(title, MAX_PATH + 48, T(L"Native ERP · Company records · %ls",
                                              L"Native ERP · سجلات الشركات · %ls"), database);
            SetWindowTextW(h, title);
        }
        ShowWindow(h, show);
        UpdateWindow(h);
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
        int opened = path && (selected_file ? store_open_existing(&db, path) : store_open(&db, path));
        if (opened && selected_file && recovery_validate_open(db.db, NULL) != REC_OK) {
            store_close(&db);
            opened = 0;
        }
        free(path);
        if (!opened) {
            recover = 1;
            startup_error = T(L"Could not open the workspace. Select a backup to recover into a new file.",
                              L"تعذر فتح مساحة العمل. اختر نسخة احتياطية لاستعادتها إلى ملف جديد.");
        }
    }
    FPDF_InitLibrary();
    ui_font = CreateFontW(-17, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                          CLEARTYPE_QUALITY, 0, L"Segoe UI");
    title_font = CreateFontW(-22, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                             CLEARTYPE_QUALITY, 0, L"Segoe UI");
    header_brush = CreateSolidBrush(RGB(24, 52, 68));
    panel_brush = CreateSolidBrush(RGB(239, 244, 246));
    window_brush = CreateSolidBrush(RGB(255, 255, 255));
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = window_proc;
    wc.hInstance = hi;
    wc.lpszClassName = L"NativeERP.Main";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassW(&wc);
    if (recover) {
        if (!recovery_window(NULL, NULL, startup_error)) return 1;
    } else {
        if (!new_root(show)) return 1;
        if (argv && argc == 2 && !selected_file) show_pdf_file(root, argv[1]);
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
    DeleteObject(ui_font);
    DeleteObject(title_font);
    DeleteObject(header_brush);
    DeleteObject(panel_brush);
    DeleteObject(window_brush);
    FPDF_DestroyLibrary();
    store_close(&db);
    CoUninitialize();
    return 0;
}
