#include "dashboard.h"
#include <stdio.h>
#include <string.h>

/* App-written codes and document references are at most 96 UTF-8 bytes. Reject
   an unreadable preview rather than presenting a truncated reference as a different order. */
static int copy_cell(sqlite3_stmt *st, int column, char *dest, size_t size) {
    const unsigned char *text = sqlite3_column_text(st, column);
    int n = sqlite3_column_bytes(st, column);
    if (!text || (size_t)n >= size)
        return 0;
    memcpy(dest, text, (size_t)n + 1);
    return 1;
}
static int text_query(Store *store, const char *sql, const char *company, const char *ref,
                      char *dest, size_t size) {
    sqlite3_stmt *st = NULL;
    int ok = sqlite3_prepare_v2(store->db, sql, -1, &st, NULL) == SQLITE_OK &&
             sqlite3_bind_text(st, 1, company, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_bind_text(st, 2, ref, -1, SQLITE_TRANSIENT) == SQLITE_OK;
    int rc = ok ? sqlite3_step(st) : SQLITE_ERROR;
    dest[0] = 0;
    if (rc == SQLITE_ROW)
        ok = copy_cell(st, 0, dest, size);
    else
        ok = rc == SQLITE_DONE;
    sqlite3_finalize(st);
    return ok;
}

/* Counters come from kpi_summary, which triggers keep current inside each posting's
   transaction. The preview walks the company's events newest first through the
   event(company,id) index and stops at the fifth distinct reference. One read snapshot. */
int dashboard_read(Store *store, const char *company, DashboardCounts *out) {
    DashboardCounts next = {0};
    const char *scope = company && *company ? company : NULL;
    int own = sqlite3_get_autocommit(store->db);
    if (own && sqlite3_exec(store->db, "BEGIN", NULL, NULL, NULL) != SQLITE_OK) {
        snprintf(store->error, sizeof store->error, "%s", sqlite3_errmsg(store->db));
        return 0;
    }
    sqlite3_stmt *st = NULL;
    int ok = sqlite3_prepare_v2(store->db,
                                "SELECT company,kind,n FROM kpi_summary WHERE company IN('',?1)",
                                -1, &st, NULL) == SQLITE_OK &&
             sqlite3_bind_text(st, 1, scope, -1, SQLITE_TRANSIENT) == SQLITE_OK;
    int rc = SQLITE_DONE;
    while (ok && (rc = sqlite3_step(st)) == SQLITE_ROW) {
        const unsigned char *owner = sqlite3_column_text(st, 0);
        int kind = sqlite3_column_int(st, 1);
        int64_t n = sqlite3_column_int64(st, 2);
        if (owner && !*owner) {
            if (kind >= 0 && kind < DASH_KPIS)
                next.workspace[kind] = n;
        } else if (kind >= 1 && kind <= DASH_CATEGORIES) {
            next.company[kind - 1] = n;
        } else if (kind == 7) {
            next.references = n;
        }
    }
    ok = ok && rc == SQLITE_DONE;
    sqlite3_finalize(st);
    st = NULL;
    if (ok)
        ok = sqlite3_prepare_v2(store->db,
                                "SELECT ref,action FROM event WHERE company=?1 ORDER BY id DESC", -1,
                                &st, NULL) == SQLITE_OK &&
             sqlite3_bind_text(st, 1, scope, -1, SQLITE_TRANSIENT) == SQLITE_OK;
    while (ok && next.shown < DASH_PREVIEW_LIMIT && (rc = sqlite3_step(st)) == SQLITE_ROW) {
        DashboardActivity item = {0};
        if (!copy_cell(st, 0, item.reference, sizeof item.reference) ||
            !copy_cell(st, 1, item.action, sizeof item.action)) {
            snprintf(store->error, sizeof store->error, "Unreadable activity reference or action");
            ok = 0;
            break;
        }
        int seen = 0;
        for (int i = 0; i < next.shown; ++i)
            seen |= !strcmp(next.recent[i].reference, item.reference);
        if (!seen)
            next.recent[next.shown++] = item;
    }
    if (ok && next.shown < DASH_PREVIEW_LIMIT && rc != SQLITE_DONE)
        ok = 0;
    sqlite3_finalize(st);
    for (int i = 0; ok && i < next.shown; ++i) {
        DashboardActivity *item = &next.recent[i];
        sqlite3_stmt *count = NULL;
        ok = sqlite3_prepare_v2(store->db, "SELECT count(*) FROM event WHERE company=?1 AND ref=?2",
                                -1, &count, NULL) == SQLITE_OK &&
             sqlite3_bind_text(count, 1, scope, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_bind_text(count, 2, item->reference, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_step(count) == SQLITE_ROW;
        if (ok)
            item->events = sqlite3_column_int64(count, 0);
        sqlite3_finalize(count);
        if (!ok)
            break;
        if (!strcmp(item->action, "PURCHASE"))
            snprintf(item->order_ref, sizeof item->order_ref, "%s", item->reference);
        else if (!strcmp(item->action, "RECEIVE"))
            ok = text_query(store, "SELECT po FROM receipt WHERE company=?1 AND ref=?2", scope,
                            item->reference, item->order_ref, sizeof item->order_ref);
        else if (!strcmp(item->action, "INVOICE"))
            ok = text_query(store, "SELECT po FROM invoice WHERE company=?1 AND ref=?2", scope,
                            item->reference, item->order_ref, sizeof item->order_ref);
    }
    if (!ok && !store->error[0])
        snprintf(store->error, sizeof store->error, "%s", sqlite3_errmsg(store->db));
    if (own)
        sqlite3_exec(store->db, ok ? "COMMIT" : "ROLLBACK", NULL, NULL, NULL);
    if (!ok)
        return 0;
    *out = next;
    return 1;
}
