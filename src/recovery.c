#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "recovery.h"
#include "store_migrate.h"
#include "audit.h"
#include "purchase.h"
#include "accounts.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

static RecoveryStatus db_error(int rc, RecoveryStatus fallback) {
    return rc == SQLITE_BUSY || rc == SQLITE_LOCKED ? REC_BUSY : fallback;
}

static int one_value(sqlite3 *db, const char *query, const char *expected) {
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, query, -1, &stmt, NULL);
    if (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        const unsigned char *s = sqlite3_column_text(stmt, 0);
        rc = s && !strcmp((const char *)s, expected) ? sqlite3_step(stmt) : SQLITE_MISMATCH;
    } else if (rc == SQLITE_DONE) {
        rc = SQLITE_MISMATCH;
    }
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? SQLITE_OK : rc == SQLITE_ROW ? SQLITE_MISMATCH : rc;
}

static int current_format(sqlite3 *db) {
    int rc = one_value(db, "PRAGMA application_id", "1313165904");
    if (rc != SQLITE_OK) return rc;
    rc = one_value(db, "PRAGMA user_version", "1");
    return rc == SQLITE_MISMATCH ? one_value(db, "PRAGMA user_version", "2") : rc;
}

static int object_exists(sqlite3 *db, const char *type, const char *name) {
    sqlite3_stmt *stmt = NULL;
    int found = sqlite3_prepare_v2(db, "SELECT 1 FROM sqlite_master WHERE type=?1 AND name=?2", -1,
                                   &stmt, NULL) == SQLITE_OK;
    if (found) {
        sqlite3_bind_text(stmt, 1, type, -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 2, name, -1, SQLITE_STATIC);
        found = sqlite3_step(stmt) == SQLITE_ROW;
    }
    sqlite3_finalize(stmt);
    return found;
}

static int additive_object_unused(sqlite3 *db, const char *action) {
    sqlite3_stmt *stmt = NULL;
    int unused = sqlite3_prepare_v2(db, "SELECT 1 FROM event WHERE action=?1 LIMIT 1", -1, &stmt,
                                    NULL) == SQLITE_OK;
    if (unused) {
        sqlite3_bind_text(stmt, 1, action, -1, SQLITE_STATIC);
        unused = sqlite3_step(stmt) != SQLITE_ROW;
    }
    sqlite3_finalize(stmt);
    return unused;
}

static int allow_additive_pam_schema(sqlite3 *db, Store *reference) {
    /* Route counters are derived from transfers, so genuine older backups can rebuild them.
       Partial installations still fail the exact schema comparison below. */
    if (!object_exists(db, "table", "pam_transfer_summary") &&
        sqlite3_exec(reference->db,
            "DROP TRIGGER pam_route_sum_insert; DROP TRIGGER pam_route_sum_update;"
            "DROP TABLE pam_transfer_summary", NULL, NULL, NULL) != SQLITE_OK)
        return 0;
    if (!object_exists(db, "table", "pam_lookup_summary") &&
        sqlite3_exec(reference->db,
            "DROP TRIGGER pam_lookup_sum_insert; DROP TABLE pam_lookup_summary",
            NULL, NULL, NULL) != SQLITE_OK)
        return 0;
    if (!object_exists(db, "table", "pam_batch_summary") &&
        sqlite3_exec(reference->db,
            "DROP TRIGGER pam_batch_sum_insert; DROP TRIGGER pam_batch_sum_update;"
            "DROP TABLE pam_batch_summary", NULL, NULL, NULL) != SQLITE_OK)
        return 0;
    if (!object_exists(db, "table", "pam_member")) {
        if (!additive_object_unused(db, "PAM_MEMBER"))
            return 0;
        sqlite3_exec(reference->db, "DROP TABLE IF EXISTS pam_member", NULL, NULL, NULL);
    } else if (!object_exists(db, "index", "pam_member_user"))
        sqlite3_exec(reference->db, "DROP INDEX IF EXISTS pam_member_user", NULL, NULL, NULL);
    if (!object_exists(db, "table", "pam_document")) {
        if (!additive_object_unused(db, "PAM_DOCUMENT"))
            return 0;
        sqlite3_exec(reference->db, "DROP TABLE IF EXISTS pam_document", NULL, NULL, NULL);
    } else if (!object_exists(db, "index", "pam_document_asset"))
        sqlite3_exec(reference->db, "DROP INDEX IF EXISTS pam_document_asset", NULL, NULL, NULL);
    return 1;
}

