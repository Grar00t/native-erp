#include "pam.h"
#include "access.h"
#include "audit.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define NOW "strftime('%Y-%m-%dT%H:%M:%fZ','now')"

static int fail(Store *s, const char *code) {
    snprintf(s->error, sizeof s->error, "%s", code);
    return 0;
}
static int filled(const char *v) {
    return v && *v;
}

/* types: 't' text (NULL binds NULL), 'i' int64. */
static int bindv(sqlite3_stmt *p, const char *types, va_list a) {
    for (int i = 0; types[i]; ++i) {
        int rc;
        if (types[i] == 'i') {
            rc = sqlite3_bind_int64(p, i + 1, va_arg(a, int64_t));
        } else {
            const char *v = va_arg(a, const char *);
            rc = v ? sqlite3_bind_text(p, i + 1, v, -1, SQLITE_TRANSIENT)
                   : sqlite3_bind_null(p, i + 1);
        }
        if (rc != SQLITE_OK)
            return 0;
    }
    return 1;
}
/* Executes a statement to completion. Constraint failures keep SQLite's message in s->error. */
static int qx(Store *s, const char *q, const char *types, ...) {
    sqlite3_stmt *p = NULL;
    va_list a;
    va_start(a, types);
    int ok = sqlite3_prepare_v2(s->db, q, -1, &p, NULL) == SQLITE_OK && bindv(p, types, a);
    va_end(a);
    int rc = ok ? sqlite3_step(p) : SQLITE_ERROR;
    while (rc == SQLITE_ROW)
        rc = sqlite3_step(p);
    ok = ok && rc == SQLITE_DONE;
    if (!ok)
        fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    return ok;
}
/* First column of the first row as an integer; 0 when there is no row; -1 on error. */
static int64_t q1(Store *s, const char *q, const char *types, ...) {
    sqlite3_stmt *p = NULL;
    va_list a;
    va_start(a, types);
    int ok = sqlite3_prepare_v2(s->db, q, -1, &p, NULL) == SQLITE_OK && bindv(p, types, a);
    va_end(a);
    int64_t result = -1;
    if (ok) {
        int rc = sqlite3_step(p);
        result = rc == SQLITE_ROW ? sqlite3_column_int64(p, 0) : rc == SQLITE_DONE ? 0 : -1;
    }
    if (result < 0)
        fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    return result;
}
/* First column of the first row as text into out; 1 row, 0 no row, -1 error. */
static int qt(Store *s, char *out, size_t size, const char *q, const char *types, ...) {
    sqlite3_stmt *p = NULL;
    va_list a;
    va_start(a, types);
    int ok = sqlite3_prepare_v2(s->db, q, -1, &p, NULL) == SQLITE_OK && bindv(p, types, a);
    va_end(a);
    int result = -1;
    out[0] = 0;
    if (ok) {
        int rc = sqlite3_step(p);
        if (rc == SQLITE_ROW) {
            const unsigned char *v = sqlite3_column_text(p, 0);
            snprintf(out, size, "%s", v ? (const char *)v : "");
            result = 1;
        } else if (rc == SQLITE_DONE) {
            result = 0;
        }
    }
    if (result < 0)
        fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    return result;
}
static int event(Store *s, const char *company, const char *ref, const char *action,
                 const char *user, const char *detail) {
    char *data = sqlite3_mprintf("by=%q;%s", user, detail ? detail : "");
    int ok = data && audit_append(s, company, ref && *ref ? ref : "-", action, data);
    sqlite3_free(data);
    return ok;
}
/* Maps a constraint message raised inside a transaction to a stable code. */
static int constraint(Store *s, const char *needle, const char *code) {
    if (strstr(s->error, needle))
        snprintf(s->error, sizeof s->error, "%s", code);
    return 0;
}
static int done(Store *s, int ok) {
    char saved[sizeof s->error];
    memcpy(saved, s->error, sizeof saved);
    int result = store_finish(s, ok);
    if (!ok)
        memcpy(s->error, saved, sizeof saved);
    return result;
}

/* ---- parsers ------------------------------------------------------------------------------ */
static void trim(const char *in, char *out, size_t size) {
    const char *b = in ? in : "";
    while (*b && isspace((unsigned char)*b))
        ++b;
    size_t n = strlen(b);
    while (n && isspace((unsigned char)b[n - 1]))
        --n;
    if (n >= size)
        n = size - 1;
    memcpy(out, b, n);
    out[n] = 0;
}
static int is_na(const char *v) {
    return !*v || !strcmp(v, "N/A") || !strcmp(v, "n/a") || !strcmp(v, "N/a");
}

int pam_parse_amount(const char *text, int64_t *halalas) {
    char t[64];
    trim(text, t, sizeof t);
    const char *p = t;
    if (!strncmp(p, "SAR", 3))
        for (p += 3; *p == ' '; ++p) {
        }
    int64_t whole = 0;
    int digits = 0, group = -1;
    for (; *p && *p != '.'; ++p) {
        if (*p == ',') {
            if (!digits || (group >= 0 && group != 3))
                return 0;
            group = 0;
            continue;
        }
        if (!isdigit((unsigned char)*p) || whole > (INT64_MAX - 9) / 10 / 100)
            return 0;
        whole = whole * 10 + (*p - '0');
        ++digits;
        if (group >= 0)
            ++group;
    }
    if (!digits || (group >= 0 && group != 3))
        return 0;
    int64_t cents = 0;
    if (*p == '.') {
        ++p;
        int n = 0;
        for (; isdigit((unsigned char)*p) && n < 2; ++p, ++n)
            cents = cents * 10 + (*p - '0');
        if (*p || n == 0)
            return 0;
        if (n == 1)
            cents *= 10;
    }
    *halalas = whole * 100 + cents;
    return 1;
}

int pam_parse_date(const char *text, char out[11]) {
    static const char *const months[] = {"jan", "feb", "mar", "apr", "may", "jun",
                                         "jul", "aug", "sep", "oct", "nov", "dec"};
    static const int days[] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    char t[32];
    trim(text, t, sizeof t);
    int y = 0, m = 0, d = 0;
    char mon[4] = {0};
    int n = 0;
    if (sscanf(t, "%4d-%2d-%2d%n", &y, &m, &d, &n) == 3 && n == (int)strlen(t) && n == 10) {
    } else if (sscanf(t, "%2d-%3[A-Za-z]-%4d%n", &d, mon, &y, &n) == 3 && n == (int)strlen(t)) {
        size_t ylen = strlen(strrchr(t, '-') + 1);
        if (ylen == 2)
            y += 2000; /* two-digit years: pivot 2000 (UNVERIFIED U2) */
        else if (ylen != 4)
            return 0;
        for (int i = 0; i < 12; ++i)
            if (tolower((unsigned char)mon[0]) == months[i][0] &&
                tolower((unsigned char)mon[1]) == months[i][1] &&
                tolower((unsigned char)mon[2]) == months[i][2])
                m = i + 1;
    } else {
        return 0;
    }
    if (m < 1 || m > 12 || d < 1 || d > days[m - 1] || y < 1900 || y > 2999)
        return 0;
    if (m == 2 && d == 29 && !((y % 4 == 0 && y % 100 != 0) || y % 400 == 0))
        return 0;
    char buffer[32];
    snprintf(buffer, sizeof buffer, "%04d-%02d-%02d", y, m, d);
    memcpy(out, buffer, 11);
    return 1;
}

int pam_sloc_normalise(const char *raw, char *out, size_t size) {
    size_t n = 0;
    for (const char *p = raw ? raw : ""; *p; ++p) {
        if (isspace((unsigned char)*p))
            continue;
        if (n + 1 >= size)
            return 0;
        out[n++] = *p;
    }
    out[n] = 0;
    return 1;
}

/* <digits>.<2 letters>.<2 letters or digits>.<3 digits>, e.g. 1.CM.01.380 or 1.CB.GR.304.
   Derived from two observed examples (UNVERIFIED U1). */
