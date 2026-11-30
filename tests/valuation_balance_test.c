#include "accounts.h"
#include "purchase.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "valuation_balance:%d %s (%s)\n", __LINE__, #expr, s.error);           \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

static int expect(sqlite3 *db, const char *company, const char *sql, int64_t expected) {
    sqlite3_stmt *stmt = NULL;
    int ok = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK &&
             sqlite3_bind_text(stmt, 1, company, -1, SQLITE_STATIC) == SQLITE_OK &&
             sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_type(stmt, 0) == SQLITE_INTEGER;
    if (ok && sqlite3_column_int64(stmt, 0) != expected) {
        fprintf(stderr, "%s: %s: expected %" PRId64 ", got %" PRId64 "\n", company, sql, expected,
                (int64_t)sqlite3_column_int64(stmt, 0));
        ok = 0;
    }
    sqlite3_finalize(stmt);
    return ok;
}

static int balances(Store *s, const char *company, int64_t total) {
    return expect(s->db, company,
                  "SELECT coalesce(sum(qty * average_halalas),0) FROM inventory WHERE company=?",
                  total) &&
           expect(s->db, company,
                  "SELECT coalesce(sum(debit_halalas-credit_halalas),0) FROM journal_lines WHERE "
                  "company=? AND coalesce(account_code,account_text)='INVENTORY'",
                  total);
}

