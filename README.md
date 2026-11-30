# Native ERP

C11 desktop application for Windows x64. The GUI uses Win32, winsqlite3, WIC and PDFium.

## Open a workspace

Run `NativeERP.exe` with `pdfium.dll` in the same directory. The release also includes the optional `pdf-inspect.exe` command-line tool.

The first launch opens an empty Arabic dashboard. **إنشاء شركة** opens the company form. **English** switches the shell, menus and tools to English. The language preference is stored in the workspace directory.

- The seven cards count companies, contracts, purchase orders, receipts, supplier invoices, journal entries and events across the open database.
- The chart counts five register types for the company selected in the header. **Recent references** groups that company's events by reference, counts the events in each group and shows the five most recently updated groups. Cards, chart and preview share one SQLite snapshot. A read error displays **Unavailable**. An empty workspace shows seven zeros and **Create company**.
- Double-click a preview row or press Enter to open its purchase order when its latest action is an order, receipt or invoice. Other references open their history. Enter a search term or select a register filter to see transaction rows. **Register** opens the complete register.
- **Ctrl+K** focuses the search field. Search matches references, descriptions and states. Arabic matching is literal and ASCII matching is case-insensitive. The status line gives the displayed and matching counts, with up to 500 rows displayed.
- **Transactions** opens the existing posting form. Contracts move from draft to active to closed. An order has one line. Receipts cannot exceed its remaining quantity. Invoices use its unit price and the received, unbilled quantity.
- Journal postings require two different account codes and a positive amount. Posted entries reject updates and deletes. Amounts use signed 64-bit SAR halalas. Invoicing and journal posting are separate operations.
- **Purchasing → Order reconciliation** opens the order statement. Double-clicking an order, receipt or invoice opens its order. Preparing a receipt or invoice fills the form for review. **Save JSON** creates a new file and displays the SHA-256 of its exact UTF-8 bytes. [Purchasing guide](docs/purchasing-ar.md)

## Storage and recovery

The default database is `%LOCALAPPDATA%\NativeERP\records.sqlite3`. Set `NATIVE_ERP_WORKSPACE` to change the directory. **Workspace → Open existing workspace** opens the selected database in a separate window.

1. **Back up workspace** takes a snapshot of committed transactions and verifies it before publishing the new file.
2. **Restore workspace → Verify source** checks schema v1, integrity, foreign keys, quantities and invoice prices. It displays the seven register counts.
3. **Restore to new file** requires an unused local destination without SQLite sidecars. **Open restored file** opens that copy.

```powershell
.\NativeERP.exe --recover
.\NativeERP.exe --workspace-file "D:\ERP\Recovered records.sqlite3"
```

A damaged default opens recovery. Backups contain the seven database registers. Copy external documents, images and language preferences separately. The database is unencrypted and uses Windows file permissions.

## Documents and support

- **PDF workspace** opens local PDFs up to 256 MiB. Inspect top-level text objects, search page text, rotate, merge, reorder, extract, print or export a page to PNG at 150 DPI. Edits save to a new copy. Standard-font replacement supports printable ASCII in Helvetica, Courier and Times-Roman. Other fonts use characters present in the selected object. Arabic extraction depends on the source mapping. Arabic shaping for replacement, OCR, passwords and signature preservation are unsupported.
- **Process image** decodes the first WIC frame. Crop, flip, rotate or resize and save JPEG, PNG, BMP or GIF. Output width is capped at 16,000 px. Resized output is capped at 16,000 px high and 64,000,000 pixels. JPEG limits use 1,000-byte kB. Quality runs from 95 down to 5 in steps of 5. An unmet byte limit returns an error.
- **Support** opens a user-selected Windows provider. Quick Assist uses the internet. Remote Desktop prompts for credentials and can use a LAN. The existing Windows Remote Assistance invitation command is also available.

## Build and verify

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

The Linux `offline` test counts calls to `socket`, `connect`, `sendto`, `sendmsg` and `getaddrinfo` using LD_PRELOAD. It checks zero in `pdf-inspect` and the store, order and recovery tests. The positive control opens one AF_INET socket. To print the per-process counts, run `ctest --test-dir build-linux -R offline -V`. Windows desktop acceptance gates merge.

[Prior Linux dashboard receipt](docs/evidence/arch01-linux.json) · [Prior network syscall trace](docs/evidence/arch01-network.txt) · [Image and PDF limits](docs/tools.tsv) · [Earlier desktop receipt](docs/evidence/acceptance.json)
