#ifndef NATIVE_ERP_STORE_MIGRATE_H
#define NATIVE_ERP_STORE_MIGRATE_H
#include "store.h"

#define STORE_SCHEMA_VERSION 2
#define STORE_APPLICATION_ID 1313165904

/* Kept byte-for-byte for verification and recovery of released v1 databases. */
int store_schema_v1(sqlite3 *db);
int store_prepare_schema(Store *store, const char *path, int create);
/* Optional schema parts recorded in a store; the reference schema is built with the same set. */
#define STORE_COSTING 1
#define STORE_EXT 2
#define STORE_PAM 4
#define STORE_DOCS 8
int store_has_costing(sqlite3 *db);
int store_has_ext(sqlite3 *db);
int store_has_pam(sqlite3 *db);
int store_has_docs(sqlite3 *db);
/* Build an empty reference schema without opening or migrating a user file. */
int store_schema_reference_for_costing(Store *store, int version, int costing);
#endif
