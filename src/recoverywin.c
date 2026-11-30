#include "win.h"
#include "recovery.h"
#include <process.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

enum { SOURCE = 201, DEST, BROWSE_SOURCE, BROWSE_DEST, VERIFY, COPY, OPEN_COPY, RESULT, RESULT_PATH };
enum { FINISHED = WM_APP + 8 };
typedef struct {
    HWND panel;
    int restore, busy, close_after, copying;
    char *source, *destination;
    RecoveryCounts counts;
    RecoveryStatus result;
    wchar_t ready[MAX_PATH];
} RecoveryPanel;

static const wchar_t *db_filter(void) {
    return T(L"SQLite database\0*.sqlite3;*.db\0All files\0*.*\0",
             L"قاعدة بيانات SQLite\0*.sqlite3;*.db\0كل الملفات\0*.*\0");
}

static int launch_workspace(HWND owner, const wchar_t *path) {
    wchar_t exe[MAX_PATH], args[MAX_PATH + 32];
    DWORD len = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (!path || !*path || wcschr(path, L'"') || wcslen(path) >= MAX_PATH || !len ||
        len >= MAX_PATH)
        return 0;
    swprintf(args, MAX_PATH + 32, L"--workspace-file \"%ls\"", path);
    return (INT_PTR)ShellExecuteW(owner, L"open", exe, args, NULL, SW_SHOWNORMAL) > 32;
}

void choose_workspace(HWND owner) {
    wchar_t path[MAX_PATH] = L"";
    if (choose_file(owner, 0, db_filter(), L"sqlite3", path) && !launch_workspace(owner, path))
        notice(owner,
               T(L"Could not open the selected workspace.", L"تعذر فتح مساحة العمل المحددة."));
}

static void place(HWND h, const wchar_t *cls, const wchar_t *s, DWORD style, int id, int x, int y,
                  int width, int height) {
    HWND item = control(h, cls, s, style, id);
    native_place(item, x, y, width, height);
    if (id == SOURCE || id == DEST)
        SendMessageW(item, EM_SETLIMITTEXT, MAX_PATH - 1, 0);
}

static const wchar_t *failure(RecoveryStatus result) {
    switch (result) {
    case REC_SOURCE:
        return T(L"Cannot read the source. Check its path and access permissions.",
                 L"تعذرت قراءة المصدر. تحقق من المسار وصلاحية القراءة.");
    case REC_FORMAT:
        return T(L"The file does not match a supported Native ERP database schema.",
                 L"بنية الملف لا تطابق إصدارًا مدعومًا من قاعدة بيانات Native ERP.");
    case REC_DAMAGED:
        return T(L"Database integrity check failed.", L"تعذر التحقق من سلامة قاعدة البيانات.");
    case REC_RELATIONS:
        return T(L"Records refer to missing records.", L"توجد مراجع إلى سجلات مفقودة.");
    case REC_MATCH:
        return T(L"Order, receipt or invoice quantities or prices do not match.",
                 L"توجد كمية أو قيمة غير مطابقة بين أوامر الشراء والاستلام والفواتير.");
    case REC_EXISTS:
        return T(L"The destination already exists or has a journal. Choose a new filename.",
                 L"الوجهة مستخدمة أو لها ملف معاملات مرافق. اختر اسم ملف جديدًا.");
    case REC_BUSY:
        return T(L"The database is busy. Retry after the other transaction finishes.",
                 L"قاعدة البيانات مشغولة. أعد المحاولة بعد انتهاء المعاملة الأخرى.");
    case REC_DESTINATION:
        return T(L"Cannot create a file there. Choose a writable local folder.",
                 L"تعذر إنشاء الملف. اختر مجلدًا محليًا تملك صلاحية الكتابة فيه.");
    default:
        return T(L"Operation failed. Check disk space and file access.",
                 L"تعذرت العملية. تحقق من مساحة القرص وصلاحيات الملف.");
    }
}

static unsigned __stdcall run(void *data) {
    RecoveryPanel *p = data;
    p->result = p->copying ? recovery_copy(p->source, p->destination, &p->counts)
                           : recovery_verify(p->source, &p->counts);
    PostMessageW(p->panel, FINISHED, 0, 0);
    return 0;
}

static void enable_fields(RecoveryPanel *p, BOOL on) {
    const int ids[] = {SOURCE, DEST, BROWSE_SOURCE, BROWSE_DEST, VERIFY, COPY};
    for (size_t i = 0; i < sizeof ids / sizeof *ids; ++i)
        EnableWindow(GetDlgItem(p->panel, ids[i]), on);
    EnableWindow(GetDlgItem(p->panel, OPEN_COPY), on && p->ready[0]);
}

