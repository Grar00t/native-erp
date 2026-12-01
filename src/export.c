#include "export.h"
#include "hash.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int export_finish(char *data, size_t length, ExportReceipt *out) {
    if (!out) {
        free(data);
        return 0;
    }
    memset(out, 0, sizeof *out);
    if (!data || !hash_sha256(data, length, out->sha256)) {
        free(data);
        return 0;
    }
    out->data = data;
    out->length = length;
    return 1;
}
void export_free(ExportReceipt *receipt) {
    if (receipt) {
        free(receipt->data);
        memset(receipt, 0, sizeof *receipt);
    }
}
int export_write(const char *path, const ExportReceipt *receipt) {
    char digest[65];
    if (!path || !*path || strchr(path, '\n') || strchr(path, '\r') || !receipt || !receipt->data ||
        !hash_sha256(receipt->data, receipt->length, digest) || strcmp(digest, receipt->sha256))
        return 0;
    size_t n = strlen(path);
    if (n > SIZE_MAX - 8)
        return 0;
    char *sidecar = (char *)malloc(n + 8);
    if (!sidecar)
        return 0;
    memcpy(sidecar, path, n);
    memcpy(sidecar + n, ".sha256", 8);
    FILE *sum = fopen(sidecar, "wbx");
    if (!sum) {
        free(sidecar);
        return 0;
    }
    FILE *f = fopen(path, "wbx");
    if (!f) {
        fclose(sum);
        remove(sidecar);
        free(sidecar);
        return 0;
    }
    const char *name = path;
    for (const char *p = path; *p; ++p)
        if (*p == '/' || *p == '\\')
            name = p + 1;
    int ok = fwrite(receipt->data, 1, receipt->length, f) == receipt->length;
    if (fflush(f))
        ok = 0;
    if (fclose(f))
        ok = 0;
    if (fprintf(sum, "%s  %s\n", digest, name) < 0)
        ok = 0;
    if (fflush(sum))
        ok = 0;
    if (fclose(sum))
        ok = 0;
    if (!ok) {
        remove(path);
        remove(sidecar);
    }
    free(sidecar);
    return ok;
}
