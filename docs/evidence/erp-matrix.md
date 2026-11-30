# ERP capability evidence

Evidence checked: 2026-11-30. Scope: purchasing, valuation, accounting, tax export,
and audit records. Competitor evidence is documentation, not a local execution
test. Edition, enabled modules, localization, and version affect availability.
`UNVERIFIED` means the cited material does not establish the exact capability;
it does not mean the product lacks it. Each competitor cell has one documentation
URL. NativeERP cells name CTest evidence or explicitly state `UNVERIFIED`.
Execution results belong to the [14-test Linux receipt](arch03-linux.json) and
[full CTest output](arch03-ctest.txt). All named NativeERP tests passed on the
verified code commit recorded in that receipt. The concurrent main update added
an `offline` test; the [integrated 15-test run](arch03-integration-ctest.txt) also
passes after resolving the build/documentation conflicts. No UI source differs
from that main update.

## Capability matrix

| Capability | Odoo | ERPNext | Dolibarr | Tryton | NativeERP |
|---|---|---|---|---|---|
| Multiline PO | Documented: product lines in a PO. [Docs](https://www.odoo.com/documentation/saas-18.3/applications/inventory_and_mrp/purchase/manage_deals/manage.html) | Documented: item rows in purchase orders. [Docs](https://docs.frappe.io/erpnext/purchase-order) | Documented: supplier order detail lines. [Docs](https://wiki.dolibarr.org/index.php/Module_Suppliers_Orders) | Documented: one or more ordered purchase lines. [Docs](https://docs.tryton.org/latest/modules-purchase/design.html) | `three_way_match_test` |
| Partial receipt | Documented: partial receipt and bill creation for received quantities. [Docs](https://www.odoo.com/documentation/saas-18.3/applications/inventory_and_mrp/purchase/manage_deals/manage.html) | Documented: partial receipts against remaining PO quantities. [Docs](https://docs.frappe.io/erpnext/purchase-receipt) | Documented: partially received order state. [Docs](https://wiki.dolibarr.org/index.php/Module_Suppliers_Orders) | Documented: remaining quantities create moves for later shipments. [Docs](https://docs.tryton.org/latest/modules-purchase/usage/index.html) | `three_way_match_test` |
| 3-way match | Documented: PO/receipt/bill payment control; this is not evidence of an unbypassable price-tolerance gate. [Docs](https://www.odoo.com/documentation/saas-18.4/applications/inventory_and_mrp/purchase/manage_deals/control_bills.html) | Documented: mandatory upstream documents and same-rate controls; supplier/settings exceptions apply. [Docs](https://docs.frappe.io/erpnext/buying-settings) | `UNVERIFIED`: linked purchasing workflow does not establish the requested quantity-and-price gate. [Docs](https://wiki.dolibarr.org/index.php/Module_Suppliers_Orders) | `UNVERIFIED`: purchase/invoice/stock links do not establish the requested tolerance gate. [Docs](https://docs.tryton.org/latest/modules-purchase/design.html) | `three_way_match_test` |
| Price variance | Documented: price-difference account; localization and valuation method affect postings. [Docs](https://www.odoo.com/documentation/19.0/applications/finance/accounting/get_started/inventory_valuation.html) | Documented: receipt/invoice rate variance and valuation reposting. [Docs](https://docs.frappe.io/erpnext/why-does-a-purchase-receipt-or-invoice-post-cogs-or-rate-variance-entries) | `UNVERIFIED`: core variance-account posting not established. [Docs](https://wiki.dolibarr.org/index.php/Module_Double_Entry_Accounting) | Documented: invoice-linked stock unit-price update; separate variance-account posting `UNVERIFIED`. [Docs](https://docs.tryton.org/8.2/modules-account-invoice-stock/index.html) | `price_variance_test` |
| Moving average | Documented: Average Cost / AVCO. [Docs](https://www.odoo.com/documentation/19.0/applications/finance/accounting/get_started/avg_price_valuation.html) | Documented: moving-average valuation. [Docs](https://docs.frappe.io/erpnext/fifo-and-moving-average) | Documented: average weighted price / PMP. [Docs](https://wiki.dolibarr.org/index.php/Module_Stocks_En) | Documented in 2019: average-cost method; exact rounding contract `UNVERIFIED`. [Docs](https://downloads-cdn.tryton.org/TSD2019/What%20can%20Tryton%20offer%20to%20my%20company.pdf) | `valuation_avg_test` |
| FIFO | Documented: FIFO costing. [Docs](https://www.odoo.com/documentation/19.0/applications/inventory_and_mrp/inventory/inventory_valuation/valuation_by_lots.html) | Documented: FIFO valuation. [Docs](https://docs.frappe.io/erpnext/fifo-and-moving-average) | `UNVERIFIED`: cited core valuation documentation lists standard and average weighted price. [Docs](https://wiki.dolibarr.org/index.php/Module_Stocks_En) | Documented: `product_cost_fifo` module. [Docs](https://docs.tryton.org/7.6/modules-product-cost-fifo/index.html) | `UNVERIFIED`; roadmap only; no FIFO implementation |
| Trial balance | Documented: trial-balance report. [Docs](https://www.odoo.com/documentation/19.0/applications/finance/accounting/get_started/chart_of_accounts.html) | Documented: opening, period, and closing debit/credit balances. [Docs](https://docs.frappe.io/erpnext/accounting-reports) | `UNVERIFIED`: double-entry and ledger exports documented; exact trial-balance report not established here. [Docs](https://wiki.dolibarr.org/index.php/Module_Double_Entry_Accounting) | Documented: account summaries, debits, credits, opening/closing balances. [Docs](https://docs.tryton.org/latest/modules-account/design/index.html) | `trial_balance_test` |
| Period lock | Documented: lock date with administrator exceptions; dates on or before the lock are restricted. [Docs](https://www.odoo.com/documentation/19.0/applications/finance/accounting/reporting/year_end.html) | Documented: company/date-range/document-type closure. [Docs](https://docs.frappe.io/erpnext/accounting-period) | `UNVERIFIED`: requested posting-date lock not established. [Docs](https://wiki.dolibarr.org/index.php/Module_Double_Entry_Accounting) | Documented: new account moves require an open period. [Docs](https://docs.tryton.org/latest/modules-account/design/index.html) | `period_lock_test` |
| VAT 15% | Documented: Saudi 15%, zero-rated, and exempt tax configuration. [Docs](https://www.odoo.com/documentation/19.0/applications/finance/fiscal_localizations/saudi_arabia.html) | Configurable rate and item exemptions documented; 15% configuration is an inference, not Saudi certification. [Docs](https://docs.frappe.io/erpnext/setting-up-taxes) | Configurable VAT rates/accounts documented; 15% configuration is an inference. [Docs](https://wiki.dolibarr.org/index.php/Module_Double_Entry_Accounting) | Percentage taxes documented; 15% configuration is an inference. [Docs](https://docs.tryton.org/latest/modules-account/design/index.html) | `zatca_tlv_test`; line-level integer arithmetic and tax totals |
| ZATCA P2 XML+QR | Documented: Saudi e-invoicing module, UBL 2.1, onboarding, clearance/reporting, and QR. [Docs](https://www.odoo.com/documentation/19.0/applications/finance/fiscal_localizations/saudi_arabia.html) | `UNVERIFIED`: Saudi-specific app/integration must be evaluated separately. [Docs](https://docs.frappe.io/erpnext/uae-vat-201-and-saudi-zatca-questions) | `UNVERIFIED`: core customer-invoice documentation does not establish Phase 2 support. [Docs](https://wiki.dolibarr.org/index.php/Module_Customers_Invoices) | `UNVERIFIED`: accounting documentation does not establish Saudi Phase 2 support. [Docs](https://docs.tryton.org/latest/modules-account/design/index.html) | `zatca_tlv_test`: offline XML subset, tags 1–5 and PIH linkage; `STAMP=UNVERIFIED`, `CLEARANCE=UNVERIFIED`; Phase 2 compliance `UNVERIFIED` |
| Offline single-file | `UNVERIFIED`: on-premise documentation does not establish a single-file business database. [Docs](https://www.odoo.com/documentation/19.0/administration/on_premise.html) | Documented server dependencies include database and Redis/Valkey; single-file business database `UNVERIFIED`. [Docs](https://docs.frappe.io/framework/user/en/installation) | Documented on-premise PHP/web-server/database installation; single-file business database `UNVERIFIED`. [Docs](https://wiki.dolibarr.org/index.php/Installation_-_Upgrade) | Documented server/database/client setup; single-file business database `UNVERIFIED`. [Docs](https://docs.tryton.org/latest/server/topics/setup_database.html) | `migrate_v1_v2_test`: offline single-file SQLite database, backup, and recovery; not single-executable packaging |
| Hash-chained audit | Documented: SHA-256 chain for secured accounting entries. [Docs](https://www.odoo.com/documentation/19.0/applications/finance/accounting/reporting/data_inalterability.html) | `UNVERIFIED`: immutable ledger/reversal entries do not establish a cryptographic chain. [Docs](https://docs.frappe.io/erpnext/immutable-ledger-in-erpnext) | Documented: read-only business-event archive with chained checksums. [Docs](https://wiki.dolibarr.org/index.php/Module_Unalterable_Archives_-_Logs) | `UNVERIFIED`: posted-entry controls do not establish a cryptographic chain. [Docs](https://docs.tryton.org/latest/modules-account/design/index.html) | `hash_chain_test` |

## Accounting and valuation boundaries

- "Offline single-file" means the business database, not the entire application.
  NativeERP retains its existing PDFium shared-library runtime; this branch adds
  no single-executable packaging claim.

- ERPNext documents a receipt debit to stock and credit to Stock Received But Not
  Billed, followed by invoice clearance of that temporary liability. Its balance
  represents received inventory still awaiting billing. See
  [purchase-cycle ledger impact](https://docs.frappe.io/erpnext/purchase-cycle-ledger-impact).
  The ledger balance can be examined through the
  [trial balance](https://docs.frappe.io/erpnext/accounting-reports).
- NativeERP's receipt valuation contract is per company and item, in integer
  halalas, rounded half up at each receipt. This table does not assert matching
  rounding behavior in the other products.
- NativeERP's lock boundary is posting date **before** `companies.lock_date`.
  Dates equal to the lock date remain eligible. Odoo's documented inclusive
  boundary differs; these are not interchangeable policies.
- A balanced trial balance establishes debit/credit equality. It does not prove
  correct account classification or tax treatment.
- FIFO remains a roadmap item for NativeERP. No FIFO capability is claimed.

## Saudi tax and Phase 2 evidence

Saudi Arabia's standard VAT rate became 15% on 2020-07-01. Zero-rated and exempt
transactions require separate treatment. The effective date is documented by
[ZATCA](https://www.zatca.gov.sa/en/RulesRegulations/VAT/Pages/About-Vat.aspx).
NativeERP's requested arithmetic is line tax = round-half-up(net halalas × 15 / 100)
and document tax = sum of line taxes. The implementation contract is not a claim
that every tax case is covered.

ZATCA's [Developer Portal Manual](https://zatca.gov.sa/en/E-Invoicing/Introduction/Guidelines/Documents/DEVELOPER-PORTAL-MANUAL.pdf)
describes UBL 2.1 validation, invoice hashing, XML submission, and QR fields.
The [technical guideline](https://zatca.gov.sa/en/E-Invoicing/Introduction/Guidelines/Documents/E-invoicing-Detailed-Technical-Guideline.pdf)
describes CSID onboarding, signing/authentication, and clearance/reporting flows.
The [portal toolbox manual](https://www.zatca.gov.sa/en/E-Invoicing/SystemsDevelopers/ComplianceEnablementToolbox/Documents/Developer%20Portal%20User%20Manual.pdf)
identifies secp256k1 requirements. Standard tax invoices use clearance before
delivery; simplified invoices use reporting. "Real-time clearance" is therefore
not a description of every invoice category.

The NativeERP offline artifact is a **UBL 2.1 subset**, not a certified Phase 2
invoice. XML well-formedness does not prove XSD or ZATCA business-rule acceptance.
Five TLV tags do not supply the Phase 2 cryptographic fields. A SHA-256 receipt
over exact exported bytes is a file-integrity receipt; it is not a substitute for
ZATCA's transformed/canonicalized invoice digest or ECDSA cryptographic stamp.
PIH is linked to the previous exported invoice XML hash recorded by the audit
chain for this offline workflow. Portal acceptance of that workflow is
`UNVERIFIED`.

`STAMP=UNVERIFIED` and `CLEARANCE=UNVERIFIED` remain explicit hooks. This branch
does not obtain a CSID, generate a secp256k1 signature, contact FATOORA, or claim
portal sandbox acceptance. Core tax processing opens no network connection.

Integration waves continued during 2026. ZATCA's
[wave 25 announcement](https://zatca.gov.sa/en/MediaCenter/News/Pages/Wave25-E-invoicing.aspx),
dated 2026-07-24, sets 2027-02-01 as that wave's integration deadline and lists
its revenue criteria. This is one verified wave, not a claim about an individual
taxpayer's notice or deadline.

## Audit boundary

An append-only API/SQL policy and SHA-256 chain can detect changes when verified
against retained chain records. A local administrator who can rewrite the
database and recompute every later hash is outside the protection of an
unanchored local chain. A retained external chain head or trusted backup is
needed to detect replacement of the entire history. No signature, external
timestamp service, or remote anchor is claimed.

## Unverified delivery axes

`STAMP`, `CLEARANCE`, full ZATCA Phase 2 validation, FIFO, and Windows UI acceptance
remain `UNVERIFIED`. UI work belongs to PR1 and is outside this branch.
