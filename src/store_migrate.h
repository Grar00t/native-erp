#ifndef NATIVE_ERP_STORE_MIGRATE_H
#define NATIVE_ERP_STORE_MIGRATE_H
#include "store.h"

#define STORE_SCHEMA_VERSION 2
#define STORE_APPLICATION_ID 1313165904

/* Kept byte-for-byte for verification and recovery of released v1 databases. */
int store_schema_v1(sqlite3 *db);
int store_schema_v2(Store *store);
int store_prepare_schema(Store *store, const char *path, int create);
/* Build an empty reference schema without opening or migrating a user file. */
int store_has_costing(sqlite3 *db);
int store_schema_reference_for_costing(Store *store, int version, int costing);
int store_schema_reference(Store *store, int version);
#endif
