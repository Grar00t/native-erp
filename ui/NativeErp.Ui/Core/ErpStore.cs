using System;
using System.Collections.Generic;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace NativeErp.Ui.Core;

public enum Operation { Company, Contract, Activate, CloseContract, Purchase, Receive, Invoice, Journal }
public enum Scope { All, Contracts, Orders, Receipts, Invoices, Ledger, History }

public sealed record Company(string Code, string Name);
public sealed record RecordRow(Scope Kind, string Ref, string Details, string State, string Qty, string Amount);
public sealed record Activity(string Ref, string Action, string Order, long Events);
public sealed record Dashboard(long[] Workspace, long[] Company, long References, IReadOnlyList<Activity> Recent);

public sealed class OrderDocument
{
    [JsonPropertyName("reference")] public string Reference { get; set; } = "";
    [JsonPropertyName("quantity")] public long Quantity { get; set; }
    [JsonPropertyName("unit_price_halalas")] public long UnitPriceHalalas { get; set; }
}
public sealed class OrderStatement
{
    [JsonPropertyName("company")] public string Company { get; set; } = "";
    [JsonPropertyName("purchase_order")] public string PurchaseOrder { get; set; } = "";
    [JsonPropertyName("description")] public string Description { get; set; } = "";
    [JsonPropertyName("unit_price_halalas")] public long UnitPriceHalalas { get; set; }
    [JsonPropertyName("ordered")] public long Ordered { get; set; }
    [JsonPropertyName("received")] public long Received { get; set; }
    [JsonPropertyName("invoiced")] public long Invoiced { get; set; }
    [JsonPropertyName("to_receive")] public long ToReceive { get; set; }
    [JsonPropertyName("available_to_invoice")] public long AvailableToInvoice { get; set; }
    [JsonPropertyName("receipts")] public List<OrderDocument> Receipts { get; set; } = new();
    [JsonPropertyName("invoices")] public List<OrderDocument> Invoices { get; set; } = new();
}
public sealed class AccountBalance
{
    [JsonPropertyName("code")] public string Code { get; set; } = "";
    [JsonPropertyName("name_ar")] public string NameAr { get; set; } = "";
    [JsonPropertyName("name_en")] public string NameEn { get; set; } = "";
    [JsonPropertyName("type")] public string Type { get; set; } = "";
    [JsonPropertyName("debit_halalas")] public long DebitHalalas { get; set; }
    [JsonPropertyName("credit_halalas")] public long CreditHalalas { get; set; }
}
public sealed class TrialBalance
{
    [JsonPropertyName("as_of")] public string AsOf { get; set; } = "";
    [JsonPropertyName("trial_debit_halalas")] public long DebitHalalas { get; set; }
    [JsonPropertyName("trial_credit_halalas")] public long CreditHalalas { get; set; }
    [JsonPropertyName("accounts")] public List<AccountBalance> Accounts { get; set; } = new();
}

/// <summary>Owns one native Store handle. Every number shown by the UI comes through here.</summary>
public sealed class ErpStore : IDisposable
{
    private static readonly JsonSerializerOptions Json = new() { NumberHandling = JsonNumberHandling.AllowReadingFromString };
    private IntPtr _h;

    public ErpStore(string path)
    {
        _h = Native.erp_open(path);
        if (_h == IntPtr.Zero || Native.erp_is_open(_h) == 0)
        {
            var message = Error;
            Dispose();
            throw new InvalidOperationException($"Cannot open {path}: {message}");
        }
    }

    public string Error => _h == IntPtr.Zero ? "NO_STORE" : Marshal.PtrToStringUTF8(Native.erp_error(_h)) ?? "";

    private string? Take(IntPtr p)
    {
        if (p == IntPtr.Zero) return null;
        try { return Marshal.PtrToStringUTF8(p); } finally { Native.erp_free(p); }
    }
    private void Check(int ok) { if (ok == 0) throw new ErpException(Error); }

    public void Write(Operation op, string company, string reference, string? details = null, string? qty = null, string? amount = null)
        => Check(Native.erp_write(_h, (int)op, company, reference, details, qty, amount));
    public void CreateCompany(string code, string name) => Write(Operation.Company, code, name);

    public IReadOnlyList<Company> Companies()
    {
        var json = Take(Native.erp_companies(_h)) ?? throw new ErpException(Error);
        var list = new List<Company>();
        foreach (var e in JsonDocument.Parse(json).RootElement.EnumerateArray())
            list.Add(new Company(e.GetProperty("code").GetString()!, e.GetProperty("name").GetString()!));
        return list;
    }

