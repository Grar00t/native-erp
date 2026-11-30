#include "purchase.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(x)) {                                                                                \
            fprintf(stderr, "three_way_match:%d %s (%s)\n", __LINE__, #x, s.error);                \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
static int64_t scalar(sqlite3 *db, const char *query) {
    sqlite3_stmt *p = NULL;
    int64_t value = -1;
    if (sqlite3_prepare_v2(db, query, -1, &p, NULL) == SQLITE_OK && sqlite3_step(p) == SQLITE_ROW)
        value = sqlite3_column_int64(p, 0);
    sqlite3_finalize(p);
    return value;
}
int main(void) {
    Store s;
    int checks = 0;
    CHECK(store_open(&s, ":memory:"));
    CHECK(store_write(&s, COMPANY, "A", "Purchasing test", "", "", ""));
    CHECK(store_write(&s, COMPANY, "B", "Isolation test", "", "", ""));
    PurchaseLine lines[] = {{2, "SCREEN", "Screen", 4, 500, "standard"},
                            {1, "CABLE", "Cable", 5, 100, "zero"}};
    CHECK(purchase_order(&s, "A", "PO", "Two lines", "2026-11-30", lines, 2));
    CHECK(scalar(s.db, "SELECT count(*) FROM order_lines") == 2);
    CHECK(scalar(s.db, "SELECT price FROM po WHERE company='A' AND ref='PO'") == 100);
    PurchaseDocumentLine early = {1, 1, 1, 100};
    CHECK(!purchase_invoice(&s, "A", "EARLY", "PO", "2026-11-30", &early, 1));
    CHECK(!purchase_receive(&s, "B", "WRONG", "PO", "2026-11-30", &early, 1));
    PurchaseDocumentLine received[] = {{20, 2, 2, 0}, {10, 1, 3, 0}};
    CHECK(purchase_receive(&s, "A", "GR", "PO", "2026-11-30", received, 2));
    CHECK(scalar(s.db, "SELECT count(*) FROM stock_ledger") == 2);
    PurchaseDocumentLine over_receipt = {1, 1, 3, 0};
    CHECK(!purchase_receive(&s, "A", "OVER-R", "PO", "2026-11-30", &over_receipt, 1));
    CHECK(scalar(s.db, "SELECT count(*) FROM receipt") == 1);
    PurchaseDocumentLine over_invoice = {1, 2, 3, 500};
    CHECK(!purchase_invoice(&s, "A", "OVER-I", "PO", "2026-11-30", &over_invoice, 1));
    CHECK(strstr(s.error, "MATCH_FAILED") != NULL);
    PurchaseDocumentLine drift = {1, 1, 1, 101};
    CHECK(!purchase_invoice(&s, "A", "DRIFT", "PO", "2026-11-30", &drift, 1));
    CHECK(scalar(s.db, "SELECT count(*) FROM invoice") == 0);
    CHECK(!purchase_set_tolerance(&s, "A", -1));
    CHECK(purchase_set_tolerance(&s, "A", 1));
    CHECK(purchase_invoice(&s, "A", "ALLOWED", "PO", "2026-11-30", &drift, 1));
    CHECK(scalar(s.db, "SELECT tolerance_halalas FROM purchase_documents WHERE kind='INVOICE'") ==
          1);
    PurchaseDocumentLine last = {1, 1, 2, 100};
    CHECK(purchase_invoice(&s, "A", "LAST", "PO", "2026-11-30", &last, 1));
    CHECK(!purchase_invoice(&s, "A", "STALE", "PO", "2026-11-30", &early, 1));
    CHECK(scalar(s.db, "SELECT sum(qty) FROM invoice_lines WHERE order_line_no=1") == 3);
    CHECK(scalar(s.db, "SELECT count(*) FROM invoice") == 2);
    int64_t events = scalar(s.db, "SELECT count(*) FROM event"),
            movements = scalar(s.db, "SELECT count(*) FROM stock_ledger");
    PurchaseDocumentLine atomic[] = {{1, 1, 1, 0}, {2, 2, 3, 0}};
    CHECK(!purchase_receive(&s, "A", "ROLLBACK", "PO", "2026-11-30", atomic, 2));
    CHECK(scalar(s.db, "SELECT count(*) FROM receipt WHERE ref='ROLLBACK'") == 0);
    CHECK(scalar(s.db, "SELECT count(*) FROM stock_ledger") == movements);
    CHECK(scalar(s.db, "SELECT count(*) FROM event") == events);
    CHECK(sqlite3_exec(s.db, "UPDATE invoice_lines SET qty=qty+1", NULL, NULL, NULL) != SQLITE_OK);
    PurchaseLine overflow[] = {{1, "BIG", "Overflow", INT64_MAX, 2, "zero"}};
    CHECK(!purchase_order(&s, "A", "BIG", "Overflow", "2026-11-30", overflow, 1));
    PurchaseLine duplicate[] = {{1, "X", "X", 1, 1, "zero"}, {1, "Y", "Y", 1, 1, "zero"}};
    CHECK(!purchase_order(&s, "A", "DUP", "Duplicate", "2026-11-30", duplicate, 2));
    PurchaseDocumentLine repeat[] = {{1, 2, 1, 500}, {2, 2, 1, 500}};
    CHECK(!purchase_invoice(&s, "A", "DUP-I", "PO", "2026-11-30", repeat, 2));
    CHECK(sqlite3_exec(s.db, "BEGIN;INSERT INTO invoice VALUES('A','SQL','PO',1,500)", NULL, NULL,
                       NULL) == SQLITE_OK);
    CHECK(sqlite3_exec(s.db,
                       "INSERT INTO invoice_lines "
                       "VALUES('A','SQL',1,'PO',2,'Screen',1,502,'standard',502,75,2)",
                       NULL, NULL, NULL) != SQLITE_OK);
    CHECK(sqlite3_exec(s.db, "ROLLBACK", NULL, NULL, NULL) == SQLITE_OK);
    store_close(&s);
    printf("three_way_match_test: %d checks; multiline, partial receipt, over-bill, price drift, "
           "tolerance, atomic rollback\n",
           checks);
    return 0;
}
