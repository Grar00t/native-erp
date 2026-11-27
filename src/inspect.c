#include "pdf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif
static int count_object(void *ctx, const PdfObject *o) {
    (void)o;
    (*(int *)ctx)++;
    return 1;
}
static int print_object(void *ctx, const PdfObject *o) {
    (void)ctx;
    printf("%d\t%.2f,%.2f,%.2f,%.2f\t", o->index, o->left, o->bottom, o->right, o->top);
    for (size_t i = 0; o->text[i]; i++) {
        unsigned c = o->text[i];
        if (c >= 32 && c <= 126)
            putchar((int)c);
        else
            printf("\\u%04x", c);
    }
    putchar('\n');
    return !ferror(stdout);
}
static int parse_index(const char *s, int *out) {
    if (!*s)
        return 0;
    int n = 0;
    for (; *s; s++) {
        int d = *s - '0';
        if (d < 0 || d > 9 || n > (INT_MAX - d) / 10)
            return 0;
        n = 10 * n + d;
    }
    *out = n;
    return 1;
}
static int inspect(int argc, char **args) {
    if (argc != 2 && argc != 3 && argc != 6) {
        fputs("pdf-inspect FILE [PAGE [OBJECT ASCII_TEXT NEW_FILE]]\n", stderr);
        return 2;
    }
    FPDF_InitLibrary();
    Pdf doc;
    int ok = pdf_open(&doc, args[1]);
    if (!ok) {
        fputs("PDF_OPEN_FAILED\n", stderr);
        FPDF_DestroyLibrary();
        return 1;
    }
    int pages = FPDF_GetPageCount(doc.doc), total = 0;
    if (argc == 2) {
        for (int i = 0; i < pages && ok; i++)
            ok = pdf_objects(&doc, i, count_object, &total);
        printf("{\"pages\":%d,\"top_level_text_objects\":%d,\"inspection_complete\":%s}\n", pages,
               total, ok ? "true" : "false");
    } else {
        int page = 0;
        ok = parse_index(args[2], &page) && page >= 1 && page <= pages;
        if (ok && argc == 3)
            ok = pdf_objects(&doc, page - 1, print_object, NULL);
        if (ok && argc == 6) {
            int idx = 0;
            size_t n = strlen(args[4]);
            uint16_t *value = n <= 2048 ? calloc(n + 1, sizeof *value) : NULL;
            ok = value && parse_index(args[3], &idx);
            for (size_t i = 0; ok && i < n; i++)
                value[i] = (unsigned char)args[4][i];
            if (ok)
                ok = pdf_replace(&doc, page - 1, idx, value, args[5]);
            free(value);
            if (ok)
                puts("SAVED_AND_REOPENED");
        }
        if (!ok)
            fputs("OPERATION_REJECTED\n", stderr);
    }
    pdf_close(&doc);
    FPDF_DestroyLibrary();
    return !ok;
}
int main(int argc, char **argv) {
#ifdef _WIN32
    int count = 0;
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!wide)
        return 2;
    char **args = calloc((size_t)count, sizeof *args);
    int ok = args != NULL, result = 2;
    for (int i = 0; ok && i < count; i++) {
        int n =
            WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide[i], -1, NULL, 0, NULL, NULL);
        args[i] = n ? malloc((size_t)n) : NULL;
        ok = args[i] != NULL;
        if (ok)
            ok = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, args[i], n, NULL, NULL) > 0;
    }
    if (ok)
        result = inspect(count, args);
    if (args)
        for (int i = 0; i < count; i++)
            free(args[i]);
    free(args);
    LocalFree(wide);
    return result;
#else
    return inspect(argc, argv);
#endif
}
