#include "clock.h"
#include "store.h"
#include <stdio.h>
#include <string.h>

static int text_is(sqlite3 *db, const char *query, const char *value) {
    sqlite3_stmt *p = NULL;
    int ok = sqlite3_prepare_v2(db, query, -1, &p, NULL) == SQLITE_OK &&
             sqlite3_step(p) == SQLITE_ROW && sqlite3_column_text(p, 0) &&
             !strcmp((const char *)sqlite3_column_text(p, 0), value);
    sqlite3_finalize(p);
    return ok;
}
#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "clock_test:%d: %s\n", __LINE__, #expr);                               \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    char path[1024];
    if (snprintf(path, sizeof path, "%s/clock.db", argv[1]) < 0)
        return 2;
    erp_clock_set(1582977600123LL); /* 2020-02-29T12:00:00.123Z, a leap day */
    CHECK(erp_clock_now_ms() == 1582977600123LL);
    Store s;
    CHECK(store_open(&s, path));
    CHECK(text_is(s.db, "SELECT strftime('%Y-%m-%dT%H:%M:%fZ','now')", "2020-02-29T12:00:00.123Z"));
    CHECK(text_is(s.db, "SELECT strftime('%s','now')", "1582977600"));
    erp_clock_set(1582977601123LL);
    CHECK(text_is(s.db, "SELECT strftime('%S','now')", "01"));
    store_close(&s);
    erp_clock_set(ERP_CLOCK_REAL);
    CHECK(erp_clock_now_ms() > 1582977601123LL);
    puts("clock_test ok");
    return 0;
}