static int schema_matches(sqlite3 *db) {
    Store reference;
    int version = one_value(db, "PRAGMA user_version", "1") == SQLITE_OK ? 1 : 2;
    int costing = store_has_costing(db), ext = store_has_ext(db), pam = store_has_pam(db);
    if (costing < 0 || ext < 0 || pam < 0 ||
        !store_schema_reference_for_costing(&reference, version,
                                            (costing ? STORE_COSTING : 0) | (ext ? STORE_EXT : 0) |
                                                (pam ? STORE_PAM : 0)))
        return 0;
    if (pam && !allow_additive_pam_schema(db, &reference)) {
        store_close(&reference);
        return 0;
    }
    const char *query = "SELECT type,name,tbl_name,sql FROM sqlite_master "
                        "WHERE name NOT GLOB 'sqlite_*' ORDER BY name,type";
    sqlite3_stmt *actual = NULL, *expected = NULL;
    int ok = sqlite3_prepare_v2(db, query, -1, &actual, NULL) == SQLITE_OK &&
             sqlite3_prepare_v2(reference.db, query, -1, &expected, NULL) == SQLITE_OK;
    while (ok) {
        int a = sqlite3_step(actual), e = sqlite3_step(expected);
        if (a != SQLITE_ROW || e != SQLITE_ROW) {
            ok = a == SQLITE_DONE && e == SQLITE_DONE;
            break;
        }
        for (int i = 0; i < 4 && ok; ++i) {
            const unsigned char *u = sqlite3_column_text(actual, i);
            const unsigned char *v = sqlite3_column_text(expected, i);
            ok = u && v && !strcmp((const char *)u, (const char *)v);
        }
    }
    sqlite3_finalize(actual);
    sqlite3_finalize(expected);
    store_close(&reference);
    return ok;
}

static int no_rows(sqlite3 *db, const char *query) {
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, query, -1, &stmt, NULL);
    if (rc == SQLITE_OK)
        rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

static int read_counts(sqlite3 *db, RecoveryCounts *counts) {
    const char *query = "SELECT (SELECT count(*) FROM company),(SELECT count(*) FROM contract),"
                        "(SELECT count(*) FROM po),(SELECT count(*) FROM receipt),"
                        "(SELECT count(*) FROM invoice),(SELECT count(*) FROM journal),"
                        "(SELECT count(*) FROM event)";
    sqlite3_stmt *s = NULL;
    int ok =
        sqlite3_prepare_v2(db, query, -1, &s, NULL) == SQLITE_OK && sqlite3_step(s) == SQLITE_ROW;
    if (ok && counts) {
        *counts = (RecoveryCounts){sqlite3_column_int64(s, 0), sqlite3_column_int64(s, 1),
                                   sqlite3_column_int64(s, 2), sqlite3_column_int64(s, 3),
                                   sqlite3_column_int64(s, 4), sqlite3_column_int64(s, 5),
                                   sqlite3_column_int64(s, 6)};
    }
    sqlite3_finalize(s);
    return ok;
}