int pam_sloc_valid(const char *v) {
    const char *p = v;
    int n = 0;
    while (isdigit((unsigned char)*p))
        ++p, ++n;
    if (!n || *p++ != '.')
        return 0;
    for (n = 0; n < 2; ++n, ++p)
        if (!isupper((unsigned char)*p))
            return 0;
    if (*p++ != '.')
        return 0;
    for (n = 0; n < 2; ++n, ++p)
        if (!isupper((unsigned char)*p) && !isdigit((unsigned char)*p))
            return 0;
    if (*p++ != '.')
        return 0;
    for (n = 0; n < 3; ++n, ++p)
        if (!isdigit((unsigned char)*p))
            return 0;
    return *p == 0;
}

/* ---- set-up ------------------------------------------------------------------------------- */
int pam_department_add(Store *s, const char *user, const char *company, const char *code,
                       const char *name_en, const char *name_ar) {
    if (!access_require(s, user, company, "pam", "admin", code))
        return 0;
    if (!filled(code) || !filled(name_en) || !filled(name_ar))
        return fail(s, "INVALID_DEPARTMENT");
    if (!store_begin(s))
        return 0;
    int ok = qx(s, "INSERT INTO pam_department VALUES(?1,?2,?3,?4)", "tttt", company, code, name_en,
                name_ar) &&
             event(s, company, code, "PAM_DEPARTMENT", user, NULL);
    return done(s, ok || constraint(s, "UNIQUE", "DEPARTMENT_EXISTS"));
}

int pam_location_add(Store *s, const char *user, const char *company, const char *s_loc,
                     const char *m_loc, const char *department, const char *custodian) {
    if (!access_require(s, user, company, "pam", "admin", s_loc))
        return 0;
    if (!filled(s_loc) || !pam_sloc_valid(s_loc))
        return fail(s, "SLOC_FORMAT");
    if (!filled(m_loc) || !filled(department) || !filled(custodian))
        return fail(s, "INVALID_LOCATION");
    if (!store_begin(s))
        return 0;
    int ok = qx(s, "INSERT INTO pam_location VALUES(?1,?2,?3,?4,?5)", "ttttt", company, s_loc,
                m_loc, department, custodian);
    if (ok) {
        char *d = sqlite3_mprintf("custodian=%q;department=%q", custodian, department);
        ok = d && event(s, company, s_loc, "PAM_LOCATION", user, d);
        sqlite3_free(d);
    } else {
        (void)(constraint(s, "UNIQUE", "LOCATION_EXISTS") ||
               constraint(s, "FOREIGN", "UNKNOWN_REFERENCE"));
    }
    return done(s, ok);
}

static int member_role(const char *role) {
    return role && (!strcmp(role, "custodian") || !strcmp(role, "inventory") ||
                    !strcmp(role, "pam_admin") || !strcmp(role, "approver") ||
                    !strcmp(role, "viewer"));
}

int pam_member_add(Store *s, const char *user, const char *company, const char *department,
                   const char *member, const char *role) {
    if (!access_require(s, user, company, "pam", "admin", department))
        return 0;
    if (!filled(department) || !filled(member) || !member_role(role))
        return fail(s, "INVALID_MEMBER");
    if (!store_begin(s))
        return 0;
    int ok = qx(s, "INSERT INTO pam_member VALUES(?1,?2,?3,?4)", "tttt", company, department,
                member, role);
    if (ok) {
        char *d = sqlite3_mprintf("member=%q;role=%q", member, role);
        ok = d && event(s, company, department, "PAM_MEMBER", user, d);
        sqlite3_free(d);
    } else {
        (void)(constraint(s, "UNIQUE", "MEMBER_EXISTS") ||
               constraint(s, "FOREIGN", "UNKNOWN_REFERENCE"));
    }
    return done(s, ok);
}

int pam_asset_visible(Store *s, const char *user, const char *company, int64_t asset) {
    return (int)q1(s,
        "SELECT EXISTS(SELECT 1 FROM pam_asset a WHERE a.id=?1 AND a.company=?2 AND "
        "EXISTS(SELECT 1 FROM pam_member pm WHERE pm.company=a.company AND pm.user=?3 AND "
        "(pm.department=a.department OR EXISTS(SELECT 1 FROM pam_transfer t JOIN pam_location "
        "l ON l.company=t.company AND l.s_loc=t.to_s_loc WHERE t.asset=a.id AND "
        "t.company=a.company AND t.state IN('SUBMITTED','APPROVED','IN_BATCH','FAILED') "
        "AND l.department=pm.department))))", "itt", asset, company, user);
}

/* ---- import (data-quality rules DQ1-DQ8) -------------------------------------------------- */
static int flag(Store *s, int64_t asset, const char *rule, const char *detail) {
    return qx(s,
              "INSERT OR IGNORE INTO pam_flag(asset,rule,company,department,detail) SELECT "
              "id,?2,company,department,?3 FROM pam_asset WHERE id=?1",
              "itt", asset, rule, detail);
}

int64_t pam_import_row(Store *s, const char *user, const char *company, const char *department,
                       const char *source_file, int64_t source_row,
                       const char *const f[PAM_FIELDS]) {
    if (!access_require(s, user, company, "pam", "import", source_file))
        return 0;
    if (!filled(department) || !filled(source_file) || source_row <= 0)
        return fail(s, "INVALID_SOURCE");
    for (int i = 0; i < PAM_FIELDS; ++i)
        if (!f[i] || strlen(f[i]) > 512)
            return fail(s, "INVALID_FIELD");
    char tag[128], serial[256], sloc[128];
    trim(f[PAM_TAG], tag, sizeof tag);
    trim(f[PAM_SERIAL], serial, sizeof serial);
    if (!pam_sloc_normalise(f[PAM_SLOC], sloc, sizeof sloc))
        return fail(s, "INVALID_FIELD");
    int untagged = is_na(tag), no_serial = is_na(serial);
    int64_t cost = 0;
    int cost_ok = pam_parse_amount(f[PAM_COST], &cost);
    char received[11], dated[11];
    int received_ok = pam_parse_date(f[PAM_DATE_RECEIVED], received);
    int dated_ok = pam_parse_date(f[PAM_DATE], dated);
    char probe[2];
    if (!store_begin(s))
        return 0;
    int ok = 1;
    if (!untagged) {
        char where[160];
        int found = qt(s, where, sizeof where,
                       "SELECT source_file||':'||source_row FROM pam_asset WHERE company=?1 AND "
                       "tag=?2",
                       "tt", company, tag);
        if (found != 0) {
            if (found > 0)
                snprintf(s->error, sizeof s->error, "DUPLICATE_TAG:%s", where);
            return done(s, 0);
        }
    }
    ok = qx(s,
            "INSERT INTO pam_asset(company,department,tag,tag_raw,stock_no,description,hr,serial,"
            "serial_raw,manufacturer_raw,cc,po,cost_raw,cost_halalas,m_loc_raw,s_loc_raw,s_loc,"
            "date_received_raw,date_received,date_raw,date,cat,month,remarks,source_file,"
            "source_row) VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16,?17,?18,"
            "?19,?20,?21,?22,?23,?24,?25,?26)",
            "ttttttttttttttttttttttttti", company, department, untagged ? NULL : tag, f[PAM_TAG],
            f[PAM_STOCK_NO], f[PAM_DESCRIPTION], f[PAM_HR], no_serial ? NULL : serial,
            f[PAM_SERIAL], f[PAM_MANUFACTURER], f[PAM_CC], f[PAM_PO], f[PAM_COST],
            (const char *)NULL, f[PAM_MLOC], f[PAM_SLOC], sloc, f[PAM_DATE_RECEIVED],
            received_ok ? received : NULL, f[PAM_DATE], dated_ok ? dated : NULL, f[PAM_CAT],
            f[PAM_MONTH], f[PAM_REMARKS], source_file, source_row);
    if (!ok) {
        (void)(constraint(s, "UNIQUE constraint failed: pam_asset.company, pam_asset.source_file",
                          "ROW_ALREADY_IMPORTED") ||
               constraint(s, "FOREIGN", "UNKNOWN_DEPARTMENT"));
        return done(s, 0);
    }
    int64_t id = sqlite3_last_insert_rowid(s->db);
    if (cost_ok)
        ok = qx(s, "UPDATE pam_asset SET cost_halalas=?2 WHERE id=?1", "ii", id, cost);
    else
        ok = flag(s, id, "COST_UNPARSED", f[PAM_COST]);
    /* DQ1 S/LOC: format, then the reviewed location list. */
    char detail[600];
    char raw_trim[256];
    trim(f[PAM_SLOC], raw_trim, sizeof raw_trim);
    if (ok && (strcmp(raw_trim, sloc) || !pam_sloc_valid(sloc))) {
        snprintf(detail, sizeof detail, "%s -> %s", f[PAM_SLOC], sloc);
        ok = flag(s, id, "SLOC_FORMAT", detail);
    }
    if (ok && q1(s, "SELECT count(*) FROM pam_location WHERE company=?1 AND s_loc=?2", "tt",
                 company, sloc) == 0)
        ok = flag(s, id, "SLOC_UNKNOWN", sloc);
    /* DQ2/DQ3: one pending review per distinct as-entered value. */
    if (ok)
        ok =
            qx(s, "INSERT OR IGNORE INTO pam_lookup(company,kind,raw) VALUES(?1,'MANUFACTURER',?2)",
               "tt", company, f[PAM_MANUFACTURER]) &&
            qx(s, "INSERT OR IGNORE INTO pam_lookup(company,kind,raw) VALUES(?1,'MLOC',?2)", "tt",
               company, f[PAM_MLOC]);
    /* DQ4: zero cost on a P.O. that has a priced item (either import order). */
    if (ok && cost_ok && filled(f[PAM_PO])) {
        if (cost == 0 && q1(s,
                            "SELECT count(*) FROM pam_asset WHERE company=?1 AND po=?2 AND "
                            "cost_halalas>0",
                            "tt", company, f[PAM_PO]) > 0)
            ok = flag(s, id, "ZERO_COST_BUNDLED", f[PAM_PO]);
        else if (cost > 0)
            ok = qx(s,
                    "INSERT OR IGNORE INTO pam_flag(asset,rule,company,department,detail) SELECT "
                    "id,'ZERO_COST_BUNDLED',company,department,po FROM pam_asset WHERE company=?1 "
                    "AND po=?2 AND cost_halalas=0",
                    "tt", company, f[PAM_PO]);
    }
    /* DQ5: no tag, or "N/A" serial. */
    if (ok && untagged)
        ok = flag(s, id, "UNTAGGED", f[PAM_TAG]);
    if (ok && no_serial)
        ok = flag(s, id, "NO_SERIAL_REASON", f[PAM_SERIAL]);
    /* DQ6: dates stored as text. Empty dates are not flagged. */
    trim(f[PAM_DATE_RECEIVED], probe, sizeof probe);
    if (ok && !received_ok && *probe)
        ok = flag(s, id, "DATE_RECEIVED_UNPARSED", f[PAM_DATE_RECEIVED]);
    trim(f[PAM_DATE], probe, sizeof probe);
    if (ok && !dated_ok && *probe)
        ok = flag(s, id, "DATE_UNPARSED", f[PAM_DATE]);
    if (ok) {
        char ref[160];
        snprintf(ref, sizeof ref, "%s", untagged ? "UNTAGGED" : tag);
        char *d = sqlite3_mprintf("file=%q;row=%lld", source_file, (long long)source_row);
        ok = d && event(s, company, ref, "PAM_IMPORT", user, d);
        sqlite3_free(d);
    }
    return done(s, ok) ? id : 0;
}

