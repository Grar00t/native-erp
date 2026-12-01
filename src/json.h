#ifndef NATIVE_ERP_JSON_H
#define NATIVE_ERP_JSON_H
/* Growable UTF-8 JSON buffer for the C ABI. A failed allocation poisons the buffer and
   finish() then returns NULL. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *data;
    size_t length, capacity;
    int failed;
} Json;

static inline void put(Json *j, const char *bytes, size_t n) {
    if (j->failed)
        return;
    if (j->length + n + 1 > j->capacity) {
        size_t next = j->capacity ? j->capacity * 2 : 256;
        while (next < j->length + n + 1)
            next *= 2;
        char *grown = realloc(j->data, next);
        if (!grown) {
            j->failed = 1;
            return;
        }
        j->data = grown;
        j->capacity = next;
    }
    memcpy(j->data + j->length, bytes, n);
    j->length += n;
    j->data[j->length] = 0;
}
static inline void raw(Json *j, const char *s) {
    put(j, s, strlen(s));
}
static inline void fmt(Json *j, const char *f, ...) {
    char buffer[64];
    va_list a;
    va_start(a, f);
    int n = vsnprintf(buffer, sizeof buffer, f, a);
    va_end(a);
    if (n < 0 || (size_t)n >= sizeof buffer)
        j->failed = 1;
    else
        put(j, buffer, (size_t)n);
}
static inline void str(Json *j, const char *s) {
    raw(j, "\"");
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; ++p) {
        if (*p == '"' || *p == '\\') {
            char e[2] = {'\\', (char)*p};
            put(j, e, 2);
        } else if (*p < 0x20) {
            fmt(j, "\\u%04x", *p);
        } else {
            put(j, (const char *)p, 1);
        }
    }
    raw(j, "\"");
}
static inline char *finish(Json *j) {
    if (j->failed) {
        free(j->data);
        return NULL;
    }
    return j->data;
}

#endif
