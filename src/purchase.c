#include "purchase.h"
#include "accounts.h"
#include "audit.h"
#include "hash.h"
#include "tax.h"
#include <inttypes.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *data;
    size_t len, cap;
    int failed;
} Buffer;
typedef struct {
    char *item, *description, *tax;
    int64_t qty, price, received, billed;
} LineState;

static int fail(Store *s, const char *message) {
    snprintf(s->error, sizeof s->error, "%s", message);
    return 0;
}
static int sql(Store *s, const char *q) {
    return sqlite3_exec(s->db, q, NULL, NULL, NULL) == SQLITE_OK || fail(s, sqlite3_errmsg(s->db));
}
static int add(int64_t a, int64_t b, int64_t *out) {
    if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b))
        return 0;
    *out = a + b;
    return 1;
}
static int multiply(int64_t a, int64_t b, int64_t *out) {
    if (a < 0 || b < 0 || (a && b > INT64_MAX / a))
        return 0;
    *out = a * b;
    return 1;
}
static int valid(const char *s, size_t max) {
    if (!s || !*s || strlen(s) > max)
        return 0;
    int content = 0;
    const unsigned char *p = (const unsigned char *)s;
    size_t len = strlen(s);
    for (size_t i = 0; i < len;) {
        unsigned a = p[i++];
        if (a > 32)
            content = 1;
        if (a < 128)
            continue;
        unsigned n = a < 0xc2 ? 0 : a < 0xe0 ? 1 : a < 0xf0 ? 2 : a <= 0xf4 ? 3 : 0;
        if (!n || len - i < n)
            return 0;
        unsigned b = p[i];
        if ((a == 0xe0 && b < 0xa0) || (a == 0xed && b >= 0xa0) || (a == 0xf0 && b < 0x90) ||
            (a == 0xf4 && b >= 0x90))
            return 0;
        for (unsigned j = 0; j < n; ++j)
            if ((p[i++] & 0xc0) != 0x80)
                return 0;
    }
    return content;
}
static int text(sqlite3_stmt *p, int column, const char *v) {
    return sqlite3_bind_text(p, column, v, -1, SQLITE_TRANSIENT) == SQLITE_OK;
}
static int prepare(Store *s, sqlite3_stmt **p, const char *q) {
    return sqlite3_prepare_v2(s->db, q, -1, p, NULL) == SQLITE_OK || fail(s, sqlite3_errmsg(s->db));
}
static int done(Store *s, sqlite3_stmt *p, int bound) {
    int ok = bound && sqlite3_step(p) == SQLITE_DONE;
    if (!ok)
        fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    return ok;
}
static char *copy(const unsigned char *v) {
    if (!v)
        return NULL;
    size_t n = strlen((const char *)v) + 1;
    char *p = malloc(n);
    if (p)
        memcpy(p, v, n);
    return p;
}
static void clear_line(LineState *l) {
    free(l->item);
    free(l->description);
    free(l->tax);
    memset(l, 0, sizeof *l);
}
static int line_read(Store *s, const char *company, const char *po, int64_t line, LineState *out) {
    sqlite3_stmt *p = NULL;
    const char *q = "SELECT item,description,tax_code,qty,unit_price_halalas,"
                    "(SELECT coalesce(sum(qty),0) FROM receipt_lines r WHERE r.company=o.company "
                    "AND r.po=o.po AND r.order_line_no=o.line_no),"
                    "(SELECT coalesce(sum(qty),0) FROM invoice_lines i WHERE i.company=o.company "
                    "AND i.po=o.po AND i.order_line_no=o.line_no)"
                    " FROM order_lines o WHERE company=?1 AND po=?2 AND line_no=?3";
    memset(out, 0, sizeof *out);
    if (!prepare(s, &p, q))
        return 0;
    int ok = text(p, 1, company) && text(p, 2, po) && sqlite3_bind_int64(p, 3, line) == SQLITE_OK;
    int rc = ok ? sqlite3_step(p) : SQLITE_ERROR;
    if (rc == SQLITE_ROW) {
        out->item = copy(sqlite3_column_text(p, 0));
        out->description = copy(sqlite3_column_text(p, 1));
        out->tax = copy(sqlite3_column_text(p, 2));
        out->qty = sqlite3_column_int64(p, 3);
        out->price = sqlite3_column_int64(p, 4);
        out->received = sqlite3_column_int64(p, 5);
        out->billed = sqlite3_column_int64(p, 6);
        ok = out->item && out->description && out->tax && out->qty > 0 && out->price >= 0 &&
             out->received >= 0 && out->received <= out->qty && out->billed >= 0 &&
             out->billed <= out->received;
        if (!ok)
            fail(s, "PURCHASE_DATA");
    } else {
        ok = fail(s, rc == SQLITE_DONE ? "ORDER_LINE_NOT_FOUND" : sqlite3_errmsg(s->db));
    }
    sqlite3_finalize(p);
    if (!ok)
        clear_line(out);
    return ok;
}
static int metadata(Store *s, const char *company, const char *kind, const char *ref,
                    const char *date, int legacy, int64_t tolerance) {
    sqlite3_stmt *p = NULL;
    if (!prepare(s, &p,
                 "INSERT INTO "
                 "purchase_documents(company,kind,ref,posting_date,legacy,tolerance_halalas) "
                 "VALUES(?,?,?,coalesce(?,date('now')),?,?)"))
        return 0;
    int ok = text(p, 1, company) && text(p, 2, kind) && text(p, 3, ref) &&
             (date ? text(p, 4, date) : sqlite3_bind_null(p, 4) == SQLITE_OK) &&
             sqlite3_bind_int(p, 5, legacy) == SQLITE_OK &&
             sqlite3_bind_int64(p, 6, tolerance) == SQLITE_OK;
    return done(s, p, ok);
}
static int header(Store *s, enum Operation kind, const char *company, const char *ref,
                  const char *details, int64_t qty, int64_t price) {
    const char *q =
        kind == PURCHASE  ? "INSERT INTO po(company,ref,title,qty,price) VALUES(?,?,?,?,?)"
        : kind == RECEIVE ? "INSERT INTO receipt(company,ref,po,qty) VALUES(?,?,?,?)"
                          : "INSERT INTO invoice(company,ref,po,qty,price) VALUES(?,?,?,?,?)";
    sqlite3_stmt *p = NULL;
    if (!prepare(s, &p, q))
        return 0;
    int ok = text(p, 1, company) && text(p, 2, ref) && text(p, 3, details) &&
             sqlite3_bind_int64(p, 4, qty) == SQLITE_OK;
    if (kind != RECEIVE)
        ok = ok && sqlite3_bind_int64(p, 5, price) == SQLITE_OK;
    return done(s, p, ok);
}
static int order_line(Store *s, const char *company, const char *po, const PurchaseLine *line) {
    sqlite3_stmt *p = NULL;
    if (!prepare(s, &p,
                 "INSERT INTO "
                 "order_lines(company,po,line_no,item,description,qty,unit_price_halalas,tax_code) "
                 "VALUES(?,?,?,?,?,?,?,?)"))
        return 0;
    return done(s, p,
                text(p, 1, company) && text(p, 2, po) &&
                    sqlite3_bind_int64(p, 3, line->line_no) == SQLITE_OK &&
                    text(p, 4, line->item) && text(p, 5, line->description) &&
                    sqlite3_bind_int64(p, 6, line->qty) == SQLITE_OK &&
                    sqlite3_bind_int64(p, 7, line->unit_price_halalas) == SQLITE_OK &&
                    text(p, 8, line->tax_code));
}
/* Average once per receipt+item. Detailed ledger rows share that final average. */
static int group_amount(Store *s, const char *company, const char *receipt, const char *item,
                        int64_t *qty, int64_t *cost) {
    sqlite3_stmt *p = NULL;
    if (!prepare(s, &p,
                 "SELECT r.qty,r.unit_price_halalas FROM receipt_lines r JOIN order_lines o ON "
                 "o.company=r.company AND o.po=r.po AND o.line_no=r.order_line_no WHERE "
                 "r.company=? AND r.receipt=? AND o.item=? ORDER BY r.line_no"))
        return 0;
    int ok = text(p, 1, company) && text(p, 2, receipt) && text(p, 3, item), rc = SQLITE_ERROR;
    *qty = *cost = 0;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        int64_t q = sqlite3_column_int64(p, 0), price = sqlite3_column_int64(p, 1), value;
        if (sqlite3_column_type(p, 0) != SQLITE_INTEGER ||
            sqlite3_column_type(p, 1) != SQLITE_INTEGER || q <= 0 || !multiply(q, price, &value) ||
            !add(*qty, q, qty) || !add(*cost, value, cost))
            ok = 0;
    }
    if (rc != SQLITE_DONE || !*qty)
        ok = 0;
    sqlite3_finalize(p);
    return ok || fail(s, "VALUATION_OVERFLOW");
}
static int movement_group(Store *s, const char *company, const char *item, const char *receipt,
                          int64_t *rounding) {
    sqlite3_stmt *p = NULL;
    if (!prepare(s, &p, "SELECT qty,average_halalas FROM inventory WHERE company=? AND item=?"))
        return 0;
    int ok = text(p, 1, company) && text(p, 2, item);
    int rc = ok ? sqlite3_step(p) : SQLITE_ERROR;
    int64_t old_qty = 0, old_average = 0;
    if (rc == SQLITE_ROW) {
        old_qty = sqlite3_column_int64(p, 0);
        old_average = sqlite3_column_int64(p, 1);
    } else if (rc != SQLITE_DONE)
        ok = fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    int64_t incoming_qty = 0, incoming = 0, old_value, value, total, average, carrying;
    if (!ok || !group_amount(s, company, receipt, item, &incoming_qty, &incoming))
        return 0;
    if (old_qty < 0 || old_average < 0 || !multiply(old_qty, old_average, &old_value) ||
        !add(old_value, incoming, &value) || !add(old_qty, incoming_qty, &total))
        return fail(s, "VALUATION_OVERFLOW");
    average = value / total;
    if (value % total >= total / 2 + total % 2)
        ++average;
    if (!multiply(total, average, &carrying))
        return fail(s, "VALUATION_OVERFLOW");
    if (rounding)
        *rounding = carrying - value;
    if (!prepare(s, &p,
                 "INSERT INTO inventory(company,item,qty,average_halalas) VALUES(?,?,?,?) ON "
                 "CONFLICT(company,item) DO UPDATE SET "
                 "qty=excluded.qty,average_halalas=excluded.average_halalas"))
        return 0;
    if (!done(s, p,
              text(p, 1, company) && text(p, 2, item) &&
                  sqlite3_bind_int64(p, 3, total) == SQLITE_OK &&
                  sqlite3_bind_int64(p, 4, average) == SQLITE_OK))
        return 0;
    if (!prepare(s, &p,
                 "SELECT r.line_no,r.qty,r.unit_price_halalas FROM receipt_lines r JOIN "
                 "order_lines o ON o.company=r.company AND o.po=r.po AND o.line_no=r.order_line_no "
                 "WHERE r.company=? AND r.receipt=? AND o.item=? ORDER BY r.line_no"))
        return 0;
    ok = text(p, 1, company) && text(p, 2, receipt) && text(p, 3, item);
    int64_t running_qty = old_qty, previous_value = old_value;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        int64_t line = sqlite3_column_int64(p, 0), qty = sqlite3_column_int64(p, 1),
                price = sqlite3_column_int64(p, 2);
        int64_t line_cost, line_value, allocation;
        if (!add(running_qty, qty, &running_qty) || !multiply(running_qty, average, &line_value) ||
            !multiply(qty, price, &line_cost) ||
            !add(line_value - previous_value, -line_cost, &allocation)) {
            ok = fail(s, "VALUATION_OVERFLOW");
            break;
        }
        sqlite3_stmt *insert = NULL;
        ok = prepare(s, &insert,
                     "INSERT INTO "
                     "stock_ledger(company,item,receipt,line_no,qty,unit_price_halalas,resulting_"
                     "qty,average_halalas,rounding_halalas) VALUES(?,?,?,?,?,?,?,?,?)");
        if (ok)
            ok = done(s, insert,
                      text(insert, 1, company) && text(insert, 2, item) &&
                          text(insert, 3, receipt) &&
                          sqlite3_bind_int64(insert, 4, line) == SQLITE_OK &&
                          sqlite3_bind_int64(insert, 5, qty) == SQLITE_OK &&
                          sqlite3_bind_int64(insert, 6, price) == SQLITE_OK &&
                          sqlite3_bind_int64(insert, 7, running_qty) == SQLITE_OK &&
                          sqlite3_bind_int64(insert, 8, average) == SQLITE_OK &&
                          sqlite3_bind_int64(insert, 9, allocation) == SQLITE_OK);
        previous_value = line_value;
    }
    if (ok && rc != SQLITE_DONE)
        ok = fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    return ok;
}
static int receipt_movements(Store *s, const char *company, const char *receipt,
                             int64_t *rounding) {
    sqlite3_stmt *p = NULL;
    if (!prepare(s, &p,
                 "SELECT DISTINCT o.item FROM receipt_lines r JOIN order_lines o ON "
                 "o.company=r.company AND o.po=r.po AND o.line_no=r.order_line_no WHERE "
                 "r.company=? AND r.receipt=? ORDER BY o.item COLLATE BINARY"))
        return 0;
    int ok = text(p, 1, company) && text(p, 2, receipt), rc = SQLITE_ERROR;
    int64_t total = 0;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        int64_t delta = 0;
        ok = movement_group(s, company, (const char *)sqlite3_column_text(p, 0), receipt, &delta);
        if (ok && (!add(total, delta, &total) || total == INT64_MIN))
            ok = fail(s, "VALUATION_OVERFLOW");
    }
    if (ok && rc != SQLITE_DONE)
        ok = fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    if (rounding)
        *rounding = total;
    return ok;
}
static int received_line(Store *s, const char *company, const char *ref, const char *po,
                         const PurchaseDocumentLine *d, const LineState *line) {
    sqlite3_stmt *p = NULL;
    if (d->qty > line->qty - line->received)
        return fail(s, "RECEIPT_LIMIT");
    if (!prepare(s, &p,
                 "INSERT INTO "
                 "receipt_lines(company,receipt,line_no,po,order_line_no,description,qty,unit_"
                 "price_halalas) VALUES(?,?,?,?,?,?,?,?)"))
        return 0;
    if (!done(s, p,
              text(p, 1, company) && text(p, 2, ref) &&
                  sqlite3_bind_int64(p, 3, d->line_no) == SQLITE_OK && text(p, 4, po) &&
                  sqlite3_bind_int64(p, 5, d->order_line_no) == SQLITE_OK &&
                  text(p, 6, line->description) && sqlite3_bind_int64(p, 7, d->qty) == SQLITE_OK &&
                  sqlite3_bind_int64(p, 8, line->price) == SQLITE_OK))
        return 0;
    return 1;
}
static int invoiced_line(Store *s, const char *company, const char *ref, const char *po,
                         const PurchaseDocumentLine *d, const LineState *line, int64_t tolerance,
                         int64_t *base, int64_t *variance, int64_t *vat) {
    int64_t net, magnitude;
    int64_t delta = d->unit_price_halalas - line->price;
    int64_t absolute = delta < 0 ? -delta : delta;
    if (d->qty > line->received - line->billed || absolute > tolerance)
        return fail(s, "MATCH_FAILED");
    if (!multiply(d->qty, d->unit_price_halalas, &net) || !multiply(d->qty, line->price, base) ||
        !multiply(d->qty, absolute, &magnitude) || !tax_line(net, line->tax, vat))
        return fail(s, "AMOUNT_OVERFLOW");
    *variance = delta < 0 ? -magnitude : magnitude;
    sqlite3_stmt *p = NULL;
    if (!prepare(s, &p,
                 "INSERT INTO "
                 "invoice_lines(company,invoice,line_no,po,order_line_no,description,qty,unit_"
                 "price_halalas,tax_code,net_halalas,tax_halalas,variance_halalas) "
                 "VALUES(?,?,?,?,?,?,?,?,?,?,?,?)"))
        return 0;
    return done(s, p,
                text(p, 1, company) && text(p, 2, ref) &&
                    sqlite3_bind_int64(p, 3, d->line_no) == SQLITE_OK && text(p, 4, po) &&
                    sqlite3_bind_int64(p, 5, d->order_line_no) == SQLITE_OK &&
                    text(p, 6, line->description) &&
                    sqlite3_bind_int64(p, 7, d->qty) == SQLITE_OK &&
                    sqlite3_bind_int64(p, 8, d->unit_price_halalas) == SQLITE_OK &&
                    text(p, 9, line->tax) && sqlite3_bind_int64(p, 10, net) == SQLITE_OK &&
                    sqlite3_bind_int64(p, 11, *vat) == SQLITE_OK &&
                    sqlite3_bind_int64(p, 12, *variance) == SQLITE_OK);
}

