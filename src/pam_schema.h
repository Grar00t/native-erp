#ifndef NATIVE_ERP_PAM_SCHEMA_H
#define NATIVE_ERP_PAM_SCHEMA_H
/* Property and Asset Management (PAM) register and its workflow records. The register mirrors
   the department tag spreadsheets column for column; values are kept as entered and reviewed
   values are stored beside them, never over them. A scan never changes the register: only a
   transfer recorded as posted to Oracle moves an asset (pam_custody). Queue counts live in
   pam_summary and are maintained by the triggers below in the same transaction as the change. */
/* Route counters let incoming departments see transfer counts without counting records on
   screen open. A route is selected once even when the caller belongs to both departments. */
static const char pam_transfer_summary_schema_sql[] =
    "CREATE TABLE pam_transfer_summary(company TEXT NOT NULL,origin_department TEXT NOT NULL,"
    "destination_department TEXT NOT NULL,queue TEXT NOT NULL CHECK(queue IN('transfers','ready')),"
    "n INTEGER NOT NULL CHECK(typeof(n)='integer'),updated_at TEXT NOT NULL,"
    "PRIMARY KEY(company,origin_department,destination_department,queue)) WITHOUT ROWID;"
    "CREATE TRIGGER pam_route_sum_insert AFTER INSERT ON pam_transfer BEGIN "
    "INSERT INTO pam_transfer_summary SELECT NEW.company,NEW.department,l.department,q,n,"
    "strftime('%Y-%m-%dT%H:%M:%fZ','now') FROM pam_location l JOIN "
    "(SELECT 'transfers' q,(NEW.state='SUBMITTED') n UNION ALL SELECT 'ready',"
    "(NEW.state IN('APPROVED','FAILED') AND NEW.move_type='PERMANENT')) "
    "WHERE l.company=NEW.company AND l.s_loc=NEW.to_s_loc AND n<>0 "
    "ON CONFLICT DO UPDATE SET n=n+excluded.n,updated_at=excluded.updated_at;END;"
    "CREATE TRIGGER pam_route_sum_update AFTER UPDATE OF state ON pam_transfer "
    "WHEN OLD.state<>NEW.state BEGIN "
    "INSERT INTO pam_transfer_summary SELECT NEW.company,NEW.department,l.department,q,n,"
    "strftime('%Y-%m-%dT%H:%M:%fZ','now') FROM pam_location l JOIN "
    "(SELECT 'transfers' q,(NEW.state='SUBMITTED')-(OLD.state='SUBMITTED') n "
    "UNION ALL SELECT 'ready',(NEW.state IN('APPROVED','FAILED') AND "
    "NEW.move_type='PERMANENT')-(OLD.state IN('APPROVED','FAILED') AND "
    "OLD.move_type='PERMANENT')) WHERE l.company=NEW.company AND l.s_loc=NEW.to_s_loc AND n<>0 "
    "ON CONFLICT DO UPDATE SET n=n+excluded.n,updated_at=excluded.updated_at;END;";
static const char pam_transfer_summary_backfill_sql[] =
    "INSERT INTO pam_transfer_summary SELECT t.company,t.department,l.department,"
    "CASE WHEN t.state='SUBMITTED' THEN 'transfers' ELSE 'ready' END,sum(1),"
    "strftime('%Y-%m-%dT%H:%M:%fZ','now') FROM pam_transfer t JOIN pam_location l ON "
    "l.company=t.company AND l.s_loc=t.to_s_loc WHERE t.state='SUBMITTED' OR "
    "(t.state IN('APPROVED','FAILED') AND t.move_type='PERMANENT') GROUP BY 1,2,3,4;";

