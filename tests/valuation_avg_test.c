#include "purchase.h"
#include "hash.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(x)) {                                                                                \
            fprintf(stderr, "valuation_avg:%d %s (%s)\n", __LINE__, #x, s.error);                  \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
static int64_t scalar(sqlite3 *db, const char *query) {
    sqlite3_stmt *p = NULL;
    int64_t v = -1;
    if (sqlite3_prepare_v2(db, query, -1, &p, NULL) == SQLITE_OK && sqlite3_step(p) == SQLITE_ROW)
        v = sqlite3_column_int64(p, 0);
    sqlite3_finalize(p);
    return v;
}
int main(void) {
    Store s;
    int checks = 0;
    CHECK(store_open(&s, ":memory:"));
    CHECK(store_write(&s, COMPANY, "A", "Valuation", "", "", ""));
    CHECK(store_write(&s, COMPANY, "B", "Isolation", "", "", ""));
    PurchaseLine first = {1, "ITEM", "Item", 1, 100, "zero"};
    PurchaseLine second = {1, "ITEM", "Item", 1, 101, "zero"};
    PurchaseLine third = {1, "ITEM", "Item", 1, 104, "zero"};
    PurchaseDocumentLine r = {1, 1, 1, 0};
    CHECK(purchase_order(&s, "A", "PO1", "First", "2026-11-30", &first, 1));
    CHECK(purchase_order(&s, "A", "PO2", "Second", "2026-11-30", &second, 1));
    CHECK(purchase_order(&s, "A", "PO3", "Third", "2026-11-30", &third, 1));
    CHECK(purchase_receive(&s, "A", "R1", "PO1", "2026-11-30", &r, 1));
    CHECK(purchase_receive(&s, "A", "R2", "PO2", "2026-11-30", &r, 1));
    CHECK(scalar(s.db, "SELECT average_halalas FROM inventory WHERE company='A' AND item='ITEM'") ==
          101);
    CHECK(purchase_receive(&s, "A", "R3", "PO3", "2026-11-30", &r, 1));
    CHECK(scalar(s.db, "SELECT qty FROM inventory WHERE company='A' AND item='ITEM'") == 3);
    CHECK(scalar(s.db, "SELECT average_halalas FROM inventory WHERE company='A' AND item='ITEM'") ==
          102);
    CHECK(scalar(s.db, "SELECT average_halalas FROM stock_ledger WHERE receipt='R1'") == 100);
    CHECK(scalar(s.db, "SELECT average_halalas FROM stock_ledger WHERE receipt='R2'") == 101);
    CHECK(scalar(s.db, "SELECT average_halalas FROM stock_ledger WHERE receipt='R3'") == 102);
    CHECK(scalar(s.db, "SELECT rounding_halalas FROM stock_ledger WHERE receipt='R2'") == 1);
    CHECK(scalar(s.db, "SELECT sum(CASE WHEN debit='INVENTORY' THEN amount WHEN credit='INVENTORY' "
                       "THEN -amount ELSE 0 END) FROM journal WHERE company='A'") == 306);
    CHECK(scalar(s.db, "SELECT sum(CASE WHEN debit='VALUATION_ROUNDING' THEN amount WHEN "
                       "credit='VALUATION_ROUNDING' THEN -amount ELSE 0 END) FROM journal WHERE "
                       "company='A'") == -1);
    PurchaseLine other = {1, "ITEM", "Other company", 2, 999, "zero"};
    CHECK(purchase_order(&s, "B", "PO1", "Other", "2026-11-30", &other, 1));
    CHECK(purchase_receive(&s, "B", "R1", "PO1", "2026-11-30", &r, 1));
    CHECK(scalar(s.db, "SELECT average_halalas FROM inventory WHERE company='B' AND item='ITEM'") ==
          999);
    ExportReceipt csv = {0}, json = {0};
    CHECK(purchase_valuation(&s, "A", &csv, &json));
    CHECK(strstr(csv.data, "\"A\",\"ITEM\",3,102,306,avg\n") != NULL);
    CHECK(strstr(json.data, "\"total_halalas\":\"306\"") != NULL);
    char digest[65];
    CHECK(hash_sha256(csv.data, csv.length, digest) && !strcmp(digest, csv.sha256));
    CHECK(hash_sha256(json.data, json.length, digest) && !strcmp(digest, json.sha256));
    char original = csv.data[0];
    csv.data[0] = 'X';
    CHECK(hash_sha256(csv.data, csv.length, digest) && strcmp(digest, csv.sha256) != 0);
    csv.data[0] = original;
    export_free(&csv);
    export_free(&json);
    CHECK(purchase_reconciliation(&s, "A", "PO3", &csv, &json));
    CHECK(strstr(json.data, "\"received_not_invoiced_halalas\":\"104\"") != NULL);
    export_free(&csv);
    export_free(&json);
    /* One receipt-item average: prices 0,1,0 => round(1/3)=0, not per-line avg1. */
    PurchaseLine rounding[] = {{1, "ROUND", "Round one", 1, 0, "zero"},
                               {2, "ROUND", "Round two", 1, 1, "zero"},
                               {3, "ROUND", "Round three", 1, 0, "zero"}};
    PurchaseDocumentLine reversed[] = {{3, 3, 1, 0}, {2, 2, 1, 0}, {1, 1, 1, 0}};
    PurchaseDocumentLine ordered[] = {{1, 1, 1, 0}, {2, 2, 1, 0}, {3, 3, 1, 0}};
    CHECK(purchase_order(&s, "A", "ROUND-PO", "Rounding order", "2026-11-30", rounding, 3));
    CHECK(purchase_order(&s, "B", "ROUND-PO", "Rounding order", "2026-11-30", rounding, 3));
    CHECK(purchase_receive(&s, "A", "ROUND-R", "ROUND-PO", "2026-11-30", reversed, 3));
    CHECK(purchase_receive(&s, "B", "ROUND-R", "ROUND-PO", "2026-11-30", ordered, 3));
    CHECK(scalar(s.db,
                 "SELECT average_halalas FROM inventory WHERE company='A' AND item='ROUND'") == 0);
    CHECK(scalar(s.db,
                 "SELECT average_halalas FROM inventory WHERE company='B' AND item='ROUND'") == 0);
    CHECK(scalar(s.db, "SELECT rounding_halalas FROM stock_ledger WHERE company='A' AND "
                       "receipt='ROUND-R' AND line_no=2") == -1);
    /* Zero prices and maximal quantity exercise division without floating point. */
    PurchaseLine huge = {1, "HUGE", "Maximum quantity", INT64_MAX, 0, "zero"};
    PurchaseDocumentLine maxr = {1, 1, INT64_MAX, 0};
    CHECK(purchase_order(&s, "A", "MAX", "Maximum", "2026-11-30", &huge, 1));
    CHECK(purchase_receive(&s, "A", "MAX-R", "MAX", "2026-11-30", &maxr, 1));
    CHECK(scalar(s.db, "SELECT qty FROM inventory WHERE company='A' AND item='HUGE'") == INT64_MAX);
    huge.qty = 1;
    CHECK(purchase_order(&s, "A", "MAX2", "Overflow receipt", "2026-11-30", &huge, 1));
    CHECK(!purchase_receive(&s, "A", "MAX2-R", "MAX2", "2026-11-30", &r, 1));
    CHECK(strstr(s.error, "VALUATION_OVERFLOW") != NULL);
    CHECK(scalar(s.db, "SELECT count(*) FROM receipt WHERE ref='MAX2-R'") == 0);
    CHECK(sqlite3_exec(s.db, "UPDATE stock_ledger SET average_halalas=0", NULL, NULL, NULL) !=
          SQLITE_OK);
    CHECK(sqlite3_exec(s.db, "DELETE FROM stock_ledger", NULL, NULL, NULL) != SQLITE_OK);
    CHECK(purchase_validate_valuation(&s));
    CHECK(sqlite3_exec(s.db,
                       "DROP TRIGGER stock_ledger_update;UPDATE stock_ledger SET "
                       "average_halalas=999 WHERE receipt='R2';CREATE TRIGGER stock_ledger_update "
                       "BEFORE UPDATE ON stock_ledger BEGIN SELECT RAISE(ABORT,'POSTED');END;",
                       NULL, NULL, NULL) == SQLITE_OK);
    CHECK(!purchase_validate_valuation(&s));
    store_close(&s);
    printf("valuation_avg_test: %d checks; receipt half-up, company isolation, ledger averages, "
           "CSV/JSON SHA-256, overflow rollback\n",
           checks);
    return 0;
}
