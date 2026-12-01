#include "accounts.h"
#include "recovery.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "period_lock_test:%d: %s (%s)\n", __LINE__, #expr, s.error);           \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
static int text_is(sqlite3 *db, const char *query, const char *value) {
    sqlite3_stmt *p = NULL;
    int ok = sqlite3_prepare_v2(db, query, -1, &p, NULL) == SQLITE_OK &&
             sqlite3_step(p) == SQLITE_ROW && sqlite3_column_text(p, 0) &&
             !strcmp((const char *)sqlite3_column_text(p, 0), value);
    sqlite3_finalize(p);
    return ok;
}
static int exec(sqlite3 *db, const char *sql) {
    return sqlite3_exec(db, sql, NULL, NULL, NULL) == SQLITE_OK;
}
int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    char live[1024], backup[1024], restored[1024];
    if (snprintf(live, sizeof live, "%s/period-live.db", argv[1]) < 0 ||
        snprintf(backup, sizeof backup, "%s/period-backup.db", argv[1]) < 0 ||
        snprintf(restored, sizeof restored, "%s/period-restored.db", argv[1]) < 0)
        return 2;
    Store s, copy;
    int checks = 0;
    RecoveryCounts counts = {0};
    CHECK(store_open(&s, live));
    CHECK(store_write(&s, COMPANY, "A", "Company A", "", "", ""));
    CHECK(store_write(&s, COMPANY, "B", "Company B", "", "", ""));
    CHECK(accounts_create(&s, "A", "CASH", "نقد", "Cash", "asset"));
    CHECK(accounts_create(&s, "A", "CAPITAL", "رأس مال", "Capital", "equity"));
    CHECK(accounts_post(&s, "A", "EARLY", "2026-01-01", "CASH", "CAPITAL", 100));
    CHECK(accounts_set_lock(&s, "A", "2026-06-01"));
    CHECK(!accounts_post(&s, "A", "BLOCK", "2026-05-31", "CASH", "CAPITAL", 1) &&
          !strcmp(s.error, "PERIOD_LOCKED"));
    CHECK(!accounts_post(&s, "A", "BAD", "2026-02-30", "CASH", "CAPITAL", 1) &&
          !strcmp(s.error, "INVALID_POSTING_DATE"));
    CHECK(accounts_post(&s, "A", "BOUNDARY", "2026-06-01", "CASH", "CAPITAL", 10));
    CHECK(accounts_post(&s, "A", "AFTER", "2026-06-02", "CASH", "CAPITAL", 10));
    CHECK(accounts_check_date(&s, "B", "2026-01-01"));
    CHECK(!accounts_set_lock(&s, "A", "2026-02-30") && !strcmp(s.error, "INVALID_LOCK_DATE"));
    CHECK(!accounts_set_lock(&s, "missing", "2026-06-01"));
    CHECK(text_is(s.db, "SELECT lock_date FROM company_settings WHERE company='A'", "2026-06-01"));
    CHECK(accounts_valid_date("2024-02-29") && !accounts_valid_date("2026-02-29"));
    CHECK(accounts_valid_date("2000-02-29") && !accounts_valid_date("1900-02-29"));
    CHECK(!accounts_valid_date("0000-01-01") && !accounts_valid_date("2026-1-01") &&
          !accounts_valid_date("2026-01-32"));
    CHECK(recovery_copy(live, backup, &counts) == REC_OK);
    CHECK(recovery_verify(backup, NULL) == REC_OK);
    CHECK(recovery_copy(backup, restored, NULL) == REC_OK);
    CHECK(store_open_existing(&copy, restored));
    CHECK(
        text_is(copy.db, "SELECT lock_date FROM company_settings WHERE company='A'", "2026-06-01"));
    CHECK(!accounts_post(&copy, "A", "RESTORE_BLOCK", "2026-05-31", "CASH", "CAPITAL", 1) &&
          !strcmp(copy.error, "PERIOD_LOCKED"));
    CHECK(accounts_post(&copy, "A", "RESTORE_OPEN", "2026-06-01", "CASH", "CAPITAL", 1));
    store_close(&copy);
    CHECK(accounts_set_lock(&s, "A", ""));
    CHECK(accounts_post(&s, "A", "LEAP", "2024-02-29", "CASH", "CAPITAL", 1));
    CHECK(accounts_set_lock(&s, "A", "9999-12-31"));
    CHECK(!store_write(&s, JOURNAL, "A", "LEGACY_BLOCK", "free debit", "free credit", "1") &&
          !strcmp(s.error, "PERIOD_LOCKED"));
    CHECK(text_is(
        s.db,
        "SELECT count(*) FROM journal WHERE company='A' AND ref IN('BLOCK','BAD','LEGACY_BLOCK')",
        "0"));
    ExportReceipt report = {0};
    CHECK(accounts_report(&s, "A", "2026-01-01", ACCOUNT_TRIAL_BALANCE, ACCOUNT_JSON, &report));
    CHECK(strstr(report.data, "\"source_debit_halalas\":\"101\""));
    export_free(&report);
    CHECK(exec(s.db, "BEGIN IMMEDIATE; INSERT INTO "
                     "purchase_documents(company,kind,ref,posting_date,legacy,tolerance_halalas) "
                     "VALUES('A','PO','ORPHAN','2026-01-01',0,0)"));
    CHECK(recovery_validate_snapshot(s.db, NULL) == REC_MATCH);
    CHECK(exec(s.db, "ROLLBACK"));
    CHECK(exec(
        s.db,
        "BEGIN IMMEDIATE; UPDATE company_settings SET lock_date='2026-99-99' WHERE company='A'"));
    CHECK(recovery_validate_snapshot(s.db, NULL) == REC_MATCH);
    CHECK(exec(s.db, "ROLLBACK"));
    /* Keep the exact schema intact while corrupting only the restored copy's data. */
    CHECK(store_open_existing(&copy, restored));
    sqlite3_stmt *guard = NULL;
    CHECK(sqlite3_prepare_v2(copy.db,
                             "SELECT name,sql FROM sqlite_master WHERE type='trigger' AND "
                             "tbl_name='journal_lines' AND upper(sql) LIKE '%BEFORE DELETE%'",
                             -1, &guard, NULL) == SQLITE_OK);
    CHECK(sqlite3_step(guard) == SQLITE_ROW);
    char *drop = sqlite3_mprintf("DROP TRIGGER \"%w\"", sqlite3_column_text(guard, 0));
    char *restore = sqlite3_mprintf("%s", sqlite3_column_text(guard, 1));
    sqlite3_finalize(guard);
    CHECK(drop && restore);
    CHECK(exec(copy.db, drop));
    CHECK(exec(copy.db, "DELETE FROM journal_lines WHERE company='A' AND ref='EARLY'"));
    CHECK(exec(copy.db, restore));
    sqlite3_free(drop);
    sqlite3_free(restore);
    store_close(&copy);
    CHECK(recovery_verify(restored, NULL) == REC_MATCH);
    store_close(&s);
    printf("PASS %d period_lock checks; boundary accepted; v2 backup/restore preserves lock\n",
           checks);
    return 0;
}
