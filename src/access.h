#ifndef NATIVE_ERP_ACCESS_H
#define NATIVE_ERP_ACCESS_H
#include "store.h"

/* Default deny. A user may act on a company through a role granted for that company or
   for every company ('*'). Every denial is appended to the audit hash chain. */

/* 1 allowed, 0 denied, -1 query error. Writes nothing. */
int access_allowed(Store *s, const char *user, const char *company, const char *module,
                   const char *action);
/* Returns 1 when allowed. Otherwise appends a DENIED event (company NULL for workspace
   scope or an unknown company), sets s->error to "DENIED:<module>.<action>" and returns 0. */
int access_require(Store *s, const char *user, const char *company, const char *module,
                   const char *action, const char *target);
/* Records a denial (reason NULL means NO_PERMISSION) and sets s->error to
   "DENIED:<module>.<action>[:<reason>]". Always returns 0. Call outside a write transaction. */
int access_deny(Store *s, const char *user, const char *company, const char *module,
                const char *action, const char *target, const char *reason);

/* The first user of an empty user table becomes admin of every company. Returns 1 when
   `user` exists afterwards. */
int access_bootstrap(Store *s, const char *user, const char *display);
int access_user_add(Store *s, const char *actor, const char *name, const char *display);
int access_grant(Store *s, const char *actor, const char *user, const char *company,
                 const char *role);
/* Creates the company and grants the creator admin on it. */
int access_company_create(Store *s, const char *actor, const char *code, const char *name);

/* Maker-checker. kind is "RECEIPT" or "INVOICE". Submission records the document; approval
   by a different user posts it through the purchasing core in one transaction. */
int access_submit(Store *s, const char *user, const char *company, const char *kind,
                  const char *ref, const char *po, const char *date, int64_t qty,
                  int64_t unit_price_halalas);
int access_approve(Store *s, const char *user, const char *company, const char *kind,
                   const char *ref);
#endif
