using System;
using System.Runtime.InteropServices;

namespace NativeErp.Ui.Core;

/// <summary>P/Invoke surface of src/erp_api.c. Strings are UTF-8; JSON results are freed with erp_free.
/// Every call after erp_open names the acting user; the core checks the permission.</summary>
internal static partial class Native
{
    private const string Lib = "erpcore";
    private const StringMarshalling U = StringMarshalling.Utf8;

    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_open(string path);
    [LibraryImport(Lib)] internal static partial int erp_is_open(IntPtr s);
    [LibraryImport(Lib)] internal static partial void erp_set_clock_ms(long unixMs);
    [LibraryImport(Lib)] internal static partial IntPtr erp_error(IntPtr s);
    [LibraryImport(Lib)] internal static partial void erp_close(IntPtr s);
    [LibraryImport(Lib)] internal static partial void erp_free(IntPtr p);
    [LibraryImport(Lib)] internal static partial IntPtr erp_sqlite_option(int i);
    [LibraryImport(Lib)] internal static partial IntPtr erp_sqlite_version();

    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_bootstrap(IntPtr s, string user, string display);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_user_add(IntPtr s, string user, string name, string display);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_role_grant(IntPtr s, string user, string who, string company, string role);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_permissions(IntPtr s, string user, string company);

    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_company_create(IntPtr s, string user, string code, string name);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_companies(IntPtr s, string user);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_contract_create(IntPtr s, string user, string company, string reference, string title, long valueHalalas);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_contract_state(IntPtr s, string user, string company, string reference, int close);
    [LibraryImport(Lib, StringMarshalling = U)]
    internal static partial IntPtr erp_page(IntPtr s, string user, string company, int scope, int mode, string term, int afterKind, string afterRef, int limit);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_kpis(IntPtr s, string user, string company);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_dashboard(IntPtr s, string user, string company);

    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_order(IntPtr s, string user, string company, string reference);
    [LibraryImport(Lib, StringMarshalling = U)]
    internal static partial int erp_purchase_order(IntPtr s, string user, string company, string reference, string title, string date, string item, long qty, long unitPriceHalalas, string taxCode);
    [LibraryImport(Lib, StringMarshalling = U)]
    internal static partial int erp_receipt_submit(IntPtr s, string user, string company, string reference, string po, string date, long qty);
    [LibraryImport(Lib, StringMarshalling = U)]
    internal static partial int erp_invoice_submit(IntPtr s, string user, string company, string reference, string po, string date, long qty, long unitPriceHalalas);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_document_approve(IntPtr s, string user, string company, string kind, string reference);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_pending(IntPtr s, string user, string company, int limit);

    [LibraryImport(Lib, StringMarshalling = U)]
    internal static partial int erp_account_create(IntPtr s, string user, string company, string code, string nameAr, string nameEn, string type);
    [LibraryImport(Lib, StringMarshalling = U)]
    internal static partial int erp_account_post(IntPtr s, string user, string company, string reference, string date, string debit, string credit, long amountHalalas);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_accounts_report(IntPtr s, string user, string company, string asOf, int report);

    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_bulk_begin(IntPtr s, string user);
    [LibraryImport(Lib)] internal static partial int erp_bulk_end(IntPtr s, int commit);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_audit_verify(IntPtr s, string user, out long badId);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_events(IntPtr s, string user, string company, string action, int limit);
}