int pam_lookup_review(Store *s, const char *user, const char *company, const char *kind,
                      const char *raw, const char *canonical) {
    if (!access_require(s, user, company, "pam", "review", raw))
        return 0;
    if (!filled(canonical))
        return fail(s, "CANONICAL_REQUIRED");
    if (!store_begin(s))
        return 0;
    int ok =
        qx(s,
           "UPDATE pam_lookup SET canonical=?4,state='APPROVED',reviewed_by=?5,reviewed_at=" NOW
           " WHERE company=?1 AND kind=?2 AND raw=?3",
           "ttttt", company, kind, raw, canonical, user) &&
        (sqlite3_changes(s->db) == 1 || fail(s, "UNKNOWN_LOOKUP"));
    if (ok) {
        char *d = sqlite3_mprintf("kind=%q;raw=%q;canonical=%q", kind, raw, canonical);
        ok = d && event(s, company, raw, "PAM_LOOKUP", user, d);
        sqlite3_free(d);
    }
    return done(s, ok);
}

static int resolve(Store *s, int64_t asset, const char *rule, const char *decision,
                   const char *user) {
    return qx(s,
              "UPDATE pam_flag SET state='RESOLVED',decision=?3,resolved_by=?4,resolved_at=" NOW
              " WHERE asset=?1 AND rule=?2 AND state='OPEN'",
              "ittt", asset, rule, decision, user) &&
           (sqlite3_changes(s->db) == 1 || fail(s, "NO_OPEN_FLAG"));
}

int pam_flag_resolve(Store *s, const char *user, const char *company, int64_t asset,
                     const char *rule, const char *decision, const char *value) {
    if (!access_require(s, user, company, "pam", "review", rule))
        return 0;
    if (!filled(rule) || !filled(decision))
        return fail(s, "INVALID_DECISION");
    const char *v = value ? value : "";
    if (!store_begin(s))
        return 0;
    int ok = q1(s,
                "SELECT count(*) FROM pam_flag f JOIN pam_asset a ON a.id=f.asset WHERE "
                "f.asset=?1 AND f.rule=?2 AND f.state='OPEN' AND a.company=?3",
                "itt", asset, rule, company) == 1 ||
             fail(s, "NO_OPEN_FLAG");
    char note[600];
    snprintf(note, sizeof note, "%s:%s", decision, v);
    if (ok && !strcmp(rule, "SLOC_FORMAT") && !strcmp(decision, "ACCEPT")) {
        char raw[256], target[128];
        ok = qt(s, raw, sizeof raw, "SELECT s_loc_raw FROM pam_asset WHERE id=?1", "i", asset) == 1;
        if (ok && *v)
            snprintf(target, sizeof target, "%s", v);
        else if (ok)
            ok = pam_sloc_normalise(raw, target, sizeof target);
        ok = ok && (pam_sloc_valid(target) || fail(s, "SLOC_FORMAT"));
        /* One decision applies to every open flag with the same as-entered value. */
        ok = ok &&
             qx(s,
                "UPDATE pam_asset SET s_loc=?3 WHERE company=?1 AND s_loc_raw=?2 AND id IN(SELECT "
                "asset FROM pam_flag WHERE rule='SLOC_FORMAT' AND state='OPEN')",
                "ttt", company, raw, target) &&
             qx(s,
                "UPDATE pam_flag SET state='RESOLVED',decision=?3,resolved_by=?4,resolved_at=" NOW
                " WHERE rule='SLOC_FORMAT' AND state='OPEN' AND asset IN(SELECT id FROM pam_asset "
                "WHERE company=?1 AND s_loc_raw=?2)",
                "tttt", company, raw, note, user);
    } else if (ok && !strcmp(rule, "SLOC_UNKNOWN") && !strcmp(decision, "LOCATION_ADDED")) {
        ok = (q1(s,
                 "SELECT count(*) FROM pam_location l JOIN pam_asset a ON a.company=l.company AND "
                 "a.s_loc=l.s_loc WHERE a.id=?1",
                 "i", asset) == 1 ||
              fail(s, "LOCATION_NOT_IN_LIST")) &&
             resolve(s, asset, rule, note, user);
    } else if (ok && !strcmp(rule, "ZERO_COST_BUNDLED")) {
        if (!strcmp(decision, "COMPONENT"))
            ok = (q1(s,
                     "SELECT count(*) FROM pam_asset p JOIN pam_asset a ON a.company=p.company AND "
                     "a.po=p.po WHERE a.id=?1 AND p.tag=?2 AND p.cost_halalas>0",
                     "it", asset, v) == 1 ||
                  fail(s, "NOT_PRICED_ON_SAME_PO"));
        else if (!strcmp(decision, "FINANCE")) {
            int64_t amount = 0;
            ok = (pam_parse_amount(v, &amount) || fail(s, "INVALID_AMOUNT")) &&
                 qx(s, "UPDATE pam_asset SET cost_halalas=?2 WHERE id=?1", "ii", asset, amount);
        } else if (!strcmp(decision, "CONFIRMED"))
            ok = filled(v) || fail(s, "REASON_REQUIRED");
        else
            ok = fail(s, "INVALID_DECISION");
        ok = ok && resolve(s, asset, rule, note, user);
    } else if (ok && !strcmp(rule, "NO_SERIAL_REASON") && !strcmp(decision, "REASON")) {
        ok = (filled(v) || fail(s, "REASON_REQUIRED")) &&
             qx(s, "UPDATE pam_asset SET serial_reason=?2 WHERE id=?1", "it", asset, v) &&
             resolve(s, asset, rule, note, user);
    } else if (ok && !strcmp(rule, "COST_UNPARSED") && !strcmp(decision, "AMOUNT")) {
        int64_t amount = 0;
        ok = (pam_parse_amount(v, &amount) || fail(s, "INVALID_AMOUNT")) &&
             qx(s, "UPDATE pam_asset SET cost_halalas=?2 WHERE id=?1", "ii", asset, amount) &&
             resolve(s, asset, rule, note, user);
    } else if (ok && (!strcmp(rule, "DATE_RECEIVED_UNPARSED") || !strcmp(rule, "DATE_UNPARSED")) &&
               !strcmp(decision, "DATE")) {
        char iso[11];
        ok =
            (pam_parse_date(v, iso) || fail(s, "INVALID_DATE")) &&
            qx(s,
               !strcmp(rule, "DATE_UNPARSED") ? "UPDATE pam_asset SET date=?2 WHERE id=?1"
                                              : "UPDATE pam_asset SET date_received=?2 WHERE id=?1",
               "it", asset, iso) &&
            resolve(s, asset, rule, note, user);
    } else if (ok) {
        ok = fail(s, "INVALID_DECISION");
    }
    if (ok) {
        char ref[32];
        snprintf(ref, sizeof ref, "ASSET-%lld", (long long)asset);
        char *d = sqlite3_mprintf("rule=%q;decision=%q", rule, note);
        ok = d && event(s, company, ref, "PAM_FLAG", user, d);
        sqlite3_free(d);
    }
    return done(s, ok);
}

