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
static const char zeros[] = "0000000000000000000000000000000000000000000000000000000000000000";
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
static int add_export(Store *s, const char *company, const char *ref, const char *note,
                      const char *previous, char hash[65]) {
    char payload[140];
    static const char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    unsigned char raw[32];
    char encoded[45], xml[2048];
    size_t out = 0;
    for (size_t i = 0; i < 32; ++i) {
        unsigned v = 0;
        if (sscanf(previous + 2 * i, "%2x", &v) != 1)
            return 0;
        raw[i] = (unsigned char)v;
    }
    for (size_t i = 0; i < 32; i += 3) {
        unsigned a = raw[i], b = i + 1 < 32 ? raw[i + 1] : 0, c = i + 2 < 32 ? raw[i + 2] : 0;
        encoded[out++] = alphabet[a >> 2];
        encoded[out++] = alphabet[((a & 3) << 4) | (b >> 4)];
        encoded[out++] = alphabet[((b & 15) << 2) | (c >> 6)];
        encoded[out++] = i + 2 < 32 ? alphabet[c & 63] : '=';
    }
    encoded[out] = 0;
    int n = snprintf(
        xml, sizeof xml,
        "<Invoice><Note>%s</Note><cac:AdditionalDocumentReference><cbc:ID>PIH</cbc:ID>"
        "<cac:Attachment><cbc:EmbeddedDocumentBinaryObject mimeCode=\"text/plain\">%s"
        "</cbc:EmbeddedDocumentBinaryObject></cac:Attachment></cac:AdditionalDocumentReference>"
        "<cac:AdditionalDocumentReference><cbc:ID>QR</cbc:ID><cac:Attachment>"
        "<cbc:EmbeddedDocumentBinaryObject mimeCode=\"text/plain\">AQFB"
        "</cbc:EmbeddedDocumentBinaryObject></cac:Attachment></cac:AdditionalDocumentReference></"
        "Invoice>\n",
        note, encoded);
    if (n < 0 || (size_t)n >= sizeof xml)
        return 0;
    if (!hash_sha256(xml, strlen(xml), hash))
        return 0;
    snprintf(payload, sizeof payload, "xml:%s;pih:%s", hash, previous);
    if (!audit_append(s, company, ref, "ZATCA_EXPORT", payload))
        return 0;
    int64_t event_id = sqlite3_last_insert_rowid(s->db);
    sqlite3_stmt *p = NULL;
    int ok =
        sqlite3_prepare_v2(
            s->db,
            "INSERT INTO invoice_exports(company,ref,xml,qr,xml_hash,previous_xml_hash,event_id)"
            " VALUES(?,?,?,'AQFB',?,?,?)",
            -1, &p, NULL) == SQLITE_OK &&
        sqlite3_bind_text(p, 1, company, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
        sqlite3_bind_text(p, 2, ref, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
        sqlite3_bind_text(p, 3, xml, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
        sqlite3_bind_text(p, 4, hash, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
        sqlite3_bind_text(p, 5, previous, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
        sqlite3_bind_int64(p, 6, event_id) == SQLITE_OK && sqlite3_step(p) == SQLITE_DONE;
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

    char h1[65], h2[65], h3[65];
    CHECK(sql(&s, "BEGIN IMMEDIATE"));
    CHECK(add_export(&s, "A", "I1", "first", zeros, h1));
    CHECK(add_export(&s, "A", "I2", "second", h1, h2));
    CHECK(add_export(&s, "B", "I1", "other company", zeros, h3));
    CHECK(sql(&s, "COMMIT"));
    CHECK(audit_verify(&s, &bad));
    CHECK(sqlite3_exec(s.db, "UPDATE invoice_exports SET xml='x'", NULL, NULL, NULL) != SQLITE_OK);
    CHECK(sqlite3_exec(s.db, "DELETE FROM invoice_exports", NULL, NULL, NULL) != SQLITE_OK);
    CHECK(sql(&s, "BEGIN IMMEDIATE;DROP TRIGGER invoice_exports_update;"
                  "UPDATE invoice_exports SET xml=replace(xml,'first','firsx') WHERE company='A' "
                  "AND ref='I1'"));
    CHECK(!audit_verify(&s, &bad) && bad > 0 && !strcmp(s.error, "AUDIT_EXPORT_CHAIN"));
    CHECK(sql(&s, "ROLLBACK") && audit_verify(&s, &bad));
    CHECK(sql(&s, "BEGIN IMMEDIATE;DROP TRIGGER invoice_exports_update;"
                  "UPDATE invoice_exports SET qr='AQFC' WHERE company='A' AND ref='I1'"));
    CHECK(!audit_verify(&s, &bad) && bad > 0 && !strcmp(s.error, "AUDIT_EXPORT_CHAIN"));
    CHECK(sql(&s, "ROLLBACK") && audit_verify(&s, &bad));
    CHECK(sql(&s, "BEGIN IMMEDIATE;DROP TRIGGER invoice_exports_update;"
                  "UPDATE invoice_exports SET previous_xml_hash=CASE substr(previous_xml_hash,1,1) "
                  "WHEN '0' THEN '1' ELSE '0' END || substr(previous_xml_hash,2) "
                  "WHERE company='A' AND ref='I2'"));
    CHECK(!audit_verify(&s, &bad) && bad > 0);
    CHECK(sql(&s, "ROLLBACK") && audit_verify(&s, &bad));
    CHECK(sql(&s, "BEGIN IMMEDIATE"));
    CHECK(audit_append(&s, "A", "orphan", "ZATCA_EXPORT", "no export row"));
    CHECK(!audit_verify(&s, &bad) && !strcmp(s.error, "AUDIT_EXPORT_ORPHAN"));
    CHECK(sql(&s, "ROLLBACK") && audit_verify(&s, &bad));
    CHECK(sql(&s, "BEGIN IMMEDIATE;DROP TRIGGER invoice_exports_delete;"
                  "DELETE FROM invoice_exports WHERE company='B' AND ref='I1'"));
    CHECK(!audit_verify(&s, &bad) && !strcmp(s.error, "AUDIT_EXPORT_ORPHAN"));
    CHECK(sql(&s, "ROLLBACK") && audit_verify(&s, &bad));
    CHECK(sqlite3_close(s.db) == SQLITE_OK);
    printf("hash_chain_test assertions=%d; SHA-256 vectors, migration, append-only guards, "
           "metadata tamper, XML chain passed\n",
           checks);
    return 0;
}