static void bytes(Buffer *b, const char *s, size_t n) {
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
        char *data = realloc(b->data, cap);
        if (!data) {
            b->failed = 1;
            return;
        }
        b->data = data;
        b->cap = cap;
    }
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = 0;
}
static void literal(Buffer *b, const char *s) {
    bytes(b, s, strlen(s));
}
static void format(Buffer *b, const char *fmt, ...) {
    va_list args, other;
    va_start(args, fmt);
    va_copy(other, args);
    int size = vsnprintf(NULL, 0, fmt, args);
    va_end(args);
    if (size < 0)
        b->failed = 1;
    else {
        char *p = malloc((size_t)size + 1);
        if (!p)
            b->failed = 1;
        else {
            vsnprintf(p, (size_t)size + 1, fmt, other);
            bytes(b, p, (size_t)size);
            free(p);
        }
    }
    va_end(other);
}
static void quoted(Buffer *b, const char *s, int csv) {
    static const char hex[] = "0123456789abcdef";
    literal(b, "\"");
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        unsigned char c = *p;
        if (c == '"')
            literal(b, csv ? "\"\"" : "\\\"");
        else if (!csv && c == '\\')
            literal(b, "\\\\");
        else if (!csv && c < 32) {
            char escape[] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15]};
            bytes(b, escape, sizeof escape);
        } else
            bytes(b, (const char *)p, 1);
    }
    literal(b, "\"");
}
static int audit_document(Store *s, const char *company, const char *ref, const char *kind,
                          const char *date, const char *parent, int64_t tolerance,
                          const char *query) {
    Buffer b = {0};
    literal(&b, "{\"kind\":");
    quoted(&b, kind, 0);
    literal(&b, ",\"date\":");
    quoted(&b, date, 0);
    format(&b, ",\"tolerance_halalas\":\"%" PRId64 "\"", tolerance);
    literal(&b, ",\"parent\":");
    quoted(&b, parent, 0);
    literal(&b, ",\"lines\":[");
    sqlite3_stmt *p = NULL;
    if (!prepare(s, &p, query)) {
        free(b.data);
        return 0;
    }
    int ok = text(p, 1, company) && text(p, 2, ref), rc = SQLITE_ERROR, first = 1;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        if (!first)
            literal(&b, ",");
        first = 0;
        literal(&b, "{");
        for (int i = 0; i < sqlite3_column_count(p); ++i) {
            if (i)
                literal(&b, ",");
            quoted(&b, sqlite3_column_name(p, i), 0);
            literal(&b, ":");
            const unsigned char *v = sqlite3_column_text(p, i);
            if (!v) {
                ok = fail(s, "PURCHASE_DATA");
                break;
            }
            quoted(&b, (const char *)v, 0);
        }
        literal(&b, "}");
    }
    if (ok && rc != SQLITE_DONE)
        ok = fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    literal(&b, "]}");
    if (b.failed)
        ok = fail(s, "OUT_OF_MEMORY");
    if (ok)
        ok = audit_append(s, company, ref, kind, b.data);
    free(b.data);
    return ok;
}
static int finish(Store *s, int ok) {
    if (ok)
        ok = sql(s, "COMMIT");
    if (!ok)
        sqlite3_exec(s->db, "ROLLBACK", NULL, NULL, NULL);
    return ok;
}
static int post(Store *s, const char *company, const char *ref, const char *tag, const char *date,
                const char *debit, const char *credit, int64_t amount) {
    if (!amount)
        return 1;
    char digest[65], journal_ref[80];
    if (!hash_sha256(ref, strlen(ref), digest))
        return fail(s, "HASH_FAILED");
    snprintf(journal_ref, sizeof journal_ref, "%s:%s", tag, digest);
    return accounts_post_in_transaction(s, company, journal_ref, date, debit, credit, amount);
}

