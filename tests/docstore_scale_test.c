/* Documents at scale: 100000 documents from a fixed seed in one bulk transaction through
   docstore_create, then 30 timed runs each of the first list page and title searches.
   The query plans are taken from the exact statements docstore_list prepared. */
#include "access.h"
#include "docstore.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define DOCS 100000
#define RUNS 30
static int checks;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(x)) {                                                                                \
            fprintf(stderr, "docstore_scale check %d line %d: %s (%s)\n", checks, __LINE__, #x,   \
                    s.error);                                                                      \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

static uint64_t seed = 0x2026120800000001ull;
static uint64_t next_random(void) { /* xorshift64 */
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return seed;
}
static double now_ms(void) {
    struct timespec t;
    timespec_get(&t, TIME_UTC);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}
static int by_value(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}
static char captured[4096];
static int capture(unsigned type, void *ctx, void *statement, void *x) {
    (void)ctx;
    (void)x;
    const char *q = type == SQLITE_TRACE_STMT ? sqlite3_sql((sqlite3_stmt *)statement) : NULL;
    if (q && strstr(q, "LIMIT :limit"))
        snprintf(captured, sizeof captured, "%s", q);
    return 0;
}
/* Prints the plan of the captured list statement; 1 when no step scans documents in full. */
static int plan(Store *s, const char *label, const char *user, const char *match) {
    char q[4200];
    snprintf(q, sizeof q, "EXPLAIN QUERY PLAN %s", captured);
    sqlite3_stmt *p = NULL;
    if (sqlite3_prepare_v2(s->db, q, -1, &p, NULL) != SQLITE_OK)
        return 0;
    const char *names[] = {":c", ":u", ":match"}, *values[] = {"TEST-CO", user, match};
    for (int i = 0; i < 3; ++i) {
        int k = sqlite3_bind_parameter_index(p, names[i]);
        if (k)
            sqlite3_bind_text(p, k, values[i], -1, SQLITE_STATIC);
    }
    int k = sqlite3_bind_parameter_index(p, ":after");
    if (k)
        sqlite3_bind_int64(p, k, INT64_MAX);
    k = sqlite3_bind_parameter_index(p, ":limit");
    if (k)
        sqlite3_bind_int64(p, k, 101);
    int full_scan = 0;
    printf("plan %s:\n", label);
    while (sqlite3_step(p) == SQLITE_ROW) {
        const char *detail = (const char *)sqlite3_column_text(p, 3);
        printf("  %s\n", detail);
        if (!strncmp(detail, "SCAN d", 6) && (detail[6] == 0 || detail[6] == ' '))
            full_scan = 1;
    }
    sqlite3_finalize(p);
    return !full_scan;
}
/* Runs one list call RUNS times; prints p50/p95 (nearest rank) and returns the row count. */
static int timed(Store *s, const char *label, const char *user, int filter, const char *term) {
    double ms[RUNS];
    int rows = -1;
    for (int r = 0; r < RUNS; ++r) {
        double t0 = now_ms();
        char *json = docstore_list(s, user, "TEST-CO", filter, term, 0, 100);
        ms[r] = now_ms() - t0;
        if (!json)
            return -1;
        rows = 0;
        for (const char *c = json; (c = strstr(c, "{\"id\":")) != NULL; ++c)
            ++rows;
        free(json);
    }
    qsort(ms, RUNS, sizeof *ms, by_value);
    printf("%s: rows=%d p50=%.3f ms p95=%.3f ms max=%.3f ms runs=%d\n", label, rows,
           ms[(RUNS + 1) / 2 - 1], ms[(RUNS * 95 + 99) / 100 - 1], ms[RUNS - 1], RUNS);
    return rows;
}

int main(int argc, char **argv) {
    Store s = {0};
    char path[1024];
    snprintf(path, sizeof path, "%s/docstore-scale.sqlite3", argc > 1 ? argv[1] : ".");
    remove(path);
    CHECK(store_open(&s, path));
    CHECK(access_bootstrap(&s, "TEST-admin", "TEST admin"));
    CHECK(access_company_create(&s, "TEST-admin", "TEST-CO", "TEST company"));
    CHECK(access_user_add(&s, "TEST-admin", "TEST-shared", "TEST shared"));
    static const char *const words[] = {"contract", "invoice", "receipt", "order",
                                        "ledger",   "asset",   "policy",  "memo",
                                        "budget",   "report",  "minutes", "schedule",
                                        "drawing",  "permit",  "manual",  "quote"};
    static const char *const mimes[] = {
        "application/vnd.openxmlformats-officedocument.wordprocessingml.document",
        "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet",
        "application/vnd.openxmlformats-officedocument.presentationml.presentation"};
    double t0 = now_ms();
    CHECK(sqlite3_exec(s.db, "BEGIN IMMEDIATE", NULL, NULL, NULL) == SQLITE_OK);
    s.bulk = 1;
    for (int i = 1; i <= DOCS; ++i) {
        char title[96], body[32];
        uint64_t r = next_random();
        snprintf(title, sizeof title, "TEST-%s-%s-%06d", words[r % 16], words[(r >> 8) % 16], i);
        int n = snprintf(body, sizeof body, "PK\x03\x04TEST-scale-%02u", (unsigned)((r >> 16) % 64));
        int64_t id = 0;
        CHECK(docstore_create(&s, "TEST-admin", "TEST-CO", title, mimes[(r >> 24) % 3], body, n, &id));
        if ((r >> 32) % 1000 == 0) /* about 100 documents shared with TEST-shared */
            CHECK(docstore_share(&s, "TEST-admin", "TEST-CO", id, "user", "TEST-shared", "view", NULL));
    }
    s.bulk = 0;
    CHECK(sqlite3_exec(s.db, "COMMIT", NULL, NULL, NULL) == SQLITE_OK);
    double load = now_ms() - t0;
    sqlite3_stmt *p = NULL;
    sqlite3_prepare_v2(s.db,
                       "SELECT (SELECT count(*) FROM documents),(SELECT count(*) FROM "
                       "document_versions),(SELECT count(*) FROM document_shares),(SELECT count(*) "
                       "FROM event WHERE action='DOC_CREATE')",
                       -1, &p, NULL);
    CHECK(p && sqlite3_step(p) == SQLITE_ROW);
    printf("seed=0x2026120800000001 documents=%lld versions=%lld shares=%lld create_events=%lld "
           "load_ms=%.0f (one transaction)\n",
           (long long)sqlite3_column_int64(p, 0), (long long)sqlite3_column_int64(p, 1),
           (long long)sqlite3_column_int64(p, 2), (long long)sqlite3_column_int64(p, 3), load);
    CHECK(sqlite3_column_int64(p, 0) == DOCS && sqlite3_column_int64(p, 1) == DOCS);
    sqlite3_finalize(p);

    sqlite3_trace_v2(s.db, SQLITE_TRACE_STMT, capture, NULL);
    CHECK(timed(&s, "first page (role view)", "TEST-admin", DOC_ALL, "") == 100);
    CHECK(plan(&s, "first page", "TEST-admin", ""));
    CHECK(timed(&s, "recent page (role view)", "TEST-admin", DOC_RECENT, "") == 100);
    CHECK(plan(&s, "recent page", "TEST-admin", ""));
    CHECK(timed(&s, "title search 'ledger'", "TEST-admin", DOC_ALL, "ledger") == 100);
    CHECK(plan(&s, "title search", "TEST-admin", "\"ledger\""));
    CHECK(timed(&s, "title search '-077777'", "TEST-admin", DOC_ALL, "-077777") == 1);
    CHECK(plan(&s, "title search (one match)", "TEST-admin", "\"-077777\""));
    int shared = timed(&s, "first page (shares only)", "TEST-shared", DOC_ALL, "");
    CHECK(shared > 0 && shared <= 100);
    CHECK(plan(&s, "first page (shares only)", "TEST-shared", ""));
    sqlite3_trace_v2(s.db, 0, NULL, NULL);
    store_close(&s);
    printf("docstore_scale checks=%d\n", checks);
    return 0;
}
