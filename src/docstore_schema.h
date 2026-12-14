#ifndef NATIVE_ERP_DOCSTORE_SCHEMA_H
#define NATIVE_ERP_DOCSTORE_SCHEMA_H
/* Documents attached to company records. Version rows and approvals are append-only; file
   bytes live outside the database, named by their SHA-256 (<store>.blobs/<2 hex>/<64 hex>). */
static const char *const docstore_schema_sql[] = {
    "CREATE TABLE documents(id INTEGER PRIMARY KEY,company_id TEXT NOT NULL REFERENCES company(code),"
    "title TEXT NOT NULL CHECK(length(title) BETWEEN 1 AND 200),mime TEXT NOT NULL CHECK(mime IN("
    "'application/vnd.openxmlformats-officedocument.wordprocessingml.document',"
    "'application/vnd.openxmlformats-officedocument.spreadsheetml.sheet',"
    "'application/vnd.openxmlformats-officedocument.presentationml.presentation',"
    "'application/pdf')),current_version_id INTEGER REFERENCES document_versions(id),"
    "created_by TEXT NOT NULL REFERENCES users(name),"
    "created_at TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')),"
    "state TEXT NOT NULL DEFAULT 'PENDING' CHECK(state IN('PENDING','APPROVED')));"
    "CREATE INDEX documents_company ON documents(company_id,id);"
    "CREATE INDEX documents_recent ON documents(company_id,current_version_id);"
    "CREATE INDEX documents_creator ON documents(company_id,created_by,id);"
    "CREATE TRIGGER documents_fixed BEFORE UPDATE OF id,company_id,title,mime,created_by,created_at "
    "ON documents BEGIN SELECT RAISE(ABORT,'DOCUMENT_IMMUTABLE');END;"
    "CREATE TRIGGER documents_delete BEFORE DELETE ON documents BEGIN "
    "SELECT RAISE(ABORT,'DOCUMENT_IMMUTABLE');END;",

    "CREATE TABLE document_versions(id INTEGER PRIMARY KEY,"
    "document_id INTEGER NOT NULL REFERENCES documents(id),"
    "sha256 TEXT NOT NULL CHECK(length(sha256)=64 AND sha256 NOT GLOB '*[^0-9a-f]*'),"
    "size INTEGER NOT NULL CHECK(typeof(size)='integer' AND size>=0),stored_path TEXT NOT NULL,"
    "created_by TEXT NOT NULL REFERENCES users(name),"
    "created_at TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')));"
    "CREATE INDEX document_versions_document ON document_versions(document_id,id);"
    "CREATE TRIGGER document_versions_update BEFORE UPDATE ON document_versions BEGIN "
    "SELECT RAISE(ABORT,'VERSION_IMMUTABLE');END;"
    "CREATE TRIGGER document_versions_delete BEFORE DELETE ON document_versions BEGIN "
    "SELECT RAISE(ABORT,'VERSION_IMMUTABLE');END;"
    /* Maker-checker is decided in docstore.c; the trigger refuses a bypass of the C path. */
    "CREATE TABLE document_approvals(version_id INTEGER PRIMARY KEY REFERENCES document_versions(id),"
    "approved_by TEXT NOT NULL REFERENCES users(name),"
    "approved_at TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')));"
    "CREATE TRIGGER document_approvals_checker BEFORE INSERT ON document_approvals WHEN "
    "NEW.approved_by=(SELECT created_by FROM document_versions WHERE id=NEW.version_id) BEGIN "
    "SELECT RAISE(ABORT,'MAKER_CHECKER');END;"
    "CREATE TRIGGER document_approvals_update BEFORE UPDATE ON document_approvals BEGIN "
    "SELECT RAISE(ABORT,'APPROVAL_IMMUTABLE');END;"
    "CREATE TRIGGER document_approvals_delete BEFORE DELETE ON document_approvals BEGIN "
    "SELECT RAISE(ABORT,'APPROVAL_IMMUTABLE');END;",

    "CREATE TABLE document_links(document_id INTEGER NOT NULL REFERENCES documents(id),"
    "record_type TEXT NOT NULL CHECK(record_type IN('contract','po','receipt','invoice','asset')),"
    "record_id TEXT NOT NULL CHECK(length(record_id) BETWEEN 1 AND 96),"
    "linked_by TEXT NOT NULL REFERENCES users(name),"
    "linked_at TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')),"
    "PRIMARY KEY(document_id,record_type,record_id)) WITHOUT ROWID;"
    "CREATE INDEX document_links_record ON document_links(record_type,record_id,document_id);"
    "CREATE TABLE document_shares(document_id INTEGER NOT NULL REFERENCES documents(id),"
    "principal_kind TEXT NOT NULL CHECK(principal_kind IN('user','role')),"
    "principal TEXT NOT NULL CHECK(length(principal) BETWEEN 1 AND 96),"
    "permission TEXT NOT NULL CHECK(permission IN('view','comment','edit','approve')),"
    "expires_at TEXT,granted_by TEXT NOT NULL REFERENCES users(name),"
    "granted_at TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')),"
    "PRIMARY KEY(document_id,principal_kind,principal)) WITHOUT ROWID;"
    "CREATE INDEX document_shares_principal ON document_shares(principal_kind,principal,document_id);"
    /* File-host tokens: only the SHA-256 of the bearer value is stored. */
    "CREATE TABLE document_tokens(token_hash TEXT PRIMARY KEY,"
    "document_id INTEGER NOT NULL REFERENCES documents(id),user TEXT NOT NULL REFERENCES users(name),"
    "permission TEXT NOT NULL CHECK(permission IN('view','comment','edit','approve')),"
    "expires_at INTEGER NOT NULL) WITHOUT ROWID;"
    "CREATE INDEX document_tokens_expiry ON document_tokens(expires_at);"
    "CREATE VIRTUAL TABLE documents_fts USING fts5(title,content='documents',content_rowid='id',"
    "tokenize='trigram');"
    "CREATE TRIGGER documents_fts_insert AFTER INSERT ON documents BEGIN "
    "INSERT INTO documents_fts(rowid,title) VALUES(NEW.id,NEW.title);END;",
    NULL};

/* Role grants for the documents module (product configuration, not data). */
static const char docstore_roles_sql[] =
    "INSERT OR IGNORE INTO role_permissions VALUES"
    "('admin','documents','view'),('admin','documents','create'),('admin','documents','approve'),"
    "('clerk','documents','view'),('clerk','documents','create'),"
    "('approver','documents','view'),('approver','documents','approve'),"
    "('viewer','documents','view');";
#endif
