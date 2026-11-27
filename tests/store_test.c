#include "store.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        ++count;                                                                                   \
        if (!(x)) {                                                                                \
            fprintf(stderr, "FAIL line %d: %s (%s)\n", __LINE__, #x, s.error);                     \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
static int tally(void *ctx, int n, const char **v) {
    (void)n;
    (void)v;
    (*(int *)ctx)++;
    return 1;
}
int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    Store s;
    int count = 0, rows = 0;
    CHECK(store_open(&s, argv[1]));
    CHECK(store_companies(&s, tally, &rows) && rows == 0);
    CHECK(store_write(&s, COMPANY, "A", "شركة ألف", "", "", ""));
    CHECK(store_write(&s, COMPANY, "B", "Company B", "", "", ""));
    CHECK(!store_write(&s, COMPANY, "A", "Duplicate", "", "", ""));
    CHECK(store_write(&s, CONTRACT, "A", "C1", "صيانة شبكة", "", "12500"));
    CHECK(!store_write(&s, CLOSE_CONTRACT, "A", "C1", "", "", ""));
    CHECK(store_write(&s, ACTIVATE, "A", "C1", "", "", ""));
    CHECK(!store_write(&s, ACTIVATE, "A", "C1", "", "", ""));
    CHECK(store_write(&s, CLOSE_CONTRACT, "A", "C1", "", "", ""));
    CHECK(store_write(&s, PURCHASE, "A", "P1", "معدات", "10", "125"));
    CHECK(!store_write(&s, INVOICE, "A", "I0", "P1", "1", "125"));
    CHECK(!store_write(&s, RECEIVE, "B", "R1", "P1", "5", ""));
    CHECK(store_write(&s, RECEIVE, "A", "R1", "P1", "6", ""));
    CHECK(!store_write(&s, RECEIVE, "A", "R2", "P1", "5", ""));
    CHECK(!store_write(&s, INVOICE, "A", "I1", "P1", "6", "124"));
    CHECK(!store_write(&s, INVOICE, "A", "I1", "P1", "7", "125"));
    CHECK(store_write(&s, INVOICE, "A", "I1", "P1", "5", "125"));
    CHECK(!store_write(&s, INVOICE, "A", "I2", "P1", "2", "125"));
    CHECK(store_write(&s, INVOICE, "A", "I2", "P1", "1", "125"));
    CHECK(!store_write(&s, PURCHASE, "A", "bad", "bad", "9223372036854775807", "2"));
    CHECK(!store_write(&s, PURCHASE, "A", "bad", "bad", "-1", "100"));
    CHECK(!store_write(&s, CONTRACT, "A", "bad", "bad", "", "0.5"));
    CHECK(!store_write(&s, JOURNAL, "A", "J1", "100", "100", "900"));
    CHECK(store_write(&s, JOURNAL, "A", "J1", "100", "200", "900"));
    CHECK(sqlite3_exec(s.db, "UPDATE journal SET amount=1", NULL, NULL, NULL) != SQLITE_OK);
    CHECK(sqlite3_exec(s.db, "DELETE FROM event", NULL, NULL, NULL) != SQLITE_OK);
    rows = 0;
    CHECK(store_search(&s, "A", ALL, "شبكة", tally, &rows) && rows == 1);
    rows = 0;
    CHECK(store_search(&s, "B", ALL, "", tally, &rows) && rows == 0);
    rows = 0;
    CHECK(store_search(&s, "A", HISTORY, "", tally, &rows) && rows == 9);
    rows = 0;
    CHECK(store_search(&s, "A", ALL, "%' OR 1=1 --", tally, &rows) && rows == 0);
    CHECK(store_write(&s, CONTRACT, "B", "C1", "different company", "", "0"));
    rows = 0;
    CHECK(store_search(&s, "A", ALL, "different company", tally, &rows) && rows == 0);
    CHECK(sqlite3_exec(s.db,
                       "CREATE TRIGGER forced_failure BEFORE INSERT ON event BEGIN SELECT "
                       "RAISE(ABORT,'test');END",
                       NULL, NULL, NULL) == SQLITE_OK);
    CHECK(!store_write(&s, CONTRACT, "A", "Z", "ROLLBACK", "", "1"));
    rows = 0;
    CHECK(store_search(&s, "A", CONTRACTS, "ROLLBACK", tally, &rows) && rows == 0);
    store_close(&s);
    CHECK(store_open(&s, argv[1]));
    rows = 0;
    CHECK(store_search(&s, "A", ALL, "", tally, &rows) && rows == 6);
    store_close(&s);
    puts("store assertions passed");
    printf("assertions=%d\n", count);
    return 0;
}
