#include "audit.h"
#include "hash.h"
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char zero_hash[] = "0000000000000000000000000000000000000000000000000000000000000000";
static const char update_trigger[] =
    "CREATE TRIGGER event_update BEFORE UPDATE ON event BEGIN SELECT RAISE(ABORT,'RECORDED');END";
static int fail(Store *s, const char *message) {
    snprintf(s->error, sizeof s->error, "%s", message);
    return 0;
}
static int sql(Store *s, const char *statement) {
    if (sqlite3_exec(s->db, statement, NULL, NULL, NULL) == SQLITE_OK)
        return 1;
    return fail(s, sqlite3_errmsg(s->db));
}
typedef struct {
    char *p;
    size_t length, capacity;
} Bytes;
static int put(Bytes *b, const void *data, size_t n) {
    if (n > INT_MAX || b->length > (size_t)INT_MAX - n)
        return 0;
    size_t need = b->length + n + 1;
    if (need > b->capacity) {
        size_t cap = b->capacity ? b->capacity : 128;
        while (cap < need) {
            if (cap > SIZE_MAX / 2) {
                cap = need;
                break;
            }
            cap *= 2;
        }
        char *p = (char *)realloc(b->p, cap);
        if (!p)
            return 0;
        b->p = p;
        b->capacity = cap;
    }
    if (n)
        memcpy(b->p + b->length, data, n);
    b->length += n;
    b->p[b->length] = 0;
    return 1;
}
/* N; is SQL NULL. L<decimal-byte-length>:<bytes> is a non-NULL field.
   Fixed field order: id, company, ref, action, stamp, data. */
