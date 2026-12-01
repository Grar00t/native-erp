/* Flat C ABI over the records library for the Avalonia front end (P/Invoke).
   Every entry point after erp_open takes the acting user and checks a permission in the core
   (access.c) before it reads or writes; denials are appended to the audit hash chain.
   Reads return malloc-owned UTF-8 JSON that the caller releases with erp_free.
   Monetary values stay int64 halalas end to end. Lists page by key, never by OFFSET. */
#include "access.h"
#include "accounts.h"
#include "audit.h"
#include "dashboard.h"
#include "order.h"
#include "purchase.h"
#include "store.h"
#include <stdarg.h>
#include <stdint.h>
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

/* Diagnostics: with ERP_PROFILE_MS=<n>, statements slower than n ms are appended to the file
   named by ERP_PROFILE_FILE (or stderr). */
static int profile(unsigned type, void *ctx, void *statement, void *elapsed_ns) {
    (void)type;
    sqlite3_int64 ns = *(sqlite3_int64 *)elapsed_ns;
    if (ns >= (sqlite3_int64)(intptr_t)ctx * 1000000) {
        char *sql = sqlite3_expanded_sql((sqlite3_stmt *)statement);
        const char *path = getenv("ERP_PROFILE_FILE");
        FILE *out = path && *path ? fopen(path, "a") : stderr;
        if (out) {
            fprintf(out, "[erp-profile] %.3f ms %.300s\n", ns / 1e6, sql ? sql : "?");
            if (out != stderr)
                fclose(out);
        }
        sqlite3_free(sql);
    }
    return 0;
}

ERP_API Store *erp_open(const char *path) {
    Store *s = calloc(1, sizeof *s);
    if (s && !store_open(s, path) && !s->error[0])
        snprintf(s->error, sizeof s->error, "OPEN_FAILED");
    const char *threshold = getenv("ERP_PROFILE_MS");
    if (s && s->db && threshold && *threshold)
        sqlite3_trace_v2(s->db, SQLITE_TRACE_PROFILE, profile, (void *)(intptr_t)atoi(threshold));
    return s;
}
ERP_API int erp_is_open(const Store *s) { return s && s->db; }
ERP_API const char *erp_error(const Store *s) { return s ? s->error : "NO_STORE"; }
ERP_API void erp_close(Store *s) {
    if (!s)
        return;
    if (s->db) {
        if (s->bulk)
            sqlite3_exec(s->db, "ROLLBACK", NULL, NULL, NULL);
        store_close(s);
    }
    free(s);
}
ERP_API void erp_free(char *p) { free(p); }
ERP_API const char *erp_sqlite_option(int i) { return sqlite3_compileoption_get(i); }
ERP_API const char *erp_sqlite_version(void) { return sqlite3_libversion(); }

#define REQUIRE(module, action, company, target)                                               \
    if (!access_require(s, user, company, module, action, target))                              \
    return 0

/* ---- identity and roles ---------------------------------------------------------------- */
ERP_API int erp_bootstrap(Store *s, const char *user, const char *display) {
    return access_bootstrap(s, user, display);
}
ERP_API int erp_user_add(Store *s, const char *user, const char *name, const char *display) {
    return access_user_add(s, user, name, display);
}
ERP_API int erp_role_grant(Store *s, const char *user, const char *who, const char *company,
                           const char *role) {
    return access_grant(s, user, who, company, role);
}
/* JSON array of "module.action" the user may perform on the company. Reading one's own
   permissions needs no permission. */