static int v2_relations(sqlite3 *db) {
    static const char *const queries[] = {
        "SELECT 1 FROM purchase_documents d WHERE (d.kind='PO' AND NOT EXISTS(SELECT 1 FROM po p WHERE p.company=d.company AND p.ref=d.ref)) OR (d.kind='RECEIPT' AND NOT EXISTS(SELECT 1 FROM receipt r WHERE r.company=d.company AND r.ref=d.ref)) OR (d.kind='INVOICE' AND NOT EXISTS(SELECT 1 FROM invoice i WHERE i.company=d.company AND i.ref=d.ref)) LIMIT 1",
        "SELECT 1 FROM company c LEFT JOIN company_settings s ON s.company=c.code WHERE s.company IS NULL LIMIT 1",
        "SELECT 1 FROM po p WHERE NOT EXISTS(SELECT 1 FROM purchase_documents d WHERE d.company=p.company AND d.ref=p.ref AND d.kind='PO') OR p.qty<>(SELECT coalesce(sum(qty),0) FROM order_lines l WHERE l.company=p.company AND l.po=p.ref) OR p.price<>(SELECT unit_price_halalas FROM order_lines l WHERE l.company=p.company AND l.po=p.ref ORDER BY line_no LIMIT 1) LIMIT 1",
        "SELECT 1 FROM receipt r WHERE NOT EXISTS(SELECT 1 FROM purchase_documents d WHERE d.company=r.company AND d.ref=r.ref AND d.kind='RECEIPT') OR r.qty<>(SELECT coalesce(sum(qty),0) FROM receipt_lines l WHERE l.company=r.company AND l.receipt=r.ref) OR EXISTS(SELECT 1 FROM receipt_lines l WHERE l.company=r.company AND l.receipt=r.ref AND l.po<>r.po) LIMIT 1",
        "SELECT 1 FROM invoice i WHERE NOT EXISTS(SELECT 1 FROM purchase_documents d WHERE d.company=i.company AND d.ref=i.ref AND d.kind='INVOICE') OR i.qty<>(SELECT coalesce(sum(qty),0) FROM invoice_lines l WHERE l.company=i.company AND l.invoice=i.ref) OR i.price<>(SELECT unit_price_halalas FROM invoice_lines l WHERE l.company=i.company AND l.invoice=i.ref ORDER BY line_no LIMIT 1) OR EXISTS(SELECT 1 FROM invoice_lines l WHERE l.company=i.company AND l.invoice=i.ref AND l.po<>i.po) LIMIT 1",
        "SELECT 1 FROM order_lines o WHERE (SELECT coalesce(sum(qty),0) FROM receipt_lines r WHERE r.company=o.company AND r.po=o.po AND r.order_line_no=o.line_no)>o.qty OR (SELECT coalesce(sum(qty),0) FROM invoice_lines i WHERE i.company=o.company AND i.po=o.po AND i.order_line_no=o.line_no)>(SELECT coalesce(sum(qty),0) FROM receipt_lines r WHERE r.company=o.company AND r.po=o.po AND r.order_line_no=o.line_no) LIMIT 1",
        "SELECT 1 FROM receipt_lines r JOIN order_lines o ON o.company=r.company AND o.po=r.po AND o.line_no=r.order_line_no WHERE r.unit_price_halalas<>o.unit_price_halalas OR r.description<>o.description LIMIT 1",
        "SELECT 1 FROM invoice_lines i JOIN order_lines o ON o.company=i.company AND o.po=i.po AND o.line_no=i.order_line_no JOIN purchase_documents d ON d.company=i.company AND d.ref=i.invoice AND d.kind='INVOICE' WHERE abs(i.unit_price_halalas-o.unit_price_halalas)>d.tolerance_halalas OR i.variance_halalas<>(i.unit_price_halalas-o.unit_price_halalas)*i.qty OR i.tax_code<>o.tax_code OR i.description<>o.description LIMIT 1",
        "SELECT 1 FROM receipt_lines r LEFT JOIN stock_ledger l ON l.company=r.company AND l.receipt=r.receipt AND l.line_no=r.line_no WHERE l.id IS NULL OR l.qty<>r.qty OR l.unit_price_halalas<>r.unit_price_halalas LIMIT 1",
        "SELECT 1 FROM journal j LEFT JOIN journal_meta m ON m.company=j.company AND m.ref=j.ref WHERE m.ref IS NULL OR (SELECT count(*) FROM journal_lines l WHERE l.company=j.company AND l.ref=j.ref)<2 OR j.amount<>(SELECT coalesce(sum(debit_halalas),0) FROM journal_lines l WHERE l.company=j.company AND l.ref=j.ref) OR j.amount<>(SELECT coalesce(sum(credit_halalas),0) FROM journal_lines l WHERE l.company=j.company AND l.ref=j.ref) OR (m.free_text_override=0 AND EXISTS(SELECT 1 FROM journal_lines l WHERE l.company=j.company AND l.ref=j.ref AND l.account_code IS NULL)) LIMIT 1",
        NULL
    };
    for (size_t i=0;queries[i];++i) if (!no_rows(db,queries[i])) return 0;
    sqlite3_stmt *dates=NULL;
    if (sqlite3_prepare_v2(db,"SELECT posting_date FROM purchase_documents UNION ALL SELECT posting_date FROM journal_meta UNION ALL SELECT lock_date FROM company_settings WHERE lock_date<>''",-1,&dates,NULL)!=SQLITE_OK) return 0;
    int rc,valid=1;
    while ((rc=sqlite3_step(dates))==SQLITE_ROW) {
        const char *date=(const char*)sqlite3_column_text(dates,0);
        if (sqlite3_column_bytes(dates,0)!=10 || !accounts_valid_date(date)) {valid=0;break;}
    }
    sqlite3_finalize(dates);
    if (!valid || rc!=SQLITE_DONE) return 0;
    Store s={0};s.db=db;
    int64_t bad=0;
    return purchase_validate_valuation(&s) && audit_verify(&s,&bad);
}

