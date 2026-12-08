#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
/* Documents: content-addressed versions, shares, record links, maker-checker approval and
   short-lived file-host tokens. Authorization is decided here; the UI only hides or disables. */
#include "docstore.h"
#include "access.h"
#include "audit.h"
#include "hash.h"
#include "json.h"
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define MAKE_DIR(p) _mkdir(p)
#define SYNC_FILE(f) _commit(_fileno(f))
#else
#include <unistd.h>
#define MAKE_DIR(p) mkdir(p, 0700)
#define SYNC_FILE(f) fsync(fileno(f))
#endif

#define MAX_BYTES ((int64_t)256 * 1024 * 1024)
#define NOW_TEXT "strftime('%Y-%m-%dT%H:%M:%SZ','now')"
#define NOW_SECONDS "CAST(strftime('%s','now') AS INTEGER)"
/* A share row `sh` that is live and addressed to :u directly or through a role on :c. */
#define SHARE_TO_USER                                                                              \
    "(sh.expires_at IS NULL OR sh.expires_at>" NOW_TEXT ") AND "                                  \
    "((sh.principal_kind='user' AND sh.principal=:u) OR (sh.principal_kind='role' AND "           \
    "sh.principal IN(SELECT ur.role FROM user_roles ur WHERE ur.user=:u AND "                     \
    "ur.company IN(:c,'*'))))"
#define ACTIVE_USER "EXISTS(SELECT 1 FROM users WHERE name=:u AND active=1)"

static int fail(Store *s, const char *message) {
    snprintf(s->error, sizeof s->error, "%s", message);
    return 0;
}
static int text_ok(const char *v, size_t limit) {
    return v && *v && strlen(v) <= limit;
}
static int deny(Store *s, const char *user, const char *company, const char *action, int64_t doc,
                const char *reason) {
    char ref[32];
    snprintf(ref, sizeof ref, "DOC-%lld", (long long)doc);
    return access_deny(s, user, company, "documents", action, doc > 0 ? ref : "-", reason);
}

/* Binds by name: pairs of (":name", type, value) where type is 't' text or 'i' int64,
   ended by NULL. Names the statement does not use are skipped. */
static int bind_named(sqlite3_stmt *p, va_list a) {
    for (const char *name; (name = va_arg(a, const char *)) != NULL;) {
        int type = va_arg(a, int), rc = SQLITE_OK, i = sqlite3_bind_parameter_index(p, name);
        if (type == 't') {
            const char *v = va_arg(a, const char *);
            if (i)
                rc = v ? sqlite3_bind_text(p, i, v, -1, SQLITE_TRANSIENT) : sqlite3_bind_null(p, i);
        } else if (type == 'i') {
            int64_t v = va_arg(a, int64_t);
            if (i)
                rc = sqlite3_bind_int64(p, i, v);
        } else
            return 0;
        if (rc != SQLITE_OK)
            return 0;
    }
    return 1;
}
static sqlite3_stmt *prepare(Store *s, const char *q, ...) {
    sqlite3_stmt *p = NULL;
    va_list a;
    va_start(a, q);
    int ok = sqlite3_prepare_v2(s->db, q, -1, &p, NULL) == SQLITE_OK && bind_named(p, a);
    va_end(a);
    if (!ok) {
        fail(s, sqlite3_errmsg(s->db));
        sqlite3_finalize(p);
        return NULL;
    }
    return p;
}
static int done(Store *s, sqlite3_stmt *p) {
    int ok = p && sqlite3_step(p) == SQLITE_DONE;
    if (p && !ok)
        fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    return ok;
}
/* First column of the first row; 0 when there is no row; -1 on error. */
static int64_t scalar_of(Store *s, sqlite3_stmt *p) {
    if (!p)
        return -1;
    int rc = sqlite3_step(p);
    int64_t v = rc == SQLITE_ROW ? sqlite3_column_int64(p, 0) : rc == SQLITE_DONE ? 0 : -1;
    if (v < 0)
        fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    return v;
}
static const char *col(sqlite3_stmt *p, int i) {
    const unsigned char *v = sqlite3_column_text(p, i);
    return v ? (const char *)v : "";
}

