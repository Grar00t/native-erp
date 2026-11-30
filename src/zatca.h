#ifndef NATIVE_ERP_ZATCA_H
#define NATIVE_ERP_ZATCA_H
#include "store.h"
#include "export.h"

typedef struct {
    const char *name, *tin;
} ZatcaParty;
typedef struct {
    ExportReceipt xml;
    char *qr_base64;
    char previous_xml_hash[65];
    const char *stamp_status, *clearance_status;
} ZatcaExport;
/* Offline subset. Parties are explicit; no seller identity is inferred from a purchase. */
int zatca_export_invoice(Store *, const char *company, const char *invoice,
                         const ZatcaParty *seller, const ZatcaParty *buyer,
                         const char *iso8601_timestamp, ZatcaExport *out);
void zatca_export_free(ZatcaExport *);
char *zatca_tlv_encode(const char *seller, const char *vat_number, const char *timestamp,
                       int64_t total_with_vat_halalas, int64_t vat_halalas);
int zatca_tlv_decode(const char *base64, char fields[5][256], size_t lengths[5]);
/* Hooks deliberately have no credential or network implementation. */
const char *zatca_stamp_status(void);
const char *zatca_clearance_status(void);
#endif