int pam_assign_tag(Store *s, const char *user, const char *company, int64_t asset,
                   const char *tag) {
    if (!access_require(s, user, company, "pam", "receive", tag))
        return 0;
    char t[128];
    trim(tag, t, sizeof t);
    if (is_na(t))
        return fail(s, "TAG_REQUIRED");
    if (!store_begin(s))
        return 0;
    int ok = qx(s, "UPDATE pam_asset SET tag=?3 WHERE id=?1 AND company=?2 AND tag IS NULL", "itt",
                asset, company, t);
    if (!ok)
        constraint(s, "UNIQUE", "TAG_IN_USE");
    else if (sqlite3_changes(s->db) != 1)
        ok = fail(s, "ALREADY_TAGGED");
    if (ok)
        ok = qx(s,
                "UPDATE pam_flag SET state='RESOLVED',decision='TAGGED:'||?2,resolved_by=?3,"
                "resolved_at=" NOW " WHERE asset=?1 AND rule='UNTAGGED' AND state='OPEN'",
                "itt", asset, t, user) &&
             event(s, company, t, "PAM_TAG", user, NULL);
    return done(s, ok);
}

/* ---- inventory ---------------------------------------------------------------------------- */
int64_t pam_session_open(Store *s, const char *user, const char *company, const char *s_loc) {
    if (!access_require(s, user, company, "pam", "scan", s_loc))
        return 0;
    if (!store_begin(s))
        return 0;
    int ok = qx(
        s, "INSERT INTO pam_session(company,s_loc,started_by,started_at) VALUES(?1,?2,?3," NOW ")",
        "ttt", company, s_loc, user);
    if (!ok)
        (void)(constraint(s, "UNIQUE", "SESSION_OPEN") ||
               constraint(s, "FOREIGN", "UNKNOWN_LOCATION"));
    int64_t id = ok ? sqlite3_last_insert_rowid(s->db) : 0;
    ok = ok && event(s, company, s_loc, "PAM_SESSION_OPEN", user, NULL);
    return done(s, ok) ? id : 0;
}

static int session_open(Store *s, const char *company, int64_t session, char *s_loc, size_t size) {
    int found = qt(s, s_loc, size,
                   "SELECT s_loc FROM pam_session WHERE id=?1 AND company=?2 AND closed_at IS NULL",
                   "it", session, company);
    return found == 1 || (found == 0 && fail(s, "SESSION_CLOSED"));
}

int pam_scan(Store *s, const char *user, const char *company, int64_t session, const char *tag,
             const char *device) {
    if (!access_require(s, user, company, "pam", "scan", tag))
        return 0;
    char t[128], loc[128], at[128];
    trim(tag, t, sizeof t);
    if (is_na(t))
        return fail(s, "TAG_REQUIRED");
    if (!store_begin(s))
        return 0;
    int ok = session_open(s, company, session, loc, sizeof loc) &&
             qx(s, "INSERT OR IGNORE INTO pam_scan VALUES(?1,?2,?3," NOW ",?4)", "ittt", session, t,
                user, filled(device) ? device : "manual");
    int result = 0;
    if (ok && sqlite3_changes(s->db) == 0) {
        result = PAM_SCAN_REPEAT;
    } else if (ok) {
        int found = qt(s, at, sizeof at,
                       "SELECT s_loc FROM pam_asset WHERE company=?1 AND tag=?2 AND retired_ref IS "
                       "NULL",
                       "tt", company, t);
        ok = found >= 0;
        result = found == 0        ? PAM_SCAN_NOT_IN_REGISTER
                 : strcmp(at, loc) ? PAM_SCAN_UNEXPECTED
                                   : PAM_SCAN_FOUND;
    }
    return done(s, ok) ? result : 0;
}

int pam_session_close(Store *s, const char *user, const char *company, int64_t session) {
    if (!access_require(s, user, company, "pam", "scan", "session"))
        return 0;
    char loc[128];
    if (!store_begin(s))
        return 0;
    int ok = session_open(s, company, session, loc, sizeof loc);
    /* Scanned here, registered elsewhere. */
    ok = ok &&
         qx(s,
            "INSERT INTO pam_exception(company,department,kind,tag,session,oracle_s_loc,"
            "scanned_s_loc,scanned_by,scanned_at) SELECT a.company,a.department,"
            "'LOCATION_MISMATCH',a.tag,?1,a.s_loc,?3,c.scanned_by,c.scanned_at FROM pam_scan c "
            "JOIN pam_asset a ON a.company=?2 AND a.tag=c.tag AND a.retired_ref IS NULL WHERE "
            "c.session=?1 AND a.s_loc<>?3",
            "itt", session, company, loc) &&
         /* Scanned, not in the register. */
         qx(s,
            "INSERT INTO pam_exception(company,department,kind,tag,session,oracle_s_loc,"
            "scanned_s_loc,scanned_by,scanned_at) SELECT ?2,l.department,'NOT_IN_REGISTER',"
            "c.tag,?1,'',?3,c.scanned_by,c.scanned_at FROM pam_scan c JOIN pam_location l ON "
            "l.company=?2 AND l.s_loc=?3 WHERE c.session=?1 AND NOT EXISTS(SELECT 1 FROM "
            "pam_asset a WHERE a.company=?2 AND a.tag=c.tag AND a.retired_ref IS NULL)",
            "itt", session, company, loc) &&
         /* Registered here, not scanned. */
         qx(s,
            "INSERT INTO pam_exception(company,department,kind,tag,session,oracle_s_loc,"
            "scanned_s_loc,scanned_by,scanned_at) SELECT a.company,a.department,'NOT_FOUND',"
            "a.tag,?1,a.s_loc,'',?4," NOW " FROM pam_asset a WHERE a.company=?2 AND a.s_loc=?3 "
            "AND a.tag IS NOT NULL AND a.retired_ref IS NULL AND NOT EXISTS(SELECT 1 FROM "
            "pam_scan c WHERE c.session=?1 AND c.tag=a.tag)",
            "ittt", session, company, loc, user) &&
         qx(s, "UPDATE pam_session SET closed_by=?2,closed_at=" NOW " WHERE id=?1", "it", session,
            user);
    if (ok) {
        char ref[32];
        snprintf(ref, sizeof ref, "SESSION-%lld", (long long)session);
        ok = event(s, company, ref, "PAM_SESSION_CLOSE", user, loc);
    }
    return done(s, ok);
}

