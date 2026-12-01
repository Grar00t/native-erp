/* Flat C ABI over the records library for the Avalonia front end (P/Invoke).
   Reads return malloc-owned UTF-8 JSON that the caller releases with erp_free.
   Monetary values stay int64 halalas end to end; JSON carries them as integers. */
#include "accounts.h"
#include "dashboard.h"
#include "order.h"
#include "purchase.h"
#include "store.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define ERP_API __declspec(dllexport)
#else
#define ERP_API __attribute__((visibility("default")))
#endif

typedef struct {
    char *data;
    size_t length, capacity;
    int failed;
} Json;

static void put(Json *j, const char *bytes, size_t n) {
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
static void raw(Json *j, const char *s) { put(j, s, strlen(s)); }
static void fmt(Json *j, const char *f, ...) {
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
static void str(Json *j, const char *s) {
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
static char *finish(Json *j) {
    if (j->failed) {
        free(j->data);
        return NULL;
    }
    return j->data;
}

ERP_API Store *erp_open(const char *path) {
    Store *s = calloc(1, sizeof *s);
    if (s && !store_open(s, path) && !s->error[0])
        snprintf(s->error, sizeof s->error, "OPEN_FAILED");
    return s;
}
ERP_API int erp_is_open(const Store *s) { return s && s->db; }
ERP_API const char *erp_error(const Store *s) { return s ? s->error : "NO_STORE"; }
ERP_API void erp_close(Store *s) {
    if (!s)
        return;
    if (s->db)
        store_close(s);
    free(s);
}
ERP_API void erp_free(char *p) { free(p); }

ERP_API int erp_write(Store *s, int op, const char *company, const char *ref, const char *details,
                      const char *qty, const char *amount) {
    return store_write(s, (enum Operation)op, company, ref, details, qty, amount);
}

typedef struct {
    Json *json;
    const char *const *names;
    int columns, rows;
} Rows;
static int visit(void *ctx, int n, const char **cells) {
    Rows *r = ctx;
    raw(r->json, r->rows++ ? ",{" : "{");
    for (int i = 0; i < n && i < r->columns; ++i) {
        if (i)
            raw(r->json, ",");
        str(r->json, r->names[i]);
        raw(r->json, ":");
        str(r->json, cells[i]);
    }
    raw(r->json, "}");
    return !r->json->failed;
}

ERP_API char *erp_companies(Store *s) {
    static const char *const names[] = {"code", "name"};
    Json j = {0};
    Rows r = {&j, names, 2, 0};
    raw(&j, "[");
    int ok = store_companies(s, visit, &r);
    raw(&j, "]");
    if (!ok)
        j.failed = 1;
    return finish(&j);
}

ERP_API char *erp_search(Store *s, const char *company, int scope, const char *term) {
    static const char *const names[] = {"kind", "ref", "details", "state", "qty", "amount"};
    Json j = {0};
    Rows r = {&j, names, 6, 0};
    raw(&j, "[");
    int ok = store_search(s, company, (enum Scope)scope, term ? term : "", visit, &r);
    raw(&j, "]");
    if (!ok)
        j.failed = 1;
    return finish(&j);
}

ERP_API char *erp_dashboard(Store *s, const char *company) {
    DashboardCounts c;
    if (!dashboard_read(s, company ? company : "", &c))
        return NULL;
    Json j = {0};
    raw(&j, "{\"workspace\":[");
    for (int i = 0; i < DASH_KPIS; ++i)
        fmt(&j, i ? ",%lld" : "%lld", (long long)c.workspace[i]);
    raw(&j, "],\"company\":[");
    for (int i = 0; i < DASH_CATEGORIES; ++i)
        fmt(&j, i ? ",%lld" : "%lld", (long long)c.company[i]);
    fmt(&j, "],\"references\":%lld,\"recent\":[", (long long)c.references);
    for (int i = 0; i < c.shown; ++i) {
        raw(&j, i ? ",{\"ref\":" : "{\"ref\":");
        str(&j, c.recent[i].reference);
        raw(&j, ",\"action\":");
        str(&j, c.recent[i].action);
        raw(&j, ",\"order\":");
        str(&j, c.recent[i].order_ref);
        fmt(&j, ",\"events\":%lld}", (long long)c.recent[i].events);
    }
    raw(&j, "]}");
    return finish(&j);
}

ERP_API char *erp_order(Store *s, const char *company, const char *reference) {
    OrderStatement *o = order_read(s, company, reference);
    if (!o)
        return NULL;
    size_t length = 0;
    char *json = order_json(o, &length);
    order_free(o);
    return json;
}

ERP_API int erp_purchase_order(Store *s, const char *company, const char *ref, const char *title,
                               const char *date, const char *item, int64_t qty,
                               int64_t unit_price_halalas, const char *tax_code) {
    PurchaseLine line = {1, item, title, qty, unit_price_halalas, tax_code};
    return purchase_order(s, company, ref, title, date, &line, 1);
}
ERP_API int erp_purchase_receive(Store *s, const char *company, const char *ref, const char *po,
                                 const char *date, int64_t qty) {
    PurchaseDocumentLine line = {1, 1, qty, 0};
    return purchase_receive(s, company, ref, po, date, &line, 1);
}
ERP_API int erp_purchase_invoice(Store *s, const char *company, const char *ref, const char *po,
                                 const char *date, int64_t qty, int64_t unit_price_halalas) {
    PurchaseDocumentLine line = {1, 1, qty, unit_price_halalas};
    return purchase_invoice(s, company, ref, po, date, &line, 1);
}

ERP_API int erp_account_create(Store *s, const char *company, const char *code, const char *name_ar,
                               const char *name_en, const char *type) {
    return accounts_create(s, company, code, name_ar, name_en, type);
}
ERP_API int erp_account_post(Store *s, const char *company, const char *ref, const char *date,
                             const char *debit, const char *credit, int64_t amount_halalas) {
    return accounts_post(s, company, ref, date, debit, credit, amount_halalas);
}
/* report: 0 trial balance, 1 profit and loss, 2 balance sheet. Returns the JSON export bytes. */
ERP_API char *erp_accounts_report(Store *s, const char *company, const char *as_of, int report) {
    ExportReceipt out = {0};
    if (report < 0 || report > 2 ||
        !accounts_report(s, company, as_of, (AccountsReport)report, ACCOUNT_JSON, &out))
        return NULL;
    char *copy = malloc(out.length + 1);
    if (copy) {
        memcpy(copy, out.data, out.length);
        copy[out.length] = 0;
    }
    export_free(&out);
    return copy;
}
