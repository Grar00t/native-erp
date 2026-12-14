#include "access.h"
#include "audit.h"
#include "purchase.h"
#include <stdio.h>
#include <string.h>

static int fail(Store *s, const char *message) {
    snprintf(s->error, sizeof s->error, "%s", message);
    return 0;
}
static int text_ok(const char *v, size_t limit) {
    return v && *v && strlen(v) <= limit;
}
static int bind_all(sqlite3_stmt *p, const char *const *values, int n) {
    for (int i = 0; i < n; ++i)
        if (sqlite3_bind_text(p, i + 1, values[i], -1, SQLITE_TRANSIENT) != SQLITE_OK)
            return 0;
    return 1;
}
/* Runs a statement with text parameters; returns the first column of the first row as
   an integer (0 when no row), or -1 on error. */
static int64_t scalar(Store *s, const char *q, const char *const *values, int n) {
    sqlite3_stmt *p = NULL;
    int64_t result = -1;
    if (sqlite3_prepare_v2(s->db, q, -1, &p, NULL) == SQLITE_OK && bind_all(p, values, n)) {
        int rc = sqlite3_step(p);
        result = rc == SQLITE_ROW ? sqlite3_column_int64(p, 0) : rc == SQLITE_DONE ? 0 : -1;
    }
    if (result < 0)
        fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    return result;
}
static int run(Store *s, const char *q, const char *const *values, int n) {
    sqlite3_stmt *p = NULL;
    int ok = sqlite3_prepare_v2(s->db, q, -1, &p, NULL) == SQLITE_OK && bind_all(p, values, n) &&
             sqlite3_step(p) == SQLITE_DONE;
    if (!ok)
        fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    return ok;
}

int access_allowed(Store *s, const char *user, const char *company, const char *module,
                   const char *action) {
    if (!text_ok(user, 96) || !text_ok(module, 32) || !text_ok(action, 32))
        return 0;
    const char *v[] = {user, company && *company ? company : "*", module, action};
    int64_t n = scalar(s,
                       "SELECT 1 FROM user_roles ur JOIN users u ON u.name=ur.user AND u.active=1 "
                       "JOIN role_permissions rp ON rp.role=ur.role WHERE ur.user=?1 AND "
                       "ur.company IN(?2,'*') AND rp.module=?3 AND rp.action=?4 LIMIT 1",
                       v, 4);
    return n < 0 ? -1 : n > 0;
}

int access_deny(Store *s, const char *user, const char *company, const char *module,
                const char *action, const char *target, const char *reason) {
    char message[96];
    snprintf(message, sizeof message, "DENIED:%s.%s%s%s", module ? module : "?",
             action ? action : "?", reason ? ":" : "", reason ? reason : "");
    /* Attribute the event to the company only when it exists (the event table references it). */
    const char *v[] = {company ? company : ""};
    int known = company && *company && strcmp(company, "*") &&
                scalar(s, "SELECT count(*) FROM company WHERE code=?1", v, 1) > 0;
    char *data = sqlite3_mprintf("user=%q;module=%q;action=%q;reason=%q", user ? user : "",
                                 module ? module : "", action ? action : "",
                                 reason ? reason : "NO_PERMISSION");
    int ok = data && store_begin(s);
    if (ok)
        ok = store_finish(s, audit_append(s, known ? company : NULL,
                                          target && *target ? target : "-", "DENIED", data));
    sqlite3_free(data);
    snprintf(s->error, sizeof s->error, "%s", ok ? message : "DENIAL_NOT_RECORDED");
    return 0;
}

int access_require(Store *s, const char *user, const char *company, const char *module,
                   const char *action, const char *target) {
    int allowed = access_allowed(s, user, company, module, action);
    if (allowed > 0)
        return 1;
    if (allowed < 0)
        return 0;
    return access_deny(s, user, company, module, action, target, NULL);
}

