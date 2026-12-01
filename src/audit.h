#ifndef NATIVE_ERP_AUDIT_H
#define NATIVE_ERP_AUDIT_H
#include "store.h"
/* Caller owns the write transaction; data is the business-event payload. */
int audit_append(Store *s, const char *company, const char *ref, const char *action,
                 const char *data);
/* A single read snapshot; bad_id identifies the first failing event when available. */
int audit_verify(Store *s, int64_t *bad_id);
/* Caller executes audit_schema_sql first, inside its migration transaction. */
int audit_migrate(Store *s);
#endif
