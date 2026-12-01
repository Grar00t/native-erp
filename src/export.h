#ifndef NATIVE_ERP_EXPORT_H
#define NATIVE_ERP_EXPORT_H
#include <stddef.h>
typedef struct {
    char *data;
    size_t length;
    char sha256[65];
} ExportReceipt;
/* Consumes malloc_owned on both success and failure. out must be empty. */
int export_finish(char *malloc_owned, size_t length, ExportReceipt *out);
void export_free(ExportReceipt *receipt);
/* Writes exact bytes and <path>.sha256; refuses to overwrite either path. */
int export_write(const char *path, const ExportReceipt *receipt);
#endif