int access_bootstrap(Store *s, const char *user, const char *display) {
    if (!text_ok(user, 96))
        return fail(s, "INVALID_USER");
    if (!store_begin(s))
        return 0;
    const char *v[] = {user, display ? display : ""};
    int64_t users = scalar(s, "SELECT count(*) FROM users", NULL, 0);
    int ok = users >= 0;
    if (ok && users == 0) {
        char *data = sqlite3_mprintf("user=%q;role=admin;company=*", user);
        ok = data && run(s, "INSERT INTO users(name,display) VALUES(?1,?2)", v, 2) &&
             run(s, "INSERT INTO user_roles VALUES(?1,'*','admin')", v, 1) &&
             audit_append(s, NULL, user, "BOOTSTRAP", data);
        sqlite3_free(data);
    }
    if (ok)
        ok = scalar(s, "SELECT count(*) FROM users WHERE name=?1 AND active=1", v, 1) > 0 ||
             fail(s, "UNKNOWN_USER");
    return store_finish(s, ok);
}

int access_user_add(Store *s, const char *actor, const char *name, const char *display) {
    if (!access_require(s, actor, "*", "workspace", "manage_users", name))
        return 0;
    if (!text_ok(name, 96))
        return fail(s, "INVALID_USER");
    if (!store_begin(s))
        return 0;
    const char *v[] = {name, display ? display : ""};
    char *data = sqlite3_mprintf("by=%q", actor);
    int ok = data && run(s, "INSERT INTO users(name,display) VALUES(?1,?2)", v, 2) &&
             audit_append(s, NULL, name, "USER_ADD", data);
    sqlite3_free(data);
    return store_finish(s, ok);
}

int access_grant(Store *s, const char *actor, const char *user, const char *company,
                 const char *role) {
    if (!text_ok(company, 96) || !text_ok(role, 32) || !text_ok(user, 96))
        return fail(s, "INVALID_GRANT");
    if (!access_require(s, actor, company, "workspace", "manage_users", user))
        return 0;
    if (!store_begin(s))
        return 0;
    const char *v[] = {user, company, role};
    char *data = sqlite3_mprintf("by=%q;company=%q;role=%q", actor, company, role);
    int ok = data && run(s, "INSERT OR IGNORE INTO user_roles VALUES(?1,?2,?3)", v, 3) &&
             audit_append(s, strcmp(company, "*") ? company : NULL, user, "GRANT", data);
    sqlite3_free(data);
    return store_finish(s, ok);
}

int access_company_create(Store *s, const char *actor, const char *code, const char *name) {
    if (!access_require(s, actor, "*", "workspace", "create_company", code))
        return 0;
    s->bulk++; /* the company write and the grant share one transaction */
    int outer = s->bulk == 1;
    int ok = outer ? sqlite3_exec(s->db, "BEGIN IMMEDIATE", NULL, NULL, NULL) == SQLITE_OK
                   : sqlite3_exec(s->db, "SAVEPOINT company", NULL, NULL, NULL) == SQLITE_OK;
    if (!ok) {
        s->bulk--;
        return fail(s, sqlite3_errmsg(s->db));
    }
    const char *v[] = {actor, code};
    ok = store_write(s, COMPANY, code, name, "", "", "") &&
         run(s, "INSERT OR IGNORE INTO user_roles VALUES(?1,?2,'admin')", v, 2);
    s->bulk--;
    if (outer)
        ok = sqlite3_exec(s->db, ok ? "COMMIT" : "ROLLBACK", NULL, NULL, NULL) == SQLITE_OK && ok;
    else
        ok = sqlite3_exec(s->db, ok ? "RELEASE company" : "ROLLBACK TO company;RELEASE company",
                          NULL, NULL, NULL) == SQLITE_OK &&
             ok;
    return ok;
}

static int kind_ok(const char *kind) {
    return kind && (!strcmp(kind, "RECEIPT") || !strcmp(kind, "INVOICE"));
}