/* Each stream contains positive int64 amounts. Zero marks end of stream. */
static int next_posted_amount(Store *s, sqlite3_stmt *p, int64_t *amount) {
    int rc = sqlite3_step(p);
    if (rc == SQLITE_DONE) {
        *amount = 0;
        return 1;
    }
    if (rc != SQLITE_ROW)
        return fail(s, sqlite3_errmsg(s->db));
    *amount = sqlite3_column_int64(p, 0);
    return (sqlite3_column_type(p, 0) == SQLITE_INTEGER && *amount > 0) ||
           fail(s, "INVALID_JOURNAL_AMOUNT");
}

/* Compare the posted control account with the entire company subledger. Historical
   free-text journals contribute to the same account as in accounts_report(). */
static int inventory_matches_journal(Store *s, const char *company) {
    sqlite3_stmt *p = NULL;
    if (!prepare(s, &p, "SELECT qty,average_halalas FROM inventory WHERE company=?"))
        return 0;
    int64_t carrying = 0;
    int ok = text(p, 1, company), rc = SQLITE_ERROR;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        int64_t value;
        if (sqlite3_column_type(p, 0) != SQLITE_INTEGER ||
            sqlite3_column_type(p, 1) != SQLITE_INTEGER ||
            !multiply(sqlite3_column_int64(p, 0), sqlite3_column_int64(p, 1), &value) ||
            !add(carrying, value, &carrying))
            ok = fail(s, "VALUATION_OVERFLOW");
    }
    if (ok && rc != SQLITE_DONE)
        ok = fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    if (!ok)
        return 0;

    /* Cancel debits against carrying value plus credits. Lifetime debit or credit
       turnover can exceed INT64_MAX even with a representable net balance. */
    sqlite3_stmt *debits = NULL, *credits = NULL;
    const char *debit_query = "SELECT debit_halalas FROM journal_lines WHERE company=? AND "
                              "coalesce(account_code,account_text)='INVENTORY' AND debit_halalas>0";
    const char *credit_query = "SELECT credit_halalas FROM journal_lines WHERE company=? AND "
                               "coalesce(account_code,account_text)='INVENTORY' AND credit_halalas>0";
    int64_t debit = 0, credit = carrying;
    ok = prepare(s, &debits, debit_query) && prepare(s, &credits, credit_query) &&
         text(debits, 1, company) && text(credits, 1, company) &&
         next_posted_amount(s, debits, &debit);
    while (ok && debit > 0) {
        if (credit == 0) {
            ok = next_posted_amount(s, credits, &credit);
            if (!ok || credit == 0)
                break;
        }
        int64_t matched = debit < credit ? debit : credit;
        debit -= matched;
        credit -= matched;
        if (debit == 0)
            ok = next_posted_amount(s, debits, &debit);
    }
    if (ok && debit == 0 && credit == 0)
        ok = next_posted_amount(s, credits, &credit);
    if (ok && (debit != 0 || credit != 0))
        ok = fail(s, "INVENTORY_BALANCE_MISMATCH");
    sqlite3_finalize(debits);
    sqlite3_finalize(credits);
    return ok;
}

