#include "clock.h"
#include <sqlite3.h>
#include <time.h>

#define UNIX_EPOCH_JULIAN_MS 210866760000000LL /* 2440587.5 days */
static int64_t fixed = ERP_CLOCK_REAL;
static sqlite3_vfs clock_vfs;
static int registered; /* 0 untried, 1 ok, -1 failed */

void erp_clock_set(int64_t unix_ms) {
    fixed = unix_ms;
}
int64_t erp_clock_now_ms(void) {
    if (fixed != ERP_CLOCK_REAL)
        return fixed;
    struct timespec ts;
    if (timespec_get(&ts, TIME_UTC) != TIME_UTC)
        return 0;
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static int current_time_int64(sqlite3_vfs *vfs, sqlite3_int64 *out) {
    (void)vfs;
    *out = UNIX_EPOCH_JULIAN_MS + erp_clock_now_ms();
    return SQLITE_OK;
}
static int current_time(sqlite3_vfs *vfs, double *out) {
    (void)vfs;
    *out = ((double)UNIX_EPOCH_JULIAN_MS + (double)erp_clock_now_ms()) / 86400000.0;
    return SQLITE_OK;
}
const char *erp_clock_vfs_name(void) {
    if (registered == 0) {
        sqlite3_vfs *base = sqlite3_vfs_find(NULL);
        if (base && base->iVersion >= 2) {
            clock_vfs = *base;
            clock_vfs.zName = "erp-clock";
            clock_vfs.pNext = NULL;
            clock_vfs.xCurrentTime = current_time;
            clock_vfs.xCurrentTimeInt64 = current_time_int64;
            registered = sqlite3_vfs_register(&clock_vfs, 0) == SQLITE_OK ? 1 : -1;
        } else
            registered = -1;
    }
    return registered == 1 ? clock_vfs.zName : NULL;
}