int docstore_permission_bits(const char *permission) {
    if (!permission)
        return 0;
    if (!strcmp(permission, "view"))
        return DOC_VIEW;
    if (!strcmp(permission, "comment"))
        return DOC_VIEW | DOC_COMMENT;
    if (!strcmp(permission, "edit"))
        return DOC_VIEW | DOC_COMMENT | DOC_EDIT;
    if (!strcmp(permission, "approve"))
        return DOC_VIEW | DOC_APPROVE;
    return 0;
}
static int role_bits(Store *s, const char *user, const char *company) {
    int v = access_allowed(s, user, company, "documents", "view");
    int c = access_allowed(s, user, company, "documents", "create");
    int a = access_allowed(s, user, company, "documents", "approve");
    if (v < 0 || c < 0 || a < 0)
        return -1;
    return (v ? DOC_VIEW : 0) | (c ? DOC_VIEW | DOC_COMMENT | DOC_EDIT : 0) |
           (a ? DOC_VIEW | DOC_COMMENT | DOC_APPROVE : 0);
}
int docstore_bits(Store *s, const char *user, const char *company, int64_t doc) {
    if (!text_ok(user, 96) || !text_ok(company, 96) || doc <= 0)
        return 0;
    sqlite3_stmt *p = prepare(
        s,
        "SELECT d.created_by=:u,"
        "EXISTS(SELECT 1 FROM document_shares sh WHERE sh.document_id=d.id AND " SHARE_TO_USER "),"
        "EXISTS(SELECT 1 FROM document_shares sh WHERE sh.document_id=d.id AND "
        "sh.permission IN('comment','edit') AND " SHARE_TO_USER "),"
        "EXISTS(SELECT 1 FROM document_shares sh WHERE sh.document_id=d.id AND "
        "sh.permission='edit' AND " SHARE_TO_USER "),"
        "EXISTS(SELECT 1 FROM document_shares sh WHERE sh.document_id=d.id AND "
        "sh.permission='approve' AND " SHARE_TO_USER ") "
        "FROM documents d WHERE d.id=:d AND d.company_id=:c AND " ACTIVE_USER,
        ":u", 't', user, ":c", 't', company, ":d", 'i', doc, (const char *)NULL);
    if (!p)
        return -1;
    int rc = sqlite3_step(p), bits = 0;
    if (rc == SQLITE_ROW) {
        if (sqlite3_column_int(p, 0))
            bits |= DOC_VIEW | DOC_COMMENT | DOC_EDIT;
        if (sqlite3_column_int(p, 1))
            bits |= DOC_VIEW;
        if (sqlite3_column_int(p, 2))
            bits |= DOC_COMMENT;
        if (sqlite3_column_int(p, 3))
            bits |= DOC_COMMENT | DOC_EDIT;
        if (sqlite3_column_int(p, 4))
            bits |= DOC_APPROVE;
    } else if (rc != SQLITE_DONE)
        bits = -1, fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    if (rc != SQLITE_ROW)
        return bits;
    int r = role_bits(s, user, company);
    return r < 0 ? -1 : bits | r;
}