static int post_receipt_valuation(Store *s, const char *company, const char *ref, const char *date,
                                  int64_t base) {
    int64_t rounding;
    if (!receipt_movements(s, company, ref, &rounding) ||
        !post(s, company, ref, "RECEIPT", date, "INVENTORY", "GRNI", base))
        return 0;
    if (rounding != 0) {
        const char *debit = rounding > 0 ? "INVENTORY" : "VALUATION_ROUNDING";
        const char *credit = rounding > 0 ? "VALUATION_ROUNDING" : "INVENTORY";
        if (!post(s, company, ref, "ROUNDING", date, debit, credit,
                  rounding > 0 ? rounding : -rounding))
            return 0;
    }
    return inventory_matches_journal(s, company);
}

int purchase_order(Store *s, const char *company, const char *ref, const char *title,
                   const char *date, const PurchaseLine *lines, size_t count) {
    if (!valid(company, 96) || !valid(ref, 96) || !valid(title, 512) || !lines || !count ||
        count > 10000)
        return fail(s, "INVALID_PURCHASE");
    int64_t qty = 0, amount = 0;
    size_t first_line = 0;
    for (size_t i = 0; i < count; ++i) {
        const PurchaseLine *l = &lines[i];
        if (l->line_no < lines[first_line].line_no)
            first_line = i;
        int64_t net, vat;
        if (l->line_no <= 0 || !valid(l->item, 512) || !valid(l->description, 512) || l->qty <= 0 ||
            !multiply(l->qty, l->unit_price_halalas, &net) || !tax_line(net, l->tax_code, &vat) ||
            !add(qty, l->qty, &qty) || !add(amount, net, &amount))
            return fail(s, "INVALID_PURCHASE_LINE");
        for (size_t j = 0; j < i; ++j)
            if (lines[j].line_no == l->line_no)
                return fail(s, "DUPLICATE_LINE");
    }
    if (!sql(s, "BEGIN IMMEDIATE"))
        return 0;
    int ok = accounts_check_date(s, company, date) &&
             header(s, PURCHASE, company, ref, title, qty, lines[first_line].unit_price_halalas) &&
             metadata(s, company, "PO", ref, date, 0, 0);
    for (size_t i = 0; ok && i < count; ++i)
        ok = order_line(s, company, ref, &lines[i]);
    if (ok)
        ok = audit_document(s, company, ref, "PURCHASE", date, title, 0,
                            "SELECT * FROM order_lines WHERE company=? AND po=? ORDER BY line_no");
    return finish(s, ok);
}
static int settings(Store *s, const char *company, int64_t *tolerance, char **variance_account) {
    sqlite3_stmt *p = NULL;
    if (!prepare(s, &p,
                 "SELECT price_tolerance_halalas,variance_account FROM company_settings WHERE "
                 "company=?"))
        return 0;
    int ok = text(p, 1, company) && sqlite3_step(p) == SQLITE_ROW;
    if (ok) {
        *tolerance = sqlite3_column_int64(p, 0);
        *variance_account = copy(sqlite3_column_text(p, 1));
        ok = *tolerance >= 0 && *variance_account;
    }
    if (!ok)
        fail(s, "COMPANY_SETTINGS");
    sqlite3_finalize(p);
    return ok;
}
static int document_write(Store *s, enum Operation kind, const char *company, const char *ref,
                          const char *po, const char *date, const PurchaseDocumentLine *lines,
                          size_t count) {
    if (!valid(company, 96) || !valid(ref, 96) || !valid(po, 96) || !lines || !count ||
        count > 10000)
        return fail(s, "INVALID_PURCHASE");
    int64_t qty = 0, base_total = 0, variance_total = 0, vat_total = 0, net_total = 0,
            tolerance = 0;
    size_t first_line = 0;
    for (size_t i = 0; i < count; ++i) {
        const PurchaseDocumentLine *l = &lines[i];
        if (l->line_no < lines[first_line].line_no)
            first_line = i;
        if (l->line_no <= 0 || l->order_line_no <= 0 || l->qty <= 0 || l->unit_price_halalas < 0 ||
            !add(qty, l->qty, &qty))
            return fail(s, "INVALID_PURCHASE_LINE");
        for (size_t j = 0; j < i; ++j)
            if (lines[j].line_no == l->line_no || lines[j].order_line_no == l->order_line_no)
                return fail(s, "DUPLICATE_LINE");
    }
    if (!sql(s, "BEGIN IMMEDIATE"))
        return 0;
    char *variance_account = NULL;
    int ok = accounts_check_date(s, company, date) &&
             settings(s, company, &tolerance, &variance_account);
    /* Header price preserves the v1 single-line view; per-line prices remain authoritative. */
    if (ok)
        ok = header(s, kind, company, ref, po, qty, lines[first_line].unit_price_halalas) &&
             metadata(s, company, kind == RECEIVE ? "RECEIPT" : "INVOICE", ref, date, 0,
                      kind == INVOICE ? tolerance : 0);
    for (size_t i = 0; ok && i < count; ++i) {
        LineState l;
        ok = line_read(s, company, po, lines[i].order_line_no, &l);
        if (!ok)
            break;
        int64_t base = 0, variance = 0, vat = 0, net = 0;
        if (kind == RECEIVE) {
            ok = multiply(lines[i].qty, l.price, &base);
            if (ok)
                ok = received_line(s, company, ref, po, &lines[i], &l);
        } else {
            ok = invoiced_line(s, company, ref, po, &lines[i], &l, tolerance, &base, &variance,
                               &vat);
            if (ok)
                ok = add(base, variance, &net);
        }
        if (ok && (!add(base_total, base, &base_total) ||
                   !add(variance_total, variance, &variance_total) || variance_total == INT64_MIN ||
                   !add(vat_total, vat, &vat_total) || !add(net_total, net, &net_total)))
            ok = fail(s, "AMOUNT_OVERFLOW");
        clear_line(&l);
    }
    int64_t gross = 0;
    if (ok && !add(net_total, vat_total, &gross))
        ok = fail(s, "AMOUNT_OVERFLOW");
    (void)gross;
    if (ok && kind == RECEIVE)
        ok = post_receipt_valuation(s, company, ref, date, base_total);
    if (ok && kind == INVOICE) {
        ok = post(s, company, ref, "INVOICE", date, "GRNI", "AP", base_total);
        if (ok && variance_total > 0)
            ok = post(s, company, ref, "VARIANCE", date, variance_account, "AP", variance_total);
        if (ok && variance_total < 0)
            ok = post(s, company, ref, "VARIANCE", date, "AP", variance_account, -variance_total);
        if (ok)
            ok = post(s, company, ref, "VAT", date, "VAT_INPUT", "AP", vat_total);
    }
    if (ok)
        ok = audit_document(
            s, company, ref, kind == RECEIVE ? "RECEIVE" : "INVOICE", date, po,
            kind == INVOICE ? tolerance : 0,
            kind == RECEIVE
                ? "SELECT * FROM receipt_lines WHERE company=? AND receipt=? ORDER BY line_no"
                : "SELECT * FROM invoice_lines WHERE company=? AND invoice=? ORDER BY line_no");
    free(variance_account);
    return finish(s, ok);
}
static int document_line_compare(const void *a, const void *b) {
    int64_t x = ((const PurchaseDocumentLine *)a)->line_no;
    int64_t y = ((const PurchaseDocumentLine *)b)->line_no;
    return x < y ? -1 : x > y;
}
static int document(Store *s, enum Operation kind, const char *company, const char *ref,
                    const char *po, const char *date, const PurchaseDocumentLine *lines,
                    size_t count) {
    if (!lines || !count || count > 10000)
        return fail(s, "INVALID_PURCHASE");
    PurchaseDocumentLine *sorted = malloc(count * sizeof *sorted);
    if (!sorted)
        return fail(s, "OUT_OF_MEMORY");
    memcpy(sorted, lines, count * sizeof *sorted);
    qsort(sorted, count, sizeof *sorted, document_line_compare);
    int ok = document_write(s, kind, company, ref, po, date, sorted, count);
    free(sorted);
    return ok;
}
int purchase_receive(Store *s, const char *company, const char *ref, const char *po,
                     const char *date, const PurchaseDocumentLine *lines, size_t count) {
    return document(s, RECEIVE, company, ref, po, date, lines, count);
}
int purchase_invoice(Store *s, const char *company, const char *ref, const char *po,
                     const char *date, const PurchaseDocumentLine *lines, size_t count) {
    return document(s, INVOICE, company, ref, po, date, lines, count);
}
int purchase_set_tolerance(Store *s, const char *company, int64_t halalas) {
    if (!valid(company, 96) || halalas < 0)
        return fail(s, "INVALID_TOLERANCE");
    if (!sql(s, "BEGIN IMMEDIATE"))
        return 0;
    sqlite3_stmt *p = NULL;
    int ok =
        prepare(s, &p, "UPDATE company_settings SET price_tolerance_halalas=? WHERE company=?");
    if (ok)
        ok = done(s, p, sqlite3_bind_int64(p, 1, halalas) == SQLITE_OK && text(p, 2, company));
    if (ok && sqlite3_changes(s->db) != 1)
        ok = fail(s, "COMPANY_NOT_FOUND");
    char value[32];
    snprintf(value, sizeof value, "%" PRId64, halalas);
    if (ok)
        ok = audit_append(s, company, company, "PRICE_TOLERANCE", value);
    return finish(s, ok);
}
int purchase_legacy(Store *s, enum Operation op, const char *company, const char *ref,
                    const char *details, int64_t qty, int64_t price, const char *date) {
    if (op != PURCHASE && op != RECEIVE && op != INVOICE)
        return 1;
    if (op == PURCHASE) {
        PurchaseLine line = {1, ref, details, qty, price, "zero"};
        return metadata(s, company, "PO", ref, date, 1, 0) && order_line(s, company, ref, &line);
    }
    LineState l;
    if (!line_read(s, company, details, 1, &l))
        return 0;
    PurchaseDocumentLine d = {1, 1, qty, price};
    int ok = 1;
    if (op == INVOICE && price != l.price)
        ok = fail(s, "MATCH_FAILED");
    if (ok)
        ok = metadata(s, company, op == RECEIVE ? "RECEIPT" : "INVOICE", ref, date, 1, 0);
    if (ok && op == RECEIVE) {
        int64_t base;
        ok = multiply(qty, l.price, &base) || fail(s, "VALUATION_OVERFLOW");
        if (ok)
            ok = received_line(s, company, ref, details, &d, &l) &&
                 post_receipt_valuation(s, company, ref, date, base);
    }
    if (ok && op == INVOICE) {
        int64_t base, variance, tax;
        ok = invoiced_line(s, company, ref, details, &d, &l, 0, &base, &variance, &tax);
    }
    clear_line(&l);
    return ok;
}
int purchase_rebuild_valuation(Store *s) {
    sqlite3_stmt *p = NULL;
    if (!prepare(s, &p,
                 "SELECT (SELECT count(*) FROM inventory)+(SELECT count(*) FROM stock_ledger)"))
        return 0;
    int empty = sqlite3_step(p) == SQLITE_ROW && sqlite3_column_int64(p, 0) == 0;
    sqlite3_finalize(p);
    if (!empty)
        return fail(s, "VALUATION_ALREADY_BUILT");
    const char *q = "SELECT r.company,r.ref FROM receipt r "
                    "LEFT JOIN purchase_documents d ON d.company=r.company AND d.kind='RECEIPT' "
                    "AND d.ref=r.ref "
                    "ORDER BY d.posting_date,(SELECT min(e.id) FROM event e WHERE "
                    "e.company=r.company AND e.ref=r.ref AND e.action='RECEIVE'),"
                    "r.company COLLATE BINARY,r.ref COLLATE BINARY";
    if (!prepare(s, &p, q))
        return 0;
    int rc, ok = 1;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        ok = receipt_movements(s, (const char *)sqlite3_column_text(p, 0),
                               (const char *)sqlite3_column_text(p, 1), NULL);
    }
    if (ok && rc != SQLITE_DONE)
        ok = fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    return ok;
}

