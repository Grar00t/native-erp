/* C ABI for the PAM module (P/Invoke from the Avalonia front end). Writes return 1 / 0 with the
   code in erp_error; ids come back through out parameters. Reads return malloc-owned UTF-8 JSON
   (release with erp_free) and require 'pam.view'. Every list pages by id (keyset), never by
   OFFSET, and returns {"rows":[...],"next":<last id or null>}. Counts come from pam_summary. */
#include "access.h"
#include "json.h"
#include "pam.h"
#include <stdint.h>

#if defined(_WIN32)
#define ERP_API __declspec(dllexport)
#else
#define ERP_API __attribute__((visibility("default")))
#endif

static int view(Store *s, const char *user, const char *company) {
    return access_require(s, user, company, "pam", "view", "-");
}
static const char *opt(const char *v) {
    return v ? v : "";
}

static void emit_row(Json *j, sqlite3_stmt *p) {
    raw(j, "{");
    for (int c = 0; c < sqlite3_column_count(p); ++c) {
        if (c)
            raw(j, ",");
        str(j, sqlite3_column_name(p, c));
        raw(j, ":");
        switch (sqlite3_column_type(p, c)) {
        case SQLITE_INTEGER:
            fmt(j, "%lld", (long long)sqlite3_column_int64(p, c));
            break;
        case SQLITE_NULL:
            raw(j, "null");
            break;
        default:
            str(j, (const char *)sqlite3_column_text(p, c));
        }
    }
    raw(j, "}");
}
/* Emits the statement's rows as an array of objects keyed by column name. Returns the value of
   the last row's first column (the paging key), 0 when there were no rows, -1 on error. */
static int64_t rows(Json *j, Store *s, sqlite3_stmt *p) {
    raw(j, "[");
    int rc, n = 0;
    int64_t last = 0;
    while ((rc = sqlite3_step(p)) == SQLITE_ROW) {
        if (n++)
            raw(j, ",");
        emit_row(j, p);
        last = sqlite3_column_int64(p, 0);
    }
    raw(j, "]");
    if (rc != SQLITE_DONE) {
        snprintf(s->error, sizeof s->error, "%s", sqlite3_errmsg(s->db));
        return -1;
    }
    return last;
}
/* Binds ?1..?n: 't' text, 'i' int64. */
static sqlite3_stmt *prepare(Store *s, const char *q, const char *types, ...) {
    sqlite3_stmt *p = NULL;
    if (sqlite3_prepare_v2(s->db, q, -1, &p, NULL) != SQLITE_OK) {
        snprintf(s->error, sizeof s->error, "%s", sqlite3_errmsg(s->db));
        return NULL;
    }
    va_list a;
    va_start(a, types);
    for (int i = 0; types[i]; ++i) {
        int rc = types[i] == 'i' ? sqlite3_bind_int64(p, i + 1, va_arg(a, int64_t))
                                 : sqlite3_bind_text(p, i + 1, opt(va_arg(a, const char *)), -1,
                                                     SQLITE_TRANSIENT);
        if (rc != SQLITE_OK) {
            sqlite3_finalize(p);
            p = NULL;
            break;
        }
    }
    va_end(a);
    return p;
}
static char *array(Store *s, sqlite3_stmt *p) {
    if (!p)
        return NULL;
    Json j = {0};
    int64_t r = rows(&j, s, p);
    sqlite3_finalize(p);
    if (r < 0)
        j.failed = 1;
    return finish(&j);
}

/* ---- set-up and import -------------------------------------------------------------------- */
ERP_API int erp_pam_department_add(Store *s, const char *user, const char *company,
                                   const char *code, const char *name_en, const char *name_ar) {
    return pam_department_add(s, user, company, code, name_en, name_ar);
}
ERP_API int erp_pam_location_add(Store *s, const char *user, const char *company, const char *s_loc,
                                 const char *m_loc, const char *department, const char *custodian) {
    return pam_location_add(s, user, company, s_loc, m_loc, department, custodian);
}
ERP_API int erp_pam_member_add(Store *s, const char *user, const char *company,
                               const char *department, const char *member, const char *role) {
    return pam_member_add(s, user, company, department, member, role);
}
/* fields: the 16 register cells joined by U+001F (unit separator), in spreadsheet order. */
ERP_API int erp_pam_import(Store *s, const char *user, const char *company, const char *department,
                           const char *source_file, int64_t source_row, const char *fields,
                           int64_t *asset) {
    char buffer[PAM_FIELDS * 520];
    const char *cells[PAM_FIELDS];
    size_t n = strlen(opt(fields));
    if (n >= sizeof buffer) {
        snprintf(s->error, sizeof s->error, "INVALID_FIELD");
        return 0;
    }
    memcpy(buffer, opt(fields), n + 1);
    int count = 0;
    char *p = buffer;
    cells[count++] = p;
    for (; *p; ++p)
        if (*p == '\x1f') {
            *p = 0;
            if (count == PAM_FIELDS) {
                count = PAM_FIELDS + 1;
                break;
            }
            cells[count++] = p + 1;
        }
    if (count != PAM_FIELDS) {
        snprintf(s->error, sizeof s->error, "FIELD_COUNT");
        return 0;
    }
    int64_t id = pam_import_row(s, user, company, department, source_file, source_row, cells);
    if (asset)
        *asset = id;
    return id > 0;
}
ERP_API int erp_pam_lookup_review(Store *s, const char *user, const char *company, const char *kind,
                                  const char *raw_value, const char *canonical) {
    return pam_lookup_review(s, user, company, kind, raw_value, canonical);
}
ERP_API int erp_pam_flag_resolve(Store *s, const char *user, const char *company, int64_t asset,
                                 const char *rule, const char *decision, const char *value) {
    return pam_flag_resolve(s, user, company, asset, rule, decision, value);
}
ERP_API int erp_pam_assign_tag(Store *s, const char *user, const char *company, int64_t asset,
                               const char *tag) {
    return pam_assign_tag(s, user, company, asset, tag);
}

