#ifndef NATIVE_ERP_ORDERWIN_H
#define NATIVE_ERP_ORDERWIN_H
#include "win.h"
#include "order.h"
void order_window(HWND owner, Store *store, const char *company, const wchar_t *reference);
int prepare_order_document(HWND review, enum Operation operation, const OrderStatement *order);
#endif
