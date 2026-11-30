#include "accounts.h"
#include "audit.h"
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    char *data;
    size_t size, capacity;
    int failed;
} Buffer;
typedef struct {
    char *code, *name_ar, *name_en, *type;
    int64_t debit, credit, closing_debit, closing_credit, balance;
    int override;
} AccountBalance;
typedef struct {
    AccountBalance *rows;
    size_t count, capacity;
    int64_t debit, credit, closing_debit, closing_credit, assets, liabilities, equity, revenue,
        expense, profit;
    int unclassified;
} Balances;

static int fail(Store *s, const char *why) {
    if (s)
        snprintf(s->error, sizeof s->error, "%s", why);
    return 0;
}
static int sql(Store *s, const char *statement) {
    return sqlite3_exec(s->db, statement, NULL, NULL, NULL) == SQLITE_OK
               ? 1
               : fail(s, sqlite3_errmsg(s->db));
}
static int add(int64_t a, int64_t b, int64_t *out) {
    if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b))
        return 0;
    *out = a + b;
    return 1;
}
static int subtract(int64_t a, int64_t b, int64_t *out) {
    if ((b > 0 && a < INT64_MIN + b) || (b < 0 && a > INT64_MAX + b))
        return 0;
    *out = a - b;
    return 1;
}
static char *copy(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p)
        memcpy(p, s, n);
    return p;
}
static int text_valid(const char *text, size_t limit, int empty) {
    if (!text)
        return 0;
    size_t len = strlen(text);
    if (len > limit || (!len && !empty))
        return 0;
    const unsigned char *p = (const unsigned char *)text;
    int visible = empty;
    for (size_t i = 0; i < len;) {
        unsigned a = p[i++];
        if (a > 32)
            visible = 1;
        if (a < 128)
            continue;
        unsigned n = a < 0xc2 ? 0 : a < 0xe0 ? 1 : a < 0xf0 ? 2 : a <= 0xf4 ? 3 : 0;
        if (!n || len - i < n)
            return 0;
        unsigned b = p[i];
        if ((a == 0xe0 && b < 0xa0) || (a == 0xed && b >= 0xa0) || (a == 0xf0 && b < 0x90) ||
            (a == 0xf4 && b >= 0x90))
            return 0;
        for (unsigned j = 0; j < n; ++j)
            if ((p[i++] & 0xc0) != 0x80)
                return 0;
    }
    return visible;
}
static void bytes(Buffer *b, const char *p, size_t n) {
    if (b->failed)
        return;
    if (n >= SIZE_MAX - b->size) {
        b->failed = 1;
        return;
    }
    size_t need = b->size + n + 1;
    if (need > b->capacity) {
        size_t capacity = b->capacity ? b->capacity : 512;
        while (capacity < need && capacity <= SIZE_MAX / 2)
            capacity *= 2;
        if (capacity < need)
            capacity = need;
        char *pnew = realloc(b->data, capacity);
        if (!pnew) {
            b->failed = 1;
            return;
        }
        b->data = pnew;
        b->capacity = capacity;
    }
    memcpy(b->data + b->size, p, n);
    b->size += n;
    b->data[b->size] = 0;
}
static void literal(Buffer *b, const char *p) {
    bytes(b, p, strlen(p));
}
static void json_text(Buffer *b, const char *text) {
    static const char hex[] = "0123456789abcdef";
    literal(b, "\"");
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if (*p == '"' || *p == '\\') {
            char v[] = {'\\', (char)*p};
            bytes(b, v, 2);
        } else if (*p < 32) {
            char v[] = {'\\', 'u', '0', '0', hex[*p >> 4], hex[*p & 15]};
            bytes(b, v, 6);
        } else
            bytes(b, (const char *)p, 1);
    }
    literal(b, "\"");
}
static void integer(Buffer *b, int64_t value, int quoted) {
    char text[32];
    snprintf(text, sizeof text, "%" PRId64, value);
    if (quoted)
        json_text(b, text);
    else
        literal(b, text);
}
static void csv_text(Buffer *b, const char *text) {
    literal(b, "\"");
    for (const char *p = text; *p; ++p) {
        if (*p == '"')
            literal(b, "\"");
        bytes(b, p, 1);
    }
    literal(b, "\"");
}
static int event(Store *s, const char *company, const char *ref, const char *action, Buffer *b) {
    int ok = !b->failed ? audit_append(s, company, ref, action, b->data ? b->data : "{}")
                        : fail(s, "OUT_OF_MEMORY");
    free(b->data);
    return ok;
}
static int finish_transaction(Store *s, int ok) {
    if (ok)
        ok = sql(s, "COMMIT");
    if (!ok)
        sqlite3_exec(s->db, "ROLLBACK", NULL, NULL, NULL);
    return ok;
}
static int bind(sqlite3_stmt *p, int index, const char *text) {
    return sqlite3_bind_text(p, index, text, -1, SQLITE_TRANSIENT) == SQLITE_OK;
}
static int execute(Store *s, const char *statement, const char **texts, int count, int64_t amount,
                   int has_amount) {
    sqlite3_stmt *p = NULL;
    int ok = sqlite3_prepare_v2(s->db, statement, -1, &p, NULL) == SQLITE_OK;
    for (int i = 0; ok && i < count; ++i)
        ok = bind(p, i + 1, texts[i]);
    if (ok && has_amount)
        ok = sqlite3_bind_int64(p, count + 1, amount) == SQLITE_OK;
    if (ok)
        ok = sqlite3_step(p) == SQLITE_DONE;
    if (!ok)
        fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    return ok;
}