RecoveryStatus recovery_validate_snapshot(sqlite3 *db, RecoveryCounts *counts) {
    if (!db) return REC_SOURCE;
    int rc = current_format(db);
    if (rc != SQLITE_OK) return db_error(rc, rc == SQLITE_MISMATCH ? REC_FORMAT : REC_DAMAGED);
    if (!schema_matches(db)) return REC_FORMAT;
    if (one_value(db,"PRAGMA integrity_check","ok") != SQLITE_OK) return REC_DAMAGED;
    if (!no_rows(db,"PRAGMA foreign_key_check")) return REC_RELATIONS;
    if (!no_rows(db,
            "SELECT 1 FROM po p WHERE typeof(p.qty)<>'integer' OR typeof(p.price)<>'integer' OR "
            "(SELECT coalesce(sum(qty),0) FROM receipt WHERE company=p.company AND po=p.ref)>p.qty OR "
            "(SELECT coalesce(sum(qty),0) FROM invoice WHERE company=p.company AND po=p.ref)>"
            "(SELECT coalesce(sum(qty),0) FROM receipt WHERE company=p.company AND po=p.ref) LIMIT 1")) return REC_MATCH;
    int version=one_value(db,"PRAGMA user_version","1")==SQLITE_OK ? 1:2;
    if (version==1) {
        if (!no_rows(db,"SELECT 1 FROM po WHERE price>0 AND qty>9223372036854775807/price LIMIT 1")) return REC_MATCH;
        if (!no_rows(db,"SELECT 1 FROM invoice i JOIN po p ON p.company=i.company AND p.ref=i.po WHERE typeof(i.qty)<>'integer' OR typeof(i.price)<>'integer' OR i.price<>p.price LIMIT 1")) return REC_MATCH;
    } else if (!v2_relations(db)) return REC_MATCH;
    return read_counts(db,counts) ? REC_OK : REC_IO;
}