int purchase_validate_valuation(Store *s) {
    sqlite3_stmt *p = NULL;
    const char *missing =
        "SELECT 1 FROM receipt_lines r WHERE NOT EXISTS(SELECT 1 FROM stock_ledger l WHERE "
        "l.company=r.company AND l.receipt=r.receipt AND l.line_no=r.line_no) "
        "UNION ALL SELECT 1 FROM inventory i WHERE NOT EXISTS(SELECT 1 FROM stock_ledger l WHERE "
        "l.company=i.company AND l.item=i.item) LIMIT 1";
    if (!prepare(s, &p, missing))
        return 0;
    int rc = sqlite3_step(p);
    sqlite3_finalize(p);
    if (rc != SQLITE_DONE)
        return fail(s, "VALUATION_DATA");
    const char *q = "SELECT "
                    "l.company,l.item,l.receipt,l.line_no,l.qty,l.unit_price_halalas,l.resulting_"
                    "qty,l.average_halalas,l.rounding_halalas,"
                    "r.qty,r.unit_price_halalas,o.item,i.qty,i.average_halalas FROM stock_ledger l "
                    "LEFT JOIN receipt_lines r ON r.company=l.company AND r.receipt=l.receipt AND "
                    "r.line_no=l.line_no "
                    "LEFT JOIN order_lines o ON o.company=r.company AND o.po=r.po AND "
                    "o.line_no=r.order_line_no "
                    "LEFT JOIN inventory i ON i.company=l.company AND i.item=l.item "
                    "ORDER BY l.company COLLATE BINARY,l.item COLLATE BINARY,l.id";
    if (!prepare(s, &p, q))
        return 0;
    char *company = NULL, *item = NULL, *receipt = NULL;
    int64_t qty = 0, average = 0, previous_value = 0, final_qty = 0, final_average = 0;
    int64_t group_final_qty = 0, last_line = 0;
    int ok = 1;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        const char *c = (const char *)sqlite3_column_text(p, 0),
                   *it = (const char *)sqlite3_column_text(p, 1);
        const char *r = (const char *)sqlite3_column_text(p, 2),
                   *source_item = (const char *)sqlite3_column_text(p, 11);
        if (!c || !it || !r || !source_item || strcmp(it, source_item)) {
            ok = 0;
            break;
        }
        for (int i = 3; i < 14; ++i)
            if (i != 11 && sqlite3_column_type(p, i) != SQLITE_INTEGER)
                ok = 0;
        if (!ok)
            break;
        int new_item = !company || strcmp(company, c) || strcmp(item, it);
        int new_receipt = new_item || !receipt || strcmp(receipt, r);
        if (new_receipt) {
            if (receipt && qty != group_final_qty) {
                ok = 0;
                break;
            }
            if (new_item) {
                if (company && (qty != final_qty || average != final_average)) {
                    ok = 0;
                    break;
                }
                free(company);
                free(item);
                company = copy((const unsigned char *)c);
                item = copy((const unsigned char *)it);
                if (!company || !item) {
                    ok = 0;
                    break;
                }
                qty = average = previous_value = 0;
            }
            free(receipt);
            receipt = copy((const unsigned char *)r);
            if (!receipt) {
                ok = 0;
                break;
            }
            int64_t incoming_qty, incoming_value, old_value, value, carrying;
            if (!group_amount(s, c, r, it, &incoming_qty, &incoming_value) ||
                !multiply(qty, average, &old_value) || !add(old_value, incoming_value, &value) ||
                !add(qty, incoming_qty, &group_final_qty)) {
                ok = 0;
                break;
            }
            average = value / group_final_qty;
            if (value % group_final_qty >= group_final_qty / 2 + group_final_qty % 2)
                ++average;
            if (!multiply(group_final_qty, average, &carrying)) {
                ok = 0;
                break;
            }
            previous_value = old_value;
            last_line = 0;
        }
        int64_t line = sqlite3_column_int64(p, 3), moved = sqlite3_column_int64(p, 4),
                price = sqlite3_column_int64(p, 5);
        int64_t line_value, cost, allocation;
        if (line <= last_line || moved <= 0 || price < 0 || moved != sqlite3_column_int64(p, 9) ||
            price != sqlite3_column_int64(p, 10) || !add(qty, moved, &qty) ||
            !multiply(qty, average, &line_value) || !multiply(moved, price, &cost) ||
            !add(line_value - previous_value, -cost, &allocation) ||
            qty != sqlite3_column_int64(p, 6) || average != sqlite3_column_int64(p, 7) ||
            allocation != sqlite3_column_int64(p, 8)) {
            ok = 0;
            break;
        }
        previous_value = line_value;
        last_line = line;
        final_qty = sqlite3_column_int64(p, 12);
        final_average = sqlite3_column_int64(p, 13);
    }
    if (ok && (rc != SQLITE_DONE || (company && (qty != group_final_qty || qty != final_qty ||
                                                 average != final_average))))
        ok = 0;
    free(company);
    free(item);
    free(receipt);
    sqlite3_finalize(p);
    return ok || fail(s, "VALUATION_DATA");
}

