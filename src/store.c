#include "store.h"
#include "clock.h"
#include "store_migrate.h"
#include "purchase.h"
#include "accounts.h"
#include "audit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

static const char schema[] =
    "CREATE TABLE company(code TEXT PRIMARY KEY,name TEXT NOT NULL);"
    "CREATE TABLE contract(company TEXT REFERENCES company,ref TEXT,title TEXT NOT NULL,value "
    "INTEGER NOT NULL CHECK(value>=0),"
    " state TEXT NOT NULL DEFAULT 'DRAFT' CHECK(state IN('DRAFT','ACTIVE','CLOSED')),PRIMARY "
    "KEY(company,ref));"
    "CREATE TABLE po(company TEXT REFERENCES company,ref TEXT,title TEXT NOT NULL,qty INTEGER NOT "
    "NULL CHECK(qty>0),"
    " price INTEGER NOT NULL CHECK(price>=0),PRIMARY KEY(company,ref));"
    "CREATE TABLE receipt(company TEXT,ref TEXT,po TEXT NOT NULL,qty INTEGER NOT NULL "
    "CHECK(qty>0),PRIMARY KEY(company,ref),"
    " FOREIGN KEY(company,po) REFERENCES po(company,ref));"
    "CREATE TABLE invoice(company TEXT,ref TEXT,po TEXT NOT NULL,qty INTEGER NOT NULL "
    "CHECK(qty>0),price INTEGER NOT NULL CHECK(price>=0),"
    " PRIMARY KEY(company,ref),FOREIGN KEY(company,po) REFERENCES po(company,ref));"
    "CREATE TABLE journal(company TEXT REFERENCES company,ref TEXT,debit TEXT NOT NULL,credit TEXT "
    "NOT NULL,"
    " amount INTEGER NOT NULL CHECK(amount>0),CHECK(debit<>credit),PRIMARY KEY(company,ref));"
    "CREATE TABLE event(id INTEGER PRIMARY KEY,company TEXT REFERENCES company,ref TEXT NOT NULL,"
    " action TEXT NOT NULL,stamp TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')));"
    "CREATE INDEX event_search ON event(company,id);"
    "CREATE INDEX receipt_po ON receipt(company,po);CREATE INDEX invoice_po ON invoice(company,po);"
    "CREATE TRIGGER receipt_limit BEFORE INSERT ON receipt WHEN NEW.qty>"
    " (SELECT qty FROM po WHERE company=NEW.company AND ref=NEW.po)-"
    " (SELECT coalesce(sum(qty),0) FROM receipt WHERE company=NEW.company AND po=NEW.po)"
    " BEGIN SELECT RAISE(ABORT,'RECEIPT_LIMIT');END;"
    "CREATE TRIGGER invoice_match BEFORE INSERT ON invoice WHEN NEW.price<>"
    " (SELECT price FROM po WHERE company=NEW.company AND ref=NEW.po) OR NEW.qty>"
    " (SELECT coalesce(sum(qty),0) FROM receipt WHERE company=NEW.company AND po=NEW.po)-"
    " (SELECT coalesce(sum(qty),0) FROM invoice WHERE company=NEW.company AND po=NEW.po)"
    " BEGIN SELECT RAISE(ABORT,'MATCH_FAILED');END;"
    "CREATE TRIGGER journal_update BEFORE UPDATE ON journal BEGIN SELECT RAISE(ABORT,'POSTED');END;"
    "CREATE TRIGGER journal_delete BEFORE DELETE ON journal BEGIN SELECT RAISE(ABORT,'POSTED');END;"
    "CREATE TRIGGER event_update BEFORE UPDATE ON event BEGIN SELECT RAISE(ABORT,'RECORDED');END;"
    "CREATE TRIGGER event_delete BEFORE DELETE ON event BEGIN SELECT RAISE(ABORT,'RECORDED');END;"
    "PRAGMA application_id=1313165904;PRAGMA user_version=1;";
