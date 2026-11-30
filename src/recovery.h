#ifndef NATIVE_ERP_RECOVERY_H
#define NATIVE_ERP_RECOVERY_H
#include "store.h"

typedef struct {
    sqlite3_int64 companies, contracts, orders, receipts, invoices, entries, events;
} RecoveryCounts;

typedef enum {
    REC_OK,
    REC_SOURCE,
    REC_FORMAT,
    REC_DAMAGED,
    REC_RELATIONS,
    REC_MATCH,
    REC_DESTINATION,
    REC_EXISTS,
    REC_BUSY,
    REC_IO
} RecoveryStatus;

RecoveryStatus recovery_verify(const char *source, RecoveryCounts *counts);
/* Caller holds a transaction; used while migration holds the writer reservation. */
RecoveryStatus recovery_validate_snapshot(sqlite3 *connection, RecoveryCounts *counts);
RecoveryStatus recovery_validate_open(sqlite3 *connection, RecoveryCounts *counts);
RecoveryStatus recovery_copy(const char *source, const char *destination, RecoveryCounts *counts);

#endif
