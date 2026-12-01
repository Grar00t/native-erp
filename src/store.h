#ifndef NATIVE_ERP_STORE_H
#define NATIVE_ERP_STORE_H
#ifdef _WIN32
#include <winsqlite/winsqlite3.h>
#else
#include <sqlite3.h>
#endif
#include <stdint.h>
typedef struct {
    sqlite3 *db;
    char error[320];
    char backup_path[2048]; /* Populated only when a durable v1 snapshot was published. */
    int bulk;               /* Non-zero while erp_bulk_begin owns an outer write transaction. */
} Store;
enum Operation { COMPANY, CONTRACT, ACTIVATE, CLOSE_CONTRACT, PURCHASE, RECEIVE, INVOICE, JOURNAL };
enum Scope { ALL, CONTRACTS, ORDERS, RECEIPTS, INVOICES, LEDGER, HISTORY };
typedef int (*RowVisitor)(void *ctx, int n, const char **cells);
/* Each public write owns one transaction: BEGIN IMMEDIATE, or a SAVEPOINT inside a bulk load. */
int store_begin(Store *s);
int store_finish(Store *s, int ok);
int store_open(Store *s, const char *path);
int store_open_existing(Store *s, const char *path);
void store_close(Store *s);
int store_write(Store *s, enum Operation op, const char *company, const char *ref,
                const char *details, const char *qty, const char *amount);
int store_companies(Store *s, RowVisitor visit, void *ctx);
int store_search(Store *s, const char *company, enum Scope scope, const char *term,
                 RowVisitor visit, void *ctx);
#endif