int accounts_valid_date(const char *d) {
    if (!d || strlen(d) != 10 || d[4] != '-' || d[7] != '-')
        return 0;
    for (int i = 0; i < 10; ++i)
        if (i != 4 && i != 7 && (d[i] < '0' || d[i] > '9'))
            return 0;
    int y = (d[0] - '0') * 1000 + (d[1] - '0') * 100 + (d[2] - '0') * 10 + d[3] - '0';
    int m = (d[5] - '0') * 10 + d[6] - '0', day = (d[8] - '0') * 10 + d[9] - '0';
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (!y || m < 1 || m > 12)
        return 0;
    int maximum = days[m - 1] + (m == 2 && y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
    return day >= 1 && day <= maximum;
}
int accounts_check_date(Store *s, const char *company, const char *date) {
    if (!s || !s->db)
        return 0;
    if (!text_valid(company, 96, 0) || !accounts_valid_date(date))
        return fail(s, "INVALID_POSTING_DATE");
    sqlite3_stmt *p = NULL;
    int ok = sqlite3_prepare_v2(
                 s->db,
                 "SELECT coalesce(t.lock_date,'') FROM company c LEFT JOIN company_settings t "
                 "ON t.company=c.code WHERE c.code=?1",
                 -1, &p, NULL) == SQLITE_OK &&
             bind(p, 1, company);
    if (ok) {
        int rc = sqlite3_step(p);
        if (rc == SQLITE_ROW) {
            const char *lock = (const char *)sqlite3_column_text(p, 0);
            if (!lock || (*lock && !accounts_valid_date(lock)))
                ok = fail(s, "INVALID_LOCK_DATE");
            else if (*lock && strcmp(date, lock) < 0)
                ok = fail(s, "PERIOD_LOCKED");
        } else
            ok = fail(s, rc == SQLITE_DONE ? "COMPANY_NOT_FOUND" : sqlite3_errmsg(s->db));
    } else
        fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    return ok;
}
int accounts_create(Store *s, const char *company, const char *code, const char *name_ar,
                    const char *name_en, const char *type) {
    if (!text_valid(company, 96, 0) || !text_valid(code, 96, 0) || !text_valid(name_ar, 512, 1) ||
        !text_valid(name_en, 512, 1) || (!*name_ar && !*name_en) || !type ||
        (strcmp(type, "asset") && strcmp(type, "liability") && strcmp(type, "equity") &&
         strcmp(type, "revenue") && strcmp(type, "expense")))
        return fail(s, "INVALID_ACCOUNT");
    if (!sql(s, "BEGIN IMMEDIATE"))
        return 0;
    const char *v[] = {company, code, name_ar, name_en, type};
    int ok =
        execute(s, "INSERT INTO accounts(company,code,name_ar,name_en,type) VALUES(?1,?2,?3,?4,?5)",
                v, 5, 0, 0);
    if (ok) {
        Buffer b = {0};
        literal(&b, "{\"code\":");
        json_text(&b, code);
        literal(&b, ",\"name_ar\":");
        json_text(&b, name_ar);
        literal(&b, ",\"name_en\":");
        json_text(&b, name_en);
        literal(&b, ",\"type\":");
        json_text(&b, type);
        literal(&b, "}");
        ok = event(s, company, code, "ACCOUNT_CREATE", &b);
    }
    return finish_transaction(s, ok);
}
int accounts_set_lock(Store *s, const char *company, const char *date) {
    if (!text_valid(company, 96, 0) || !date || (*date && !accounts_valid_date(date)))
        return fail(s, "INVALID_LOCK_DATE");
    if (!sql(s, "BEGIN IMMEDIATE"))
        return 0;
    const char *v[] = {company, date};
    int ok = execute(s,
                     "INSERT INTO company_settings(company,lock_date) VALUES(?1,?2) "
                     "ON CONFLICT(company) DO UPDATE SET lock_date=excluded.lock_date",
                     v, 2, 0, 0);
    if (ok) {
        Buffer b = {0};
        literal(&b, "{\"lock_date\":");
        json_text(&b, date);
        literal(&b, "}");
        ok = event(s, company, company, "PERIOD_LOCK", &b);
    }
    return finish_transaction(s, ok);
}
int accounts_post_in_transaction(Store *s, const char *company, const char *ref, const char *date,
                                 const char *debit, const char *credit, int64_t amount) {
    if (!s || !s->db)
        return 0;
    if (sqlite3_get_autocommit(s->db))
        return fail(s, "TRANSACTION_REQUIRED");
    if (!text_valid(company, 96, 0) || !text_valid(ref, 96, 0) || !text_valid(debit, 96, 0) ||
        !text_valid(credit, 96, 0) || !strcmp(debit, credit) || amount <= 0)
        return fail(s, "INVALID_ENTRY");
    if (!accounts_check_date(s, company, date))
        return 0;
    const char *v[] = {company, ref, debit, credit};
    if (!execute(s, "INSERT INTO journal(company,ref,debit,credit,amount) VALUES(?1,?2,?3,?4,?5)",
                 v, 4, amount, 1))
        return 0;
    if (!execute(s,
                 "INSERT INTO "
                 "journal_lines(company,ref,line_no,account_code,debit_halalas,credit_halalas) "
                 "VALUES(?1,?2,1,?3,?5,0),(?1,?2,2,?4,0,?5)",
                 v, 4, amount, 1))
        return 0;
    const char *meta[] = {company, ref, date};
    return execute(
        s,
        "INSERT INTO journal_meta(company,ref,posting_date,free_text_override) VALUES(?1,?2,?3,0)",
        meta, 3, 0, 0);
}
int accounts_post(Store *s, const char *company, const char *ref, const char *date,
                  const char *debit, const char *credit, int64_t amount) {
    if (!sql(s, "BEGIN IMMEDIATE"))
        return 0;
    int ok = accounts_post_in_transaction(s, company, ref, date, debit, credit, amount);
    if (ok) {
        Buffer b = {0};
        literal(&b, "{\"posting_date\":");
        json_text(&b, date);
        literal(&b, ",\"debit_code\":");
        json_text(&b, debit);
        literal(&b, ",\"credit_code\":");
        json_text(&b, credit);
        literal(&b, ",\"amount_halalas\":");
        integer(&b, amount, 1);
        literal(&b, "}");
        ok = event(s, company, ref, "JOURNAL", &b);
    }
    return finish_transaction(s, ok);
}
int accounts_legacy(Store *s, const char *company, const char *ref) {
    if (!s || !s->db || sqlite3_get_autocommit(s->db))
        return fail(s, "TRANSACTION_REQUIRED");
    time_t now = time(NULL);
    struct tm *utc = gmtime(&now);
    char date[11];
    if (!utc || strftime(date, sizeof date, "%Y-%m-%d", utc) != 10)
        return fail(s, "CLOCK_ERROR");
    if (!accounts_check_date(s, company, date))
        return 0;
    const char *v[] = {company, ref};
    if (!execute(
            s,
            "INSERT INTO "
            "journal_lines(company,ref,line_no,account_code,account_text,debit_halalas,credit_"
            "halalas) "
            "SELECT company,ref,1,NULL,debit,amount,0 FROM journal WHERE company=?1 AND ref=?2 "
            "UNION ALL SELECT company,ref,2,NULL,credit,0,amount FROM journal WHERE company=?1 AND "
            "ref=?2",
            v, 2, 0, 0))
        return 0;
    const char *meta[] = {company, ref, date};
    return execute(
        s,
        "INSERT INTO journal_meta(company,ref,posting_date,free_text_override) VALUES(?1,?2,?3,1)",
        meta, 3, 0, 0);
}

static void balances_free(Balances *b) {
    for (size_t i = 0; i < b->count; ++i) {
        free(b->rows[i].code);
        free(b->rows[i].name_ar);
        free(b->rows[i].name_en);
        free(b->rows[i].type);
    }
    free(b->rows);
}
static AccountBalance *balance_row(Store *s, Balances *b, const char *code, const char *ar,
                                   const char *en, const char *type) {
    for (size_t i = 0; i < b->count; ++i)
        if (!strcmp(b->rows[i].code, code))
            return &b->rows[i];
    if (b->count == b->capacity) {
        size_t n = b->capacity ? b->capacity * 2 : 16;
        if (n < b->capacity || n > SIZE_MAX / sizeof *b->rows) {
            fail(s, "OUT_OF_MEMORY");
            return NULL;
        }
        AccountBalance *p = realloc(b->rows, n * sizeof *p);
        if (!p) {
            fail(s, "OUT_OF_MEMORY");
            return NULL;
        }
        b->rows = p;
        b->capacity = n;
    }
    AccountBalance *r = &b->rows[b->count];
    memset(r, 0, sizeof *r);
    r->code = copy(code);
    r->name_ar = copy(ar);
    r->name_en = copy(en);
    r->type = copy(type);
    ++b->count;
    if (!r->code || !r->name_ar || !r->name_en || !r->type) {
        fail(s, "OUT_OF_MEMORY");
        return NULL;
    }
    return r;
}
static int row_order(const void *a, const void *b) {
    return strcmp(((const AccountBalance *)a)->code, ((const AccountBalance *)b)->code);
}
static int read_balances(Store *s, const char *company, const char *as_of, Balances *b) {
    const char *query =
        "SELECT j.ref,j.amount,m.posting_date,m.free_text_override,l.line_no,"
        "coalesce(l.account_code,l.account_text),l.debit_halalas,l.credit_halalas,"
        "a.type,coalesce(a.name_ar,''),coalesce(a.name_en,''),l.account_code IS NULL "
        "FROM journal j LEFT JOIN journal_meta m ON m.company=j.company AND m.ref=j.ref "
        "LEFT JOIN journal_lines l ON l.company=j.company AND l.ref=j.ref "
        "LEFT JOIN accounts a ON a.company=l.company AND "
        "a.code=coalesce(l.account_code,l.account_text) "
        "WHERE j.company=?1 AND (m.posting_date IS NULL OR m.posting_date<=?2) "
        "ORDER BY j.ref COLLATE BINARY,l.line_no";
    sqlite3_stmt *p = NULL;
    int ok = sqlite3_prepare_v2(s->db, query, -1, &p, NULL) == SQLITE_OK && bind(p, 1, company) &&
             bind(p, 2, as_of);
    if (!ok)
        fail(s, sqlite3_errmsg(s->db));
    char *entry = NULL;
    int64_t entry_amount = 0, entry_debit = 0, entry_credit = 0;
    size_t lines = 0;
    while (ok) {
        int rc = sqlite3_step(p);
        if (rc == SQLITE_DONE)
            break;
        if (rc != SQLITE_ROW) {
            ok = fail(s, sqlite3_errmsg(s->db));
            break;
        }
        const char *ref = (const char *)sqlite3_column_text(p, 0);
        const char *date = (const char *)sqlite3_column_text(p, 2);
        const char *code = (const char *)sqlite3_column_text(p, 5);
        const char *type = (const char *)sqlite3_column_text(p, 8);
        const char *ar = (const char *)sqlite3_column_text(p, 9),
                   *en = (const char *)sqlite3_column_text(p, 10);
        int override = sqlite3_column_int(p, 3), unbound = sqlite3_column_int(p, 11);
        if (!text_valid(ref, 96, 0) || !accounts_valid_date(date) || !text_valid(code, 512, 0) ||
            !text_valid(ar, 512, 1) || !text_valid(en, 512, 1) ||
            sqlite3_column_type(p, 1) != SQLITE_INTEGER ||
            sqlite3_column_type(p, 4) != SQLITE_INTEGER ||
            sqlite3_column_type(p, 6) != SQLITE_INTEGER ||
            sqlite3_column_type(p, 7) != SQLITE_INTEGER || sqlite3_column_int64(p, 1) <= 0 ||
            sqlite3_column_int64(p, 4) <= 0 || (override != 0 && override != 1) ||
            (unbound && !override) || (!type && !unbound)) {
            ok = fail(s, "INVALID_JOURNAL_DATA");
            break;
        }
        if (!entry || strcmp(entry, ref)) {
            if (entry &&
                (lines < 2 || entry_debit != entry_credit || entry_debit != entry_amount)) {
                ok = fail(s, "UNBALANCED_ENTRY");
                break;
            }
            free(entry);
            entry = copy(ref);
            if (!entry) {
                ok = fail(s, "OUT_OF_MEMORY");
                break;
            }
            entry_amount = sqlite3_column_int64(p, 1);
            entry_debit = entry_credit = 0;
            lines = 0;
        }
        int64_t debit = sqlite3_column_int64(p, 6), credit = sqlite3_column_int64(p, 7);
        if (debit < 0 || credit < 0 || (!!debit == !!credit)) {
            ok = fail(s, "INVALID_JOURNAL_DATA");
            break;
        }
        if (!type) {
            type = "unclassified";
            b->unclassified = 1;
        }
        AccountBalance *r = balance_row(s, b, code, ar, en, type);
        if (!r) {
            ok = 0;
            break;
        }
        if (!add(entry_debit, debit, &entry_debit) || !add(entry_credit, credit, &entry_credit) ||
            !add(b->debit, debit, &b->debit) || !add(b->credit, credit, &b->credit) ||
            !add(r->debit, debit, &r->debit) || !add(r->credit, credit, &r->credit)) {
            ok = fail(s, "AMOUNT_OVERFLOW");
            break;
        }
        r->override |= override;
        ++lines;
    }
    if (ok && entry && (lines < 2 || entry_debit != entry_credit || entry_debit != entry_amount))
        ok = fail(s, "UNBALANCED_ENTRY");
    free(entry);
    sqlite3_finalize(p);
    if (ok && b->debit != b->credit)
        ok = fail(s, "UNBALANCED_REPORT");
    if (!ok)
        return 0;
    for (size_t i = 0; i < b->count; ++i) {
        AccountBalance *r = &b->rows[i];
        int64_t *total = NULL;
        r->closing_debit = r->debit > r->credit ? r->debit - r->credit : 0;
        r->closing_credit = r->credit > r->debit ? r->credit - r->debit : 0;
        if (!add(b->closing_debit, r->closing_debit, &b->closing_debit) ||
            !add(b->closing_credit, r->closing_credit, &b->closing_credit))
            return fail(s, "AMOUNT_OVERFLOW");
        int credit_normal = !strcmp(r->type, "liability") || !strcmp(r->type, "equity") ||
                            !strcmp(r->type, "revenue");
        if (!subtract(credit_normal ? r->credit : r->debit, credit_normal ? r->debit : r->credit,
                      &r->balance))
            return fail(s, "AMOUNT_OVERFLOW");
        if (!strcmp(r->type, "asset"))
            total = &b->assets;
        else if (!strcmp(r->type, "liability"))
            total = &b->liabilities;
        else if (!strcmp(r->type, "equity"))
            total = &b->equity;
        else if (!strcmp(r->type, "revenue"))
            total = &b->revenue;
        else if (!strcmp(r->type, "expense"))
            total = &b->expense;
        else if (strcmp(r->type, "unclassified"))
            return fail(s, "INVALID_ACCOUNT_TYPE");
        if (total && !add(*total, r->balance, total))
            return fail(s, "AMOUNT_OVERFLOW");
    }
    if (b->closing_debit != b->closing_credit)
        return fail(s, "UNBALANCED_REPORT");
    if (!subtract(b->revenue, b->expense, &b->profit))
        return fail(s, "AMOUNT_OVERFLOW");
    if (b->count > 1)
        qsort(b->rows, b->count, sizeof *b->rows, row_order);
    return 1;
}
static int included(const AccountBalance *r, AccountsReport report) {
    if (report == ACCOUNT_TRIAL_BALANCE)
        return 1;
    int income = !strcmp(r->type, "revenue") || !strcmp(r->type, "expense");
    return report == ACCOUNT_PROFIT_LOSS ? income : !income;
}
static const char *report_name(AccountsReport r) {
    return r == ACCOUNT_TRIAL_BALANCE ? "trial_balance"
           : r == ACCOUNT_PROFIT_LOSS ? "profit_and_loss"
                                      : "balance_sheet";
}
static void json_report(Buffer *out, const char *company, const char *date, AccountsReport kind,
                        const Balances *b) {
    literal(out, "{\"format\":\"native-erp.accounts.v2\",\"report\":");
    json_text(out, report_name(kind));
    literal(out, ",\"company\":");
    json_text(out, company);
    literal(out, ",\"as_of\":");
    json_text(out, date);
    literal(out, ",\"source_debit_halalas\":");
    integer(out, b->debit, 1);
    literal(out, ",\"source_credit_halalas\":");
    integer(out, b->credit, 1);
    literal(out, ",\"trial_debit_halalas\":");
    integer(out, b->closing_debit, 1);
    literal(out, ",\"trial_credit_halalas\":");
    integer(out, b->closing_credit, 1);
    literal(out, ",\"balanced\":true,\"unclassified\":");
    literal(out, b->unclassified ? "true" : "false");
    literal(out, ",\"accounts\":[");
    int first = 1;
    for (size_t i = 0; i < b->count; ++i) {
        const AccountBalance *r = &b->rows[i];
        if (!included(r, kind))
            continue;
        if (!first)
            literal(out, ",");
        first = 0;
        literal(out, "{\"code\":");
        json_text(out, r->code);
        literal(out, ",\"name_ar\":");
        json_text(out, r->name_ar);
        literal(out, ",\"name_en\":");
        json_text(out, r->name_en);
        literal(out, ",\"type\":");
        json_text(out, r->type);
        literal(out, ",\"debit_halalas\":");
        integer(out, r->closing_debit, 1);
        literal(out, ",\"credit_halalas\":");
        integer(out, r->closing_credit, 1);
        literal(out, ",\"debit_turnover_halalas\":");
        integer(out, r->debit, 1);
        literal(out, ",\"credit_turnover_halalas\":");
        integer(out, r->credit, 1);
        literal(out, ",\"balance_halalas\":");
        integer(out, r->balance, 1);
        literal(out, ",\"free_text_override\":");
        literal(out, r->override ? "true" : "false");
        literal(out, "}");
    }
    literal(out, "]");
    if (kind == ACCOUNT_PROFIT_LOSS) {
        literal(out, ",\"revenue_halalas\":");
        integer(out, b->revenue, 1);
        literal(out, ",\"expense_halalas\":");
        integer(out, b->expense, 1);
        literal(out, ",\"profit_halalas\":");
        integer(out, b->profit, 1);
    } else if (kind == ACCOUNT_BALANCE_SHEET) {
        literal(out, ",\"assets_halalas\":");
        integer(out, b->assets, 1);
        literal(out, ",\"liabilities_halalas\":");
        integer(out, b->liabilities, 1);
        literal(out, ",\"equity_halalas\":");
        integer(out, b->equity, 1);
        literal(out, ",\"current_earnings_halalas\":");
        integer(out, b->profit, 1);
        literal(out, ",\"equation_balanced\":true");
    }
    literal(out, "}\n");
}
static void csv_metric(Buffer *out, const char *name, int64_t amount) {
    literal(out, name);
    literal(out, ",");
    integer(out, amount, 0);
    literal(out, "\n");
}
static void csv_report(Buffer *out, const char *company, const char *date, AccountsReport kind,
                       const Balances *b) {
    literal(out, "format,native-erp.accounts.v2\nreport,");
    literal(out, report_name(kind));
    literal(out, "\ncompany,");
    csv_text(out, company);
    literal(out, "\nas_of,");
    csv_text(out, date);
    literal(out, "\n");
    csv_metric(out, "source_debit_halalas", b->debit);
    csv_metric(out, "source_credit_halalas", b->credit);
    csv_metric(out, "trial_debit_halalas", b->closing_debit);
    csv_metric(out, "trial_credit_halalas", b->closing_credit);
    literal(out, "balanced,true\nunclassified,");
    literal(out, b->unclassified ? "true\n" : "false\n");
    literal(out, "code,name_ar,name_en,type,debit_halalas,credit_halalas,debit_turnover_halalas,"
                 "credit_turnover_halalas,balance_halalas,free_text_override\n");
    for (size_t i = 0; i < b->count; ++i) {
        const AccountBalance *r = &b->rows[i];
        if (!included(r, kind))
            continue;
        csv_text(out, r->code);
        literal(out, ",");
        csv_text(out, r->name_ar);
        literal(out, ",");
        csv_text(out, r->name_en);
        literal(out, ",");
        csv_text(out, r->type);
        literal(out, ",");
        integer(out, r->closing_debit, 0);
        literal(out, ",");
        integer(out, r->closing_credit, 0);
        literal(out, ",");
        integer(out, r->debit, 0);
        literal(out, ",");
        integer(out, r->credit, 0);
        literal(out, ",");
        integer(out, r->balance, 0);
        literal(out, r->override ? ",true\n" : ",false\n");
    }
    if (kind == ACCOUNT_PROFIT_LOSS) {
        csv_metric(out, "revenue_halalas", b->revenue);
        csv_metric(out, "expense_halalas", b->expense);
        csv_metric(out, "profit_halalas", b->profit);
    } else if (kind == ACCOUNT_BALANCE_SHEET) {
        csv_metric(out, "assets_halalas", b->assets);
        csv_metric(out, "liabilities_halalas", b->liabilities);
        csv_metric(out, "equity_halalas", b->equity);
        csv_metric(out, "current_earnings_halalas", b->profit);
        literal(out, "equation_balanced,true\n");
    }
}
int accounts_report(Store *s, const char *company, const char *as_of, AccountsReport report,
                    AccountsFormat format, ExportReceipt *out) {
    if (!s || !s->db)
        return fail(s, "INVALID_STORE");
    if (!out)
        return fail(s, "INVALID_REPORT");
    memset(out, 0, sizeof *out);
    if (!text_valid(company, 96, 0) || !accounts_valid_date(as_of) ||
        report < ACCOUNT_TRIAL_BALANCE || report > ACCOUNT_BALANCE_SHEET ||
        (format != ACCOUNT_CSV && format != ACCOUNT_JSON))
        return fail(s, "INVALID_REPORT");
    int own = sqlite3_get_autocommit(s->db);
    if (own && !sql(s, "BEGIN"))
        return 0;
    /* Company existence is independent of the period lock: reports may inspect closed periods. */
    sqlite3_stmt *p = NULL;
    int ok = sqlite3_prepare_v2(s->db, "SELECT 1 FROM company WHERE code=?1", -1, &p, NULL) ==
                 SQLITE_OK &&
             bind(p, 1, company);
    if (ok) {
        int rc = sqlite3_step(p);
        if (rc != SQLITE_ROW)
            ok = fail(s, rc == SQLITE_DONE ? "COMPANY_NOT_FOUND" : sqlite3_errmsg(s->db));
    } else
        fail(s, sqlite3_errmsg(s->db));
    sqlite3_finalize(p);
    Balances b = {0};
    Buffer encoded = {0};
    if (ok)
        ok = read_balances(s, company, as_of, &b);
    if (ok && report != ACCOUNT_TRIAL_BALANCE && b.unclassified)
        ok = fail(s, "UNCLASSIFIED_ACCOUNT");
    if (ok && report == ACCOUNT_BALANCE_SHEET) {
        int64_t rhs;
        if (!add(b.liabilities, b.equity, &rhs) || !add(rhs, b.profit, &rhs))
            ok = fail(s, "AMOUNT_OVERFLOW");
        else if (rhs != b.assets)
            ok = fail(s, "UNBALANCED_REPORT");
    }
    if (ok) {
        if (format == ACCOUNT_JSON)
            json_report(&encoded, company, as_of, report, &b);
        else
            csv_report(&encoded, company, as_of, report, &b);
        if (encoded.failed)
            ok = fail(s, "OUT_OF_MEMORY");
    }
    balances_free(&b);
    if (own) {
        int ended = sql(s, ok ? "COMMIT" : "ROLLBACK");
        if (!ended)
            ok = 0;
    }
    if (ok) {
        ok = export_finish(encoded.data, encoded.size, out);
        encoded.data = NULL;
        if (!ok)
            fail(s, "EXPORT_HASH_FAILED");
    }
    free(encoded.data);
    return ok;
}