RecoveryStatus recovery_validate_open(sqlite3 *db, RecoveryCounts *counts) {
    if (!db) return REC_SOURCE;
    int rc=sqlite3_exec(db,"BEGIN",NULL,NULL,NULL);
    if (rc!=SQLITE_OK) return db_error(rc,REC_IO);
    RecoveryStatus status=recovery_validate_snapshot(db,counts);
    rc=sqlite3_exec(db,"ROLLBACK",NULL,NULL,NULL);
    return status==REC_OK && rc!=SQLITE_OK ? REC_IO:status;
}

static int is_sidecar(const char *path) {
    const char *suffixes[] = {"-wal", "-shm", "-journal"};
    size_t len = strlen(path);
    for (size_t i = 0; i < sizeof suffixes / sizeof *suffixes; ++i) {
        size_t n = strlen(suffixes[i]);
        if (n <= len) {
            size_t j = 0;
            while (j < n && tolower((unsigned char)path[len - n + j]) == suffixes[i][j])
                ++j;
            if (j == n)
                return 1;
        }
    }
    return 0;
}

static int file_path(const char *name) {
    return name && *name && name[0] != ':' && strncmp(name, "file:", 5) && !is_sidecar(name);
}

static RecoveryStatus open_source(const char *path, sqlite3 **db) {
    if (!file_path(path))
        return REC_SOURCE;
    int rc = sqlite3_open_v2(path, db, SQLITE_OPEN_READONLY, NULL);
    if (rc != SQLITE_OK)
        return db_error(rc, REC_SOURCE);
    sqlite3_busy_timeout(*db, 2000);
    sqlite3_exec(*db, "PRAGMA trusted_schema=OFF", NULL, NULL, NULL);
    return REC_OK;
}

RecoveryStatus recovery_verify(const char *source, RecoveryCounts *counts) {
    sqlite3 *db = NULL;
    RecoveryStatus status = open_source(source, &db);
    if (status == REC_OK)
        status = recovery_validate_open(db, counts);
    sqlite3_close(db);
    return status;
}