/* ---- inventory, exceptions, transfers ----------------------------------------------------- */
ERP_API int erp_pam_session_open(Store *s, const char *user, const char *company, const char *s_loc,
                                 int64_t *session) {
    int64_t id = pam_session_open(s, user, company, s_loc);
    if (session)
        *session = id;
    return id > 0;
}
/* Returns 1 found, 2 unexpected, 3 not in register, 4 repeat; 0 on error. */
ERP_API int erp_pam_scan(Store *s, const char *user, const char *company, int64_t session,
                         const char *tag, const char *device) {
    return pam_scan(s, user, company, session, tag, device);
}
ERP_API int erp_pam_session_close(Store *s, const char *user, const char *company,
                                  int64_t session) {
    return pam_session_close(s, user, company, session);
}
ERP_API int erp_pam_exception_verify(Store *s, const char *user, const char *company, int64_t id) {
    return pam_exception_verify(s, user, company, id);
}
ERP_API int erp_pam_exception_close(Store *s, const char *user, const char *company, int64_t id,
                                    int temporary, const char *reason) {
    return pam_exception_close(s, user, company, id, temporary, reason);
}
ERP_API int erp_pam_exception_convert(Store *s, const char *user, const char *company, int64_t id,
                                      const char *move_type, const char *reason,
                                      const char *return_date, int64_t *transfer) {
    int64_t t = pam_exception_convert(s, user, company, id, move_type, reason, return_date);
    if (transfer)
        *transfer = t;
    return t > 0;
}
ERP_API int erp_pam_transfer_create(Store *s, const char *user, const char *company,
                                    const char *tag, const char *to_s_loc, const char *move_type,
                                    const char *reason, const char *return_date, int64_t *id) {
    int64_t t =
        pam_transfer_create(s, user, company, tag, to_s_loc, move_type, reason, return_date);
    if (id)
        *id = t;
    return t > 0;
}
ERP_API int erp_pam_transfer_decide(Store *s, const char *user, const char *company, int64_t id,
                                    int approve, const char *note) {
    return pam_transfer_decide(s, user, company, id, approve, note);
}
ERP_API int erp_pam_transfer_withdraw(Store *s, const char *user, const char *company, int64_t id) {
    return pam_transfer_withdraw(s, user, company, id);
}
ERP_API int erp_pam_batch_create(Store *s, const char *user, const char *company,
                                 const char *method, int64_t *batch) {
    int64_t b = pam_batch_create(s, user, company, method);
    if (batch)
        *batch = b;
    return b > 0;
}
ERP_API int erp_pam_batch_add(Store *s, const char *user, const char *company, int64_t batch,
                              int64_t transfer) {
    return pam_batch_add(s, user, company, batch, transfer);
}
ERP_API int erp_pam_batch_lock(Store *s, const char *user, const char *company, int64_t batch) {
    return pam_batch_lock(s, user, company, batch);
}
ERP_API int erp_pam_batch_record(Store *s, const char *user, const char *company, int64_t batch,
                                 int64_t transfer, int posted, const char *oracle_ref,
                                 const char *message) {
    return pam_batch_record(s, user, company, batch, transfer, posted, oracle_ref, message);
}
ERP_API int erp_pam_disposal_request(Store *s, const char *user, const char *company,
                                     const char *tag, const char *reason, int64_t *id) {
    int64_t d = pam_disposal_request(s, user, company, tag, reason);
    if (id)
        *id = d;
    return d > 0;
}
ERP_API int erp_pam_disposal_decide(Store *s, const char *user, const char *company, int64_t id,
                                    int approve, const char *note) {
    return pam_disposal_decide(s, user, company, id, approve, note);
}
ERP_API int erp_pam_disposal_remove(Store *s, const char *user, const char *company, int64_t id,
                                    const char *oracle_ref) {
    return pam_disposal_remove(s, user, company, id, oracle_ref);
}
ERP_API int erp_pam_document_validate(Store *s, const char *user, const char *company,
                                      int64_t asset, const char *kind) {
    return pam_document_validate(s, user, company, asset, kind);
}
ERP_API int erp_pam_document_add(Store *s, const char *user, const char *company, int64_t asset,
                                 const char *kind, const char *path, const char *sha256,
                                 int64_t *document) {
    int64_t id = pam_document_add(s, user, company, asset, kind, path, sha256);
    if (document)
        *document = id;
    return id > 0;
}
ERP_API int erp_pam_reconcile(Store *s, const char *user, const char *company, int64_t *drift) {
    return pam_summary_reconcile(s, user, company, drift);
}

