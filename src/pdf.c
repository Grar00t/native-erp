#include "pdf.h"
#include <fpdf_edit.h>
#include <fpdf_save.h>
#include <fpdf_ppo.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#ifdef _WIN32
#include <windows.h>
#include <wchar.h>
static wchar_t *wide_path(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    wchar_t *w = n ? malloc((size_t)n * sizeof *w) : NULL;
    if (w)
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n);
    return w;
}
static FILE *open_input(const char *path) {
    wchar_t *w = wide_path(path);
    FILE *f = w ? _wfopen(w, L"rb") : NULL;
    free(w);
    return f;
}
static FILE *open_output(const char *path) {
    wchar_t *w = wide_path(path);
    FILE *f = w ? _wfopen(w, L"wbx") : NULL;
    free(w);
    return f;
}
static void discard(const char *path) {
    wchar_t *w = wide_path(path);
    if (w)
        _wremove(w);
    free(w);
}
#else
static FILE *open_input(const char *p) {
    return fopen(p, "rb");
}
static FILE *open_output(const char *p) {
    return fopen(p, "wbx");
}
static void discard(const char *p) {
    remove(p);
}
#endif
int pdf_open(Pdf *p, const char *path) {
    memset(p, 0, sizeof *p);
    FILE *f = open_input(path);
    if (!f)
        return 0;
    long n = -1;
    if (fseek(f, 0, SEEK_END) == 0)
        n = ftell(f);
    if (n > 0 && n <= 256L * 1024 * 1024 && fseek(f, 0, SEEK_SET) == 0) {
        p->size = (size_t)n;
        p->bytes = malloc(p->size);
        if (p->bytes && fread(p->bytes, 1, p->size, f) == p->size)
            p->doc = FPDF_LoadMemDocument64(p->bytes, p->size, NULL);
    }
    fclose(f);
    if (p->doc)
        return 1;
    pdf_close(p);
    return 0;
}
void pdf_close(Pdf *p) {
    if (p->doc)
        FPDF_CloseDocument(p->doc);
    free(p->bytes);
    memset(p, 0, sizeof *p);
}
static uint16_t *object_text(FPDF_PAGEOBJECT obj, FPDF_TEXTPAGE text) {
    unsigned long bytes = FPDFTextObj_GetText(obj, text, NULL, 0);
    if (bytes < 2 || bytes % 2 || bytes > 16UL * 1024 * 1024)
        return NULL;
    uint16_t *out = calloc(bytes / 2 + 1, sizeof *out);
    if (out && FPDFTextObj_GetText(obj, text, out, bytes) != bytes) {
        free(out);
        return NULL;
    }
    return out;
}
int pdf_objects(Pdf *pdf, int page, PdfVisit visit, void *ctx) {
    FPDF_PAGE p = FPDF_LoadPage(pdf->doc, page);
    if (!p)
        return 0;
    FPDF_TEXTPAGE t = FPDFText_LoadPage(p);
    int ok = t != NULL;
    for (int i = 0; ok && i < FPDFPage_CountObjects(p); i++) {
        FPDF_PAGEOBJECT obj = FPDFPage_GetObject(p, i);
        if (FPDFPageObj_GetType(obj) != FPDF_PAGEOBJ_TEXT)
            continue;
        PdfObject o = {0};
        o.index = i;
        o.text = object_text(obj, t);
        ok = o.text && FPDFPageObj_GetBounds(obj, &o.left, &o.bottom, &o.right, &o.top) &&
             visit(ctx, &o);
        free(o.text);
    }
    if (t)
        FPDFText_ClosePage(t);
    FPDF_ClosePage(p);
    return ok;
}
typedef struct {
    FPDF_FILEWRITE api;
    FILE *out;
} Writer;
static int write_block(FPDF_FILEWRITE *w, const void *data, unsigned long size) {
    return fwrite(data, 1, size, ((Writer *)w)->out) == size;
}
static int save_new(FPDF_DOCUMENT doc, const char *path) {
    FILE *f = open_output(path);
    if (!f)
        return 0;
    Writer w = {{1, write_block}, f};
    int ok = FPDF_SaveAsCopy(doc, &w.api, FPDF_NO_INCREMENTAL);
    if (fclose(f) != 0)
        ok = 0;
    if (!ok)
        discard(path);
    return ok;
}
static int same_text(FPDF_DOCUMENT doc, int page, int index, const uint16_t *expected) {
    FPDF_PAGE p = FPDF_LoadPage(doc, page);
    if (!p)
        return 0;
    FPDF_TEXTPAGE t = FPDFText_LoadPage(p);
    FPDF_PAGEOBJECT o = FPDFPage_GetObject(p, index);
    uint16_t *s = t && o ? object_text(o, t) : NULL;
    int ok = s != NULL;
    if (ok) {
        size_t i = 0;
        while (s[i] && expected[i] == s[i])
            i++;
        ok = s[i] == expected[i];
    }
    free(s);
    if (t)
        FPDFText_ClosePage(t);
    FPDF_ClosePage(p);
    return ok;
}
static int available_letters(FPDF_PAGE page, FPDF_PAGEOBJECT obj, const uint16_t *value) {
    FPDF_TEXTPAGE text = FPDFText_LoadPage(page);
    if (!text)
        return 0;
    uint16_t *original = object_text(obj, text);
    int ok = original != NULL;
    for (size_t i = 0; ok && value[i]; i++) {
        size_t j = 0;
        while (original[j] && original[j] != value[i])
            j++;
        ok = original[j] != 0;
    }
    free(original);
    FPDFText_ClosePage(text);
    return ok;
}
int pdf_replace(Pdf *pdf, int page, int index, const uint16_t *value, const char *path) {
    if (!value || !value[0] || index < 0)
        return 0;
    for (size_t i = 0; value[i]; i++)
        if (i >= 2048 || value[i] < 32 || value[i] > 126)
            return 0;
    FPDF_DOCUMENT copy = FPDF_LoadMemDocument64(pdf->bytes, pdf->size, NULL);
    if (!copy)
        return 0;
    FPDF_PAGE p = FPDF_LoadPage(copy, page);
    int ok = 0;
    FPDF_PAGEOBJECT obj = p ? FPDFPage_GetObject(p, index) : NULL;
    if (obj && FPDFPageObj_GetType(obj) == FPDF_PAGEOBJ_TEXT) {
        FPDF_FONT font = FPDFTextObj_GetFont(obj);
        char base[100] = {0};
        float l, b, r, t, nl, nb, nr, nt;
        if (font && FPDFFont_GetBaseFontName(font, base, sizeof base) <= sizeof base &&
            (!strcmp(base, "Helvetica") || !strcmp(base, "Times-Roman") ||
             !strcmp(base, "Courier") || available_letters(p, obj, value)) &&
            FPDFPageObj_GetBounds(obj, &l, &b, &r, &t) && FPDFText_SetText(obj, value) &&
            FPDFPageObj_GetBounds(obj, &nl, &nb, &nr, &nt) && nl >= l - 1 && nr <= r + 1 &&
            nb >= b - 2 && nt <= t + 2)
            ok = FPDFPage_GenerateContent(p);
    }
    if (p)
        FPDF_ClosePage(p);
    if (ok)
        ok = save_new(copy, path);
    FPDF_CloseDocument(copy);
    if (ok) {
        Pdf check;
        ok = pdf_open(&check, path);
        if (ok)
            ok = FPDF_GetPageCount(check.doc) == FPDF_GetPageCount(pdf->doc) &&
                 same_text(check.doc, page, index, value);
        pdf_close(&check);
        if (!ok)
            discard(path);
    }
    return ok;
}
int pdf_pages(Pdf *pdf, const char *range, int turns, Pdf *append, const char *path) {
    if (turns < 0 || turns > 3)
        return 0;
    FPDF_DOCUMENT doc = FPDF_CreateNewDocument();
    if (!doc)
        return 0;
    int ok = FPDF_ImportPages(doc, pdf->doc, range && *range ? range : NULL, 0);
    if (ok && append)
        ok = FPDF_ImportPages(doc, append->doc, NULL, FPDF_GetPageCount(doc));
    for (int i = 0; ok && turns && i < FPDF_GetPageCount(doc); i++) {
        FPDF_PAGE page = FPDF_LoadPage(doc, i);
        if (!page) {
            ok = 0;
            break;
        }
        FPDFPage_SetRotation(page, (FPDFPage_GetRotation(page) + turns) % 4);
        FPDF_ClosePage(page);
    }
    int count = FPDF_GetPageCount(doc);
    ok = ok && count > 0 && save_new(doc, path);
    FPDF_CloseDocument(doc);
    if (ok) {
        Pdf check;
        ok = pdf_open(&check, path) && FPDF_GetPageCount(check.doc) == count;
        pdf_close(&check);
        if (!ok)
            discard(path);
    }
    return ok;
}
int pdf_find(Pdf *pdf, int start, const uint16_t *needle) {
    int count = FPDF_GetPageCount(pdf->doc);
    if (!needle || !*needle || !count)
        return -1;
    for (int n = 0; n < count; n++) {
        int i = (start + n) % count;
        FPDF_PAGE page = FPDF_LoadPage(pdf->doc, i);
        if (!page)
            continue;
        FPDF_TEXTPAGE t = FPDFText_LoadPage(page);
        FPDF_SCHHANDLE search = t ? FPDFText_FindStart(t, needle, 0, 0) : NULL;
        int found = search && FPDFText_FindNext(search);
        if (search)
            FPDFText_FindClose(search);
        if (t)
            FPDFText_ClosePage(t);
        FPDF_ClosePage(page);
        if (found)
            return i;
    }
    return -1;
}
int pdf_export_text(Pdf *pdf, const char *path) {
    FILE *out = open_output(path);
    if (!out)
        return 0;
    int ok = 1, count = FPDF_GetPageCount(pdf->doc);
    for (int i = 0; i < count && ok; i++) {
        FPDF_PAGE p = FPDF_LoadPage(pdf->doc, i);
        FPDF_TEXTPAGE t = p ? FPDFText_LoadPage(p) : NULL;
        ok = t != NULL;
        int n = t ? FPDFText_CountChars(t) : 0;
        if (n < 0)
            ok = 0;
        for (int j = 0; ok && j < n; j++) {
            uint32_t cp = FPDFText_GetUnicode(t, j);
            unsigned char buf[4];
            size_t size;
            if (!cp)
                continue;
            if (cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
                cp = 0xfffd;
            if (cp < 128) {
                buf[0] = (unsigned char)cp;
                size = 1;
            } else if (cp < 2048) {
                buf[0] = (unsigned char)(0xc0 | (cp >> 6));
                buf[1] = 0x80 | (cp & 63);
                size = 2;
            } else if (cp < 65536) {
                buf[0] = (unsigned char)(0xe0 | (cp >> 12));
                buf[1] = 0x80 | ((cp >> 6) & 63);
                buf[2] = 0x80 | (cp & 63);
                size = 3;
            } else {
                buf[0] = (unsigned char)(0xf0 | (cp >> 18));
                buf[1] = 0x80 | ((cp >> 12) & 63);
                buf[2] = 0x80 | ((cp >> 6) & 63);
                buf[3] = 0x80 | (cp & 63);
                size = 4;
            }
            ok = fwrite(buf, 1, size, out) == size;
        }
        if (t)
            FPDFText_ClosePage(t);
        if (p)
            FPDF_ClosePage(p);
        if (i + 1 < count && ok)
            ok = fputc('\f', out) != EOF;
    }
    if (fclose(out) != 0)
        ok = 0;
    if (!ok)
        discard(path);
    return ok;
}
