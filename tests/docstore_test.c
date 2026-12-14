/* Documents module: table-driven permission matrix, maker-checker, shares with expiry,
   content-addressed versions, record links, file-host tokens and the audit hash chain. */
#include "access.h"
#include "audit.h"
#include "docstore.h"
#include "hash.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(x)) {                                                                                \
            fprintf(stderr, "docstore check %d line %d: %s (%s)\n", checks, __LINE__, #x,         \
                    s.error);                                                                      \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

static int sql(Store *s, const char *q) {
    if (sqlite3_exec(s->db, q, NULL, NULL, NULL) == SQLITE_OK)
        return 1;
    snprintf(s->error, sizeof s->error, "%s", sqlite3_errmsg(s->db));
    return 0;
}
static int64_t scalar(Store *s, const char *q) {
    sqlite3_stmt *p = NULL;
    int64_t v = -1;
    if (sqlite3_prepare_v2(s->db, q, -1, &p, NULL) == SQLITE_OK && sqlite3_step(p) == SQLITE_ROW)
        v = sqlite3_column_int64(p, 0);
    sqlite3_finalize(p);
    return v;
}
static int64_t denials(Store *s) {
    return scalar(s, "SELECT count(*) FROM event WHERE action='DENIED'");
}
static const char CO[] = "TEST-CO";
static const char V1[] = "PK\x03\x04TEST-version-1";
static const char V2[] = "PK\x03\x04TEST-version-2";
static const char DOCX[] = "application/vnd.openxmlformats-officedocument.wordprocessingml.document";

static int64_t make_doc(Store *s, const char *user, const char *title) {
    int64_t id = 0;
    return docstore_create(s, user, CO, title, DOCX, V1, (int64_t)sizeof V1 - 1, &id) ? id : 0;
}

enum { A_CREATE, A_READ, A_VERSION, A_SHARE, A_LINK, A_APPROVE, A_TOKEN_VIEW, A_TOKEN_EDIT, A_N };
static const char *const action_names[A_N] = {"create",  "read",       "version",   "share",
                                              "link",    "approve",    "token_view", "token_edit"};
static const char *const action_codes[A_N] = {"create", "view",  "edit",  "share",
                                              "link",   "approve", "token", "token"};
static int attempt(Store *s, int action, const char *user, int64_t doc) {
    int64_t out = 0;
    unsigned char *bytes = NULL;
    char token[65];
    int ok = 0;
    switch (action) {
    case A_CREATE:
        ok = docstore_create(s, user, CO, "TEST-matrix-new", DOCX, V1, (int64_t)sizeof V1 - 1, &out);
        break;
    case A_READ:
        ok = docstore_read(s, user, CO, doc, 0, &bytes, &out);
        free(bytes);
        break;
    case A_VERSION:
        ok = docstore_version(s, user, CO, doc, V2, (int64_t)sizeof V2 - 1, &out);
        break;
    case A_SHARE:
        ok = docstore_share(s, user, CO, doc, "user", "TEST-outsider", "view", NULL);
        break;
    case A_LINK:
        ok = docstore_link(s, user, CO, doc, "contract", "TEST-C-1");
        break;
    case A_APPROVE:
        ok = docstore_approve(s, user, CO, doc,
                              scalar(s, "SELECT max(id) FROM document_versions"));
        break;
    case A_TOKEN_VIEW:
        ok = docstore_token_issue(s, user, CO, doc, "view", 60, token);
        break;
    case A_TOKEN_EDIT:
        ok = docstore_token_issue(s, user, CO, doc, "edit", 60, token);
        break;
    }
    return ok;
}

