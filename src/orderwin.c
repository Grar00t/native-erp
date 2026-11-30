#include "orderwin.h"
#include <bcrypt.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum {
    REF = 301,
    REVIEW,
    ITEM,
    DOCUMENTS,
    DIGEST,
    SAVE,
    NEXT_RECEIPT,
    NEXT_INVOICE,
    STATUS,
    ORDERED,
    RECEIVED,
    INVOICED,
    TO_RECEIVE,
    TO_INVOICE,
    FIRST_LABEL,
    COMPANY_LABEL = 322,
    REF_LABEL,
    HASH_LABEL
};
typedef struct {
    Store *store;
    char *company;
    OrderStatement *order;
    char *json;
    size_t bytes;
} View;
typedef struct {
    Store *store;
    const char *company;
} OpenOrder;

static int digest_hex(const char *data, size_t len, wchar_t hex[65]) {
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    unsigned char value[32];
    int ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) >= 0 &&
             BCryptCreateHash(alg, &hash, NULL, 0, NULL, 0, 0) >= 0;
    while (ok && len) {
        ULONG n = len > ULONG_MAX ? ULONG_MAX : (ULONG)len;
        ok = BCryptHashData(hash, (PUCHAR)data, n, 0) >= 0;
        data += n;
        len -= n;
    }
    if (ok)
        ok = BCryptFinishHash(hash, value, sizeof value, 0) >= 0;
    if (hash)
        BCryptDestroyHash(hash);
    if (alg)
        BCryptCloseAlgorithmProvider(alg, 0);
    if (ok) {
        static const wchar_t alphabet[] = L"0123456789abcdef";
        for (int i = 0; i < 32; ++i) {
            hex[2 * i] = alphabet[value[i] >> 4];
            hex[2 * i + 1] = alphabet[value[i] & 15];
        }
        hex[64] = 0;
    }
    return ok;
}

