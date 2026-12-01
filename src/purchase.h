#ifndef NATIVE_ERP_PURCHASE_H
#define NATIVE_ERP_PURCHASE_H
#include "store.h"
#include "export.h"
#include <stddef.h>

typedef struct {
    int64_t line_no;
    const char *item, *description;
    int64_t qty, unit_price_halalas;
    const char *tax_code;
} PurchaseLine;

typedef struct {
    int64_t line_no, order_line_no, qty, unit_price_halalas;
} PurchaseDocumentLine;

/* Each public write owns one IMMEDIATE transaction, including its audit and postings.
   Quantities are indivisible units; all prices, taxes and totals are SAR halalas.
   Costing aggregates each receipt's item quantities and costs before one half-up
   average. Its source-line ledger rows share that final average and carry
   cumulative quantities; their carrying adjustments sum to the group rounding. */
int purchase_order(Store *, const char *company, const char *ref, const char *title,
                   const char *posting_date, const PurchaseLine *, size_t count);
int purchase_receive(Store *, const char *company, const char *ref, const char *po,
                     const char *posting_date, const PurchaseDocumentLine *, size_t count);
int purchase_invoice(Store *, const char *company, const char *ref, const char *po,
                     const char *posting_date, const PurchaseDocumentLine *, size_t count);
/* Configure before the first receipt. Issues debit a caller-selected expense account.
   The output receives the posted cost only after the transaction commits. */
int purchase_set_cost_method(Store *, const char *company, const char *item, const char *method);
int purchase_issue(Store *, const char *company, const char *ref, const char *item,
                   const char *date, const char *expense_account, int64_t qty, int64_t *cost_halalas);
int purchase_set_tolerance(Store *, const char *company, int64_t halalas);

/* Compatibility hooks. Caller owns a transaction; legacy headers already exist.
   New receipts post inventory and rounding in the caller's transaction. */
int purchase_legacy(Store *, enum Operation, const char *company, const char *ref,
                    const char *details, int64_t qty, int64_t price, const char *date);
int purchase_rebuild_valuation(Store *);
/* Recovery hook. Caller owns a read snapshot; every movement is recomputed. */
int purchase_validate_valuation(Store *);

/* Consistent read snapshots. Caller frees both receipts using export_free(). */
int purchase_valuation(Store *, const char *company, ExportReceipt *csv, ExportReceipt *json);
int purchase_reconciliation(Store *, const char *company, const char *po, ExportReceipt *csv,
                            ExportReceipt *json);
#endif