/* ---- content-addressed file store ------------------------------------------------------ */
static int mime_ok(const char *mime) {
    return mime && (!strcmp(mime, "application/vnd.openxmlformats-officedocument."
                                  "wordprocessingml.document") ||
                    !strcmp(mime, "application/vnd.openxmlformats-officedocument."
                                  "spreadsheetml.sheet") ||
                    !strcmp(mime, "application/vnd.openxmlformats-officedocument."
                                  "presentationml.presentation") ||
                    !strcmp(mime, "application/pdf"));
}
/* OOXML files are ZIP containers; PDF files start with %PDF-. */
static int content_ok(const char *mime, const void *bytes, int64_t size) {
    if (size < 5 || size > MAX_BYTES || !bytes)
        return 0;
    if (!strcmp(mime, "application/pdf"))
        return !memcmp(bytes, "%PDF-", 5);
    return !memcmp(bytes, "PK\x03\x04", 4);
}
static int blob_root(Store *s, char *out, size_t n) {
    const char *db = sqlite3_db_filename(s->db, "main");
    if (!db || !*db)
        return fail(s, "NO_BLOB_STORE");
    int k = snprintf(out, n, "%s.blobs", db);
    return (k > 0 && (size_t)k < n) || fail(s, "BLOB_PATH_TOO_LONG");
}
/* Reads exactly `size` bytes; NULL when the file is missing or has another length. */
static unsigned char *read_exact(const char *path, int64_t size) {
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    unsigned char *b = malloc(size > 0 ? (size_t)size : 1);
    size_t got = b && size > 0 ? fread(b, 1, (size_t)size, f) : 0;
    int extra = fgetc(f) != EOF;
    fclose(f);
    if (!b || got != (size_t)size || extra) {
        free(b);
        return NULL;
    }
    return b;
}
static int file_has_hash(const char *path, int64_t size, const char *sha) {
    char hex[65];
    unsigned char *b = read_exact(path, size);
    int ok = b && hash_sha256(b, (size_t)size, hex) && !strcmp(hex, sha);
    free(b);
    return ok;
}
static int blob_put(Store *s, const char hex[65], const void *bytes, size_t n, char rel[72]) {
    char root[2048], dir[2100], path[2200], tmp[2300];
    if (!blob_root(s, root, sizeof root))
        return 0;
    snprintf(rel, 72, "%.2s/%s", hex, hex);
    snprintf(dir, sizeof dir, "%s/%.2s", root, hex);
    snprintf(path, sizeof path, "%s/%s", root, rel);
    struct stat st;
    /* The name is the content hash. An existing file is kept only when its bytes still hash
       to the name; a damaged one is replaced. */
    if (stat(path, &st) == 0 && (uint64_t)st.st_size == (uint64_t)n &&
        file_has_hash(path, (int64_t)n, hex))
        return 1;
    MAKE_DIR(root);
    MAKE_DIR(dir);
    unsigned char r[8];
    sqlite3_randomness(sizeof r, r);
    snprintf(tmp, sizeof tmp, "%s.tmp-%02x%02x%02x%02x%02x%02x%02x%02x", path, r[0], r[1], r[2],
             r[3], r[4], r[5], r[6], r[7]);
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return fail(s, "BLOB_WRITE_FAILED");
    int ok = fwrite(bytes, 1, n, f) == n && fflush(f) == 0 && SYNC_FILE(f) == 0;
    ok = fclose(f) == 0 && ok;
    if (ok && rename(tmp, path) != 0) { /* Windows will not replace a (damaged) file. */
        remove(path);
        ok = rename(tmp, path) == 0;
    }
    remove(tmp);
    return ok || fail(s, "BLOB_WRITE_FAILED");
}
static int blob_read(Store *s, const char *rel, const char *sha, int64_t size,
                     unsigned char **out) {
    char root[2048], path[2200], hex[65];
    if (!blob_root(s, root, sizeof root))
        return 0;
    snprintf(path, sizeof path, "%s/%s", root, rel);
    struct stat st;
    if (stat(path, &st) != 0)
        return fail(s, "BLOB_MISSING");
    unsigned char *b = read_exact(path, size);
    if (!b || !hash_sha256(b, (size_t)size, hex) || strcmp(hex, sha)) {
        free(b);
        return fail(s, "BLOB_CORRUPT");
    }
    *out = b;
    return 1;
}
/* Hashes and stores the bytes; rel receives the path below the blob root. */
static int store_bytes(Store *s, const char *mime, const void *bytes, int64_t size, char hex[65],
                       char rel[72]) {
    if (!content_ok(mime, bytes, size))
        return fail(s, "CONTENT_MISMATCH");
    if (!hash_sha256(bytes, (size_t)size, hex))
        return fail(s, "HASH_FAILED");
    return blob_put(s, hex, bytes, (size_t)size, rel);
}
static int64_t add_version(Store *s, const char *user, int64_t doc, const char *hex, int64_t size,
                           const char *rel) {
    sqlite3_stmt *p = prepare(s,
                              "INSERT INTO document_versions(document_id,sha256,size,stored_path,"
                              "created_by) VALUES(:d,:h,:n,:p,:u)",
                              ":d", 'i', doc, ":h", 't', hex, ":n", 'i', size, ":p", 't', rel, ":u",
                              't', user, (const char *)NULL);
    if (!done(s, p))
        return 0;
    int64_t version = sqlite3_last_insert_rowid(s->db);
    p = prepare(s, "UPDATE documents SET current_version_id=:v,state='PENDING' WHERE id=:d", ":v",
                'i', version, ":d", 'i', doc, (const char *)NULL);
    return done(s, p) ? version : 0;
}
static int audit(Store *s, const char *company, int64_t doc, const char *action, char *data) {
    char ref[32];
    snprintf(ref, sizeof ref, "DOC-%lld", (long long)doc);
    int ok = data && audit_append(s, company, ref, action, data);
    sqlite3_free(data);
    return ok;
}

int docstore_create(Store *s, const char *user, const char *company, const char *title,
                    const char *mime, const void *bytes, int64_t size, int64_t *doc) {
    if (doc)
        *doc = 0;
    if (!text_ok(title, 200))
        return fail(s, "INVALID_TITLE");
    if (!mime_ok(mime))
        return fail(s, "INVALID_MIME");
    if (!access_require(s, user, company, "documents", "create", "-"))
        return 0;
    char hex[65], rel[72];
    if (!store_bytes(s, mime, bytes, size, hex, rel) || !store_begin(s))
        return 0;
    sqlite3_stmt *p = prepare(s,
                              "INSERT INTO documents(company_id,title,mime,created_by) "
                              "VALUES(:c,:t,:m,:u)",
                              ":c", 't', company, ":t", 't', title, ":m", 't', mime, ":u", 't',
                              user, (const char *)NULL);
    int ok = done(s, p);
    int64_t id = ok ? sqlite3_last_insert_rowid(s->db) : 0, version = 0;
    if (ok)
        ok = (version = add_version(s, user, id, hex, size, rel)) > 0;
    if (ok)
        ok = audit(s, company, id, "DOC_CREATE",
                   sqlite3_mprintf("user=%q;title=%q;mime=%q;version=%lld;sha256=%s;size=%lld",
                                   user, title, mime, (long long)version, hex, (long long)size));
    if (!store_finish(s, ok))
        return 0;
    if (doc)
        *doc = id;
    return 1;
}

static int document_mime(Store *s, int64_t doc, char mime[96]) {
    sqlite3_stmt *p =
        prepare(s, "SELECT mime FROM documents WHERE id=:d", ":d", 'i', doc, (const char *)NULL);
    int ok = p && sqlite3_step(p) == SQLITE_ROW;
    if (ok)
        snprintf(mime, 96, "%s", col(p, 0));
    else if (p)
        fail(s, "UNKNOWN_DOCUMENT");
    sqlite3_finalize(p);
    return ok;
}