static void start(RecoveryPanel *p, int copying) {
    if (p->busy)
        return;
    HWND h = p->panel;
    p->ready[0] = 0;
    EnableWindow(GetDlgItem(h, OPEN_COPY), FALSE);
    SetDlgItemTextW(h, RESULT_PATH, L"");
    p->source = field(GetDlgItem(h, SOURCE));
    p->destination = field(GetDlgItem(h, DEST));
    if (!p->source || !*p->source || (copying && (!p->destination || !*p->destination))) {
        SetDlgItemTextW(h, RESULT,
                        T(L"Choose a source and, for a copy, a new destination filename.",
                          L"اختر ملف المصدر، ولإنشاء نسخة اختر اسمًا جديدًا للوجهة."));
    } else {
        p->copying = copying;
        p->busy = 1;
        enable_fields(p, FALSE);
        SetDlgItemTextW(h, RESULT, T(L"Checking records…", L"جارٍ فحص السجلات…"));
        uintptr_t thread = _beginthreadex(NULL, 0, run, p, 0, NULL);
        if (thread) {
            CloseHandle((HANDLE)thread);
            return;
        }
        p->busy = 0;
        enable_fields(p, TRUE);
        SetDlgItemTextW(h, RESULT, failure(REC_IO));
    }
    free(p->source);
    free(p->destination);
    p->source = p->destination = NULL;
}

static void finish(RecoveryPanel *p) {
    HWND h = p->panel;
    wchar_t message[600];
    const wchar_t *result_text = NULL;
    if (p->result == REC_OK) {
        const wchar_t *action = !p->copying  ? T(L"Verified", L"تم التحقق")
                                : p->restore ? T(L"Restored", L"تمت الاستعادة")
                                             : T(L"Backup saved", L"حُفظت النسخة");
        const RecoveryCounts *n = &p->counts;
        swprintf(message, 600,
                 T(L"%ls. Companies %lld · Contracts %lld · Orders %lld\r\n"
                   L"Receipts %lld · Invoices %lld · Journal entries %lld · Events %lld",
                   L"%ls. الشركات %lld · العقود %lld · أوامر الشراء %lld\r\n"
                   L"الاستلام %lld · الفواتير %lld · قيود اليومية %lld · الحركات %lld"),
                 action, n->companies, n->contracts, n->orders, n->receipts, n->invoices,
                 n->entries, n->events);
        wchar_t completed_path[MAX_PATH];
        GetDlgItemTextW(h, p->copying ? DEST : SOURCE, completed_path, MAX_PATH);
        SetDlgItemTextW(h, RESULT_PATH, completed_path);
        result_text = message;
        if (p->copying && p->restore)
            GetDlgItemTextW(h, DEST, p->ready, MAX_PATH);
    } else
        result_text = failure(p->result);
    free(p->source);
    free(p->destination);
    p->source = p->destination = NULL;
    if (p->close_after) {
        DestroyWindow(h);
        return;
    }
    enable_fields(p, TRUE);
    p->busy = 0;
    SetDlgItemTextW(h, RESULT, result_text);
}