int main(int argc, char **argv) {
    Store s = {0};
    char path[1024];
    snprintf(path, sizeof path, "%s/docstore.sqlite3", argc > 1 ? argv[1] : ".");
    remove(path);
    CHECK(store_open(&s, path));
    CHECK(access_bootstrap(&s, "TEST-admin", "TEST admin"));
    CHECK(access_company_create(&s, "TEST-admin", CO, "TEST company"));
    const char *users[][2] = {{"TEST-clerk", "clerk"},       {"TEST-clerk2", "clerk"},
                              {"TEST-approver", "approver"}, {"TEST-viewer", "viewer"},
                              {"TEST-outsider", NULL},       {"TEST-custodian", "custodian"}};
    for (size_t i = 0; i < sizeof users / sizeof *users; ++i) {
        CHECK(access_user_add(&s, "TEST-admin", users[i][0], users[i][0]));
        if (users[i][1])
            CHECK(access_grant(&s, "TEST-admin", users[i][0], CO, users[i][1]));
    }
    CHECK(sql(&s, "INSERT INTO contract(company,ref,title,value) VALUES('TEST-CO','TEST-C-1',"
                  "'TEST contract',100)"));

    /* Permission matrix. Each cell acts on a fresh document created by TEST-clerk; a refusal
       must be a recorded DENIED event with a documents code. */
    static const struct {
        const char *user;
        int allow[A_N]; /* create read version share link approve token_view token_edit */
    } matrix[] = {
        {"TEST-admin", {1, 1, 1, 1, 1, 1, 1, 1}},    {"TEST-clerk", {1, 1, 1, 1, 1, 0, 1, 1}},
        {"TEST-clerk2", {1, 1, 1, 1, 1, 0, 1, 1}},   {"TEST-approver", {0, 1, 0, 0, 0, 1, 1, 0}},
        {"TEST-viewer", {0, 1, 0, 0, 0, 0, 1, 0}},   {"TEST-outsider", {0, 0, 0, 0, 0, 0, 0, 0}},
        {"TEST-custodian", {0, 0, 0, 0, 0, 0, 0, 0}},
    };
    int cells = 0, mismatches = 0;
    printf("permission matrix (1 allowed, 0 denied and audited)\n%-15s", "user");
    for (int a = 0; a < A_N; ++a)
        printf(" %-10s", action_names[a]);
    printf("\n");
    for (size_t u = 0; u < sizeof matrix / sizeof *matrix; ++u) {
        printf("%-15s", matrix[u].user);
        for (int a = 0; a < A_N; ++a) {
            int64_t doc = make_doc(&s, "TEST-clerk", "TEST-matrix");
            CHECK(doc > 0);
            int64_t before = denials(&s);
            s.error[0] = 0;
            int got = attempt(&s, a, matrix[u].user, doc);
            char expect_code[64];
            snprintf(expect_code, sizeof expect_code, "DENIED:documents.%s", action_codes[a]);
            int audited = got || (denials(&s) == before + 1 &&
                                  !strncmp(s.error, expect_code, strlen(expect_code)));
            ++cells;
            if (got != matrix[u].allow[a] || !audited) {
                ++mismatches;
                fprintf(stderr, "matrix %s %s expected %d got %d (%s)\n", matrix[u].user,
                        action_names[a], matrix[u].allow[a], got, s.error);
            }
            printf(" %-10d", got);
        }
        printf("\n");
    }
    printf("matrix cells=%d mismatches=%d\n", cells, mismatches);
    CHECK(mismatches == 0);

    /* Maker-checker: the author of the current version cannot approve it. */
    int64_t doc = make_doc(&s, "TEST-admin", "TEST-maker-checker");
    int64_t v1 = scalar(&s, "SELECT max(id) FROM document_versions");
    CHECK(doc > 0 && !docstore_approve(&s, "TEST-admin", CO, doc, v1));
    CHECK(!strcmp(s.error, "DENIED:documents.approve:MAKER_CHECKER"));
    CHECK(docstore_approve(&s, "TEST-approver", CO, doc, v1));
    CHECK(scalar(&s, "SELECT state='APPROVED' FROM documents ORDER BY id DESC LIMIT 1") == 1);
    int64_t v2 = 0;
    CHECK(docstore_version(&s, "TEST-clerk", CO, doc, V2, (int64_t)sizeof V2 - 1, &v2) && v2 > v1);
    CHECK(scalar(&s, "SELECT state='PENDING' FROM documents ORDER BY id DESC LIMIT 1") == 1);
    CHECK(!docstore_approve(&s, "TEST-approver", CO, doc, v1) && !strcmp(s.error, "STALE_VERSION"));
    CHECK(!docstore_approve(&s, "TEST-clerk", CO, doc, v2)); /* no approve permission */
    CHECK(docstore_approve(&s, "TEST-admin", CO, doc, v2)); /* admin did not author v2 */
    char bypass[160];
    snprintf(bypass, sizeof bypass,
             "INSERT INTO document_approvals(version_id,approved_by) VALUES(%lld,'TEST-clerk')",
             (long long)v2);
    CHECK(!sql(&s, "UPDATE document_approvals SET approved_by='TEST-clerk'") &&
          strstr(s.error, "APPROVAL_IMMUTABLE"));
    CHECK(!sql(&s, bypass)); /* v2 already approved: primary key */
    int64_t v3 = 0;
    CHECK(docstore_version(&s, "TEST-clerk", CO, doc, V1, (int64_t)sizeof V1 - 1, &v3));
    snprintf(bypass, sizeof bypass,
             "INSERT INTO document_approvals(version_id,approved_by) VALUES(%lld,'TEST-clerk')",
             (long long)v3);
    CHECK(!sql(&s, bypass) && strstr(s.error, "MAKER_CHECKER"));

    /* Versions: never overwritten, content-addressed, earlier versions still read back. */
    CHECK(scalar(&s, "SELECT count(*) FROM document_versions WHERE document_id=(SELECT max(id) "
                     "FROM documents)") == 3);
    CHECK(scalar(&s, "SELECT count(DISTINCT sha256) FROM document_versions") == 2);
    CHECK(!sql(&s, "UPDATE document_versions SET size=0") && strstr(s.error, "VERSION_IMMUTABLE"));
    CHECK(!sql(&s, "DELETE FROM document_versions") && strstr(s.error, "VERSION_IMMUTABLE"));
    CHECK(!sql(&s, "UPDATE documents SET title='x'") && strstr(s.error, "DOCUMENT_IMMUTABLE"));
    unsigned char *bytes = NULL;
    int64_t size = 0;
    CHECK(docstore_read(&s, "TEST-viewer", CO, doc, v1, &bytes, &size) &&
          size == (int64_t)sizeof V1 - 1 && !memcmp(bytes, V1, (size_t)size));
    free(bytes);
    CHECK(docstore_read(&s, "TEST-viewer", CO, doc, v2, &bytes, &size) &&
          size == (int64_t)sizeof V2 - 1 && !memcmp(bytes, V2, (size_t)size));
    free(bytes);
    char hex[65], blob[1200];
    CHECK(hash_sha256(V2, sizeof V2 - 1, hex));
    snprintf(blob, sizeof blob, "%s.blobs/%.2s/%s", path, hex, hex);
    FILE *f = fopen(blob, "r+b");
    CHECK(f && fputc('X', f) != EOF && fclose(f) == 0);
    CHECK(!docstore_read(&s, "TEST-viewer", CO, doc, v2, &bytes, &size) &&
          !strcmp(s.error, "BLOB_CORRUPT"));
    CHECK(!docstore_create(&s, "TEST-clerk", CO, "TEST-bad", DOCX, "%PDF-1.7", 8, NULL) &&
          !strcmp(s.error, "CONTENT_MISMATCH"));

    /* Shares: expiry, role principals, no granting beyond one's own permission. */
    int64_t shared = make_doc(&s, "TEST-clerk", "TEST-shared");
    CHECK(!docstore_read(&s, "TEST-outsider", CO, shared, 0, &bytes, &size));
    CHECK(!docstore_share(&s, "TEST-clerk", CO, shared, "user", "TEST-outsider", "view",
                          "2000-01-01T00:00:00Z") &&
          !strcmp(s.error, "INVALID_EXPIRY"));
    CHECK(docstore_share(&s, "TEST-clerk", CO, shared, "user", "TEST-outsider", "view",
                         "2999-01-01T00:00:00Z"));
    CHECK(docstore_read(&s, "TEST-outsider", CO, shared, 0, &bytes, &size));
    free(bytes);
    CHECK(!docstore_version(&s, "TEST-outsider", CO, shared, V2, (int64_t)sizeof V2 - 1, NULL));
    CHECK(!docstore_share(&s, "TEST-clerk", CO, shared, "user", "TEST-outsider", "approve", NULL) &&
          !strcmp(s.error, "DENIED:documents.share:EXCEEDS_GRANTER"));
    CHECK(sql(&s, "UPDATE document_shares SET expires_at='2001-01-01T00:00:00Z' WHERE "
                  "principal='TEST-outsider'"));
    CHECK(!docstore_read(&s, "TEST-outsider", CO, shared, 0, &bytes, &size) &&
          !strcmp(s.error, "DENIED:documents.view"));
    CHECK(docstore_share(&s, "TEST-clerk", CO, shared, "role", "custodian", "edit", NULL));
    CHECK(docstore_version(&s, "TEST-custodian", CO, shared, V2, (int64_t)sizeof V2 - 1, NULL));
    /* Storing the same bytes again replaced the damaged file; the earlier version reads back. */
    CHECK(docstore_read(&s, "TEST-viewer", CO, doc, v2, &bytes, &size) &&
          !memcmp(bytes, V2, (size_t)size));
    free(bytes);
    CHECK(!docstore_share(&s, "TEST-clerk", CO, shared, "user", "TEST-nobody", "view", NULL) &&
          !strcmp(s.error, "UNKNOWN_PRINCIPAL"));

    /* Links: only to records that exist in the company. */
    CHECK(docstore_link(&s, "TEST-clerk", CO, shared, "contract", "TEST-C-1"));
    CHECK(!docstore_link(&s, "TEST-clerk", CO, shared, "contract", "TEST-C-404") &&
          !strcmp(s.error, "UNKNOWN_RECORD"));
    char *json = docstore_for_record(&s, "TEST-viewer", CO, "contract", "TEST-C-1");
    CHECK(json && strstr(json, "\"title\":\"TEST-shared\""));
    free(json);
    json = docstore_for_record(&s, "TEST-outsider", CO, "contract", "TEST-C-1");
    CHECK(json && !strcmp(json, "[]"));
    free(json);

    /* Keyset listing: no OFFSET, a page ends with the key of its last row. */
    json = docstore_list(&s, "TEST-viewer", CO, DOC_ALL, "", 0, 2);
    CHECK(json && strstr(json, "\"next\":") && !strstr(json, "\"next\":null"));
    long long next = atoll(strstr(json, "\"next\":") + 7);
    free(json);
    json = docstore_list(&s, "TEST-viewer", CO, DOC_ALL, "", next, 2);
    CHECK(json && strstr(json, "\"rows\":[{\"id\":"));
    CHECK(atoll(strstr(json, "\"id\":") + 5) < next);
    free(json);
    json = docstore_list(&s, "TEST-custodian", CO, DOC_SHARED, "", 0, 50);
    CHECK(json && strstr(json, "TEST-shared") && !strstr(json, "TEST-matrix"));
    free(json);
    json = docstore_list(&s, "TEST-approver", CO, DOC_AWAITING, "", 0, 200);
    CHECK(json && strstr(json, "\"state\":\"PENDING\"") && !strstr(json, "APPROVED"));
    free(json);
    json = docstore_list(&s, "TEST-viewer", CO, DOC_ALL, "maker-che", 0, 10);
    CHECK(json && strstr(json, "TEST-maker-checker") && !strstr(json, "TEST-shared"));
    free(json);
    CHECK(!docstore_list(&s, "TEST-viewer", CO, DOC_ALL, "ma", 0, 10) &&
          !strcmp(s.error, "TERM_TOO_SHORT"));
    json = docstore_detail(&s, "TEST-viewer", CO, shared);
    CHECK(json && strstr(json, "\"bits\":1,") && strstr(json, "\"action\":\"DOC_LINK\""));
    free(json);

    /* File-host tokens: one document, one user, one permission, short-lived. */
    char token[65], company[97];
    CHECK(docstore_token_issue(&s, "TEST-viewer", CO, doc, "view", 60, token) && strlen(token) == 64);
    int granted = -1;
    CHECK(docstore_token_check(&s, token, "TEST-viewer", doc, "view", company, sizeof company,
                               &granted) &&
          !strcmp(company, CO) && granted == DOC_VIEW);
    CHECK(!docstore_token_check(&s, token, "TEST-viewer", doc, "edit", company, sizeof company, NULL) &&
          !strcmp(s.error, "DENIED:documents.token:TOKEN_PERMISSION"));
    CHECK(!docstore_token_check(&s, token, "TEST-viewer", shared, "view", company, sizeof company, NULL) &&
          !strcmp(s.error, "DENIED:documents.token:TOKEN_WRONG_DOC"));
    CHECK(!docstore_token_check(&s, token, "TEST-clerk", doc, "view", company, sizeof company, NULL) &&
          !strcmp(s.error, "DENIED:documents.token:TOKEN_WRONG_USER"));
    char forged[65];
    memcpy(forged, token, 65);
    forged[0] = forged[0] == 'a' ? 'b' : 'a';
    CHECK(!docstore_token_check(&s, forged, "TEST-viewer", doc, "view", company, sizeof company, NULL) &&
          !strcmp(s.error, "DENIED:documents.token:TOKEN_UNKNOWN"));
    CHECK(scalar(&s, "SELECT count(*) FROM document_tokens WHERE length(token_hash)=64") > 0);
    CHECK(sql(&s, "UPDATE document_tokens SET expires_at=0"));
    CHECK(!docstore_token_check(&s, token, "TEST-viewer", doc, "view", company, sizeof company, NULL) &&
          !strcmp(s.error, "DENIED:documents.token:TOKEN_EXPIRED"));
    CHECK(!docstore_token_issue(&s, "TEST-viewer", CO, doc, "edit", 60, token));
    CHECK(!docstore_token_issue(&s, "TEST-clerk", CO, doc, "edit", 0, token) &&
          !strcmp(s.error, "INVALID_TTL"));
    CHECK(docstore_token_issue(&s, "TEST-clerk2", CO, doc, "edit", 60, token));
    CHECK(sql(&s, "DELETE FROM user_roles WHERE user='TEST-clerk2'"));
    CHECK(!docstore_token_check(&s, token, "TEST-clerk2", doc, "edit", company, sizeof company, NULL) &&
          !strcmp(s.error, "DENIED:documents.token"));

    /* Audit chain: every create/version/share/link/approval/denial is chained; an edit to
       a recorded event is found at its id. */
    int64_t bad = -1;
    CHECK(audit_verify(&s, &bad));
    printf("events:");
    const char *kinds[] = {"DOC_CREATE", "DOC_VERSION", "DOC_SHARE", "DOC_LINK", "DOC_APPROVE",
                           "DENIED"};
    for (size_t i = 0; i < sizeof kinds / sizeof *kinds; ++i) {
        char q[128];
        snprintf(q, sizeof q, "SELECT count(*) FROM event WHERE action='%s'", kinds[i]);
        int64_t n = scalar(&s, q);
        printf(" %s=%lld", kinds[i], (long long)n);
        CHECK(n > 0);
    }
    printf("\n");
    int64_t target = scalar(&s, "SELECT max(id) FROM event WHERE action='DOC_APPROVE'");
    CHECK(sql(&s, "DROP TRIGGER event_update"));
    CHECK(sql(&s, "UPDATE event SET data=data||';tampered' WHERE id=(SELECT max(id) FROM event "
                  "WHERE action='DOC_APPROVE')"));
    CHECK(!audit_verify(&s, &bad) && bad == target);
    printf("audit chain: verified before edit; edit found at event %lld\n", (long long)bad);
    store_close(&s);
    printf("docstore checks=%d\n", checks);
    return 0;
}