int docstore_version(Store *s, const char *user, const char *company, int64_t doc,
                     const void *bytes, int64_t size, int64_t *version) {
    if (version)
        *version = 0;
    int bits = docstore_bits(s, user, company, doc);
    if (bits < 0)
        return 0;
    if (!(bits & DOC_EDIT))
        return deny(s, user, company, "edit", doc, NULL);
    char mime[96], hex[65], rel[72];
    if (!document_mime(s, doc, mime) || !store_bytes(s, mime, bytes, size, hex, rel) ||
        !store_begin(s))
        return 0;
    int64_t v = add_version(s, user, doc, hex, size, rel);
    int ok = v > 0 && audit(s, company, doc, "DOC_VERSION",
                            sqlite3_mprintf("user=%q;version=%lld;sha256=%s;size=%lld", user,
                                            (long long)v, hex, (long long)size));
    if (!store_finish(s, ok))
        return 0;
    if (version)
        *version = v;
    return 1;
}

int docstore_approve(Store *s, const char *user, const char *company, int64_t doc,
                     int64_t version) {
    int bits = docstore_bits(s, user, company, doc);
    if (bits < 0)
        return 0;
    if (!(bits & DOC_APPROVE))
        return deny(s, user, company, "approve", doc, NULL);
    sqlite3_stmt *p = prepare(s,
                              "SELECT d.current_version_id,v.created_by,d.state FROM documents d "
                              "JOIN document_versions v ON v.id=d.current_version_id WHERE d.id=:d",
                              ":d", 'i', doc, (const char *)NULL);
    if (!p)
        return 0;
    if (sqlite3_step(p) != SQLITE_ROW) {
        sqlite3_finalize(p);
        return fail(s, "UNKNOWN_DOCUMENT");
    }
    int64_t current = sqlite3_column_int64(p, 0);
    int own = !strcmp(col(p, 1), user), approved = !strcmp(col(p, 2), "APPROVED");
    sqlite3_finalize(p);
    if (current != version)
        return fail(s, "STALE_VERSION");
    if (approved)
        return fail(s, "ALREADY_APPROVED");
    if (own)
        return deny(s, user, company, "approve", doc, "MAKER_CHECKER");
    if (!store_begin(s))
        return 0;
    int ok = done(s, prepare(s, "INSERT INTO document_approvals(version_id,approved_by) VALUES(:v,:u)",
                             ":v", 'i', version, ":u", 't', user, (const char *)NULL));
    if (ok)
        ok = done(s, prepare(s,
                             "UPDATE documents SET state='APPROVED' WHERE id=:d AND "
                             "current_version_id=:v AND state='PENDING'",
                             ":d", 'i', doc, ":v", 'i', version, (const char *)NULL)) &&
             (sqlite3_changes(s->db) == 1 || fail(s, "STALE_VERSION"));
    if (ok)
        ok = audit(s, company, doc, "DOC_APPROVE",
                   sqlite3_mprintf("user=%q;version=%lld", user, (long long)version));
    return store_finish(s, ok);
}

int docstore_share(Store *s, const char *user, const char *company, int64_t doc,
                   const char *kind, const char *principal, const char *permission,
                   const char *expires_at) {
    int grant = docstore_permission_bits(permission);
    if (!grant)
        return fail(s, "INVALID_PERMISSION");
    if (!kind || (strcmp(kind, "user") && strcmp(kind, "role")))
        return fail(s, "INVALID_PRINCIPAL_KIND");
    if (!text_ok(principal, 96))
        return fail(s, "INVALID_PRINCIPAL");
    const char *expiry = expires_at && *expires_at ? expires_at : NULL;
    if (expiry &&
        scalar_of(s, prepare(s,
                             "SELECT strftime('%Y-%m-%dT%H:%M:%SZ',:e)=:e AND :e>" NOW_TEXT, ":e",
                             't', expiry, (const char *)NULL)) != 1)
        return fail(s, "INVALID_EXPIRY");
    int bits = docstore_bits(s, user, company, doc);
    if (bits < 0)
        return 0;
    if (!(bits & DOC_EDIT))
        return deny(s, user, company, "share", doc, NULL);
    if (grant & ~bits)
        return deny(s, user, company, "share", doc, "EXCEEDS_GRANTER");
    if (scalar_of(s, prepare(s,
                             !strcmp(kind, "user") ? "SELECT count(*) FROM users WHERE name=:p"
                                                   : "SELECT count(*) FROM roles WHERE name=:p",
                             ":p", 't', principal, (const char *)NULL)) != 1)
        return fail(s, "UNKNOWN_PRINCIPAL");
    if (!store_begin(s))
        return 0;
    int ok = done(
        s, prepare(s,
                   "INSERT INTO document_shares(document_id,principal_kind,principal,permission,"
                   "expires_at,granted_by) VALUES(:d,:k,:p,:m,:e,:u) ON CONFLICT(document_id,"
                   "principal_kind,principal) DO UPDATE SET permission=excluded.permission,"
                   "expires_at=excluded.expires_at,granted_by=excluded.granted_by,"
                   "granted_at=excluded.granted_at",
                   ":d", 'i', doc, ":k", 't', kind, ":p", 't', principal, ":m", 't', permission,
                   ":e", 't', expiry, ":u", 't', user, (const char *)NULL));
    if (ok)
        ok = audit(s, company, doc, "DOC_SHARE",
                   sqlite3_mprintf("user=%q;kind=%q;principal=%q;permission=%q;expires_at=%q",
                                   user, kind, principal, permission, expiry ? expiry : ""));
    return store_finish(s, ok);
}