int access_submit(Store *s, const char *user, const char *company, const char *kind,
                  const char *ref, const char *po, const char *date, int64_t qty,
                  int64_t unit_price_halalas) {
    if (!access_require(s, user, company, "purchasing", "create", ref))
        return 0;
    if (!kind_ok(kind) || !text_ok(ref, 96) || !text_ok(po, 96) || !text_ok(date, 10) ||
        qty <= 0 || unit_price_halalas < 0)
        return fail(s, "INVALID_DOCUMENT");
    if (!store_begin(s))
        return 0;
    sqlite3_stmt *p = NULL;
    int ok = sqlite3_prepare_v2(s->db,
                                "INSERT INTO pending_documents(company,kind,ref,po,posting_date,qty,"
                                "unit_price_halalas,created_by) VALUES(?1,?2,?3,?4,?5,?6,?7,?8)",
                                -1, &p, NULL) == SQLITE_OK;
    const char *v[] = {company, kind, ref, po, date};
    ok = ok && bind_all(p, v, 5) && sqlite3_bind_int64(p, 6, qty) == SQLITE_OK &&
         sqlite3_bind_int64(p, 7, unit_price_halalas) == SQLITE_OK &&
         sqlite3_bind_text(p, 8, user, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
         sqlite3_step(p) == SQLITE_DONE;
    if (!ok)
        fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    if (ok) {
        char *data = sqlite3_mprintf("kind=%q;po=%q;qty=%lld;price=%lld;by=%q", kind, po,
                                     (long long)qty, (long long)unit_price_halalas, user);
        ok = data && audit_append(s, company, ref, "SUBMIT", data);
        sqlite3_free(data);
    }
    return store_finish(s, ok);
}

int access_approve(Store *s, const char *user, const char *company, const char *kind,
                   const char *ref) {
    if (!access_require(s, user, company, "purchasing", "approve", ref))
        return 0;
    if (!kind_ok(kind) || !text_ok(ref, 96))
        return fail(s, "INVALID_DOCUMENT");
    sqlite3_stmt *p = NULL;
    char po[97] = {0}, date[11] = {0}, creator[97] = {0};
    int64_t qty = 0, price = 0;
    int ok = sqlite3_prepare_v2(s->db,
                                "SELECT po,posting_date,qty,unit_price_halalas,created_by FROM "
                                "pending_documents WHERE company=?1 AND kind=?2 AND ref=?3 AND "
                                "approved_by IS NULL",
                                -1, &p, NULL) == SQLITE_OK;
    const char *v[] = {company, kind, ref};
    ok = ok && bind_all(p, v, 3) && sqlite3_step(p) == SQLITE_ROW;
    if (ok) {
        snprintf(po, sizeof po, "%s", (const char *)sqlite3_column_text(p, 0));
        snprintf(date, sizeof date, "%s", (const char *)sqlite3_column_text(p, 1));
        qty = sqlite3_column_int64(p, 2);
        price = sqlite3_column_int64(p, 3);
        snprintf(creator, sizeof creator, "%s", (const char *)sqlite3_column_text(p, 4));
    }
    sqlite3_finalize(p);
    if (!ok)
        return fail(s, "NO_PENDING_DOCUMENT");
    if (!strcmp(creator, user))
        return access_deny(s, user, company, "purchasing", "approve", ref, "MAKER_CHECKER");

    s->bulk++;
    int outer = s->bulk == 1;
    ok = sqlite3_exec(s->db, outer ? "BEGIN IMMEDIATE" : "SAVEPOINT approve", NULL, NULL, NULL) ==
         SQLITE_OK;
    if (!ok) {
        s->bulk--;
        return fail(s, sqlite3_errmsg(s->db));
    }
    PurchaseDocumentLine line = {1, 1, qty, price};
    ok = !strcmp(kind, "RECEIPT") ? purchase_receive(s, company, ref, po, date, &line, 1)
                                  : purchase_invoice(s, company, ref, po, date, &line, 1);
    const char *w[] = {user, company, kind, ref};
    if (ok)
        ok = run(s,
                 "UPDATE pending_documents SET approved_by=?1,approved_at=strftime('%Y-%m-%dT%H:%M:"
                 "%fZ','now') WHERE company=?2 AND kind=?3 AND ref=?4",
                 w, 4);
    if (ok) {
        char *data = sqlite3_mprintf("kind=%q;created_by=%q;approved_by=%q", kind, creator, user);
        ok = data && audit_append(s, company, ref, "APPROVE", data);
        sqlite3_free(data);
    }
    s->bulk--;
    char error[sizeof s->error];
    memcpy(error, s->error, sizeof error);
    int ended = sqlite3_exec(s->db,
                             outer ? (ok ? "COMMIT" : "ROLLBACK")
                                   : (ok ? "RELEASE approve" : "ROLLBACK TO approve;RELEASE approve"),
                             NULL, NULL, NULL) == SQLITE_OK;
    if (!ok)
        memcpy(s->error, error, sizeof error);
    return ok && ended;
}
