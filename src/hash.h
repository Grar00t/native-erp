#ifndef NATIVE_ERP_HASH_H
#define NATIVE_ERP_HASH_H
#include <stddef.h>
/* Hash exactly length bytes. Empty input may have data == NULL. */
int hash_sha256(const void *data, size_t length, char hex[65]);
#endif
