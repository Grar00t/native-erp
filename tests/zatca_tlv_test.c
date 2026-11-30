#include "zatca.h"
#include "purchase.h"
#include "tax.h"
#include "audit.h"
#include "recovery.h"
#include "hash.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x)                                                                                   \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(x)) {                                                                                \
            fprintf(stderr, "zatca check %d line %d: %s (%s)\n", checks, __LINE__, #x, s.error);   \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
static int64_t scalar(sqlite3 *db, const char *q) {
    sqlite3_stmt *p = NULL;
    int64_t n = -1;
    if (sqlite3_prepare_v2(db, q, -1, &p, NULL) == SQLITE_OK && sqlite3_step(p) == SQLITE_ROW)
        n = sqlite3_column_int64(p, 0);
    sqlite3_finalize(p);
    return n;
}
static int save(const char *dir, const char *name, const ExportReceipt *r) {
    char path[2048];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    return export_write(path, r);
}
int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    Store s = {0};
    int checks = 0;
    int64_t tax = 0;
    char path[2048];
    snprintf(path, sizeof path, "%s/tax.db", argv[1]);
    CHECK(store_open(&s, path));
    CHECK(tax_line(10, "standard", &tax) && tax == 2);
    CHECK(tax_line(20, "standard", &tax) && tax == 3);
    CHECK(tax_line(3, "standard", &tax) && tax == 0);
    CHECK(tax_line(INT64_MAX, "standard", &tax) && tax == INT64_C(1383505805528216371));
    CHECK(tax_line(100, "zero", &tax) && tax == 0);
    CHECK(tax_line(100, "exempt", &tax) && tax == 0);
    CHECK(!tax_line(-1, "standard", &tax));
    CHECK(!tax_line(100, "unknown", &tax));
    CHECK(store_write(&s, COMPANY, "TAX-TEST", "Tax test fixture", "", "", ""));
    PurchaseLine lines[] = {{1, "A", "سطر & <واحد>", 2, 10, "standard"},
                            {2, "B", "Second line", 2, 10, "standard"},
                            {3, "C", "Zero rated", 2, 300, "zero"},
                            {4, "D", "Exempt", 2, 700, "exempt"}};
    PurchaseDocumentLine receive[] = {{1, 1, 2, 0}, {2, 2, 2, 0}, {3, 3, 2, 0}, {4, 4, 2, 0}};
    PurchaseDocumentLine invoice[] = {{1, 1, 1, 10}, {2, 2, 1, 10}, {3, 3, 1, 300}, {4, 4, 1, 700}};
    CHECK(purchase_order(&s, "TAX-TEST", "PO", "Tax order", "2026-11-30", lines, 4));
    CHECK(purchase_receive(&s, "TAX-TEST", "GR", "PO", "2026-11-30", receive, 4));
    CHECK(purchase_invoice(&s, "TAX-TEST", "I1", "PO", "2026-11-30", invoice, 4));
    CHECK(scalar(s.db, "SELECT sum(tax_halalas) FROM invoice_lines WHERE invoice='I1'") == 4);
    ZatcaParty seller = {"شركة الاختبار & <ألف>", "300000000000003"},
               buyer = {"Buyer \"B\"", "310000000000003"};
    ZatcaExport first = {0}, second = {0}, again = {0};
    CHECK(zatca_export_invoice(&s, "TAX-TEST", "I1", &seller, &buyer, "2026-11-30T12:34:56+03:00",
                               &first));
    CHECK(!strcmp(first.stamp_status, "UNVERIFIED") &&
          !strcmp(first.clearance_status, "UNVERIFIED"));
    CHECK(!strcmp(first.previous_xml_hash,
                  "0000000000000000000000000000000000000000000000000000000000000000"));
    CHECK(strstr(first.xml.data, "شركة الاختبار &amp; &lt;ألف&gt;") &&
          strstr(first.xml.data, "<cbc:TaxAmount currencyID=\"SAR\">0.04</cbc:TaxAmount>"));
    CHECK(
        strstr(first.xml.data, "<cbc:PayableAmount currencyID=\"SAR\">10.24</cbc:PayableAmount>"));
    char fields[5][256];
    size_t lengths[5];
    CHECK(zatca_tlv_decode(first.qr_base64, fields, lengths));
    CHECK(!strcmp(fields[0], seller.name) && lengths[0] == strlen(seller.name));
    CHECK(!strcmp(fields[1], seller.tin));
    CHECK(!strcmp(fields[2], "2026-11-30T12:34:56+03:00"));
    CHECK(!strcmp(fields[3], "10.24") && !strcmp(fields[4], "0.04"));
    CHECK(!zatca_tlv_decode("AQFB", fields, lengths));
    CHECK(!zatca_tlv_decode("!!!!", fields, lengths));
    char longname[257];
    memset(longname, 'a', 256);
    longname[256] = 0;
    CHECK(zatca_tlv_encode(longname, seller.tin, "2026-11-30T00:00:00Z", 10, 1) == NULL);
    CHECK(zatca_tlv_encode("A", seller.tin, "2026-02-30T00:00:00Z", 10, 1) == NULL);
    CHECK(zatca_tlv_encode("A", "bad", "2026-11-30T00:00:00Z", 10, 1) == NULL);
    CHECK(save(argv[1], "invoice-1.xml", &first.xml));
    CHECK(!save(argv[1], "invoice-1.xml", &first.xml));
    CHECK(purchase_invoice(&s, "TAX-TEST", "I2", "PO", "2026-11-30", invoice, 4));
    CHECK(zatca_export_invoice(&s, "TAX-TEST", "I2", &seller, &buyer, "2026-11-30T12:34:57+03:00",
                               &second));
    CHECK(!strcmp(second.previous_xml_hash, first.xml.sha256));
    CHECK(save(argv[1], "invoice-2.xml", &second.xml));
    int64_t events = scalar(s.db, "SELECT count(*) FROM event");
    CHECK(zatca_export_invoice(&s, "TAX-TEST", "I1", &seller, &buyer, "2026-11-30T12:34:56+03:00",
                               &again));
    CHECK(again.xml.length == first.xml.length &&
          !memcmp(again.xml.data, first.xml.data, first.xml.length));
    CHECK(scalar(s.db, "SELECT count(*) FROM event") == events);
    ZatcaExport rejected = {0};
    CHECK(!zatca_export_invoice(&s, "TAX-TEST", "I1", &seller, &buyer, "2026-11-30T12:34:59+03:00",
                                &rejected));
    CHECK(!strcmp(s.error, "EXPORTED_INPUT_MISMATCH") && !rejected.xml.data);
    ExportReceipt csv = {0}, json = {0};
    CHECK(!tax_summary(&s, "TAX-TEST", &csv, &csv));
    CHECK(tax_summary(&s, "TAX-TEST", &csv, &json));
    CHECK(strstr(json.data, "\"net_halalas\":\"2040\"") &&
          strstr(json.data, "\"tax_halalas\":\"8\""));
    CHECK(save(argv[1], "tax-summary.csv", &csv));
    CHECK(save(argv[1], "tax-summary.json", &json));
    char digest[65];
    CHECK(hash_sha256(first.xml.data, first.xml.length, digest) &&
          !strcmp(digest, first.xml.sha256));
    int64_t bad = 0;
    CHECK(audit_verify(&s, &bad));
    CHECK(recovery_verify(path, NULL) == REC_OK);
    CHECK(sqlite3_exec(s.db,
                       "BEGIN IMMEDIATE;DROP TRIGGER invoice_exports_update;UPDATE invoice_exports "
                       "SET xml=replace(xml,'Second line','Xecond line') WHERE ref='I1'",
                       NULL, NULL, NULL) == SQLITE_OK);
    CHECK(!audit_verify(&s, &bad));
    CHECK(sqlite3_exec(s.db, "ROLLBACK", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(audit_verify(&s, &bad));
    export_free(&csv);
    export_free(&json);
    zatca_export_free(&first);
    zatca_export_free(&second);
    zatca_export_free(&again);
    store_close(&s);
    printf("PASS %d ZATCA subset checks: line rounding, TLV, XML bytes, PIH, idempotence, tamper\n",
           checks);
    return 0;
}