static int record_type_ok(const char *t) {
    return t && (!strcmp(t, "contract") || !strcmp(t, "po") || !strcmp(t, "receipt") ||
                 !strcmp(t, "invoice") || !strcmp(t, "asset"));
}
int docstore_link(Store *s, const char *user, const char *company, int64_t doc,
                  const char *record_type, const char *record_id) {
    if (!record_type_ok(record_type))
        return fail(s, "INVALID_RECORD_TYPE");
    if (!text_ok(record_id, 96))
        return fail(s, "INVALID_RECORD");
    int bits = docstore_bits(s, user, company, doc);
    if (bits < 0)
        return 0;
    if (!(bits & DOC_EDIT))
        return deny(s, user, company, "link", doc, NULL);
    const char *q =
        !strcmp(record_type, "contract")
            ? "SELECT count(*) FROM contract WHERE company=:c AND ref=:r"
        : !strcmp(record_type, "po")
            ? "SELECT count(*) FROM purchase_documents WHERE company=:c AND kind='PO' AND ref=:r"
        : !strcmp(record_type, "asset")
            ? "SELECT count(*) FROM pam_asset WHERE company=:c AND :r NOT GLOB '*[^0-9]*' AND "
              "id=CAST(:r AS INTEGER)"
            : "SELECT (SELECT count(*) FROM purchase_documents WHERE company=:c AND kind=upper(:t) "
              "AND ref=:r)+(SELECT count(*) FROM pending_documents WHERE company=:c AND "
              "kind=upper(:t) AND ref=:r)";
    if (scalar_of(s, prepare(s, q, ":c", 't', company, ":r", 't', record_id, ":t", 't',
                             record_type, (const char *)NULL)) < 1)
        return fail(s, "UNKNOWN_RECORD");
    if (!store_begin(s))
        return 0;
    int ok = done(s, prepare(s,
                             "INSERT OR IGNORE INTO document_links(document_id,record_type,"
                             "record_id,linked_by) VALUES(:d,:t,:r,:u)",
                             ":d", 'i', doc, ":t", 't', record_type, ":r", 't', record_id, ":u",
                             't', user, (const char *)NULL));
    if (ok)
        ok = audit(s, company, doc, "DOC_LINK",
                   sqlite3_mprintf("user=%q;record_type=%q;record_id=%q", user, record_type,
                                   record_id));
    return store_finish(s, ok);
}

int docstore_read(Store *s, const char *user, const char *company, int64_t doc,
                  int64_t version, unsigned char **bytes, int64_t *size) {
    *bytes = NULL;
    *size = 0;
    int bits = docstore_bits(s, user, company, doc);
    if (bits < 0)
        return 0;
    if (!(bits & DOC_VIEW))
        return deny(s, user, company, "view", doc, NULL);
    sqlite3_stmt *p = prepare(s,
                              "SELECT v.sha256,v.size,v.stored_path FROM documents d JOIN "
                              "document_versions v ON v.document_id=d.id WHERE d.id=:d AND "
                              "v.id=CASE WHEN :v>0 THEN :v ELSE d.current_version_id END",
                              ":d", 'i', doc, ":v", 'i', version, (const char *)NULL);
    if (!p)
        return 0;
    int ok = sqlite3_step(p) == SQLITE_ROW || fail(s, "UNKNOWN_VERSION");
    if (ok) {
        *size = sqlite3_column_int64(p, 1);
        ok = blob_read(s, col(p, 2), col(p, 0), *size, bytes);
    }
    sqlite3_finalize(p);
    if (!ok)
        *size = 0;
    return ok;
}

/* ---- reads ----------------------------------------------------------------------------- */
#define ROW_COLUMNS                                                                                \
    "d.id,d.title,d.mime,d.state,d.current_version_id,v.size,v.created_at,v.created_by,"          \
    "d.created_by,(SELECT count(*) FROM document_versions c WHERE c.document_id=d.id)"
