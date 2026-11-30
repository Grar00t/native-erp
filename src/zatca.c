#include "zatca.h"
#include "accounts.h"
#include "audit.h"
#include "hash.h"
#include "tax.h"
#include "textbuf.h"
#include <inttypes.h>
#include <limits.h>

static int fail(Store *s, const char *why) {
    snprintf(s->error, sizeof s->error, "%s", why);
    return 0;
}
static int sql(Store *s, const char *q) {
    return sqlite3_exec(s->db, q, NULL, NULL, NULL) == SQLITE_OK || fail(s, sqlite3_errmsg(s->db));
}
static int bind(sqlite3_stmt *p, int i, const char *s) {
    return sqlite3_bind_text(p, i, s, -1, SQLITE_TRANSIENT) == SQLITE_OK;
}
static char *copy_text(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p)
        memcpy(p, s, n);
    return p;
}
static int tin(const char *s) {
    if (!s || strlen(s) != 15 || s[0] != '3' || s[14] != '3')
        return 0;
    for (size_t i = 0; i < 15; ++i)
        if (s[i] < '0' || s[i] > '9')
            return 0;
    return 1;
}
static int timestamp(const char *s) {
    if (!s)
        return 0;
    size_t n = strlen(s);
    if (n != 20 && n != 25)
        return 0;
    char date[11];
    memcpy(date, s, 10);
    date[10] = 0;
    if (!accounts_valid_date(date) || s[10] != 'T' || s[13] != ':' || s[16] != ':')
        return 0;
    const int digits[] = {11, 12, 14, 15, 17, 18};
    for (size_t i = 0; i < sizeof digits / sizeof *digits; ++i)
        if (s[digits[i]] < '0' || s[digits[i]] > '9')
            return 0;
    int h = (s[11] - '0') * 10 + s[12] - '0', m = (s[14] - '0') * 10 + s[15] - '0',
        sec = (s[17] - '0') * 10 + s[18] - '0';
    if (h > 23 || m > 59 || sec > 59)
        return 0;
    if (n == 20)
        return s[19] == 'Z';
    if ((s[19] != '+' && s[19] != '-') || s[22] != ':')
        return 0;
    for (int i = 20; i < 25; ++i)
        if (i != 22 && (s[i] < '0' || s[i] > '9'))
            return 0;
    h = (s[20] - '0') * 10 + s[21] - '0';
    m = (s[23] - '0') * 10 + s[24] - '0';
    return h <= 14 && m <= 59 && (h < 14 || m == 0);
}
static void money(char out[32], int64_t n) {
    snprintf(out, 32, "%" PRId64 ".%02d", n / 100, (int)(n % 100));
}
static char *base64(const unsigned char *p, size_t n) {
    static const char a[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (n > (SIZE_MAX - 1) / 4 * 3 - 2)
        return NULL;
    size_t cap = ((n + 2) / 3) * 4;
    char *out = malloc(cap + 1);
    if (!out)
        return NULL;
    size_t j = 0;
    for (size_t i = 0; i < n; i += 3) {
        unsigned x = (unsigned)p[i] << 16;
        size_t left = n - i;
        if (left > 1)
            x |= (unsigned)p[i + 1] << 8;
        if (left > 2)
            x |= p[i + 2];
        out[j++] = a[x >> 18];
        out[j++] = a[(x >> 12) & 63];
        out[j++] = left > 1 ? a[(x >> 6) & 63] : '=';
        out[j++] = left > 2 ? a[x & 63] : '=';
    }
    out[j] = 0;
    return out;
}
static int b64v(unsigned char c) {
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 26;
    if (c >= '0' && c <= '9')
        return c - '0' + 52;
    return c == '+' ? 62 : c == '/' ? 63 : -1;
}
static unsigned char *unbase64(const char *s, size_t *length) {
    if (!s)
        return NULL;
    size_t n = strlen(s);
    if (!n || n % 4 || n > 4096)
        return NULL;
    unsigned char *out = malloc(n / 4 * 3);
    if (!out)
        return NULL;
    size_t j = 0;
    for (size_t i = 0; i < n; i += 4) {
        int a = b64v((unsigned char)s[i]), b = b64v((unsigned char)s[i + 1]);
        int c = s[i + 2] == '=' ? -2 : b64v((unsigned char)s[i + 2]),
            d = s[i + 3] == '=' ? -2 : b64v((unsigned char)s[i + 3]);
        if (a < 0 || b < 0 || c == -1 || d == -1 || (c == -2 && d != -2) ||
            ((c == -2 || d == -2) && i + 4 != n) || (c == -2 && (b & 15)) ||
            (d == -2 && c >= 0 && (c & 3))) {
            free(out);
            return NULL;
        }
        unsigned x = (unsigned)a << 18 | (unsigned)b << 12 | (c >= 0 ? (unsigned)c << 6 : 0) |
                     (d >= 0 ? (unsigned)d : 0);
        out[j++] = (unsigned char)(x >> 16);
        if (c >= 0)
            out[j++] = (unsigned char)(x >> 8);
        if (d >= 0)
            out[j++] = (unsigned char)x;
    }
    *length = j;
    return out;
}
char *zatca_tlv_encode(const char *seller, const char *vat, const char *stamp, int64_t total,
                       int64_t tax) {
    if (!seller || !*seller || !tb_xml_valid(seller) || !tin(vat) || !timestamp(stamp) ||
        total < 0 || tax < 0 || tax > total)
        return NULL;
    char gross[32], v[32];
    money(gross, total);
    money(v, tax);
    const char *fields[] = {seller, vat, stamp, gross, v};
    unsigned char bytes[5 * 257];
    size_t n = 0;
    for (size_t i = 0; i < 5; ++i) {
        size_t len = strlen(fields[i]);
        if (!len || len > 255)
            return NULL;
        bytes[n++] = (unsigned char)(i + 1);
        bytes[n++] = (unsigned char)len;
        memcpy(bytes + n, fields[i], len);
        n += len;
    }
    return base64(bytes, n);
}
int zatca_tlv_decode(const char *encoded, char fields[5][256], size_t lengths[5]) {
    if (!fields || !lengths)
        return 0;
    size_t n = 0;
    unsigned char *b = unbase64(encoded, &n);
    if (!b)
        return 0;
    size_t offset = 0;
    int ok = 1;
    for (size_t i = 0; i < 5; ++i) {
        if (n - offset < 2 || b[offset++] != i + 1) {
            ok = 0;
            break;
        }
        size_t len = b[offset++];
        if (!len || len > n - offset || memchr(b + offset, 0, len)) {
            ok = 0;
            break;
        }
        memcpy(fields[i], b + offset, len);
        fields[i][len] = 0;
        lengths[i] = len;
        offset += len;
        if (!tb_xml_valid(fields[i])) {
            ok = 0;
            break;
        }
    }
    ok = ok && offset == n;
    free(b);
    return ok;
}
const char *zatca_stamp_status(void) {
    return "UNVERIFIED";
}
const char *zatca_clearance_status(void) {
    return "UNVERIFIED";
}
void zatca_export_free(ZatcaExport *out) {
    if (!out)
        return;
    export_free(&out->xml);
    free(out->qr_base64);
    memset(out, 0, sizeof *out);
}
static void element(TextBuffer *b, const char *tag, const char *text) {
    tb_printf(b, "<%s>", tag);
    tb_xml(b, text);
    tb_printf(b, "</%s>", tag);
}
static void amount(TextBuffer *b, const char *tag, int64_t n) {
    char s[32];
    money(s, n);
    tb_printf(b, "<%s currencyID=\"SAR\">%s</%s>", tag, s, tag);
}
static void party(TextBuffer *b, const char *tag, const ZatcaParty *p) {
    tb_printf(b, "<cac:%s><cac:Party><cac:PartyTaxScheme>", tag);
    element(b, "cbc:CompanyID", p->tin);
    tb_put(b, "<cac:TaxScheme><cbc:ID>VAT</cbc:ID></cac:TaxScheme></"
              "cac:PartyTaxScheme><cac:PartyLegalEntity>");
    element(b, "cbc:RegistrationName", p->name);
    tb_printf(b, "</cac:PartyLegalEntity></cac:Party></cac:%s>", tag);
}
static int same_request(const char *xml, const ZatcaParty *seller, const ZatcaParty *buyer,
                        const char *stamp) {
    TextBuffer a = {0}, b = {0}, t = {0};
    party(&a, "AccountingSupplierParty", seller);
    party(&b, "AccountingCustomerParty", buyer);
    char day[11];
    memcpy(day, stamp, 10);
    day[10] = 0;
    element(&t, "cbc:IssueDate", day);
    element(&t, "cbc:IssueTime", stamp + 11);
    int ok = !a.failed && !b.failed && !t.failed && strstr(xml, a.data) && strstr(xml, b.data) &&
             strstr(xml, t.data);
    free(a.data);
    free(b.data);
    free(t.data);
    return ok;
}
static int load_prior(Store *s, const char *company, char hex[65]) {
    memset(hex, '0', 64);
    hex[64] = 0;
    sqlite3_stmt *p = NULL;
    int ok =
        sqlite3_prepare_v2(
            s->db,
            "SELECT xml_hash FROM invoice_exports WHERE company=? ORDER BY event_id DESC LIMIT 1",
            -1, &p, NULL) == SQLITE_OK &&
        bind(p, 1, company);
    int rc = ok ? sqlite3_step(p) : SQLITE_ERROR;
    if (rc == SQLITE_ROW) {
        const char *h = (const char *)sqlite3_column_text(p, 0);
        if (!h || strlen(h) != 64)
            ok = fail(s, "PIH_DATA");
        else
            memcpy(hex, h, 65);
    } else if (rc != SQLITE_DONE)
        ok = fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    return ok;
}
static int hexbyte(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}
int zatca_export_invoice(Store *s, const char *company, const char *ref, const ZatcaParty *seller,
                         const ZatcaParty *buyer, const char *stamp, ZatcaExport *out) {
    if (!s || !s->db || !out)
        return 0;
    memset(out, 0, sizeof *out);
    if (!company || !*company || !ref || !*ref || !seller || !buyer || !seller->name ||
        !*seller->name || !buyer->name || !*buyer->name || !tin(seller->tin) || !tin(buyer->tin) ||
        !timestamp(stamp) || !tb_xml_valid(company) || !tb_xml_valid(ref) ||
        !tb_xml_valid(seller->name) || !tb_xml_valid(buyer->name))
        return fail(s, "INVALID_ZATCA_FIELD");
    if (!sql(s, "BEGIN IMMEDIATE"))
        return 0;
    int64_t bad = 0;
    int ok = audit_verify(s, &bad);
    sqlite3_stmt *p = NULL;
    /* A stored export is immutable. Re-export returns the same bytes without advancing PIH. */
    if (ok)
        ok = sqlite3_prepare_v2(
                 s->db,
                 "SELECT xml,qr,previous_xml_hash FROM invoice_exports WHERE company=? AND ref=?",
                 -1, &p, NULL) == SQLITE_OK &&
             bind(p, 1, company) && bind(p, 2, ref);
    int rc = ok ? sqlite3_step(p) : SQLITE_ERROR;
    if (ok && rc == SQLITE_ROW) {
        const char *x = (const char *)sqlite3_column_text(p, 0);
        const char *q = (const char *)sqlite3_column_text(p, 1);
        const char *h = (const char *)sqlite3_column_text(p, 2);
        size_t n = (size_t)sqlite3_column_bytes(p, 0), qn = (size_t)sqlite3_column_bytes(p, 1);
        ok = x && q && h && n > 0 && qn > 0 && !memchr(x, 0, n) && !memchr(q, 0, qn) &&
             sqlite3_column_bytes(p, 2) == 64 && strlen(h) == 64;
        if (!ok)
            fail(s, "EXPORTED_DATA");
        if (ok && !same_request(x, seller, buyer, stamp))
            ok = fail(s, "EXPORTED_INPUT_MISMATCH");
        if (ok) {
            char *owned = malloc(n + 1);
            if (!owned)
                ok = fail(s, "OUT_OF_MEMORY");
            else {
                memcpy(owned, x, n);
                owned[n] = 0;
                ok = export_finish(owned, n, &out->xml);
            }
        }
        if (ok) {
            out->qr_base64 = copy_text(q);
            memcpy(out->previous_xml_hash, h, 65);
            if (!out->qr_base64)
                ok = fail(s, "OUT_OF_MEMORY");
        }
        sqlite3_finalize(p);
        if (ok)
            ok = sql(s, "COMMIT");
        if (!ok) {
            sqlite3_exec(s->db, "ROLLBACK", NULL, NULL, NULL);
            zatca_export_free(out);
        } else {
            out->stamp_status = zatca_stamp_status();
            out->clearance_status = zatca_clearance_status();
        }
        return ok;
    }
    if (ok && rc != SQLITE_DONE)
        ok = fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    p = NULL;
    if (ok)
        ok = load_prior(s, company, out->previous_xml_hash);
    if (ok)
        ok = sqlite3_prepare_v2(
                 s->db,
                 "SELECT "
                 "line_no,description,qty,unit_price_halalas,tax_code,net_halalas,tax_halalas FROM "
                 "invoice_lines WHERE company=? AND invoice=? ORDER BY line_no",
                 -1, &p, NULL) == SQLITE_OK &&
             bind(p, 1, company) && bind(p, 2, ref);
    TextBuffer lines = {0};
    int64_t net = 0, tax = 0, net_cat[3] = {0}, tax_cat[3] = {0};
    int count = 0;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        int64_t number = sqlite3_column_int64(p, 0), qty = sqlite3_column_int64(p, 2),
                price = sqlite3_column_int64(p, 3), n = sqlite3_column_int64(p, 5),
                t = sqlite3_column_int64(p, 6), expected = 0;
        const char *description = (const char *)sqlite3_column_text(p, 1),
                   *code = (const char *)sqlite3_column_text(p, 4);
        int k = code && !strcmp(code, "standard") ? 0
                : code && !strcmp(code, "zero")   ? 1
                : code && !strcmp(code, "exempt") ? 2
                                                  : -1;
        if (k < 0 || !description || !tb_xml_valid(description) || qty <= 0 || price < 0 ||
            number <= 0 || sqlite3_column_type(p, 2) != SQLITE_INTEGER ||
            sqlite3_column_type(p, 3) != SQLITE_INTEGER ||
            sqlite3_column_type(p, 5) != SQLITE_INTEGER ||
            sqlite3_column_type(p, 6) != SQLITE_INTEGER || (price && qty > INT64_MAX / price) ||
            n != qty * price || !tax_line(n, code, &expected) || t != expected ||
            n > INT64_MAX - net || t > INT64_MAX - tax) {
            ok = fail(s, "ZATCA_LINE_DATA");
            break;
        }
        net += n;
        tax += t;
        net_cat[k] += n;
        tax_cat[k] += t;
        ++count;
        tb_printf(&lines,
                  "<cac:InvoiceLine><cbc:ID>%" PRId64
                  "</cbc:ID><cbc:InvoicedQuantity unitCode=\"PCE\">%" PRId64
                  "</cbc:InvoicedQuantity>",
                  number, qty);
        amount(&lines, "cbc:LineExtensionAmount", n);
        tb_put(&lines, "<cac:TaxTotal>");
        amount(&lines, "cbc:TaxAmount", t);
        tb_put(&lines, "</cac:TaxTotal><cac:Item>");
        element(&lines, "cbc:Name", description);
        tb_printf(&lines,
                  "<cac:ClassifiedTaxCategory><cbc:ID>%s</cbc:ID><cbc:Percent>%s</"
                  "cbc:Percent><cac:TaxScheme><cbc:ID>VAT</cbc:ID></cac:TaxScheme></"
                  "cac:ClassifiedTaxCategory></cac:Item><cac:Price>",
                  k == 0   ? "S"
                  : k == 1 ? "Z"
                           : "E",
                  k == 0 ? "15" : "0");
        amount(&lines, "cbc:PriceAmount", price);
        tb_put(&lines, "</cac:Price></cac:InvoiceLine>\n");
    }
    if (ok && rc != SQLITE_DONE)
        ok = fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    p = NULL;
    if (ok && (!count || lines.failed || tax > INT64_MAX - net))
        ok = fail(s, !count ? "INVOICE_NOT_FOUND" : "ZATCA_TOTAL_OVERFLOW");
    char *pih = NULL;
    TextBuffer xml = {0};
    if (ok) {
        unsigned char raw[32];
        for (size_t i = 0; i < 32; ++i) {
            int a = hexbyte(out->previous_xml_hash[2 * i]),
                b = hexbyte(out->previous_xml_hash[2 * i + 1]);
            if (a < 0 || b < 0) {
                ok = fail(s, "PIH_DATA");
                break;
            }
            raw[i] = (unsigned char)((a << 4) | b);
        }
        if (ok)
            pih = base64(raw, 32);
        out->qr_base64 = zatca_tlv_encode(seller->name, seller->tin, stamp, net + tax, tax);
        if (!pih || !out->qr_base64)
            ok = fail(s, "TLV_FIELD_LENGTH_OR_MEMORY");
    }
    if (ok) {
        tb_put(&xml,
               "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Invoice "
               "xmlns=\"urn:oasis:names:specification:ubl:schema:xsd:Invoice-2\" "
               "xmlns:cbc=\"urn:oasis:names:specification:ubl:schema:xsd:CommonBasicComponents-2\" "
               "xmlns:cac=\"urn:oasis:names:specification:ubl:schema:xsd:CommonAggregateComponents-"
               "2\" "
               "xmlns:ext=\"urn:oasis:names:specification:ubl:schema:xsd:CommonExtensionComponents-"
               "2\" xmlns:nerp=\"urn:native-erp:zatca:offline-readiness:1\">\n");
        /* Explicit local extension: no fake ds:Signature or CSID is emitted. */
        tb_put(
            &xml,
            "<ext:UBLExtensions><ext:UBLExtension><ext:ExtensionURI>urn:native-erp:zatca:offline-"
            "readiness:1</"
            "ext:ExtensionURI><ext:ExtensionContent><nerp:Readiness><nerp:Stamp>UNVERIFIED</"
            "nerp:Stamp><nerp:Clearance>UNVERIFIED</nerp:Clearance></nerp:Readiness></"
            "ext:ExtensionContent></ext:UBLExtension></ext:UBLExtensions>\n<cbc:UBLVersionID>2.1</"
            "cbc:UBLVersionID><cbc:ProfileID>reporting:1.0</cbc:ProfileID>");
        element(&xml, "cbc:ID", ref);
        char day[11], clock[16];
        memcpy(day, stamp, 10);
        day[10] = 0;
        snprintf(clock, sizeof clock, "%s", stamp + 11);
        element(&xml, "cbc:IssueDate", day);
        element(&xml, "cbc:IssueTime", clock);
        tb_put(&xml,
               "<cbc:InvoiceTypeCode "
               "name=\"0100000\">388</cbc:InvoiceTypeCode><cbc:DocumentCurrencyCode>SAR</"
               "cbc:DocumentCurrencyCode><cbc:TaxCurrencyCode>SAR</"
               "cbc:TaxCurrencyCode>\n<cac:AdditionalDocumentReference><cbc:ID>PIH</"
               "cbc:ID><cac:Attachment><cbc:EmbeddedDocumentBinaryObject mimeCode=\"text/plain\">");
        tb_put(&xml, pih);
        tb_put(&xml,
               "</cbc:EmbeddedDocumentBinaryObject></cac:Attachment></"
               "cac:AdditionalDocumentReference><cac:AdditionalDocumentReference><cbc:ID>QR</"
               "cbc:ID><cac:Attachment><cbc:EmbeddedDocumentBinaryObject mimeCode=\"text/plain\">");
        tb_put(&xml, out->qr_base64);
        tb_put(&xml, "</cbc:EmbeddedDocumentBinaryObject></cac:Attachment></"
                     "cac:AdditionalDocumentReference>\n");
        party(&xml, "AccountingSupplierParty", seller);
        party(&xml, "AccountingCustomerParty", buyer);
        tb_put(&xml, "\n<cac:TaxTotal>");
        amount(&xml, "cbc:TaxAmount", tax);
        for (int i = 0; i < 3; ++i)
            if (net_cat[i] || tax_cat[i]) {
                tb_put(&xml, "<cac:TaxSubtotal>");
                amount(&xml, "cbc:TaxableAmount", net_cat[i]);
                amount(&xml, "cbc:TaxAmount", tax_cat[i]);
                tb_printf(&xml,
                          "<cac:TaxCategory><cbc:ID>%s</cbc:ID><cbc:Percent>%s</"
                          "cbc:Percent><cac:TaxScheme><cbc:ID>VAT</cbc:ID></cac:TaxScheme></"
                          "cac:TaxCategory></cac:TaxSubtotal>",
                          i == 0   ? "S"
                          : i == 1 ? "Z"
                                   : "E",
                          i == 0 ? "15" : "0");
            }
        tb_put(&xml, "</cac:TaxTotal><cac:LegalMonetaryTotal>");
        amount(&xml, "cbc:LineExtensionAmount", net);
        amount(&xml, "cbc:TaxExclusiveAmount", net);
        amount(&xml, "cbc:TaxInclusiveAmount", net + tax);
        amount(&xml, "cbc:PayableAmount", net + tax);
        tb_put(&xml, "</cac:LegalMonetaryTotal>\n");
        tb_bytes(&xml, lines.data, lines.len);
        tb_put(&xml, "</Invoice>\n");
        if (xml.failed)
            ok = fail(s, "XML_ENCODING_OR_MEMORY");
        else {
            ok = export_finish(xml.data, xml.len, &out->xml);
            xml.data = NULL;
        }
    }
    free(lines.data);
    free(xml.data);
    free(pih);
    if (ok) {
        char payload[140];
        snprintf(payload, sizeof payload, "xml:%s;pih:%s", out->xml.sha256, out->previous_xml_hash);
        ok = audit_append(s, company, ref, "ZATCA_EXPORT", payload);
    }
    if (ok) {
        sqlite3_int64 id = sqlite3_last_insert_rowid(s->db);
        ok = sqlite3_prepare_v2(s->db,
                                "INSERT INTO "
                                "invoice_exports(company,ref,xml,qr,xml_hash,previous_xml_hash,"
                                "event_id) VALUES(?,?,?,?,?,?,?)",
                                -1, &p, NULL) == SQLITE_OK &&
             bind(p, 1, company) && bind(p, 2, ref) && bind(p, 3, out->xml.data) &&
             bind(p, 4, out->qr_base64) && bind(p, 5, out->xml.sha256) &&
             bind(p, 6, out->previous_xml_hash) && sqlite3_bind_int64(p, 7, id) == SQLITE_OK &&
             sqlite3_step(p) == SQLITE_DONE;
        if (!ok)
            fail(s, sqlite3_errmsg(s->db));
        sqlite3_finalize(p);
    }
    if (ok)
        ok = sql(s, "COMMIT");
    if (!ok) {
        sql(s, "ROLLBACK");
        zatca_export_free(out);
    } else {
        out->stamp_status = zatca_stamp_status();
        out->clearance_status = zatca_clearance_status();
    }
    return ok;
}
