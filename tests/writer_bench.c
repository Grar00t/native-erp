#define _POSIX_C_SOURCE 200809L
/* Concurrency probe: N processes post contracts into one SQLite file through erp_api for a
   fixed time and report successes, SQLITE_BUSY/LOCKED failures and throughput.
   Usage: writer_bench setup <db>
          writer_bench run <db> <seconds> <tag>     (prints one result line) */
#include "store.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

Store *erp_open(const char *path);
int erp_is_open(const Store *s);
const char *erp_error(const Store *s);
void erp_close(Store *s);
int erp_bootstrap(Store *s, const char *user, const char *display);
int erp_company_create(Store *s, const char *user, const char *code, const char *name);
int erp_contract_create(Store *s, const char *user, const char *company, const char *ref,
                        const char *title, int64_t value_halalas);

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

int main(int argc, char **argv) {
    if (argc >= 3 && !strcmp(argv[1], "setup")) {
        Store *s = erp_open(argv[2]);
        int ok = erp_is_open(s) && erp_bootstrap(s, "TEST-admin", "TEST") &&
                 erp_company_create(s, "TEST-admin", "TEST-CO-W", "TEST writers");
        if (!ok)
            fprintf(stderr, "setup: %s\n", erp_error(s));
        erp_close(s);
        return ok ? 0 : 1;
    }
    if (argc != 5 || strcmp(argv[1], "run"))
        return 2;
    double seconds = atof(argv[3]);
    Store *s = erp_open(argv[2]);
    if (!erp_is_open(s))
        return 1;
    long ok = 0, busy = 0, other = 0;
    double worst = 0, start = now();
    char ref[64], last_error[128] = "";
    while (now() - start < seconds) {
        snprintf(ref, sizeof ref, "TEST-W-%s-%07ld", argv[4], ok + busy + other);
        double t0 = now();
        int done = erp_contract_create(s, "TEST-admin", "TEST-CO-W", ref, "TEST concurrent", 100);
        double dt = now() - t0;
        if (dt > worst)
            worst = dt;
        if (done)
            ++ok;
        else if (strstr(erp_error(s), "locked") || strstr(erp_error(s), "busy"))
            ++busy;
        else {
            ++other;
            snprintf(last_error, sizeof last_error, "%s", erp_error(s));
        }
    }
    double elapsed = now() - start;
    printf("writer %s: ok=%ld busy_or_locked=%ld other=%ld elapsed_s=%.1f writes_per_s=%.1f "
           "worst_call_ms=%.1f%s%s\n",
           argv[4], ok, busy, other, elapsed, ok / elapsed, worst * 1000,
           other ? " last_error=" : "", last_error);
    erp_close(s);
    return 0;
}