static void row_json(Json *j, sqlite3_stmt *p) {
    raw(j, "{\"id\":");
    fmt(j, "%lld", (long long)sqlite3_column_int64(p, 0));
    raw(j, ",\"title\":");
    str(j, col(p, 1));
    raw(j, ",\"mime\":");
    str(j, col(p, 2));
    raw(j, ",\"state\":");
    str(j, col(p, 3));
    fmt(j, ",\"version\":%lld", (long long)sqlite3_column_int64(p, 4));
    fmt(j, ",\"size\":%lld", (long long)sqlite3_column_int64(p, 5));
    raw(j, ",\"updated_at\":");
    str(j, col(p, 6));
    raw(j, ",\"updated_by\":");
    str(j, col(p, 7));
    raw(j, ",\"created_by\":");
    str(j, col(p, 8));
    fmt(j, ",\"versions\":%lld}", (long long)sqlite3_column_int64(p, 9));
}
static int fts_phrase(const char *term, char *out, size_t n) {
    size_t k = 0;
    if (n < 3)
        return 0;
    out[k++] = '"';
    for (const char *c = term; *c; ++c) {
        if (k + 3 >= n)
            return 0;
        if (*c == '"')
            out[k++] = '"';
        out[k++] = *c;
    }
    out[k++] = '"';
    out[k] = 0;
    return 1;
}

char *docstore_list(Store *s, const char *user, const char *company, int filter,
                    const char *term, int64_t after, int limit) {
    if (limit < 1 || limit > 200) {
        fail(s, "INVALID_PAGE");
        return NULL;
    }
    if (filter < DOC_ALL || filter > DOC_AWAITING) {
        fail(s, "INVALID_FILTER");
        return NULL;
    }
    char phrase[700] = "";
    int search = term && *term;
    if (search && (strlen(term) < 3 || strlen(term) > 200 || !fts_phrase(term, phrase, sizeof phrase))) {
        fail(s, strlen(term) < 3 ? "TERM_TOO_SHORT" : "TERM_TOO_LONG");
        return NULL;
    }
    if (!text_ok(user, 96) || !text_ok(company, 96)) {
        fail(s, "INVALID_USER");
        return NULL;
    }
    int roles = role_bits(s, user, company);
    if (roles < 0)
        return NULL;
    int recent = filter == DOC_RECENT;
    char q[3072];
    int n = snprintf(
        q, sizeof q,
        "SELECT " ROW_COLUMNS ",%s FROM documents d JOIN document_versions v ON "
        "v.id=d.current_version_id WHERE d.company_id=:c AND " ACTIVE_USER " AND %s<:after%s%s%s%s%s "
        "ORDER BY %s DESC LIMIT :limit",
        recent ? "d.current_version_id" : "d.id", recent ? "d.current_version_id" : "d.id",
        roles & DOC_VIEW ? ""
                         : " AND d.id IN(SELECT id FROM documents WHERE company_id=:c AND "
                           "created_by=:u UNION SELECT sh.document_id FROM document_shares sh "
                           "WHERE " SHARE_TO_USER ")",
        filter == DOC_SHARED ? " AND d.id IN(SELECT sh.document_id FROM document_shares sh WHERE " SHARE_TO_USER ")" : "",
        filter == DOC_LINKED ? " AND EXISTS(SELECT 1 FROM document_links l WHERE l.document_id=d.id)" : "",
        filter == DOC_AWAITING
            ? " AND d.state='PENDING' AND v.created_by<>:u AND (:approve OR d.id IN(SELECT "
              "sh.document_id FROM document_shares sh WHERE sh.permission='approve' AND " SHARE_TO_USER "))"
            : "",
        search ? " AND d.id IN(SELECT rowid FROM documents_fts WHERE documents_fts MATCH :match)" : "",
        recent ? "d.current_version_id" : "d.id");
    if (n < 0 || (size_t)n >= sizeof q) {
        fail(s, "QUERY_TOO_LONG");
        return NULL;
    }
    sqlite3_stmt *p = prepare(s, q, ":c", 't', company, ":u", 't', user, ":after", 'i',
                              after > 0 ? after : INT64_MAX, ":approve", 'i',
                              (int64_t)((roles & DOC_APPROVE) != 0), ":match", 't', phrase,
                              ":limit", 'i', (int64_t)limit + 1, (const char *)NULL);
    if (!p)
        return NULL;
    Json j = {0};
    raw(&j, "{\"rows\":[");
    int rows = 0, rc;
    int64_t last = 0;
    while ((rc = sqlite3_step(p)) == SQLITE_ROW && rows < limit) {
        if (rows++)
            raw(&j, ",");
        row_json(&j, p);
        last = sqlite3_column_int64(p, 10);
    }
    int more = rc == SQLITE_ROW;
    if (rc != SQLITE_ROW && rc != SQLITE_DONE) {
        fail(s, sqlite3_errmsg(s->db));
        j.failed = 1;
    }
    sqlite3_finalize(p);
    if (more)
        fmt(&j, "],\"next\":%lld}", (long long)last);
    else
        raw(&j, "],\"next\":null}");
    char *out = finish(&j);
    if (!out && !s->error[0])
        fail(s, "OUT_OF_MEMORY");
    return out;
}

