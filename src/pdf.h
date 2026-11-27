#ifndef NATIVE_ERP_PDF_H
#define NATIVE_ERP_PDF_H
#include <fpdfview.h>
#include <fpdf_text.h>
#include <stdint.h>
typedef struct {
    unsigned char *bytes;
    size_t size;
    FPDF_DOCUMENT doc;
} Pdf;
typedef struct {
    int index;
    float left, bottom, right, top;
    uint16_t *text;
} PdfObject;
typedef int (*PdfVisit)(void *, const PdfObject *);
int pdf_open(Pdf *pdf, const char *utf8path);
void pdf_close(Pdf *pdf);
int pdf_objects(Pdf *pdf, int page, PdfVisit visit, void *ctx);
int pdf_replace(Pdf *pdf, int page, int index, const uint16_t *replacement, const char *new_path);
int pdf_pages(Pdf *pdf, const char *range, int quarter_turns, Pdf *append, const char *new_path);
int pdf_export_text(Pdf *pdf, const char *new_path);
int pdf_find(Pdf *pdf, int start, const uint16_t *needle);
#endif
