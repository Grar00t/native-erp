# Native ERP

C11 desktop application for Windows x64. The GUI uses Win32, winsqlite3, WIC and PDFium.

## Open a workspace

Run `NativeERP.exe` with `pdfium.dll` in the same directory. The release also includes the optional `pdf-inspect.exe` command-line tool.

The first launch opens an empty Arabic dashboard. **إنشاء شركة** opens the company form. **English** switches the shell, menus and tools to English. The language preference is stored in the workspace directory.

- The seven cards count companies, contracts, purchase orders, receipts, supplier invoices, journal entries and events across the open database.
- The chart counts five register types for the company selected in the header. **Recent references** groups that company's events by reference, counts the events in each group and shows the five most recently updated groups. Cards, chart and preview share one SQLite snapshot. A read error displays **Unavailable**. An empty workspace shows seven zeros and **Create company**.
- Double-click a preview row or press Enter to open its purchase order when its latest action is an order, receipt or invoice. Other references open their history. Enter a search term or select a register filter to see transaction rows. **Register** opens the complete register.
- **Ctrl+K** focuses the search field. Search matches references, descriptions and states. Arabic matching is literal and ASCII matching is case-insensitive. The status line gives the displayed and matching counts, with up to 500 rows displayed.
- **Transactions** opens the posting form. Contracts move from draft to active to closed. This form retains its single-line purchasing workflow. Receipts cannot exceed the remaining quantity. The multiline domain API described below is separate from this form.
- The existing journal form retains its two-account, positive-amount workflow. Posted entries reject updates and deletes. Amounts use signed 64-bit SAR halalas. The compatibility path marks unbound account text explicitly; its invoicing and journal posting remain separate operations.
- **Purchasing → Order reconciliation** opens the order statement. Double-clicking an order, receipt or invoice opens its order. Preparing a receipt or invoice fills the form for review. **Save JSON** creates a new file and displays the SHA-256 of its exact UTF-8 bytes. [Purchasing guide](docs/purchasing-ar.md)

## Storage and recovery

The default database is `%LOCALAPPDATA%\NativeERP\records.sqlite3`. Set `NATIVE_ERP_WORKSPACE` to change the directory. **Workspace → Open existing workspace** opens the selected database in a separate window.

1. **Back up workspace** takes a snapshot of committed transactions and verifies it before publishing the new file.
2. **Restore workspace → Verify source** accepts schema v1 or v2 and checks schema, integrity, foreign keys and business relationships. V2 verification also checks line matching, valuation, journal balances and the audit chain. The dialog displays the seven original register counts.
3. **Restore to new file** requires an unused local destination without SQLite sidecars. **Open restored file** opens that copy.

```powershell
.\NativeERP.exe --recover
.\NativeERP.exe --workspace-file "D:\ERP\Recovered records.sqlite3"
```

A damaged default opens recovery. A backup contains the full business database, including v2 line tables, accounts, valuation, tax exports, audit records and company lock settings. Copy external documents, images and language preferences separately. The database is unencrypted and uses Windows file permissions.

### Schema versions

**PRAGMA application_id** remains **1313165904**. Schema version is recorded in
**PRAGMA user_version**.

| Version | Business records | Opening behavior | Recovery |
|---|---|---|---|
| 1 | Single-line purchasing headers; two-account journals; original events | Validate, publish a v1 backup, then migrate transactionally to v2 | Verify and copy without altering the source; opening the restored v1 copy migrates it |
| 2 | Purchasing lines, stock ledger, accounts, journal lines, company settings, tax exports and event hashes | Open without rerunning migration | Verify and copy all v2 tables and settings |

Before changing a durable v1 file, migration creates
**&lt;database-path&gt;.v1-backup-&lt;24-hex-characters&gt;.sqlite3**. The created
path is returned in **Store.backup_path**. A backup or validation failure stops
migration; failed schema changes are rolled back. A new in-memory database has
no durable v1 file to back up. Reopening v2 does not create another migration
backup.

Migration maps each v1 purchase, receipt and invoice to line 1, preserving
quantities, prices, references and original event counts. V1 has no item master:
the company-scoped PO reference becomes the legacy item identifier. It does not
merge unrelated orders by description. V1 amounts had no tax breakdown; the
compatibility tax code is **zero** with zero tax, preserving historical totals
without asserting a historical VAT classification. Dates come from the matching
original event when available; **1970-01-01** is the explicit fallback for a
missing legacy posting date.

Migration copies existing journal account strings with `free_text_override=1` and preserves the original journal count. If historical stock and the INVENTORY opening balance differ, the next receipt returns `INVENTORY_BALANCE_MISMATCH` and rolls back. An explicit opening journal can reconcile the documented difference. [Migration test](tests/migrate_v1_v2_test.c)

## Business-layer API

