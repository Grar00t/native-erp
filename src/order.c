#include "order.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void order_free(OrderStatement *s) {
    if (!s)
        return;
    for (size_t i = 0; i < s->count; ++i)
        free(s->documents[i].reference);
    free(s->documents);
    free(s->company);
    free(s->reference);
    free(s->description);
    free(s);
}

/* Reject malformed UTF-8 and embedded NUL instead of changing the bytes that identify a record. */
static int good_text(const unsigned char *p, size_t len) {
    for (size_t i = 0; i < len;) {
        unsigned a = p[i++];
        if (!a)
            return 0;
        if (a < 128)
            continue;
        unsigned n = a < 0xc2 ? 0 : a < 0xe0 ? 1 : a < 0xf0 ? 2 : a <= 0xf4 ? 3 : 0;
        if (!n || len - i < n)
            return 0;
        unsigned b = p[i];
        if ((a == 0xe0 && b < 0xa0) || (a == 0xed && b >= 0xa0) || (a == 0xf0 && b < 0x90) ||
            (a == 0xf4 && b >= 0x90))
            return 0;
        for (unsigned k = 0; k < n; ++k)
            if ((p[i++] & 0xc0) != 0x80)
                return 0;
    }
    return len != 0;
}

static const char *get_text(sqlite3_stmt *row, int column, char **out) {
    if (sqlite3_column_type(row, column) != SQLITE_TEXT)
        return "ORDER_DATA";
    const unsigned char *text = sqlite3_column_text(row, column);
    size_t size = (size_t)sqlite3_column_bytes(row, column);
    if (!text)
        return "OUT_OF_MEMORY";
    if (!good_text(text, size))
        return "ORDER_DATA";
    *out = malloc(size + 1);
    if (!*out)
        return "OUT_OF_MEMORY";
    memcpy(*out, text, size + 1);
    return NULL;
}

static const char *add_row(OrderStatement *s, sqlite3_stmt *row, size_t *capacity) {
    int kind = sqlite3_column_int(row, 0);
    if (sqlite3_column_type(row, 4) != SQLITE_INTEGER ||
        (kind != RECEIVE && sqlite3_column_type(row, 5) != SQLITE_INTEGER))
        return "ORDER_DATA";
    int64_t qty = sqlite3_column_int64(row, 4);
    int64_t price = kind == RECEIVE ? 0 : sqlite3_column_int64(row, 5);
    if (qty <= 0 || price < 0)
        return "ORDER_DATA";
    if (kind == PURCHASE) {
        const char *error = get_text(row, 1, &s->company);
        if (!error)
            error = get_text(row, 2, &s->reference);
        if (!error)
            error = get_text(row, 3, &s->description);
        s->ordered = qty;
        s->unit_price = price;
        return error;
    }
    if (!s->reference)
        return "ORDER_DATA";
    if (kind == RECEIVE) {
        if (qty > s->ordered - s->received)
            return "ORDER_DATA";
        s->received += qty;
    } else {
        if (kind != INVOICE || price != s->unit_price || qty > s->received - s->invoiced)
            return "ORDER_DATA";
        s->invoiced += qty;
    }
    if (s->count == *capacity) {
        if (*capacity > SIZE_MAX / sizeof *s->documents / 2)
            return "OUT_OF_MEMORY";
        size_t n = *capacity ? *capacity * 2 : 8;
        OrderDocument *v = realloc(s->documents, n * sizeof *v);
        if (!v)
            return "OUT_OF_MEMORY";
        s->documents = v;
        *capacity = n;
    }
    OrderDocument *doc = &s->documents[s->count];
    const char *error = get_text(row, 2, &doc->reference);
    if (!error) {
        doc->quantity = qty;
        doc->unit_price = price;
        doc->operation = (enum Operation)kind;
        ++s->count;
    }
    return error;
}

