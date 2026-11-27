#include "pdf.h"
#include <fpdf_edit.h>
#include <fpdf_save.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int checks;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(x)) {                                                                                \
            fprintf(stderr, "PDF FAIL line %d: %s\n", __LINE__, #x);                               \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
typedef struct {
    FPDF_FILEWRITE api;
    FILE *fp;
} Output;
static int write_bytes(FPDF_FILEWRITE *api, const void *buf, unsigned long n) {
    return fwrite(buf, 1, n, ((Output *)api)->fp) == n;
}
static const uint16_t before[] = {'C', 'o', 'n', 't', 'r', 'a', 'c', 't', 0},
                      after[] = {'C', 'o', 's', 't', 0}, arabic[] = {0x639, 0x642, 0x62f, 0};
static int make_source(const char *path) {
    FPDF_DOCUMENT d = FPDF_CreateNewDocument();
    FPDF_PAGE p = FPDFPage_New(d, 0, 300, 220);
    FPDF_PAGEOBJECT t = FPDFPageObj_NewTextObj(d, "Helvetica", 16);
    FPDFText_SetText(t, before);
    FPDFPageObj_Transform(t, 1, 0, 0, 1, 20, 60);
    FPDFPage_InsertObject(p, t);
    int ok = FPDFPage_GenerateContent(p);
    FPDF_ClosePage(p);
    p = FPDFPage_New(d, 1, 300, 220);
    FPDF_BITMAP b = FPDFBitmap_Create(8, 8, 0);
    FPDFBitmap_FillRect(b, 0, 0, 8, 8, 0xff38659b);
    FPDF_PAGEOBJECT img = FPDFPageObj_NewImageObj(d);
    ok = ok && FPDFImageObj_SetBitmap(&p, 1, img, b) &&
         FPDFImageObj_SetMatrix(img, 50, 0, 0, 50, 10, 10);
    FPDFPage_InsertObject(p, img);
    ok = ok && FPDFPage_GenerateContent(p);
    FPDF_ClosePage(p);
    FILE *f = fopen(path, "wbx");
    if (!f)
        return 0;
    Output out = {{1, write_bytes}, f};
    ok = ok && FPDF_SaveAsCopy(d, &out.api, 0);
    fclose(f);
    FPDF_CloseDocument(d);
    FPDFBitmap_Destroy(b);
    return ok;
}
static int tally(void *ctx, const PdfObject *o) {
    (*(int *)ctx)++;
    return o->text != NULL && o->right >= o->left;
}
int main(int argc, char **argv) {
    if (argc != 6)
        return 2;
    FPDF_InitLibrary();
    CHECK(make_source(argv[1]));
    Pdf src;
    CHECK(pdf_open(&src, argv[1]));
    CHECK(FPDF_GetPageCount(src.doc) == 2);
    int n = 0;
    CHECK(pdf_objects(&src, 0, tally, &n) && n == 1);
    n = 0;
    CHECK(pdf_objects(&src, 1, tally, &n) && n == 0);
    CHECK(pdf_find(&src, 0, before) == 0);
    CHECK(pdf_find(&src, 1, after) == -1);
    CHECK(!pdf_replace(&src, 0, 0, arabic, argv[2]));
    CHECK(pdf_replace(&src, 0, 0, after, argv[2]));
    CHECK(!pdf_replace(&src, 0, 0, after, argv[1]));
    CHECK(!pdf_replace(&src, 0, 0, after, argv[2]));
    Pdf edited;
    CHECK(pdf_open(&edited, argv[2]));
    CHECK(pdf_find(&edited, 0, after) == 0);
    CHECK(pdf_find(&src, 0, before) == 0);
    CHECK(pdf_pages(&src, "2,1", 1, &edited, argv[3]));
    Pdf merged;
    CHECK(pdf_open(&merged, argv[3]));
    CHECK(FPDF_GetPageCount(merged.doc) == 4);
    FPDF_PAGE p = FPDF_LoadPage(merged.doc, 0);
    CHECK(p && FPDFPage_GetRotation(p) == 1);
    FPDF_ClosePage(p);
    n = 0;
    CHECK(pdf_objects(&merged, 0, tally, &n) && n == 0);
    CHECK(pdf_pages(&src, "1", 0, NULL, argv[4]));
    CHECK(!pdf_pages(&src, "42", 0, NULL, argv[4]));
    FPDF_BITMAP b = FPDFBitmap_Create(300, 220, 0);
    CHECK(b != NULL);
    p = FPDF_LoadPage(src.doc, 1);
    CHECK(p != NULL);
    FPDFBitmap_FillRect(b, 0, 0, 300, 220, 0xffffffff);
    FPDF_RenderPageBitmap(b, p, 0, 0, 300, 220, 0, 0);
    unsigned char *pixels = FPDFBitmap_GetBuffer(b);
    int ink = 0;
    for (int i = 0; i < 220 * FPDFBitmap_GetStride(b); i += 4)
        if (pixels[i] != 255)
            ink++;
    CHECK(ink > 0);
    FPDFBitmap_Destroy(b);
    FPDF_ClosePage(p);
    CHECK(pdf_export_text(&src, argv[5]));
    CHECK(!pdf_export_text(&src, argv[5]));
    FILE *txt = fopen(argv[5], "rb");
    char sample[48] = {0};
    CHECK(txt && fread(sample, 1, sizeof sample - 1, txt) >= 8);
    fclose(txt);
    CHECK(strstr(sample, "Contract") != NULL);
    pdf_close(&src);
    pdf_close(&edited);
    pdf_close(&merged);
    FPDF_DestroyLibrary();
    printf("PDF assertions=%d rendered_nonwhite_pixels=%d\n", checks, ink);
    return 0;
}
