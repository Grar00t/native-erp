# Release verification

The Windows package contains output from the current build in `verification/`. Run `scripts/Package.ps1` from a clean commit. Passing the native tests and desktop checks is required before the script creates a release archive. A failing check retains diagnostics in the build tree. Reference inputs and workflow test records live in temporary directories.

| Evidence | Condition |
|---|---|
| store | Empty live database, company scope, Arabic literal search, valid and invalid contract transitions, partial receipts, strict price matching, overflow, posted journal immutability, rollback of failed audit and reopen |
| recovery | Copy a live WAL database while another connection holds uncommitted changes. Verify register counts and document links, restore into a new file and resume invoicing. Reject a damaged file, unexpected schema, broken relationships, incompatible prices, excess quantities, destination collisions and orphan journals. |
| order | Load partial, complete and empty orders, isolate identical references across companies, read 501 partial receipts, encode Arabic and escaped characters, preserve int64 quantities, reject inconsistent source records and exercise a stale posting balance with a second connection. CMake hashes the UTF-8 JSON fixture. |
| pdf | Generate a two-page PDF containing a text object and an image-only page. Inspect bounds, draw raster pixels, replace a supported object, verify the saved text, reject unsafe replacements and existing outputs, reorder, rotate, merge and extract |
| image | Use the Windows codecs to crop, rotate, scale, mirror, encode and decode. Verify dimensions, byte ceiling, refusal to overwrite and an unattainable ceiling |
| desktop | Launch NativeERP.exe in a unique workspace; read native control state; switch layout; create and persist a company and contract; search; open image and PDF windows; restart; back up, restore after a damaged default, reopen by path, reject two extra invoiced units and accept one. Compare the original and backup file hashes after posting to the restored copy |
| pdf-inspect | On a supplied document, scan each page and return the actual number of pages and top-level text objects |

The Windows and Linux PDFium builds are pinned to upstream bundle tag `chromium/8179`. SHA-256 of the Windows x64 TGZ is `836a77c9053f624839c66010cddea7b675628a36b8831d2330178bb169d241b6`. SHA-256 of the Linux x64 TGZ is `b4766a6bf2856efbcc6c3cc7d6ae9022bdc6bb36ddc1acdd92d1f1873f773f4b`. The pinned archives are the non-V8 release assets.

A two-person support session, physical printer output, HEIC codec availability, Arabic editing with subset fonts, enterprise identity and multi-client PostgreSQL transactions have separate acceptance conditions. A successful desktop launch or native test does not verify them.


The desktop test opens order reconciliation in Arabic and English, compares the displayed digest to the saved JSON, and prepares a receipt and an invoice through the posting form. The packaged order statement comes from its temporary UI-TEST workspace. The receipt records separate SHA-256 values for the report, the comparison document and the three binaries. Packaging checks the starting commit again after collecting the outputs. The snapshot format and source-system comparison are documented in [the purchasing guide](purchasing-ar.md).