static DWORD write_report(const wchar_t *path, const char *data, size_t len) {
    wchar_t final[MAX_PATH], folder[MAX_PATH], temp[MAX_PATH], *name = NULL;
    DWORD n = GetFullPathNameW(path, MAX_PATH, final, &name);
    if (!n || n >= MAX_PATH || !name || !*name)
        return ERROR_INVALID_NAME;
    if (GetFileAttributesW(final) != INVALID_FILE_ATTRIBUTES)
        return ERROR_FILE_EXISTS;
    size_t prefix = (size_t)(name - final);
    memcpy(folder, final, prefix * sizeof *folder);
    folder[prefix] = 0;
    if (!GetTempFileNameW(folder, L"npo", 0, temp))
        return GetLastError();
    HANDLE f =
        CreateFileW(temp, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD error = f == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
    while (!error && len) {
        DWORD written = 0, chunk = len > (1u << 20) ? (1u << 20) : (DWORD)len;
        if (!WriteFile(f, data, chunk, &written, NULL)) {
            error = GetLastError();
            break;
        }
        if (!written) {
            error = ERROR_WRITE_FAULT;
            break;
        }
        data += written;
        len -= written;
    }
    if (f != INVALID_HANDLE_VALUE) {
        if (!error && !FlushFileBuffers(f))
            error = GetLastError();
        if (!CloseHandle(f) && !error)
            error = GetLastError();
    }
    if (!error && !MoveFileExW(temp, final, MOVEFILE_WRITE_THROUGH))
        error = GetLastError();
    if (error)
        DeleteFileW(temp);
    return error;
}

static void clear_view(HWND h, View *v) {
    ListView_SetItemCountEx(GetDlgItem(h, DOCUMENTS), 0, 0);
    order_free(v->order);
    v->order = NULL;
    free(v->json);
    v->json = NULL;
    v->bytes = 0;
    const int empty[] = {ITEM, DIGEST, STATUS, ORDERED, RECEIVED, INVOICED, TO_RECEIVE, TO_INVOICE};
    for (size_t i = 0; i < sizeof empty / sizeof *empty; i++)
        SetDlgItemTextW(h, empty[i], L"");
    EnableWindow(GetDlgItem(h, SAVE), FALSE);
    EnableWindow(GetDlgItem(h, NEXT_RECEIPT), FALSE);
    EnableWindow(GetDlgItem(h, NEXT_INVOICE), FALSE);
}

static void show_number(HWND h, int id, int64_t value) {
    wchar_t n[32];
    swprintf(n, 32, L"%lld", (long long)value);
    SetDlgItemTextW(h, id, n);
}
static void load_order(HWND h, View *v) {
    clear_view(h, v);
    char *ref = field(GetDlgItem(h, REF));
    if (!ref) {
        SetDlgItemTextW(h, STATUS, T(L"Could not read the reference.", L"تعذرت قراءة المرجع."));
        return;
    }
    OrderStatement *s = order_read(v->store, v->company, ref);
    free(ref);
    if (!s) {
        const wchar_t *error = T(L"Could not read the order.", L"تعذرت قراءة أمر الشراء.");
        if (!strcmp(v->store->error, "ORDER_NOT_FOUND"))
            error = T(L"Order not found in this company.", L"أمر الشراء غير موجود في هذه الشركة.");
        else if (!strcmp(v->store->error, "ORDER_DATA"))
            error = T(L"Check the quantities, prices and text in the source records.",
                      L"تحقق من الكميات والأسعار والنصوص في السجلات الأصلية.");
        SetDlgItemTextW(h, STATUS, error);
        return;
    }
    wchar_t hash[65];
    v->json = order_json(s, &v->bytes);
    if (!v->json || s->count > INT_MAX || !digest_hex(v->json, v->bytes, hash)) {
        free(v->json);
        v->json = NULL;
        order_free(s);
        SetDlgItemTextW(
            h, STATUS, T(L"Could not prepare the order statement.", L"تعذر إعداد كشف أمر الشراء."));
        return;
    }
    v->order = s;
    wchar_t *description = widen(s->description), line[800];
    swprintf(line, 800, T(L"%ls   ·   Unit price %lld halalas", L"%ls   ·   سعر الوحدة %lld هللة"),
             description ? description : L"", (long long)s->unit_price);
    free(description);
    SetDlgItemTextW(h, ITEM, line);
    show_number(h, ORDERED, s->ordered);
    show_number(h, RECEIVED, s->received);
    show_number(h, INVOICED, s->invoiced);
    show_number(h, TO_RECEIVE, s->ordered - s->received);
    show_number(h, TO_INVOICE, s->received - s->invoiced);
    ListView_SetItemCountEx(GetDlgItem(h, DOCUMENTS), (int)s->count, 0);
    InvalidateRect(GetDlgItem(h, DOCUMENTS), NULL, TRUE);
    SetDlgItemTextW(h, DIGEST, hash);
    EnableWindow(GetDlgItem(h, SAVE), TRUE);
    EnableWindow(GetDlgItem(h, NEXT_RECEIPT), s->ordered > s->received);
    EnableWindow(GetDlgItem(h, NEXT_INVOICE), s->received > s->invoiced);
}

static void save_order(HWND h, View *v) {
    if (!v->json)
        return;
    wchar_t path[MAX_PATH] = L"purchase-order.json";
    if (!choose_file(h, 1, T(L"Order statement\0*.json\0", L"كشف أمر الشراء\0*.json\0"), L"json",
                     path))
        return;
    DWORD error = write_report(path, v->json, v->bytes);
    if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS)
        SetDlgItemTextW(h, STATUS,
                        T(L"File exists. Choose a new name.", L"الملف موجود. اختر اسمًا جديدًا."));
    else if (error)
        SetDlgItemTextW(h, STATUS, T(L"Could not save the file.", L"تعذر حفظ الملف."));
    else
        SetDlgItemTextW(h, STATUS, path);
}

static const wchar_t *labels[][2] = {{L"Ordered", L"المطلوب"},
                                     {L"Received", L"المستلم"},
                                     {L"Invoiced", L"المفوتر"},
                                     {L"Still to receive", L"المتبقي للاستلام"},
                                     {L"Available to invoice", L"المتاح للفوترة"}};
static const wchar_t *columns[][2] = {{L"Document", L"المستند"},
                                      {L"Reference", L"المرجع"},
                                      {L"Quantity", L"الكمية"},
                                      {L"Unit price (halalas)", L"سعر الوحدة (هللات)"}};

