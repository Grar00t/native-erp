#include "dashboard.h"
#include <stdio.h>

/* A single statement gives both scopes the same SQLite read snapshot. The last
   five counts use the company prefix of the existing register indexes. */
int dashboard_read(Store *store, const char *company, DashboardCounts *out) {
    const char *sql =
        "SELECT 0, COUNT(*) FROM company UNION ALL SELECT 1, COUNT(*) FROM contract "
        "UNION ALL SELECT 2, COUNT(*) FROM po UNION ALL SELECT 3, COUNT(*) FROM receipt "
        "UNION ALL SELECT 4, COUNT(*) FROM invoice UNION ALL SELECT 5, COUNT(*) FROM journal "
        "UNION ALL SELECT 6, COUNT(*) FROM event "
        "UNION ALL SELECT 7, COUNT(*) FROM contract WHERE company=?1 GROUP BY company "
        "UNION ALL SELECT 8, COUNT(*) FROM po WHERE company=?1 GROUP BY company "
        "UNION ALL SELECT 9, COUNT(*) FROM receipt WHERE company=?1 GROUP BY company "
        "UNION ALL SELECT 10, COUNT(*) FROM invoice WHERE company=?1 GROUP BY company "
        "UNION ALL SELECT 11, COUNT(*) FROM journal WHERE company=?1 GROUP BY company";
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
            else
                next.company[key - DASH_KPIS] = n;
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