static int field(Bytes *b, const unsigned char *p, size_t n, int is_null) {
    if (is_null)
        return put(b, "N;", 2);
    char prefix[32];
    int k = snprintf(prefix, sizeof prefix, "L%zu:", n);
    return k > 0 && (size_t)k < sizeof prefix && put(b, prefix, (size_t)k) && put(b, p, n);
}
static int canonical(int64_t id, const unsigned char *const values[5], const size_t lengths[5],
                     const int nulls[5], Bytes *out) {
    char number[32];
    int n = snprintf(number, sizeof number, "%" PRId64, id);
    if (n <= 0 || !put(out, "NATIVEERP-EVENT-1;", sizeof "NATIVEERP-EVENT-1;" - 1) ||
        !field(out, (const unsigned char *)number, (size_t)n, 0))
        return 0;
    for (int i = 0; i < 5; ++i)
        if (!field(out, values[i], lengths[i], nulls[i]))
            return 0;
    return 1;
}
static int row_payload(sqlite3_stmt *p, Bytes *out) {
    const unsigned char *values[5];
    size_t lengths[5];
    int nulls[5];
    for (int i = 0; i < 5; ++i) {
        nulls[i] = sqlite3_column_type(p, i + 1) == SQLITE_NULL;
        values[i] = sqlite3_column_text(p, i + 1);
        lengths[i] = (size_t)sqlite3_column_bytes(p, i + 1);
        if (!nulls[i] && !values[i])
            return 0;
    }
    return canonical(sqlite3_column_int64(p, 0), values, lengths, nulls, out);
}
static int hex_digit(unsigned char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}
static int hash_valid(const unsigned char *p, size_t n) {
    if (!p || n != 64)
        return 0;
    for (size_t i = 0; i < n; ++i)
        if (hex_digit(p[i]) < 0)
            return 0;
    return 1;
}
static int chain_hash(const char previous[65], const Bytes *payload, char out[65]) {
    if (!hash_valid((const unsigned char *)previous, 64) || payload->length > SIZE_MAX - 32)
        return 0;
    unsigned char *bytes = (unsigned char *)malloc(payload->length + 32);
    if (!bytes)
        return 0;
    for (size_t i = 0; i < 32; ++i)
        bytes[i] = (unsigned char)((hex_digit((unsigned char)previous[i * 2]) << 4) |
                                   hex_digit((unsigned char)previous[i * 2 + 1]));
    memcpy(bytes + 32, payload->p, payload->length);
    int ok = hash_sha256(bytes, payload->length + 32, out);
    free(bytes);
    return ok;
}
static int same_column(sqlite3_stmt *p, int col, const char *value, size_t n) {
    const unsigned char *bytes = sqlite3_column_text(p, col);
    return bytes && sqlite3_column_bytes(p, col) >= 0 &&
           (size_t)sqlite3_column_bytes(p, col) == n && !memcmp(bytes, value, n);
}
int audit_append(Store *s, const char *company, const char *ref, const char *action,
                 const char *data) {
    if (!s || !s->db)
        return 0;
    if (sqlite3_get_autocommit(s->db))
        return fail(s, "AUDIT_TRANSACTION_REQUIRED");
    /* A NULL company records a workspace-level event, such as a denied company creation. */
    if ((company && !*company) || !ref || !*ref || !action || !*action || !data)
        return fail(s, "AUDIT_INPUT");
    sqlite3_stmt *p = NULL;
    const char *q = "SELECT coalesce((SELECT max(id) FROM event),0),"
                    "coalesce((SELECT hash FROM event ORDER BY id DESC LIMIT 1),"
                    "'0000000000000000000000000000000000000000000000000000000000000000'),"
                    "strftime('%Y-%m-%dT%H:%M:%fZ','now')";
    int ok =
        sqlite3_prepare_v2(s->db, q, -1, &p, NULL) == SQLITE_OK && sqlite3_step(p) == SQLITE_ROW;
    int64_t last = ok ? sqlite3_column_int64(p, 0) : 0;
    char previous[65], stamp[64];
    if (ok) {
        const unsigned char *hash = sqlite3_column_text(p, 1);
        const unsigned char *time = sqlite3_column_text(p, 2);
        int hn = sqlite3_column_bytes(p, 1), tn = sqlite3_column_bytes(p, 2);
        ok = last >= 0 && last < INT64_MAX && hash_valid(hash, (size_t)hn) && time && tn > 0 &&
             (size_t)tn < sizeof stamp;
        if (ok) {
            memcpy(previous, hash, 64);
            previous[64] = 0;
            memcpy(stamp, time, (size_t)tn);
            stamp[tn] = 0;
        }
    }
    sqlite3_finalize(p);
    if (!ok)
        return fail(s, "AUDIT_HEAD");
    const unsigned char *values[5] = {(const unsigned char *)(company ? company : ""), (const unsigned char *)ref,
                                      (const unsigned char *)action, (const unsigned char *)stamp,
                                      (const unsigned char *)data};
    size_t lengths[5] = {company ? strlen(company) : 0, strlen(ref), strlen(action), strlen(stamp),
                         strlen(data)};
    int nulls[5] = {company == NULL, 0, 0, 0, 0};
    Bytes payload = {0};
    char hash[65];
    ok = canonical(last + 1, values, lengths, nulls, &payload) &&
         chain_hash(previous, &payload, hash);
    p = NULL;
    if (ok)
        ok = sqlite3_prepare_v2(
                 s->db,
                 "INSERT INTO event(id,company,ref,action,stamp,data,payload,prev_hash,hash)"
                 " VALUES(?,?,?,?,?,?,?,?,?)",
                 -1, &p, NULL) == SQLITE_OK;
    if (ok)
        ok = sqlite3_bind_int64(p, 1, last + 1) == SQLITE_OK;
    for (int i = 0; ok && i < 5; ++i)
        ok = nulls[i] ? sqlite3_bind_null(p, i + 2) == SQLITE_OK
                      : lengths[i] <= INT_MAX &&
                            sqlite3_bind_text(p, i + 2, (const char *)values[i], (int)lengths[i],
                                              SQLITE_TRANSIENT) == SQLITE_OK;
    if (ok)
        ok = sqlite3_bind_text(p, 7, payload.p, (int)payload.length, SQLITE_TRANSIENT) ==
                 SQLITE_OK &&
             sqlite3_bind_text(p, 8, previous, 64, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_bind_text(p, 9, hash, 64, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_step(p) == SQLITE_DONE;
    if (!ok)
        fail(s, p ? sqlite3_errmsg(s->db) : "AUDIT_MEMORY");
    else
        s->error[0] = 0;
    sqlite3_finalize(p);
    free(payload.p);
    return ok;
}
int audit_verify(Store *s, int64_t *bad_id) {
    if (!s || !s->db)
        return 0;
    if (bad_id)
        *bad_id = 0;
    int own = sqlite3_get_autocommit(s->db);
    if (own && !sql(s, "BEGIN"))
        return 0;
    sqlite3_stmt *p = NULL;
    int ok =
        sqlite3_prepare_v2(
            s->db,
            "SELECT id,company,ref,action,stamp,data,payload,prev_hash,hash FROM event ORDER BY id",
            -1, &p, NULL) == SQLITE_OK;
    if (!ok)
        fail(s, "AUDIT_SCHEMA");
    char previous[65];
    memcpy(previous, zero_hash, 65);
    int64_t previous_id = 0;
    int rc = SQLITE_DONE;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        int64_t id = sqlite3_column_int64(p, 0);
        Bytes payload = {0};
        char hash[65];
        ok = id > previous_id && row_payload(p, &payload) &&
             same_column(p, 6, payload.p, payload.length) && same_column(p, 7, previous, 64) &&
             chain_hash(previous, &payload, hash) && same_column(p, 8, hash, 64);
        free(payload.p);
        if (!ok) {
            if (bad_id)
                *bad_id = id;
            fail(s, "AUDIT_CHAIN");
            break;
        }
        memcpy(previous, hash, 65);
        previous_id = id;
    }
    sqlite3_finalize(p);
    if (ok && rc != SQLITE_DONE)
        ok = fail(s, "AUDIT_READ");
    if (own) {
        if (ok)
            ok = sql(s, "COMMIT");
        else
            sqlite3_exec(s->db, "ROLLBACK", NULL, NULL, NULL);
    }
    if (ok)
        s->error[0] = 0;
    return ok;
}
int audit_migrate(Store *s) {
    if (!s || !s->db)
        return 0;
    if (sqlite3_get_autocommit(s->db))
        return fail(s, "AUDIT_TRANSACTION_REQUIRED");
    sqlite3_stmt *p = NULL;
    int ok = sqlite3_prepare_v2(s->db, "SELECT count(*),coalesce(sum(hash=''),0) FROM event", -1,
                                &p, NULL) == SQLITE_OK &&
             sqlite3_step(p) == SQLITE_ROW;
    int64_t total = ok ? sqlite3_column_int64(p, 0) : 0;
    int64_t empty = ok ? sqlite3_column_int64(p, 1) : 0;
    sqlite3_finalize(p);
    if (!ok)
        return fail(s, "AUDIT_SCHEMA");
    if (empty == 0)
        return audit_verify(s, NULL);
    if (empty != total)
        return fail(s, "AUDIT_PARTIAL_MIGRATION");
    if (!sql(s, "DROP TRIGGER event_update"))
        return 0;
    p = NULL;
    sqlite3_stmt *update = NULL;
    ok = sqlite3_prepare_v2(s->db, "SELECT id,company,ref,action,stamp,data FROM event ORDER BY id",
                            -1, &p, NULL) == SQLITE_OK &&
         sqlite3_prepare_v2(s->db, "UPDATE event SET payload=?,prev_hash=?,hash=? WHERE id=?", -1,
                            &update, NULL) == SQLITE_OK;
    char previous[65];
    memcpy(previous, zero_hash, 65);
    int rc = SQLITE_DONE;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        Bytes payload = {0};
        char hash[65];
        ok = row_payload(p, &payload) && chain_hash(previous, &payload, hash) &&
             sqlite3_bind_text(update, 1, payload.p, (int)payload.length, SQLITE_TRANSIENT) ==
                 SQLITE_OK &&
             sqlite3_bind_text(update, 2, previous, 64, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_bind_text(update, 3, hash, 64, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_bind_int64(update, 4, sqlite3_column_int64(p, 0)) == SQLITE_OK &&
             sqlite3_step(update) == SQLITE_DONE;
        free(payload.p);
        if (ok) {
            memcpy(previous, hash, 65);
            ok = sqlite3_reset(update) == SQLITE_OK && sqlite3_clear_bindings(update) == SQLITE_OK;
        }
    }
    sqlite3_finalize(p);
    sqlite3_finalize(update);
    if (rc != SQLITE_DONE)
        ok = 0;
    if (!sql(s, update_trigger))
        return 0;
    if (!ok)
        return fail(s, "AUDIT_MIGRATE");
    return audit_verify(s, NULL);
}