ERP_API char *erp_permissions(Store *s, const char *user, const char *company) {
    sqlite3_stmt *p = NULL;
    Json j = {0};
    raw(&j, "[");
    int ok = sqlite3_prepare_v2(s->db,
                                "SELECT DISTINCT rp.module||'.'||rp.action FROM user_roles ur JOIN "
                                "users u ON u.name=ur.user AND u.active=1 JOIN role_permissions rp "
                                "ON rp.role=ur.role WHERE ur.user=?1 AND ur.company IN(?2,'*') "
                                "ORDER BY 1",
                                -1, &p, NULL) == SQLITE_OK &&
             sqlite3_bind_text(p, 1, user, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_bind_text(p, 2, company && *company ? company : "*", -1, SQLITE_TRANSIENT) ==
                 SQLITE_OK;
    int rc, n = 0;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        if (n++)
            raw(&j, ",");
        str(&j, (const char *)sqlite3_column_text(p, 0));
    }
    sqlite3_finalize(p);
    raw(&j, "]");
    if (!ok)
        j.failed = 1;
    return finish(&j);
}

/* ---- companies and records ---------------------------------------------------------------- */
ERP_API int erp_company_create(Store *s, const char *user, const char *code, const char *name) {
    return access_company_create(s, user, code, name);
}
/* Companies on which the user holds any role. */
ERP_API char *erp_companies(Store *s, const char *user) {
    sqlite3_stmt *p = NULL;
    Json j = {0};
    raw(&j, "[");
    int ok = sqlite3_prepare_v2(s->db,
                                "SELECT code,name FROM company c WHERE EXISTS(SELECT 1 FROM "
                                "user_roles ur JOIN users u ON u.name=ur.user AND u.active=1 WHERE "
                                "ur.user=?1 AND ur.company IN(c.code,'*')) ORDER BY code",
                                -1, &p, NULL) == SQLITE_OK &&
             sqlite3_bind_text(p, 1, user, -1, SQLITE_TRANSIENT) == SQLITE_OK;
    int rc, n = 0;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        raw(&j, n++ ? ",{\"code\":" : "{\"code\":");
        str(&j, (const char *)sqlite3_column_text(p, 0));
        raw(&j, ",\"name\":");
        str(&j, (const char *)sqlite3_column_text(p, 1));
        raw(&j, "}");
    }
    sqlite3_finalize(p);
    raw(&j, "]");
    if (!ok)
        j.failed = 1;
    return finish(&j);
}
ERP_API int erp_contract_create(Store *s, const char *user, const char *company, const char *ref,
                                const char *title, int64_t value_halalas) {
    REQUIRE("records", "create", company, ref);
    char value[24];
    snprintf(value, sizeof value, "%lld", (long long)value_halalas);
    return value_halalas >= 0 && store_write(s, CONTRACT, company, ref, title, NULL, value);
}
ERP_API int erp_contract_state(Store *s, const char *user, const char *company, const char *ref,
                               int close) {
    REQUIRE("records", "create", company, ref);
    return store_write(s, close ? CLOSE_CONTRACT : ACTIVATE, company, ref, NULL, NULL, NULL);
}

/* Keyset page over the five registers, ordered by (kind, ref).
   mode 0: list; mode 1: reference prefix (primary-key range); mode 2: substring search
   through the FTS5 trigram index (terms shorter than 3 characters fall back to mode 1).
   scope 0 = all kinds, else one kind (1 contract, 2 order, 3 receipt, 4 invoice, 5 journal).
   The page continues strictly after (after_kind, after_ref); no OFFSET is used. */
