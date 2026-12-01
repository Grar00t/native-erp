#include "accounts.h"
#include "hash.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "trial_balance_test:%d: %s (%s)\n", __LINE__, #expr, s.error);         \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
static int exec(sqlite3 *db, const char *q) {
    return sqlite3_exec(db, q, NULL, NULL, NULL) == SQLITE_OK;
}
static int64_t scalar(sqlite3 *db, const char *q) {
    sqlite3_stmt *p = NULL;
    int64_t v = -1;
    if (sqlite3_prepare_v2(db, q, -1, &p, NULL) == SQLITE_OK && sqlite3_step(p) == SQLITE_ROW)
        v = sqlite3_column_int64(p, 0);
    sqlite3_finalize(p);
    return v;
}
static int digest_valid(const ExportReceipt *e) {
    char actual[65];
    return e->data && e->length == strlen(e->data) && e->length > 0 &&
           hash_sha256(e->data, e->length, actual) && !strcmp(actual, e->sha256);
}
static int save(const char *dir, const char *name, const ExportReceipt *e) {
    char path[1024];
    int n = snprintf(path, sizeof path, "%s/%s", dir, name);
    if (n < 0 || (size_t)n >= sizeof path)
        return 0;
    FILE *f = fopen(path, "wb");
    if (!f)
        return 0;
    int ok = fwrite(e->data, 1, e->length, f) == e->length;
    if (fclose(f) != 0)
        ok = 0;
    if (!ok)
        return 0;
    f = fopen(path, "rb");
    if (!f)
        return 0;
    char *readback = malloc(e->length + 1);
    if (!readback) {
        fclose(f);
        return 0;
    }
    ok = fread(readback, 1, e->length, f) == e->length && fgetc(f) == EOF;
    if (fclose(f) != 0)
        ok = 0;
    char digest[65];
    ok = ok && !memcmp(readback, e->data, e->length) && hash_sha256(readback, e->length, digest) &&
         !strcmp(digest, e->sha256);
    free(readback);
    return ok;
}
int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    Store s;
    int checks = 0;
    ExportReceipt result = {0}, again = {0};
    CHECK(store_open(&s, ":memory:"));
    CHECK(store_write(&s, COMPANY, "A", "شركة الاختبار", "", "", ""));
    CHECK(store_write(&s, COMPANY, "B", "Company B", "", "", ""));
    const char *codes[] = {"CASH", "LOAN", "CAPITAL", "SALES", "RENT"};
    const char *types[] = {"asset", "liability", "equity", "revenue", "expense"};
    for (int i = 0; i < 5; ++i) {
        CHECK(accounts_create(&s, "A", codes[i], "حساب", i == 0 ? "Cash,\"base\"\nline" : codes[i],
                              types[i]));
        CHECK(accounts_create(&s, "B", codes[i], "حساب", codes[i], types[i]));
    }
    CHECK(!accounts_create(&s, "A", "WRONG", "", "Bad", "unknown"));
    CHECK(!accounts_post(&s, "A", "BAD", "2026-01-01", "MISSING", "CAPITAL", 100));
    CHECK(scalar(s.db, "SELECT count(*) FROM journal WHERE ref='BAD'") == 0);
    CHECK(!accounts_post(&s, "A", "BAD", "2026-01-01", "CASH", "CASH", 100));
    CHECK(!accounts_post(&s, "A", "BAD", "2026-01-01", "CASH", "CAPITAL", 0));
    CHECK(accounts_post(&s, "A", "J1", "2026-01-01", "CASH", "CAPITAL", 10000));
    CHECK(accounts_post(&s, "A", "J2", "2026-01-02", "CASH", "SALES", 2500));
    CHECK(accounts_post(&s, "A", "J3", "2026-01-03", "RENT", "CASH", 750));
    CHECK(accounts_post(&s, "A", "J4", "2026-01-04", "CASH", "LOAN", 4000));
    CHECK(accounts_post(&s, "B", "J1", "2026-01-01", "CASH", "CAPITAL", 9999));
    CHECK(scalar(s.db, "SELECT count(*) FROM journal_lines WHERE company='A'") == 8);
    CHECK(scalar(s.db, "SELECT sum(free_text_override) FROM journal_meta WHERE company='A'") == 0);
    CHECK(!exec(
        s.db,
        "UPDATE journal_lines SET debit_halalas=1 WHERE company='A' AND ref='J1' AND line_no=1"));
    CHECK(!exec(s.db, "DELETE FROM journal_lines WHERE company='A' AND ref='J1'"));
    CHECK(!exec(
        s.db,
        "INSERT INTO journal_lines(company,ref,line_no,account_code,debit_halalas,credit_halalas) "
        "VALUES('A','J1',3,'CASH',1,0)"));
    CHECK(!exec(
        s.db, "UPDATE journal_meta SET posting_date='2026-02-01' WHERE company='A' AND ref='J1'"));
    CHECK(!exec(s.db, "UPDATE accounts SET type='asset' WHERE company='A' AND code='SALES'"));
    for (int kind = ACCOUNT_TRIAL_BALANCE; kind <= ACCOUNT_BALANCE_SHEET; ++kind) {
        for (int format = ACCOUNT_CSV; format <= ACCOUNT_JSON; ++format) {
            CHECK(accounts_report(&s, "A", "2026-01-31", (AccountsReport)kind,
                                  (AccountsFormat)format, &result));
            CHECK(digest_valid(&result));
            CHECK(accounts_report(&s, "A", "2026-01-31", (AccountsReport)kind,
                                  (AccountsFormat)format, &again));
            CHECK(result.length == again.length &&
                  !memcmp(result.data, again.data, result.length) &&
                  !strcmp(result.sha256, again.sha256));
            export_free(&again);
            if (format == ACCOUNT_JSON) {
                CHECK(strstr(result.data, "\"source_debit_halalas\":\"17250\"") &&
                      strstr(result.data, "\"source_credit_halalas\":\"17250\""));
                CHECK(strstr(result.data, "\"trial_debit_halalas\":\"16500\"") &&
                      strstr(result.data, "\"trial_credit_halalas\":\"16500\""));
                CHECK(strstr(result.data, "\"balanced\":true") && !strstr(result.data, "9999"));
                if (kind == ACCOUNT_TRIAL_BALANCE)
                    CHECK(strstr(result.data, "Cash,\\\"base\\\"\\u000aline"));
                if (kind == ACCOUNT_PROFIT_LOSS)
                    CHECK(strstr(result.data, "\"profit_halalas\":\"1750\"") &&
                          !strstr(result.data, "\"code\":\"CASH\""));
                if (kind == ACCOUNT_BALANCE_SHEET)
                    CHECK(strstr(result.data, "\"assets_halalas\":\"15750\"") &&
                          strstr(result.data, "\"liabilities_halalas\":\"4000\"") &&
                          strstr(result.data, "\"equity_halalas\":\"10000\"") &&
                          strstr(result.data, "\"current_earnings_halalas\":\"1750\"") &&
                          strstr(result.data, "\"equation_balanced\":true"));
            } else {
                CHECK(strstr(result.data, "source_debit_halalas,17250\n") &&
                      strstr(result.data, "source_credit_halalas,17250\n"));
                if (kind == ACCOUNT_TRIAL_BALANCE)
                    CHECK(strstr(result.data, "\"Cash,\"\"base\"\"\nline\""));
            }
            char filename[64];
            snprintf(filename, sizeof filename, "accounts-%d.%s", kind,
                     format == ACCOUNT_JSON ? "json" : "csv");
            CHECK(save(argv[1], filename, &result));
            export_free(&result);
        }
    }
    CHECK(accounts_report(&s, "A", "2026-01-03", ACCOUNT_BALANCE_SHEET, ACCOUNT_JSON, &result));
    CHECK(strstr(result.data, "\"assets_halalas\":\"11750\"") &&
          strstr(result.data, "\"liabilities_halalas\":\"0\""));
    export_free(&result);
    CHECK(!accounts_report(&s, "A", "2026-02-30", ACCOUNT_TRIAL_BALANCE, ACCOUNT_JSON, &result));
    CHECK(!accounts_report(&s, "A' OR 1=1 --", "2026-01-31", ACCOUNT_TRIAL_BALANCE, ACCOUNT_JSON,
                           &result));
    CHECK(store_write(&s, JOURNAL, "A", "LEGACY", "unmapped debit", "unmapped credit", "12"));
    CHECK(
        scalar(s.db,
               "SELECT free_text_override FROM journal_meta WHERE company='A' AND ref='LEGACY'") ==
        1);
    CHECK(accounts_report(&s, "A", "9999-12-31", ACCOUNT_TRIAL_BALANCE, ACCOUNT_JSON, &result));
    CHECK(strstr(result.data, "\"unclassified\":true") &&
          strstr(result.data, "\"type\":\"unclassified\""));
    export_free(&result);
    CHECK(!accounts_report(&s, "A", "9999-12-31", ACCOUNT_BALANCE_SHEET, ACCOUNT_JSON, &result) &&
          !strcmp(s.error, "UNCLASSIFIED_ACCOUNT"));
    CHECK(!accounts_report(&s, "A", "9999-12-31", ACCOUNT_PROFIT_LOSS, ACCOUNT_CSV, &result) &&
          !strcmp(s.error, "UNCLASSIFIED_ACCOUNT"));
    /* An account balance above the signed 64-bit domain is refused when posted (the running
       balance in account_balance must stay an integer), never stored as SQLite REAL. */
    CHECK(!accounts_post(&s, "B", "MAX", "2026-01-02", "CASH", "CAPITAL", INT64_MAX) &&
          strstr(s.error, "AMOUNT_OVERFLOW"));
    CHECK(accounts_report(&s, "B", "2026-01-31", ACCOUNT_TRIAL_BALANCE, ACCOUNT_JSON, &result));
    export_free(&result);
    /* Deliberate offline tampering removes only the update guard, then alters a posted line. */
    sqlite3_stmt *trigger = NULL;
    CHECK(sqlite3_prepare_v2(s.db,
                             "SELECT name FROM sqlite_master WHERE type='trigger' AND "
                             "tbl_name='journal_lines' AND upper(sql) LIKE '%BEFORE UPDATE%'",
                             -1, &trigger, NULL) == SQLITE_OK);
    char drop[512] = {0};
    CHECK(sqlite3_step(trigger) == SQLITE_ROW);
    snprintf(drop, sizeof drop, "DROP TRIGGER \"%s\"", sqlite3_column_text(trigger, 0));
    sqlite3_finalize(trigger);
    CHECK(exec(s.db, drop));
    CHECK(exec(s.db, "UPDATE journal_lines SET debit_halalas=9999 WHERE company='A' AND ref='J1' "
                     "AND line_no=1"));
    CHECK(!accounts_report(&s, "A", "2026-01-31", ACCOUNT_TRIAL_BALANCE, ACCOUNT_JSON, &result) &&
          !strcmp(s.error, "UNBALANCED_ENTRY"));
    store_close(&s);
    printf(
        "PASS %d trial_balance checks; six exact-byte CSV/JSON receipts; source debit == credit\n",
        checks);
    return 0;
}
