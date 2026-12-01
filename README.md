# Native ERP

A desktop ERP for one or more companies, stored in one local SQLite file. The C11 core
(`src/`, library `records`) holds companies, contracts, purchase orders, receipts,
supplier invoices, accounts, journals, stock valuation, backup and recovery. Amounts are
signed 64-bit SAR halalas. The Windows GUI is Win32 (`NativeERP.exe`); PDF handling uses
PDFium.

## Build

Linux: a C11 compiler, CMake 3.20+, the SQLite development package, and PDFium
`chromium/8179` (`pdfium-linux-x64.tgz`, SHA-256
`b4766a6bf2856efbcc6c3cc7d6ae9022bdc6bb36ddc1acdd92d1f1873f773f4b`) extracted to
`.deps/linux`.

```sh
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux
```

Windows x64: Visual Studio 2022 with the Windows SDK, then `.\scripts\Build.ps1`.
The Windows PDFium archive has SHA-256
`836a77c9053f624839c66010cddea7b675628a36b8831d2330178bb169d241b6`.

## Test

```sh
ctest --test-dir build-linux --output-on-failure
ctest --test-dir build-linux/doc-gates --output-on-failure
```

On Windows, `.\scripts\Test-Desktop.ps1 -Exe <path to NativeERP.exe> -Evidence <dir>`
runs the desktop acceptance checks and writes screenshots to `<dir>`.

## Run

`NativeERP.exe` with `pdfium.dll` beside it. The database is
`%LOCALAPPDATA%\NativeERP\records.sqlite3`; set `NATIVE_ERP_WORKSPACE` to use another
directory. `NativeERP.exe --recover` opens recovery. `audit-verify <database>` checks
the event hash chain and exits 0 (valid), 1 (invalid) or 2 (bad arguments).
