/* Flat C ABI for the document tools (PDF inspector) of the Avalonia front end. These calls
   read local files the user opens; they touch no ERP data and take no acting user. */
#include "pdf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define DOC_API __declspec(dllexport)
#else
#define DOC_API __attribute__((visibility("default")))
#endif

static int initialized;

DOC_API Pdf *doc_pdf_open(const char *path) {
    if (!initialized) {
        FPDF_InitLibrary();
        initialized = 1;
    }
    Pdf *p = calloc(1, sizeof *p);
    if (p && !pdf_open(p, path)) {
        free(p);
        return NULL;
    }
    return p;
}
DOC_API void doc_pdf_close(Pdf *p) {
    if (p) {
        pdf_close(p);
        free(p);
    }
}
DOC_API int doc_pdf_pages(Pdf *p) { return p && p->doc ? FPDF_GetPageCount(p->doc) : -1; }
DOC_API int doc_pdf_page_size(Pdf *p, int page, double *width, double *height) {
    FPDF_PAGE pg = p && p->doc ? FPDF_LoadPage(p->doc, page) : NULL;
    if (!pg)
        return 0;
    *width = FPDF_GetPageWidthF(pg);
    *height = FPDF_GetPageHeightF(pg);
    FPDF_ClosePage(pg);
    return 1;
}
/* Renders the page into a caller-owned BGRA buffer of width x height (stride bytes per row). */
DOC_API int doc_pdf_render(Pdf *p, int page, int width, int height, unsigned char *bgra, int stride) {
    FPDF_PAGE pg = p && p->doc ? FPDF_LoadPage(p->doc, page) : NULL;
    if (!pg || width <= 0 || height <= 0 || !bgra)
        return 0;
    FPDF_BITMAP bitmap = FPDFBitmap_CreateEx(width, height, FPDFBitmap_BGRA, bgra, stride);
    int ok = bitmap != NULL;
    if (ok) {
        FPDFBitmap_FillRect(bitmap, 0, 0, width, height, 0xFFFFFFFF);
        FPDF_RenderPageBitmap(bitmap, pg, 0, 0, width, height, 0, FPDF_ANNOT);
        FPDFBitmap_Destroy(bitmap);
    }
    FPDF_ClosePage(pg);
    return ok;
}

typedef struct {
    char *data;
    size_t length, capacity;
    int failed, n;
} Out;
static void put(Out *o, const char *s, size_t n) {
    if (o->failed)
        return;
    if (o->length + n + 1 > o->capacity) {
        size_t next = o->capacity ? o->capacity * 2 : 256;
        while (next < o->length + n + 1)
            next *= 2;
        char *grown = realloc(o->data, next);
        if (!grown) {
            o->failed = 1;
            return;
        }
        o->data = grown;
        o->capacity = next;
    }
    memcpy(o->data + o->length, s, n);
    o->length += n;
    o->data[o->length] = 0;
}
/* UTF-16 (from PDFium) to JSON-escaped UTF-8. */
static void text(Out *o, const uint16_t *t) {
    put(o, "\"", 1);
    for (size_t i = 0; t && t[i]; ++i) {
        uint32_t c = t[i];
        if (c >= 0xD800 && c <= 0xDBFF && t[i + 1] >= 0xDC00 && t[i + 1] <= 0xDFFF)
            c = 0x10000 + ((c - 0xD800) << 10) + (t[++i] - 0xDC00);
        char b[8];
        int n;
        if (c == '"' || c == '\\')
            n = snprintf(b, sizeof b, "\\%c", (char)c);
        else if (c < 0x20)
            n = snprintf(b, sizeof b, "\\u%04x", c);
        else if (c < 0x80)
            b[0] = (char)c, n = 1;
        else if (c < 0x800)
            b[0] = (char)(0xC0 | c >> 6), b[1] = (char)(0x80 | (c & 63)), n = 2;
        else if (c < 0x10000)
            b[0] = (char)(0xE0 | c >> 12), b[1] = (char)(0x80 | (c >> 6 & 63)),
            b[2] = (char)(0x80 | (c & 63)), n = 3;
        else
            b[0] = (char)(0xF0 | c >> 18), b[1] = (char)(0x80 | (c >> 12 & 63)),
            b[2] = (char)(0x80 | (c >> 6 & 63)), b[3] = (char)(0x80 | (c & 63)), n = 4;
        put(o, b, (size_t)n);
    }
    put(o, "\"", 1);
}
static int visit(void *ctx, const PdfObject *object) {
    Out *o = ctx;
    char b[160];
    int n = snprintf(b, sizeof b, "%s{\"index\":%d,\"left\":%.2f,\"bottom\":%.2f,\"right\":%.2f,"
                                  "\"top\":%.2f,\"text\":",
                     o->n++ ? "," : "", object->index, object->left, object->bottom,
                     object->right, object->top);
    put(o, b, (size_t)n);
    text(o, object->text);
    put(o, "}", 1);
    return !o->failed;
}
/* Text objects of a page as JSON: index, bounds in PDF points, text. */
DOC_API char *doc_pdf_objects(Pdf *p, int page) {
    Out o = {0};
    put(&o, "[", 1);
    int ok = p && pdf_objects(p, page, visit, &o);
    put(&o, "]", 1);
    if (!ok || o.failed) {
        free(o.data);
        return NULL;
    }
    return o.data;
}
DOC_API void doc_free(char *p) { free(p); }
