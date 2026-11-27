# Native ERP

Windows desktop application for company records, purchasing, journal entries and local document work. Application sources are C11. The GUI uses Win32, the Windows SQLite library, WIC and PDFium. The default workspace starts empty.

## Run on Windows x64

Extract the entire release archive and run `NativeERP.exe`. Keep `pdfium.dll` alongside it. On first launch, enter a company code and name, then click **Create company**. Arabic is the initial language. Use **English** to switch the entire view.

1. Register a contract with a unique reference, title and value in SAR halalas. A contract moves from draft to active to closed.
2. Create a purchase order with a description, quantity and unit price. Post one or more goods receipts against its reference. An invoice must have the order's unit price and fit the unbilled received quantity. Each order in this release has one line.
3. Post a two-account journal entry with two different account codes and one positive amount. Each side receives the same amount. Posted entries reject update and delete. Account codes are free text. Matching an invoice does not automatically post a journal.
4. Use **Ctrl+K** to search the selected company. A register filter narrows results. The status line shows returned and total counts. “All records” includes financial and operational records. History has its own filter. Arabic search is literal; ASCII letters are case-insensitive.
5. **Documents → PDF workspace** opens the page viewer and text-object inspector. Open, search, select, edit within the supported font set, save a new copy, extract UTF-8, reorder, extract, merge, rotate and print the current page. A page can be exported to PNG at 150 DPI.
6. **Documents → Process image** decodes the first frame of a local file, crops, mirrors, rotates, resizes with aspect ratio preserved and writes JPEG, PNG, BMP or GIF. JPEG byte limits use decimal kilobytes. The encoder tests quality levels from 95 to 5 in steps of five and checks the actual bytes at each step. An unmet limit returns an error with the requested dimensions preserved.
7. **Support** opens Windows Quick Assist. **Support → Windows Remote Assistance** opens Windows' invitation workflow. For a configured Windows endpoint, **Support → Remote Desktop (RDP)** accepts a host and port and opens the system client with a credential prompt. This can use a LAN. ERP stays open. The Windows provider owns consent, screen transmission, remote input and session termination. Internet connectivity is required for Quick Assist.

## Purchase order reconciliation

Select the company, then **Purchasing → Order reconciliation**. Enter the order reference, or double-click an order, receipt or supplier invoice in the main register. The statement shows the linked documents, ordered, received and invoiced quantities, remaining receipts and received units available to invoice. **Prepare receipt** and **Prepare invoice** fill the posting form. Enter a new document reference before posting. The database checks the current balance and unit price at posting time.

**Save JSON** writes the displayed statement to a new file. The SHA-256 field covers those exact bytes. Review the order again to see subsequent postings. The format is independent of the display language. Integer quantities and SAR halala prices are decimal strings. The statement groups receipts and invoices under the current single-line purchase order. The Arabic guide compares purchase workflows in five ERP systems and describes the export fields. [Purchasing comparison and report](docs/purchasing-ar.md)

## Storage and scope

The default database lives in `%LOCALAPPDATA%\NativeERP\records.sqlite3`. Set `NATIVE_ERP_WORKSPACE` to select a different default directory. **Workspace → Open existing workspace** opens a selected database in a separate window with its path in the title.

### Back up and recover company records

1. In **Workspace → Back up workspace**, choose a new local filename and select **Save backup**. The app takes a snapshot of committed transactions while the workspace is open. It verifies the copy before the destination appears.
2. In **Workspace → Restore workspace**, select the backup. **Verify source** displays counts for companies, contracts, orders, receipts, invoices, journal entries and events. Choose a fresh destination and select **Restore to new file**. Existing files and names with SQLite journal sidecars are refused.
3. Select **Open restored file** and continue work in that window. Subsequent launches can select the file from **Open existing workspace** or specify it explicitly:

```powershell
.\NativeERP.exe --workspace-file "D:\ERP\Recovered records.sqlite3"
```

If the default workspace cannot open, recovery opens automatically. To start recovery directly, run `NativeERP.exe --recover`. The source and destination must be files on a local filesystem. Recovery uses the current v1 schema, including its original tables, indexes and triggers, checks SQLite integrity and foreign keys, then checks ordered, received and invoiced quantities and invoice unit prices. It accepts databases created by the 0.1.0 release. Use a unique backup filename for each snapshot.

The backup contains the seven database registers. PDFs and images opened from disk, language preferences and external files require separate copies. The SQLite file is unencrypted. Any account with read access to the backup can read its records.

This is a single-Windows-user workspace with multiple companies. Company filtering is a data-model boundary. Whoever can write the database file controls its contents. Enterprise login, RBAC, server-enforced isolation, branch permissions and a PostgreSQL service are outstanding. The financial register currently uses SAR with two decimal places. The app stores fixed-point amounts as signed 64-bit integers.

PDF processing is local. Object inspection covers top-level text objects. Full-page text search also uses PDFium's text page API. Replacement supports printable ASCII in Helvetica, Courier and Times-Roman. With other fonts it only attempts characters already present in the selected object. It checks the resulting bounding box. Output is reopened and the object text is verified. Arabic text extraction depends on mappings in the input PDF. Editable Arabic shaping, password entry, OCR and signature preservation are outside this release. New page collections import page contents; bookmarks, forms and digital signatures require separate handling. A raster-only page remains viewable and yields zero text objects. PDF input limit is 256 MiB.

## Build

Use Visual Studio 2022 with Desktop development with C++, the Windows SDK and CMake. Run PowerShell in the checkout.

```powershell
.\scripts\Build.ps1
.\build-win\Release\NativeERP.exe
```

The build verifies the pinned SHA-256 of the PDFium x64 archive before extraction. After caching it in `.deps`, `Build.ps1 -Offline` runs without a package download. No AI model, web view, Python or .NET application host is required to run the product. The Windows desktop acceptance script uses PowerShell independently of the executable.

For Linux verification of the common C11 components, install CMake, a C compiler and the SQLite development package. Extract the pinned Linux PDFium bundle to `.deps/linux`. Run `cmake -S . -B build-linux`, `cmake --build build-linux`, then `ctest --test-dir build-linux -V`. The GUI targets Windows. `pdf-inspect FILE.pdf` reports page and top-level text-object counts on either platform. Add a one-based page number to list its objects. Add the page number, zero-based object index, ASCII replacement and a new output path to replace one object.

## Evidence

[Arabic design and requirements review](docs/review-ar.md) · [Image and PDF coverage](docs/tools.tsv) · [Verification](docs/verification.md)

Keep release binaries, private company data and test workspaces out of Git. Package creation runs the acceptance checks and writes a receipt from their exit codes and the packaged binaries.