static int exception_state(Store *s, const char *company, int64_t id, char *state, size_t size) {
    int found = qt(s, state, size, "SELECT state FROM pam_exception WHERE id=?1 AND company=?2",
                   "it", id, company);
    return found == 1 || (found == 0 && fail(s, "UNKNOWN_EXCEPTION"));
}
static int exception_event(Store *s, const char *company, int64_t id, const char *action,
                           const char *user, const char *detail) {
    char ref[32];
    snprintf(ref, sizeof ref, "EXC-%lld", (long long)id);
    return event(s, company, ref, action, user, detail);
}

int pam_exception_verify(Store *s, const char *user, const char *company, int64_t id) {
    if (!access_require(s, user, company, "pam", "verify", "exception"))
        return 0;
    char state[32];
    if (!store_begin(s))
        return 0;
    int ok = exception_state(s, company, id, state, sizeof state) &&
             (!strcmp(state, "OPEN") || fail(s, "NOT_OPEN"));
    ok = ok && (qx(s, "UPDATE pam_exception SET state='VERIFYING',verified_by=?2 WHERE id=?1", "it",
                   id, user) ||
                constraint(s, "CHECK", "SAME_PERSON"));
    ok = ok && exception_event(s, company, id, "PAM_VERIFY", user, NULL);
    return done(s, ok);
}

int pam_exception_close(Store *s, const char *user, const char *company, int64_t id, int temporary,
                        const char *reason) {
    if (!access_require(s, user, company, "pam", "verify", "exception"))
        return 0;
    if (!filled(reason))
        return fail(s, "REASON_REQUIRED");
    char state[32];
    if (!store_begin(s))
        return 0;
    int ok = exception_state(s, company, id, state, sizeof state) &&
             ((!strcmp(state, "OPEN") || !strcmp(state, "VERIFYING")) || fail(s, "NOT_OPEN")) &&
             qx(s, "UPDATE pam_exception SET state=?2,reason=?3 WHERE id=?1", "itt", id,
                temporary ? "CLOSED_TEMPORARY" : "CLOSED_ERROR", reason) &&
             exception_event(s, company, id, "PAM_EXCEPTION_CLOSE", user, reason);
    return done(s, ok);
}

/* Inside the caller's transaction. */
static int64_t transfer_insert(Store *s, const char *user, const char *company, const char *tag,
                               const char *to_s_loc, const char *move_type, const char *reason,
                               const char *return_date, int64_t exception) {
    if (!filled(reason))
        return fail(s, "REASON_REQUIRED");
    if (!move_type || (strcmp(move_type, "PERMANENT") && strcmp(move_type, "TEMPORARY")))
        return fail(s, "INVALID_MOVE_TYPE");
    char iso[11];
    int temporary = !strcmp(move_type, "TEMPORARY");
    if (temporary && !pam_parse_date(return_date, iso))
        return fail(s, "RETURN_DATE_REQUIRED");
    int64_t asset = q1(s,
                       "SELECT id FROM pam_asset WHERE company=?1 AND tag=?2 AND retired_ref IS "
                       "NULL",
                       "tt", company, tag);
    if (asset <= 0)
        return asset < 0 ? 0 : fail(s, "UNKNOWN_TAG");
    char origin[128], dest[128];
    int o = qt(s, origin, sizeof origin,
               "SELECT l.custodian FROM pam_asset a JOIN pam_location l ON l.company=a.company AND "
               "l.s_loc=a.s_loc WHERE a.id=?1",
               "i", asset);
    int d =
        qt(s, dest, sizeof dest, "SELECT custodian FROM pam_location WHERE company=?1 AND s_loc=?2",
           "tt", company, to_s_loc);
    if (o <= 0)
        return o < 0 ? 0 : fail(s, "ORIGIN_LOCATION_UNKNOWN");
    if (d <= 0)
        return d < 0 ? 0 : fail(s, "UNKNOWN_LOCATION");
    if (!strcmp(origin, user) || !strcmp(dest, user))
        return fail(s, "CUSTODIAN_CANNOT_REQUEST");
    if (q1(s,
           "SELECT count(*) FROM pam_disposal WHERE asset=?1 AND state IN('SUBMITTED','APPROVED')",
           "i", asset) != 0)
        return fail(s, "DISPOSAL_OPEN");
    int ok =
        qx(s,
           "INSERT INTO pam_transfer(company,department,asset,tag,from_s_loc,to_s_loc,"
           "move_type,return_date,reason,requested_by,requested_at,origin_custodian,"
           "dest_custodian,exception) SELECT company,department,id,tag,s_loc,?2,?3,?4,?5,?6," NOW
           ",?7,?8,?9 FROM pam_asset WHERE id=?1",
           "itttttttt", asset, to_s_loc, move_type, temporary ? iso : NULL, reason, user, origin,
           dest, exception > 0 ? (const char *)NULL : (const char *)NULL);
    if (!ok)
        return constraint(s, "UNIQUE", "TRANSFER_OPEN") || constraint(s, "CHECK", "SAME_LOCATION");
    int64_t id = sqlite3_last_insert_rowid(s->db);
    if (exception > 0 &&
        !qx(s, "UPDATE pam_transfer SET exception=?2 WHERE id=?1", "ii", id, exception))
        return 0;
    char ref[32];
    snprintf(ref, sizeof ref, "TR-%lld", (long long)id);
    char *detail = sqlite3_mprintf("tag=%q;to=%q;type=%q", tag, to_s_loc, move_type);
    ok = detail && event(s, company, ref, "PAM_TRANSFER", user, detail);
    sqlite3_free(detail);
    return ok ? id : 0;
}

int64_t pam_exception_convert(Store *s, const char *user, const char *company, int64_t id,
                              const char *move_type, const char *reason, const char *return_date) {
    if (!access_require(s, user, company, "pam", "request", "exception"))
        return 0;
    char state[32], tag[128], to[128], kind[32];
    if (!store_begin(s))
        return 0;
    int ok =
        exception_state(s, company, id, state, sizeof state) &&
        (!strcmp(state, "VERIFYING") ||
         fail(s, !strcmp(state, "OPEN") ? "NEEDS_VERIFICATION" : "NOT_OPEN")) &&
        qt(s, kind, sizeof kind, "SELECT kind FROM pam_exception WHERE id=?1", "i", id) == 1 &&
        (!strcmp(kind, "LOCATION_MISMATCH") || fail(s, "NOT_A_LOCATION_MISMATCH")) &&
        qt(s, tag, sizeof tag, "SELECT tag FROM pam_exception WHERE id=?1", "i", id) == 1 &&
        qt(s, to, sizeof to, "SELECT scanned_s_loc FROM pam_exception WHERE id=?1", "i", id) == 1;
    int64_t transfer =
        ok ? transfer_insert(s, user, company, tag, to, move_type, reason, return_date, id) : 0;
    ok = transfer > 0 &&
         qx(s, "UPDATE pam_exception SET state='CONVERTED',transfer=?2 WHERE id=?1", "ii", id,
            transfer) &&
         exception_event(s, company, id, "PAM_CONVERT", user, NULL);
    return done(s, ok) ? transfer : 0;
}

/* ---- transfers ---------------------------------------------------------------------------- */
int64_t pam_transfer_create(Store *s, const char *user, const char *company, const char *tag,
                            const char *to_s_loc, const char *move_type, const char *reason,
                            const char *return_date) {
    if (!access_require(s, user, company, "pam", "request", tag))
        return 0;
    if (!store_begin(s))
        return 0;
    int64_t id =
        transfer_insert(s, user, company, tag, to_s_loc, move_type, reason, return_date, 0);
    return done(s, id > 0) ? id : 0;
}