/* ---- reads -------------------------------------------------------------------------------- */
ERP_API char *erp_pam_departments(Store *s, const char *user, const char *company) {
    if (!view(s, user, company))
        return NULL;
    int manage = access_allowed(s, user, company, "pam", "admin");
    if (manage < 0)
        return NULL;
    return array(s, prepare(s,
                            "SELECT code,name_en,name_ar FROM pam_department d WHERE company=?1 "
                            "AND (?3 OR EXISTS(SELECT 1 FROM pam_member pm WHERE pm.company=?1 "
                            "AND pm.user=?2 AND pm.department=d.code)) ORDER BY code",
                            "tti", company, user, (int64_t)manage));
}
ERP_API char *erp_pam_locations(Store *s, const char *user, const char *company) {
    if (!view(s, user, company))
        return NULL;
    int manage = access_allowed(s, user, company, "pam", "admin");
    if (manage < 0)
        return NULL;
    return array(s, prepare(s,
                            "SELECT s_loc,m_loc,department,custodian FROM pam_location l WHERE "
                            "company=?1 AND (?3 OR EXISTS(SELECT 1 FROM pam_member pm WHERE "
                            "pm.company=?1 AND pm.user=?2 AND pm.department=l.department)) "
                            "ORDER BY s_loc", "tti", company, user, (int64_t)manage));
}
ERP_API char *erp_pam_members(Store *s, const char *user, const char *company,
                              const char *department) {
    if (!view(s, user, company))
        return NULL;
    int manage = access_allowed(s, user, company, "pam", "admin");
    if (manage < 0)
        return NULL;
    return array(s, prepare(s,
                            "SELECT department,user,role FROM pam_member m WHERE company=?1 AND "
                            "(?2='' OR department=?2) AND (?4 OR EXISTS(SELECT 1 FROM pam_member pm "
                            "WHERE pm.company=?1 AND pm.user=?3 AND pm.department=m.department)) "
                            "ORDER BY department,user",
                            "ttti", company, department, user, (int64_t)manage));
}
/* department "" sums every department the user is a member of. */
ERP_API char *erp_pam_summary(Store *s, const char *user, const char *company,
                              const char *department) {
    if (!view(s, user, company))
        return NULL;
    return array(s, prepare(s,
                            "SELECT queue,sum(n) n,max(updated_at) updated_at FROM ("
                            "SELECT queue,n,updated_at FROM pam_summary WHERE company=?1 AND "
                            "queue NOT IN('transfers','ready') AND (?2='' OR department=?2) AND "
                            "EXISTS(SELECT 1 FROM pam_member pm WHERE pm.company=?1 AND pm.user=?3 "
                            "AND pm.department=pam_summary.department) UNION ALL "
                            "SELECT queue,n,updated_at FROM pam_transfer_summary r WHERE company=?1 "
                            "AND EXISTS(SELECT 1 FROM pam_member pm WHERE pm.company=?1 AND "
                            "pm.user=?3 AND (?2='' OR pm.department=?2) AND "
                            "pm.department IN(r.origin_department,r.destination_department))) "
                            "GROUP BY queue ORDER BY queue",
                            "ttt", company, department, user));
}

/* Open-exception age buckets for the overview chart. This is a grouped summary read over the
   open queue, not a register scan. */
ERP_API char *erp_pam_exception_age(Store *s, const char *user, const char *company,
                                    const char *department) {
    if (!view(s, user, company))
        return NULL;
    return array(s, prepare(s,
                            "SELECT CASE WHEN CAST(julianday('now')-julianday(scanned_at) AS "
                            "INTEGER)<=7 THEN '0-7' WHEN CAST(julianday('now')-julianday(scanned_at) "
                            "AS INTEGER)<=30 THEN '8-30' ELSE '>30' END bucket,sum(1) n FROM "
                            "pam_exception e WHERE e.company=?1 AND (?2='' OR e.department=?2) AND "
                            "e.state IN('OPEN','VERIFYING') AND EXISTS(SELECT 1 FROM pam_member pm "
                            "WHERE pm.company=?1 AND pm.user=?3 AND pm.department=e.department) "
                            "GROUP BY 1 ORDER BY 1",
                            "ttt", company, department, user));
}

/* Oldest open exceptions, keyset-paged by (scanned_at,id): pass the last row's scanned_at and id
   to read the next page. The overview uses only the first page of five. */