char *docstore_for_record(Store *s, const char *user, const char *company,
                          const char *record_type, const char *record_id) {
    if (!record_type_ok(record_type) || !text_ok(record_id, 96)) {
        fail(s, "INVALID_RECORD");
        return NULL;
    }
    int roles = role_bits(s, user, company);
    if (roles < 0)
        return NULL;
    char q[2048];
    snprintf(q, sizeof q,
             "SELECT " ROW_COLUMNS " FROM document_links l JOIN documents d ON d.id=l.document_id "
             "JOIN document_versions v ON v.id=d.current_version_id WHERE l.record_type=:t AND "
             "l.record_id=:r AND d.company_id=:c AND " ACTIVE_USER "%s ORDER BY d.id DESC LIMIT 100",
             roles & DOC_VIEW ? ""
                              : " AND (d.created_by=:u OR EXISTS(SELECT 1 FROM document_shares sh "
                                "WHERE sh.document_id=d.id AND " SHARE_TO_USER "))");
    sqlite3_stmt *p = prepare(s, q, ":t", 't', record_type, ":r", 't', record_id, ":c", 't',
                              company, ":u", 't', user, (const char *)NULL);
    if (!p)
        return NULL;
    Json j = {0};
    raw(&j, "[");
    int rows = 0, rc;
    while ((rc = sqlite3_step(p)) == SQLITE_ROW) {
        if (rows++)
            raw(&j, ",");
        row_json(&j, p);
    }
    if (rc != SQLITE_DONE) {
        fail(s, sqlite3_errmsg(s->db));
        j.failed = 1;
    }
    sqlite3_finalize(p);
    raw(&j, "]");
    return finish(&j);
}

char *docstore_detail(Store *s, const char *user, const char *company, int64_t doc) {
    int bits = docstore_bits(s, user, company, doc);
    if (bits < 0)
        return NULL;
    if (!(bits & DOC_VIEW)) {
        deny(s, user, company, "view", doc, NULL);
        return NULL;
    }
    Json j = {0};
    sqlite3_stmt *p = prepare(s,
                              "SELECT " ROW_COLUMNS ",d.created_at FROM documents d JOIN "
                              "document_versions v ON v.id=d.current_version_id WHERE d.id=:d",
                              ":d", 'i', doc, (const char *)NULL);
    if (!p || sqlite3_step(p) != SQLITE_ROW) {
        sqlite3_finalize(p);
        fail(s, "UNKNOWN_DOCUMENT");
        return NULL;
    }
    raw(&j, "{\"document\":");
    row_json(&j, p);
    raw(&j, ",\"created_at\":");
    str(&j, col(p, 10));
    sqlite3_finalize(p);
    fmt(&j, ",\"bits\":%d,\"versions\":[", bits);
    p = prepare(s,
                "SELECT v.id,v.sha256,v.size,v.created_by,v.created_at,a.approved_by,a.approved_at "
                "FROM document_versions v LEFT JOIN document_approvals a ON a.version_id=v.id WHERE "
                "v.document_id=:d ORDER BY v.id DESC LIMIT 100",
                ":d", 'i', doc, (const char *)NULL);
    for (int i = 0; p && sqlite3_step(p) == SQLITE_ROW; ++i) {
        fmt(&j, "%s{\"id\":%lld,\"sha256\":", i ? "," : "", (long long)sqlite3_column_int64(p, 0));
        str(&j, col(p, 1));
        fmt(&j, ",\"size\":%lld,\"created_by\":", (long long)sqlite3_column_int64(p, 2));
        str(&j, col(p, 3));
        raw(&j, ",\"created_at\":");
        str(&j, col(p, 4));
        raw(&j, ",\"approved_by\":");
        str(&j, col(p, 5));
        raw(&j, ",\"approved_at\":");
        str(&j, col(p, 6));
        raw(&j, "}");
    }
    sqlite3_finalize(p);
    raw(&j, "],\"shares\":[");
    p = prepare(s,
                "SELECT principal_kind,principal,permission,coalesce(expires_at,''),granted_by,"
                "expires_at IS NULL OR expires_at>" NOW_TEXT " FROM document_shares WHERE "
                "document_id=:d ORDER BY principal_kind,principal",
                ":d", 'i', doc, (const char *)NULL);
    for (int i = 0; p && sqlite3_step(p) == SQLITE_ROW; ++i) {
        raw(&j, i ? ",{\"kind\":" : "{\"kind\":");
        str(&j, col(p, 0));
        raw(&j, ",\"principal\":");
        str(&j, col(p, 1));
        raw(&j, ",\"permission\":");
        str(&j, col(p, 2));
        raw(&j, ",\"expires_at\":");
        str(&j, col(p, 3));
        raw(&j, ",\"granted_by\":");
        str(&j, col(p, 4));
        fmt(&j, ",\"live\":%d}", sqlite3_column_int(p, 5));
    }
    sqlite3_finalize(p);
    raw(&j, "],\"links\":[");
    p = prepare(s,
                "SELECT record_type,record_id FROM document_links WHERE document_id=:d ORDER BY "
                "record_type,record_id",
                ":d", 'i', doc, (const char *)NULL);
    for (int i = 0; p && sqlite3_step(p) == SQLITE_ROW; ++i) {
        raw(&j, i ? ",{\"type\":" : "{\"type\":");
        str(&j, col(p, 0));
        raw(&j, ",\"id\":");
        str(&j, col(p, 1));
        raw(&j, "}");
    }
    sqlite3_finalize(p);
    raw(&j, "],\"activity\":[");
    char ref[32];
    snprintf(ref, sizeof ref, "DOC-%lld", (long long)doc);
    p = prepare(s,
                "SELECT id,action,stamp,data FROM event WHERE company=:c AND ref=:r ORDER BY id "
                "DESC LIMIT 50",
                ":c", 't', company, ":r", 't', ref, (const char *)NULL);
    for (int i = 0; p && sqlite3_step(p) == SQLITE_ROW; ++i) {
        fmt(&j, "%s{\"id\":%lld,\"action\":", i ? "," : "", (long long)sqlite3_column_int64(p, 0));
        str(&j, col(p, 1));
        raw(&j, ",\"stamp\":");
        str(&j, col(p, 2));
        raw(&j, ",\"data\":");
        str(&j, col(p, 3));
        raw(&j, "}");
    }
    sqlite3_finalize(p);
    raw(&j, "]}");
    char *out = finish(&j);
    if (!out)
        fail(s, "OUT_OF_MEMORY");
    return out;
}