static int fail(Store *s, const char *message) {
    snprintf(s->error, sizeof s->error, "%s", message);
    return 0;
}
static int sql(Store *s, const char *q) {
    if (sqlite3_exec(s->db, q, NULL, NULL, NULL) == SQLITE_OK)
        return 1;
    return fail(s, sqlite3_errmsg(s->db));
}
int store_schema_v1(sqlite3 *db) {
    return sqlite3_exec(db, schema, NULL, NULL, NULL) == SQLITE_OK;
}
static int open_store(Store *s, const char *path, int create) {
    memset(s, 0, sizeof *s);
    if (sqlite3_open_v2(path, &s->db, SQLITE_OPEN_READWRITE | (create ? SQLITE_OPEN_CREATE : 0),
                        erp_clock_vfs_name()) != SQLITE_OK) {
        fail(s, s->db ? sqlite3_errmsg(s->db) : "OPEN_FAILED");
        store_close(s);
        return 0;
    }
    sqlite3_busy_timeout(s->db, 5000);
    /* 64 MiB page cache per connection (SQLite's default is about 2 MiB). */
    sqlite3_exec(s->db, "PRAGMA cache_size=-65536", NULL, NULL, NULL);
    int ok = store_prepare_schema(s, path, create);
    if (!ok) store_close(s);
    return ok;
}
int store_open(Store *s, const char *path) {
    return open_store(s, path, 1);
}
int store_open_existing(Store *s, const char *path) {
    return open_store(s, path, 0);
}
void store_close(Store *s) {
    if (s->db)
        sqlite3_close(s->db);
    s->db = NULL;
}
static int filled(const char *v, size_t limit) {
    if (!v || !*v || strlen(v) > limit)
        return 0;
    for (; *v; v++)
        if ((unsigned char)*v > 32)
            return 1;
    return 0;
}
static int integer(const char *v, int64_t *out) {
    if (!v || !*v)
        return 0;
    int64_t n = 0;
    for (; *v; v++) {
        int d = *v - '0';
        if (d < 0 || d > 9 || n > (INT64_MAX - d) / 10)
            return 0;
        n = n * 10 + d;
    }
    *out = n;
    return 1;
}
static int bind_text(sqlite3_stmt *p, int idx, const char *v) {
    return sqlite3_bind_text(p, idx, v, -1, SQLITE_TRANSIENT) == SQLITE_OK;
}
static int execute(Store *s, const char *statement, const char **values, int texts,
                   const int64_t *nums, int count) {
    sqlite3_stmt *p = NULL;
    int ok = sqlite3_prepare_v2(s->db, statement, -1, &p, NULL) == SQLITE_OK;
    for (int i = 0; ok && i < texts; i++)
        ok = bind_text(p, i + 1, values[i]);
    for (int i = 0; ok && i < count; i++)
        ok = sqlite3_bind_int64(p, texts + i + 1, nums[i]) == SQLITE_OK;
    if (ok)
        ok = sqlite3_step(p) == SQLITE_DONE;
    if (!ok)
        fail(s, sqlite3_errmsg(s->db));
    else if (sqlite3_changes(s->db) != 1)
        ok = fail(s, "STATE_OR_REFERENCE");
    sqlite3_finalize(p);
    return ok;
}
int store_begin(Store *s) {
    return sql(s, s->bulk ? "SAVEPOINT write" : "BEGIN IMMEDIATE");
}
int store_finish(Store *s, int ok) {
    if (ok)
        ok = sql(s, s->bulk ? "RELEASE write" : "COMMIT");
    if (!ok)
        sqlite3_exec(s->db, s->bulk ? "ROLLBACK TO write;RELEASE write" : "ROLLBACK", NULL, NULL,
                     NULL);
    return ok;
}
int store_write(Store *s, enum Operation op, const char *company, const char *ref,
                const char *details, const char *qty, const char *amount) {
    static const char *const actions[] = {"COMPANY",  "CONTRACT", "ACTIVATE", "CLOSE",
                                          "PURCHASE", "RECEIVE",  "INVOICE",  "JOURNAL"};
    static const char *const stmts[] = {
        "INSERT INTO company(code,name) VALUES(?1,?2)",
        "INSERT INTO contract(company,ref,title,value) VALUES(?1,?2,?3,?4)",
        "UPDATE contract SET state='ACTIVE' WHERE company=?1 AND ref=?2 AND state='DRAFT'",
        "UPDATE contract SET state='CLOSED' WHERE company=?1 AND ref=?2 AND state='ACTIVE'",
        "INSERT INTO po VALUES(?1,?2,?3,?4,?5)",
        "INSERT INTO receipt VALUES(?1,?2,?3,?4)",
        "INSERT INTO invoice VALUES(?1,?2,?3,?4,?5)",
        "INSERT INTO journal VALUES(?1,?2,?3,?4,?5)"};
    if (op < COMPANY || op > JOURNAL || !filled(company, 96) ||
        !filled(ref, op == COMPANY ? 512 : 96))
        return fail(s, "INVALID_REFERENCE");
    const char *v[] = {company, ref, details, qty};
    int64_t n[2] = {0, 0};
    int nv = 2, nn = 0;
    if (op != COMPANY && op != ACTIVATE && op != CLOSE_CONTRACT) {
        nv = 3;
        if (!filled(details, 512))
            return fail(s, "MISSING_FIELD");
        if (op == PURCHASE || op == RECEIVE || op == INVOICE) {
            if (!integer(qty, &n[nn]) || n[nn++] == 0)
                return fail(s, "INVALID_QUANTITY");
        }
        if (op != RECEIVE) {
            if (!integer(amount, &n[nn]))
                return fail(s, "INVALID_AMOUNT");
            if (nn && n[nn] > INT64_MAX / n[0])
                return fail(s, "AMOUNT_OVERFLOW");
            nn++;
        }
        if (op == JOURNAL) {
            if (!filled(qty, 512) || !strcmp(details, qty) || n[0] == 0)
                return fail(s, "INVALID_ENTRY");
            nv = 4;
        }
    }
    if (!store_begin(s))
        return 0;
    int ok = 1;
    char posting_date[11] = {0};
    if (op != COMPANY) {
        sqlite3_stmt *date = NULL;
        ok = sqlite3_prepare_v2(s->db, "SELECT date('now')", -1, &date, NULL) == SQLITE_OK &&
             sqlite3_step(date) == SQLITE_ROW && sqlite3_column_text(date, 0) &&
             sqlite3_column_bytes(date, 0) == 10;
        if (ok) {
            memcpy(posting_date, sqlite3_column_text(date, 0), 10);
            ok = accounts_check_date(s, company, posting_date);
        } else {
            fail(s, "CLOCK_ERROR");
        }
        sqlite3_finalize(date);
    }
    if (ok)
        ok = execute(s, stmts[op], v, nv, n, nn);
    if (ok && (op == PURCHASE || op == RECEIVE || op == INVOICE))
        ok = purchase_legacy(s, op, company, ref, details, n[0], op == RECEIVE ? 0 : n[1],
                             posting_date);
    if (ok && op == JOURNAL)
        ok = accounts_legacy(s, company, ref);
    if (ok) {
        char *payload = sqlite3_mprintf("ref=%Q;details=%Q;qty=%Q;amount=%Q", ref, details, qty, amount);
        ok = payload && audit_append(s, company, op == COMPANY ? company : ref, actions[op], payload);
        sqlite3_free(payload);
    }
    return store_finish(s, ok);
}
static int rows(Store *s, sqlite3_stmt *p, RowVisitor visit, void *ctx) {
    int rc, ok = 1;
    const char *cells[6];
    while ((rc = sqlite3_step(p)) == SQLITE_ROW) {
        int n = sqlite3_column_count(p);
        for (int i = 0; i < n; i++) {
            cells[i] = (const char *)sqlite3_column_text(p, i);
            if (!cells[i])
                cells[i] = "";
        }
        if (!visit(ctx, n, cells)) {
            ok = fail(s, "VISITOR_STOP");
            break;
        }
    }
    if (ok && rc != SQLITE_DONE)
        ok = fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    return ok;
}
int store_companies(Store *s, RowVisitor visit, void *ctx) {
    sqlite3_stmt *p = NULL;
    if (sqlite3_prepare_v2(s->db, "SELECT code,name FROM company ORDER BY code", -1, &p, NULL) !=
        SQLITE_OK)
        return fail(s, sqlite3_errmsg(s->db));
    return rows(s, p, visit, ctx);
}
int store_search(Store *s, const char *company, enum Scope scope, const char *term,
                 RowVisitor visit, void *ctx) {
    const char *q = "WITH lines(kind,ref,details,state,qty,amount) AS ("
                    " SELECT 1,ref,title,state,'',value FROM contract WHERE company=?1 UNION ALL"
                    " SELECT 2,ref,title,'',qty,price FROM po WHERE company=?1 UNION ALL"
                    " SELECT 3,ref,po,'',qty,'' FROM receipt WHERE company=?1 UNION ALL"
                    " SELECT 4,ref,po,'',qty,price FROM invoice WHERE company=?1 UNION ALL"
                    " SELECT 5,ref,debit || ' / ' || credit,'','',amount FROM journal WHERE "
                    "company=?1 UNION ALL"
                    " SELECT 6,ref,action,stamp,'','' FROM event WHERE company=?1 AND ?2=6)"
                    " SELECT * FROM lines WHERE (?2=0 OR kind=?2) AND (instr(lower(ref),lower(?3)) "
                    "OR instr(lower(details),lower(?3))"
                    " OR instr(lower(state),lower(?3))) ORDER BY kind,ref,state";
    sqlite3_stmt *p = NULL;
    int ok = sqlite3_prepare_v2(s->db, q, -1, &p, NULL) == SQLITE_OK && bind_text(p, 1, company) &&
             sqlite3_bind_int(p, 2, scope) == SQLITE_OK && bind_text(p, 3, term);
    if (!ok) {
        fail(s, sqlite3_errmsg(s->db));
        sqlite3_finalize(p);
        return 0;
    }
    return rows(s, p, visit, ctx);
}