    public IReadOnlyList<RecordRow> Search(string company, Scope scope, string term)
    {
        var json = Take(Native.erp_search(_h, company, (int)scope, term)) ?? throw new ErpException(Error);
        var list = new List<RecordRow>();
        foreach (var e in JsonDocument.Parse(json).RootElement.EnumerateArray())
            list.Add(new RecordRow((Scope)int.Parse(e.GetProperty("kind").GetString()!), e.GetProperty("ref").GetString()!,
                e.GetProperty("details").GetString()!, e.GetProperty("state").GetString()!,
                e.GetProperty("qty").GetString()!, e.GetProperty("amount").GetString()!));
        return list;
    }

    public Dashboard Dashboard(string company)
    {
        var json = Take(Native.erp_dashboard(_h, company)) ?? throw new ErpException(Error);
        var root = JsonDocument.Parse(json).RootElement;
        long[] Arr(string n) { var a = new List<long>(); foreach (var x in root.GetProperty(n).EnumerateArray()) a.Add(x.GetInt64()); return a.ToArray(); }
        var recent = new List<Activity>();
        foreach (var r in root.GetProperty("recent").EnumerateArray())
            recent.Add(new Activity(r.GetProperty("ref").GetString()!, r.GetProperty("action").GetString()!, r.GetProperty("order").GetString()!, r.GetProperty("events").GetInt64()));
        return new Dashboard(Arr("workspace"), Arr("company"), root.GetProperty("references").GetInt64(), recent);
    }

    public OrderStatement? Order(string company, string reference)
    {
        var json = Take(Native.erp_order(_h, company, reference));
        return json is null ? null : JsonSerializer.Deserialize<OrderStatement>(json, Json);
    }

    public void PurchaseOrder(string company, string reference, string title, string date, string item, long qty, long unitPriceHalalas, string taxCode = "standard")
        => Check(Native.erp_purchase_order(_h, company, reference, title, date, item, qty, unitPriceHalalas, taxCode));
    public void Receive(string company, string reference, string po, string date, long qty)
        => Check(Native.erp_purchase_receive(_h, company, reference, po, date, qty));
    public void Invoice(string company, string reference, string po, string date, long qty, long unitPriceHalalas)
        => Check(Native.erp_purchase_invoice(_h, company, reference, po, date, qty, unitPriceHalalas));
    public void CreateAccount(string company, string code, string nameAr, string nameEn, string type)
        => Check(Native.erp_account_create(_h, company, code, nameAr, nameEn, type));
    public void Post(string company, string reference, string date, string debit, string credit, long amountHalalas)
        => Check(Native.erp_account_post(_h, company, reference, date, debit, credit, amountHalalas));

    public TrialBalance? TrialBalance(string company, string asOf)
    {
        var json = Take(Native.erp_accounts_report(_h, company, asOf, 0));
        return json is null ? null : JsonSerializer.Deserialize<TrialBalance>(json, Json);
    }

    public void Dispose()
    {
        if (_h != IntPtr.Zero) { Native.erp_close(_h); _h = IntPtr.Zero; }
    }
}

public sealed class ErpException(string code) : Exception(code);

/// <summary>Formats int64 halalas as SAR with two decimals using integer arithmetic only.</summary>
public static class Money
{
    public static string Format(long halalas)
    {
        var sign = halalas < 0 ? "-" : "";
        var abs = halalas == long.MinValue ? 9223372036854775808UL : (ulong)Math.Abs(halalas);
        return sign + (abs / 100).ToString("N0", CultureInfo.InvariantCulture) + "." + (abs % 100).ToString("00", CultureInfo.InvariantCulture);
    }
    public static string Format(string halalas) => long.TryParse(halalas, out var v) ? Format(v) : halalas;
    /// <summary>Parses "12", "12.5", "12.50" SAR into halalas without floating point.</summary>
    public static bool TryParse(string text, out long halalas)
    {
        halalas = 0;
        var t = text.Trim().Replace(",", "");
        var parts = t.Split('.');
        if (parts.Length > 2 || parts[0].Length == 0 || !long.TryParse(parts[0], out var whole) || whole < 0) return false;
        long frac = 0;
        if (parts.Length == 2)
        {
            if (parts[1].Length is 0 or > 2 || !long.TryParse(parts[1], out frac)) return false;
            if (parts[1].Length == 1) frac *= 10;
        }
        if (whole > (long.MaxValue - frac) / 100) return false;
        halalas = whole * 100 + frac;
        return true;
    }
}