int pam_transfer_decide(Store *s, const char *user, const char *company, int64_t id, int approve,
                        const char *note) {
    if (!access_require(s, user, company, "pam", "custody", "transfer"))
        return 0;
    if (!approve && !filled(note))
        return fail(s, "REASON_REQUIRED");
    const char *verdict = approve ? "APPROVED" : "REJECTED";
    if (!store_begin(s))
        return 0;
    char state[32];
    int found = qt(s, state, sizeof state,
                   "SELECT state FROM pam_transfer WHERE id=?1 AND company=?2", "it", id, company);
    int ok = (found == 1 || (found == 0 && fail(s, "UNKNOWN_TRANSFER"))) &&
             (!strcmp(state, "SUBMITTED") || fail(s, "NOT_OPEN"));
    if (ok && q1(s, "SELECT requested_by=?2 FROM pam_transfer WHERE id=?1", "it", id, user) == 1)
        ok = fail(s, "OWN_REQUEST");
    int64_t sides = 0;
    if (ok) {
        ok = qx(s,
                "UPDATE pam_transfer SET origin_state=?3,origin_by=?2,origin_at=" NOW
                " WHERE id=?1 AND origin_custodian=?2 AND origin_state='PENDING'",
                "itt", id, user, verdict);
        sides += ok ? sqlite3_changes(s->db) : 0;
        ok = ok && qx(s,
                      "UPDATE pam_transfer SET dest_state=?3,dest_by=?2,dest_at=" NOW
                      " WHERE id=?1 AND dest_custodian=?2 AND dest_state='PENDING'",
                      "itt", id, user, verdict);
        sides += ok ? sqlite3_changes(s->db) : 0;
        ok = ok && (sides > 0 || fail(s, "NOT_YOUR_APPROVAL"));
    }
    ok =
        ok && qx(s,
                 "UPDATE pam_transfer SET decision_note=CASE WHEN ?2='' THEN decision_note ELSE ?2 "
                 "END,state=CASE WHEN origin_state='REJECTED' OR dest_state='REJECTED' THEN "
                 "'REJECTED' WHEN origin_state='APPROVED' AND dest_state='APPROVED' THEN "
                 "'APPROVED' ELSE state END WHERE id=?1",
                 "it", id, note ? note : "");
    if (ok) {
        char ref[32];
        snprintf(ref, sizeof ref, "TR-%lld", (long long)id);
        ok = event(s, company, ref, approve ? "PAM_APPROVE" : "PAM_REJECT", user, note);
    }
    return done(s, ok);
}

int pam_transfer_withdraw(Store *s, const char *user, const char *company, int64_t id) {
    if (!access_require(s, user, company, "pam", "request", "transfer"))
        return 0;
    if (!store_begin(s))
        return 0;
    int ok = qx(s,
                "UPDATE pam_transfer SET state='WITHDRAWN' WHERE id=?1 AND company=?2 AND "
                "requested_by=?3 AND state='SUBMITTED'",
                "itt", id, company, user) &&
             (sqlite3_changes(s->db) == 1 || fail(s, "NOT_WITHDRAWABLE"));
    if (ok) {
        char ref[32];
        snprintf(ref, sizeof ref, "TR-%lld", (long long)id);
        ok = event(s, company, ref, "PAM_WITHDRAW", user, NULL);
    }
    return done(s, ok);
}

/* ---- posting batches ---------------------------------------------------------------------- */
static int batch_event(Store *s, const char *company, int64_t batch, const char *action,
                       const char *user, const char *detail) {
    char ref[32];
    snprintf(ref, sizeof ref, "BATCH-%lld", (long long)batch);
    return event(s, company, ref, action, user, detail);
}

int64_t pam_batch_create(Store *s, const char *user, const char *company, const char *method) {
    if (!access_require(s, user, company, "pam", "post", "batch"))
        return 0;
    if (!store_begin(s))
        return 0;
    int ok =
        qx(s,
           "INSERT INTO pam_batch(company,method,created_by,created_at) VALUES(?1,?2,?3," NOW ")",
           "ttt", company, method, user) ||
        constraint(s, "CHECK", "INVALID_METHOD");
    int64_t id = ok ? sqlite3_last_insert_rowid(s->db) : 0;
    ok = ok && batch_event(s, company, id, "PAM_BATCH", user, method);
    return done(s, ok) ? id : 0;
}

int pam_batch_add(Store *s, const char *user, const char *company, int64_t batch,
                  int64_t transfer) {
    if (!access_require(s, user, company, "pam", "post", "batch"))
        return 0;
    char state[32], method[32];
    if (!store_begin(s))
        return 0;
    int found = qt(s, state, sizeof state, "SELECT state FROM pam_batch WHERE id=?1 AND company=?2",
                   "it", batch, company);
    int ok =
        (found == 1 || (found == 0 && fail(s, "UNKNOWN_BATCH"))) &&
        (!strcmp(state, "DRAFT") || fail(s, "BATCH_LOCKED")) &&
        qt(s, method, sizeof method, "SELECT method FROM pam_batch WHERE id=?1", "i", batch) == 1;
    ok = ok && (q1(s,
                   "SELECT count(*) FROM pam_transfer WHERE id=?1 AND company=?2 AND "
                   "move_type='PERMANENT' AND state IN('APPROVED','FAILED')",
                   "it", transfer, company) == 1 ||
                fail(s, "NOT_APPROVED"));
    if (ok && !strcmp(method, "WORKBENCH") &&
        q1(s, "SELECT count(*) FROM pam_batch_line WHERE batch=?1", "i", batch) > 0)
        ok = fail(s, "WORKBENCH_ONE_ASSET");
    if (ok && !strcmp(method, "MASS") &&
        q1(s,
           "SELECT count(*) FROM pam_batch_line l JOIN pam_transfer t ON t.id=l.transfer JOIN "
           "pam_transfer n ON n.id=?2 WHERE l.batch=?1 AND (t.from_s_loc<>n.from_s_loc OR "
           "t.to_s_loc<>n.to_s_loc)",
           "ii", batch, transfer) > 0)
        ok = fail(s, "MASS_SAME_ROUTE");
    ok = ok && (qx(s, "INSERT INTO pam_batch_line(batch,transfer) VALUES(?1,?2)", "ii", batch,
                   transfer) ||
                constraint(s, "UNIQUE", "IN_OTHER_BATCH"));
    ok = ok && qx(s, "UPDATE pam_transfer SET state='IN_BATCH' WHERE id=?1", "i", transfer);
    if (ok) {
        char t[32];
        snprintf(t, sizeof t, "transfer=%lld", (long long)transfer);
        ok = batch_event(s, company, batch, "PAM_BATCH_ADD", user, t);
    }
    return done(s, ok);
}

int pam_batch_lock(Store *s, const char *user, const char *company, int64_t batch) {
    if (!access_require(s, user, company, "pam", "post", "batch"))
        return 0;
    if (!store_begin(s))
        return 0;
    int ok = (q1(s, "SELECT count(*) FROM pam_batch_line WHERE batch=?1", "i", batch) > 0 ||
              fail(s, "BATCH_EMPTY")) &&
             qx(s,
                "UPDATE pam_batch SET state='LOCKED',locked_at=" NOW
                " WHERE id=?1 AND company=?2 AND state='DRAFT'",
                "it", batch, company) &&
             (sqlite3_changes(s->db) == 1 || fail(s, "BATCH_LOCKED")) &&
             batch_event(s, company, batch, "PAM_BATCH_LOCK", user, NULL);
    return done(s, ok);
}

