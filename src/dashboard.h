#ifndef NATIVE_ERP_DASHBOARD_H
#define NATIVE_ERP_DASHBOARD_H
#include "store.h"

enum {
    DASH_COMPANIES,
    DASH_CONTRACTS,
    DASH_ORDERS,
    DASH_RECEIPTS,
    DASH_INVOICES,
    DASH_JOURNAL,
    DASH_EVENTS,
    DASH_KPIS
};
enum { DASH_CATEGORIES = 5, DASH_PREVIEW_LIMIT = 5 };
typedef struct {
    char reference[97], action[32], order_ref[97];
    int64_t events;
} DashboardActivity;
typedef struct {
    int64_t workspace[DASH_KPIS];
    int64_t company[DASH_CATEGORIES], references;
    DashboardActivity recent[DASH_PREVIEW_LIMIT];
    int shown;
} DashboardCounts;
int dashboard_read(Store *store, const char *company, DashboardCounts *out);

#ifdef _WIN32
#include "theme.h"
typedef struct {
    HWND kpis[DASH_KPIS], chart, preview;
    DashboardCounts counts;
    int available;
} Dashboard;
void dashboard_create(Dashboard *view, HWND parent);
void dashboard_update(Dashboard *view, Store *store, const char *company);
int dashboard_layout(Dashboard *view, int show, RECT row, RECT *chart);
int dashboard_draw(Dashboard *view, DRAWITEMSTRUCT *draw);
LRESULT dashboard_register_draw(HWND list, NMLVCUSTOMDRAW *draw);
void dashboard_register_height(HWND list);
#endif
#endif
