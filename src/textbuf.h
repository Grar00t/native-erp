#ifndef NATIVE_ERP_TEXTBUF_H
#define NATIVE_ERP_TEXTBUF_H
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>

typedef struct {
    char *data;
    size_t len, cap;
    int failed;
} TextBuffer;
static inline void tb_bytes(TextBuffer *b, const void *data, size_t n) {
    if (b->failed)
        return;
    if (n >= SIZE_MAX - b->len) {
        b->failed = 1;
        return;
    }
    size_t need = b->len + n + 1;
    if (need > b->cap) {
        size_t cap = b->cap ? b->cap : 512;
        while (cap < need && cap <= SIZE_MAX / 2)
            cap *= 2;
        if (cap < need)
            cap = need;
        char *p = realloc(b->data, cap);
        if (!p) {
            b->failed = 1;
            return;
        }
        b->data = p;
        b->cap = cap;
    }
    if (n)
        memcpy(b->data + b->len, data, n);
    b->len += n;
    b->data[b->len] = 0;
}
static inline void tb_put(TextBuffer *b, const char *s) {
    tb_bytes(b, s, strlen(s));
}
static inline void tb_printf(TextBuffer *b, const char *fmt, ...) {
    va_list a, c;
    va_start(a, fmt);
    va_copy(c, a);
    int n = vsnprintf(NULL, 0, fmt, a);
    va_end(a);
    if (n < 0)
        b->failed = 1;
    else {
        char *s = malloc((size_t)n + 1);
        if (!s)
            b->failed = 1;
        else {
            vsnprintf(s, (size_t)n + 1, fmt, c);
            tb_bytes(b, s, (size_t)n);
            free(s);
        }
    }
    va_end(c);
}
static inline void tb_json(TextBuffer *b, const char *s) {
    static const char hex[] = "0123456789abcdef";
    tb_put(b, "\"");
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        unsigned c = *p;
        if (c == '"' || c == '\\') {
            char v[2] = {'\\', (char)c};
            tb_bytes(b, v, 2);
        } else if (c < 32) {
            char v[6] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15]};
            tb_bytes(b, v, 6);
        } else
            tb_bytes(b, p, 1);
    }
    tb_put(b, "\"");
}
static inline void tb_csv(TextBuffer *b, const char *s) {
    tb_put(b, "\"");
    for (const char *p = s; *p; ++p) {
        if (*p == '"')
            tb_put(b, "\"");
        tb_bytes(b, p, 1);
    }
    tb_put(b, "\"");
}
/* XML 1.0 character repertoire, including UTF-8 validity. */
static inline int tb_xml_valid(const char *s) {
    if (!s)
        return 0;
    const unsigned char *p = (const unsigned char *)s;
    size_t len = strlen(s);
    for (size_t i = 0; i < len;) {
        unsigned c = p[i++], n = 0, min = 0;
        if (c >= 128) {
            if (c >= 0xc2 && c <= 0xdf) {
                n = 1;
                min = 0x80;
                c &= 31;
            } else if (c >= 0xe0 && c <= 0xef) {
                n = 2;
                min = 0x800;
                c &= 15;
            } else if (c >= 0xf0 && c <= 0xf4) {
                n = 3;
                min = 0x10000;
                c &= 7;
            } else
                return 0;
            if (n > len - i)
                return 0;
            for (unsigned j = 0; j < n; ++j) {
                if ((p[i] & 0xc0) != 0x80)
                    return 0;
                c = (c << 6) | (p[i++] & 63);
            }
            if (c < min)
                return 0;
        }
        if (!((c >= 0x20 && c <= 0xd7ff) || (c >= 0xe000 && c <= 0xfffd) ||
              (c >= 0x10000 && c <= 0x10ffff) || c == 9 || c == 10 || c == 13))
            return 0;
    }
    return 1;
}
static inline void tb_xml(TextBuffer *b, const char *s) {
    if (!tb_xml_valid(s)) {
        b->failed = 1;
        return;
    }
    for (const char *p = s; *p; ++p) {
        switch (*p) {
        case '&':
            tb_put(b, "&amp;");
            break;
        case '<':
            tb_put(b, "&lt;");
            break;
        case '>':
            tb_put(b, "&gt;");
            break;
        case '"':
            tb_put(b, "&quot;");
            break;
        case '\'':
            tb_put(b, "&apos;");
            break;
        default:
            tb_bytes(b, p, 1);
        }
    }
}
#endif