static void create_view(HWND h, View *v) {
    wchar_t *company = widen(v->company), label[240];
    swprintf(label, 240, T(L"Company · %ls", L"الشركة · %ls"), company ? company : L"");
    free(company);
    control(h, L"STATIC", label, SS_NOPREFIX | SS_ENDELLIPSIS, COMPANY_LABEL);
    control(h, L"STATIC", T(L"Purchase order reference", L"مرجع أمر الشراء"), 0, REF_LABEL);
    HWND ref = control(h, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, REF);
    native_field_direction(ref, 1, ar);
    SendMessageW(ref, EM_SETLIMITTEXT, 96, 0);
    control(h, L"BUTTON", T(L"Review order", L"عرض الأمر"), BS_DEFPUSHBUTTON | WS_TABSTOP, REVIEW);
    control(h, L"STATIC", L"", SS_ENDELLIPSIS | SS_NOPREFIX, ITEM);
    for (int i = 0; i < 5; ++i) {
        control(h, L"STATIC", labels[i][ar], 0, FIRST_LABEL + i);
        native_field_direction(
            control(h, L"EDIT", L"", ES_READONLY | ES_AUTOHSCROLL | WS_TABSTOP, ORDERED + i), 1,
            ar);
    }
    HWND list = control(h, WC_LISTVIEWW, L"",
                        LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | WS_TABSTOP, DOCUMENTS);
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    for (int i = 0; i < 4; ++i) {
        LVCOLUMNW c = {0};
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.pszText = (wchar_t *)columns[i][ar];
        c.cx = 130;
        ListView_InsertColumn(list, i, &c);
    }
    control(h, L"STATIC", L"SHA-256", 0, HASH_LABEL);
    native_field_direction(
        control(h, L"EDIT", L"", ES_READONLY | ES_AUTOHSCROLL | WS_TABSTOP, DIGEST), 1, ar);
    control(h, L"BUTTON", T(L"Save JSON…", L"حفظ JSON…"), WS_TABSTOP, SAVE);
    control(h, L"BUTTON", T(L"Prepare receipt", L"إعداد استلام"), WS_TABSTOP, NEXT_RECEIPT);
    control(h, L"BUTTON", T(L"Prepare invoice", L"إعداد فاتورة"), WS_TABSTOP, NEXT_INVOICE);
    control(h, L"STATIC", L"", SS_NOPREFIX | SS_PATHELLIPSIS, STATUS);
    clear_view(h, v);
}

static void place(HWND h, int id, int x, int y, int w, int height) {
    native_place(GetDlgItem(h, id), x, y, w, height);
}
static void arrange(HWND h) {
    RECT rect;
    GetClientRect(h, &rect);
    int w = rect.right, height = rect.bottom, width = w - 36;
    if (width <= 0 || height <= 0)
        return;
    place(h, COMPANY_LABEL, 18, 12, width, 23);
    place(h, REF_LABEL, 18, 43, 180, 25);
    place(h, REF, 206, 38, w - 365, 31);
    place(h, REVIEW, w - 146, 38, 128, 31);
    place(h, ITEM, 18, 79, width, 25);
    for (int i = 0; i < 5; ++i) {
        int x = 18 + width * i / 5, col = width * (i + 1) / 5 - width * i / 5;
        place(h, FIRST_LABEL + i, x, 119, col - 4, 24);
        place(h, ORDERED + i, x, 147, col - 4, 25);
    }
    place(h, DOCUMENTS, 18, 181, width, height - 312);
    int shares[] = {20, 34, 20, 26};
    for (int i = 0; i < 4; ++i)
        ListView_SetColumnWidth(GetDlgItem(h, DOCUMENTS), i, (width - 24) * shares[i] / 100);
    place(h, HASH_LABEL, 18, height - 119, 75, 26);
    place(h, DIGEST, 98, height - 122, w - 116, 29);
    place(h, NEXT_RECEIPT, 18, height - 80, 153, 33);
    place(h, NEXT_INVOICE, 179, height - 80, 153, 33);
    place(h, SAVE, w - 148, height - 80, 130, 33);
    place(h, STATUS, 18, height - 34, width, 27);
}
static void show_cell(View *v, NMLVDISPINFOW *msg) {
    LVITEMW *item = &msg->item;
    if (!v->order || !(item->mask & LVIF_TEXT) || item->iItem < 0 ||
        (size_t)item->iItem >= v->order->count || !item->pszText || item->cchTextMax < 1)
        return;
    const OrderDocument *d = &v->order->documents[item->iItem];
    wchar_t number[32] = L"", *reference = NULL;
    const wchar_t *text = L"";
    switch (item->iSubItem) {
    case 0:
        text = d->operation == RECEIVE ? T(L"Receipt", L"استلام")
                                       : T(L"Supplier invoice", L"فاتورة مورد");
        break;
    case 1:
        reference = widen(d->reference);
        text = reference ? reference : L"";
        break;
    case 2:
        swprintf(number, 32, L"%lld", (long long)d->quantity);
        text = number;
        break;
    case 3:
        if (d->operation == INVOICE)
            swprintf(number, 32, L"%lld", (long long)d->unit_price);
        text = number;
        break;
    }
    lstrcpynW(item->pszText, text, item->cchTextMax);
    free(reference);
}