ERP_API char *erp_pam_oldest_exceptions(Store *s, const char *user, const char *company,
                                        const char *department, const char *after_stamp,
                                        int64_t after_id, int64_t limit) {
    if (!view(s, user, company))
        return NULL;
    /* A negative SQLite LIMIT means unlimited. Keep every caller on a bounded page. */
    if (limit < 1)
        limit = 5;
    if (limit > 100)
        limit = 100;
    return array(s, prepare(s,
                            "SELECT e.id,e.kind,e.tag,a.description,e.oracle_s_loc,e.scanned_s_loc,"
                            "e.scanned_at,CAST(julianday('now')-julianday(e.scanned_at) AS INTEGER) "
                            "age_days,e.department FROM pam_exception e LEFT JOIN pam_asset a ON "
                            "a.company=e.company AND a.tag=e.tag WHERE e.company=?1 AND (?2='' OR "
                            "e.department=?2) AND e.state IN('OPEN','VERIFYING') AND (?3='' OR "
                            "e.scanned_at>?3 OR (e.scanned_at=?3 AND e.id>?4)) AND EXISTS(SELECT 1 "
                            "FROM pam_member pm WHERE pm.company=?1 AND pm.user=?6 AND "
                            "pm.department=e.department) ORDER BY e.scanned_at,e.id LIMIT ?5",
                            "tttiit", company, department, after_stamp, after_id, limit, user));
}

/* The selected department must be one of the caller's memberships, including on incoming
   transfers. EXISTS avoids duplicate rows for users who belong to both departments. */
#define TRANSFER_SCOPE(department, actor) \
    "EXISTS(SELECT 1 FROM pam_member pm WHERE pm.company=t.company AND pm.user=" actor \
    " AND (" department "='' OR pm.department=" department ") AND (pm.department=t.department " \
    "OR EXISTS(SELECT 1 FROM pam_location dl WHERE dl.company=t.company AND " \
    "dl.s_loc=t.to_s_loc AND dl.department=pm.department)))"
#define VISIBLE_BATCH_COUNTERS \
    "FROM pam_batch_summary r WHERE r.batch=b.id AND r.company=b.company AND " \
    "EXISTS(SELECT 1 FROM pam_member pm WHERE pm.company=r.company AND pm.user=?6 " \
    "AND (?2='' OR pm.department=?2) AND " \
    "pm.department IN(r.origin_department,r.destination_department))"
#define VISIBLE_LOOKUP_COUNTERS \
    "FROM pam_lookup_summary r WHERE r.company=l.company AND r.kind=l.kind AND r.raw=l.raw " \
    "AND (?2='' OR r.department=?2) AND EXISTS(SELECT 1 FROM pam_member pm WHERE " \
    "pm.company=r.company AND pm.user=?6 AND pm.department=r.department)"

/* Queue definitions. ?1 company, ?2 department ('' = all), ?3 after id, ?4 limit, ?5 term
   (prefix on TAG, SERIAL #, S/LOC or P.O.), ?6 acting user. Each selects the paging key first. */