The domain API is C11 and uses the same SQLite database as the desktop
application. Quantities are whole units;
prices, net amounts, taxes, variances and balances are **int64_t** SAR halalas.
Overflow rejects the transaction.

| Area | Entry points | Evidence |
|---|---|---|
| Migration | **store_open**, **store_open_existing**; [store_migrate.h](src/store_migrate.h) | **migrate_v1_v2_test** |
| Purchasing | **purchase_order**, **purchase_receive**, **purchase_invoice**, **purchase_set_tolerance**; [purchase.h](src/purchase.h) | **three_way_match_test**, **price_variance_test** |
| Valuation and reconciliation | **purchase_valuation**, **purchase_reconciliation** | **valuation_avg_test** |
| Accounts and reports | **accounts_create**, **accounts_post**, **accounts_report**; [accounts.h](src/accounts.h) | **trial_balance_test** |
| Posting lock | **accounts_set_lock**, **accounts_check_date** | **period_lock_test** |
| Tax and offline XML | [tax.h](src/tax.h), [zatca.h](src/zatca.h) | **zatca_tlv_test** |
| Audit verification | **audit_append**, **audit_verify**; [audit.h](src/audit.h) | **hash_chain_test** |
| Export receipts | **export_finish**, **export_write**, **export_free**; [export.h](src/export.h) | Domain report tests and **hash_chain_test** |

[Prior business-layer receipts](docs/evidence/arch03-linux.json) · [Original 14-test output](docs/evidence/arch03-ctest.txt) · [Prior integration with the offline test](docs/evidence/arch03-integration-ctest.txt)

### Purchasing and valuation

Each receipt and invoice line identifies its PO line. Invoice quantity cannot
exceed received quantity minus quantities already invoiced. Company price
tolerance is an absolute difference in **unit-price halalas**, defaults to zero,
and is captured with the posted document. An accepted price difference posts
**quantity × (invoice unit price − PO unit price)** to the company's variance
account, initially **PRICE_VARIANCE**.

Receipt postings from both entry points debit **INVENTORY** and credit **GRNI**. Invoicing
clears **GRNI** to **AP**, posts the accepted price variance, and posts input tax
to **VAT_INPUT**. These operations, document lines and the event append share
one write transaction.

Average costing maintains quantity and weighted-average unit cost per company
and item. It aggregates the receipt's lines for an item, divides existing carrying
value plus incoming value by the new quantity, and rounds the unit cost half up
to one halala **once per receipt and item**. Stock-ledger rows record the resulting
quantity, average and rounding difference. The difference between rounded carrying
value and unrounded receipt valuation posts through **VALUATION_ROUNDING**, and the transaction compares the company's INVENTORY debit balance with the sum of carrying values across all items before committing.

Call **purchase_set_cost_method** before the first receipt to select **avg** or **fifo** for a company and item. Existing items default to **avg**. **purchase_issue** uses the posting order of stock-ledger layers for FIFO and the current rounded unit cost for average items. The issue credits INVENTORY, debits the specified expense account and records the issue and allocations in one transaction. The fixture receives 1,260 halalas, issues 440 and retains 820. **fifo_test** verifies the journal and both reports.

Valuation exports contain the cost method, quantity and carrying value. The average column applies to average costing. Reconciliation
exports contain received-not-invoiced quantity/value at the PO price and posted
price variance. CSV and JSON are separate receipts.

### Accounts, dates and reports

Accounts have a company-scoped code, Arabic and English names, and one of
**asset**, **liability**, **equity**, **revenue** or **expense**. New bound journal
entries require registered account codes. Posted journal headers, lines and
metadata reject changes and deletion.

The `companies.lock_date` column exposes the company's first permitted posting date.
Postings **before** that ISO date are rejected; postings on the date are allowed.
An empty lock date explicitly unlocks the company. Backup and restore preserve
this setting.

Trial balance, profit and loss, and balance sheet exports are cumulative through
the supplied **as_of** date, inclusive. Every report checks the source ledger's
debit/credit equality. The balance sheet includes current earnings in its
equation. Legacy account strings remain visible in trial balance as unclassified
until matching account definitions are provided; profit and loss and balance
sheet reject unclassified entries instead of assigning account types.

### Tax and export contracts

Tax codes are **standard** (15%), **zero** and **exempt**. Standard tax is computed
per line with quotient/remainder arithmetic equivalent to
**round_half_up(net_halalas × 15 / 100)**. Document tax is the sum of line taxes.
The tax summary exports the three categories separately.

**ExportReceipt** owns exact output bytes, their length and lowercase SHA-256.
JSON encodes monetary integers as decimal strings. Call **export_free** after
use. **export_write** writes the bytes and a **.sha256** sidecar and refuses an
existing destination or sidecar. Initialize output receipts empty; do not alias
CSV and JSON output arguments.

