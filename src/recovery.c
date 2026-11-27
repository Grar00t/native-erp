#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "recovery.h"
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
    return rc == SQLITE_OK ? one_value(db, "PRAGMA user_version", "1") : rc;
}

static int schema_matches(sqlite3 *db) {
    Store reference;
    if (!store_open(&reference, ":memory:"))
        return 0;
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

RecoveryStatus recovery_validate_open(sqlite3 *db, RecoveryCounts *counts) {
    if (!db)
        return REC_SOURCE;
    int rc = sqlite3_exec(db, "BEGIN", NULL, NULL, NULL);
    if (rc != SQLITE_OK)
        return db_error(rc, REC_IO);
    RecoveryStatus status = REC_OK;
    rc = current_format(db);
    if (rc != SQLITE_OK)
        status = db_error(rc, rc == SQLITE_MISMATCH ? REC_FORMAT : REC_DAMAGED);
    else if (!schema_matches(db))
        status = REC_FORMAT;
    else if (one_value(db, "PRAGMA integrity_check", "ok") != SQLITE_OK)
        status = REC_DAMAGED;
    else if (!no_rows(db, "PRAGMA foreign_key_check"))
        status = REC_RELATIONS;
    else if (
        !no_rows(
            db,
            "SELECT 1 FROM po p WHERE "
            "(SELECT coalesce(sum(qty),0) FROM receipt WHERE company=p.company AND po=p.ref)>p.qty "
            "OR (SELECT coalesce(sum(qty),0) FROM invoice WHERE company=p.company AND po=p.ref)>"
            "(SELECT coalesce(sum(qty),0) FROM receipt WHERE company=p.company AND po=p.ref) LIMIT "
            "1") ||
        !no_rows(db, "SELECT 1 FROM invoice i JOIN po p ON p.company=i.company AND p.ref=i.po "
                     "WHERE i.price<>p.price LIMIT 1"))
        status = REC_MATCH;
    else if (!read_counts(db, counts))
        status = REC_IO;
    rc = sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL); /* End this read transaction. */
    return status == REC_OK && rc != SQLITE_OK ? REC_IO : status;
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