static const char *queue_sql(const char *queue) {
    static const struct {
        const char *name, *sql;
    } queues[] = {
        {"register",
         "SELECT a.id,a.tag,a.description,a.serial,a.serial_raw,a.manufacturer_raw manufacturer,"
         "m.canonical manufacturer_reviewed,a.cc,a.po,a.cost_raw,a.cost_halalas,a.m_loc_raw m_loc,"
         "a.s_loc,a.cat,a.department FROM pam_asset a LEFT JOIN pam_lookup m ON "
         "m.company=a.company "
         "AND m.kind='MANUFACTURER' AND m.raw=a.manufacturer_raw AND m.state='APPROVED' WHERE "
         "a.company=?1 AND (?2='' OR a.department=?2) AND a.retired_ref IS NULL AND a.id>?3 AND "
         "(?5='' OR substr(a.tag,1,length(?5))=?5 OR substr(a.serial,1,length(?5))=?5 OR "
         "substr(a.s_loc,1,length(?5))=?5 OR substr(a.po,1,length(?5))=?5) AND EXISTS(SELECT 1 "
         "FROM pam_member pm WHERE pm.company=?1 AND pm.user=?6 AND pm.department=a.department) "
         "ORDER BY a.id LIMIT ?4"},
        {"exceptions",
         "SELECT e.id,e.kind,e.tag,a.description,e.oracle_s_loc,e.scanned_s_loc,e.scanned_at,"
         "CAST(julianday('now')-julianday(e.scanned_at) AS INTEGER) age_days,e.scanned_by,"
         "e.verified_by,e.state,e.session,e.department FROM pam_exception e LEFT JOIN pam_asset a "
         "ON a.company=e.company AND a.tag=e.tag WHERE e.company=?1 AND (?2='' OR "
         "e.department=?2) AND e.state IN('OPEN','VERIFYING') AND e.id>?3 AND (?5='' OR "
         "substr(e.tag,1,length(?5))=?5) AND EXISTS(SELECT 1 FROM pam_member pm WHERE "
         "pm.company=?1 AND pm.user=?6 AND pm.department=e.department) ORDER BY e.id LIMIT ?4"},
        {"approvals",
         "SELECT t.id,t.asset,t.tag,a.description,t.from_s_loc,t.to_s_loc,t.move_type,t.return_date,"
         "t.reason,t.requested_by,t.origin_custodian,t.origin_state,t.dest_custodian,t.dest_state,"
         "t.state,t.department FROM pam_transfer t JOIN pam_asset a ON a.id=t.asset WHERE "
         "t.company=?1 AND t.state='SUBMITTED' AND "
         "((t.origin_custodian=?6 AND t.origin_state='PENDING') OR (t.dest_custodian=?6 AND "
         "t.dest_state='PENDING')) AND t.id>?3 AND (?5='' OR substr(t.tag,1,length(?5))=?5) "
         "AND " TRANSFER_SCOPE("?2", "?6") " ORDER BY t.id LIMIT ?4"},
        {"transfers",
         "SELECT t.id,t.asset,t.tag,a.description,t.from_s_loc,t.to_s_loc,t.move_type,t.return_date,"
         "t.reason,t.requested_by,t.origin_custodian,t.origin_state,t.dest_custodian,t.dest_state,"
         "t.state,t.department FROM pam_transfer t JOIN pam_asset a ON a.id=t.asset WHERE "
         "t.company=?1 AND t.state IN('SUBMITTED','APPROVED') AND "
         "t.id>?3 AND (?5='' OR substr(t.tag,1,length(?5))=?5) AND "
         TRANSFER_SCOPE("?2", "?6") " ORDER BY t.id LIMIT ?4"},
        {"awaiting",
         "SELECT t.id,t.asset,t.tag,a.description,t.from_s_loc,t.to_s_loc,t.move_type,t.return_date,"
         "t.reason,t.requested_by,t.origin_custodian,t.origin_state,t.dest_custodian,t.dest_state,"
         "t.state,t.department FROM pam_transfer t JOIN pam_asset a ON a.id=t.asset WHERE "
         "t.company=?1 AND t.state='SUBMITTED' AND "
         "t.id>?3 AND (?5='' OR substr(t.tag,1,length(?5))=?5) AND "
         TRANSFER_SCOPE("?2", "?6") " ORDER BY t.id LIMIT ?4"},
        {"ready",
         "SELECT t.id,t.asset,t.tag,a.description,t.from_s_loc,t.to_s_loc,t.origin_custodian,"
         "t.dest_custodian,t.state,t.department FROM pam_transfer t JOIN pam_asset a ON "
         "a.id=t.asset WHERE t.company=?1 AND t.state IN('APPROVED','FAILED') AND "
         "t.move_type='PERMANENT' AND t.id>?3 AND (?5='' OR substr(t.tag,1,length(?5))=?5) AND "
         TRANSFER_SCOPE("?2", "?6") " ORDER BY t.id LIMIT ?4"},
        {"batches",
         "SELECT b.id,b.method,b.state,b.created_by,b.created_at,b.locked_at,"
         "(SELECT coalesce(sum(r.n),0) " VISIBLE_BATCH_COUNTERS ") lines,"
         "(SELECT coalesce(sum(r.n),0) " VISIBLE_BATCH_COUNTERS " AND r.status='POSTED') posted,"
         "(SELECT coalesce(sum(r.n),0) " VISIBLE_BATCH_COUNTERS " AND r.status='FAILED') failed "
         "FROM pam_batch b WHERE b.company=?1 AND b.id>?3 AND ?5=?5 AND "
         "(EXISTS(SELECT 1 " VISIBLE_BATCH_COUNTERS " AND r.n>0) OR (b.created_by=?6 AND "
         "NOT EXISTS(SELECT 1 FROM pam_batch_summary r WHERE r.batch=b.id AND r.n>0) AND "
         "EXISTS(SELECT 1 FROM pam_member pm WHERE pm.company=b.company AND pm.user=?6 "
         "AND (?2='' OR pm.department=?2)))) ORDER BY b.id LIMIT ?4"},
        {"flags",
         /* One asset can carry several flags: the flag's own rowid is the key. */
         "SELECT f.rowid id,f.asset,f.rule,f.detail,a.tag,a.tag_raw,a.description,a.po,a.cost_raw,"
         "a.s_loc_raw,a.serial_raw,f.department FROM pam_flag f JOIN pam_asset a ON a.id=f.asset "
         "WHERE f.company=?1 AND (?2='' OR f.department=?2) AND f.state='OPEN' AND f.rowid>?3 AND "
         "(?5='' OR f.rule=?5) AND EXISTS(SELECT 1 FROM pam_member pm WHERE pm.company=?1 AND "
         "pm.user=?6 AND pm.department=f.department) ORDER BY f.rowid LIMIT ?4"},
        {"lookups",
         "SELECT l.rowid id,l.kind,l.raw,(SELECT coalesce(sum(r.n),0) " VISIBLE_LOOKUP_COUNTERS
         ") rows FROM pam_lookup l WHERE l.company=?1 AND l.state='PENDING' AND l.rowid>?3 AND "
         "(?5='' OR l.kind=?5) AND EXISTS(SELECT 1 " VISIBLE_LOOKUP_COUNTERS
         ") ORDER BY l.rowid LIMIT ?4"},
        {"disposals",
         "SELECT d.id,a.tag,a.description,a.cost_raw,a.s_loc,d.reason,d.requested_by,"
         "d.requested_at,d.decided_by,d.state,d.department FROM pam_disposal d JOIN pam_asset a ON "
         "a.id=d.asset WHERE d.company=?1 AND (?2='' OR d.department=?2) AND d.state "
         "IN('SUBMITTED','APPROVED') AND d.id>?3 AND (?5='' OR substr(a.tag,1,length(?5))=?5) AND "
         "EXISTS(SELECT 1 FROM pam_member pm WHERE pm.company=?1 AND pm.user=?6 AND "
         "pm.department=d.department) ORDER BY d.id LIMIT ?4"},
    };
    for (size_t i = 0; i < sizeof queues / sizeof *queues; ++i)
        if (!strcmp(queues[i].name, queue))
            return queues[i].sql;
    return NULL;
}