int pam_batch_record(Store *s, const char *user, const char *company, int64_t batch,
                     int64_t transfer, int posted, const char *oracle_ref, const char *message) {
    if (!access_require(s, user, company, "pam", "post", "batch"))
        return 0;
    if (posted ? !filled(oracle_ref) : !filled(message))
        return fail(s, posted ? "ORACLE_REFERENCE_REQUIRED" : "MESSAGE_REQUIRED");
    if (!store_begin(s))
        return 0;
    int ok = (q1(s,
                 "SELECT count(*) FROM pam_batch b JOIN pam_batch_line l ON l.batch=b.id WHERE "
                 "b.id=?1 AND b.company=?2 AND b.state='LOCKED' AND l.transfer=?3 AND "
                 "l.status='READY'",
                 "iti", batch, company, transfer) == 1 ||
              fail(s, "LINE_NOT_READY")) &&
             qx(s,
                "UPDATE pam_batch_line SET status=?3,oracle_ref=?4,message=?5,recorded_by=?6,"
                "recorded_at=" NOW " WHERE batch=?1 AND transfer=?2",
                "iitttt", batch, transfer, posted ? "POSTED" : "FAILED", posted ? oracle_ref : "",
                posted ? "" : message, user) &&
             qx(s, "UPDATE pam_transfer SET state=?2 WHERE id=?1", "it", transfer,
                posted ? "POSTED" : "FAILED");
    if (ok && posted)
        ok = qx(s,
                "INSERT INTO pam_custody SELECT asset,id,from_s_loc,to_s_loc,?2," NOW
                " FROM pam_transfer WHERE id=?1",
                "it", transfer, oracle_ref) &&
             qx(s,
                "UPDATE pam_asset SET s_loc=(SELECT to_s_loc FROM pam_transfer WHERE id=?1) WHERE "
                "id=(SELECT asset FROM pam_transfer WHERE id=?1)",
                "i", transfer);
    ok = ok && qx(s,
                  "UPDATE pam_batch SET state='COMPLETED' WHERE id=?1 AND NOT EXISTS(SELECT 1 FROM "
                  "pam_batch_line WHERE batch=?1 AND status='READY')",
                  "i", batch);
    if (ok) {
        char *d = sqlite3_mprintf("transfer=%lld;result=%s;ref=%q", (long long)transfer,
                                  posted ? "POSTED" : "FAILED", posted ? oracle_ref : message);
        ok = d && batch_event(s, company, batch, "PAM_BATCH_RECORD", user, d);
        sqlite3_free(d);
    }
    return done(s, ok);
}

/* ---- disposal ----------------------------------------------------------------------------- */
static int disposal_event(Store *s, const char *company, int64_t id, const char *action,
                          const char *user, const char *detail) {
    char ref[32];
    snprintf(ref, sizeof ref, "DSP-%lld", (long long)id);
    return event(s, company, ref, action, user, detail);
}

int64_t pam_disposal_request(Store *s, const char *user, const char *company, const char *tag,
                             const char *reason) {
    if (!access_require(s, user, company, "pam", "dispose_request", tag))
        return 0;
    if (!filled(reason))
        return fail(s, "REASON_REQUIRED");
    if (!store_begin(s))
        return 0;
    int64_t asset = q1(s,
                       "SELECT id FROM pam_asset WHERE company=?1 AND tag=?2 AND retired_ref IS "
                       "NULL",
                       "tt", company, tag);
    int ok = asset > 0 || (asset == 0 && fail(s, "UNKNOWN_TAG"));
    ok = ok && (q1(s,
                   "SELECT count(*) FROM pam_transfer WHERE asset=?1 AND state "
                   "IN('SUBMITTED','APPROVED','IN_BATCH')",
                   "i", asset) == 0 ||
                fail(s, "TRANSFER_OPEN"));
    ok = ok &&
         (qx(s,
             "INSERT INTO pam_disposal(company,department,asset,reason,requested_by,"
             "requested_at) SELECT company,department,id,?2,?3," NOW " FROM pam_asset WHERE id=?1",
             "itt", asset, reason, user) ||
          constraint(s, "UNIQUE", "DISPOSAL_OPEN"));
    int64_t id = ok ? sqlite3_last_insert_rowid(s->db) : 0;
    ok = ok && disposal_event(s, company, id, "PAM_DISPOSAL", user, tag);
    return done(s, ok) ? id : 0;
}

int pam_disposal_decide(Store *s, const char *user, const char *company, int64_t id, int approve,
                        const char *note) {
    if (!access_require(s, user, company, "pam", "dispose_approve", "disposal"))
        return 0;
    if (!approve && !filled(note))
        return fail(s, "REASON_REQUIRED");
    if (!store_begin(s))
        return 0;
    int ok = qx(s,
                "UPDATE pam_disposal SET state=?4,decided_by=?3,decided_at=" NOW
                ",decision_note=?5 WHERE id=?1 AND company=?2 AND state='SUBMITTED'",
                "itttt", id, company, user, approve ? "APPROVED" : "REJECTED", note ? note : "");
    if (!ok)
        constraint(s, "CHECK", "OWN_REQUEST");
    else if (sqlite3_changes(s->db) != 1)
        ok = fail(s, "NOT_OPEN");
    ok = ok && disposal_event(s, company, id,
                              approve ? "PAM_DISPOSAL_APPROVE" : "PAM_DISPOSAL_REJECT", user, note);
    return done(s, ok);
}

int pam_disposal_remove(Store *s, const char *user, const char *company, int64_t id,
                        const char *oracle_ref) {
    if (!access_require(s, user, company, "pam", "dispose_remove", "disposal"))
        return 0;
    if (!filled(oracle_ref))
        return fail(s, "ORACLE_REFERENCE_REQUIRED");
    if (!store_begin(s))
        return 0;
    int ok =
        qx(s,
           "UPDATE pam_disposal SET state='REMOVED',oracle_ref=?3,removed_by=?4,removed_at=" NOW
           " WHERE id=?1 AND company=?2 AND state='APPROVED'",
           "ittt", id, company, oracle_ref, user) &&
        (sqlite3_changes(s->db) == 1 || fail(s, "NOT_APPROVED")) &&
        qx(s,
           "UPDATE pam_asset SET retired_ref=?2 WHERE id=(SELECT asset FROM pam_disposal "
           "WHERE id=?1)",
           "it", id, oracle_ref) &&
        disposal_event(s, company, id, "PAM_DISPOSAL_REMOVE", user, oracle_ref);
    return done(s, ok);
}

/* ---- documents ---------------------------------------------------------------------------- */
static int sha256_hex(const char *v) {
    if (!v || strlen(v) != 64)
        return 0;
    for (const char *p = v; *p; ++p)
        if (!isxdigit((unsigned char)*p))
            return 0;
    return 1;
}

int pam_document_validate(Store *s, const char *user, const char *company, int64_t asset,
                          const char *kind) {
    if (!access_require(s, user, company, "pam", "request", "document"))
        return 0;
    if (!filled(kind) || (strcmp(kind, "TRANSFER") && strcmp(kind, "DISPOSAL")) || asset <= 0)
        return fail(s, "INVALID_DOCUMENT");
    int visible = pam_asset_visible(s, user, company, asset);
    if (visible < 0)
        return 0;
    return visible == 1 || fail(s, "UNKNOWN_ASSET");
}

/* Evidence references name one file below the workspace evidence directory on every platform. */
static int document_path(const char *path) {
    static const char prefix[] = "pam-documents/";
    if (!path || strncmp(path, prefix, sizeof prefix - 1))
        return 0;
    const char *name = path + sizeof prefix - 1;
    if (!*name || !strcmp(name, ".") || !strcmp(name, ".."))
        return 0;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        if (*p < 32 || *p == 127 || *p == '/' || *p == '\\' || *p == ':')
            return 0;
    return 1;
}

int64_t pam_document_add(Store *s, const char *user, const char *company, int64_t asset,
                         const char *kind, const char *path, const char *sha256) {
    if (!pam_document_validate(s, user, company, asset, kind))
        return 0;
    if (!document_path(path) || !sha256_hex(sha256))
        return fail(s, "INVALID_DOCUMENT"), 0;
    if (!store_begin(s))
        return 0;
    /* Recheck inside the write transaction: membership may change after the file-copy preflight. */
    int ok = pam_document_validate(s, user, company, asset, kind);
    ok = ok && qx(s,
                  "INSERT INTO pam_document(asset,kind,path,sha256,added_by,added_at) "
                  "VALUES(?1,?2,?3,?4,?5," NOW ")",
                  "itttt", asset, kind, path, sha256, user);
    int64_t id = ok ? sqlite3_last_insert_rowid(s->db) : 0;
    if (ok) {
        char ref[40];
        snprintf(ref, sizeof ref, "ASSET-%lld", (long long)asset);
        char *d = sqlite3_mprintf("kind=%q;path=%q;sha256=%q", kind, path, sha256);
        ok = d && event(s, company, ref, "PAM_DOCUMENT", user, d);
        sqlite3_free(d);
    }
    return done(s, ok) ? id : 0;
}

