#include "order.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x)                                                                                   \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(x)) {                                                                                \
            fprintf(stderr, "order check %d at %d: %s\n", checks, __LINE__, #x);                   \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

static int save(const char *path, const char *data, size_t size) {
    FILE *f = fopen(path, "wb");
    if (!f)
        return 0;
    int ok = fwrite(data, 1, size, f) == size;
    return fclose(f) == 0 && ok;
}
int main(int argc, char **argv) {
    if (argc != 3)
        return 2;
    Store db;
    int checks = 0;
    CHECK(store_open(&db, argv[1]));
    CHECK(order_read(&db, "UI-TEST", "PO-4") == NULL && !strcmp(db.error, "ORDER_NOT_FOUND"));
    CHECK(store_write(&db, COMPANY, "UI-TEST", "Acceptance workspace", "", "", ""));
    CHECK(store_write(&db, COMPANY, "B", "شركة أخرى", "", "", ""));
    CHECK(store_write(&db, PURCHASE, "UI-TEST", "PO-4", "Cables", "4", "125"));
    CHECK(store_write(&db, PURCHASE, "B", "PO-4", "Different order", "40", "99"));
    CHECK(store_write(&db, RECEIVE, "B", "GR-3", "PO-4", "8", ""));
    CHECK(store_write(&db, INVOICE, "B", "INV-2", "PO-4", "7", "99"));
    OrderStatement *s = order_read(&db, "UI-TEST", "PO-4");
    CHECK(s && s->count == 0 && s->ordered == 4 && s->received == 0 && s->invoiced == 0);
    size_t empty_len = 0, size = 0;
    char *empty = order_json(s, &empty_len);
    CHECK(empty && empty_len == strlen(empty) && strstr(empty, "\"receipts\":[]") &&
          strstr(empty, "\"invoices\":[]"));
    free(empty);
    order_free(s);
    CHECK(store_write(&db, RECEIVE, "UI-TEST", "GR-3", "PO-4", "3", ""));
    CHECK(store_write(&db, INVOICE, "UI-TEST", "INV-2", "PO-4", "2", "125"));
    s = order_read(&db, "UI-TEST", "PO-4");
    CHECK(s && s->ordered == 4 && s->received == 3 && s->invoiced == 2 && s->unit_price == 125);
    CHECK(s->count == 2 && s->documents[0].operation == RECEIVE &&
          s->documents[1].operation == INVOICE);
    CHECK(!strcmp(s->documents[0].reference, "GR-3") &&
          !strcmp(s->documents[1].reference, "INV-2"));
    char *json = order_json(s, &size);
    CHECK(json && size == strlen(json) && json[size - 1] == '\n');
    CHECK(save(argv[2], json, size));
    CHECK(!store_write(&db, INVOICE, "UI-TEST", "excess", "PO-4", "2", "125"));
    Store other;
    CHECK(store_open_existing(&other, argv[1]));
    CHECK(store_write(&other, INVOICE, "UI-TEST", "INV-1", "PO-4", "1", "125"));
    store_close(&other);
    CHECK(!store_write(&db, INVOICE, "UI-TEST", "STALE", "PO-4", "1", "125") &&
          strstr(db.error, "MATCH_FAILED"));
    size_t size2;
    char *again = order_json(s, &size2);
    CHECK(again && size == size2 && !memcmp(json, again, size));
    free(again);
    order_free(s);
    s = order_read(&db, "UI-TEST", "PO-4");
    CHECK(s && s->received - s->invoiced == 0 && s->ordered - s->received == 1);
    CHECK(!strcmp(s->documents[1].reference, "INV-1") &&
          !strcmp(s->documents[2].reference, "INV-2"));
    again = order_json(s, &size2);
    CHECK(again && strcmp(json, again) != 0);
    free(again);
    free(json);
    order_free(s);
    CHECK(store_write(&db, RECEIVE, "UI-TEST", "GR-4", "PO-4", "1", ""));
    CHECK(store_write(&db, INVOICE, "UI-TEST", "INV-3", "PO-4", "1", "125"));
    store_close(&db);
    CHECK(store_open_existing(&db, argv[1]));
    s = order_read(&db, "UI-TEST", "PO-4");
    CHECK(s && s->ordered == s->received && s->received == s->invoiced && s->count == 5);
    order_free(s);
    s = order_read(&db, "B", "PO-4");
    CHECK(s && s->ordered == 40 && s->received == 8 && s->invoiced == 7 && s->unit_price == 99);
    order_free(s);
    CHECK(!order_read(&db, "B", "PO-%") && !strcmp(db.error, "ORDER_NOT_FOUND"));
    CHECK(store_write(&db, PURCHASE, "B", "أمر'١", "نص \"مراجع\"\\سطر\nثانٍ\t",
                      "9223372036854775807", "1"));
    /* Refused either by the valuation arithmetic or by the int64 running balance. */
    CHECK(!store_write(&db, RECEIVE, "B", "ر", "أمر'١", "9223372036854775807", "") &&
          (strstr(db.error, "VALUATION_OVERFLOW") || strstr(db.error, "AMOUNT_OVERFLOW")));
    /* The maximum unit count and value both fit in a company with no other holdings. */
    CHECK(store_write(&db, COMPANY, "MAX", "Integer boundary", "", "", ""));
    CHECK(store_write(&db, PURCHASE, "MAX", "أمر'١", "نص \"مراجع\"\\سطر\nثانٍ\t",
                      "9223372036854775807", "1"));
    CHECK(store_write(&db, RECEIVE, "MAX", "ر", "أمر'١", "9223372036854775807", ""));
    s = order_read(&db, "MAX", "أمر'١");
    CHECK(s && s->received == INT64_MAX && !strcmp(s->reference, "أمر'١"));
    json = order_json(s, &size);
    CHECK(json && strstr(json, "\"ordered\":\"9223372036854775807\"") &&
          strstr(json, "نص \\\"مراجع\\\"\\\\سطر\\u000aثانٍ\\u0009") && strstr(json, "أمر'١"));
    order_free(s);
    free(json);
    CHECK(sqlite3_exec(db.db, "UPDATE invoice SET price=124 WHERE company='UI-TEST'", NULL, NULL,
                       NULL) == SQLITE_OK);
    CHECK(!order_read(&db, "UI-TEST", "PO-4") && !strcmp(db.error, "ORDER_DATA"));
    CHECK(sqlite3_exec(db.db,
                       "UPDATE po SET title=CAST(x'ff' AS TEXT) WHERE company='B' AND ref='PO-4'",
                       NULL, NULL, NULL) == SQLITE_OK);
    CHECK(!order_read(&db, "B", "PO-4") && !strcmp(db.error, "ORDER_DATA"));
    store_close(&db);
    CHECK(store_open(&db, ":memory:"));
    CHECK(store_write(&db, COMPANY, "A", "Arabic & English", "", "", ""));
    CHECK(store_write(&db, PURCHASE, "A", "MANY", "Paper", "501", "2"));
    for (int i = 500; i >= 0; --i) {
        char ref[16];
        snprintf(ref, sizeof ref, "R-%03d", i);
        if (!store_write(&db, RECEIVE, "A", ref, "MANY", "1", ""))
            return 1;
    }
    s = order_read(&db, "A", "MANY");
    CHECK(s && s->count == 501 && s->received == 501 && s->invoiced == 0);
    CHECK(!strcmp(s->documents[0].reference, "R-000") &&
          !strcmp(s->documents[500].reference, "R-500"));
    json = order_json(s, &size);
    CHECK(json && strstr(json, "R-500"));
    free(json);
    order_free(s);
    store_close(&db);
    printf("order assertions=%d\n", checks);
    return 0;
}