OrderStatement *order_read(Store *store, const char *company, const char *reference) {
    /* One SELECT supplies the header and both document sets from one SQLite read snapshot. */
    static const char query[] =
        "SELECT kind,company,ref,title,qty,price FROM ("
        " SELECT ?3 kind,company,ref,title,qty,price FROM po WHERE company=?1 AND ref=?2"
        " UNION ALL SELECT ?4,company,ref,NULL,qty,NULL FROM receipt WHERE company=?1 AND po=?2"
        " UNION ALL SELECT ?5,company,ref,NULL,qty,price FROM invoice WHERE company=?1 AND po=?2"
        ") ORDER BY kind,ref COLLATE BINARY";
    OrderStatement *s = calloc(1, sizeof *s);
    sqlite3_stmt *stmt = NULL;
    const char *error = s ? NULL : "OUT_OF_MEMORY";
    if (!error && (!company || !*company || !reference || !*reference))
        error = "ORDER_NOT_FOUND";
    if (!error && (sqlite3_prepare_v2(store->db, query, -1, &stmt, NULL) != SQLITE_OK ||
                   sqlite3_bind_text(stmt, 1, company, -1, SQLITE_TRANSIENT) != SQLITE_OK ||
                   sqlite3_bind_text(stmt, 2, reference, -1, SQLITE_TRANSIENT) != SQLITE_OK ||
                   sqlite3_bind_int(stmt, 3, PURCHASE) != SQLITE_OK ||
                   sqlite3_bind_int(stmt, 4, RECEIVE) != SQLITE_OK ||
                   sqlite3_bind_int(stmt, 5, INVOICE) != SQLITE_OK))
        error = sqlite3_errmsg(store->db);
    size_t capacity = 0;
    while (!error) {
        int rc = sqlite3_step(stmt);
        if (rc == SQLITE_DONE) {
            if (!s->reference)
                error = "ORDER_NOT_FOUND";
            break;
        }
        error = rc == SQLITE_ROW ? add_row(s, stmt, &capacity) : sqlite3_errmsg(store->db);
    }
    if (error) {
        snprintf(store->error, sizeof store->error, "%s", error);
        order_free(s);
        s = NULL;
    }
    sqlite3_finalize(stmt);
    return s;
}

typedef struct {
    char *data;
    size_t len, capacity;
    int failed;
} Json;

static void bytes(Json *j, const char *s, size_t n) {
    if (j->failed)
        return;
    if (n >= SIZE_MAX - j->len) {
        j->failed = 1;
        return;
    }
    size_t need = j->len + n + 1;
    if (need > j->capacity) {
        size_t cap = j->capacity ? j->capacity : 512;
        while (cap < need && cap <= SIZE_MAX / 2)
            cap *= 2;
        if (cap < need)
            cap = need;
        char *data = realloc(j->data, cap);
        if (!data) {
            j->failed = 1;
            return;
        }
        j->data = data;
        j->capacity = cap;
    }
    memcpy(j->data + j->len, s, n);
    j->len += n;
    j->data[j->len] = 0;
}
static void literal(Json *j, const char *s) {
    bytes(j, s, strlen(s));
}

static void string(Json *j, const char *value) {
    static const char hex[] = "0123456789abcdef";
    literal(j, "\"");
    const char *start = value;
    for (const char *p = value;; ++p) {
        unsigned char c = (unsigned char)*p;
        if (c >= 32 && c != '"' && c != '\\')
            continue;
        bytes(j, start, (size_t)(p - start));
        if (!c)
            break;
        if (c == '"' || c == '\\') {
            char pair[] = {'\\', (char)c};
            bytes(j, pair, sizeof pair);
        } else {
            char escape[] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15]};
            bytes(j, escape, sizeof escape);
        }
        start = p + 1;
    }
    literal(j, "\"");
}

static void number(Json *j, int64_t value) {
    char text[32];
    snprintf(text, sizeof text, "\"%" PRId64 "\"", value);
    literal(j, text);
}
static void docs_json(Json *j, const OrderStatement *s, enum Operation op) {
    int first = 1;
    literal(j, "[");
    for (size_t i = 0; i < s->count; ++i) {
        const OrderDocument *doc = &s->documents[i];
        if (doc->operation != op)
            continue;
        if (!first)
            literal(j, ",");
        first = 0;
        literal(j, "{\"reference\":");
        string(j, doc->reference);
        literal(j, ",\"quantity\":");
        number(j, doc->quantity);
        if (op == INVOICE) {
            literal(j, ",\"unit_price_halalas\":");
            number(j, doc->unit_price);
        }
        literal(j, "}");
    }
    literal(j, "]");
}

char *order_json(const OrderStatement *s, size_t *length) {
    if (!length)
        return NULL;
    *length = 0;
    if (!s)
        return NULL;
    Json j = {0};
    literal(&j, "{\n\"format\":\"native-erp.order.v1\",\n\"company\":");
    string(&j, s->company);
    literal(&j, ",\n\"purchase_order\":");
    string(&j, s->reference);
    literal(&j, ",\n\"description\":");
    string(&j, s->description);
    literal(&j, ",\n\"unit_price_halalas\":");
    number(&j, s->unit_price);
    literal(&j, ",\n\"ordered\":");
    number(&j, s->ordered);
    literal(&j, ",\n\"received\":");
    number(&j, s->received);
    literal(&j, ",\n\"invoiced\":");
    number(&j, s->invoiced);
    literal(&j, ",\n\"to_receive\":");
    number(&j, s->ordered - s->received);
    literal(&j, ",\n\"available_to_invoice\":");
    number(&j, s->received - s->invoiced);
    literal(&j, ",\n\"receipts\":");
    docs_json(&j, s, RECEIVE);
    literal(&j, ",\n\"invoices\":");
    docs_json(&j, s, INVOICE);
    literal(&j, "\n}\n");
    if (j.failed) {
        free(j.data);
        return NULL;
    }
    *length = j.len;
    return j.data;
}
