/* C ABI for the documents module (P/Invoke from the Avalonia front end and its local file
   host). Writes return 1 / 0 with the code in erp_error. Reads return malloc-owned memory that
   the caller releases with erp_free. Permission checks live in docstore.c. */
#include "docstore.h"
#include <stdint.h>
#include <stdlib.h>

#if defined(_WIN32)
#define ERP_API __declspec(dllexport)
#else
#define ERP_API __attribute__((visibility("default")))
#endif

ERP_API int erp_doc_bits(Store *s, const char *user, const char *company, int64_t doc) {
    return docstore_bits(s, user, company, doc);
}
ERP_API int erp_doc_create(Store *s, const char *user, const char *company, const char *title,
                           const char *mime, const unsigned char *bytes, int64_t size,
                           int64_t *doc) {
    return docstore_create(s, user, company, title, mime, bytes, size, doc);
}
ERP_API int erp_doc_version(Store *s, const char *user, const char *company, int64_t doc,
                            const unsigned char *bytes, int64_t size, int64_t *version) {
    return docstore_version(s, user, company, doc, bytes, size, version);
}
ERP_API int erp_doc_approve(Store *s, const char *user, const char *company, int64_t doc,
                            int64_t version) {
    return docstore_approve(s, user, company, doc, version);
}
ERP_API int erp_doc_share(Store *s, const char *user, const char *company, int64_t doc,
                          const char *kind, const char *principal, const char *permission,
                          const char *expires_at) {
    return docstore_share(s, user, company, doc, kind, principal, permission, expires_at);
}
ERP_API int erp_doc_link(Store *s, const char *user, const char *company, int64_t doc,
                         const char *record_type, const char *record_id) {
    return docstore_link(s, user, company, doc, record_type, record_id);
}
ERP_API int erp_doc_read(Store *s, const char *user, const char *company, int64_t doc,
                         int64_t version, unsigned char **bytes, int64_t *size) {
    return docstore_read(s, user, company, doc, version, bytes, size);
}
ERP_API char *erp_doc_list(Store *s, const char *user, const char *company, int filter,
                           const char *term, int64_t after, int limit) {
    return docstore_list(s, user, company, filter, term, after, limit);
}
ERP_API char *erp_doc_detail(Store *s, const char *user, const char *company, int64_t doc) {
    return docstore_detail(s, user, company, doc);
}
ERP_API char *erp_doc_for_record(Store *s, const char *user, const char *company,
                                 const char *record_type, const char *record_id) {
    return docstore_for_record(s, user, company, record_type, record_id);
}
/* token must hold 65 bytes. */
ERP_API int erp_doc_token(Store *s, const char *user, const char *company, int64_t doc,
                          const char *permission, int ttl_seconds, char *token) {
    return docstore_token_issue(s, user, company, doc, permission, ttl_seconds, token);
}
ERP_API int erp_doc_token_check(Store *s, const char *token, const char *user, int64_t doc,
                                const char *need, char *company, int company_size,
                                int *granted) {
    return docstore_token_check(s, token, user, doc, need, company,
                                company_size > 0 ? (size_t)company_size : 0, granted);
}