static const char *const page_sql[6] = {
    NULL,
    "SELECT ref,title,state,'',value FROM contract WHERE company=?1 AND ref>?2 AND ref>=?3 AND "
    "ref<?4 ORDER BY ref LIMIT ?5",
    "SELECT ref,title,'',qty,price FROM po WHERE company=?1 AND ref>?2 AND ref>=?3 AND ref<?4 "
    "ORDER BY ref LIMIT ?5",
    "SELECT ref,po,'',qty,'' FROM receipt WHERE company=?1 AND ref>?2 AND ref>=?3 AND ref<?4 "
    "ORDER BY ref LIMIT ?5",
    "SELECT ref,po,'',qty,price FROM invoice WHERE company=?1 AND ref>?2 AND ref>=?3 AND ref<?4 "
    "ORDER BY ref LIMIT ?5",
    "SELECT ref,debit||' / '||credit,'','',amount FROM journal WHERE company=?1 AND ref>?2 AND "
    "ref>=?3 AND ref<?4 ORDER BY ref LIMIT ?5",
};
static void row(Json *j, int *n, int kind, sqlite3_stmt *p, int first_column) {
    raw(j, (*n)++ ? ",{" : "{");
    fmt(j, "\"kind\":%d", kind);
    static const char *const names[] = {"ref", "details", "state", "qty", "amount"};
    for (int i = 0; i < 5; ++i) {
        raw(j, ",");
        str(j, names[i]);
        raw(j, ":");
        str(j, (const char *)sqlite3_column_text(p, first_column + i));
    }
    raw(j, "}");
}
static size_t utf8_chars(const char *t) {
    size_t n = 0;
    for (; *t; ++t)
        n += ((unsigned char)*t & 0xC0) != 0x80;
    return n;
}
ERP_API char *erp_page(Store *s, const char *user, const char *company, int scope, int mode,
                       const char *term, int after_kind, const char *after_ref, int limit) {
    if (!access_require(s, user, company, "records", "view", "-"))
        return NULL;
    if (scope < 0 || scope > 5 || mode < 0 || mode > 2 || limit < 1 || limit > 500) {
        snprintf(s->error, sizeof s->error, "INVALID_PAGE");
        return NULL;
    }
    term = term ? term : "";
    after_ref = after_ref ? after_ref : "";
    if (mode == 2 && utf8_chars(term) < 3)
        mode = 1;
    if (mode != 0 && !*term)
        mode = 0;
    Json j = {0};
    int n = 0, last_kind = 0, ok = 1;
    char last_ref[512] = {0};
    raw(&j, "{\"rows\":[");
    int own = sqlite3_get_autocommit(s->db);
    if (own)
        ok = sqlite3_exec(s->db, "BEGIN", NULL, NULL, NULL) == SQLITE_OK;
    if (ok && mode == 2) {
        sqlite3_stmt *p = NULL;
        char *match = sqlite3_mprintf("\"%w\"", term);
        ok = match && sqlite3_prepare_v2(
                          s->db,
                          "SELECT kind,ref,details,state,qty,amount FROM search_fts WHERE "
                          "search_fts MATCH ?1 AND company=?2 AND (?3=0 OR kind=?3) AND "
                          "(kind>?4 OR (kind=?4 AND ref>?5)) ORDER BY kind,ref LIMIT ?6",
                          -1, &p, NULL) == SQLITE_OK &&
             sqlite3_bind_text(p, 1, match, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_bind_text(p, 2, company, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_bind_int(p, 3, scope) == SQLITE_OK &&
             sqlite3_bind_int(p, 4, after_kind) == SQLITE_OK &&
             sqlite3_bind_text(p, 5, after_ref, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_bind_int(p, 6, limit) == SQLITE_OK;
        sqlite3_free(match);
        int rc;
        while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
            last_kind = sqlite3_column_int(p, 0);
            snprintf(last_ref, sizeof last_ref, "%s", (const char *)sqlite3_column_text(p, 1));
            row(&j, &n, last_kind, p, 1);
        }
        ok = ok && rc == SQLITE_DONE;
        sqlite3_finalize(p);
    } else if (ok) {
        char *upper = mode == 1 ? sqlite3_mprintf("%s\xf4\x8f\xbf\xbf", term) : NULL;
        int first = scope ? scope : 1, end = scope ? scope : 5;
        if (after_kind > first)
            first = after_kind;
        for (int kind = first; ok && kind <= end && n < limit; ++kind) {
            sqlite3_stmt *p = NULL;
            ok = sqlite3_prepare_v2(s->db, page_sql[kind], -1, &p, NULL) == SQLITE_OK &&
                 sqlite3_bind_text(p, 1, company, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
                 sqlite3_bind_text(p, 2, kind == after_kind ? after_ref : "", -1,
                                   SQLITE_TRANSIENT) == SQLITE_OK &&
                 sqlite3_bind_text(p, 3, mode == 1 ? term : "", -1, SQLITE_TRANSIENT) ==
                     SQLITE_OK &&
                 (mode == 1 ? sqlite3_bind_text(p, 4, upper, -1, SQLITE_TRANSIENT)
                            : sqlite3_bind_text(p, 4, "\xf4\x8f\xbf\xbf", -1, SQLITE_STATIC)) ==
                     SQLITE_OK &&
                 sqlite3_bind_int(p, 5, limit - n) == SQLITE_OK;
            int rc;
            while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
                last_kind = kind;
                snprintf(last_ref, sizeof last_ref, "%s", (const char *)sqlite3_column_text(p, 0));
                row(&j, &n, kind, p, 0);
            }
            ok = ok && rc == SQLITE_DONE;
            sqlite3_finalize(p);
        }
        sqlite3_free(upper);
    }
    if (!ok)
        snprintf(s->error, sizeof s->error, "%s", sqlite3_errmsg(s->db));
    if (own)
        sqlite3_exec(s->db, "COMMIT", NULL, NULL, NULL);
    raw(&j, "],\"next\":");
    if (n == limit) {
        fmt(&j, "{\"kind\":%d,\"ref\":", last_kind);
        str(&j, last_ref);
        raw(&j, "}}");
    } else {
        raw(&j, "null}");
    }
    if (!ok)
        j.failed = 1;
    return finish(&j);
}

/* KPI strip: reads kpi_summary only (maintained in each posting's transaction). */
ERP_API char *erp_kpis(Store *s, const char *user, const char *company) {
    if (!access_require(s, user, company, "records", "view", "-"))
        return NULL;
    int64_t w[8] = {0}, c[8] = {0};
    sqlite3_stmt *p = NULL;
    int ok = sqlite3_prepare_v2(s->db,
                                "SELECT company,kind,n FROM kpi_summary WHERE company IN('',?1)",
                                -1, &p, NULL) == SQLITE_OK &&
             sqlite3_bind_text(p, 1, company, -1, SQLITE_TRANSIENT) == SQLITE_OK;
    int rc;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        int kind = sqlite3_column_int(p, 1);
        if (kind < 0 || kind > 7)
            continue;
        if (sqlite3_column_bytes(p, 0) == 0)
            w[kind] = sqlite3_column_int64(p, 2);
        else
            c[kind] = sqlite3_column_int64(p, 2);
    }
    ok = ok && rc == SQLITE_DONE;
    sqlite3_finalize(p);
    if (!ok) {
        snprintf(s->error, sizeof s->error, "%s", sqlite3_errmsg(s->db));
        return NULL;
    }
    Json j = {0};
    raw(&j, "{\"workspace\":[");
    for (int i = 0; i < 7; ++i)
        fmt(&j, i ? ",%lld" : "%lld", (long long)w[i]);
    raw(&j, "],\"company\":[");
    for (int i = 1; i <= 6; ++i)
        fmt(&j, i > 1 ? ",%lld" : "%lld", (long long)c[i]);
    fmt(&j, "],\"references\":%lld}", (long long)c[7]);
    return finish(&j);
}

ERP_API char *erp_dashboard(Store *s, const char *user, const char *company) {
    if (!access_require(s, user, company, "records", "view", "-"))
        return NULL;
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

/* ---- purchasing ----------------------------------------------------------------------------- */
ERP_API char *erp_order(Store *s, const char *user, const char *company, const char *reference) {
    if (!access_require(s, user, company, "purchasing", "view", reference))
        return NULL;
    OrderStatement *o = order_read(s, company, reference);
    if (!o)
        return NULL;
    size_t length = 0;
    char *json = order_json(o, &length);
    order_free(o);
    return json;
}
ERP_API int erp_purchase_order(Store *s, const char *user, const char *company, const char *ref,
                               const char *title, const char *date, const char *item, int64_t qty,
                               int64_t unit_price_halalas, const char *tax_code) {
    REQUIRE("purchasing", "create", company, ref);
    PurchaseLine line = {1, item, title, qty, unit_price_halalas, tax_code};
    return purchase_order(s, company, ref, title, date, &line, 1);
}
/* Receipts and invoices are submitted by one user and posted when a different user approves. */
ERP_API int erp_receipt_submit(Store *s, const char *user, const char *company, const char *ref,
                               const char *po, const char *date, int64_t qty) {
    return access_submit(s, user, company, "RECEIPT", ref, po, date, qty, 0);
}
ERP_API int erp_invoice_submit(Store *s, const char *user, const char *company, const char *ref,
                               const char *po, const char *date, int64_t qty,
                               int64_t unit_price_halalas) {
    return access_submit(s, user, company, "INVOICE", ref, po, date, qty, unit_price_halalas);
}
ERP_API int erp_document_approve(Store *s, const char *user, const char *company, const char *kind,
                                 const char *ref) {
    return access_approve(s, user, company, kind, ref);
}
/* Home view: documents awaiting approval and orders with received but uninvoiced quantity.
   Both read small indexed sets (pending_open partial index, po_open table). */
ERP_API char *erp_pending(Store *s, const char *user, const char *company, int limit) {
    if (!access_require(s, user, company, "purchasing", "view", "-"))
        return NULL;
    if (limit < 1 || limit > 500)
        limit = 50;
    Json j = {0};
    raw(&j, "{\"approval\":[");
    sqlite3_stmt *p = NULL;
    int ok = sqlite3_prepare_v2(s->db,
                                "SELECT kind,ref,po,qty,unit_price_halalas,created_by,created_at "
                                "FROM pending_documents WHERE company=?1 AND approved_by IS NULL "
                                "ORDER BY kind,ref LIMIT ?2",
                                -1, &p, NULL) == SQLITE_OK &&
             sqlite3_bind_text(p, 1, company, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_bind_int(p, 2, limit) == SQLITE_OK;
    int rc, n = 0;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        raw(&j, n++ ? ",{\"kind\":" : "{\"kind\":");
        str(&j, (const char *)sqlite3_column_text(p, 0));
        raw(&j, ",\"ref\":");
        str(&j, (const char *)sqlite3_column_text(p, 1));
        raw(&j, ",\"po\":");
        str(&j, (const char *)sqlite3_column_text(p, 2));
        fmt(&j, ",\"qty\":%lld", (long long)sqlite3_column_int64(p, 3));
        fmt(&j, ",\"unit_price_halalas\":%lld", (long long)sqlite3_column_int64(p, 4));
        raw(&j, ",\"created_by\":");
        str(&j, (const char *)sqlite3_column_text(p, 5));
        raw(&j, ",\"created_at\":");
        str(&j, (const char *)sqlite3_column_text(p, 6));
        raw(&j, "}");
    }
    ok = ok && rc == SQLITE_DONE;
    sqlite3_finalize(p);
    p = NULL;
    raw(&j, "],\"uninvoiced\":[");
    ok = ok &&
         sqlite3_prepare_v2(s->db,
                            "SELECT o.po,o.received,o.invoiced,p.title FROM po_open o JOIN po p ON "
                            "p.company=o.company AND p.ref=o.po WHERE o.company=?1 ORDER BY o.po "
                            "LIMIT ?2",
                            -1, &p, NULL) == SQLITE_OK &&
         sqlite3_bind_text(p, 1, company, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
         sqlite3_bind_int(p, 2, limit) == SQLITE_OK;
    n = 0;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        raw(&j, n++ ? ",{\"po\":" : "{\"po\":");
        str(&j, (const char *)sqlite3_column_text(p, 0));
        fmt(&j, ",\"received\":%lld,\"invoiced\":%lld,\"title\":",
            (long long)sqlite3_column_int64(p, 1), (long long)sqlite3_column_int64(p, 2));
        str(&j, (const char *)sqlite3_column_text(p, 3));
        raw(&j, "}");
    }
    ok = ok && rc == SQLITE_DONE;
    sqlite3_finalize(p);
    raw(&j, "]}");
    if (!ok) {
        snprintf(s->error, sizeof s->error, "%s", sqlite3_errmsg(s->db));
        j.failed = 1;
    }
    return finish(&j);
}

/* ---- accounts ------------------------------------------------------------------------------ */
ERP_API int erp_account_create(Store *s, const char *user, const char *company, const char *code,
                               const char *name_ar, const char *name_en, const char *type) {
    REQUIRE("accounts", "post", company, code);
    return accounts_create(s, company, code, name_ar, name_en, type);
}
ERP_API int erp_account_post(Store *s, const char *user, const char *company, const char *ref,
                             const char *date, const char *debit, const char *credit,
                             int64_t amount_halalas) {
    REQUIRE("accounts", "post", company, ref);
    return accounts_post(s, company, ref, date, debit, credit, amount_halalas);
}
/* report: 0 trial balance, 1 profit and loss, 2 balance sheet. Returns the JSON export bytes. */
ERP_API char *erp_accounts_report(Store *s, const char *user, const char *company,
                                  const char *as_of, int report) {
    if (!access_require(s, user, company, "accounts", "view", "-"))
        return NULL;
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

/* ---- bulk load and audit --------------------------------------------------------------------- */
/* One outer write transaction; each API write inside it becomes a SAVEPOINT. */
ERP_API int erp_bulk_begin(Store *s, const char *user) {
    REQUIRE("workspace", "manage_users", "*", "BULK");
    if (s->bulk)
        return 0;
    if (sqlite3_exec(s->db, "BEGIN IMMEDIATE", NULL, NULL, NULL) != SQLITE_OK) {
        snprintf(s->error, sizeof s->error, "%s", sqlite3_errmsg(s->db));
        return 0;
    }
    s->bulk = 1;
    return 1;
}
ERP_API int erp_bulk_end(Store *s, int commit) {
    if (s->bulk != 1)
        return 0;
    s->bulk = 0;
    return sqlite3_exec(s->db, commit ? "COMMIT" : "ROLLBACK", NULL, NULL, NULL) == SQLITE_OK;
}
ERP_API int erp_audit_verify(Store *s, const char *user, int64_t *bad_id) {
    REQUIRE("workspace", "manage_users", "*", "AUDIT");
    return audit_verify(s, bad_id);
}
/* Denial and approval events for the company, newest first (audit trail view). */
ERP_API char *erp_events(Store *s, const char *user, const char *company, const char *action,
                         int limit) {
    if (!access_require(s, user, company, "records", "view", "-"))
        return NULL;
    sqlite3_stmt *p = NULL;
    Json j = {0};
    raw(&j, "[");
    int ok = sqlite3_prepare_v2(s->db,
                                "SELECT id,coalesce(company,''),ref,action,data FROM event WHERE "
                                "(company=?1 OR (?1='*' AND company IS NULL)) AND action=?2 ORDER "
                                "BY id DESC LIMIT ?3",
                                -1, &p, NULL) == SQLITE_OK &&
             sqlite3_bind_text(p, 1, company, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_bind_text(p, 2, action, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_bind_int(p, 3, limit) == SQLITE_OK;
    int rc, n = 0;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        fmt(&j, n++ ? ",{\"id\":%lld,\"company\":" : "{\"id\":%lld,\"company\":",
            (long long)sqlite3_column_int64(p, 0));
        str(&j, (const char *)sqlite3_column_text(p, 1));
        raw(&j, ",\"ref\":");
        str(&j, (const char *)sqlite3_column_text(p, 2));
        raw(&j, ",\"action\":");
        str(&j, (const char *)sqlite3_column_text(p, 3));
        raw(&j, ",\"data\":");
        str(&j, (const char *)sqlite3_column_text(p, 4));
        raw(&j, "}");
    }
    ok = ok && rc == SQLITE_DONE;
    sqlite3_finalize(p);
    raw(&j, "]");
    if (!ok)
        j.failed = 1;
    return finish(&j);
}