/* ---- summaries ---------------------------------------------------------------------------- */
static const char reconcile_sql[] =
    "CREATE TEMP TABLE IF NOT EXISTS pam_expected(department TEXT,queue TEXT,n INTEGER,"
    "PRIMARY KEY(department,queue));"
    "DELETE FROM temp.pam_expected;"
    "INSERT INTO temp.pam_expected SELECT department,'assets',count(*) FROM pam_asset WHERE "
    "company=$c AND retired_ref IS NULL GROUP BY 1;"
    "INSERT INTO temp.pam_expected SELECT department,'flag.'||rule,count(*) FROM pam_flag WHERE "
    "company=$c AND state='OPEN' GROUP BY 1,2;"
    "INSERT INTO temp.pam_expected SELECT department,'exceptions',count(*) FROM pam_exception "
    "WHERE company=$c AND state IN('OPEN','VERIFYING') GROUP BY 1;"
    "INSERT INTO temp.pam_expected SELECT department,'transfers',count(*) FROM pam_transfer "
    "WHERE company=$c AND state='SUBMITTED' GROUP BY 1;"
    "INSERT INTO temp.pam_expected SELECT department,'ready',count(*) FROM pam_transfer WHERE "
    "company=$c AND state IN('APPROVED','FAILED') AND move_type='PERMANENT' GROUP BY 1;"
    "INSERT INTO temp.pam_expected SELECT department,'disposals',count(*) FROM pam_disposal "
    "WHERE company=$c AND state IN('SUBMITTED','APPROVED') GROUP BY 1;"
    "CREATE TEMP TABLE IF NOT EXISTS pam_route_expected(origin_department TEXT,"
    "destination_department TEXT,queue TEXT,n INTEGER,"
    "PRIMARY KEY(origin_department,destination_department,queue));"
    "DELETE FROM temp.pam_route_expected;"
    "INSERT INTO temp.pam_route_expected SELECT t.department,l.department,"
    "CASE WHEN t.state='SUBMITTED' THEN 'transfers' ELSE 'ready' END,count(*) "
    "FROM pam_transfer t JOIN pam_location l ON l.company=t.company AND l.s_loc=t.to_s_loc "
    "WHERE t.company=$c AND (t.state='SUBMITTED' OR (t.state IN('APPROVED','FAILED') "
    "AND t.move_type='PERMANENT')) GROUP BY 1,2,3;"
    "CREATE TEMP TABLE IF NOT EXISTS pam_lookup_expected(department TEXT,kind TEXT,raw TEXT,"
    "n INTEGER,PRIMARY KEY(department,kind,raw));DELETE FROM temp.pam_lookup_expected;"
    "INSERT INTO temp.pam_lookup_expected SELECT department,'MANUFACTURER',manufacturer_raw,"
    "count(*) FROM pam_asset WHERE company=$c GROUP BY 1,3;"
    "INSERT INTO temp.pam_lookup_expected SELECT department,'MLOC',m_loc_raw,count(*) "
    "FROM pam_asset WHERE company=$c GROUP BY 1,3;"
    "CREATE TEMP TABLE IF NOT EXISTS pam_batch_expected(batch INTEGER,origin_department TEXT,"
    "destination_department TEXT,status TEXT,n INTEGER,"
    "PRIMARY KEY(batch,origin_department,destination_department,status));"
    "DELETE FROM temp.pam_batch_expected;"
    "INSERT INTO temp.pam_batch_expected SELECT b.batch,t.department,l.department,b.status,count(*) "
    "FROM pam_batch_line b JOIN pam_transfer t ON t.id=b.transfer JOIN pam_location l ON "
    "l.company=t.company AND l.s_loc=t.to_s_loc WHERE t.company=$c GROUP BY 1,2,3,4;";

int pam_summary_reconcile(Store *s, const char *user, const char *company, int64_t *drift) {
    if (!access_require(s, user, company, "pam", "admin", "summary"))
        return 0;
    if (!store_begin(s))
        return 0;
    int ok = 1;
    const char *tail = reconcile_sql;
    while (ok && *tail) {
        sqlite3_stmt *p = NULL;
        ok = sqlite3_prepare_v2(s->db, tail, -1, &p, &tail) == SQLITE_OK;
        if (ok && p) {
            int i = sqlite3_bind_parameter_index(p, "$c");
            ok = (!i || sqlite3_bind_text(p, i, company, -1, SQLITE_TRANSIENT) == SQLITE_OK) &&
                 sqlite3_step(p) == SQLITE_DONE;
        }
        if (!ok)
            fail(s, sqlite3_errmsg(s->db));
        sqlite3_finalize(p);
        while (*tail && isspace((unsigned char)*tail))
            ++tail;
    }
    int64_t n =
        ok ? q1(s,
                "SELECT (SELECT count(*) FROM temp.pam_expected e LEFT JOIN pam_summary m ON "
                "m.company=?1 AND m.department=e.department AND m.queue=e.queue WHERE "
                "m.n IS NOT e.n)+(SELECT count(*) FROM pam_summary m WHERE m.company=?1 AND "
                "m.n<>0 AND NOT EXISTS(SELECT 1 FROM temp.pam_expected e WHERE "
                "e.department=m.department AND e.queue=m.queue))"
                "+(SELECT count(*) FROM temp.pam_route_expected e LEFT JOIN pam_transfer_summary r "
                "ON r.company=?1 AND r.origin_department=e.origin_department AND "
                "r.destination_department=e.destination_department AND r.queue=e.queue "
                "WHERE r.n IS NOT e.n)+(SELECT count(*) FROM pam_transfer_summary r WHERE "
                "r.company=?1 AND r.n<>0 AND NOT EXISTS(SELECT 1 FROM temp.pam_route_expected e "
                "WHERE e.origin_department=r.origin_department AND "
                "e.destination_department=r.destination_department AND e.queue=r.queue))",
                "t", company)
           : -1;
    int64_t additional = n < 0 ? -1 : q1(s,
        "SELECT (SELECT count(*) FROM temp.pam_lookup_expected e LEFT JOIN pam_lookup_summary r "
        "ON r.company=?1 AND r.department=e.department AND r.kind=e.kind AND r.raw=e.raw "
        "WHERE r.n IS NOT e.n)+(SELECT count(*) FROM pam_lookup_summary r WHERE r.company=?1 "
        "AND r.n<>0 AND NOT EXISTS(SELECT 1 FROM temp.pam_lookup_expected e "
        "WHERE e.department=r.department AND e.kind=r.kind AND e.raw=r.raw))"
        "+(SELECT count(*) FROM temp.pam_batch_expected e LEFT JOIN pam_batch_summary r "
        "ON r.company=?1 AND r.batch=e.batch AND r.origin_department=e.origin_department AND "
        "r.destination_department=e.destination_department AND r.status=e.status WHERE r.n IS NOT e.n)"
        "+(SELECT count(*) FROM pam_batch_summary r WHERE r.company=?1 AND r.n<>0 AND "
        "NOT EXISTS(SELECT 1 FROM temp.pam_batch_expected e WHERE e.batch=r.batch AND "
        "e.origin_department=r.origin_department AND e.destination_department=r.destination_department "
        "AND e.status=r.status))", "t", company);
    if (additional >= 0)
        n += additional;
    ok =
        n >= 0 && additional >= 0 && qx(s, "DELETE FROM pam_summary WHERE company=?1", "t", company) &&
        qx(s, "INSERT INTO pam_summary SELECT ?1,department,queue,n," NOW " FROM temp.pam_expected",
           "t", company) &&
        qx(s, "DELETE FROM pam_transfer_summary WHERE company=?1", "t", company) &&
        qx(s, "INSERT INTO pam_transfer_summary SELECT ?1,origin_department,destination_department,"
              "queue,n," NOW " FROM temp.pam_route_expected", "t", company) &&
        qx(s, "DELETE FROM pam_lookup_summary WHERE company=?1", "t", company) &&
        qx(s, "INSERT INTO pam_lookup_summary SELECT ?1,department,kind,raw,n," NOW
              " FROM temp.pam_lookup_expected", "t", company) &&
        qx(s, "DELETE FROM pam_batch_summary WHERE company=?1", "t", company) &&
        qx(s, "INSERT INTO pam_batch_summary SELECT batch,?1,origin_department,destination_department,"
              "status,n," NOW " FROM temp.pam_batch_expected", "t", company);
    if (ok) {
        char d[32];
        snprintf(d, sizeof d, "drift=%lld", (long long)n);
        ok = event(s, company, "PAM_SUMMARY", "PAM_RECONCILE", user, d);
    }
    if (ok && drift)
        *drift = n;
    return done(s, ok);
}
