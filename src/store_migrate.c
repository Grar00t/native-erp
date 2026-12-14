#include "store_migrate.h"
#include "recovery.h"
#include "purchase.h"
#include "purchase_schema.h"
#include "stock_schema.h"
#include "audit.h"
#include "audit_schema.h"
#include "ext_schema.h"
#include "pam_schema.h"
#include "docstore_schema.h"
#include <stdio.h>
#include <string.h>

static int error(Store *s, const char *text) {
    snprintf(s->error, sizeof s->error, "%s", text);
    return 0;
}
static int exec(Store *s, const char *q) {
    return sqlite3_exec(s->db, q, NULL, NULL, NULL) == SQLITE_OK || error(s, sqlite3_errmsg(s->db));
}
static int value(Store *s, const char *q, int *n) {
    sqlite3_stmt *p = NULL;
    int ok =
        sqlite3_prepare_v2(s->db, q, -1, &p, NULL) == SQLITE_OK && sqlite3_step(p) == SQLITE_ROW;
    if (ok)
        *n = sqlite3_column_int(p, 0);
    else
        error(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    return ok;
}

static const char *const account_schema[] = {
    "CREATE TABLE company_settings(company TEXT PRIMARY KEY REFERENCES company(code),"
    "lock_date TEXT NOT NULL DEFAULT '' CHECK(lock_date='' OR (length(lock_date)=10 AND lock_date "
    "GLOB '[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]')),"
    "price_tolerance_halalas INTEGER NOT NULL DEFAULT 0 "
    "CHECK(typeof(price_tolerance_halalas)='integer' AND price_tolerance_halalas>=0),"
    "variance_account TEXT NOT NULL DEFAULT 'PRICE_VARIANCE');"
    "CREATE VIEW companies AS SELECT "
    "c.code,c.name,s.lock_date,s.price_tolerance_halalas,s.variance_account FROM company c JOIN "
    "company_settings s ON s.company=c.code;",
    "CREATE TABLE accounts(company TEXT NOT NULL REFERENCES company(code),code TEXT NOT NULL,"
    "name_ar TEXT NOT NULL,name_en TEXT NOT NULL,type TEXT NOT NULL CHECK(type "
    "IN('asset','liability','equity','revenue','expense')),PRIMARY KEY(company,code));",
    "CREATE TABLE journal_lines(company TEXT NOT NULL,ref TEXT NOT NULL,"
    "line_no INTEGER NOT NULL CHECK(typeof(line_no)='integer' AND line_no>0),account_code "
    "TEXT,account_text TEXT NOT NULL DEFAULT '',"
    "debit_halalas INTEGER NOT NULL CHECK(typeof(debit_halalas)='integer' AND debit_halalas>=0),"
    "credit_halalas INTEGER NOT NULL CHECK(typeof(credit_halalas)='integer' AND credit_halalas>=0),"
    "CHECK((debit_halalas>0 AND credit_halalas=0) OR (credit_halalas>0 AND debit_halalas=0)),"
    "CHECK(account_code IS NOT NULL OR length(account_text)>0),PRIMARY KEY(company,ref,line_no),"
    "FOREIGN KEY(company,ref) REFERENCES journal(company,ref),FOREIGN KEY(company,account_code) "
    "REFERENCES accounts(company,code));",
    "CREATE TABLE journal_meta(company TEXT NOT NULL,ref TEXT NOT NULL,"
    "posting_date TEXT NOT NULL CHECK(length(posting_date)=10 AND posting_date GLOB "
    "'[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]'),"
    "free_text_override INTEGER NOT NULL CHECK(free_text_override IN(0,1)),PRIMARY "
    "KEY(company,ref),FOREIGN KEY(company,ref) REFERENCES journal(company,ref));",
    "CREATE TRIGGER journal_lines_update BEFORE UPDATE ON journal_lines BEGIN SELECT "
    "RAISE(ABORT,'POSTED');END;"
    "CREATE TRIGGER journal_lines_delete BEFORE DELETE ON journal_lines BEGIN SELECT "
    "RAISE(ABORT,'POSTED');END;"
    "CREATE TRIGGER journal_meta_update BEFORE UPDATE ON journal_meta BEGIN SELECT "
    "RAISE(ABORT,'POSTED');END;"
    "CREATE TRIGGER journal_meta_delete BEFORE DELETE ON journal_meta BEGIN SELECT "
    "RAISE(ABORT,'POSTED');END;"
    "CREATE TRIGGER journal_lines_sealed BEFORE INSERT ON journal_lines WHEN EXISTS(SELECT 1 FROM "
    "journal_meta m WHERE m.company=NEW.company AND m.ref=NEW.ref) BEGIN SELECT "
    "RAISE(ABORT,'POSTED');END;",
    "CREATE TRIGGER journal_balance BEFORE INSERT ON journal_meta WHEN "
    "(SELECT count(*) FROM journal_lines l WHERE l.company=NEW.company AND l.ref=NEW.ref)<2 OR "
    "(SELECT sum(debit_halalas)-sum(credit_halalas) FROM journal_lines l WHERE "
    "l.company=NEW.company AND l.ref=NEW.ref)<>0 OR "
    "(SELECT sum(debit_halalas) FROM journal_lines l WHERE l.company=NEW.company AND "
    "l.ref=NEW.ref)<>(SELECT amount FROM journal j WHERE j.company=NEW.company AND j.ref=NEW.ref) "
    "OR "
    "(NEW.free_text_override=0 AND EXISTS(SELECT 1 FROM journal_lines l WHERE "
    "l.company=NEW.company AND l.ref=NEW.ref AND l.account_code IS NULL))"
    " BEGIN SELECT RAISE(ABORT,'UNBALANCED_ENTRY');END;"
    "CREATE TRIGGER journal_period BEFORE INSERT ON journal_meta WHEN NEW.posting_date<(SELECT "
    "lock_date FROM company_settings WHERE company=NEW.company) BEGIN SELECT "
    "RAISE(ABORT,'PERIOD_LOCKED');END;",
    "CREATE TRIGGER accounts_type_update BEFORE UPDATE OF company,code,type ON accounts WHEN "
    "(NEW.company<>OLD.company OR NEW.code<>OLD.code OR NEW.type<>OLD.type) AND EXISTS(SELECT 1 "
    "FROM journal_lines l WHERE l.company=OLD.company AND (l.account_code=OLD.code OR "
    "(l.account_code IS NULL AND l.account_text=OLD.code))) BEGIN SELECT "
    "RAISE(ABORT,'POSTED_ACCOUNT');END;"
    "CREATE TRIGGER accounts_referenced_delete BEFORE DELETE ON accounts WHEN EXISTS(SELECT 1 FROM "
    "journal_lines l WHERE l.company=OLD.company AND (l.account_code=OLD.code OR (l.account_code "
    "IS NULL AND l.account_text=OLD.code))) BEGIN SELECT RAISE(ABORT,'POSTED_ACCOUNT');END;",
    "INSERT INTO company_settings(company) SELECT code FROM company;"
    "INSERT INTO accounts SELECT code,'INVENTORY','المخزون','Inventory','asset' FROM company;"
    "INSERT INTO accounts SELECT code,'GRNI','مستلم غير مفوتر','Goods received not "
    "invoiced','liability' FROM company;"
    "INSERT INTO accounts SELECT code,'AP','الدائنون','Accounts payable','liability' FROM company;"
    "INSERT INTO accounts SELECT code,'VAT_INPUT','ضريبة المدخلات','Input VAT','asset' FROM "
    "company;"
    "INSERT INTO accounts SELECT code,'VALUATION_ROUNDING','تقريب تكلفة المخزون','Inventory "
    "valuation rounding','expense' FROM company;"
    "INSERT INTO accounts SELECT code,'PRICE_VARIANCE','فرق سعر الشراء','Purchase price "
    "variance','expense' FROM company;",
    "CREATE TRIGGER company_defaults AFTER INSERT ON company BEGIN "
    "INSERT INTO company_settings(company) VALUES(NEW.code);"
    "INSERT INTO accounts VALUES(NEW.code,'INVENTORY','المخزون','Inventory','asset');"
    "INSERT INTO accounts VALUES(NEW.code,'GRNI','مستلم غير مفوتر','Goods received not "
    "invoiced','liability');"
    "INSERT INTO accounts VALUES(NEW.code,'AP','الدائنون','Accounts payable','liability');"
    "INSERT INTO accounts VALUES(NEW.code,'VAT_INPUT','ضريبة المدخلات','Input VAT','asset');"
    "INSERT INTO accounts VALUES(NEW.code,'VALUATION_ROUNDING','تقريب تكلفة المخزون','Inventory "
    "valuation rounding','expense');"
    "INSERT INTO accounts VALUES(NEW.code,'PRICE_VARIANCE','فرق سعر الشراء','Purchase price "
    "variance','expense');END;",
    NULL};

int store_has_costing(sqlite3 *db) {
    sqlite3_stmt *p = NULL;
    const char *q = "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='item_cost_methods'";
    int present = -1;
    if (sqlite3_prepare_v2(db, q, -1, &p, NULL) == SQLITE_OK && sqlite3_step(p) == SQLITE_ROW)
        present = sqlite3_column_int(p, 0);
    sqlite3_finalize(p);
    return present;
}

static int install_costing(Store *s) {
    for (size_t i = 0; stock_schema[i]; ++i)
        if (!exec(s, stock_schema[i]))
            return 0;
    return 1;
}

int store_has_ext(sqlite3 *db) {
    sqlite3_stmt *p = NULL;
    const char *q = "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='kpi_summary'";
    int present = -1;
    if (sqlite3_prepare_v2(db, q, -1, &p, NULL) == SQLITE_OK && sqlite3_step(p) == SQLITE_ROW)
        present = sqlite3_column_int(p, 0);
    sqlite3_finalize(p);
    return present;
}

static int has_table(sqlite3 *db, const char *name) {
    sqlite3_stmt *p = NULL;
    int present = -1;
    if (sqlite3_prepare_v2(db,
                           "SELECT count(*) FROM sqlite_master WHERE type='table' AND name=?1", -1,
                           &p, NULL) == SQLITE_OK &&
        sqlite3_bind_text(p, 1, name, -1, SQLITE_STATIC) == SQLITE_OK &&
        sqlite3_step(p) == SQLITE_ROW)
        present = sqlite3_column_int(p, 0);
    sqlite3_finalize(p);
    return present;
}

int store_has_pam(sqlite3 *db) {
    return has_table(db, "pam_asset");
}
/* Requires the extension (users, roles). Role rows are product configuration. */
static int install_pam(Store *s) {
    for (size_t i = 0; pam_schema_sql[i]; ++i)
        if (!exec(s, pam_schema_sql[i]))
            return 0;
    return exec(s, pam_roles_sql);
}
static int install_pam_incremental(Store *s) {
    int member = has_table(s->db, "pam_member");
    int document = has_table(s->db, "pam_document");
    if (member < 0 || document < 0)
        return error(s, sqlite3_errmsg(s->db));
    return (member || (exec(s, pam_member_schema_sql) && exec(s, pam_member_backfill_sql))) &&
           (document || exec(s, pam_document_schema_sql));
}
int store_has_docs(sqlite3 *db) {
    return has_table(db, "documents");
}
/* Requires the extension (users, roles) and the company table. */
static int install_docs(Store *s) {
    for (size_t i = 0; docstore_schema_sql[i]; ++i)
        if (!exec(s, docstore_schema_sql[i]))
            return 0;
    return exec(s, docstore_roles_sql);
}
static int install_ext(Store *s) {
    for (size_t i = 0; ext_schema_sql[i]; ++i)
        if (!exec(s, ext_schema_sql[i]))
            return 0;
    return exec(s, ext_backfill_sql);
}

static int build_schema_v2(Store *s, int costing) {
    for (size_t i = 0; account_schema[i]; ++i)
        if (!exec(s, account_schema[i]))
            return 0;
    for (size_t i = 0; purchase_schema_sql[i]; ++i)
        if (!exec(s, purchase_schema_sql[i]))
            return 0;
    for (size_t i = 0; audit_schema_sql[i]; ++i)
        if (!exec(s, audit_schema_sql[i]))
            return 0;
    if ((costing & STORE_COSTING) && !install_costing(s))
        return 0;
    /* No invented transaction values: all original quantities/prices map to line 1.
       Unknown legacy item identity is the company-scoped PO reference. */
    if (!exec(s, "INSERT INTO purchase_documents(company,kind,ref,posting_date,legacy) SELECT "
                 "company,'PO',ref,coalesce((SELECT substr(min(stamp),1,10) FROM event e WHERE "
                 "e.company=p.company AND e.ref=p.ref AND e.action='PURCHASE'),'1970-01-01'),1 "
                 "FROM po p;"
                 "INSERT INTO "
                 "order_lines(company,po,line_no,description,item,qty,unit_price_halalas,tax_code) "
                 "SELECT company,ref,1,title,ref,qty,price,'zero' FROM po;"
                 "INSERT INTO purchase_documents(company,kind,ref,posting_date,legacy) SELECT "
                 "company,'RECEIPT',ref,coalesce((SELECT substr(min(stamp),1,10) FROM event e "
                 "WHERE e.company=r.company AND e.ref=r.ref AND "
                 "e.action='RECEIVE'),'1970-01-01'),1 FROM receipt r;"
                 "INSERT INTO receipt_lines SELECT r.company,r.ref,1,r.po,1,p.title,r.qty,p.price "
                 "FROM receipt r JOIN po p ON p.company=r.company AND p.ref=r.po;"
                 "INSERT INTO purchase_documents(company,kind,ref,posting_date,legacy) SELECT "
                 "company,'INVOICE',ref,coalesce((SELECT substr(min(stamp),1,10) FROM event e "
                 "WHERE e.company=i.company AND e.ref=i.ref AND "
                 "e.action='INVOICE'),'1970-01-01'),1 FROM invoice i;"
                 "INSERT INTO invoice_lines SELECT "
                 "i.company,i.ref,1,i.po,1,p.title,i.qty,i.price,'zero',i.qty*i.price,0,0 FROM "
                 "invoice i JOIN po p ON p.company=i.company AND p.ref=i.po;"
                 "INSERT INTO journal_lines SELECT company,ref,1,NULL,debit,amount,0 FROM journal;"
                 "INSERT INTO journal_lines SELECT company,ref,2,NULL,credit,0,amount FROM journal;"
                 "INSERT INTO journal_meta SELECT company,ref,coalesce((SELECT "
                 "substr(min(stamp),1,10) FROM event e WHERE e.company=j.company AND e.ref=j.ref "
                 "AND e.action='JOURNAL'),'1970-01-01'),1 FROM journal j;"))
        return 0;
    return purchase_rebuild_valuation(s) && audit_migrate(s) &&
           (!(costing & STORE_EXT) || install_ext(s)) &&
           (!(costing & STORE_PAM) || install_pam(s)) &&
           (!(costing & STORE_DOCS) || install_docs(s)) && exec(s, "PRAGMA user_version=2");
}

static int store_schema_v2(Store *s) {
    return build_schema_v2(s, STORE_COSTING | STORE_EXT | STORE_PAM | STORE_DOCS);
}

int store_schema_reference_for_costing(Store *s, int version, int costing) {
    memset(s, 0, sizeof *s);
    if (sqlite3_open(":memory:", &s->db) != SQLITE_OK)
        return 0;
    int ok = exec(s, "BEGIN") && store_schema_v1(s->db);
    if (ok && version == 2)
        ok = build_schema_v2(s, costing);
    if (ok)
        ok = exec(s, "COMMIT");
    if (!ok || (version != 1 && version != 2)) {
        store_close(s);
        return 0;
    }
    return 1;
}

static int snapshot(Store *s, const char *path) {
    if (!strcmp(path, ":memory:"))
        return 1; /* Fresh in-memory callers have no durable v1 file. */
    unsigned char random[12];
    char nonce[25];
    sqlite3_randomness(sizeof random, random);
    for (size_t i = 0; i < sizeof random; ++i)
        snprintf(nonce + 2 * i, 3, "%02x", (unsigned)random[i]);
    int n = snprintf(s->backup_path, sizeof s->backup_path, "%s.v1-backup-%s.sqlite3", path, nonce);
    if (n < 0 || (size_t)n >= sizeof s->backup_path)
        return error(s, "BACKUP_PATH_TOO_LONG");
    RecoveryStatus status = recovery_copy(path, s->backup_path, NULL);
    if (status != REC_OK) {
        snprintf(s->error, sizeof s->error, "MIGRATION_BACKUP_FAILED:%d", (int)status);
        return 0;
    }
    return 1;
}

int store_prepare_schema(Store *s, const char *path, int create) {
    if (!exec(s, "PRAGMA foreign_keys=ON;BEGIN IMMEDIATE"))
        return 0;
    int version = 0, app = 0, objects = 0;
    int ok = value(s, "PRAGMA user_version", &version) && value(s, "PRAGMA application_id", &app);
    if (ok && version == 0 && app == 0 && create) {
        ok =
            value(s, "SELECT count(*) FROM sqlite_master WHERE name NOT LIKE 'sqlite_%'", &objects);
        if (ok)
            ok = objects == 0 ? store_schema_v1(s->db) && store_schema_v2(s)
                              : error(s, "UNKNOWN_DATABASE");
    } else if (ok && app == STORE_APPLICATION_ID && version == 1) {
        RecoveryCounts before = {0}, after = {0};
        RecoveryStatus status = recovery_validate_snapshot(s->db, &before);
        ok = status == REC_OK;
        if (!ok)
            snprintf(s->error, sizeof s->error, "MIGRATION_SOURCE_INVALID:%d", (int)status);
        if (ok)
            ok = snapshot(s, path) && store_schema_v2(s);
        if (ok) {
            status = recovery_validate_snapshot(s->db, &after);
            ok = status == REC_OK && before.companies == after.companies &&
                 before.contracts == after.contracts && before.orders == after.orders &&
                 before.receipts == after.receipts && before.invoices == after.invoices &&
                 before.entries == after.entries && before.events == after.events;
            if (!ok)
                snprintf(s->error, sizeof s->error, "MIGRATION_VERIFY_FAILED:%d", (int)status);
        }
    } else if (ok && (app != STORE_APPLICATION_ID || version != 2))
        ok = error(s, "UNKNOWN_DATABASE");
    else if (ok) {
        int costing = store_has_costing(s->db);
        if (costing < 0)
            ok = error(s, sqlite3_errmsg(s->db));
        else if (!costing)
            ok = (recovery_validate_snapshot(s->db, NULL) == REC_OK ||
                  error(s, "PRE_FIFO_SCHEMA_INVALID")) && install_costing(s);
        int ext = ok ? store_has_ext(s->db) : 0;
        if (ok && ext < 0)
            ok = error(s, sqlite3_errmsg(s->db));
        else if (ok && !ext)
            ok = install_ext(s) || error(s, "EXTENSION_INSTALL_FAILED");
        int pam = ok ? store_has_pam(s->db) : 0;
        if (ok && pam < 0)
            ok = error(s, sqlite3_errmsg(s->db));
        else if (ok && !pam)
            ok = install_pam(s) || error(s, "PAM_INSTALL_FAILED");
        if (ok && pam)
            ok = install_pam_incremental(s) || error(s, "PAM_UPGRADE_FAILED");
        int docs = ok ? store_has_docs(s->db) : 0;
        if (ok && docs < 0)
            ok = error(s, sqlite3_errmsg(s->db));
        else if (ok && !docs)
            ok = install_docs(s) || error(s, "DOCUMENTS_INSTALL_FAILED");
    }
    if (ok)
        ok = exec(s, "COMMIT");
    if (!ok)
        sqlite3_exec(s->db, "ROLLBACK", NULL, NULL, NULL);
    return ok;
}
