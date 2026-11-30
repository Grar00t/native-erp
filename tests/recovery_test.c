#include "recovery.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "Recovery check %d failed at line %d: %s\n", checks, __LINE__, #expr); \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

static int exec(sqlite3 *db, const char *sql) {
    return sqlite3_exec(db, sql, NULL, NULL, NULL) == SQLITE_OK;
}
static int absent(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f)
        fclose(f);
    return !f;
}
static int text_is(sqlite3 *db, const char *sql, const char *text) {
    sqlite3_stmt *s = NULL;
    int ok = sqlite3_prepare_v2(db, sql, -1, &s, NULL) == SQLITE_OK &&
             sqlite3_step(s) == SQLITE_ROW && sqlite3_column_text(s, 0) &&
             !strcmp((const char *)sqlite3_column_text(s, 0), text);
    sqlite3_finalize(s);
    return ok;
}

int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    const char *names[] = {"live.db",  "backup.sqlite3", "restored.db", "bad.db",
                           "fresh.db", "fresh.db-wal",   "نسخة.sqlite3"};
    char paths[7][1024];
    for (int i = 0; i < 7; ++i) {
        int n = snprintf(paths[i], sizeof paths[i], "%s/%s", argv[1], names[i]);
        if (n < 0 || (size_t)n >= sizeof paths[i])
            return 2;
    }
    const char *live = paths[0], *backup = paths[1], *restored = paths[2], *bad = paths[3],
               *fresh = paths[4], *sidecar = paths[5], *arabic = paths[6];
    int checks = 0;
    Store source, work;
    RecoveryCounts counts = {0};
    CHECK(recovery_verify(live, NULL) == REC_SOURCE && absent(live));
    CHECK(!store_open_existing(&work, live) && absent(live));
    CHECK(store_open(&source, live));
    CHECK(text_is(source.db, "PRAGMA journal_mode=WAL", "wal"));
    CHECK(exec(source.db, "PRAGMA wal_autocheckpoint=0"));
    CHECK(store_write(&source, COMPANY, "A", "شركة", "", "", ""));
    CHECK(store_write(&source, CONTRACT, "A", "C1", "صيانة", "", "275"));
    CHECK(store_write(&source, PURCHASE, "A", "PO-4", "أقلام", "4", "125"));
    CHECK(store_write(&source, RECEIVE, "A", "GR-3", "PO-4", "3", ""));
    CHECK(store_write(&source, INVOICE, "A", "INV-2", "PO-4", "2", "125"));
    CHECK(store_write(&source, JOURNAL, "A", "J-1", "100", "200", "250"));
    CHECK(exec(source.db, "BEGIN IMMEDIATE; INSERT INTO company VALUES ('X','uncommitted')"));
    CHECK(recovery_copy(live, backup, &counts) == REC_OK);
    CHECK(counts.companies == 1 && counts.contracts == 1 && counts.orders == 1 &&
          counts.receipts == 1 && counts.invoices == 1 && counts.entries == 2 &&
          counts.events == 6);
    CHECK(exec(source.db, "ROLLBACK"));
    CHECK(store_write(&source, COMPANY, "B", "after snapshot", "", "", ""));
    CHECK(recovery_verify(backup, &counts) == REC_OK && counts.companies == 1);
    CHECK(recovery_copy(backup, backup, NULL) == REC_EXISTS);
    CHECK(recovery_copy(live, backup, NULL) == REC_EXISTS);
    CHECK(recovery_copy(backup, live, NULL) == REC_EXISTS);
    CHECK(recovery_copy(backup, restored, &counts) == REC_OK && counts.events == 6);
    CHECK(store_open_existing(&work, restored));
    CHECK(text_is(work.db, "PRAGMA journal_mode", "delete"));
    CHECK(text_is(work.db, "SELECT title FROM contract", "صيانة"));
    CHECK(text_is(work.db, "SELECT amount FROM journal WHERE ref='J-1'", "250"));
    CHECK(text_is(work.db, "SELECT amount FROM journal WHERE debit='INVENTORY' AND credit='GRNI'",
                  "375"));
    CHECK(text_is(work.db, "SELECT po FROM receipt", "PO-4"));
    CHECK(text_is(work.db, "SELECT po FROM invoice", "PO-4"));
    CHECK(!store_write(&work, INVOICE, "A", "over", "PO-4", "2", "125") &&
          strstr(work.error, "MATCH_FAILED"));
    CHECK(store_write(&work, INVOICE, "A", "INV-1", "PO-4", "1", "125"));
    CHECK(!store_write(&work, INVOICE, "A", "over", "PO-4", "1", "125"));
    CHECK(recovery_verify(restored, &counts) == REC_OK && counts.invoices == 2 &&
          counts.events == 7);
    CHECK(recovery_verify(live, &counts) == REC_OK && counts.invoices == 1 &&
          counts.companies == 2);
    CHECK(recovery_verify(backup, &counts) == REC_OK && counts.events == 6 && counts.invoices == 1);
    CHECK(recovery_copy(backup, arabic, &counts) == REC_OK &&
          recovery_verify(arabic, NULL) == REC_OK);
    FILE *f = fopen(sidecar, "wb");
    CHECK(f && fclose(f) == 0);
    CHECK(recovery_copy(backup, fresh, NULL) == REC_EXISTS && absent(fresh));
    CHECK(recovery_copy(backup, sidecar, NULL) == REC_DESTINATION);
    CHECK(remove(sidecar) == 0);
    sqlite3 *foreign = NULL;
    CHECK(sqlite3_open(bad, &foreign) == SQLITE_OK && exec(foreign, "CREATE TABLE spare(x)"));
    CHECK(sqlite3_close(foreign) == SQLITE_OK);
    CHECK(recovery_verify(bad, NULL) == REC_FORMAT);
    CHECK(recovery_copy(bad, fresh, NULL) == REC_FORMAT && absent(fresh));
    CHECK(exec(work.db, "UPDATE invoice SET price=126"));
    CHECK(recovery_verify(restored, NULL) == REC_MATCH);
    CHECK(recovery_copy(restored, fresh, NULL) == REC_MATCH && absent(fresh));
    CHECK(exec(work.db, "UPDATE invoice SET price=125; UPDATE receipt SET qty=5"));
    CHECK(recovery_verify(restored, NULL) == REC_MATCH);
    CHECK(exec(work.db, "UPDATE receipt SET qty=3; UPDATE invoice SET qty=4"));
    CHECK(recovery_verify(restored, NULL) == REC_MATCH);
    CHECK(exec(work.db, "PRAGMA foreign_keys=OFF; UPDATE receipt SET po='missing'"));
    CHECK(recovery_verify(restored, NULL) == REC_RELATIONS);
    CHECK(exec(work.db, "DROP TRIGGER receipt_limit"));
    CHECK(recovery_verify(restored, NULL) == REC_FORMAT);
    CHECK(recovery_copy(restored, fresh, NULL) == REC_FORMAT && absent(fresh));
    store_close(&work);
    store_close(&source);
    f = fopen(bad, "wb");
    CHECK(f && fwrite("truncated data", 1, 14, f) == 14 && fclose(f) == 0);
    CHECK(recovery_verify(bad, NULL) == REC_DAMAGED);
    CHECK(recovery_copy(bad, fresh, NULL) == REC_DAMAGED && absent(fresh));
    CHECK(recovery_verify(backup, &counts) == REC_OK && counts.events == 6);
    printf("PASS %d recovery checks\n", checks);
    return 0;
}
