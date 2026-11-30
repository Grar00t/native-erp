#ifndef NATIVE_ERP_AUDIT_SCHEMA_H
#define NATIVE_ERP_AUDIT_SCHEMA_H
#include <stddef.h>
static const char *const audit_schema_sql[] = {
    "ALTER TABLE event ADD COLUMN data TEXT NOT NULL DEFAULT ''",
    "ALTER TABLE event ADD COLUMN payload TEXT NOT NULL DEFAULT ''",
    "ALTER TABLE event ADD COLUMN prev_hash TEXT NOT NULL DEFAULT ''",
    "ALTER TABLE event ADD COLUMN hash TEXT NOT NULL DEFAULT ''",
    "CREATE TABLE invoice_exports(company TEXT NOT NULL,ref TEXT NOT NULL,"
    "xml TEXT NOT NULL,qr TEXT NOT NULL,xml_hash TEXT NOT NULL CHECK(length(xml_hash)=64),"
    "previous_xml_hash TEXT NOT NULL CHECK(length(previous_xml_hash)=64),"
    "event_id INTEGER NOT NULL UNIQUE REFERENCES event(id),PRIMARY KEY(company,ref),"
    "FOREIGN KEY(company,ref) REFERENCES invoice(company,ref))",
    "CREATE TRIGGER invoice_exports_update BEFORE UPDATE ON invoice_exports "
    "BEGIN SELECT RAISE(ABORT,'EXPORTED');END",
    "CREATE TRIGGER invoice_exports_delete BEFORE DELETE ON invoice_exports "
    "BEGIN SELECT RAISE(ABORT,'EXPORTED');END",
    NULL};
#endif