/* Page figures are stored counters, not correlated counts over the register or batch lines. */
static const char pam_lookup_summary_schema_sql[] =
    "CREATE TABLE pam_lookup_summary(company TEXT NOT NULL,department TEXT NOT NULL,"
    "kind TEXT NOT NULL,raw TEXT NOT NULL,n INTEGER NOT NULL CHECK(typeof(n)='integer'),"
    "updated_at TEXT NOT NULL,PRIMARY KEY(company,kind,raw,department)) WITHOUT ROWID;"
    "CREATE TRIGGER pam_lookup_sum_insert AFTER INSERT ON pam_asset BEGIN "
    "INSERT INTO pam_lookup_summary VALUES(NEW.company,NEW.department,'MANUFACTURER',"
    "NEW.manufacturer_raw,1,strftime('%Y-%m-%dT%H:%M:%fZ','now')) ON CONFLICT DO UPDATE "
    "SET n=n+1,updated_at=excluded.updated_at;"
    "INSERT INTO pam_lookup_summary VALUES(NEW.company,NEW.department,'MLOC',"
    "NEW.m_loc_raw,1,strftime('%Y-%m-%dT%H:%M:%fZ','now')) ON CONFLICT DO UPDATE "
    "SET n=n+1,updated_at=excluded.updated_at;END;";
static const char pam_lookup_summary_backfill_sql[] =
    "INSERT INTO pam_lookup_summary SELECT company,department,'MANUFACTURER',manufacturer_raw,"
    "sum(1),strftime('%Y-%m-%dT%H:%M:%fZ','now') FROM pam_asset GROUP BY 1,2,4;"
    "INSERT INTO pam_lookup_summary SELECT company,department,'MLOC',m_loc_raw,"
    "sum(1),strftime('%Y-%m-%dT%H:%M:%fZ','now') FROM pam_asset GROUP BY 1,2,4;";
static const char pam_batch_summary_schema_sql[] =
    "CREATE TABLE pam_batch_summary(batch INTEGER NOT NULL REFERENCES pam_batch(id),"
    "company TEXT NOT NULL,origin_department TEXT NOT NULL,destination_department TEXT NOT NULL,"
    "status TEXT NOT NULL,n INTEGER NOT NULL CHECK(typeof(n)='integer'),updated_at TEXT NOT NULL,"
    "PRIMARY KEY(batch,origin_department,destination_department,status)) WITHOUT ROWID;"
    "CREATE TRIGGER pam_batch_sum_insert AFTER INSERT ON pam_batch_line BEGIN "
    "INSERT INTO pam_batch_summary SELECT NEW.batch,t.company,t.department,l.department,NEW.status,"
    "1,strftime('%Y-%m-%dT%H:%M:%fZ','now') FROM pam_transfer t JOIN pam_location l ON "
    "l.company=t.company AND l.s_loc=t.to_s_loc WHERE t.id=NEW.transfer "
    "ON CONFLICT DO UPDATE SET n=n+1,updated_at=excluded.updated_at;END;"
    "CREATE TRIGGER pam_batch_sum_update AFTER UPDATE OF status ON pam_batch_line "
    "WHEN OLD.status<>NEW.status BEGIN "
    "INSERT INTO pam_batch_summary SELECT NEW.batch,t.company,t.department,l.department,OLD.status,"
    "-1,strftime('%Y-%m-%dT%H:%M:%fZ','now') FROM pam_transfer t JOIN pam_location l ON "
    "l.company=t.company AND l.s_loc=t.to_s_loc WHERE t.id=NEW.transfer "
    "ON CONFLICT DO UPDATE SET n=n+excluded.n,updated_at=excluded.updated_at;"
    "INSERT INTO pam_batch_summary SELECT NEW.batch,t.company,t.department,l.department,NEW.status,"
    "1,strftime('%Y-%m-%dT%H:%M:%fZ','now') FROM pam_transfer t JOIN pam_location l ON "
    "l.company=t.company AND l.s_loc=t.to_s_loc WHERE t.id=NEW.transfer "
    "ON CONFLICT DO UPDATE SET n=n+1,updated_at=excluded.updated_at;END;";
