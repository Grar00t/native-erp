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
int dashboard_read(Store *store, const char *company, DashboardCounts *out) {
    /* The register counts and the most recent distinct references share one read snapshot. */
    const char *sql =
        "WITH activity AS (SELECT ref, COUNT(*) AS n, MAX(id) AS last_id FROM event"
        " WHERE company=?1 GROUP BY ref),"
        " latest AS (SELECT * FROM activity ORDER BY last_id DESC LIMIT 5),"
        " counts(k,n) AS (SELECT 0, COUNT(*) FROM company UNION ALL SELECT 1, COUNT(*) FROM "
        "contract "
        "UNION ALL SELECT 2, COUNT(*) FROM po UNION ALL SELECT 3, COUNT(*) FROM receipt "
        "UNION ALL SELECT 4, COUNT(*) FROM invoice UNION ALL SELECT 5, COUNT(*) FROM journal "
        "UNION ALL SELECT 6, COUNT(*) FROM event "
        "UNION ALL SELECT 7, COUNT(*) FROM contract WHERE company=?1 GROUP BY company "
        "UNION ALL SELECT 8, COUNT(*) FROM po WHERE company=?1 GROUP BY company "
        "UNION ALL SELECT 9, COUNT(*) FROM receipt WHERE company=?1 GROUP BY company "
        "UNION ALL SELECT 10, COUNT(*) FROM invoice WHERE company=?1 GROUP BY company "
        "UNION ALL SELECT 11, COUNT(*) FROM journal WHERE company=?1 GROUP BY company "
        "UNION ALL SELECT 12,COUNT(*) FROM activity)"
        " SELECT k,n,NULL AS ref,NULL AS action,NULL AS po_ref,0 AS last_id FROM counts"
        " UNION ALL SELECT 13,l.n,e.ref,e.action,CASE e.action WHEN 'PURCHASE' THEN e.ref"
        " WHEN 'RECEIVE' THEN r.po WHEN 'INVOICE' THEN i.po ELSE '' END,l.last_id"
        " FROM latest l JOIN event e ON e.id=l.last_id"
        " LEFT JOIN receipt r ON e.action='RECEIVE' AND r.company=e.company AND r.ref=e.ref"
        " LEFT JOIN invoice i ON e.action='INVOICE' AND i.company=e.company AND i.ref=e.ref"
        " ORDER BY k,last_id DESC";
    sqlite3_stmt *stmt = NULL;
    DashboardCounts next = {0};
    int rc = sqlite3_prepare_v2(store->db, sql, -1, &stmt, NULL);
    if (rc == SQLITE_OK)
        rc = sqlite3_bind_text(stmt, 1, company, -1, SQLITE_TRANSIENT);
    if (rc == SQLITE_OK) {
        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            int key = sqlite3_column_int(stmt, 0);
            int64_t n = sqlite3_column_int64(stmt, 1);
            if (key < DASH_KPIS)
                next.workspace[key] = n;
            else if (key < DASH_KPIS + DASH_CATEGORIES)
                next.company[key - DASH_KPIS] = n;
            else if (key == DASH_KPIS + DASH_CATEGORIES)
                next.references = n;
            else {
                DashboardActivity *item = &next.recent[next.shown++];
                if (!copy_cell(stmt, 2, item->reference, sizeof item->reference) ||
                    !copy_cell(stmt, 3, item->action, sizeof item->action) ||
                    !copy_cell(stmt, 4, item->order_ref, sizeof item->order_ref)) {
                    snprintf(store->error, sizeof store->error,
                             "Unreadable activity reference or action");
                    sqlite3_finalize(stmt);
                    return 0;
                }
                item->events = n;
            }
        }
    }
    if (rc != SQLITE_DONE)
        snprintf(store->error, sizeof store->error, "%s", sqlite3_errmsg(store->db));
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE)
        return 0;
    *out = next;
    return 1;
}
