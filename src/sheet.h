#ifndef NATIVE_ERP_SHEET_H
#define NATIVE_ERP_SHEET_H
#include <stddef.h>
#include "export.h"

typedef struct SheetBook SheetBook;
SheetBook *sheet_book_new(void);
void sheet_book_free(SheetBook *book);
/* Returns the sheet index, or -1 on invalid input, duplicate name, or allocation failure. */
int sheet_add(SheetBook *book, const char *name);
int sheet_set(SheetBook *book, int sheet, unsigned row, unsigned col, const char *text);
const char *sheet_get(const SheetBook *book, int sheet, unsigned row, unsigned col);
int sheet_count(const SheetBook *book);
const char *sheet_name(const SheetBook *book, int sheet);
void sheet_dimensions(const SheetBook *book, int sheet, unsigned *rows, unsigned *cols);
int sheet_csv_export(const SheetBook *book, int sheet, ExportReceipt *out);
int sheet_xlsx_export(const SheetBook *book, ExportReceipt *out);
#endif