static LRESULT CALLBACK panel_proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    LRESULT paint;
    if (native_panel_message(msg, w, l, ar, &paint))
        return paint;

    RecoveryPanel *p = (RecoveryPanel *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (msg == WM_CREATE) {
        native_caption(h);
        p = ((CREATESTRUCTW *)l)->lpCreateParams;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)p);
        p->panel = h;
        place(h, L"STATIC",
              p->restore ? T(L"Backup file", L"ملف النسخة الاحتياطية")
                         : T(L"Current workspace", L"مساحة العمل الحالية"),
              0, 0, 18, 16, 540, 24);
        place(h, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | (p->restore ? 0 : ES_READONLY), SOURCE,
              18, 43, p->restore ? 441 : 548, 30);
        if (p->restore)
            place(h, L"BUTTON", T(L"Browse…", L"استعراض…"), WS_TABSTOP, BROWSE_SOURCE, 469, 43, 97,
                  30);
        place(h, L"STATIC",
              p->restore ? T(L"New workspace file", L"ملف مساحة العمل الجديدة")
                         : T(L"New backup file", L"ملف النسخة الاحتياطية الجديدة"),
              0, 0, 18, 89, 540, 24);
        place(h, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, DEST, 18, 117, 441, 30);
        place(h, L"BUTTON", T(L"Browse…", L"استعراض…"), WS_TABSTOP, BROWSE_DEST, 469, 117, 97, 30);
        place(h, L"BUTTON", T(L"Verify source", L"فحص المصدر"), WS_TABSTOP, VERIFY, 18, 168, 153,
              34);
        place(h, L"BUTTON",
              p->restore ? T(L"Restore to new file", L"استعادة إلى ملف جديد")
                         : T(L"Save backup", L"حفظ نسخة احتياطية"),
              WS_TABSTOP, COPY, 179, 168, 184, 34);
        if (p->restore)
            place(h, L"BUTTON", T(L"Open restored file", L"فتح الملف المستعاد"), WS_TABSTOP,
                  OPEN_COPY, 371, 168, 195, 34);
        native_field_direction(GetDlgItem(h, SOURCE), 1, ar);
        native_field_direction(GetDlgItem(h, DEST), 1, ar);
        native_button(GetDlgItem(h, COPY), BTN_PRIMARY, ICON_NONE, 0);
        EnableWindow(GetDlgItem(h, OPEN_COPY), FALSE);
        place(h, L"STATIC", L"", 0, RESULT, 18, 222, 548, 51);
        place(h, L"STATIC", L"", SS_PATHELLIPSIS | SS_NOPREFIX, RESULT_PATH, 18, 280, 548, 26);
        return 0;
    }
    if (!p)
        return DefWindowProcW(h, msg, w, l);
    if (msg == WM_COMMAND) {
        int id = LOWORD(w);
        if (p->busy)
            return 0;
        if (id == BROWSE_SOURCE || id == BROWSE_DEST) {
            wchar_t path[MAX_PATH] = L"";
            if (choose_file(h, id == BROWSE_DEST, db_filter(), L"sqlite3", path))
                SetDlgItemTextW(h, id == BROWSE_DEST ? DEST : SOURCE, path);
        } else if (id == VERIFY || id == COPY)
            start(p, id == COPY);
        else if (id == OPEN_COPY && p->ready[0]) {
            if (launch_workspace(h, p->ready))
                DestroyWindow(h);
            else
                SetDlgItemTextW(h, RESULT, failure(REC_SOURCE));
        } else if ((id == SOURCE || id == DEST) && HIWORD(w) == EN_CHANGE) {
            p->ready[0] = 0;
            EnableWindow(GetDlgItem(h, OPEN_COPY), FALSE);
            SetDlgItemTextW(h, RESULT, L"");
            SetDlgItemTextW(h, RESULT_PATH, L"");
        } else if (id == IDCANCEL)
            SendMessageW(h, WM_CLOSE, 0, 0);
        return 0;
    }
    if (msg == FINISHED) {
        finish(p);
        return 0;
    }
    if (msg == WM_CLOSE && p->busy) {
        p->close_after = 1;
        return 0;
    }
    if (msg == WM_DESTROY) {
        HWND owner = GetWindow(h, GW_OWNER);
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        if (owner) {
            EnableWindow(owner, TRUE);
            SetActiveWindow(owner);
        } else
            PostQuitMessage(0);
        free(p);
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

int recovery_window(HWND owner, const wchar_t *current, const wchar_t *initial_message) {
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = panel_proc;
    wc.lpszClassName = L"NativeERP.Recovery";
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    RegisterClassW(&wc);
    RecoveryPanel *p = calloc(1, sizeof *p);
    if (!p)
        return 0;
    p->restore = !current;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    DWORD ex = ar ? WS_EX_LAYOUTRTL : 0;
    RECT area = {0, 0, 584, 322};
    AdjustWindowRectEx(&area, style, FALSE, ex);
    HWND h = CreateWindowExW(ex, wc.lpszClassName,
                             current ? T(L"Back up workspace", L"نسخ مساحة العمل احتياطيًا")
                                     : T(L"Restore workspace", L"استعادة مساحة العمل"),
                             style, CW_USEDEFAULT, CW_USEDEFAULT, area.right - area.left,
                             area.bottom - area.top, owner, NULL, instance, p);
    if (!h) {
        free(p);
        return 0;
    }
    if (current)
        SetDlgItemTextW(h, SOURCE, current);
    if (initial_message)
        SetDlgItemTextW(h, RESULT, initial_message);
    if (owner)
        EnableWindow(owner, FALSE);
    ShowWindow(h, SW_SHOW);
    SetFocus(GetDlgItem(h, current ? DEST : SOURCE));
    return 1;
}