ERP_API char *erp_pam_page(Store *s, const char *user, const char *company, const char *department,
                           const char *queue, const char *term, int64_t after, int limit) {
    if (!view(s, user, company))
        return NULL;
    const char *q = queue_sql(opt(queue));
    if (!q) {
        snprintf(s->error, sizeof s->error, "UNKNOWN_QUEUE");
        return NULL;
    }
    if (limit < 1 || limit > 500)
        limit = 100;
    /* One extra row tells whether another page exists. */
    sqlite3_stmt *p =
        prepare(s, q, "ttiitt", company, department, after, (int64_t)limit + 1, term, user);
    if (!p)
        return NULL;
    Json j = {0};
    raw(&j, "{\"rows\":[");
    int rc = SQLITE_DONE, n = 0;
    int64_t last = 0;
    while (n < limit && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        if (n++)
            raw(&j, ",");
        emit_row(&j, p);
        last = sqlite3_column_int64(p, 0);
    }
    int more = n == limit && sqlite3_step(p) == SQLITE_ROW;
    if (n < limit && rc != SQLITE_DONE) {
        snprintf(s->error, sizeof s->error, "%s", sqlite3_errmsg(s->db));
        j.failed = 1;
    }
    sqlite3_finalize(p);
    if (more)
        fmt(&j, "],\"next\":%lld}", (long long)last);
    else
        raw(&j, "],\"next\":null}");
    return finish(&j);
}

/* Document metadata is read by asset and rowid; the caller owns the returned JSON as usual. */
ERP_API char *erp_pam_documents(Store *s, const char *user, const char *company, int64_t asset,
                                 int64_t after, int limit) {
    if (!view(s, user, company))
        return NULL;
    int visible = pam_asset_visible(s, user, company, asset);
    if (visible != 1) {
        if (!visible)
            snprintf(s->error, sizeof s->error, "UNKNOWN_ASSET");
        return NULL;
    }
    if (after < 0 || limit < 1 || limit > 100) {
        snprintf(s->error, sizeof s->error, "INVALID_PAGE");
        return NULL;
    }
    sqlite3_stmt *p = prepare(s,
        "SELECT rowid id,kind,path,sha256,added_by,added_at FROM pam_document "
        "WHERE asset=?1 AND rowid>?2 ORDER BY rowid LIMIT ?3",
        "iii", asset, after, (int64_t)limit + 1);
    if (!p)
        return NULL;
    Json j = {0};
    raw(&j, "{\"rows\":[");
    int rc = SQLITE_DONE, n = 0;
    int64_t last = 0;
    while (n < limit && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        if (n++)
            raw(&j, ",");
        emit_row(&j, p);
        last = sqlite3_column_int64(p, 0);
    }
    int more = 0;
    if (n == limit) {
        rc = sqlite3_step(p);
        more = rc == SQLITE_ROW;
    }
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        snprintf(s->error, sizeof s->error, "%s", sqlite3_errmsg(s->db));
        j.failed = 1;
    }
    sqlite3_finalize(p);
    if (more)
        fmt(&j, "],\"next\":%lld}", (long long)last);
    else
        raw(&j, "],\"next\":null}");
    return finish(&j);
}

