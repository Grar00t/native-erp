#include "win.h"
#include <shellapi.h>
#include <wchar.h>
#include <stdio.h>

static int letter_or_digit(wchar_t c) {
    return (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z');
}
static int valid_host(const wchar_t *value) {
    size_t size = wcslen(value);
    if (!size || size > 253)
        return 0;
    for (size_t i = 0; i < size;) {
        size_t start = i;
        while (i < size && value[i] != L'.') {
            if (!letter_or_digit(value[i]) && value[i] != L'-')
                return 0;
            i++;
        }
        if (i - start == 0 || i - start > 63 || !letter_or_digit(value[start]) ||
            !letter_or_digit(value[i - 1]))
            return 0;
        if (i < size && ++i == size)
            return 0;
    }
    return 1;
}
static void connect_rdp(HWND window) {
    wchar_t host[260], port[8], args[350], exe[MAX_PATH];
    GetWindowTextW(GetDlgItem(window, 101), host, 260);
    GetWindowTextW(GetDlgItem(window, 102), port, 8);
    unsigned number = 0;
    for (const wchar_t *p = port; *p; p++) {
        if (*p < L'0' || *p > L'9') {
            number = 0;
            break;
        }
        number = number * 10 + (*p - L'0');
    }
    if (!valid_host(host) || number == 0 || number > 65535) {
        notice(window, T(L"Enter a DNS name or IPv4 address and a port from 1 to 65535.",
                         L"أدخل اسم جهاز أو عنوان IPv4 ومنفذًا من 1 إلى 65535."));
        return;
    }
    if (!GetSystemDirectoryW(exe, MAX_PATH - 14))
        return;
    wcscat_s(exe, MAX_PATH, L"\\mstsc.exe");
    swprintf(args, 350, L"/v:%ls:%u /prompt /public", host, number);
    if ((INT_PTR)ShellExecuteW(window, L"open", exe, args, NULL, SW_SHOWNORMAL) <= 32) {
        notice(window,
               T(L"Windows could not start Remote Desktop.", L"تعذر تشغيل سطح المكتب البعيد."));
        return;
    }
    DestroyWindow(window);
}
static LRESULT CALLBACK remote_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    LRESULT paint;
    if (native_panel_message(m, w, l, ar, &paint))
        return paint;

    if (m == WM_CREATE) {
        native_caption(h);
        HWND label = control(
            h, L"STATIC", T(L"Computer name or IPv4 address", L"اسم الجهاز أو عنوان IPv4"), 0, 0);
        native_place(label, 16, 18, 410, 24);
        HWND host = control(h, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 101);
        native_place(host, 16, 46, 410, 30);
        native_field_direction(host, 1, ar);
        SendMessageW(host, EM_SETLIMITTEXT, 253, 0);
        label = control(h, L"STATIC", T(L"Port", L"المنفذ"), 0, 0);
        native_place(label, 16, 91, 130, 24);
        HWND port = control(h, L"EDIT", L"3389", ES_NUMBER | WS_TABSTOP, 102);
        native_place(port, 150, 88, 110, 28);
        SendMessageW(port, EM_SETLIMITTEXT, 5, 0);
        HWND button = control(h, L"BUTTON", T(L"Open RDP connection", L"فتح اتصال RDP"),
                              WS_TABSTOP | BS_DEFPUSHBUTTON, 103);
        native_place(button, 16, 136, 410, 33);
        return 0;
    }
    if (m == WM_COMMAND && LOWORD(w) == 103) {
        connect_rdp(h);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
void rdp_window(HWND owner) {
    WNDCLASSW cls = {0};
    cls.hInstance = instance;
    cls.lpszClassName = L"NativeERP.RDP";
    cls.lpfnWndProc = remote_proc;
    cls.hCursor = LoadCursor(NULL, IDC_ARROW);
    cls.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassW(&cls);
    HWND h = CreateWindowExW(ar ? WS_EX_LAYOUTRTL : 0, cls.lpszClassName,
                             T(L"Remote Desktop · RDP", L"سطح المكتب البعيد · RDP"),
                             WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT, 466, 235, owner,
                             NULL, instance, NULL);
    if (h)
        ShowWindow(h, SW_SHOW);
}
