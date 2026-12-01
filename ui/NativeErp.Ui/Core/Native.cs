using System;
using System.Runtime.InteropServices;

namespace NativeErp.Ui.Core;

/// <summary>P/Invoke surface of src/erp_api.c. Strings are UTF-8; JSON results are freed with erp_free.</summary>
internal static partial class Native
{
    private const string Lib = "erpcore";

    [LibraryImport(Lib, StringMarshalling = StringMarshalling.Utf8)] internal static partial IntPtr erp_open(string path);
    [LibraryImport(Lib)] internal static partial int erp_is_open(IntPtr store);
    [LibraryImport(Lib)] internal static partial IntPtr erp_error(IntPtr store);
    [LibraryImport(Lib)] internal static partial void erp_close(IntPtr store);
    [LibraryImport(Lib)] internal static partial void erp_free(IntPtr p);
    [LibraryImport(Lib, StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int erp_write(IntPtr s, int op, string company, string reference, string? details, string? qty, string? amount);
    [LibraryImport(Lib)] internal static partial IntPtr erp_companies(IntPtr s);
    [LibraryImport(Lib, StringMarshalling = StringMarshalling.Utf8)]
    internal static partial IntPtr erp_search(IntPtr s, string company, int scope, string term);
    [LibraryImport(Lib, StringMarshalling = StringMarshalling.Utf8)]
    internal static partial IntPtr erp_dashboard(IntPtr s, string company);
    [LibraryImport(Lib, StringMarshalling = StringMarshalling.Utf8)]
    internal static partial IntPtr erp_order(IntPtr s, string company, string reference);
    [LibraryImport(Lib, StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int erp_purchase_order(IntPtr s, string company, string reference, string title, string date, string item, long qty, long unitPriceHalalas, string taxCode);
    [LibraryImport(Lib, StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int erp_purchase_receive(IntPtr s, string company, string reference, string po, string date, long qty);
    [LibraryImport(Lib, StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int erp_purchase_invoice(IntPtr s, string company, string reference, string po, string date, long qty, long unitPriceHalalas);
    [LibraryImport(Lib, StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int erp_account_create(IntPtr s, string company, string code, string nameAr, string nameEn, string type);
    [LibraryImport(Lib, StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int erp_account_post(IntPtr s, string company, string reference, string date, string debit, string credit, long amountHalalas);
    [LibraryImport(Lib, StringMarshalling = StringMarshalling.Utf8)]
    internal static partial IntPtr erp_accounts_report(IntPtr s, string company, string asOf, int report);
}
