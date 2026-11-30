#include "win.h"
#include "imagecodec.h"
#include <stdio.h>
#include <wchar.h>
#include <stdlib.h>
typedef struct {
    HWND format, width, cap, turn, mirror, crop;
} ImageForm;
static HWND item(HWND h, const wchar_t *c, const wchar_t *txt, DWORD style, int id, int x, int y,
                 int w, int height) {
    HWND v = control(h, c, txt, style, id);
    native_place(v, x, y, w, height);
    return v;
}
static void label(HWND h, const wchar_t *txt, int y) {
    item(h, L"STATIC", txt, 0, 0, 16, y, 230, 25);
}
static int read_uint(HWND h, UINT limit, UINT *out) {
    wchar_t v[64];
    GetWindowTextW(h, v, 64);
    unsigned long n = 0;
    for (wchar_t *p = v; *p; p++) {
        if (*p < L'0' || *p > L'9')
            return 0;
        n = n * 10 + (*p - L'0');
        if (n > limit)
            return 0;
    }
    *out = (UINT)n;
    return 1;
}
static void convert(HWND h, ImageForm *u) {
    ImageSettings s = {0};
    s.format = (int)SendMessageW(u->format, CB_GETCURSEL, 0, 0);
    s.turn = (UINT)SendMessageW(u->turn, CB_GETCURSEL, 0, 0);
    s.mirror = SendMessageW(u->mirror, BM_GETCHECK, 0, 0) == BST_CHECKED;
    wchar_t crop[150], tail;
    GetWindowTextW(u->crop, crop, 150);
    s.crop = crop[0] != 0;
    if (!read_uint(u->width, 16000, &s.width) || !read_uint(u->cap, 1000000, &s.cap_kb) ||
        (s.crop && swscanf(crop, L"%ld,%ld,%ld,%ld%lc", &s.x, &s.y, &s.w, &s.h, &tail) != 4)) {
        notice(h, T(L"Check the dimensions and crop coordinates.",
                    L"تحقق من الأبعاد وإحداثيات القص."));
        return;
    }
    if (s.format != 0)
        s.cap_kb = 0;
    wchar_t input[MAX_PATH] = L"", output[MAX_PATH] = L"";
    if (!choose_file(h, 0,
                     L"Images\0*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.ico;*.heic;*.heif;*.webp;*.tif;*."
                     L"tiff\0All\0*.*\0\0",
                     NULL, input))
        return;
    const wchar_t *ext[] = {L"jpg", L"png", L"bmp", L"gif"};
    const wchar_t *filters[] = {L"JPEG\0*.jpg\0\0", L"PNG\0*.png\0\0", L"BMP\0*.bmp\0\0",
                                L"GIF\0*.gif\0\0"};
    if (!choose_file(h, 1, filters[s.format], ext[s.format], output))
        return;
    ULONG n = 0;
    SetCursor(LoadCursor(NULL, IDC_WAIT));
    HRESULT hr = image_convert(input, output, &s, &n);
    SetCursor(LoadCursor(NULL, IDC_ARROW));
    wchar_t status[230];
    if (SUCCEEDED(hr))
        swprintf(status, 230, T(L"Saved %lu bytes.", L"حُفظ الملف بحجم %lu بايت."), n);
    else if (hr == HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE))
        wcscpy_s(status, 230,
                 T(L"Byte limit not met. Reduce the width or raise the limit.",
                   L"الحجم يتجاوز الحد. قلّل العرض أو ارفع الحد."));
    else
        swprintf(status, 230,
                 T(L"Conversion failed (0x%08lX). Check the codec, crop and new output name.",
                   L"تعذر التحويل (0x%08lX). تحقق من الترميز والقص واختر اسم ملف جديدًا."),
                 (unsigned long)hr);
    notice(h, status);
}
static LRESULT CALLBACK iproc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    LRESULT paint;
    if (native_panel_message(m, wp, lp, ar, &paint))
        return paint;

    ImageForm *u = (ImageForm *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_CREATE) {
        native_caption(h);
        u = calloc(1, sizeof *u);
        if (!u)
            return -1;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)u);
        label(h, T(L"Output format", L"صيغة الحفظ"), 22);
        u->format = item(h, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 2, 256, 20, 180, 160);
        const wchar_t *list[] = {L"JPEG", L"PNG", L"BMP", L"GIF"};
        for (int i = 0; i < 4; i++)
            SendMessageW(u->format, CB_ADDSTRING, 0, (LPARAM)list[i]);
        SendMessageW(u->format, CB_SETCURSEL, 0, 0);
        label(h, T(L"Width (px, blank = original)", L"العرض بالبكسل (فارغ للأصلي)"), 65);
        u->width = item(h, L"EDIT", L"", ES_NUMBER | WS_TABSTOP, 3, 256, 64, 180, 28);
        label(h, T(L"JPEG limit (kB = 1000 bytes)", L"حد JPEG (ك.ب = 1000 بايت)"), 106);
        u->cap = item(h, L"EDIT", L"", ES_NUMBER | WS_TABSTOP, 4, 256, 104, 180, 28);
        label(h, T(L"Crop (x,y,width,height)", L"القص (x,y,width,height)"), 146);
        u->crop = item(h, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 5, 256, 144, 180, 28);
        native_field_direction(u->crop, 1, ar);
        label(h, T(L"Clockwise rotation", L"التدوير مع عقارب الساعة"), 188);
        u->turn = item(h, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 6, 256, 185, 180, 150);
        const wchar_t *angles[] = {L"0°", L"90°", L"180°", L"270°"};
        for (int i = 0; i < 4; i++)
            SendMessageW(u->turn, CB_ADDSTRING, 0, (LPARAM)angles[i]);
        SendMessageW(u->turn, CB_SETCURSEL, 0, 0);
        u->mirror = item(h, L"BUTTON", T(L"Flip horizontally", L"عكس أفقي"),
                         BS_AUTOCHECKBOX | WS_TABSTOP, 7, 16, 233, 300, 26);
        item(h, L"BUTTON", T(L"Select image and save copy…", L"اختيار صورة وحفظ نسخة…"), WS_TABSTOP,
             8, 16, 276, 420, 34);
        native_button(GetDlgItem(h, 8), BTN_PRIMARY, ICON_NONE, 0);
        return 0;
    }
    if (m == WM_COMMAND && LOWORD(wp) == 8 && HIWORD(wp) == BN_CLICKED) {
        convert(h, u);
        return 0;
    }
    if (m == WM_COMMAND && LOWORD(wp) == 2 && HIWORD(wp) == CBN_SELCHANGE) {
        EnableWindow(u->cap, SendMessageW(u->format, CB_GETCURSEL, 0, 0) == 0);
        return 0;
    }
    if (m == WM_DESTROY) {
        free(u);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
void image_window(HWND owner) {
    WNDCLASSW wc = {0};
    wc.hInstance = instance;
    wc.lpfnWndProc = iproc;
    wc.lpszClassName = L"NativeERP.Image";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassW(&wc);
    HWND h = CreateWindowExW(ar ? WS_EX_LAYOUTRTL : 0, wc.lpszClassName,
                             T(L"Native ERP · Image processing", L"Native ERP · معالجة الصور"),
                             WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT, 480, 375, owner,
                             NULL, instance, NULL);
    if (h)
        ShowWindow(h, SW_SHOW);
}
