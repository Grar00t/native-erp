#include "purchase.h"
#include "accounts.h"
#include "hash.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(x)) {                                                                                \
            fprintf(stderr, "price_variance:%d %s (%s)\n", __LINE__, #x, s.error);                 \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
static int64_t scalar(sqlite3 *db, const char *query) {
    sqlite3_stmt *p = NULL;
    int64_t value = INT64_MIN;
    if (sqlite3_prepare_v2(db, query, -1, &p, NULL) == SQLITE_OK && sqlite3_step(p) == SQLITE_ROW)
        value = sqlite3_column_int64(p, 0);
    sqlite3_finalize(p);
    return value;
}
int main(void) {
    Store s;
    int checks = 0;
    CHECK(store_open(&s, ":memory:"));
    CHECK(store_write(&s, COMPANY, "A", "Variance test", "", "", ""));
    PurchaseLine line = {1, "ITEM", "Item", 10, 100, "standard"};
    PurchaseDocumentLine receipt = {1, 1, 6, 0}, above = {1, 1, 2, 105}, below = {1, 1, 1, 95};
    CHECK(purchase_order(&s, "A", "PO", "Order", "2026-11-30", &line, 1));
    CHECK(purchase_receive(&s, "A", "GR", "PO", "2026-11-30", &receipt, 1));
    CHECK(purchase_set_tolerance(&s, "A", 5));
    CHECK(purchase_invoice(&s, "A", "UP", "PO", "2026-11-30", &above, 1));
    CHECK(purchase_invoice(&s, "A", "DOWN", "PO", "2026-11-30", &below, 1));
    CHECK(scalar(s.db, "SELECT variance_halalas FROM invoice_lines WHERE invoice='UP'") == 10);
    CHECK(scalar(s.db, "SELECT variance_halalas FROM invoice_lines WHERE invoice='DOWN'") == -5);
    CHECK(scalar(s.db, "SELECT tax_halalas FROM invoice_lines WHERE invoice='UP'") == 32);
    CHECK(scalar(s.db, "SELECT sum(CASE WHEN debit='PRICE_VARIANCE' THEN amount WHEN "
                       "credit='PRICE_VARIANCE' THEN -amount ELSE 0 END) FROM journal") == 5);
    CHECK(scalar(s.db, "SELECT sum(CASE WHEN debit='GRNI' THEN amount WHEN credit='GRNI' THEN "
                       "-amount ELSE 0 END) FROM journal") == -300);
    CHECK(scalar(s.db, "SELECT sum(CASE WHEN credit='AP' THEN amount WHEN debit='AP' THEN -amount "
                       "ELSE 0 END) FROM journal") == 351);
    CHECK(scalar(s.db,
                 "SELECT sum(CASE WHEN debit='VAT_INPUT' THEN amount ELSE 0 END) FROM journal") ==
          46);
    ExportReceipt csv = {0}, json = {0};
    CHECK(purchase_reconciliation(&s, "A", "PO", &csv, &json));
    CHECK(strstr(json.data, "\"received_not_invoiced_halalas\":\"300\"") != NULL);
    CHECK(strstr(json.data, "\"variance_halalas\":\"5\"") != NULL);
    char digest[65];
    CHECK(hash_sha256(csv.data, csv.length, digest) && !strcmp(digest, csv.sha256));
    CHECK(hash_sha256(json.data, json.length, digest) && !strcmp(digest, json.sha256));
    export_free(&csv);
    export_free(&json);
    CHECK(purchase_set_tolerance(&s, "A", 0));
    CHECK(scalar(s.db, "SELECT count(*) FROM purchase_documents WHERE kind='INVOICE' AND "
                       "tolerance_halalas=5") == 2);
    PurchaseDocumentLine excessive = {1, 1, 1, 106};
    CHECK(!purchase_invoice(&s, "A", "BLOCK", "PO", "2026-11-30", &excessive, 1));
    CHECK(scalar(s.db, "SELECT count(*) FROM invoice") == 2);
    CHECK(accounts_report(&s, "A", "2026-11-30", ACCOUNT_TRIAL_BALANCE, ACCOUNT_JSON, &json));
    CHECK(json.length > 0 && strlen(json.sha256) == 64);
    export_free(&json);
    store_close(&s);
    printf(
        "price_variance_test: %d checks; signed variance, GRNI, input VAT, exact export digests\n",
        checks);
    return 0;
}
