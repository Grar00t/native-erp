#ifndef ERP_CLOCK_H
#define ERP_CLOCK_H
#include <stdint.h>
/* One injectable clock for the whole core. C code reads erp_clock_now_ms(); SQLite's 'now' reads
   the same value because store connections open on the "erp-clock" VFS. Set the clock once,
   before opening stores; it is not synchronised. ERP_CLOCK_REAL restores the system clock. */
#define ERP_CLOCK_REAL INT64_MIN
void erp_clock_set(int64_t unix_ms);
int64_t erp_clock_now_ms(void);
/* Registers the clock VFS on first use. Returns NULL (default VFS) if registration fails. */
const char *erp_clock_vfs_name(void);
#endif
