/* PAM workflow: import with the observed spreadsheet defects, inventory scan, exceptions,
   two-custodian transfer approval, posting batch, disposal, summaries and role checks. */
#include "access.h"
#include "audit.h"
#include "pam.h"
#include "recovery.h"
#include <stdio.h>
#include <string.h>

static int checks;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(x)) {                                                                                \
            fprintf(stderr, "pam check %d line %d: %s (%s)\n", checks, __LINE__, #x, s.error);     \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
#define ERR(code) (strcmp(s.error, code) == 0)

static int64_t scalar(Store *s, const char *q) {
    sqlite3_stmt *p = NULL;
    int64_t r = -1;
    if (sqlite3_prepare_v2(s->db, q, -1, &p, NULL) == SQLITE_OK && sqlite3_step(p) == SQLITE_ROW)
        r = sqlite3_column_int64(p, 0);
    sqlite3_finalize(p);
    return r;
}
static int text_is(Store *s, const char *q, const char *expected) {
    sqlite3_stmt *p = NULL;
    int ok =
        sqlite3_prepare_v2(s->db, q, -1, &p, NULL) == SQLITE_OK && sqlite3_step(p) == SQLITE_ROW;
    if (ok) {
        const unsigned char *v = sqlite3_column_text(p, 0);
        ok = expected ? v && !strcmp((const char *)v, expected) : v == NULL;
    }
    sqlite3_finalize(p);
    return ok;
}
static int64_t summary(Store *s, const char *dept, const char *queue) {
    char q[256];
    snprintf(q, sizeof q,
             "SELECT coalesce((SELECT n FROM pam_summary WHERE company='TEST' AND department='%s' "
             "AND queue='%s'),0)",
             dept, queue);
    return scalar(s, q);
}

/* Columns: TAG, STOCK NO, ASSET DESCRIPTION, HR, SERIAL #, MANUFACTURER, CC, P.O., COST, M/LOC,
   S/LOC, DATE RECEIVED, DATE, CAT, MONTH, REMARKS. */
static int64_t row(Store *s, const char *user, int64_t n, const char *tag, const char *serial,
                   const char *maker, const char *po, const char *cost, const char *mloc,
                   const char *sloc, const char *received) {
    const char *f[PAM_FIELDS] = {tag,  "ST-1", "Monitor", "", serial,  maker,  "CC-1", po, cost,
                                 mloc, sloc,   received,  "", "CAT-1", "JULY", "JUND"};
    return pam_import_row(s, user, "TEST", "ENV", "environmental.xlsx", n, f);
}

int main(int argc, char **argv) {
    char path[1024];
    snprintf(path, sizeof path, "%s/pam.sqlite3", argc > 1 ? argv[1] : ".");
    remove(path);
    Store s = {0};
    CHECK(store_open(&s, path));

    /* Parsers. */
    int64_t h = 0;
    char iso[11], norm[64];
    CHECK(pam_parse_amount("1,234.50", &h) && h == 123450);
    CHECK(pam_parse_amount("SAR 0", &h) && h == 0);
    CHECK(pam_parse_amount("12.5", &h) && h == 1250);
    CHECK(!pam_parse_amount("1,23", &h) && !pam_parse_amount("abc", &h) &&
          !pam_parse_amount("", &h));
    CHECK(!pam_parse_amount("1.234", &h));
    CHECK(pam_parse_date("15-Feb-15", iso) && !strcmp(iso, "2015-02-15"));
    CHECK(pam_parse_date("2015-02-15", iso) && !pam_parse_date("31-Feb-15", iso));
    CHECK(!pam_parse_date("29-Feb-15", iso) && pam_parse_date("29-Feb-2016", iso));
    CHECK(pam_sloc_normalise("1.CM.01. 380", norm, sizeof norm) && !strcmp(norm, "1.CM.01.380"));
    CHECK(pam_sloc_valid("1.CM.01.380") && pam_sloc_valid("1.CB.GR.304"));
    CHECK(!pam_sloc_valid("1.CM.01. 380") && !pam_sloc_valid("1.cm.01.380"));

    /* Users and roles. */
    CHECK(access_bootstrap(&s, "admin", "Admin"));
    CHECK(access_company_create(&s, "admin", "TEST", "Test company"));
    const char *users[][2] = {{"inv1", "inventory"},   {"inv2", "inventory"},
                              {"custa", "custodian"},  {"custb", "custodian"},
                              {"pamadm", "pam_admin"}, {"appr", "approver"},
                              {"view", "viewer"}};
    for (size_t i = 0; i < sizeof users / sizeof *users; ++i)
        CHECK(access_user_add(&s, "admin", users[i][0], "") &&
              access_grant(&s, "admin", users[i][0], "TEST", users[i][1]));
    CHECK(pam_department_add(&s, "admin", "TEST", "ENV", "Environmental", "البيئة"));
    CHECK(!pam_department_add(&s, "view", "TEST", "FIRE", "Fire", "x") && ERR("DENIED:pam.admin"));
    CHECK(pam_location_add(&s, "admin", "TEST", "1.CM.01.380", "BASIC SCIENCE", "ENV", "custa"));
    CHECK(pam_location_add(&s, "admin", "TEST", "1.CB.GR.304", "BASIC SCIENCE", "ENV", "custb"));
    CHECK(!pam_location_add(&s, "admin", "TEST", "1.CM.01. 380", "X", "ENV", "custa") &&
          ERR("SLOC_FORMAT"));
    CHECK(!pam_member_add(&s, "view", "TEST", "ENV", "inv1", "inventory") &&
          ERR("DENIED:pam.admin"));
    for (size_t i = 0; i < sizeof users / sizeof *users; ++i)
        CHECK(pam_member_add(&s, "admin", "TEST", "ENV", users[i][0], users[i][1]));
    CHECK(!pam_member_add(&s, "admin", "TEST", "ENV", "inv1", "viewer") && ERR("MEMBER_EXISTS"));
    CHECK(!pam_member_add(&s, "admin", "TEST", "ENV", "inv1", "owner") && ERR("INVALID_MEMBER"));
    CHECK(scalar(&s, "SELECT count(*) FROM pam_member WHERE company='TEST' AND department='ENV'") ==
          (int64_t)(sizeof users / sizeof *users));

    /* Import with the observed defects. */
    int64_t a1 = row(&s, "pamadm", 1, "KU080158", "SN-1", "APP;IED BIOSYST", "PO-7", "4,500.00",
                     "BSIC SCIENCE", "1.CM.01.380", "15-Feb-15");
    int64_t a2 = row(&s, "pamadm", 2, "KU080159", "N/A", "MOLECWLAR DEV", "PO-7", "0",
                     "BASIC SCIENCE", "1.CM.01. 380", "15-Feb-15");
    int64_t a3 = row(&s, "pamadm", 3, "N/A", "SN-3", "APP;IED BIOSYST", "PO-8", "100",
                     "BASIC SCIENCE", "1.CB.GR.304", "not a date");
    int64_t a4 = row(&s, "pamadm", 4, "KAIRC001267", "SN-4", "MOLECWLAR DEV", "PO-9", "250",
                     "BASIC SCIENCE", "1.CB.GR.304", "");
    CHECK(a1 > 0 && a2 > 0 && a3 > 0 && a4 > 0);
    CHECK(pam_asset_visible(&s, "view", "TEST", a1) == 1);
    CHECK(pam_asset_visible(&s, "view", "OTHER", a1) == 0);
    CHECK(access_user_add(&s, "admin", "nomember", "") &&
          access_grant(&s, "admin", "nomember", "TEST", "viewer"));
    CHECK(pam_asset_visible(&s, "nomember", "TEST", a1) == 0);
    CHECK(pam_asset_visible(&s, "admin", "TEST", a1) == 0); /* roles alone do not grant membership */

    CHECK(!row(&s, "pamadm", 5, "KU080158", "", "X", "", "1", "X", "1.CM.01.380", "") &&
          ERR("DUPLICATE_TAG:environmental.xlsx:1"));
    CHECK(!row(&s, "pamadm", 1, "KU999999", "", "X", "", "1", "X", "1.CM.01.380", "") &&
          ERR("ROW_ALREADY_IMPORTED"));
    CHECK(!row(&s, "inv1", 6, "KU1", "", "X", "", "1", "X", "1.CM.01.380", "") &&
          ERR("DENIED:pam.import"));
    /* As entered is kept; reviewed values sit beside it. */
    CHECK(text_is(&s, "SELECT s_loc_raw FROM pam_asset WHERE tag='KU080159'", "1.CM.01. 380"));
    CHECK(text_is(&s, "SELECT s_loc FROM pam_asset WHERE tag='KU080159'", "1.CM.01.380"));
    CHECK(text_is(&s, "SELECT date_received FROM pam_asset WHERE tag='KU080158'", "2015-02-15"));
    CHECK(scalar(&s, "SELECT cost_halalas FROM pam_asset WHERE tag='KU080158'") == 450000);
    CHECK(
        text_is(&s, "SELECT month||'/'||remarks FROM pam_asset WHERE tag='KU080158'", "JULY/JUND"));
    CHECK(text_is(&s, "SELECT serial FROM pam_asset WHERE tag='KU080159'", NULL));
    CHECK(sqlite3_exec(s.db, "UPDATE pam_asset SET remarks='X' WHERE tag='KU080158'", 0, 0, 0) !=
          SQLITE_OK);
    /* Flags: DQ1 format, DQ4 zero cost, DQ5 untagged + no serial, DQ6 date. */
    CHECK(scalar(&s, "SELECT count(*) FROM pam_flag WHERE rule='SLOC_FORMAT'") == 1);
    CHECK(scalar(&s, "SELECT count(*) FROM pam_flag WHERE rule='ZERO_COST_BUNDLED'") == 1);
    CHECK(scalar(&s, "SELECT count(*) FROM pam_flag WHERE rule='UNTAGGED'") == 1);
    CHECK(scalar(&s, "SELECT count(*) FROM pam_flag WHERE rule='NO_SERIAL_REASON'") == 1);
    CHECK(scalar(&s, "SELECT count(*) FROM pam_flag WHERE rule='DATE_RECEIVED_UNPARSED'") == 1);
    CHECK(scalar(&s, "SELECT count(*) FROM pam_flag WHERE rule LIKE 'SLOC_UNKNOWN'") == 0);
    /* DQ2/DQ3: misspellings are pending review, not corrected. */
    CHECK(scalar(&s,
                 "SELECT count(*) FROM pam_lookup WHERE state='PENDING' AND kind='MANUFACTURER'") ==
          2);
    CHECK(scalar(&s, "SELECT count(*) FROM pam_lookup WHERE kind='MLOC'") == 2);
    CHECK(pam_lookup_review(&s, "pamadm", "TEST", "MANUFACTURER", "APP;IED BIOSYST",
                            "APPLIED BIOSYSTEMS"));
    CHECK(text_is(&s, "SELECT manufacturer_raw FROM pam_asset WHERE tag='KU080158'",
                  "APP;IED BIOSYST"));
    CHECK(summary(&s, "ENV", "assets") == 4 && summary(&s, "ENV", "flag.ZERO_COST_BUNDLED") == 1);

    /* Resolutions. */
    CHECK(pam_flag_resolve(&s, "pamadm", "TEST", a2, "SLOC_FORMAT", "ACCEPT", ""));
    CHECK(!pam_flag_resolve(&s, "pamadm", "TEST", a2, "ZERO_COST_BUNDLED", "COMPONENT", "KU999") &&
          ERR("NOT_PRICED_ON_SAME_PO"));
    CHECK(pam_flag_resolve(&s, "pamadm", "TEST", a2, "ZERO_COST_BUNDLED", "COMPONENT", "KU080158"));
    CHECK(pam_flag_resolve(&s, "pamadm", "TEST", a2, "NO_SERIAL_REASON", "REASON",
                           "Not marked by manufacturer"));
    CHECK(
        pam_flag_resolve(&s, "pamadm", "TEST", a3, "DATE_RECEIVED_UNPARSED", "DATE", "2015-03-01"));
    CHECK(!pam_assign_tag(&s, "inv1", "TEST", a3, "KU080158") && ERR("TAG_IN_USE"));
    CHECK(!pam_assign_tag(&s, "inv1", "TEST", a3, "N/A") && ERR("TAG_REQUIRED"));
    CHECK(pam_assign_tag(&s, "inv1", "TEST", a3, "KU080200"));
    CHECK(summary(&s, "ENV", "flag.UNTAGGED") == 0 &&
          summary(&s, "ENV", "flag.ZERO_COST_BUNDLED") == 0);

    /* Inventory in 1.CB.GR.304: KU080158 (registered in 1.CM.01.380) is found here,
       KAIRC001267 is missing, KX0001 is not in the register. */
    int64_t session = pam_session_open(&s, "inv1", "TEST", "1.CB.GR.304");
    CHECK(session > 0);
    CHECK(!pam_session_open(&s, "inv2", "TEST", "1.CB.GR.304") && ERR("SESSION_OPEN"));
    CHECK(pam_scan(&s, "inv1", "TEST", session, "KU080200", "wedge") == PAM_SCAN_FOUND);
    CHECK(pam_scan(&s, "inv1", "TEST", session, "KU080158", "wedge") == PAM_SCAN_UNEXPECTED);
    CHECK(pam_scan(&s, "inv1", "TEST", session, "KU080158", "wedge") == PAM_SCAN_REPEAT);
    CHECK(pam_scan(&s, "inv1", "TEST", session, "KX0001", "wedge") == PAM_SCAN_NOT_IN_REGISTER);
    CHECK(!pam_scan(&s, "custa", "TEST", session, "KX0002", "") && ERR("DENIED:pam.scan"));
    CHECK(pam_session_close(&s, "inv1", "TEST", session));
    CHECK(!pam_scan(&s, "inv1", "TEST", session, "KU080200", "") && ERR("SESSION_CLOSED"));
    /* The scan did not move anything. */
    CHECK(text_is(&s, "SELECT s_loc FROM pam_asset WHERE tag='KU080158'", "1.CM.01.380"));
    CHECK(scalar(&s, "SELECT count(*) FROM pam_exception") == 3);
    CHECK(summary(&s, "ENV", "exceptions") == 3);
    int64_t mismatch = scalar(&s, "SELECT id FROM pam_exception WHERE kind='LOCATION_MISMATCH'");
    int64_t missing = scalar(&s, "SELECT id FROM pam_exception WHERE kind='NOT_FOUND'");
    CHECK(mismatch > 0 && missing > 0);

    /* Exceptions: a second person verifies; only verified mismatches convert. */
    CHECK(!pam_exception_convert(&s, "inv2", "TEST", mismatch, "PERMANENT", "Moved", "") &&
          ERR("NEEDS_VERIFICATION"));
    CHECK(!pam_exception_verify(&s, "inv1", "TEST", mismatch) && ERR("SAME_PERSON"));
    CHECK(pam_exception_verify(&s, "inv2", "TEST", mismatch));
    CHECK(pam_exception_close(&s, "inv2", "TEST", missing, 1, "At maintenance"));
    CHECK(!pam_exception_convert(&s, "inv2", "TEST", mismatch, "TEMPORARY", "Moved", "") &&
          ERR("RETURN_DATE_REQUIRED"));
    int64_t tr =
        pam_exception_convert(&s, "inv2", "TEST", mismatch, "PERMANENT", "Room reassigned", "");
    CHECK(tr > 0);
    CHECK(summary(&s, "ENV", "exceptions") == 1 && summary(&s, "ENV", "transfers") == 1);
    CHECK(
        !pam_transfer_create(&s, "inv1", "TEST", "KU080158", "1.CB.GR.304", "PERMANENT", "x", "") &&
        ERR("TRANSFER_OPEN"));
    CHECK(!pam_transfer_create(&s, "custa", "TEST", "KU080159", "1.CB.GR.304", "PERMANENT", "x",
                               "") &&
          ERR("CUSTODIAN_CANNOT_REQUEST"));

    /* Approvals: origin custodian custa, destination custodian custb. */
    CHECK(!pam_transfer_decide(&s, "inv1", "TEST", tr, 1, "") && ERR("DENIED:pam.custody"));
    CHECK(!pam_batch_create(&s, "custa", "TEST", "MASS") && ERR("DENIED:pam.post"));
    CHECK(pam_transfer_decide(&s, "custa", "TEST", tr, 1, ""));
    CHECK(!pam_transfer_decide(&s, "custa", "TEST", tr, 1, "") && ERR("NOT_YOUR_APPROVAL"));
    CHECK(text_is(&s, "SELECT state FROM pam_transfer WHERE id=1", "SUBMITTED"));
    CHECK(pam_transfer_decide(&s, "custb", "TEST", tr, 1, "Agreed"));
    CHECK(text_is(&s, "SELECT state FROM pam_transfer WHERE id=1", "APPROVED"));
    CHECK(summary(&s, "ENV", "transfers") == 0 && summary(&s, "ENV", "ready") == 1);

    /* A temporary move is approved but never posted. */
    int64_t temp = pam_transfer_create(&s, "inv1", "TEST", "KAIRC001267", "1.CM.01.380",
                                       "TEMPORARY", "Maintenance", "2016-01-31");
    CHECK(temp > 0);
    CHECK(pam_transfer_decide(&s, "custb", "TEST", temp, 1, "") &&
          pam_transfer_decide(&s, "custa", "TEST", temp, 1, ""));
    CHECK(summary(&s, "ENV", "ready") == 1);

    /* Posting batch. */
    int64_t wb = pam_batch_create(&s, "pamadm", "TEST", "WORKBENCH");
    CHECK(wb > 0);
    CHECK(!pam_batch_add(&s, "pamadm", "TEST", wb, temp) && ERR("NOT_APPROVED"));
    CHECK(!pam_batch_lock(&s, "pamadm", "TEST", wb) && ERR("BATCH_EMPTY"));
    CHECK(pam_batch_add(&s, "pamadm", "TEST", wb, tr));
    CHECK(summary(&s, "ENV", "ready") == 0);
    CHECK(!pam_batch_record(&s, "pamadm", "TEST", wb, tr, 1, "FA-1", "") && ERR("LINE_NOT_READY"));
    CHECK(pam_batch_lock(&s, "pamadm", "TEST", wb));
    CHECK(!pam_batch_record(&s, "pamadm", "TEST", wb, tr, 0, "", "") && ERR("MESSAGE_REQUIRED"));
    CHECK(pam_batch_record(&s, "pamadm", "TEST", wb, tr, 0, "", "Asset locked in Oracle"));
    CHECK(text_is(&s, "SELECT state FROM pam_batch WHERE id=1", "COMPLETED"));
    CHECK(summary(&s, "ENV", "ready") == 1);
    int64_t retry = pam_batch_create(&s, "pamadm", "TEST", "API");
    CHECK(retry > 0 && pam_batch_add(&s, "pamadm", "TEST", retry, tr) &&
          pam_batch_lock(&s, "pamadm", "TEST", retry));
    CHECK(pam_batch_record(&s, "pamadm", "TEST", retry, tr, 1, "FA_TRANSFER_PUB:12345", ""));
    CHECK(text_is(&s, "SELECT s_loc FROM pam_asset WHERE tag='KU080158'", "1.CB.GR.304"));
    CHECK(scalar(&s, "SELECT count(*) FROM pam_custody") == 1);

    /* Transfer/disposal evidence: metadata and digest only; the file itself stays in the workspace. */
    const char *digest = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    CHECK(!pam_document_add(&s, "view", "TEST", a1, "TRANSFER", "pam-documents/test.txt", digest) &&
          ERR("DENIED:pam.request"));
    CHECK(!pam_document_add(&s, "custa", "TEST", a1, "TRANSFER", "pam-documents/test.txt", "bad") &&
          ERR("INVALID_DOCUMENT"));
    CHECK(pam_document_validate(&s, "custa", "TEST", a1, "TRANSFER"));
    CHECK(!pam_document_validate(&s, "view", "TEST", a1, "TRANSFER") && ERR("DENIED:pam.request"));
    CHECK(!pam_document_validate(&s, "custa", "TEST", a1, "OTHER") && ERR("INVALID_DOCUMENT"));
    CHECK(!pam_document_validate(&s, "custa", "TEST", INT64_MAX, "TRANSFER") && ERR("UNKNOWN_ASSET"));
    const char *invalid_document_paths[] = {
        "/tmp/evidence.txt", "../evidence.txt", "pam-documents/../evidence.txt",
        "pam-documents/sub/evidence.txt", "pam-documents\\evidence.txt", "pam-documents/",
        "pam-documents/.", "pam-documents/..", "pam-documents/C:evidence.txt", "pam-documents/bad\n.txt"
    };
    for (size_t i = 0; i < sizeof invalid_document_paths / sizeof *invalid_document_paths; ++i)
        CHECK(!pam_document_add(&s, "custa", "TEST", a1, "TRANSFER", invalid_document_paths[i], digest) &&
              ERR("INVALID_DOCUMENT"));
    int64_t doc = pam_document_add(&s, "custa", "TEST", a1, "TRANSFER", "pam-documents/test.txt", digest);
    CHECK(doc > 0);
    CHECK(scalar(&s, "SELECT count(*) FROM pam_document WHERE asset=1 AND kind='TRANSFER'") == 1);

    /* Disposal: requester cannot approve; removal needs the Oracle reference. */
    int64_t d = pam_disposal_request(&s, "custa", "TEST", "KU080159", "Broken screen");
    CHECK(d > 0);
    CHECK(!pam_disposal_decide(&s, "custa", "TEST", d, 1, "") && ERR("DENIED:pam.dispose_approve"));
    CHECK(pam_disposal_decide(&s, "appr", "TEST", d, 1, ""));
    CHECK(!pam_disposal_remove(&s, "pamadm", "TEST", d, "") && ERR("ORACLE_REFERENCE_REQUIRED"));
    CHECK(pam_disposal_remove(&s, "pamadm", "TEST", d, "RET-77"));
    CHECK(summary(&s, "ENV", "assets") == 3);

    /* Summaries match a full recount; a corrupted count is detected and repaired. */
    int64_t drift = -1;
    CHECK(pam_summary_reconcile(&s, "pamadm", "TEST", &drift) && drift == 0);
    CHECK(sqlite3_exec(s.db, "UPDATE pam_summary SET n=n+5 WHERE queue='assets'", 0, 0, 0) ==
          SQLITE_OK);
    CHECK(pam_summary_reconcile(&s, "pamadm", "TEST", &drift) && drift == 1);
    CHECK(summary(&s, "ENV", "assets") == 3);

    /* Every write is in the audit chain, and the file passes the schema check. */
    int64_t bad = 0;
    CHECK(audit_verify(&s, &bad));
    CHECK(scalar(&s, "SELECT count(*) FROM event WHERE action LIKE 'PAM_%'") > 20);

    /* An existing store upgraded to membership keeps its users' access: global administrators become
       pam_admin members and existing PAM roles keep their role in every existing department. */
    CHECK(sqlite3_exec(s.db, "DROP TABLE pam_member; DROP TABLE pam_document", 0, 0, 0) == SQLITE_OK);
    store_close(&s);
    CHECK(store_open(&s, path));
    CHECK(scalar(&s, "SELECT count(*) FROM pam_member WHERE company='TEST' AND department='ENV' AND user='admin' AND role='pam_admin'") == 1);
    CHECK(scalar(&s, "SELECT count(*) FROM pam_member WHERE company='TEST' AND department='ENV' AND user='custa' AND role='custodian'") == 1);
    CHECK(scalar(&s, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='pam_document'") == 1);
    store_close(&s);

    /* Backup validation rejects a database whose membership/document tables were dropped after
       writes to them; accepting it would silently lose those records during recovery. */
    sqlite3 *raw = NULL;
    CHECK(sqlite3_open(path, &raw) == SQLITE_OK);
    CHECK(sqlite3_exec(raw, "DROP TABLE pam_member; DROP TABLE pam_document", 0, 0, 0) == SQLITE_OK);
    CHECK(sqlite3_close(raw) == SQLITE_OK);
    RecoveryCounts counts = {0};
    CHECK(recovery_verify(path, &counts) == REC_FORMAT);

    /* A store written before PAM existed gains the module on open and still verifies. */
    snprintf(path, sizeof path, "%s/pre-pam.sqlite3", argc > 1 ? argv[1] : ".");
    remove(path);
    CHECK(store_open(&s, path));
    const char *drop = "SELECT 'DROP TABLE '||name||';' FROM sqlite_master WHERE type='table' AND "
                       "name LIKE 'pam\\_%' ESCAPE '\\'";
    sqlite3_stmt *p = NULL;
    char script[4096] = "PRAGMA foreign_keys=OFF;";
    CHECK(sqlite3_prepare_v2(s.db, drop, -1, &p, NULL) == SQLITE_OK);
    while (sqlite3_step(p) == SQLITE_ROW)
        strncat(script, (const char *)sqlite3_column_text(p, 0),
                sizeof script - strlen(script) - 1);
    sqlite3_finalize(p);
    CHECK(sqlite3_exec(s.db, script, 0, 0, 0) == SQLITE_OK);
    CHECK(scalar(&s, "SELECT count(*) FROM sqlite_master WHERE name LIKE 'pam%'") == 0);
    store_close(&s);
    CHECK(store_open(&s, path));
    CHECK(scalar(&s, "SELECT count(*) FROM sqlite_master WHERE name='pam_asset'") == 1);
    store_close(&s);
    CHECK(recovery_verify(path, &counts) == REC_OK);
    printf("pam: %d checks passed\n", checks);
    return 0;
}