/* The inspector: asset, open and resolved flags, custody history, transfers, activity. */
ERP_API char *erp_pam_asset(Store *s, const char *user, const char *company, int64_t id) {
    if (!view(s, user, company))
        return NULL;
    int visible = pam_asset_visible(s, user, company, id);
    if (visible < 0)
        return NULL;
    if (!visible)
        id = 0; /* Same empty result for unknown and out-of-scope identifiers. */
    static const char *const parts[][2] = {
        {"asset",
         "SELECT a.id,a.tag,a.tag_raw,a.stock_no,a.description,a.hr,a.serial,a.serial_raw,"
         "a.serial_reason,a.manufacturer_raw,(SELECT canonical FROM pam_lookup WHERE "
         "company=a.company AND kind='MANUFACTURER' AND raw=a.manufacturer_raw AND "
         "state='APPROVED') manufacturer_reviewed,a.cc,a.po,a.cost_raw,a.cost_halalas,a.m_loc_raw,"
         "(SELECT canonical FROM pam_lookup WHERE company=a.company AND kind='MLOC' AND "
         "raw=a.m_loc_raw AND state='APPROVED') m_loc_reviewed,a.s_loc_raw,a.s_loc,"
         "a.date_received_raw,a.date_received,a.date_raw,a.date,a.cat,a.month,a.remarks,"
         "a.department,a.source_file,a.source_row,a.retired_ref,EXISTS(SELECT 1 FROM pam_transfer "
         "t WHERE t.asset=a.id AND t.state IN('SUBMITTED','APPROVED','IN_BATCH')) open_transfer,"
         "EXISTS(SELECT 1 FROM pam_disposal d WHERE d.asset=a.id AND d.state IN('SUBMITTED',"
         "'APPROVED')) open_disposal,(SELECT count(*) FROM pam_flag f WHERE f.asset=a.id AND "
         "f.state='OPEN') open_flags FROM pam_asset a WHERE a.id=?1 AND a.company=?2"},
        {"flags", "SELECT asset,rule,detail,state,decision,resolved_by,resolved_at FROM pam_flag "
                  "WHERE asset=?1 AND company=?2 ORDER BY rule"},
        {"custody", "SELECT transfer,from_s_loc,to_s_loc,oracle_ref,recorded_at FROM pam_custody c "
                    "WHERE asset=?1 AND ?2=?2 AND EXISTS(SELECT 1 FROM pam_asset a WHERE a.id=?1 AND a.company=?2) ORDER BY recorded_at"},
        {"transfers", "SELECT id,from_s_loc,to_s_loc,move_type,state,requested_by,requested_at "
                      "FROM pam_transfer WHERE asset=?1 AND company=?2 ORDER BY id"},
        {"documents", "SELECT rowid id,kind,path,sha256,added_by,added_at FROM pam_document WHERE "
                      "asset=?1 AND ?2=?2 AND EXISTS(SELECT 1 FROM pam_asset a WHERE a.id=?1 AND a.company=?2) ORDER BY rowid LIMIT 50"},
        {"activity",
         "SELECT e.id,e.stamp,e.action,e.data FROM event e JOIN pam_asset a ON a.id=?1 AND "
         "a.company=?2 WHERE e.company=?2 AND (e.ref=a.tag OR e.ref='ASSET-'||a.id OR e.ref IN("
         "SELECT 'TR-'||id FROM pam_transfer WHERE asset=a.id) OR e.ref IN(SELECT 'DSP-'||id FROM "
         "pam_disposal WHERE asset=a.id)) ORDER BY e.id"},
    };
    Json j = {0};
    raw(&j, "{");
    for (size_t i = 0; i < sizeof parts / sizeof *parts && !j.failed; ++i) {
        sqlite3_stmt *p = prepare(s, parts[i][1], "it", id, company);
        if (!p) {
            j.failed = 1;
            break;
        }
        if (i)
            raw(&j, ",");
        str(&j, parts[i][0]);
        raw(&j, ":");
        if (rows(&j, s, p) < 0)
            j.failed = 1;
        sqlite3_finalize(p);
    }
    raw(&j, "}");
    return finish(&j);
}

/* Inventory lists use the same asset membership rule as the inspector. A location can contain
   assets owned by another department, so the session's location permission alone is insufficient. */
#define SESSION_ASSET_SCOPE \
    "EXISTS(SELECT 1 FROM pam_member pm WHERE pm.company=a.company AND pm.user=?3 AND " \
    "(pm.department=a.department OR EXISTS(SELECT 1 FROM pam_transfer t JOIN pam_location dl " \
    "ON dl.company=t.company AND dl.s_loc=t.to_s_loc WHERE t.company=a.company AND " \
    "t.asset=a.id AND t.state IN('SUBMITTED','APPROVED','IN_BATCH','FAILED') AND " \
    "dl.department=pm.department)))"
