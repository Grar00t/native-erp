#include "store_migrate.h"
#include "recovery.h"
#include "audit.h"
#include "accounts.h"
#include "purchase.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(x)) {                                                                                \
            fprintf(stderr, "migration check %d line %d: %s\n", checks, __LINE__, #x);             \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
static int exec(sqlite3 *db, const char *q) {
    return sqlite3_exec(db, q, NULL, NULL, NULL) == SQLITE_OK;
}
static int64_t number(sqlite3 *db, const char *q) {
    sqlite3_stmt *p = NULL;
    int64_t n = -1;
    if (sqlite3_prepare_v2(db, q, -1, &p, NULL) == SQLITE_OK && sqlite3_step(p) == SQLITE_ROW)
        n = sqlite3_column_int64(p, 0);
    sqlite3_finalize(p);
    return n;
}
static int same(const RecoveryCounts *a, const RecoveryCounts *b) {
    return a->companies == b->companies && a->contracts == b->contracts && a->orders == b->orders &&
           a->receipts == b->receipts && a->invoices == b->invoices && a->entries == b->entries &&
           a->events == b->events;
}
static int fixture(const char *path) {
    sqlite3 *db = NULL;
    int ok = sqlite3_open(path, &db) == SQLITE_OK && store_schema_v1(db) &&
             exec(db, "PRAGMA foreign_keys=ON;BEGIN;"
                      "INSERT INTO company VALUES('MIGRATION-TEST','شركة الترحيل');"
                      "INSERT INTO contract VALUES('MIGRATION-TEST','C','Contract',1200,'ACTIVE');"
                      "INSERT INTO po VALUES('MIGRATION-TEST','P','Legacy item',10,125);"
                      "INSERT INTO receipt VALUES('MIGRATION-TEST','R1','P',4);"
                      "INSERT INTO receipt VALUES('MIGRATION-TEST','R2','P',2);"
                      "INSERT INTO invoice VALUES('MIGRATION-TEST','I','P',3,125);"
                      "INSERT INTO journal VALUES('MIGRATION-TEST','J','100','200',375);"
                      "INSERT INTO event(company,ref,action,stamp) VALUES"
                      "('MIGRATION-TEST','MIGRATION-TEST','COMPANY','2026-01-01T10:00:00Z'),"
                      "('MIGRATION-TEST','P','PURCHASE','2026-01-02T10:00:00Z'),"
                      "('MIGRATION-TEST','R1','RECEIVE','2026-01-03T10:00:00Z'),"
                      "('MIGRATION-TEST','R2','RECEIVE','2026-01-04T10:00:00Z'),"
                      "('MIGRATION-TEST','I','INVOICE','2026-01-05T10:00:00Z'),"
                      "('MIGRATION-TEST','J','JOURNAL','2026-01-06T10:00:00Z');COMMIT;");
    sqlite3_close(db);
    return ok;
}
static int deny_lines(void *ctx, int op, const char *a, const char *b, const char *c,
                      const char *d) {
    (void)ctx;
    (void)b;
    (void)c;
    (void)d;
    return op == SQLITE_CREATE_TABLE && a && !strcmp(a, "order_lines") ? SQLITE_DENY : SQLITE_OK;
}
int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    char old[2048], restored[2048], failed[2048], backup[2048];
    snprintf(old, sizeof old, "%s/v1.db", argv[1]);
    snprintf(restored, sizeof restored, "%s/restored.db", argv[1]);
    snprintf(failed, sizeof failed, "%s/fail.db", argv[1]);
    RecoveryCounts before = {0}, after = {0};
    Store s = {0};
    CHECK(fixture(old));
    CHECK(recovery_verify(old, &before) == REC_OK);
    CHECK(before.companies == 1 && before.orders == 1 && before.receipts == 2 &&
          before.invoices == 1 && before.entries == 1 && before.events == 6);
    CHECK(store_open_existing(&s, old));
    snprintf(backup, sizeof backup, "%s", s.backup_path);
    CHECK(*backup);
    CHECK(number(s.db, "PRAGMA user_version") == 2);
    CHECK(number(s.db, "PRAGMA application_id") == 1313165904);
    CHECK(number(s.db, "SELECT count(*) FROM order_lines WHERE line_no=1 AND qty=10 AND "
                       "unit_price_halalas=125") == 1);
    CHECK(number(s.db, "SELECT count(*) FROM receipt_lines WHERE line_no=1") == 2);
    CHECK(number(s.db, "SELECT count(*) FROM invoice_lines WHERE line_no=1 AND net_halalas=375 AND "
                       "tax_halalas=0") == 1);
    CHECK(number(s.db, "SELECT count(*) FROM journal_lines WHERE account_code IS NULL") == 2);
    CHECK(number(s.db, "SELECT free_text_override FROM journal_meta") == 1);
    CHECK(number(s.db, "SELECT qty FROM inventory") == 6 &&
          number(s.db, "SELECT average_halalas FROM inventory") == 125);
    CHECK(number(s.db, "SELECT count(*) FROM stock_ledger") == 2);
    int64_t bad = 0;
    CHECK(audit_verify(&s, &bad));
    CHECK(recovery_verify(backup, &after) == REC_OK && same(&before, &after));
    CHECK(recovery_verify(old, &after) == REC_OK && same(&before, &after));
    CHECK(exec(s.db, "UPDATE company_settings SET lock_date='2026-01-01'"));
    store_close(&s);
    CHECK(store_open_existing(&s, old) && !*s.backup_path);
    CHECK(number(s.db, "SELECT count(*) FROM order_lines") == 1 &&
          number(s.db, "SELECT count(*) FROM event") == 6);
    CHECK(recovery_copy(old, restored, &after) == REC_OK && same(&before, &after));
    store_close(&s);
    CHECK(store_open_existing(&s, restored));
    CHECK(number(s.db, "SELECT count(*) FROM companies WHERE lock_date='2026-01-01'") == 1);
    CHECK(audit_verify(&s, &bad));
    store_close(&s);
    CHECK(store_open_existing(&s, restored));
    PurchaseDocumentLine next = {1, 1, 1, 0};
    CHECK(!purchase_receive(&s, "MIGRATION-TEST", "R3", "P", "2026-01-07", &next, 1));
    CHECK(!strcmp(s.error, "INVENTORY_BALANCE_MISMATCH"));
    CHECK(number(s.db, "SELECT count(*) FROM receipt") == before.receipts);
    CHECK(number(s.db, "SELECT count(*) FROM journal") == before.entries);
    CHECK(accounts_post(&s, "MIGRATION-TEST", "OPENING", "2026-01-07", "INVENTORY", "GRNI", 750));
    CHECK(purchase_receive(&s, "MIGRATION-TEST", "R3", "P", "2026-01-07", &next, 1));
    CHECK(number(s.db, "SELECT sum(qty*average_halalas) FROM inventory") == 875);
    CHECK(number(s.db, "SELECT sum(debit_halalas-credit_halalas) FROM journal_lines "
                       "WHERE account_code='INVENTORY'") == 875);
    store_close(&s);
    CHECK(fixture(failed));
    CHECK(sqlite3_open(failed, &s.db) == SQLITE_OK);
    CHECK(sqlite3_set_authorizer(s.db, deny_lines, NULL) == SQLITE_OK);
    CHECK(!store_prepare_schema(&s, failed, 0));
    CHECK(*s.backup_path && recovery_verify(s.backup_path, NULL) == REC_OK);
    CHECK(sqlite3_set_authorizer(s.db, NULL, NULL) == SQLITE_OK);
    CHECK(number(s.db, "PRAGMA user_version") == 1);
    CHECK(number(s.db, "SELECT count(*) FROM sqlite_master WHERE name='order_lines'") == 0);
    store_close(&s);
    CHECK(recovery_verify(failed, &after) == REC_OK && same(&before, &after));
    CHECK(store_open_existing(&s, failed));
    CHECK(number(s.db, "PRAGMA user_version") == 2);
    store_close(&s);
    printf("PASS %d migration checks: v1 backup, v2 counts, idempotence, recovery, rollback\n",
           checks);
    return 0;
}
