#ifndef NATIVE_ERP_PAM_H
#define NATIVE_ERP_PAM_H
#include "store.h"
#include <stddef.h>

/* Property and Asset Management on top of the Oracle EBS Fixed Assets register.
   Every write names the acting user, checks a 'pam.<action>' permission for the company, runs
   in one transaction and appends one audit event. Functions return 1 (or an id > 0) on success;
   0 on failure with a stable code in s->error (for example "SAME_PERSON", "TRANSFER_OPEN"). */

/* Register columns, in the order of the department spreadsheets. */
enum PamField {
    PAM_TAG,
    PAM_STOCK_NO,
    PAM_DESCRIPTION,
    PAM_HR,
    PAM_SERIAL,
    PAM_MANUFACTURER,
    PAM_CC,
    PAM_PO,
    PAM_COST,
    PAM_MLOC,
    PAM_SLOC,
    PAM_DATE_RECEIVED,
    PAM_DATE,
    PAM_CAT,
    PAM_MONTH,
    PAM_REMARKS,
    PAM_FIELDS
};

/* Scan results. */
enum PamScan { PAM_SCAN_FOUND = 1, PAM_SCAN_UNEXPECTED, PAM_SCAN_NOT_IN_REGISTER, PAM_SCAN_REPEAT };

int pam_department_add(Store *s, const char *user, const char *company, const char *code,
                       const char *name_en, const char *name_ar);
int pam_location_add(Store *s, const char *user, const char *company, const char *s_loc,
                     const char *m_loc, const char *department, const char *custodian);
/* Department membership scopes queue reads. One user has one PAM role in one department. */
int pam_member_add(Store *s, const char *user, const char *company, const char *department,
                   const char *member, const char *role);

/* Read visibility only: owning department or an actionable transfer's destination department.
   Returns 1 visible, 0 absent/outside scope, -1 on a database error; does not grant actions. */
int pam_asset_visible(Store *s, const char *user, const char *company, int64_t asset);

/* One spreadsheet row. Values are stored as entered; data-quality rules raise flags and
   pending lookups. Returns the asset id, or 0 ("DUPLICATE_TAG:<file>:<row>", ...). */
int64_t pam_import_row(Store *s, const char *user, const char *company, const char *department,
                       const char *source_file, int64_t source_row,
                       const char *const fields[PAM_FIELDS]);

int pam_lookup_review(Store *s, const char *user, const char *company, const char *kind,
                      const char *raw, const char *canonical);
/* decision/value by rule: SLOC_FORMAT ACCEPT (value = corrected S/LOC or empty for the
   normalised one; applies to every row with the same as-entered value); SLOC_UNKNOWN
   LOCATION_ADDED; ZERO_COST_BUNDLED COMPONENT (value = priced TAG on the same P.O.) |
   FINANCE (value = amount) | CONFIRMED (value = reason); NO_SERIAL_REASON REASON (value);
   COST_UNPARSED AMOUNT (value); DATE_RECEIVED_UNPARSED / DATE_UNPARSED DATE (value YYYY-MM-DD). */
int pam_flag_resolve(Store *s, const char *user, const char *company, int64_t asset,
                     const char *rule, const char *decision, const char *value);
int pam_assign_tag(Store *s, const char *user, const char *company, int64_t asset, const char *tag);

/* Inventory. A scan never updates the register. */
int64_t pam_session_open(Store *s, const char *user, const char *company, const char *s_loc);
int pam_scan(Store *s, const char *user, const char *company, int64_t session, const char *tag,
             const char *device);
int pam_session_close(Store *s, const char *user, const char *company, int64_t session);

int pam_exception_verify(Store *s, const char *user, const char *company, int64_t id);
int pam_exception_close(Store *s, const char *user, const char *company, int64_t id, int temporary,
                        const char *reason);
int64_t pam_exception_convert(Store *s, const char *user, const char *company, int64_t id,
                              const char *move_type, const char *reason, const char *return_date);

/* Transfers: both custodians (origin and destination location) approve; neither may be the
   requester. Temporary moves are approved but never posted. */
int64_t pam_transfer_create(Store *s, const char *user, const char *company, const char *tag,
                            const char *to_s_loc, const char *move_type, const char *reason,
                            const char *return_date);
int pam_transfer_decide(Store *s, const char *user, const char *company, int64_t id, int approve,
                        const char *note);
int pam_transfer_withdraw(Store *s, const char *user, const char *company, int64_t id);

/* Posting batches record what was posted to Oracle (Asset Workbench, Mass Transfers or
   FA_TRANSFER_PUB). Recording a line as posted moves the asset in the register. */
int64_t pam_batch_create(Store *s, const char *user, const char *company, const char *method);
int pam_batch_add(Store *s, const char *user, const char *company, int64_t batch, int64_t transfer);
int pam_batch_lock(Store *s, const char *user, const char *company, int64_t batch);
int pam_batch_record(Store *s, const char *user, const char *company, int64_t batch,
                     int64_t transfer, int posted, const char *oracle_ref, const char *message);

int64_t pam_disposal_request(Store *s, const char *user, const char *company, const char *tag,
                             const char *reason);
int pam_disposal_decide(Store *s, const char *user, const char *company, int64_t id, int approve,
                        const char *note);
int pam_disposal_remove(Store *s, const char *user, const char *company, int64_t id,
                        const char *oracle_ref);

/* Evidence files stay in the workspace; the register stores only their metadata and digest. */
int pam_document_validate(Store *s, const char *user, const char *company, int64_t asset,
                          const char *kind);
int64_t pam_document_add(Store *s, const char *user, const char *company, int64_t asset,
                         const char *kind, const char *path, const char *sha256);

/* Recomputes every queue count; *drift receives the number of rows that differed. */
int pam_summary_reconcile(Store *s, const char *user, const char *company, int64_t *drift);

/* Parsers shared with the tests. Amount: digits with optional thousands commas and up to two
   decimals, optional "SAR" prefix -> halalas. Date: DD-Mon-YY, DD-Mon-YYYY or YYYY-MM-DD. */
int pam_parse_amount(const char *text, int64_t *halalas);
int pam_parse_date(const char *text, char out[11]);
int pam_sloc_normalise(const char *raw, char *out, size_t size);
int pam_sloc_valid(const char *s_loc);
#endif
