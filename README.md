# Native ERP

A desktop ERP for one or more companies in one local SQLite file. The C11 core (`src/`,
library `records`) holds companies, contracts, purchase orders, receipts, supplier invoices,
accounts, journals, stock valuation, backup and recovery; amounts are int64 SAR halalas.
`ui/` is an Avalonia front end over the core, loaded as `liberpcore.so` / `erpcore.dll`.
`src/sheet.c` is the spreadsheet foundation: validated workbook cells with deterministic CSV and XLSX export bytes.
`src/pam.c` adds property and asset management over the Oracle EBS Fixed Assets register: the
department tag spreadsheets imported as entered with data-quality flags, inventory scans that
never move an asset, exceptions verified by a second person, transfers approved by both
custodians, and posting batches that record the Oracle reference (`pam_test`, `PamTests`).
The Windows Win32 GUI (`NativeERP.exe`) remains until the Avalonia app passes all 14 desktop
checks; it calls the core directly and does not enforce roles.

Every `erp_api` call names the acting user; the core denies by default and appends each
denial to the audit hash chain (`AccessTests`). Receipts and supplier invoices post only
when a second user approves them (`AccessTests`, `AcceptanceTests`). The acting user is the
operating-system account name; no passwords are stored, and anyone who can write the
database file can bypass the application (`WorkspaceTests`).

## Build

Linux: a C11 compiler, CMake 3.20+, the SQLite development package (with FTS5), the .NET 8
SDK, and PDFium `chromium/8179` (`pdfium-linux-x64.tgz`, SHA-256
`b4766a6bf2856efbcc6c3cc7d6ae9022bdc6bb36ddc1acdd92d1f1873f773f4b`) extracted to
`.deps/linux`. .NET 8 builds roll forward to newer installed runtimes such as .NET 10.
`ui/build.sh` builds the core, the app and the tests with .NET and Avalonia telemetry off.

```sh
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux
```

Windows x64: Visual Studio 2022 with the Windows SDK, then `.\scripts\Build.ps1`
(PDFium archive SHA-256 `836a77c9053f624839c66010cddea7b675628a36b8831d2330178bb169d241b6`).

## Test

```sh
ctest --test-dir build-linux --output-on-failure
ctest --test-dir build-linux/doc-gates --output-on-failure
dotnet test ui/NativeErp.Ui.Tests -c Release
```

The dotnet tests render every screen in English and Arabic, light and dark, to
`docs/screens/*.png` with SHA-256 in `docs/screens/manifest.tsv`, and fail on text contrast
below 4.5:1, text outside its container, or an Arabic layout that is not the mirror of the
English one (`ScreenTests`). With `ERP_SCALE_DIR=<dir>` set, `ScaleTests` generates 100k,
500k and 1M documents from a fixed seed and writes `<dir>/measurements.tsv`.
`build-linux/writer_bench` runs two concurrent writers against one file.

On Windows, `.\scripts\Test-Desktop.ps1 -Exe <NativeERP.exe> -Evidence <dir>` runs the
desktop acceptance checks.

## Run

`ui/NativeErp.Ui/bin/Release/net8.0/NativeErp.Ui`, or `NativeERP.exe` with `pdfium.dll`.
The database is `records.sqlite3` in `NATIVE_ERP_WORKSPACE`, else in the per-user data
directory. The first user to open an empty workspace becomes its administrator.
`audit-verify <database>` checks the event hash chain: exit 0 valid, 1 invalid, 2 bad
arguments.