static const char pam_batch_summary_backfill_sql[] =
    "INSERT INTO pam_batch_summary SELECT b.batch,t.company,t.department,l.department,b.status,"
    "sum(1),strftime('%Y-%m-%dT%H:%M:%fZ','now') FROM pam_batch_line b JOIN pam_transfer t ON "
    "t.id=b.transfer JOIN pam_location l ON l.company=t.company AND l.s_loc=t.to_s_loc "
    "GROUP BY 1,2,3,4,5;";

static const char *const pam_schema_sql[] = {
    "CREATE TABLE pam_department(company TEXT NOT NULL REFERENCES company(code),"
    "code TEXT NOT NULL CHECK(length(code) BETWEEN 1 AND 32),name_en TEXT NOT NULL,"
    "name_ar TEXT NOT NULL,PRIMARY KEY(company,code)) WITHOUT ROWID;"
    "CREATE TABLE pam_location(company TEXT NOT NULL,s_loc TEXT NOT NULL,m_loc TEXT NOT NULL,"
    "department TEXT NOT NULL,custodian TEXT NOT NULL REFERENCES users(name),"
    "PRIMARY KEY(company,s_loc),FOREIGN KEY(company,department) REFERENCES "
    "pam_department(company,code)) WITHOUT ROWID;",
    "CREATE TABLE pam_member(company TEXT NOT NULL,department TEXT NOT NULL,"
    "user TEXT NOT NULL REFERENCES users(name),role TEXT NOT NULL CHECK(role IN('custodian',"
    "'inventory','pam_admin','approver','viewer')),PRIMARY KEY(company,department,user),"
    "FOREIGN KEY(company,department) REFERENCES pam_department(company,code)) WITHOUT ROWID;"
    "CREATE INDEX pam_member_user ON pam_member(company,user,department);",

    "CREATE TABLE pam_asset(id INTEGER PRIMARY KEY,company TEXT NOT NULL,department TEXT NOT NULL,"
    "tag TEXT,tag_raw TEXT NOT NULL,stock_no TEXT NOT NULL,description TEXT NOT NULL,"
    "hr TEXT NOT NULL,serial TEXT,serial_raw TEXT NOT NULL,serial_reason TEXT NOT NULL DEFAULT '',"
    "manufacturer_raw TEXT NOT NULL,cc TEXT NOT NULL,po TEXT NOT NULL,cost_raw TEXT NOT NULL,"
    "cost_halalas INTEGER CHECK(cost_halalas IS NULL OR (typeof(cost_halalas)='integer' AND "
    "cost_halalas>=0)),m_loc_raw TEXT NOT NULL,s_loc_raw TEXT NOT NULL,s_loc TEXT NOT NULL,"
    "date_received_raw TEXT NOT NULL,date_received TEXT,date_raw TEXT NOT NULL,date TEXT,"
    "cat TEXT NOT NULL,month TEXT NOT NULL,remarks TEXT NOT NULL,source_file TEXT NOT NULL,"
    "source_row INTEGER NOT NULL CHECK(typeof(source_row)='integer' AND source_row>0),"
    "retired_ref TEXT,CHECK(tag IS NULL OR length(tag)>0),"
    "FOREIGN KEY(company,department) REFERENCES pam_department(company,code));"
    "CREATE UNIQUE INDEX pam_asset_tag ON pam_asset(company,tag) WHERE tag IS NOT NULL;"
    "CREATE INDEX pam_asset_serial ON pam_asset(company,serial) WHERE serial IS NOT NULL;"
    "CREATE INDEX pam_asset_sloc ON pam_asset(company,s_loc,tag);"
    "CREATE INDEX pam_asset_po ON pam_asset(company,po);"
    "CREATE INDEX pam_asset_dept ON pam_asset(company,department,id);"
    "CREATE UNIQUE INDEX pam_asset_source ON pam_asset(company,source_file,source_row);"
    "CREATE TRIGGER pam_asset_frozen BEFORE UPDATE OF company,department,tag_raw,stock_no,"
    "description,hr,serial_raw,manufacturer_raw,cc,po,cost_raw,m_loc_raw,s_loc_raw,"
    "date_received_raw,date_raw,cat,month,remarks,source_file,source_row ON pam_asset BEGIN "
    "SELECT RAISE(ABORT,'AS_ENTERED');END;"
    "CREATE TRIGGER pam_asset_delete BEFORE DELETE ON pam_asset BEGIN "
    "SELECT RAISE(ABORT,'RECORDED');END;",

    /* Reviewed lookups: one decision per distinct as-entered value. */
    "CREATE TABLE pam_lookup(company TEXT NOT NULL,kind TEXT NOT NULL CHECK(kind "
    "IN('MANUFACTURER','MLOC')),raw TEXT NOT NULL,canonical TEXT NOT NULL DEFAULT '',"
    "state TEXT NOT NULL DEFAULT 'PENDING' CHECK(state IN('PENDING','APPROVED')),"
    "reviewed_by TEXT REFERENCES users(name),reviewed_at TEXT,"
    "CHECK(state='PENDING' OR (length(canonical)>0 AND reviewed_by IS NOT NULL)),"
    "PRIMARY KEY(company,kind,raw));"
    "CREATE INDEX pam_lookup_pending ON pam_lookup(company,kind,raw) WHERE state='PENDING';",

    /* Row-level data-quality flags (rules DQ1, DQ4, DQ5, DQ6). */
    "CREATE TABLE pam_flag(asset INTEGER NOT NULL REFERENCES pam_asset(id),rule TEXT NOT NULL "
    "CHECK(rule IN('SLOC_FORMAT','SLOC_UNKNOWN','ZERO_COST_BUNDLED','UNTAGGED','NO_SERIAL_REASON',"
    "'COST_UNPARSED','DATE_RECEIVED_UNPARSED','DATE_UNPARSED')),company TEXT NOT NULL,department TEXT NOT NULL,detail TEXT NOT NULL,"
    "state TEXT NOT NULL DEFAULT 'OPEN' CHECK(state IN('OPEN','RESOLVED')),decision TEXT,"
    "resolved_by TEXT REFERENCES users(name),resolved_at TEXT,PRIMARY KEY(asset,rule));"
    "CREATE INDEX pam_flag_open ON pam_flag(company,department,asset) WHERE state='OPEN';",

    "CREATE TABLE pam_session(id INTEGER PRIMARY KEY,company TEXT NOT NULL,s_loc TEXT NOT NULL,"
    "started_by TEXT NOT NULL REFERENCES users(name),started_at TEXT NOT NULL,"
    "closed_by TEXT REFERENCES users(name),closed_at TEXT,"
    "FOREIGN KEY(company,s_loc) REFERENCES pam_location(company,s_loc));"
    "CREATE UNIQUE INDEX pam_session_open ON pam_session(company,s_loc) WHERE closed_at IS NULL;"
    "CREATE TABLE pam_scan(session INTEGER NOT NULL REFERENCES pam_session(id),tag TEXT NOT NULL,"
    "scanned_by TEXT NOT NULL REFERENCES users(name),scanned_at TEXT NOT NULL,"
    "device TEXT NOT NULL,PRIMARY KEY(session,tag)) WITHOUT ROWID;",

    "CREATE TABLE pam_exception(id INTEGER PRIMARY KEY,company TEXT NOT NULL,"
    "department TEXT NOT NULL,kind TEXT NOT NULL CHECK(kind IN('LOCATION_MISMATCH','NOT_FOUND',"
    "'NOT_IN_REGISTER')),tag TEXT NOT NULL,session INTEGER NOT NULL REFERENCES pam_session(id),"
    "oracle_s_loc TEXT NOT NULL,scanned_s_loc TEXT NOT NULL,scanned_by TEXT NOT NULL,"
    "scanned_at TEXT NOT NULL,state TEXT NOT NULL DEFAULT 'OPEN' CHECK(state IN('OPEN',"
    "'VERIFYING','CONVERTED','CLOSED_TEMPORARY','CLOSED_ERROR')),"
    "verified_by TEXT REFERENCES users(name),reason TEXT NOT NULL DEFAULT '',transfer INTEGER,"
    "CHECK(verified_by IS NULL OR verified_by<>scanned_by));"
    "CREATE INDEX pam_exception_open ON pam_exception(company,department,id) WHERE state "
    "IN('OPEN','VERIFYING');",

    "CREATE TABLE pam_transfer(id INTEGER PRIMARY KEY,company TEXT NOT NULL,"
    "department TEXT NOT NULL,asset INTEGER NOT NULL REFERENCES pam_asset(id),tag TEXT NOT NULL,"
    "from_s_loc TEXT NOT NULL,to_s_loc TEXT NOT NULL,move_type TEXT NOT NULL CHECK(move_type "
    "IN('PERMANENT','TEMPORARY')),return_date TEXT,reason TEXT NOT NULL CHECK(length(reason)>0),"
    "requested_by TEXT NOT NULL REFERENCES users(name),requested_at TEXT NOT NULL,"
    "origin_custodian TEXT NOT NULL,dest_custodian TEXT NOT NULL,"
    "origin_state TEXT NOT NULL DEFAULT 'PENDING' CHECK(origin_state IN('PENDING','APPROVED',"
    "'REJECTED')),origin_by TEXT,origin_at TEXT,"
    "dest_state TEXT NOT NULL DEFAULT 'PENDING' CHECK(dest_state IN('PENDING','APPROVED',"
    "'REJECTED')),dest_by TEXT,dest_at TEXT,decision_note TEXT NOT NULL DEFAULT '',"
    "state TEXT NOT NULL DEFAULT 'SUBMITTED' CHECK(state IN('SUBMITTED','APPROVED','REJECTED',"
    "'WITHDRAWN','IN_BATCH','POSTED','FAILED')),exception INTEGER REFERENCES pam_exception(id),"
    "CHECK(from_s_loc<>to_s_loc),CHECK(move_type='PERMANENT' OR return_date IS NOT NULL),"
    "CHECK(origin_by IS NULL OR (origin_by=origin_custodian AND origin_by<>requested_by)),"
    "CHECK(dest_by IS NULL OR (dest_by=dest_custodian AND dest_by<>requested_by)),"
    "CHECK(state NOT IN('IN_BATCH','POSTED','FAILED') OR move_type='PERMANENT'));"
    "CREATE UNIQUE INDEX pam_transfer_live ON pam_transfer(asset) WHERE state "
    "IN('SUBMITTED','APPROVED','IN_BATCH');"
    "CREATE INDEX pam_transfer_origin ON pam_transfer(company,origin_custodian,id) WHERE "
    "state='SUBMITTED' AND origin_state='PENDING';"
    "CREATE INDEX pam_transfer_dest ON pam_transfer(company,dest_custodian,id) WHERE "
    "state='SUBMITTED' AND dest_state='PENDING';"
    "CREATE INDEX pam_transfer_ready ON pam_transfer(company,department,id) WHERE "
    "state IN('APPROVED','FAILED') AND move_type='PERMANENT';",

    "CREATE TABLE pam_batch(id INTEGER PRIMARY KEY,company TEXT NOT NULL,method TEXT NOT NULL "
    "CHECK(method IN('WORKBENCH','MASS','API')),created_by TEXT NOT NULL REFERENCES users(name),"
    "created_at TEXT NOT NULL,locked_at TEXT,state TEXT NOT NULL DEFAULT 'DRAFT' CHECK(state "
    "IN('DRAFT','LOCKED','COMPLETED')));"
    "CREATE TABLE pam_batch_line(batch INTEGER NOT NULL REFERENCES pam_batch(id),"
    "transfer INTEGER NOT NULL REFERENCES pam_transfer(id),status TEXT NOT NULL DEFAULT 'READY' "
    "CHECK(status IN('READY','POSTED','FAILED','SKIPPED')),oracle_ref TEXT NOT NULL DEFAULT '',"
    "message TEXT NOT NULL DEFAULT '',recorded_by TEXT REFERENCES users(name),recorded_at TEXT,"
    "CHECK(status<>'POSTED' OR length(oracle_ref)>0),CHECK(status<>'FAILED' OR "
    "length(message)>0),PRIMARY KEY(batch,transfer)) WITHOUT ROWID;"
    "CREATE UNIQUE INDEX pam_batch_line_live ON pam_batch_line(transfer) WHERE status "
    "IN('READY','POSTED');"
    "CREATE TABLE pam_custody(asset INTEGER NOT NULL REFERENCES pam_asset(id),"
    "transfer INTEGER NOT NULL REFERENCES pam_transfer(id),from_s_loc TEXT NOT NULL,"
    "to_s_loc TEXT NOT NULL,oracle_ref TEXT NOT NULL,recorded_at TEXT NOT NULL,"
    "PRIMARY KEY(asset,transfer)) WITHOUT ROWID;"
    "CREATE TABLE pam_document(asset INTEGER NOT NULL REFERENCES pam_asset(id),kind TEXT NOT NULL "
    "CHECK(kind IN('TRANSFER','DISPOSAL')),path TEXT NOT NULL CHECK(length(path)>0),"
    "sha256 TEXT NOT NULL CHECK(length(sha256)=64),added_by TEXT NOT NULL REFERENCES users(name),"
    "added_at TEXT NOT NULL);"
    "CREATE INDEX pam_document_asset ON pam_document(asset);",

    "CREATE TABLE pam_disposal(id INTEGER PRIMARY KEY,company TEXT NOT NULL,"
    "department TEXT NOT NULL,asset INTEGER NOT NULL REFERENCES pam_asset(id),"
    "reason TEXT NOT NULL CHECK(length(reason)>0),requested_by TEXT NOT NULL REFERENCES "
    "users(name),requested_at TEXT NOT NULL,decided_by TEXT REFERENCES users(name),"
    "decided_at TEXT,decision_note TEXT NOT NULL DEFAULT '',oracle_ref TEXT,"
    "removed_by TEXT REFERENCES users(name),removed_at TEXT,state TEXT NOT NULL DEFAULT "
    "'SUBMITTED' CHECK(state IN('SUBMITTED','APPROVED','REJECTED','REMOVED')),"
    "CHECK(decided_by IS NULL OR decided_by<>requested_by),"
    "CHECK(state<>'REMOVED' OR length(oracle_ref)>0));"
    "CREATE UNIQUE INDEX pam_disposal_live ON pam_disposal(asset) WHERE state "
    "IN('SUBMITTED','APPROVED');",

    /* Queue counts. Each trigger adds +1/-1 when a row enters or leaves a queue. */
    "CREATE TABLE pam_summary(company TEXT NOT NULL,department TEXT NOT NULL,queue TEXT NOT NULL,"
    "n INTEGER NOT NULL CHECK(typeof(n)='integer'),updated_at TEXT NOT NULL,"
    "PRIMARY KEY(company,department,queue)) WITHOUT ROWID;"
    "CREATE TRIGGER pam_sum_asset AFTER INSERT ON pam_asset BEGIN INSERT INTO pam_summary "
    "VALUES(NEW.company,NEW.department,'assets',1,strftime('%Y-%m-%dT%H:%M:%fZ','now')) ON "
    "CONFLICT DO UPDATE SET n=n+1,updated_at=excluded.updated_at;END;"
    "CREATE TRIGGER pam_sum_retire AFTER UPDATE OF retired_ref ON pam_asset WHEN "
    "OLD.retired_ref IS NULL AND NEW.retired_ref IS NOT NULL BEGIN UPDATE pam_summary SET "
    "n=n-1,updated_at=strftime('%Y-%m-%dT%H:%M:%fZ','now') WHERE company=NEW.company AND "
    "department=NEW.department AND queue='assets';END;"
    "CREATE TRIGGER pam_sum_flag_in AFTER INSERT ON pam_flag WHEN NEW.state='OPEN' BEGIN INSERT "
    "INTO pam_summary VALUES(NEW.company,NEW.department,'flag.'||NEW.rule,1,"
    "strftime('%Y-%m-%dT%H:%M:%fZ','now')) ON CONFLICT DO UPDATE SET n=n+1,"
    "updated_at=excluded.updated_at;END;"
    "CREATE TRIGGER pam_sum_flag_up AFTER UPDATE OF state ON pam_flag WHEN OLD.state<>NEW.state "
    "BEGIN INSERT INTO pam_summary VALUES(NEW.company,NEW.department,'flag.'||NEW.rule,"
    "CASE NEW.state WHEN 'OPEN' THEN 1 ELSE -1 END,strftime('%Y-%m-%dT%H:%M:%fZ','now')) ON "
    "CONFLICT DO UPDATE SET n=n+excluded.n,updated_at=excluded.updated_at;END;"
    "CREATE TRIGGER pam_sum_exc_in AFTER INSERT ON pam_exception BEGIN INSERT INTO pam_summary "
    "VALUES(NEW.company,NEW.department,'exceptions',1,strftime('%Y-%m-%dT%H:%M:%fZ','now')) ON "
    "CONFLICT DO UPDATE SET n=n+1,updated_at=excluded.updated_at;END;"
    "CREATE TRIGGER pam_sum_exc_up AFTER UPDATE OF state ON pam_exception WHEN "
    "(OLD.state IN('OPEN','VERIFYING'))<>(NEW.state IN('OPEN','VERIFYING')) BEGIN INSERT INTO "
    "pam_summary VALUES(NEW.company,NEW.department,'exceptions',CASE WHEN NEW.state "
    "IN('OPEN','VERIFYING') THEN 1 ELSE -1 END,strftime('%Y-%m-%dT%H:%M:%fZ','now')) ON "
    "CONFLICT DO UPDATE SET n=n+excluded.n,updated_at=excluded.updated_at;END;"
    "CREATE TRIGGER pam_sum_tr_in AFTER INSERT ON pam_transfer BEGIN INSERT INTO pam_summary "
    "VALUES(NEW.company,NEW.department,'transfers',1,strftime('%Y-%m-%dT%H:%M:%fZ','now')) ON "
    "CONFLICT DO UPDATE SET n=n+1,updated_at=excluded.updated_at;END;"
    "CREATE TRIGGER pam_sum_tr_up AFTER UPDATE OF state ON pam_transfer WHEN OLD.state<>NEW.state "
    "BEGIN INSERT INTO pam_summary SELECT NEW.company,NEW.department,q,d,"
    "strftime('%Y-%m-%dT%H:%M:%fZ','now') FROM (SELECT 'transfers' q,(NEW.state='SUBMITTED')-"
    "(OLD.state='SUBMITTED') d UNION ALL SELECT 'ready',(NEW.state IN('APPROVED','FAILED') AND "
    "NEW.move_type='PERMANENT')-(OLD.state IN('APPROVED','FAILED') AND "
    "OLD.move_type='PERMANENT')) WHERE d<>0 ON CONFLICT DO UPDATE SET n=n+excluded.n,"
    "updated_at=excluded.updated_at;END;"
    "CREATE TRIGGER pam_sum_disp_in AFTER INSERT ON pam_disposal BEGIN INSERT INTO pam_summary "
    "VALUES(NEW.company,NEW.department,'disposals',1,strftime('%Y-%m-%dT%H:%M:%fZ','now')) ON "
    "CONFLICT DO UPDATE SET n=n+1,updated_at=excluded.updated_at;END;"
    "CREATE TRIGGER pam_sum_disp_up AFTER UPDATE OF state ON pam_disposal WHEN "
    "(OLD.state IN('SUBMITTED','APPROVED'))<>(NEW.state IN('SUBMITTED','APPROVED')) BEGIN "
    "INSERT INTO pam_summary VALUES(NEW.company,NEW.department,'disposals',CASE WHEN NEW.state "
    "IN('SUBMITTED','APPROVED') THEN 1 ELSE -1 END,strftime('%Y-%m-%dT%H:%M:%fZ','now')) ON "
    "CONFLICT DO UPDATE SET n=n+excluded.n,updated_at=excluded.updated_at;END;",
    pam_transfer_summary_schema_sql,
    pam_lookup_summary_schema_sql,
    pam_batch_summary_schema_sql,
    NULL};