static int report_finish(Store *s, Buffer *c, Buffer *j, ExportReceipt *csv, ExportReceipt *json,
                         int ok) {
    if (c->failed || j->failed)
        ok = fail(s, "OUT_OF_MEMORY");
    if (!ok) {
        free(c->data);
        free(j->data);
        return 0;
    }
    if (!export_finish(c->data, c->len, csv)) {
        free(j->data);
        return fail(s, "EXPORT_FAILED");
    }
    if (!export_finish(j->data, j->len, json)) {
        export_free(csv);
        return fail(s, "EXPORT_FAILED");
    }
    return 1;
}
int purchase_valuation(Store *s, const char *company, ExportReceipt *csv, ExportReceipt *json) {
    if (!csv || !json || csv == json || !valid(company, 96))
        return fail(s, "INVALID_REPORT");
    memset(csv, 0, sizeof *csv);
    memset(json, 0, sizeof *json);
    sqlite3_stmt *p = NULL;
    const char *q = "SELECT item,qty,average_halalas FROM inventory WHERE company=? ORDER BY item "
                    "COLLATE BINARY";
    if (!prepare(s, &p, q))
        return 0;
    int ok = text(p, 1, company), rc = SQLITE_ERROR, first = 1;
    int64_t total = 0;
    Buffer c = {0}, j = {0};
    literal(&c, "company,item,quantity,average_halalas,value_halalas\n");
    literal(&j, "{\"format\":\"native-erp.valuation.v2\",\"company\":");
    quoted(&j, company, 0);
    literal(&j, ",\"items\":[");
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        const char *item = (const char *)sqlite3_column_text(p, 0);
        int64_t qty = sqlite3_column_int64(p, 1), average = sqlite3_column_int64(p, 2), value;
        if (!item || !valid(item, 512) || !multiply(qty, average, &value) ||
            !add(total, value, &total)) {
            ok = fail(s, "VALUATION_OVERFLOW");
            break;
        }
        quoted(&c, company, 1);
        literal(&c, ",");
        quoted(&c, item, 1);
        format(&c, ",%" PRId64 ",%" PRId64 ",%" PRId64 "\n", qty, average, value);
        if (!first)
            literal(&j, ",");
        first = 0;
        literal(&j, "{\"item\":");
        quoted(&j, item, 0);
        format(&j,
               ",\"quantity\":\"%" PRId64 "\",\"average_halalas\":\"%" PRId64
               "\",\"value_halalas\":\"%" PRId64 "\"}",
               qty, average, value);
    }
    if (ok && rc != SQLITE_DONE)
        ok = fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    format(&j, "],\"total_halalas\":\"%" PRId64 "\"}\n", total);
    return report_finish(s, &c, &j, csv, json, ok);
}
int purchase_reconciliation(Store *s, const char *company, const char *po, ExportReceipt *csv,
                            ExportReceipt *json) {
    if (!csv || !json || csv == json || !valid(company, 96) || !valid(po, 96))
        return fail(s, "INVALID_REPORT");
    memset(csv, 0, sizeof *csv);
    memset(json, 0, sizeof *json);
    sqlite3_stmt *p = NULL;
    const char *q = "SELECT line_no,item,qty,unit_price_halalas,"
                    "(SELECT coalesce(sum(qty),0) FROM receipt_lines r WHERE r.company=o.company "
                    "AND r.po=o.po AND r.order_line_no=o.line_no),"
                    "(SELECT coalesce(sum(qty),0) FROM invoice_lines i WHERE i.company=o.company "
                    "AND i.po=o.po AND i.order_line_no=o.line_no),"
                    "(SELECT coalesce(sum(variance_halalas),0) FROM invoice_lines i WHERE "
                    "i.company=o.company AND i.po=o.po AND i.order_line_no=o.line_no)"
                    " FROM order_lines o WHERE company=? AND po=? ORDER BY line_no";
    if (!prepare(s, &p, q))
        return 0;
    int ok = text(p, 1, company) && text(p, 2, po), rc = SQLITE_ERROR, first = 1;
    int64_t total = 0, total_variance = 0;
    Buffer c = {0}, j = {0};
    literal(&c, "company,purchase_order,line_no,item,ordered,received,invoiced,unit_price_halalas,"
                "received_not_invoiced_halalas,variance_halalas\n");
    literal(&j, "{\"format\":\"native-erp.reconciliation.v2\",\"company\":");
    quoted(&j, company, 0);
    literal(&j, ",\"purchase_order\":");
    quoted(&j, po, 0);
    literal(&j, ",\"lines\":[");
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        int64_t line = sqlite3_column_int64(p, 0), qty = sqlite3_column_int64(p, 2),
                price = sqlite3_column_int64(p, 3);
        const char *item = (const char *)sqlite3_column_text(p, 1);
        int64_t received = sqlite3_column_int64(p, 4), billed = sqlite3_column_int64(p, 5),
                variance = sqlite3_column_int64(p, 6), grni;
        if (!item || !valid(item, 512) || qty < 0 || received < 0 || received > qty || billed < 0 ||
            billed > received || !multiply(received - billed, price, &grni) ||
            !add(total, grni, &total) || !add(total_variance, variance, &total_variance)) {
            ok = fail(s, "RECONCILIATION_DATA");
            break;
        }
        quoted(&c, company, 1);
        literal(&c, ",");
        quoted(&c, po, 1);
        format(&c, ",%" PRId64 ",", line);
        quoted(&c, item, 1);
        format(&c, ",%" PRId64 ",%" PRId64 ",%" PRId64 ",%" PRId64 ",%" PRId64 ",%" PRId64 "\n",
               qty, received, billed, price, grni, variance);
        if (!first)
            literal(&j, ",");
        first = 0;
        format(&j, "{\"line_no\":\"%" PRId64 "\",\"item\":", line);
        quoted(&j, item, 0);
        format(&j,
               ",\"ordered\":\"%" PRId64 "\",\"received\":\"%" PRId64 "\",\"invoiced\":\"%" PRId64
               "\",\"unit_price_halalas\":\"%" PRId64
               "\",\"received_not_invoiced_halalas\":\"%" PRId64
               "\",\"variance_halalas\":\"%" PRId64 "\"}",
               qty, received, billed, price, grni, variance);
    }
    if (ok && rc != SQLITE_DONE)
        ok = fail(s, sqlite3_errmsg(s->db));
    if (ok && first)
        ok = fail(s, "ORDER_NOT_FOUND");
    sqlite3_finalize(p);
    format(&j,
           "],\"received_not_invoiced_halalas\":\"%" PRId64 "\",\"variance_halalas\":\"%" PRId64
           "\"}\n",
           total, total_variance);
    return report_finish(s, &c, &j, csv, json, ok);
}
