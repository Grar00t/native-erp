# Native ERP

A desktop ERP for one or more companies, stored in one local SQLite file. The C11 core
(`src/`, library `records`) holds companies, contracts, purchase orders, receipts,
supplier invoices, accounts, journals, stock valuation, backup and recovery. Amounts are
signed 64-bit SAR halalas. The Windows GUI is Win32 (`NativeERP.exe`); PDF handling uses
PDFium. `ui/` is an Avalonia front end over the same core, loaded as `liberpcore.so` /
`erpcore.dll`; it covers the shell, records, purchasing and the trial balance.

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

Avalonia front end (Linux, .NET 8 SDK): `ui/build.sh` builds `erpcore`, the app and the
headless tests, and runs them with .NET and Avalonia telemetry off.

## Test

```sh
ctest --test-dir build-linux --output-on-failure
ctest --test-dir build-linux/doc-gates --output-on-failure
```

`dotnet test ui/NativeErp.Ui.Tests -c Release` renders every screen in English and Arabic,
light and dark, to `docs/screens/*.png`, records their SHA-256 in `docs/screens/manifest.tsv`,
and fails on text contrast below 4.5:1, text outside its container, or an Arabic layout that
is not the mirror of the English one.

On Windows, `.\scripts\Test-Desktop.ps1 -Exe <path to NativeERP.exe> -Evidence <dir>`
runs the desktop acceptance checks and writes screenshots to `<dir>`.

## Run

`NativeERP.exe` with `pdfium.dll` beside it. The database is
`%LOCALAPPDATA%\NativeERP\records.sqlite3`; set `NATIVE_ERP_WORKSPACE` to use another
directory. `NativeERP.exe --recover` opens recovery. `audit-verify <database>` checks
the event hash chain and exits 0 (valid), 1 (invalid) or 2 (bad arguments).
`ui/NativeErp.Ui/bin/Release/net8.0/NativeErp.Ui` starts the Avalonia front end on the same
workspace.
