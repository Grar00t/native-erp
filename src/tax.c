#include "tax.h"
#include "textbuf.h"
#include <inttypes.h>
#include <limits.h>

int tax_line(int64_t net, const char *code, int64_t *out) {
    if (net < 0 || !code || !out)
        return 0;
    if (!strcmp(code, "standard")) {
        *out = (net / 100) * 15 + ((net % 100) * 15 + 50) / 100;
        return 1;
    }
    if (!strcmp(code, "zero") || !strcmp(code, "exempt")) {
        *out = 0;
        return 1;
    }
    return 0;
}
static int fail(Store *s, const char *why) {
    snprintf(s->error, sizeof s->error, "%s", why);
    return 0;
}
int tax_summary(Store *s, const char *company, ExportReceipt *csv, ExportReceipt *json) {
    if (!s || !s->db || !company || !csv || !json || csv == json)
        return 0;
    if (!tb_xml_valid(company))
        return fail(s, "INVALID_COMPANY_TEXT");
    memset(csv, 0, sizeof *csv);
    memset(json, 0, sizeof *json);
    if (sqlite3_exec(s->db, "BEGIN", NULL, NULL, NULL) != SQLITE_OK)
        return fail(s, sqlite3_errmsg(s->db));
    sqlite3_stmt *p = NULL;
    int ok = sqlite3_prepare_v2(s->db, "SELECT code FROM company WHERE code=?", -1, &p, NULL) ==
             SQLITE_OK;
    if (ok)
        ok = sqlite3_bind_text(p, 1, company, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_step(p) == SQLITE_ROW;
    sqlite3_finalize(p);
    p = NULL;
    if (!ok)
        fail(s, "COMPANY_NOT_FOUND");
    if (ok)
        ok = sqlite3_prepare_v2(s->db,
                                "SELECT tax_code,net_halalas,tax_halalas FROM invoice_lines WHERE "
                                "company=? ORDER BY invoice,line_no",
                                -1, &p, NULL) == SQLITE_OK &&
             sqlite3_bind_text(p, 1, company, -1, SQLITE_TRANSIENT) == SQLITE_OK;
    int64_t net[3] = {0}, vat[3] = {0}, counts[3] = {0};
    const char *codes[] = {"standard", "zero", "exempt"};
    int rc = SQLITE_DONE;
    while (ok && (rc = sqlite3_step(p)) == SQLITE_ROW) {
        const char *code = (const char *)sqlite3_column_text(p, 0);
        int k = -1;
        for (int i = 0; i < 3; ++i)
            if (code && !strcmp(code, codes[i]))
                k = i;
        int64_t n = sqlite3_column_int64(p, 1), t = sqlite3_column_int64(p, 2), expected = 0;
        if (k < 0 || sqlite3_column_type(p, 1) != SQLITE_INTEGER ||
            sqlite3_column_type(p, 2) != SQLITE_INTEGER || !tax_line(n, code, &expected) ||
            t != expected || n > INT64_MAX - net[k] || t > INT64_MAX - vat[k] ||
            counts[k] == INT64_MAX) {
            ok = fail(s, "TAX_DATA_OR_OVERFLOW");
            break;
        }
        net[k] += n;
        vat[k] += t;
        ++counts[k];
    }
    if (ok && rc != SQLITE_DONE)
        ok = fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    TextBuffer c = {0}, j = {0};
    int64_t total_net = 0, total_tax = 0;
    if (ok) {
        tb_put(&c, "company,tax_code,line_count,net_halalas,tax_halalas\n");
        tb_put(&j, "{\"format\":\"native-erp.tax.v2\",\"company\":");
        tb_json(&j, company);
        tb_put(&j, ",\"categories\":[");
        for (int i = 0; i < 3; ++i) {
            if (net[i] > INT64_MAX - total_net || vat[i] > INT64_MAX - total_tax) {
                ok = fail(s, "TAX_TOTAL_OVERFLOW");
                break;
            }
            total_net += net[i];
            total_tax += vat[i];
            tb_csv(&c, company);
            tb_printf(&c, ",%s,%" PRId64 ",%" PRId64 ",%" PRId64 "\n", codes[i], counts[i], net[i],
                      vat[i]);
            tb_printf(&j,
                      "%s{\"tax_code\":\"%s\",\"line_count\":\"%" PRId64
                      "\",\"net_halalas\":\"%" PRId64 "\",\"tax_halalas\":\"%" PRId64 "\"}",
                      i ? "," : "", codes[i], counts[i], net[i], vat[i]);
        }
        tb_printf(&j,
                  "],\"net_halalas\":\"%" PRId64 "\",\"tax_halalas\":\"%" PRId64
                  "\",\"rounding\":\"sum_of_line_taxes\"}\n",
                  total_net, total_tax);
        if (c.failed || j.failed)
            ok = fail(s, "OUT_OF_MEMORY");
    }
    int ended = sqlite3_exec(s->db, "ROLLBACK", NULL, NULL, NULL) == SQLITE_OK;
    if (ok && !ended)
        ok = fail(s, sqlite3_errmsg(s->db));
    if (ok) {
        ok = export_finish(c.data, c.len, csv);
        c.data = NULL;
        if (ok) {
            ok = export_finish(j.data, j.len, json);
            j.data = NULL;
        }
    }
    free(c.data);
    free(j.data);
    if (!ok) {
        export_free(csv);
        export_free(json);
    }
    return ok;
}