#ifdef _WIN32
static wchar_t *native_path(const char *path) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    wchar_t *wide = n ? calloc((size_t)n, sizeof *wide) : NULL;
    if (wide)
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, n);
    return wide;
}
static int exists(const char *path) {
    wchar_t *w = native_path(path);
    if (!w)
        return -1;
    DWORD attr = GetFileAttributesW(w), e = GetLastError();
    free(w);
    if (attr != INVALID_FILE_ATTRIBUTES)
        return 1;
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? 0 : -1;
}
static int reserve(const char *path) {
    wchar_t *w = native_path(path);
    if (!w)
        return 0;
    HANDLE f = CreateFileW(w, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    free(w);
    return f != INVALID_HANDLE_VALUE && CloseHandle(f);
}
static void discard(const char *path) {
    wchar_t *w = native_path(path);
    if (w)
        DeleteFileW(w);
    free(w);
}
static RecoveryStatus publish(const char *temp, const char *destination) {
    wchar_t *a = native_path(temp), *b = native_path(destination);
    int ok = a && b && MoveFileExW(a, b, MOVEFILE_WRITE_THROUGH);
    DWORD e = GetLastError();
    free(a);
    free(b);
    return ok ? REC_OK : e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS ? REC_EXISTS : REC_IO;
}
#else
static int exists(const char *path) {
    struct stat st;
    if (lstat(path, &st) == 0)
        return 1;
    return errno == ENOENT ? 0 : -1;
}
static int reserve(const char *path) {
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    return fd >= 0 && close(fd) == 0;
}
static void discard(const char *path) {
    unlink(path);
}
static RecoveryStatus publish(const char *temp, const char *destination) {
    if (link(temp, destination) == 0) {
        unlink(temp);
        return REC_OK;
    }
    return errno == EEXIST ? REC_EXISTS : REC_IO;
}
#endif

static RecoveryStatus destination_free(const char *dest) {
    static const char *const suffixes[] = {"", "-journal", "-wal", "-shm"};
    for (size_t i = 0; i < sizeof suffixes / sizeof *suffixes; ++i) {
        char *name = sqlite3_mprintf("%s%s", dest, suffixes[i]);
        if (!name)
            return REC_IO;
        int found = exists(name);
        sqlite3_free(name);
        if (found != 0)
            return found > 0 ? REC_EXISTS : REC_DESTINATION;
    }
    return REC_OK;
}

static char *staging_name(const char *dest) {
    /* A short sibling name leaves room even when the destination basename is long. */
    const char *base = strrchr(dest, '/');
#ifdef _WIN32
    const char *back = strrchr(dest, '\\');
    if (back && (!base || back > base))
        base = back;
#endif
    size_t prefix = base ? (size_t)(base - dest + 1) : 0;
    unsigned char nonce[12];
    char hex[25];
    sqlite3_randomness(sizeof nonce, nonce);
    for (size_t i = 0; i < sizeof nonce; ++i)
        snprintf(hex + 2 * i, 3, "%02x", (unsigned)nonce[i]);
    return sqlite3_mprintf("%.*s.nerp-%s.tmp", (int)prefix, dest, hex);
}

static RecoveryStatus copy_pages(sqlite3 *src, sqlite3 *target) {
    int rc = sqlite3_exec(src, "BEGIN", NULL, NULL, NULL);
    if (rc != SQLITE_OK)
        return db_error(rc, REC_IO);
    rc = current_format(src); /* First read pins the snapshot, including committed WAL pages. */
    if (rc != SQLITE_OK)
        return db_error(rc, rc == SQLITE_MISMATCH ? REC_FORMAT : REC_DAMAGED);
    sqlite3_backup *backup = sqlite3_backup_init(target, "main", src, "main");
    if (!backup)
        return db_error(sqlite3_errcode(target), REC_IO);
    int retries = 0;
    do {
        rc = sqlite3_backup_step(backup, 256);
        if (rc == SQLITE_BUSY || rc == SQLITE_LOCKED) {
            if (++retries >= 40)
                break;
            sqlite3_sleep(50);
        }
    } while (rc == SQLITE_OK || rc == SQLITE_BUSY || rc == SQLITE_LOCKED);
    int finished = sqlite3_backup_finish(backup);
    if (rc != SQLITE_DONE || finished != SQLITE_OK)
        return db_error(rc == SQLITE_DONE ? finished : rc, REC_IO);
    return REC_OK;
}

RecoveryStatus recovery_copy(const char *source, const char *destination, RecoveryCounts *counts) {
    if (!file_path(destination))
        return REC_DESTINATION;
    RecoveryStatus status = destination_free(destination);
    if (status != REC_OK)
        return status;
    sqlite3 *src = NULL, *target = NULL;
    char *temp = NULL;
    int owned = 0;
    status = open_source(source, &src);
    if (status == REC_OK) {
        temp = staging_name(destination);
        owned = temp && reserve(temp);
        if (!owned || sqlite3_open_v2(temp, &target, SQLITE_OPEN_READWRITE, NULL) != SQLITE_OK)
            status = REC_DESTINATION;
    }
    if (status == REC_OK)
        status = copy_pages(src, target);
    sqlite3_close(src); /* Releases the source snapshot before running the verification pass. */
    if (status == REC_OK && one_value(target, "PRAGMA journal_mode=DELETE", "delete") != SQLITE_OK)
        status = REC_IO;
    if (status == REC_OK)
        status = recovery_validate_open(target, counts);
    if (sqlite3_close(target) != SQLITE_OK && status == REC_OK)
        status = REC_IO;
    if (status == REC_OK)
        status = destination_free(destination);
    if (status == REC_OK) {
        status = publish(temp, destination);
        if (status == REC_OK)
            owned = 0;
    }
    if (owned)
        discard(temp);
    sqlite3_free(temp);
    return status;
}