/* Incremental pieces for stores that already have the first PAM schema. */
static const char pam_member_schema_sql[] =
    "CREATE TABLE IF NOT EXISTS pam_member(company TEXT NOT NULL,department TEXT NOT NULL,"
    "user TEXT NOT NULL REFERENCES users(name),role TEXT NOT NULL CHECK(role IN('custodian',"
    "'inventory','pam_admin','approver','viewer')),PRIMARY KEY(company,department,user),"
    "FOREIGN KEY(company,department) REFERENCES pam_department(company,code)) WITHOUT ROWID;"
    "CREATE INDEX IF NOT EXISTS pam_member_user ON pam_member(company,user,department);";
static const char pam_member_backfill_sql[] =
    "INSERT OR IGNORE INTO pam_member(company,department,user,role) "
    "SELECT company,department,user,CASE min(priority) WHEN 0 THEN 'pam_admin' WHEN 1 THEN "
    "'pam_admin' WHEN 2 THEN 'approver' WHEN 3 THEN 'inventory' WHEN 4 THEN 'custodian' ELSE "
    "'viewer' END FROM (SELECT d.company,d.code department,ur.user,CASE ur.role WHEN 'admin' "
    "THEN 0 WHEN 'pam_admin' THEN 1 WHEN 'approver' THEN 2 WHEN 'inventory' THEN 3 WHEN "
    "'custodian' THEN 4 ELSE 5 END priority FROM user_roles ur JOIN users u ON u.name=ur.user "
    "AND u.active=1 JOIN pam_department d ON (d.company=ur.company OR ur.company='*') WHERE "
    "ur.role IN('admin','custodian','inventory','pam_admin','approver','viewer')) GROUP BY "
    "company,department,user";