ERP_API char *erp_pam_session(Store *s, const char *user, const char *company, int64_t session) {
    if (!view(s, user, company))
        return NULL;
    sqlite3_stmt *permission = prepare(s,
        "SELECT EXISTS(SELECT 1 FROM pam_session x JOIN pam_location l ON l.company=x.company "
        "AND l.s_loc=x.s_loc JOIN pam_member pm ON pm.company=x.company AND "
        "pm.department=l.department AND pm.user=?3 WHERE x.id=?1 AND x.company=?2)",
        "itt", session, company, user);
    if (!permission)
        return NULL;
    int rc = sqlite3_step(permission);
    int visible = rc == SQLITE_ROW && sqlite3_column_int(permission, 0);
    sqlite3_finalize(permission);
    if (rc != SQLITE_ROW) {
        snprintf(s->error, sizeof s->error, "%s", sqlite3_errmsg(s->db));
        return NULL;
    }
    if (!visible)
        session = 0;
    static const char *const parts[][2] = {
        {"session", "SELECT id,s_loc,started_by,started_at,closed_by,closed_at FROM pam_session "
                    "WHERE id=?1 AND company=?2 AND ?3=?3"},
        {"found",
         "SELECT a.id,a.tag,a.description,a.serial,a.s_loc,c.scanned_at FROM pam_scan c JOIN "
         "pam_session x ON x.id=c.session JOIN pam_asset a ON a.company=x.company AND a.tag=c.tag "
         "AND a.retired_ref IS NULL WHERE c.session=?1 AND x.company=?2 AND a.s_loc=x.s_loc AND "
         SESSION_ASSET_SCOPE " ORDER BY c.scanned_at DESC LIMIT 500"},
        {"unexpected",
         "SELECT coalesce(a.id,0) id,c.tag,a.description,a.serial,a.s_loc,c.scanned_at FROM "
         "pam_scan c JOIN pam_session x ON x.id=c.session LEFT JOIN pam_asset a ON "
         "a.company=x.company AND a.tag=c.tag AND a.retired_ref IS NULL WHERE c.session=?1 AND "
         "x.company=?2 AND (a.id IS NULL OR a.s_loc<>x.s_loc) AND (a.id IS NULL OR "
         SESSION_ASSET_SCOPE ") ORDER BY c.scanned_at DESC LIMIT 500"},
        {"missing",
         "SELECT a.id,a.tag,a.description,a.serial,a.s_loc,NULL scanned_at FROM pam_session x JOIN "
         "pam_asset a ON a.company=x.company AND a.s_loc=x.s_loc AND a.tag IS NOT NULL AND "
         "a.retired_ref IS NULL WHERE x.id=?1 AND x.company=?2 AND " SESSION_ASSET_SCOPE
         " AND NOT EXISTS(SELECT 1 FROM "
         "pam_scan c WHERE c.session=x.id AND c.tag=a.tag) ORDER BY a.tag LIMIT 500"},
        {"open", "SELECT x.id FROM pam_session x JOIN pam_location l ON l.company=x.company "
                 "AND l.s_loc=x.s_loc JOIN pam_member pm ON pm.company=x.company AND "
                 "pm.department=l.department AND pm.user=?3 WHERE x.company=?2 AND "
                 "x.closed_at IS NULL AND ?1=?1 ORDER BY x.id"},
    };
    Json j = {0};
    raw(&j, "{");
    for (size_t i = 0; i < sizeof parts / sizeof *parts && !j.failed; ++i) {
        sqlite3_stmt *p = prepare(s, parts[i][1], "itt", session, company, user);
        if (!p) {
            j.failed = 1;
            break;
        }
        if (i)
            raw(&j, ",");
        str(&j, parts[i][0]);
        raw(&j, ":");
        if (rows(&j, s, p) < 0)
            j.failed = 1;
        sqlite3_finalize(p);
    }
    raw(&j, "}");
    return finish(&j);
}
#undef SESSION_ASSET_SCOPE

/* A single bounded read for the newest draft; no scan of the first N batches in the UI. */
ERP_API char *erp_pam_draft_batch(Store *s, const char *user, const char *company,
                                  const char *department) {
    if (!view(s, user, company))
        return NULL;
    return array(s, prepare(s,
        "SELECT b.id,b.method,b.state,b.created_by,b.created_at,b.locked_at FROM pam_batch b "
        "WHERE b.company=?1 AND b.state='DRAFT' AND (EXISTS(SELECT 1 FROM pam_batch_line l "
        "JOIN pam_transfer t ON t.id=l.transfer WHERE l.batch=b.id AND t.company=b.company AND "
        TRANSFER_SCOPE("?2", "?3") ") OR (b.created_by=?3 AND "
        "NOT EXISTS(SELECT 1 FROM pam_batch_line l WHERE l.batch=b.id) AND "
        "EXISTS(SELECT 1 FROM pam_member pm WHERE pm.company=b.company AND pm.user=?3 "
        "AND (?2='' OR pm.department=?2)))) ORDER BY b.id DESC LIMIT 1",
        "ttt", company, department, user));
}

ERP_API char *erp_pam_batch_lines(Store *s, const char *user, const char *company, int64_t batch) {
    if (!view(s, user, company))
        return NULL;
    return array(s,
                 prepare(s,
                         "SELECT l.transfer id,t.tag,t.from_s_loc,t.to_s_loc,t.origin_custodian,"
                         "t.dest_custodian,l.status,l.oracle_ref,l.message FROM pam_batch_line l "
                         "JOIN pam_batch b ON b.id=l.batch JOIN pam_transfer t ON "
                         "t.id=l.transfer WHERE l.batch=?1 AND b.company=?2 AND t.company=b.company "
                         "AND " TRANSFER_SCOPE("''", "?3") " ORDER BY l.transfer",
                         "itt", batch, company, user));
}
