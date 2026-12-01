#include "purchase.h"
#include "accounts.h"
#include "recovery.h"
#include "store_migrate.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "fifo_test:%d: %s (%s)\n", __LINE__, #expr, s.error); return 1; \
} ++checks; } while (0)

static int receive(Store *s, const char *company, const char *po, const char *r,
                   const char *item, int64_t qty, int64_t unit) {
    PurchaseLine line = {1, item, item, qty, unit, "zero"};
    PurchaseDocumentLine receipt = {1, 1, qty, 0};
    return purchase_order(s, company, po, item, "2026-11-30", &line, 1) &&
           purchase_receive(s, company, r, po, "2026-11-30", &receipt, 1);
}

static int64_t number(Store *s, const char *query) {
    sqlite3_stmt *p = NULL;
    int64_t result = -1;
    if (sqlite3_prepare_v2(s->db, query, -1, &p, NULL) == SQLITE_OK &&
        sqlite3_step(p) == SQLITE_ROW && sqlite3_column_type(p, 0) == SQLITE_INTEGER)
        result = sqlite3_column_int64(p, 0);
    sqlite3_finalize(p);
    return result;
}

int main(int argc, char **argv) {
    Store s = {0}, other = {0}, previous = {0};
    int checks = 0;
    int64_t cost = -1;
    char path[1024], old_path[1024];
    if (argc != 2 || snprintf(path, sizeof path, "%s/fifo.sqlite3", argv[1]) >= (int)sizeof path ||
        snprintf(old_path, sizeof old_path, "%s/old.sqlite3", argv[1]) >= (int)sizeof old_path)
        return 1;
    CHECK(store_open(&s, path));
    CHECK(store_write(&s, COMPANY, "A", "A", "", "", ""));
    CHECK(store_write(&s, COMPANY, "B", "B", "", "", ""));
    CHECK(accounts_create(&s, "A", "USE", "صرف", "Usage", "expense"));
    CHECK(accounts_create(&s, "B", "USE", "صرف", "Usage", "expense"));
    CHECK(!purchase_set_cost_method(&s, "A", "X", "lifo"));
    CHECK(purchase_set_cost_method(&s, "A", "X", "fifo"));
    CHECK(receive(&s, "A", "P1", "Z", "X", 2, 100));
    CHECK(receive(&s, "A", "P2", "B", "X", 3, 120));
    CHECK(receive(&s, "A", "P3", "A", "X", 5, 140));
    CHECK(receive(&s, "B", "P1", "Z", "X", 3, 77));
    CHECK(!purchase_set_cost_method(&s, "A", "X", "avg"));
    CHECK(number(&s, "SELECT value_halalas FROM stock_positions WHERE company='A' AND item='X'") == 1260);
    CHECK(store_open_existing(&other, path));
    CHECK(purchase_issue(&s, "A", "I1", "X", "2026-11-30", "USE", 4, &cost));
    CHECK(cost == 440);
    int64_t balance = number(&s, "SELECT value_halalas FROM stock_positions WHERE company='A' AND item='X'");
    CHECK(balance == 820 && cost + balance == 1260);
    CHECK(number(&s, "SELECT qty FROM inventory WHERE company='A' AND item='X'") == 6);
    CHECK(number(&s, "SELECT sum(debit_halalas-credit_halalas) FROM journal_lines WHERE company='A' AND account_code='INVENTORY'") == balance);
    CHECK(number(&s, "SELECT remaining_qty FROM stock_open_layers WHERE company='A' ORDER BY id LIMIT 1") == 0);
    CHECK(number(&s, "SELECT remaining_qty FROM stock_open_layers WHERE company='A' ORDER BY id LIMIT 1 OFFSET 1") == 1);
    ExportReceipt csv = {0}, json = {0};
    CHECK(purchase_valuation(&s, "A", &csv, &json));
    CHECK(strstr(csv.data, "\"A\",\"X\",6,,820,fifo\n") && strstr(json.data, "\"cost_method\":\"fifo\""));
    CHECK(strstr(json.data, "\"total_halalas\":\"820\"") && strstr(json.data, "\"average_halalas\":null"));
    export_free(&csv);
    export_free(&json);
    CHECK(!purchase_issue(&other, "A", "I1", "X", "2026-11-30", "USE", 1, &cost));
    CHECK(!purchase_issue(&other, "A", "OVER", "X", "2026-11-30", "USE", 7, &cost));
    CHECK(cost == 440 && number(&s, "SELECT count(*) FROM stock_issue_layers") == 2);
    CHECK(sqlite3_exec(s.db, "CREATE TEMP TRIGGER fail_issue BEFORE INSERT ON journal WHEN NEW.credit='INVENTORY'"
                             " BEGIN SELECT RAISE(ABORT,'injected'); END", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(!purchase_issue(&s, "A", "I2", "X", "2026-11-30", "USE", 2, &cost));
    CHECK(number(&s, "SELECT count(*) FROM stock_issue_layers") == 2);
    CHECK(sqlite3_exec(s.db, "DROP TRIGGER fail_issue", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(receive(&s, "A", "P4", "N", "X", 1, 49));
    CHECK(purchase_issue(&other, "A", "I2", "X", "2026-11-30", "USE", 2, &cost) && cost == 260);
    CHECK(purchase_issue(&s, "A", "I3", "X", "2026-11-30", "USE", 5, &cost) && cost == 609);
    CHECK(number(&s, "SELECT value_halalas FROM stock_positions WHERE company='A' AND item='X'") == 0);
    CHECK(purchase_issue(&s, "B", "I1", "X", "2026-11-30", "USE", 2, &cost) && cost == 154);
    CHECK(receive(&s, "B", "P2", "R2", "X", 1, 80));
    CHECK(purchase_issue(&s, "B", "I2", "X", "2026-11-30", "USE", 2, &cost) && cost == 158);
    CHECK(sqlite3_exec(s.db, "UPDATE item_cost_methods SET cost_method='avg' WHERE item='X'", NULL, NULL, NULL) != SQLITE_OK);
    CHECK(purchase_set_cost_method(&s, "A", "FREE", "fifo"));
    CHECK(receive(&s, "A", "PF", "RF", "FREE", 5, 0));
    CHECK(purchase_issue(&s, "A", "IF", "FREE", "2026-11-30", "USE", 5, &cost) && cost == 0);
    CHECK(purchase_validate_valuation(&s));
    CHECK(recovery_verify(path, NULL) == REC_OK);
    store_close(&other);
    store_close(&s);
    CHECK(store_open_existing(&s, path));
    CHECK(purchase_validate_valuation(&s));
    store_close(&s);

    /* Construct the original v2 schema, then run both read-only recovery and the in-place upgrade. */
    CHECK(store_schema_reference_for_costing(&previous, 2, 0));
    sqlite3 *disk = NULL;
    CHECK(sqlite3_open(old_path, &disk) == SQLITE_OK);
    sqlite3_backup *b = sqlite3_backup_init(disk, "main", previous.db, "main");
    CHECK(b && sqlite3_backup_step(b, -1) == SQLITE_DONE);
    CHECK(sqlite3_backup_finish(b) == SQLITE_OK && sqlite3_close(disk) == SQLITE_OK);
    store_close(&previous);
    CHECK(recovery_verify(old_path, NULL) == REC_OK);
    CHECK(store_open_existing(&s, old_path));
    CHECK(store_write(&s, COMPANY, "OLD", "OLD", "", "", ""));
    CHECK(receive(&s, "OLD", "PRE", "REC", "X", 3, 22));
    /* Remove precisely the additive objects to obtain a populated pre-FIFO v2 snapshot. */
    CHECK(sqlite3_exec(s.db, "DROP VIEW stock_positions;DROP VIEW stock_open_layers;"
                    "DROP TABLE stock_issue_layers;DROP TABLE stock_issues;DROP TABLE item_cost_methods;"
                    "DROP INDEX stock_receipt_order", NULL, NULL, NULL) == SQLITE_OK);
    store_close(&s);
    CHECK(recovery_verify(old_path, NULL) == REC_OK);
    CHECK(store_open_existing(&s, old_path));
    CHECK(number(&s, "SELECT value_halalas FROM stock_positions WHERE company='OLD' AND cost_method='avg'") == 66);
    CHECK(store_has_costing(s.db) == 1 && number(&s, "PRAGMA user_version") == 2);
    store_close(&s);
    printf("fifo_test: %d checks; receipts=1260 issue=440 remaining=820 conservation=1260\n", checks);
    return 0;
}
