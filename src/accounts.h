#ifndef NATIVE_ERP_ACCOUNTS_H
#define NATIVE_ERP_ACCOUNTS_H

#include "store.h"
#include "export.h"

typedef enum { ACCOUNT_TRIAL_BALANCE, ACCOUNT_PROFIT_LOSS, ACCOUNT_BALANCE_SHEET } AccountsReport;
typedef enum { ACCOUNT_CSV, ACCOUNT_JSON } AccountsFormat;

int accounts_valid_date(const char *date);
/* Validates a full Gregorian date and the company's inclusive first open date. */
int accounts_check_date(Store *s, const char *company, const char *date);
int accounts_create(Store *s, const char *company, const char *code, const char *name_ar,
                    const char *name_en, const char *type);
/* An empty date explicitly unlocks the company. A posting on lock_date is allowed. */
int accounts_set_lock(Store *s, const char *company, const char *date);
int accounts_post(Store *s, const char *company, const char *ref, const char *date,
                  const char *debit_code, const char *credit_code, int64_t amount_halalas);
/* Caller owns a write transaction and must roll it back after any failure. No event is appended. */
int accounts_post_in_transaction(Store *s, const char *company, const char *ref, const char *date,
                                 const char *debit_code, const char *credit_code,
                                 int64_t amount_halalas);
/* Compatibility adapter after the v1 journal header INSERT, inside its transaction. */
int accounts_legacy(Store *s, const char *company, const char *ref);
/* Cumulative balances through as_of, inclusive. Caller releases with export_free. */
int accounts_report(Store *s, const char *company, const char *as_of, AccountsReport report,
                    AccountsFormat format, ExportReceipt *out);

#endif