**zatca_export_invoice** takes explicit seller/buyer names and TINs and an
ISO 8601 timestamp. It creates a UBL 2.1 **subset** with tax amounts, PIH and a
Base64 TLV QR string containing tags 1–5. The previous XML hash is maintained
per company through audited export records. Repeating an export with the same
inputs returns the original XML and QR without advancing the chain. Changing
party information or timestamp for an exported invoice is rejected.

**STAMP=UNVERIFIED**, **CLEARANCE=UNVERIFIED**. No CSID onboarding, secp256k1
signature, FATOORA request, or Phase 2 portal acceptance is implemented. The core
tax code opens no socket. Exact-byte export hashes are distinct from ZATCA's
required transformed/canonicalized digest. See the
[capability matrix](docs/evidence/erp-matrix.md).

### Audit verification

Each event hash binds the previous binary SHA-256 digest and a canonical payload
containing its id, company, reference, action, timestamp and data. SQL triggers
reject updates and deletion. The verifier recomputes payloads and links, then
checks exported invoice hashes and their company-specific PIH sequence. It also
checks that the stored QR and PIH values match the emitted XML subset fields.

    ./build-linux/audit-verify /path/to/records.sqlite3
    ctest --test-dir build-linux --output-on-failure -R '^(migrate_v1_v2|three_way_match|price_variance|valuation_avg|trial_balance|period_lock|zatca_tlv|hash_chain)_test$'

The verifier opens the database read-only. Exit 0 means verification passed;
exit 1 means verification failed; exit 2 means command arguments were invalid.
Its target is a v2 database. To verify a v1 backup without migrating it, use
the recovery verifier.

The local chain has no external anchor. Retain a trusted backup or chain head
if the threat includes an administrator replacing and rehashing the entire
database. SHA-256 chaining does not authenticate that administrator.

## Documents and support

- **PDF workspace** opens local PDFs up to 256 MiB. Inspect top-level text objects, search page text, rotate, merge, reorder, extract, print or export a page to PNG at 150 DPI. Edits save to a new copy. Standard-font replacement supports printable ASCII in Helvetica, Courier and Times-Roman. Other fonts use characters present in the selected object. Arabic extraction depends on the source mapping. [PDF implementation](src/pdf.c)
- **Process image** decodes the first WIC frame. Crop, flip, rotate or resize and save JPEG, PNG, BMP or GIF. Output width is capped at 16,000 px. Resized output is capped at 16,000 px high and 64,000,000 pixels. JPEG limits use 1,000-byte kB. Quality runs from 95 down to 5 in steps of 5. An unmet byte limit returns an error. [Image codec](src/imagecodec.c)
- **Support** opens a user-selected Windows provider. Quick Assist uses the internet. Remote Desktop prompts for credentials and can use a LAN. The menu also offers a Windows Remote Assistance invitation. [Support providers](src/support.c)

## Build and verify

CTest uses Python 3 to resolve documentation evidence, parse exported XML and verify export bytes. Run `ctest --test-dir build-linux/doc-gates --output-on-failure` to repeat the two documentation gates. [Claim bindings](docs/claims.md)

On Windows x64, use Visual Studio 2022 Desktop development with C++, the Windows SDK, CMake and PowerShell.

```powershell
.\scripts\Build.ps1
.\scripts\Test-Desktop.ps1 -Exe (Resolve-Path .\build-win\Release\NativeERP.exe).Path -Evidence .\build-win\acceptance
. .\scripts\FileHash.ps1
Get-Sha256 (Resolve-Path .\build-win\Release\NativeERP.exe).Path
```

`Build.ps1 -Offline` uses the cached, hash-checked Windows PDFium archive in `.deps`. For a combined receipt, run `.\scripts\Verify-Dashboard.ps1 -Evidence .\build-win\acceptance`. It builds and tests a two-file GUI payload and records exit codes, binary digests, first-paint timing, working set and screenshots.

On Linux, install a C11 compiler, CMake and the SQLite development package. Verify the pinned Linux PDFium archive and extract it under `.deps/linux`. [Bundle hashes and verification conditions](docs/verification.md)

```sh
cmake -S . -B build-linux
cmake --build build-linux
ctest --test-dir build-linux -V
```

The Linux `offline` test counts calls to `socket`, `connect`, `sendto`, `sendmsg` and `getaddrinfo` using LD_PRELOAD. It checks zero in `pdf-inspect` and the store, order and recovery tests. The positive control opens one AF_INET socket. To print the per-process counts, run `ctest --test-dir build-linux -R offline -V`. [Network-call test](tests/net_check.sh)

[Prior Linux dashboard receipt](docs/evidence/arch01-linux.json) · [Prior network syscall trace](docs/evidence/arch01-network.txt) · [Image and PDF limits](docs/tools.tsv) · [Earlier desktop receipt](docs/evidence/acceptance.json)
