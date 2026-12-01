#include "audit.h"
#include "audit_schema.h"
#include "hash.h"
#include "export.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x)                                                                                   \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(x)) {                                                                                \
            fprintf(stderr, "hash_chain check %d line %d: %s (%s)\n", checks, __LINE__, #x,        \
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
    int64_t result = -1;
    if (sqlite3_prepare_v2(s->db, q, -1, &p, NULL) == SQLITE_OK && sqlite3_step(p) == SQLITE_ROW)
        result = sqlite3_column_int64(p, 0);
    sqlite3_finalize(p);
    return result;
}
static int text_is(Store *s, const char *q, const char *value) {
    sqlite3_stmt *p = NULL;
    int ok =
        sqlite3_prepare_v2(s->db, q, -1, &p, NULL) == SQLITE_OK && sqlite3_step(p) == SQLITE_ROW;
    if (ok) {
        const unsigned char *v = sqlite3_column_text(p, 0);
        ok = v && (size_t)sqlite3_column_bytes(p, 0) == strlen(value) &&
             !memcmp(v, value, strlen(value));
    }
    sqlite3_finalize(p);
    return ok;
}
int main(void) {
    Store s = {0};
    int checks = 0;
    char hash[65];
    CHECK(hash_sha256(NULL, 0, hash) &&
          !strcmp(hash, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    CHECK(hash_sha256("abc", 3, hash) &&
          !strcmp(hash, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    const char *long_vector = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    CHECK(strlen(long_vector) == 56 && hash_sha256(long_vector, 56, hash) &&
          !strcmp(hash, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    char *million = (char *)malloc(1000000);
    CHECK(million);
    memset(million, 'a', 1000000);
    CHECK(hash_sha256(million, 1000000, hash) &&
          !strcmp(hash, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
    free(million);
    CHECK(!hash_sha256(NULL, 1, hash));
    char *bytes = (char *)malloc(4);
    CHECK(bytes);
    memcpy(bytes, "a\0b", 4);
    ExportReceipt receipt = {0};
    CHECK(export_finish(bytes, 3, &receipt) && receipt.length == 3 &&
          !memcmp(receipt.data, "a\0b", 3));
    CHECK(hash_sha256("a\0b", 3, hash) && !strcmp(receipt.sha256, hash));
    export_free(&receipt);
    CHECK(!receipt.data && !receipt.length && !receipt.sha256[0]);

    CHECK(sqlite3_open(":memory:", &s.db) == SQLITE_OK);
    CHECK(sql(
        &s,
        "PRAGMA foreign_keys=ON;"
        "CREATE TABLE company(code TEXT PRIMARY KEY,name TEXT NOT NULL);"
        "CREATE TABLE invoice(company TEXT,ref TEXT,PRIMARY KEY(company,ref));"
        "CREATE TABLE event(id INTEGER PRIMARY KEY,company TEXT REFERENCES company,ref TEXT NOT "
        "NULL,"
        " action TEXT NOT NULL,stamp TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')));"
        "CREATE TRIGGER event_update BEFORE UPDATE ON event BEGIN SELECT "
        "RAISE(ABORT,'RECORDED');END;"
        "CREATE TRIGGER event_delete BEFORE DELETE ON event BEGIN SELECT "
        "RAISE(ABORT,'RECORDED');END;"
        "INSERT INTO company VALUES('A','Audit fixture A'),('B','Audit fixture B');"
        "INSERT INTO event VALUES(1,'A','R1','LEGACY','2026-01-01T00:00:00Z');"
        "INSERT INTO event VALUES(4,'B','R2','LEGACY','2026-01-02T00:00:00Z');"
        "INSERT INTO invoice VALUES('A','I1'),('A','I2'),('B','I1');BEGIN IMMEDIATE;"));
    for (size_t i = 0; audit_schema_sql[i]; ++i)
        CHECK(sql(&s, audit_schema_sql[i]));
    CHECK(audit_migrate(&s));
    CHECK(sql(&s, "COMMIT"));
    CHECK(scalar(&s, "SELECT count(*) FROM event") == 2);
    CHECK(text_is(&s, "SELECT payload FROM event WHERE id=1",
                  "NATIVEERP-EVENT-1;L1:1L1:AL2:R1L6:LEGACYL20:2026-01-01T00:00:00ZL0:"));
    CHECK(text_is(&s, "SELECT stamp FROM event WHERE id=4", "2026-01-02T00:00:00Z"));
    int64_t bad = -1;
    CHECK(audit_verify(&s, &bad) && bad == 0);
    CHECK(!audit_append(&s, "A", "x", "WRITE", "outside transaction"));
    CHECK(sql(&s, "BEGIN IMMEDIATE"));
    CHECK(audit_migrate(&s));
    CHECK(audit_append(&s, "A", "rollback", "WRITE", "temporary"));
    CHECK(audit_verify(&s, &bad));
    CHECK(scalar(&s, "SELECT max(id) FROM event") == 5);
    CHECK(sql(&s, "ROLLBACK"));
    CHECK(scalar(&s, "SELECT count(*) FROM event") == 2 && audit_verify(&s, &bad));
    CHECK(sql(&s, "BEGIN IMMEDIATE"));
    CHECK(audit_append(&s, "A", "a:b;|", "WRITE", "نص: payload;|line\n"));
    CHECK(sql(&s, "COMMIT") && audit_verify(&s, &bad));
    CHECK(sqlite3_exec(s.db, "UPDATE event SET data='x'", NULL, NULL, NULL) != SQLITE_OK);
    CHECK(sqlite3_exec(s.db, "DELETE FROM event", NULL, NULL, NULL) != SQLITE_OK);

    const char *mutations[] = {"UPDATE event SET data='x' WHERE id=1",
                               "UPDATE event SET ref='S1' WHERE id=1",
                               "UPDATE event SET company='B' WHERE id=1",
                               "UPDATE event SET action='LEGACX' WHERE id=1",
                               "UPDATE event SET stamp='2026-01-01T00:00:01Z' WHERE id=1",
                               "UPDATE event SET payload='x'||substr(payload,2) WHERE id=1",
                               "UPDATE event SET hash='0'||substr(hash,2) WHERE id=1",
                               "UPDATE event SET prev_hash=replace(prev_hash,'0','1') WHERE id=1"};
    for (size_t i = 0; i < sizeof mutations / sizeof mutations[0]; ++i) {
        CHECK(sql(&s, "BEGIN IMMEDIATE;DROP TRIGGER event_update"));
        CHECK(sql(&s, mutations[i]));
        CHECK(!audit_verify(&s, &bad) && bad == 1);
        CHECK(sql(&s, "ROLLBACK") && audit_verify(&s, &bad));
    }

    /* A workspace-level event (NULL company), such as a denied company creation, is chained
       and tamper-evident like any other. */
    CHECK(sql(&s, "BEGIN IMMEDIATE"));
    CHECK(audit_append(&s, NULL, "ACCESS", "DENIED", "user=TEST-U;module=workspace"));
    CHECK(!audit_append(&s, "", "ACCESS", "DENIED", "empty company is not NULL"));
    CHECK(sql(&s, "COMMIT") && audit_verify(&s, &bad));
    int64_t workspace_id = scalar(&s, "SELECT id FROM event WHERE company IS NULL");
    CHECK(workspace_id > 0 &&
          scalar(&s, "SELECT count(*) FROM event WHERE company IS NULL AND action='DENIED'") == 1);
    CHECK(sql(&s, "BEGIN IMMEDIATE;DROP TRIGGER event_update;"
                  "UPDATE event SET company='A' WHERE company IS NULL"));
    CHECK(!audit_verify(&s, &bad) && bad == workspace_id);
    CHECK(sql(&s, "ROLLBACK") && audit_verify(&s, &bad));
    CHECK(sqlite3_close(s.db) == SQLITE_OK);
    printf("hash_chain_test assertions=%d; SHA-256 vectors, migration, append-only guards, "
           "metadata tamper, workspace events passed\n",
           checks);
    return 0;
}
