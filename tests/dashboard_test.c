#include "dashboard.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "dashboard:%d %s\n", __LINE__, #expr);                                 \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
static int equal(const int64_t *v, const int64_t *expected, size_t count) {
    return !memcmp(v, expected, count * sizeof *v);
}
int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    Store db;
    DashboardCounts n;
    const int64_t empty[DASH_KPIS] = {0};
    CHECK(store_open(&db, argv[1]));
    CHECK(dashboard_read(&db, NULL, &n));
    CHECK(equal(n.workspace, empty, DASH_KPIS) && equal(n.company, empty, DASH_CATEGORIES));
    CHECK(n.shown == 0 && n.references == 0);
    CHECK(store_write(&db, COMPANY, "a", "Alpha", "", "", ""));
    CHECK(store_write(&db, COMPANY, "b", "Beta", "", "", ""));
    CHECK(store_write(&db, CONTRACT, "a", "ref", "title", "", "0"));
    CHECK(store_write(&db, PURCHASE, "a", "order", "item", "3", "5"));
    CHECK(store_write(&db, RECEIVE, "a", "received", "order", "2", ""));
    CHECK(store_write(&db, INVOICE, "a", "billed", "order", "1", "5"));
    CHECK(store_write(&db, JOURNAL, "b", "entry", "d", "c", "9"));
    CHECK(sqlite3_exec(db.db, "DELETE FROM journal", NULL, NULL, NULL) == SQLITE_CONSTRAINT);
    CHECK(!strcmp(sqlite3_errmsg(db.db), "POSTED"));
    CHECK(dashboard_read(&db, "a", &n));
    CHECK(equal(n.workspace, (int64_t[]){2, 1, 1, 1, 1, 1, 7}, DASH_KPIS));
    CHECK(equal(n.company, (int64_t[]){1, 1, 1, 1, 0}, DASH_CATEGORIES));
    CHECK(dashboard_read(&db, "b", &n));
    CHECK(equal(n.company, (int64_t[]){0, 0, 0, 0, 1}, DASH_CATEGORIES));
    CHECK(dashboard_read(&db, "absent", &n) && equal(n.company, empty, DASH_CATEGORIES));
    CHECK(n.references == 0 && n.shown == 0);
    CHECK(store_write(&db, ACTIVATE, "a", "ref", "", "", ""));
    CHECK(store_write(&db, PURCHASE, "a", "next", "part", "1", "9"));
    CHECK(dashboard_read(&db, "a", &n) && n.shown == DASH_PREVIEW_LIMIT && n.references == 6);
    CHECK(!strcmp(n.recent[0].reference, "next") && !strcmp(n.recent[0].order_ref, "next"));
    CHECK(!strcmp(n.recent[1].reference, "ref") && n.recent[1].events == 2 &&
          !strcmp(n.recent[1].action, "ACTIVATE"));
    CHECK(!strcmp(n.recent[2].reference, "billed") && !strcmp(n.recent[2].order_ref, "order"));
    CHECK(!strcmp(n.recent[3].reference, "received") && !strcmp(n.recent[3].order_ref, "order"));
    CHECK(store_write(&db, CONTRACT, "b", "ref", "different company", "", "0"));
    CHECK(dashboard_read(&db, "b", &n) && n.references == 3 && n.shown == 3);
    CHECK(!strcmp(n.recent[0].reference, "ref") && n.recent[0].events == 1 &&
          !n.recent[0].order_ref[0]);
    Store other;
    CHECK(store_open(&other, ":memory:"));
    CHECK(dashboard_read(&other, "a", &n) && n.shown == 0 && equal(n.workspace, empty, DASH_KPIS));
    store_close(&other);
    CHECK(dashboard_read(&db, "a", &n));
    DashboardCounts before = n;
    CHECK(sqlite3_exec(db.db, "DROP TABLE event", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(!dashboard_read(&db, "a", &n) && db.error[0]);
    CHECK(equal(n.workspace, before.workspace, DASH_KPIS));
    CHECK(n.shown == before.shown && !strcmp(n.recent[0].reference, before.recent[0].reference));
    store_close(&db);
    puts("dashboard: workspace and company isolation, five grouped references, order links, query "
         "failure");
    return 0;
}
