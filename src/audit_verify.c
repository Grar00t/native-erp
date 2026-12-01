#include "audit.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: audit-verify database\n");
        return 2;
    }
    Store s;
    memset(&s, 0, sizeof s);
    if (sqlite3_open_v2(argv[1], &s.db, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK) {
        fprintf(stderr, "audit verification failed: cannot open database read-only\n");
        if (s.db)
            sqlite3_close(s.db);
        return 1;
    }
    sqlite3_busy_timeout(s.db, 5000);
    int64_t bad = 0;
    int ok = audit_verify(&s, &bad);
    if (ok)
        puts("audit chain verified");
    else
        fprintf(stderr, "audit verification failed: event=%" PRId64 " %s\n", bad, s.error);
    sqlite3_close(s.db);
    return ok ? 0 : 1;
}
