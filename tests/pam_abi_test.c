/* Real C ABI membership regression tests; every record is written through the core. */
#include "access.h"
#include "audit.h"
#include "pam.h"
#include "recovery.h"
#include <stdio.h>
#include <string.h>

extern char *erp_pam_departments(Store *, const char *, const char *);
extern char *erp_pam_locations(Store *, const char *, const char *);
extern char *erp_pam_members(Store *, const char *, const char *, const char *);
extern char *erp_pam_summary(Store *, const char *, const char *, const char *);
extern char *erp_pam_page(Store *, const char *, const char *, const char *, const char *,
                        const char *, int64_t, int);
extern char *erp_pam_asset(Store *, const char *, const char *, int64_t);
extern char *erp_pam_session(Store *, const char *, const char *, int64_t);
extern char *erp_pam_batch_lines(Store *, const char *, const char *, int64_t);
extern char *erp_pam_draft_batch(Store *, const char *, const char *, const char *);
extern void erp_free(char *);
extern int erp_bulk_begin(Store *, const char *);
extern int erp_bulk_end(Store *, int);

static int checks, failures;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; \
    fprintf(stderr, "pam ABI line %d: %s (%s)\n", __LINE__, #x, s.error); } } while (0)

/* SQLite's JSON reader inspects the exported payload without assuming its formatting. */
static int json_number(Store *s, char *json, const char *path, int length, int64_t expected) {
    sqlite3_stmt *p = NULL;
    int ok = json && sqlite3_prepare_v2(s->db, length
        ? "SELECT json_array_length(?1,?2)" : "SELECT json_extract(?1,?2)", -1, &p, NULL) == SQLITE_OK;
    if (ok)
        ok = sqlite3_bind_text(p, 1, json, -1, SQLITE_STATIC) == SQLITE_OK &&
             sqlite3_bind_text(p, 2, path, -1, SQLITE_STATIC) == SQLITE_OK &&
             sqlite3_step(p) == SQLITE_ROW &&
             sqlite3_column_type(p, 0) == SQLITE_INTEGER &&
             sqlite3_column_int64(p, 0) == expected;
    sqlite3_finalize(p);
    erp_free(json);
    return ok;
}
static int json_text(Store *s, char *json, const char *path, const char *expected) {
    sqlite3_stmt *p = NULL;
    int ok = json && sqlite3_prepare_v2(s->db, "SELECT json_extract(?1,?2)", -1, &p, NULL) == SQLITE_OK;
    if (ok) {
        sqlite3_bind_text(p, 1, json, -1, SQLITE_STATIC);
        sqlite3_bind_text(p, 2, path, -1, SQLITE_STATIC);
        ok = sqlite3_step(p) == SQLITE_ROW;
        const unsigned char *v = ok ? sqlite3_column_text(p, 0) : NULL;
        ok = expected ? v && !strcmp((const char *)v, expected) : ok && !v;
    }
    sqlite3_finalize(p);
    erp_free(json);
    return ok;
}
static int summary_is(Store *s, const char *user, const char *dept, const char *queue,
                      int64_t expected) {
    char *json = erp_pam_summary(s, user, "ABI", dept);
    sqlite3_stmt *p = NULL;
    int ok = json && sqlite3_prepare_v2(s->db,
        "SELECT coalesce(sum(json_extract(value,'$.n')),0) FROM json_each(?1) "
        "WHERE json_extract(value,'$.queue')=?2", -1, &p, NULL) == SQLITE_OK;
    if (ok)
        ok = sqlite3_bind_text(p, 1, json, -1, SQLITE_STATIC) == SQLITE_OK &&
             sqlite3_bind_text(p, 2, queue, -1, SQLITE_STATIC) == SQLITE_OK &&
             sqlite3_step(p) == SQLITE_ROW && sqlite3_column_int64(p, 0) == expected;
    sqlite3_finalize(p);
    erp_free(json);
    return ok;
}
/* During list reads, reject touching the large source tables: figures must use maintained
   counters. This still executes the real SQL and fails if a query falls back to a recount. */
static int counter_only(void *unused, int action, const char *table, const char *column,
                        const char *database, const char *trigger) {
    (void)unused; (void)column; (void)database; (void)trigger;
    if (action == SQLITE_READ && table &&
        (!strcmp(table, "pam_asset") || !strcmp(table, "pam_transfer") ||
         !strcmp(table, "pam_batch_line")))
        return SQLITE_DENY;
    return SQLITE_OK;
}
/* Inspector status asks whether flags exist; it must not aggregate records on opening. */
static int no_count(void *unused, int action, const char *table, const char *function,
                     const char *database, const char *trigger) {
    (void)unused; (void)table; (void)database; (void)trigger;
    return action == SQLITE_FUNCTION && function && !strcmp(function, "count")
        ? SQLITE_DENY : SQLITE_OK;
}
static int64_t asset(Store *s, const char *dept, int64_t row, const char *tag,
                     const char *loc, const char *maker) {
    const char *f[PAM_FIELDS] = { tag, "", "Recorded equipment", "", "serial", maker, "",
        "PO-ABI", "100", "Building", loc, "", "", "", "", "" };
    return pam_import_row(s, "admin", "ABI", dept, "membership.csv", row, f);
}
static char *page(Store *s, const char *user, const char *dept, const char *queue) {
    return erp_pam_page(s, user, "ABI", dept, queue, "", 0, 100);
}

int main(int argc, char **argv) {
    char path[1024];
    snprintf(path, sizeof path, "%s/pam-abi.sqlite3", argc > 1 ? argv[1] : ".");
    remove(path);
    Store s = {0};
    if (!store_open(&s, path)) { fprintf(stderr, "%s\n", s.error); return 1; }
    CHECK(access_bootstrap(&s, "admin", "Administrator"));
    CHECK(access_company_create(&s, "admin", "ABI", "ABI test company"));
    CHECK(access_company_create(&s, "admin", "OTHER", "Other test company"));
    const char *users[][2] = {
        {"origin", "custodian"}, {"dest", "custodian"}, {"private", "custodian"},
        {"other", "custodian"}, {"reader", "viewer"}, {"outsider", "viewer"},
        {"scanner", "inventory"}
    };
    for (size_t i = 0; i < sizeof users / sizeof *users; ++i)
        CHECK(access_user_add(&s, "admin", users[i][0], "") &&
              access_grant(&s, "admin", users[i][0], "ABI", users[i][1]));
    CHECK(pam_department_add(&s, "admin", "ABI", "A", "First", "الأول"));
    CHECK(pam_department_add(&s, "admin", "ABI", "B", "Second", "الثاني"));
    CHECK(pam_department_add(&s, "admin", "ABI", "C", "Restricted", "مقيد"));
    CHECK(pam_location_add(&s, "admin", "ABI", "1.AA.01.001", "Building", "A", "origin"));
    CHECK(pam_location_add(&s, "admin", "ABI", "1.BB.01.001", "Building", "B", "dest"));
    CHECK(pam_location_add(&s, "admin", "ABI", "1.CC.01.001", "Building", "C", "private"));
    CHECK(pam_location_add(&s, "admin", "ABI", "1.CC.01.002", "Building", "C", "other"));
    CHECK(pam_member_add(&s, "admin", "ABI", "A", "admin", "pam_admin"));
    CHECK(pam_member_add(&s, "admin", "ABI", "B", "admin", "pam_admin"));
    CHECK(pam_member_add(&s, "admin", "ABI", "C", "admin", "pam_admin"));
    CHECK(pam_member_add(&s, "admin", "ABI", "A", "origin", "custodian"));
    CHECK(pam_member_add(&s, "admin", "ABI", "B", "dest", "custodian"));
    CHECK(pam_member_add(&s, "admin", "ABI", "C", "private", "custodian"));
    CHECK(pam_member_add(&s, "admin", "ABI", "C", "other", "custodian"));
    CHECK(pam_member_add(&s, "admin", "ABI", "A", "reader", "viewer"));
    CHECK(pam_member_add(&s, "admin", "ABI", "A", "scanner", "inventory"));
    CHECK(!pam_member_add(&s, "reader", "ABI", "B", "outsider", "viewer"));
    CHECK(!strcmp(s.error, "DENIED:pam.admin"));
    int64_t a = asset(&s, "A", 1, "TAG-A", "1.AA.01.001", "Visible maker");
    int64_t b = asset(&s, "B", 2, "TAG-B", "1.BB.01.001", "Second maker");
    int64_t c = asset(&s, "C", 3, "TAG-C", "1.CC.01.001", "Private maker");
    CHECK(a > 0 && b > 0 && c > 0);

    /* Company permission alone cannot disclose department directories or direct inspector data. */
    CHECK(json_number(&s, erp_pam_departments(&s, "reader", "ABI"), "$", 1, 1));
    CHECK(json_number(&s, erp_pam_departments(&s, "admin", "ABI"), "$", 1, 3));
    CHECK(json_number(&s, erp_pam_departments(&s, "outsider", "ABI"), "$", 1, 0));
    CHECK(json_number(&s, erp_pam_locations(&s, "reader", "ABI"), "$", 1, 1));
    CHECK(json_number(&s, erp_pam_members(&s, "reader", "ABI", "C"), "$", 1, 0));
    CHECK(json_number(&s, page(&s, "reader", "", "register"), "$.rows", 1, 1));
    CHECK(json_number(&s, page(&s, "outsider", "", "register"), "$.rows", 1, 0));
    CHECK(json_number(&s, erp_pam_asset(&s, "reader", "ABI", c), "$.asset", 1, 0));
    CHECK(json_number(&s, erp_pam_asset(&s, "reader", "ABI", a), "$.asset", 1, 1));
    CHECK(json_number(&s, erp_pam_asset(&s, "outsider", "ABI", a), "$.asset", 1, 0));
    CHECK(json_number(&s, erp_pam_asset(&s, "admin", "OTHER", a), "$.asset", 1, 0));
    CHECK(json_number(&s, page(&s, "outsider", "", "lookups"), "$.rows", 1, 0));
    CHECK(json_number(&s, page(&s, "reader", "", "lookups"), "$.rows", 1, 2));
    CHECK(json_number(&s, page(&s, "reader", "C", "lookups"), "$.rows", 1, 0));

    CHECK(sqlite3_set_authorizer(s.db, no_count, NULL) == SQLITE_OK);
    CHECK(json_number(&s, erp_pam_asset(&s, "reader", "ABI", a), "$.asset[0].open_flags", 0, 0));
    CHECK(sqlite3_set_authorizer(s.db, NULL, NULL) == SQLITE_OK);

    /* Explicit destination-department filters preserve cross-department approval access. */
    int64_t transfer = pam_transfer_create(&s, "admin", "ABI", "TAG-A", "1.BB.01.001",
                                            "PERMANENT", "Relocation", "");
    int64_t private_transfer = pam_transfer_create(&s, "admin", "ABI", "TAG-C", "1.CC.01.002",
                                                    "PERMANENT", "Restricted relocation", "");
    CHECK(transfer > 0 && private_transfer > 0);
    CHECK(summary_is(&s, "dest", "B", "transfers", 1));
    CHECK(summary_is(&s, "reader", "A", "transfers", 1));
    CHECK(summary_is(&s, "admin", "", "transfers", 2));
    CHECK(summary_is(&s, "dest", "A", "transfers", 0));
    CHECK(json_number(&s, page(&s, "dest", "B", "awaiting"), "$.rows", 1, 1));
    CHECK(json_number(&s, page(&s, "dest", "B", "approvals"), "$.rows", 1, 1));
    CHECK(json_number(&s, page(&s, "dest", "B", "transfers"), "$.rows", 1, 1));
    CHECK(json_number(&s, page(&s, "dest", "A", "transfers"), "$.rows", 1, 0));
    CHECK(json_number(&s, erp_pam_asset(&s, "dest", "ABI", a), "$.asset", 1, 1));
    CHECK(json_number(&s, erp_pam_asset(&s, "dest", "ABI", c), "$.asset", 1, 0));
    CHECK(pam_transfer_decide(&s, "origin", "ABI", transfer, 1, ""));
    CHECK(pam_transfer_decide(&s, "dest", "ABI", transfer, 1, ""));
    CHECK(pam_transfer_decide(&s, "private", "ABI", private_transfer, 1, ""));
    CHECK(pam_transfer_decide(&s, "other", "ABI", private_transfer, 1, ""));
    CHECK(json_number(&s, page(&s, "dest", "B", "ready"), "$.rows", 1, 1));
    CHECK(summary_is(&s, "dest", "B", "ready", 1));
    CHECK(summary_is(&s, "admin", "", "ready", 2));
    CHECK(summary_is(&s, "dest", "B", "transfers", 0));
    CHECK(json_number(&s, page(&s, "dest", "B", "awaiting"), "$.rows", 1, 0));

    /* A mixed batch exposes only lines in the caller's department scope. */
    int64_t batch = pam_batch_create(&s, "admin", "ABI", "API");
    CHECK(batch > 0);
    CHECK(pam_batch_add(&s, "admin", "ABI", batch, transfer));
    CHECK(pam_batch_add(&s, "admin", "ABI", batch, private_transfer));
    CHECK(summary_is(&s, "dest", "B", "ready", 0));
    CHECK(json_number(&s, page(&s, "reader", "", "batches"), "$.rows", 1, 1));
    CHECK(json_number(&s, page(&s, "reader", "", "batches"), "$.rows[0].lines", 0, 1));
    CHECK(json_number(&s, page(&s, "outsider", "", "batches"), "$.rows", 1, 0));
    CHECK(json_number(&s, page(&s, "dest", "B", "batches"), "$.rows", 1, 1));
    CHECK(json_number(&s, page(&s, "reader", "C", "batches"), "$.rows", 1, 0));
    CHECK(json_number(&s, erp_pam_batch_lines(&s, "reader", "ABI", batch), "$", 1, 1));
    CHECK(json_number(&s, erp_pam_batch_lines(&s, "outsider", "ABI", batch), "$", 1, 0));
    CHECK(json_text(&s, erp_pam_batch_lines(&s, "reader", "ABI", batch), "$[0].tag", "TAG-A"));
    CHECK(json_number(&s, erp_pam_batch_lines(&s, "admin", "OTHER", batch), "$", 1, 0));
    CHECK(sqlite3_set_authorizer(s.db, counter_only, NULL) == SQLITE_OK);
    CHECK(json_number(&s, page(&s, "reader", "", "batches"), "$.rows[0].lines", 0, 1));
    CHECK(json_number(&s, page(&s, "reader", "", "lookups"), "$.rows[0].rows", 0, 1));
    CHECK(sqlite3_set_authorizer(s.db, NULL, NULL) == SQLITE_OK);

    /* A foreign department can own equipment in this room; room access must not reveal it. */
    int64_t private_at_a = asset(&s, "C", 4, "PRIVATE-AT-A", "1.AA.01.001", "Private maker");
    CHECK(private_at_a > 0);
    CHECK(json_number(&s, erp_pam_asset(&s, "reader", "ABI", private_at_a), "$.asset", 1, 0));
    /* Inventory session identifiers do not bypass the location's membership scope. */
    int64_t own_session = pam_session_open(&s, "scanner", "ABI", "1.AA.01.001");
    int64_t hidden_session = pam_session_open(&s, "admin", "ABI", "1.CC.01.001");
    CHECK(own_session > 0 && hidden_session > 0);
    CHECK(pam_scan(&s, "admin", "ABI", hidden_session, "TAG-C", "test") == PAM_SCAN_FOUND);
    CHECK(json_number(&s, erp_pam_session(&s, "reader", "ABI", own_session), "$.session", 1, 1));
    CHECK(json_number(&s, erp_pam_session(&s, "reader", "ABI", hidden_session), "$.session", 1, 0));
    CHECK(json_number(&s, erp_pam_session(&s, "reader", "ABI", hidden_session), "$.found", 1, 0));
    CHECK(json_number(&s, erp_pam_session(&s, "reader", "ABI", own_session), "$.open", 1, 1));
    CHECK(json_number(&s, erp_pam_session(&s, "outsider", "ABI", own_session), "$.open", 1, 0));
    CHECK(json_number(&s, erp_pam_session(&s, "reader", "ABI", own_session), "$.missing", 1, 1));
    CHECK(pam_scan(&s, "admin", "ABI", own_session, "PRIVATE-AT-A", "test") == PAM_SCAN_FOUND);
    CHECK(json_number(&s, erp_pam_session(&s, "reader", "ABI", own_session), "$.found", 1, 0));
    CHECK(pam_scan(&s, "admin", "ABI", own_session, "TAG-C", "test") == PAM_SCAN_UNEXPECTED);
    CHECK(pam_scan(&s, "admin", "ABI", own_session, "UNREGISTERED", "test") == PAM_SCAN_NOT_IN_REGISTER);
    CHECK(json_number(&s, erp_pam_session(&s, "reader", "ABI", own_session), "$.unexpected", 1, 1));
    CHECK(json_text(&s, erp_pam_session(&s, "reader", "ABI", own_session), "$.unexpected[0].tag", "UNREGISTERED"));
    int64_t incoming_session = pam_session_open(&s, "admin", "ABI", "1.BB.01.001");
    CHECK(incoming_session > 0);
    CHECK(pam_scan(&s, "admin", "ABI", incoming_session, "TAG-A", "test") == PAM_SCAN_UNEXPECTED);
    CHECK(json_number(&s, erp_pam_session(&s, "dest", "ABI", incoming_session), "$.unexpected", 1, 1));

    /* Keyset pages remain bounded and progress only through accessible rows. */
    CHECK(json_number(&s, erp_pam_page(&s, "admin", "ABI", "", "register", "", 0, 1), "$.rows", 1, 1));
    CHECK(json_number(&s, erp_pam_page(&s, "admin", "ABI", "", "register", "", 0, 1), "$.next", 0, a));
    CHECK(json_text(&s, erp_pam_page(&s, "admin", "ABI", "", "register", "", a, 1), "$.rows[0].tag", "TAG-B"));
    CHECK(json_text(&s, erp_pam_page(&s, "reader", "ABI", "", "register", "", 0, 1), "$.next", NULL));
    CHECK(pam_batch_lock(&s, "admin", "ABI", batch));
    CHECK(pam_batch_record(&s, "admin", "ABI", batch, transfer, 0, "", "Posting failed"));
    CHECK(json_number(&s, page(&s, "reader", "", "batches"), "$.rows[0].failed", 0, 1));
    CHECK(summary_is(&s, "dest", "B", "ready", 1));
    CHECK(summary_is(&s, "admin", "", "ready", 1));
    int64_t drift = -1;
    CHECK(pam_summary_reconcile(&s, "admin", "ABI", &drift) && drift == 0);
    CHECK(sqlite3_exec(s.db, "UPDATE pam_transfer_summary SET n=n+1 WHERE queue='ready'",
                      NULL, NULL, NULL) == SQLITE_OK);
    CHECK(pam_summary_reconcile(&s, "admin", "ABI", &drift) && drift > 0);
    CHECK(summary_is(&s, "dest", "B", "ready", 1));
    CHECK(sqlite3_exec(s.db, "UPDATE pam_lookup_summary SET n=n+5 WHERE department='A';"
                      "UPDATE pam_batch_summary SET n=n+2 WHERE origin_department='A'",
                      NULL, NULL, NULL) == SQLITE_OK);
    CHECK(pam_summary_reconcile(&s, "admin", "ABI", &drift) && drift > 0);
    CHECK(json_number(&s, page(&s, "reader", "", "lookups"), "$.rows[0].rows", 0, 1));
    CHECK(json_number(&s, page(&s, "reader", "", "batches"), "$.rows[0].lines", 0, 1));
    CHECK(audit_verify(&s, NULL));
    store_close(&s);
    RecoveryCounts counts = {0};
    CHECK(recovery_verify(path, &counts) == REC_OK);
    CHECK(store_open(&s, path));
    CHECK(sqlite3_exec(s.db,
        "DROP TRIGGER pam_route_sum_insert; DROP TRIGGER pam_route_sum_update;"
        "DROP TABLE pam_transfer_summary;"
        "DROP TRIGGER pam_lookup_sum_insert; DROP TABLE pam_lookup_summary;"
        "DROP TRIGGER pam_batch_sum_insert; DROP TRIGGER pam_batch_sum_update;"
        "DROP TABLE pam_batch_summary", NULL, NULL, NULL) == SQLITE_OK);
    store_close(&s);
    CHECK(recovery_verify(path, &counts) == REC_OK); /* genuine pre-summary schema remains valid */
    CHECK(store_open(&s, path)); /* upgrade rebuilds derived counts from actual transfers */
    CHECK(json_number(&s, page(&s, "reader", "", "lookups"), "$.rows[0].rows", 0, 1));
    CHECK(json_number(&s, page(&s, "reader", "", "batches"), "$.rows[0].failed", 0, 1));
    CHECK(summary_is(&s, "dest", "B", "ready", 1));
    CHECK(summary_is(&s, "admin", "", "ready", 1));
    CHECK(pam_summary_reconcile(&s, "admin", "ABI", &drift) && drift == 0);
    /* The newest accessible draft is queried directly, beyond the first 500 batch rows. */
    CHECK(erp_bulk_begin(&s, "admin"));
    int64_t newest = 0;
    for (int i = 0; i < 505; ++i)
        newest = pam_batch_create(&s, "admin", "ABI", "API");
    CHECK(newest > 500);
    CHECK(erp_bulk_end(&s, 1));
    CHECK(json_number(&s, erp_pam_draft_batch(&s, "admin", "ABI", ""), "$", 1, 1));
    CHECK(json_number(&s, erp_pam_draft_batch(&s, "admin", "ABI", ""), "$[0].id", 0, newest));
    CHECK(json_number(&s, erp_pam_draft_batch(&s, "outsider", "ABI", ""), "$", 1, 0));
    CHECK(access_user_add(&s, "admin", "private-admin", "") &&
          access_grant(&s, "admin", "private-admin", "ABI", "pam_admin"));
    CHECK(pam_member_add(&s, "admin", "ABI", "C", "private-admin", "pam_admin"));
    CHECK(pam_batch_create(&s, "private-admin", "ABI", "API") > newest);
    CHECK(json_number(&s, erp_pam_draft_batch(&s, "admin", "ABI", "A"), "$[0].id", 0, newest));
    CHECK(json_number(&s, erp_pam_draft_batch(&s, "admin", "OTHER", ""), "$", 1, 0));

    /* Invalid page sizes must remain bounded, including when more rows exist than the cap. */
    CHECK(erp_bulk_begin(&s, "admin"));
    int imported = 0;
    for (int i = 0; i < 501; ++i) {
        char tag[32];
        snprintf(tag, sizeof tag, "PAGED-%03d", i);
        imported += asset(&s, "A", i + 5, tag, "1.AA.01.001", "Visible maker") > 0;
    }
    CHECK(imported == 501);
    CHECK(erp_bulk_end(&s, 1));
    CHECK(json_number(&s, erp_pam_page(&s, "reader", "ABI", "", "register", "", 0, -1),
                      "$.rows", 1, 100));
    CHECK(json_number(&s, erp_pam_page(&s, "reader", "ABI", "", "register", "", 0, 501),
                      "$.rows", 1, 100));
    CHECK(json_number(&s, erp_pam_page(&s, "reader", "ABI", "", "register", "", 0, 500),
                      "$.rows", 1, 500));
    /* Two genuine import flags still produce one presence bit for the inspector chip. */
    int64_t flagged = asset(&s, "A", 506, "N/A", "1.AA.01. 001", "Visible maker");
    CHECK(flagged > 0);
    CHECK(sqlite3_set_authorizer(s.db, no_count, NULL) == SQLITE_OK);
    CHECK(json_number(&s, erp_pam_asset(&s, "reader", "ABI", flagged), "$.flags", 1, 2));
    CHECK(json_number(&s, erp_pam_asset(&s, "reader", "ABI", flagged), "$.asset[0].open_flags", 0, 1));
    CHECK(sqlite3_set_authorizer(s.db, NULL, NULL) == SQLITE_OK);
    CHECK(audit_verify(&s, NULL));
    store_close(&s);
    CHECK(recovery_verify(path, &counts) == REC_OK);
    CHECK(store_open(&s, path));
    CHECK(sqlite3_exec(s.db, "DROP TRIGGER pam_route_sum_update", NULL, NULL, NULL) == SQLITE_OK);
    store_close(&s);
    CHECK(recovery_verify(path, &counts) == REC_FORMAT);
    printf("pam ABI: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
