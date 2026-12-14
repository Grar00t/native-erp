#ifndef NATIVE_ERP_DOCSTORE_H
#define NATIVE_ERP_DOCSTORE_H
#include "store.h"
#include <stddef.h>

/* Documents module. Every call names the acting user and is denied unless the user's
   effective permission on the document covers the action; denials go to the audit chain
   through access_deny. Effective permission is the union of:
     role documents.view    -> VIEW              (every document of the company)
     role documents.create  -> VIEW|COMMENT|EDIT (and creating documents)
     role documents.approve -> VIEW|COMMENT|APPROVE
     creator of the document -> VIEW|COMMENT|EDIT
     unexpired share to the user or one of the user's roles:
       view VIEW, comment VIEW|COMMENT, edit VIEW|COMMENT|EDIT, approve VIEW|APPROVE */
enum { DOC_VIEW = 1, DOC_COMMENT = 2, DOC_EDIT = 4, DOC_APPROVE = 8 };
enum DocFilter { DOC_ALL, DOC_RECENT, DOC_SHARED, DOC_LINKED, DOC_AWAITING };

/* Bits for a share/token permission name; 0 for an unknown name. */
int docstore_permission_bits(const char *permission);
/* Effective bits of `user` on document `doc` of `company`; 0 when the document is not in
   the company or the user has no access; -1 on a query error. Writes nothing. */
int docstore_bits(Store *s, const char *user, const char *company, int64_t doc);

int docstore_create(Store *s, const char *user, const char *company, const char *title,
                    const char *mime, const void *bytes, int64_t size, int64_t *doc);
/* Appends a version; earlier versions and their files are never changed. The document
   returns to PENDING. */
int docstore_version(Store *s, const char *user, const char *company, int64_t doc,
                     const void *bytes, int64_t size, int64_t *version);
/* Approves `version`, which must be the current version, by a user other than its author. */
int docstore_approve(Store *s, const char *user, const char *company, int64_t doc,
                     int64_t version);
/* kind "user" or "role"; expires_at NULL/"" for none or "YYYY-MM-DDTHH:MM:SSZ" in the future.
   The granter must hold every bit being granted and EDIT. */
int docstore_share(Store *s, const char *user, const char *company, int64_t doc,
                   const char *kind, const char *principal, const char *permission,
                   const char *expires_at);
/* record_type contract|po|receipt|invoice|asset; the record must exist in the company. */
int docstore_link(Store *s, const char *user, const char *company, int64_t doc,
                  const char *record_type, const char *record_id);
/* version 0 reads the current version. The bytes are checked against the stored SHA-256.
   *bytes is malloc-owned. */
int docstore_read(Store *s, const char *user, const char *company, int64_t doc,
                  int64_t version, unsigned char **bytes, int64_t *size);

/* JSON, malloc-owned. Keyset paging: `after` is the sort key of the last row of the previous
   page (0 for the first page), never an offset. term: "" or at least 3 characters. */
char *docstore_list(Store *s, const char *user, const char *company, int filter,
                    const char *term, int64_t after, int limit);
char *docstore_detail(Store *s, const char *user, const char *company, int64_t doc);
char *docstore_for_record(Store *s, const char *user, const char *company,
                          const char *record_type, const char *record_id);

/* A bearer token for one document, one user and one permission, valid ttl_seconds (1..3600).
   token receives 64 hex characters and a terminator. */
int docstore_token_issue(Store *s, const char *user, const char *company, int64_t doc,
                         const char *permission, int ttl_seconds, char token[65]);
/* Accepts the token only for the same document and user, before expiry, when the token's
   permission covers `need` and the user still holds it. company receives the document's
   company (at least 97 bytes); granted (optional) the bits held by both the token and the user. */
int docstore_token_check(Store *s, const char *token, const char *user, int64_t doc,
                         const char *need, char *company, size_t company_size, int *granted);
#endif
