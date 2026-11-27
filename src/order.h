#ifndef NATIVE_ERP_ORDER_H
#define NATIVE_ERP_ORDER_H
#include "store.h"
#include <stddef.h>

typedef struct {
    char *reference;
    int64_t quantity, unit_price;
    enum Operation operation;
} OrderDocument;

typedef struct {
    char *company, *reference, *description;
    int64_t ordered, received, invoiced, unit_price;
    OrderDocument *documents;
    size_t count;
} OrderStatement;

OrderStatement *order_read(Store *store, const char *company, const char *reference);
void order_free(OrderStatement *order);
/* UTF-8, one trailing LF. The caller owns the result. Length excludes the C terminator. */
char *order_json(const OrderStatement *order, size_t *length);

#endif
