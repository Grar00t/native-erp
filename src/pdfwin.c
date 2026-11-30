#include "win.h"
#include "pdf.h"
#include "imagecodec.h"
#include <fpdf_edit.h>
#include <wchar.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

static const wchar_t PDF_FILTER[] = L"PDF (*.pdf)\0*.pdf\0\0";
typedef struct {
    HWND window, preview, list, edit, query, caption, range, buttons[8], ls, lr, le;
    Pdf pdf;
    int page;
    FPDF_BITMAP bitmap;
    int bw, bh;
} Reader;
static void position(HWND c, int x, int y, int w, int h) {
    native_place(c, x, y, w, h);
}
static int object_row(void *ctx, const PdfObject *o) {
    HWND list = ctx;
    wchar_t text[72];
    swprintf(text, 72, L"%d", o->index);
    LVITEMW it = {0};
    it.mask = LVIF_TEXT | LVIF_PARAM;
    it.iItem = ListView_GetItemCount(list);
    it.pszText = text;
    it.lParam = o->index;
    int i = ListView_InsertItem(list, &it);
    if (i < 0)
        return 0;
    ListView_SetItemText(list, i, 1, (wchar_t *)o->text);
    swprintf(text, 72, L"%.1f, %.1f — %.1f, %.1f", o->left, o->bottom, o->right, o->top);
    ListView_SetItemText(list, i, 2, text);
    return 1;
}
static void render(Reader *r) {
    if (r->bitmap) {
        FPDFBitmap_Destroy(r->bitmap);
        r->bitmap = NULL;
    }
    if (!r->pdf.doc)
        return;
    FPDF_PAGE p = FPDF_LoadPage(r->pdf.doc, r->page);
    if (!p)
        return;
    RECT area;
    GetClientRect(r->preview, &area);
    double pw = FPDF_GetPageWidthF(p), ph = FPDF_GetPageHeightF(p);
    if (pw > 0 && ph > 0 && area.right > 10 && area.bottom > 10) {
        double z = fmin((area.right - 10) / pw, (area.bottom - 10) / ph);
        r->bw = (int)fmax(1, fmin(4096, pw * z));
        r->bh = (int)fmax(1, fmin(4096, ph * z));
        r->bitmap = FPDFBitmap_Create(r->bw, r->bh, 0);
        if (r->bitmap) {
            FPDFBitmap_FillRect(r->bitmap, 0, 0, r->bw, r->bh, 0xffffffff);
            FPDF_RenderPageBitmap(r->bitmap, p, 0, 0, r->bw, r->bh, 0, FPDF_ANNOT);
        }
    }
    FPDF_ClosePage(p);
    InvalidateRect(r->preview, NULL, TRUE);
}
static void page_changed(Reader *r) {
    ListView_DeleteAllItems(r->list);
    SetWindowTextW(r->edit, L"");
    wchar_t buf[128];
    if (r->pdf.doc) {
        if (!pdf_objects(&r->pdf, r->page, object_row, r->list))
            notice(r->window, T(L"Could not read page objects.", L"تعذرت قراءة عناصر الصفحة."));
        swprintf(buf, 128,
                 T(L"Page %d / %d   ·   Text objects %d", L"صفحة %d / %d   ·   عناصر النص %d"),
                 r->page + 1, FPDF_GetPageCount(r->pdf.doc), ListView_GetItemCount(r->list));
    } else
        wcscpy_s(buf, 128, T(L"Open a PDF document.", L"افتح مستند PDF."));
    SetWindowTextW(r->caption, buf);
    render(r);
}
static int file_in(HWND win, Pdf *out) {
    wchar_t file[MAX_PATH] = L"";
    if (!choose_file(win, 0, PDF_FILTER, L"pdf", file))
        return 0;
    char *path = utf8(file);
    int ok = path && pdf_open(out, path);
    free(path);
    if (!ok)
        notice(win, T(L"Cannot read this PDF. Password-protected files and files over 256 MiB "
                      L"require another reader.",
                      L"تعذرت قراءة الملف. الملفات المحمية بكلمة مرور أو الأكبر من 256 ميبيبايت "
                      L"تتطلب قارئًا آخر."));
    return ok;
}
static void open_pdf(Reader *r) {
    Pdf newdoc = {0};
    if (file_in(r->window, &newdoc)) {
        pdf_close(&r->pdf);
        r->pdf = newdoc;
        r->page = 0;
        page_changed(r);
    }
}
static int selected_object(Reader *r) {
    int index = ListView_GetNextItem(r->list, -1, LVNI_SELECTED);
    LVITEMW it = {0};
    it.mask = LVIF_PARAM;
    it.iItem = index;
    return index >= 0 && ListView_GetItem(r->list, &it) ? (int)it.lParam : -1;
}
static void transform(Reader *r, int id) {
    if (!r->pdf.doc)
        return;
    int index = selected_object(r);
    if (id == 7 && index < 0) {
        notice(r->window, T(L"Select a text object.", L"حدد عنصر نص."));
        return;
    }
    Pdf extra = {0};
    if (id == 6 && !file_in(r->window, &extra))
        return;
    wchar_t out[MAX_PATH] = L"";
    if (!choose_file(r->window, 1, PDF_FILTER, L"pdf", out)) {
        pdf_close(&extra);
        return;
    }
    char *dest = utf8(out), *range = field(r->range);
    int ok = 0;
    if (dest && range) {
        if (id == 7) {
            wchar_t replacement[2049];
            GetWindowTextW(r->edit, replacement, 2049);
            ok = pdf_replace(&r->pdf, r->page, index, (uint16_t *)replacement, dest);
        } else
            ok = pdf_pages(&r->pdf, range, id == 5 ? 1 : 0, extra.doc ? &extra : NULL, dest);
    }
    free(dest);
    free(range);
    pdf_close(&extra);
    if (!ok) {
        notice(r->window,
               id == 7 ? T(L"Choose a new file name and shorter ASCII text supported by this font.",
                           L"اختر اسم ملف جديدًا ونص ASCII أقصر يمكن للخط تمثيله.")
                       : T(L"Check the page range and choose an unused file name.",
                           L"تحقق من نطاق الصفحات واختر اسم ملف جديدًا."));
    } else
        notice(r->window,
               T(L"Copy saved and reopened successfully.", L"حُفظت النسخة ونجحت إعادة فتحها."));
}
static void export_page_or_text(Reader *r, int command) {
    wchar_t out[MAX_PATH] = L"";
    int text = command == 10;
    if (!choose_file(r->window, 1, text ? L"UTF-8\0*.txt\0\0" : L"PNG\0*.png\0\0",
                     text ? L"txt" : L"png", out))
        return;
    int ok = 0;
    if (text) {
        char *dest = utf8(out);
        ok = dest && pdf_export_text(&r->pdf, dest);
        free(dest);
    } else {
        FPDF_PAGE page = FPDF_LoadPage(r->pdf.doc, r->page);
        if (page) {
            double w = ceil(FPDF_GetPageWidthF(page) * 150.0 / 72),
                   h = ceil(FPDF_GetPageHeightF(page) * 150.0 / 72);
            if (w >= 1 && h >= 1 && w <= 16000 && h <= 16000 && w * h <= 64000000) {
                FPDF_BITMAP bitmap = FPDFBitmap_Create((int)w, (int)h, 0);
                if (bitmap) {
                    FPDFBitmap_FillRect(bitmap, 0, 0, (int)w, (int)h, 0xffffffff);
                    FPDF_RenderPageBitmap(bitmap, page, 0, 0, (int)w, (int)h, 0, FPDF_ANNOT);
                    ok = SUCCEEDED(image_save_png(out, FPDFBitmap_GetBuffer(bitmap), (UINT)w,
                                                  (UINT)h, FPDFBitmap_GetStride(bitmap)));
                    FPDFBitmap_Destroy(bitmap);
                }
            }
            FPDF_ClosePage(page);
        }
    }
    notice(r->window, ok ? T(L"Export saved.", L"حُفظ الملف.")
                         : T(L"Export failed. Choose an unused file name.",
                             L"تعذر التصدير. اختر اسم ملف جديدًا."));
}
static void print_page(Reader *r) {
    if (!r->pdf.doc)
        return;
    PRINTDLGW dlg = {0};
    dlg.lStructSize = sizeof dlg;
    dlg.hwndOwner = r->window;
    dlg.Flags = PD_RETURNDC | PD_NOPAGENUMS | PD_NOSELECTION;
    if (!PrintDlgW(&dlg))
        return;
    DOCINFOW doc = {0};
    doc.cbSize = sizeof doc;
    doc.lpszDocName = L"Native ERP PDF";
    int ok = StartDocW(dlg.hDC, &doc) > 0;
    if (ok) {
        FPDF_PAGE page = FPDF_LoadPage(r->pdf.doc, r->page);
        int w = GetDeviceCaps(dlg.hDC, HORZRES), h = GetDeviceCaps(dlg.hDC, VERTRES);
        double pw = page ? FPDF_GetPageWidthF(page) : 0, ph = page ? FPDF_GetPageHeightF(page) : 0;
        ok = pw > 0 && ph > 0 && StartPage(dlg.hDC) > 0;
        if (ok) {
            double z = fmin(w / pw, h / ph);
            FPDF_RenderPage(dlg.hDC, page, 0, 0, (int)(pw * z), (int)(ph * z), 0,
                            FPDF_ANNOT | FPDF_PRINTING);
            ok = EndPage(dlg.hDC) > 0;
        }
        if (page)
            FPDF_ClosePage(page);
        if (ok)
            ok = EndDoc(dlg.hDC) > 0;
        else
            AbortDoc(dlg.hDC);
    }
    DeleteDC(dlg.hDC);
    GlobalFree(dlg.hDevMode);
    GlobalFree(dlg.hDevNames);
    if (!ok)
        notice(r->window, T(L"Printing failed.", L"تعذرت الطباعة."));
}
static void reader_layout(Reader *r) {
    RECT b;
    GetClientRect(r->window, &b);
    int w = b.right, h = b.bottom, left = w * 52 / 100, x = left + 19, side = w - x - 14;
    for (int i = 0; i < 4; i++)
        position(r->buttons[i], 12 + i * 85, 10, 82, 28);
    position(r->query, 360, 10, w - 479, 28);
    position(r->buttons[7], w - 109, 10, 99, 28);
    position(r->preview, 10, 51, left - 3, h - 92);
    position(r->caption, 12, h - 33, w - 24, 26);
    position(r->ls, x, 52, side, 23);
    position(r->list, x, 76, side, h - 295);
    ListView_SetColumnWidth(r->list, 0, 43);
    ListView_SetColumnWidth(r->list, 1, side / 2 - 28);
    ListView_SetColumnWidth(r->list, 2, side / 2 - 24);
    position(r->le, x, h - 208, side, 23);
    position(r->edit, x, h - 182, side, 28);
    position(r->buttons[6], x, h - 147, side, 28);
    position(r->lr, x, h - 109, side, 22);
    position(r->range, x, h - 83, side / 3, 28);
    position(r->buttons[4], x + side / 3 + 4, h - 83, side / 3 - 6, 28);
    position(r->buttons[5], x + 2 * side / 3 + 2, h - 83, side / 3 - 2, 28);
    render(r);
}
static LRESULT CALLBACK reader_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    LRESULT paint;
    if (native_panel_message(msg, wp, lp, ar, &paint))
        return paint;

    Reader *r = (Reader *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (msg == WM_CREATE) {
        native_caption(h);
        r = calloc(1, sizeof *r);
        if (!r)
            return -1;
        r->window = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)r);
        const wchar_t *b[] = {T(L"Open", L"فتح"),
                              T(L"Previous", L"السابق"),
                              T(L"Next", L"التالي"),
                              T(L"Print page", L"طبع الصفحة"),
                              T(L"Rotate 90°", L"تدوير ٩٠°"),
                              T(L"Append PDF", L"دمج ملف"),
                              T(L"Save edited copy", L"حفظ نسخة معدلة"),
                              T(L"Find next", L"بحث تالٍ")};
        for (int i = 0; i < 8; i++)
            r->buttons[i] = control(h, L"BUTTON", b[i], WS_TABSTOP, 1 + i);
        r->query = control(h, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 20);
        SendMessageW(r->query, EM_SETCUEBANNER, TRUE,
                     (LPARAM)T(L"Find text in PDF", L"البحث داخل المستند"));
        r->preview = control(h, L"STATIC", L"", SS_OWNERDRAW, 22);
        r->caption = control(h, L"STATIC", L"", 0, 0);
        r->ls = control(h, L"STATIC", T(L"Page text objects", L"عناصر نص الصفحة"), 0, 0);
        r->list =
            control(h, WC_LISTVIEWW, L"",
                    LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_BORDER | WS_TABSTOP, 23);
        ListView_SetExtendedListViewStyle(r->list, LVS_EX_FULLROWSELECT);
        const wchar_t *cols[] = {L"#", T(L"Text", L"النص"), T(L"Bounds (pt)", L"الحدود بالنقاط")};
        for (int i = 0; i < 3; i++) {
            LVCOLUMNW c = {0};
            c.mask = LVCF_TEXT | LVCF_WIDTH;
            c.cx = 70;
            c.pszText = (wchar_t *)cols[i];
            ListView_InsertColumn(r->list, i, &c);
        }
        r->le = control(h, L"STATIC", T(L"Replacement text", L"النص البديل"), 0, 0);
        r->edit = control(h, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 24);
        SendMessageW(r->edit, EM_SETLIMITTEXT, 2048, 0);
        r->lr = control(h, L"STATIC",
                        T(L"Pages to export (e.g. 3,1-2)", L"صفحات التصدير (مثل 3,1-2)"), 0, 0);
        r->range = control(h, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 25);
        native_field_direction(r->range, 1, ar);
        native_button(r->buttons[0], BTN_PRIMARY, ICON_NONE, 0);
        page_changed(r);
        return 0;
    }
    if (!r)
        return DefWindowProcW(h, msg, wp, lp);
    switch (msg) {
    case WM_SIZE:
        reader_layout(r);
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)lp)->ptMinTrackSize = (POINT){820, 490};
        return 0;
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *d = (DRAWITEMSTRUCT *)lp;
        if (d->CtlID != 22)
            break;
        native_fill(d->hDC, d->rcItem, NATIVE_LINE);
        if (r->bitmap) {
            BITMAPINFO bi = {0};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = r->bw;
            bi.bmiHeader.biHeight = -r->bh;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            SetLayout(d->hDC, 0);
            SetDIBitsToDevice(d->hDC, (d->rcItem.right - r->bw) / 2, (d->rcItem.bottom - r->bh) / 2,
                              r->bw, r->bh, 0, 0, 0, r->bh, FPDFBitmap_GetBuffer(r->bitmap), &bi,
                              DIB_RGB_COLORS);
        }
        return TRUE;
    }
    case WM_NOTIFY: {
        NMHDR *n = (NMHDR *)lp;
        if (n->idFrom == 23 && n->code == NM_CUSTOMDRAW) {
            NMLVCUSTOMDRAW *d = (NMLVCUSTOMDRAW *)lp;
            if (d->nmcd.dwDrawStage == CDDS_PREPAINT)
                return CDRF_NOTIFYITEMDRAW;
            if (d->nmcd.dwDrawStage == CDDS_ITEMPREPAINT)
                return CDRF_NOTIFYSUBITEMDRAW;
            if (d->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM) && d->iSubItem != 1) {
                wchar_t text[96];
                ListView_GetItemText(r->list, (int)d->nmcd.dwItemSpec, d->iSubItem, text, 96);
                return native_ltr_cell(r->list, d, text, DT_LEFT);
            }
        }
        if (n->idFrom == 23 && n->code == LVN_ITEMCHANGED) {
            int i = ListView_GetNextItem(r->list, -1, LVNI_SELECTED);
            if (i >= 0) {
                wchar_t v[2049];
                ListView_GetItemText(r->list, i, 1, v, 2049);
                SetWindowTextW(r->edit, v);
            }
        }
        return 0;
    }
    case WM_COMMAND: {
        if (HIWORD(wp) != BN_CLICKED)
            break;
        int id = LOWORD(wp);
        if (id == 1)
            open_pdf(r);
        if (!r->pdf.doc)
            return 0;
        if (id == 2 && r->page > 0) {
            r->page--;
            page_changed(r);
        }
        if (id == 3 && r->page + 1 < FPDF_GetPageCount(r->pdf.doc)) {
            r->page++;
            page_changed(r);
        }
        if (id == 10 || id == 11)
            export_page_or_text(r, id);
        if (id == 4)
            print_page(r);
        if ((id >= 5 && id <= 7) || id == 9)
            transform(r, id);
        if (id == 8) {
            wchar_t needle[513];
            GetWindowTextW(r->query, needle, 513);
            int p = pdf_find(&r->pdf, r->page + 1, (uint16_t *)needle);
            if (p >= 0) {
                r->page = p;
                page_changed(r);
            } else
                notice(h, T(L"No matching text.", L"لا توجد نتائج."));
        }
        return 0;
    }
    case WM_DESTROY:
        if (r->bitmap)
            FPDFBitmap_Destroy(r->bitmap);
        pdf_close(&r->pdf);
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        free(r);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
void show_pdf_file(HWND owner, const wchar_t *path) {
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = reader_proc;
    wc.hInstance = instance;
    wc.lpszClassName = L"NativeERP.PDF";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassW(&wc);
    HMENU bar = CreateMenu();
    AppendMenuW(bar, MF_STRING, 9, T(L"Export selected pages…", L"تصدير الصفحات المحددة…"));
    AppendMenuW(bar, MF_STRING, 10, T(L"Extract UTF-8 text…", L"استخراج النص…"));
    AppendMenuW(bar, MF_STRING, 11,
                T(L"Export page PNG (150 DPI)…", L"تصدير الصفحة PNG ‏(150 DPI)…"));
    HWND h = CreateWindowExW(ar ? WS_EX_LAYOUTRTL : 0, wc.lpszClassName,
                             T(L"Native ERP · PDF workspace", L"Native ERP · مستند PDF"),
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                             1100, 700, owner, bar, instance, NULL);
    if (h) {
        Reader *r = (Reader *)GetWindowLongPtrW(h, GWLP_USERDATA);
        if (path) {
            char *name = utf8(path);
            if (name && pdf_open(&r->pdf, name))
                page_changed(r);
            else
                notice(h, T(L"Cannot open PDF.", L"تعذر فتح المستند."));
            free(name);
        }
        ShowWindow(h, SW_SHOW);
    }
}

void pdf_window(HWND owner) {
    show_pdf_file(owner, NULL);
}
