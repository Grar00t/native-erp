#ifndef NATIVE_ERP_EXT_SCHEMA_H
#define NATIVE_ERP_EXT_SCHEMA_H
/* Schema extension installed on every v2 store: scale (summary counters, balances,
   search index) and access control (users, roles, maker-checker queue).
   Counters and the search index are maintained by triggers, so they change in the
   same transaction as the posting that causes them, whatever entry point wrote it. */
#include <stddef.h>

static const char *const ext_schema_sql[] = {
    /* ZATCA was removed; refuse to drop an export table that holds rows. */
    "CREATE TEMP TABLE ext_guard(x CHECK(x=0));"
    "INSERT INTO ext_guard SELECT count(*) FROM invoice_exports;"
    "DROP TABLE ext_guard;"
    "DROP TRIGGER invoice_exports_update;DROP TRIGGER invoice_exports_delete;"
    "DROP TABLE invoice_exports;",

    /* kind: 0 companies, 1 contracts, 2 purchase orders, 3 receipts, 4 invoices,
       5 journal entries, 6 events, 7 distinct event references. company '' is the workspace. */
    /* typeof() checks abort a transaction whose arithmetic would have left integers. */
    "CREATE TABLE kpi_summary(company TEXT NOT NULL,kind INTEGER NOT NULL,"
    "n INTEGER NOT NULL CHECK(typeof(n)='integer' AND n>=0),PRIMARY KEY(company,kind)) WITHOUT ROWID;"
    "CREATE TABLE account_balance(company TEXT NOT NULL,account TEXT NOT NULL,"
    "balance_halalas INTEGER NOT NULL CHECK(typeof(balance_halalas)='integer'),"
    "PRIMARY KEY(company,account)) WITHOUT ROWID;"
    "CREATE INDEX event_ref ON event(company,ref);",

    "CREATE TRIGGER kpi_company_insert AFTER INSERT ON company BEGIN "
    "INSERT OR IGNORE INTO kpi_summary VALUES('',0,0);"
    "UPDATE kpi_summary SET n=n+1 WHERE kind=0 AND company='';END;"
    "CREATE TRIGGER kpi_company_delete AFTER DELETE ON company BEGIN "
    "UPDATE kpi_summary SET n=n-1 WHERE kind=0 AND company='';END;",
    "CREATE TRIGGER kpi_contract_insert AFTER INSERT ON contract BEGIN "
    "INSERT OR IGNORE INTO kpi_summary VALUES(NEW.company,1,0),('',1,0);"
    "UPDATE kpi_summary SET n=n+1 WHERE kind=1 AND company IN(NEW.company,'');END;"
    "CREATE TRIGGER kpi_po_insert AFTER INSERT ON po BEGIN "
    "INSERT OR IGNORE INTO kpi_summary VALUES(NEW.company,2,0),('',2,0);"
    "UPDATE kpi_summary SET n=n+1 WHERE kind=2 AND company IN(NEW.company,'');END;"
    "CREATE TRIGGER kpi_receipt_insert AFTER INSERT ON receipt BEGIN "
    "INSERT OR IGNORE INTO kpi_summary VALUES(NEW.company,3,0),('',3,0);"
    "UPDATE kpi_summary SET n=n+1 WHERE kind=3 AND company IN(NEW.company,'');END;"
    "CREATE TRIGGER kpi_invoice_insert AFTER INSERT ON invoice BEGIN "
    "INSERT OR IGNORE INTO kpi_summary VALUES(NEW.company,4,0),('',4,0);"
    "UPDATE kpi_summary SET n=n+1 WHERE kind=4 AND company IN(NEW.company,'');END;"
    "CREATE TRIGGER kpi_journal_insert AFTER INSERT ON journal BEGIN "
    "INSERT OR IGNORE INTO kpi_summary VALUES(NEW.company,5,0),('',5,0);"
    "UPDATE kpi_summary SET n=n+1 WHERE kind=5 AND company IN(NEW.company,'');END;"
    "CREATE TRIGGER kpi_event_insert AFTER INSERT ON event BEGIN "
    "INSERT OR IGNORE INTO kpi_summary VALUES(coalesce(NEW.company,''),6,0),('',6,0);"
    "UPDATE kpi_summary SET n=n+1 WHERE kind=6 AND company IN(coalesce(NEW.company,''),'');END;"
    "CREATE TRIGGER kpi_event_reference AFTER INSERT ON event WHEN NEW.company IS NOT NULL AND "
    "NOT EXISTS(SELECT 1 FROM event e WHERE e.company=NEW.company AND e.ref=NEW.ref AND "
    "e.id<>NEW.id) BEGIN INSERT OR IGNORE INTO kpi_summary VALUES(NEW.company,7,0);"
    "UPDATE kpi_summary SET n=n+1 WHERE kind=7 AND company=NEW.company;END;",

    /* Purchase orders whose received quantity is not fully invoiced; a row exists only
       while received > invoiced, so the pending-work view never scans all orders. */
    "CREATE TABLE po_open(company TEXT NOT NULL,po TEXT NOT NULL,received INTEGER NOT NULL,"
    "invoiced INTEGER NOT NULL,PRIMARY KEY(company,po)) WITHOUT ROWID;"
    "CREATE TRIGGER po_open_receipt AFTER INSERT ON receipt BEGIN "
    "INSERT OR IGNORE INTO po_open VALUES(NEW.company,NEW.po,(SELECT coalesce(sum(qty),0) FROM "
    "receipt WHERE company=NEW.company AND po=NEW.po)-NEW.qty,(SELECT coalesce(sum(qty),0) FROM "
    "invoice WHERE company=NEW.company AND po=NEW.po));"
    "UPDATE po_open SET received=received+NEW.qty WHERE company=NEW.company AND po=NEW.po;"
    "DELETE FROM po_open WHERE company=NEW.company AND po=NEW.po AND received<=invoiced;END;"
    "CREATE TRIGGER po_open_invoice AFTER INSERT ON invoice BEGIN "
    "UPDATE po_open SET invoiced=invoiced+NEW.qty WHERE company=NEW.company AND po=NEW.po;"
    "DELETE FROM po_open WHERE company=NEW.company AND po=NEW.po AND received<=invoiced;END;",

    /* A posting whose running account balance would leave int64 is refused when written. */
    "CREATE TRIGGER balance_overflow BEFORE INSERT ON journal_lines WHEN typeof(coalesce((SELECT "
    "balance_halalas FROM account_balance WHERE company=NEW.company AND "
    "account=coalesce(NEW.account_code,NEW.account_text)),0)+NEW.debit_halalas-"
    "NEW.credit_halalas)<>'integer' BEGIN SELECT RAISE(ABORT,'AMOUNT_OVERFLOW');END;"
    "CREATE TRIGGER balance_line AFTER INSERT ON journal_lines BEGIN "
    "INSERT OR IGNORE INTO account_balance "
    "VALUES(NEW.company,coalesce(NEW.account_code,NEW.account_text),0);"
    "UPDATE account_balance SET balance_halalas=balance_halalas+NEW.debit_halalas-"
    "NEW.credit_halalas WHERE company=NEW.company AND "
    "account=coalesce(NEW.account_code,NEW.account_text);END;",

    /* Substring search (case-insensitive for ASCII, literal for Arabic) through a trigram
       index. rowid = source rowid * 8 + kind keeps one row per document. */
    "CREATE VIRTUAL TABLE search_fts USING fts5(company UNINDEXED,kind UNINDEXED,ref,details,"
    "state,qty UNINDEXED,amount UNINDEXED,tokenize='trigram');"
    "CREATE TRIGGER search_contract AFTER INSERT ON contract BEGIN INSERT INTO "
    "search_fts(rowid,company,kind,ref,details,state,qty,amount) "
    "VALUES(NEW.rowid*8+1,NEW.company,1,NEW.ref,NEW.title,NEW.state,'',NEW.value);END;"
    "CREATE TRIGGER search_contract_state AFTER UPDATE OF state ON contract BEGIN "
    "UPDATE search_fts SET state=NEW.state WHERE rowid=NEW.rowid*8+1;END;"
    "CREATE TRIGGER search_po AFTER INSERT ON po BEGIN INSERT INTO "
    "search_fts(rowid,company,kind,ref,details,state,qty,amount) "
    "VALUES(NEW.rowid*8+2,NEW.company,2,NEW.ref,NEW.title,'',NEW.qty,NEW.price);END;"
    "CREATE TRIGGER search_receipt AFTER INSERT ON receipt BEGIN INSERT INTO "
    "search_fts(rowid,company,kind,ref,details,state,qty,amount) "
    "VALUES(NEW.rowid*8+3,NEW.company,3,NEW.ref,NEW.po,'',NEW.qty,'');END;"
    "CREATE TRIGGER search_invoice AFTER INSERT ON invoice BEGIN INSERT INTO "
    "search_fts(rowid,company,kind,ref,details,state,qty,amount) "
    "VALUES(NEW.rowid*8+4,NEW.company,4,NEW.ref,NEW.po,'',NEW.qty,NEW.price);END;"
    "CREATE TRIGGER search_journal AFTER INSERT ON journal BEGIN INSERT INTO "
    "search_fts(rowid,company,kind,ref,details,state,qty,amount) "
    "VALUES(NEW.rowid*8+5,NEW.company,5,NEW.ref,NEW.debit||' / '||NEW.credit,'','',NEW.amount);END;",

    /* Access control. Default deny: a user may act only through a role granted for the
       company, or for every company ('*'). Roles and their permissions are product
       configuration, not data. */
    "CREATE TABLE users(name TEXT PRIMARY KEY CHECK(length(name) BETWEEN 1 AND 96),"
    "display TEXT NOT NULL DEFAULT '',active INTEGER NOT NULL DEFAULT 1 CHECK(active IN(0,1)));"
    "CREATE TABLE roles(name TEXT PRIMARY KEY);"
    "CREATE TABLE role_permissions(role TEXT NOT NULL REFERENCES roles(name),module TEXT NOT NULL,"
    "action TEXT NOT NULL,PRIMARY KEY(role,module,action)) WITHOUT ROWID;"
    "CREATE TABLE user_roles(user TEXT NOT NULL REFERENCES users(name),company TEXT NOT NULL,"
    "role TEXT NOT NULL REFERENCES roles(name),PRIMARY KEY(user,company,role)) WITHOUT ROWID;"
    "INSERT INTO roles VALUES('admin'),('clerk'),('approver'),('viewer');"
    "INSERT INTO role_permissions VALUES"
    "('admin','workspace','create_company'),('admin','workspace','manage_users'),"
    "('admin','records','view'),('admin','records','create'),"
    "('admin','purchasing','view'),('admin','purchasing','create'),"
    "('admin','purchasing','approve'),('admin','accounts','view'),('admin','accounts','post'),"
    "('clerk','records','view'),('clerk','records','create'),('clerk','purchasing','view'),"
    "('clerk','purchasing','create'),('clerk','accounts','view'),"
    "('approver','records','view'),('approver','purchasing','view'),"
    "('approver','purchasing','approve'),('approver','accounts','view'),"
    "('approver','accounts','post'),"
    "('viewer','records','view'),('viewer','purchasing','view'),('viewer','accounts','view');",

    /* Receipts and supplier invoices wait here until a different user approves them;
       approval posts them through the purchasing core in the same transaction. */
    "CREATE TABLE pending_documents(company TEXT NOT NULL REFERENCES company(code),"
    "kind TEXT NOT NULL CHECK(kind IN('RECEIPT','INVOICE')),ref TEXT NOT NULL,po TEXT NOT NULL,"
    "posting_date TEXT NOT NULL,qty INTEGER NOT NULL CHECK(qty>0),"
    "unit_price_halalas INTEGER NOT NULL CHECK(unit_price_halalas>=0),"
    "created_by TEXT NOT NULL REFERENCES users(name),"
    "created_at TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')),"
    "approved_by TEXT REFERENCES users(name),approved_at TEXT,"
    "CHECK(approved_by IS NULL OR approved_by<>created_by),PRIMARY KEY(company,kind,ref),"
    "FOREIGN KEY(company,po) REFERENCES po(company,ref));"
    "CREATE INDEX pending_open ON pending_documents(company,kind,ref) WHERE approved_by IS NULL;"
    "CREATE TRIGGER pending_sealed BEFORE UPDATE ON pending_documents WHEN OLD.approved_by IS NOT "
    "NULL OR NEW.created_by<>OLD.created_by OR NEW.qty<>OLD.qty OR "
    "NEW.unit_price_halalas<>OLD.unit_price_halalas BEGIN SELECT RAISE(ABORT,'APPROVED');END;"
    "CREATE TRIGGER pending_delete BEFORE DELETE ON pending_documents BEGIN "
    "SELECT RAISE(ABORT,'RECORDED');END;",
    NULL};