static const char pam_document_schema_sql[] =
    "CREATE TABLE IF NOT EXISTS pam_document(asset INTEGER NOT NULL REFERENCES pam_asset(id),"
    "kind TEXT NOT NULL CHECK(kind IN('TRANSFER','DISPOSAL')),path TEXT NOT NULL "
    "CHECK(length(path)>0),sha256 TEXT NOT NULL CHECK(length(sha256)=64),added_by TEXT NOT NULL "
    "REFERENCES users(name),added_at TEXT NOT NULL);"
    "CREATE INDEX IF NOT EXISTS pam_document_asset ON pam_document(asset);";

/* Roles and permissions for the PAM module, added to the product role table. */
static const char pam_roles_sql[] =
    "INSERT OR IGNORE INTO roles VALUES('custodian'),('inventory'),('pam_admin');"
    "INSERT OR IGNORE INTO role_permissions VALUES"
    "('admin','pam','view'),('admin','pam','admin'),('admin','pam','import'),"
    "('admin','pam','scan'),('admin','pam','verify'),('admin','pam','request'),"
    "('admin','pam','custody'),('admin','pam','post'),('admin','pam','review'),"
    "('admin','pam','receive'),('admin','pam','dispose_request'),"
    "('admin','pam','dispose_approve'),('admin','pam','dispose_remove'),"
    "('custodian','pam','view'),('custodian','pam','custody'),('custodian','pam','request'),"
    "('custodian','pam','dispose_request'),"
    "('inventory','pam','view'),('inventory','pam','scan'),('inventory','pam','verify'),"
    "('inventory','pam','request'),('inventory','pam','receive'),"
    "('inventory','pam','dispose_request'),"
    "('approver','pam','view'),('approver','pam','dispose_approve'),"
    "('pam_admin','pam','view'),('pam_admin','pam','admin'),('pam_admin','pam','import'),"
    "('pam_admin','pam','post'),('pam_admin','pam','review'),('pam_admin','pam','receive'),"
    "('pam_admin','pam','dispose_remove'),"
    "('viewer','pam','view');";
#endif