int main(void) {
    Store s = {0};
    const char *date = "2026-01-10";
    PurchaseLine opening[] = {{1, "ITEM", "Item", 2, 100, "zero"},
                              {2, "OTHER", "Other item", 2, 35, "zero"}};
    PurchaseLine up = {1, "ITEM", "Item", 1, 102, "zero"};
    PurchaseLine down = {1, "ITEM", "Item", 4, 100, "zero"};
    PurchaseDocumentLine both[] = {{1, 1, 2, 0}, {2, 2, 2, 0}};
    PurchaseDocumentLine one = {1, 1, 1, 0};
    CHECK(store_open(&s, ":memory:"));
    CHECK(store_write(&s, COMPANY, "A", "Balance test", "", "", ""));
    CHECK(store_write(&s, COMPANY, "B", "Company scope test", "", "", ""));
    CHECK(purchase_order(&s, "A", "P1", "Opening", date, opening, 2));
    CHECK(purchase_order(&s, "A", "P2", "Round up", date, &up, 1));
    CHECK(purchase_order(&s, "A", "P3", "Round down", date, &down, 1));
    CHECK(purchase_receive(&s, "A", "R1", "P1", date, both, 2));
    CHECK(balances(&s, "A", 270));
    CHECK(expect(s.db, "A", "SELECT count(*) FROM journal WHERE company=?", 1));

    /* 302/3 rounds to 101. Fail after the GRNI posting and before the rounding entry. */
    CHECK(sqlite3_exec(s.db,
                       "CREATE TEMP TRIGGER stop_round BEFORE INSERT ON journal "
                       "WHEN NEW.ref LIKE 'ROUNDING:%' BEGIN SELECT RAISE(ABORT,'STOP_ROUND'); END",
                       NULL, NULL, NULL) == SQLITE_OK);
    CHECK(!purchase_receive(&s, "A", "R2", "P2", date, &one, 1));
    CHECK(strstr(s.error, "STOP_ROUND"));
    CHECK(balances(&s, "A", 270));
    CHECK(expect(s.db, "A", "SELECT count(*) FROM journal WHERE company=?", 1));
    CHECK(expect(s.db, "A", "SELECT count(*) FROM receipt WHERE company=? AND ref='R2'", 0));
    CHECK(expect(s.db, "A", "SELECT count(*) FROM receipt_lines WHERE company=? AND receipt='R2'", 0));
    CHECK(expect(s.db, "A", "SELECT count(*) FROM stock_ledger WHERE company=? AND receipt='R2'", 0));
    CHECK(expect(s.db, "A", "SELECT count(*) FROM event WHERE company=? AND ref='R2'", 0));
    CHECK(sqlite3_exec(s.db, "DROP TRIGGER stop_round", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(purchase_receive(&s, "A", "R2", "P2", date, &one, 1));
    CHECK(!purchase_receive(&s, "A", "R2", "P2", date, &one, 1));
    CHECK(balances(&s, "A", 373));
    CHECK(expect(s.db, "A",
                 "SELECT amount FROM journal WHERE company=? AND debit='INVENTORY' AND "
                 "credit='VALUATION_ROUNDING'", 1));

    /* 703/7 rounds to 100. The desktop entry point shares the same transaction. */
    CHECK(store_write(&s, RECEIVE, "A", "R3", "P3", "4", ""));
    CHECK(balances(&s, "A", 770));
    CHECK(expect(s.db, "A",
                 "SELECT amount FROM journal WHERE company=? AND debit='VALUATION_ROUNDING' AND "
                 "credit='INVENTORY'", 3));
    CHECK(expect(s.db, "A",
                 "SELECT sum(credit_halalas-debit_halalas) FROM journal_lines WHERE company=? "
                 "AND account_code='GRNI'", 772));
    CHECK(store_write(&s, PURCHASE, "B", "P1", "Company item", "1", "13"));
    CHECK(store_write(&s, RECEIVE, "B", "R1", "P1", "1", ""));
    CHECK(balances(&s, "B", 13) && balances(&s, "A", 770));

    /* A posted adjustment that has no stock movement cannot be hidden in rounding. */
    CHECK(accounts_post(&s, "A", "MANUAL", date, "INVENTORY", "GRNI", 7));
    CHECK(purchase_order(&s, "A", "P4", "After adjustment", date, &up, 1));
    CHECK(!purchase_receive(&s, "A", "R4", "P4", date, &one, 1));
    CHECK(!strcmp(s.error, "INVENTORY_BALANCE_MISMATCH"));
    CHECK(expect(s.db, "A", "SELECT count(*) FROM receipt WHERE company=? AND ref='R4'", 0));
    CHECK(accounts_post(&s, "A", "CORRECTION", date, "GRNI", "INVENTORY", 7));
    CHECK(purchase_receive(&s, "A", "R4", "P4", date, &one, 1));
    CHECK(balances(&s, "A", 870));

    PurchaseLine limit = {1, "LIMIT", "Overflow", 1, INT64_MAX, "zero"};
    CHECK(purchase_order(&s, "B", "LIMIT", "Overflow", date, &limit, 1));
    CHECK(!purchase_receive(&s, "B", "LIMIT-R", "LIMIT", date, &one, 1));
    CHECK(balances(&s, "B", 13));
    /* Gross debits and credits can each exceed int64 even when the net balance fits. */
    CHECK(store_write(&s, COMPANY, "C", "Gross turnover", "", "", ""));
    CHECK(accounts_post(&s, "C", "A1", date, "INVENTORY", "GRNI", INT64_MAX));
    CHECK(accounts_post(&s, "C", "Z1", date, "GRNI", "INVENTORY", INT64_MAX));
    CHECK(accounts_post(&s, "C", "A2", date, "INVENTORY", "GRNI", INT64_MAX));
    CHECK(accounts_post(&s, "C", "Z2", date, "GRNI", "INVENTORY", INT64_MAX));
    CHECK(purchase_order(&s, "C", "P", "Receipt after reversals", date, &up, 1));
    CHECK(purchase_receive(&s, "C", "R", "P", date, &one, 1));
    CHECK(expect(s.db, "C", "SELECT qty*average_halalas FROM inventory WHERE company=?", 102));
    CHECK(expect(s.db, "C", "SELECT amount FROM journal WHERE company=? AND ref LIKE 'RECEIPT:%'",
                 102));
    store_close(&s);
    puts("valuation_balance_test: carrying value = INVENTORY after each receipt; "
         "0, +1, -3 halalas; two companies, rollback, retry, opening mismatch and overflow");
    return 0;
}