static LRESULT CALLBACK order_proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    LRESULT paint;
    if (native_panel_message(msg, w, l, ar, &paint))
        return paint;

    View *v = (View *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (msg == WM_CREATE) {
        native_caption(h);
        const OpenOrder *args = ((CREATESTRUCTW *)l)->lpCreateParams;
        v = calloc(1, sizeof *v);
        if (!v)
            return -1;
        v->company = _strdup(args->company);
        if (!v->company) {
            free(v);
            return -1;
        }
        v->store = args->store;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)v);
        create_view(h, v);
        return 0;
    }
    if (!v)
        return DefWindowProcW(h, msg, w, l);
    switch (msg) {
    case WM_SIZE:
        arrange(h);
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)l)->ptMinTrackSize = (POINT){740, 516};
        return 0;
    case WM_NOTIFY:
        if (((NMHDR *)l)->idFrom == DOCUMENTS && ((NMHDR *)l)->code == NM_CUSTOMDRAW) {
            NMLVCUSTOMDRAW *d = (NMLVCUSTOMDRAW *)l;
            if (d->nmcd.dwDrawStage == CDDS_PREPAINT)
                return CDRF_NOTIFYITEMDRAW;
            if (d->nmcd.dwDrawStage == CDDS_ITEMPREPAINT)
                return CDRF_NOTIFYSUBITEMDRAW;
            if (d->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM) && d->iSubItem > 0) {
                wchar_t text[513] = L"";
                NMLVDISPINFOW cell = {0};
                cell.item.mask = LVIF_TEXT;
                cell.item.iItem = (int)d->nmcd.dwItemSpec;
                cell.item.iSubItem = d->iSubItem;
                cell.item.pszText = text;
                cell.item.cchTextMax = 513;
                show_cell(v, &cell);
                return native_ltr_cell(d->nmcd.hdr.hwndFrom, d, text,
                                       d->iSubItem == 1 ? DT_LEFT : DT_RIGHT);
            }
        }
        if (((NMHDR *)l)->idFrom == DOCUMENTS && ((NMHDR *)l)->code == LVN_GETDISPINFOW)
            show_cell(v, (NMLVDISPINFOW *)l);
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (id == REF && HIWORD(w) == EN_CHANGE)
            clear_view(h, v);
        else if (id == REVIEW || id == IDOK)
            load_order(h, v);
        else if (id == SAVE)
            save_order(h, v);
        else if (id == IDCANCEL)
            DestroyWindow(h);
        else if ((id == NEXT_RECEIPT || id == NEXT_INVOICE) && v->order) {
            HWND owner = GetWindow(h, GW_OWNER);
            if (prepare_order_document(h, id == NEXT_RECEIPT ? RECEIVE : INVOICE, v->order)) {
                DestroyWindow(h);
                SetFocus(GetDlgItem(owner, 40));
            }
        }
        return 0;
    }
    case WM_DESTROY: {
        HWND owner = GetWindow(h, GW_OWNER);
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        order_free(v->order);
        free(v->json);
        free(v->company);
        free(v);
        EnableWindow(owner, TRUE);
        SetActiveWindow(owner);
        return 0;
    }
    }
    return DefWindowProcW(h, msg, w, l);
}

void order_window(HWND owner, Store *store, const char *company, const wchar_t *reference) {
    WNDCLASSW wc = {0};
    wc.hInstance = instance;
    wc.lpfnWndProc = order_proc;
    wc.lpszClassName = L"NativeERP.Order";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassW(&wc);
    OpenOrder args = {store, company};
    HWND h = CreateWindowExW(ar ? WS_EX_LAYOUTRTL : 0, wc.lpszClassName,
                             T(L"Order reconciliation", L"تسوية أمر الشراء"),
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                             850, 570, owner, NULL, instance, &args);
    if (!h) {
        notice(owner, T(L"Cannot open order reconciliation.", L"تعذر فتح تسوية الأمر."));
        return;
    }
    View *v = (View *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (reference && *reference) {
        SetDlgItemTextW(h, REF, reference);
        load_order(h, v);
    }
    EnableWindow(owner, FALSE);
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);
    SetFocus(GetDlgItem(h, REF));
}
