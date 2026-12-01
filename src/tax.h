#ifndef NATIVE_ERP_TAX_H
#define NATIVE_ERP_TAX_H
#include "store.h"
#include "export.h"

/* Standard = 15%; zero and exempt remain distinct categories at a zero rate. */
int tax_line(int64_t net_halalas, const char *code, int64_t *tax_halalas);
int tax_summary(Store *, const char *company, ExportReceipt *csv, ExportReceipt *json);
#endif