/* Backfill for stores created before the extension existed. */
static const char ext_backfill_sql[] =
    "INSERT INTO po_open SELECT p.company,p.ref,r.q,coalesce(i.q,0) FROM po p "
    "JOIN (SELECT company,po,sum(qty) q FROM receipt GROUP BY 1,2) r ON r.company=p.company AND "
    "r.po=p.ref LEFT JOIN (SELECT company,po,sum(qty) q FROM invoice GROUP BY 1,2) i ON "
    "i.company=p.company AND i.po=p.ref WHERE r.q>coalesce(i.q,0);"
    "INSERT INTO kpi_summary SELECT '',0,count(*) FROM company;"
    "INSERT INTO kpi_summary SELECT company,1,count(*) FROM contract GROUP BY company;"
    "INSERT INTO kpi_summary SELECT '',1,count(*) FROM contract;"
    "INSERT INTO kpi_summary SELECT company,2,count(*) FROM po GROUP BY company;"
    "INSERT INTO kpi_summary SELECT '',2,count(*) FROM po;"
    "INSERT INTO kpi_summary SELECT company,3,count(*) FROM receipt GROUP BY company;"
    "INSERT INTO kpi_summary SELECT '',3,count(*) FROM receipt;"
    "INSERT INTO kpi_summary SELECT company,4,count(*) FROM invoice GROUP BY company;"
    "INSERT INTO kpi_summary SELECT '',4,count(*) FROM invoice;"
    "INSERT INTO kpi_summary SELECT company,5,count(*) FROM journal GROUP BY company;"
    "INSERT INTO kpi_summary SELECT '',5,count(*) FROM journal;"
    "INSERT INTO kpi_summary SELECT company,6,count(*) FROM event WHERE company IS NOT NULL "
    "GROUP BY company;"
    "INSERT INTO kpi_summary SELECT '',6,count(*) FROM event;"
    "INSERT INTO kpi_summary SELECT company,7,count(DISTINCT ref) FROM event WHERE company IS NOT "
    "NULL GROUP BY company;"
    "INSERT INTO account_balance SELECT company,coalesce(account_code,account_text),"
    "sum(debit_halalas-credit_halalas) FROM journal_lines GROUP BY 1,2;"
    "INSERT INTO search_fts(rowid,company,kind,ref,details,state,qty,amount) "
    "SELECT rowid*8+1,company,1,ref,title,state,'',value FROM contract;"
    "INSERT INTO search_fts(rowid,company,kind,ref,details,state,qty,amount) "
    "SELECT rowid*8+2,company,2,ref,title,'',qty,price FROM po;"
    "INSERT INTO search_fts(rowid,company,kind,ref,details,state,qty,amount) "
    "SELECT rowid*8+3,company,3,ref,po,'',qty,'' FROM receipt;"
    "INSERT INTO search_fts(rowid,company,kind,ref,details,state,qty,amount) "
    "SELECT rowid*8+4,company,4,ref,po,'',qty,price FROM invoice;"
    "INSERT INTO search_fts(rowid,company,kind,ref,details,state,qty,amount) "
    "SELECT rowid*8+5,company,5,ref,debit||' / '||credit,'','',amount FROM journal;";
#endif