/* ---- file-host tokens ------------------------------------------------------------------ */
int docstore_token_issue(Store *s, const char *user, const char *company, int64_t doc,
                         const char *permission, int ttl_seconds, char token[65]) {
    token[0] = 0;
    int want = docstore_permission_bits(permission);
    if (!want)
        return fail(s, "INVALID_PERMISSION");
    if (ttl_seconds < 1 || ttl_seconds > 3600)
        return fail(s, "INVALID_TTL");
    int bits = docstore_bits(s, user, company, doc);
    if (bits < 0)
        return 0;
    if (!(bits & DOC_VIEW) || (want & ~bits))
        return deny(s, user, company, "token", doc, NULL);
    unsigned char r[32];
    char value[65], hash[65];
    sqlite3_randomness(sizeof r, r);
    for (size_t i = 0; i < sizeof r; ++i)
        snprintf(value + 2 * i, 3, "%02x", (unsigned)r[i]);
    if (!hash_sha256(value, 64, hash))
        return fail(s, "HASH_FAILED");
    if (!store_begin(s))
        return 0;
    int ok = done(s, prepare(s, "DELETE FROM document_tokens WHERE expires_at<=" NOW_SECONDS,
                             (const char *)NULL)) &&
             done(s, prepare(s,
                             "INSERT INTO document_tokens VALUES(:h,:d,:u,:m," NOW_SECONDS "+:t)",
                             ":h", 't', hash, ":d", 'i', doc, ":u", 't', user, ":m", 't',
                             permission, ":t", 'i', (int64_t)ttl_seconds, (const char *)NULL));
    if (!store_finish(s, ok))
        return 0;
    memcpy(token, value, 65);
    return 1;
}

int docstore_token_check(Store *s, const char *token, const char *user, int64_t doc,
                         const char *need, char *company, size_t company_size, int *granted) {
    if (company && company_size)
        company[0] = 0;
    if (granted)
        *granted = 0;
    int want = docstore_permission_bits(need);
    if (!want)
        return fail(s, "INVALID_PERMISSION");
    char hash[65];
    if (!token || strlen(token) != 64 || !hash_sha256(token, 64, hash))
        return deny(s, user, NULL, "token", doc, "TOKEN_UNKNOWN");
    sqlite3_stmt *p = prepare(s,
                              "SELECT t.document_id,t.user,t.permission,t.expires_at<=" NOW_SECONDS
                              ",d.company_id FROM document_tokens t JOIN documents d ON "
                              "d.id=t.document_id WHERE t.token_hash=:h",
                              ":h", 't', hash, (const char *)NULL);
    if (!p)
        return 0;
    if (sqlite3_step(p) != SQLITE_ROW) {
        sqlite3_finalize(p);
        return deny(s, user, NULL, "token", doc, "TOKEN_UNKNOWN");
    }
    int64_t token_doc = sqlite3_column_int64(p, 0);
    int same_user = user && !strcmp(col(p, 1), user);
    int held = docstore_permission_bits(col(p, 2)), expired = sqlite3_column_int(p, 3);
    char owner[97];
    snprintf(owner, sizeof owner, "%s", col(p, 4));
    sqlite3_finalize(p);
    const char *reason = expired               ? "TOKEN_EXPIRED"
                         : token_doc != doc    ? "TOKEN_WRONG_DOC"
                         : !same_user          ? "TOKEN_WRONG_USER"
                         : (want & ~held) != 0 ? "TOKEN_PERMISSION"
                                               : NULL;
    if (reason)
        return deny(s, user, owner, "token", doc, reason);
    int bits = docstore_bits(s, user, owner, doc);
    if (bits < 0)
        return 0;
    if (want & ~bits)
        return deny(s, user, owner, "token", doc, NULL);
    if (company && company_size)
        snprintf(company, company_size, "%s", owner);
    if (granted)
        *granted = held & bits;
    return 1;
}
