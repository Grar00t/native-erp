using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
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

public sealed record Page(IReadOnlyList<RecordRow> Rows, Scope NextKind, string? NextRef)
{
    public bool HasMore => NextRef != null;
}
public sealed record Kpis(long[] Workspace, long[] Company, long References)
{
    /// <summary>The selected company's count for a kpi_summary kind 1..6; erp_kpis omits kind 0
    /// (companies) from the company array, so index kind-1 holds kind.</summary>
    public long ForCompany(int kind) => kind is >= 1 and <= 6 ? Company[kind - 1]
        : throw new System.ArgumentOutOfRangeException(nameof(kind));
}
public sealed record PendingDocument(string Kind, string Ref, string Po, long Qty, long UnitPriceHalalas, string CreatedBy, string CreatedAt);
public sealed record Uninvoiced(string Po, long Received, long Invoiced, string Title);
public sealed record Pending(IReadOnlyList<PendingDocument> Approval, IReadOnlyList<Uninvoiced> Uninvoiced);
public enum SearchMode { List = 0, Reference = 1, Text = 2 }

/// <summary>Owns one native Store handle for one acting user. Every figure shown by the UI comes
/// through here, and every call is permission-checked by the C core.</summary>
public sealed partial class ErpStore : IDisposable
{
    private static readonly JsonSerializerOptions Json = new() { NumberHandling = JsonNumberHandling.AllowReadingFromString };
    private IntPtr _h;
    private readonly object _gate;
    private readonly bool _owns = true;
    public string User { get; }

    private ErpStore(IntPtr handle, object gate, string user)
    {
        _h = handle; _gate = gate; User = user; _owns = false;
    }

    /// <summary>The same native handle (and so the same transaction) acting as another user.
    /// The view does not own the handle; dispose the original.</summary>
    public ErpStore ActAs(string user) => new(_h, _gate, user);

    /// <param name="bootstrap">When the store has no users yet, make <paramref name="user"/> its administrator.</param>
    public ErpStore(string path, string user, bool bootstrap = true)
    {
        _gate = new object();
        User = user;
        _h = Native.erp_open(path);
        if (_h == IntPtr.Zero || Native.erp_is_open(_h) == 0)
        {
            var message = Error;
            Dispose();
            throw new InvalidOperationException($"Cannot open {path}: {message}");
        }
        if (bootstrap) Native.erp_bootstrap(_h, user, user);
    }

    public string Error => _h == IntPtr.Zero ? "NO_STORE" : Marshal.PtrToStringUTF8(Native.erp_error(_h)) ?? "";

    public static string SqliteVersion => Marshal.PtrToStringUTF8(Native.erp_sqlite_version()) ?? "";
    public static IEnumerable<string> SqliteOptions()
    {
        for (int i = 0; ; i++)
        {
            var p = Native.erp_sqlite_option(i);
            if (p == IntPtr.Zero) yield break;
            yield return Marshal.PtrToStringUTF8(p)!;
        }
    }

    private string? Take(IntPtr p)
    {
        if (p == IntPtr.Zero) return null;
        try { return Marshal.PtrToStringUTF8(p); } finally { Native.erp_free(p); }
    }
    private string Read(Func<IntPtr, IntPtr> call) { lock (_gate) return Take(call(_h)) ?? throw new ErpException(Error); }
    private void Check(Func<IntPtr, int> call) { lock (_gate) if (call(_h) == 0) throw new ErpException(Error); }

    // identity and roles
    public void AddUser(string name, string display = "") => Check(h => Native.erp_user_add(h, User, name, display));
    public void Grant(string who, string company, string role) => Check(h => Native.erp_role_grant(h, User, who, company, role));
    public HashSet<string> Permissions(string company)
    {
        var set = new HashSet<string>();
        foreach (var e in JsonDocument.Parse(Read(h => Native.erp_permissions(h, User, company))).RootElement.EnumerateArray())
            set.Add(e.GetString()!);
        return set;
    }

    // companies and records
    public void CreateCompany(string code, string name) => Check(h => Native.erp_company_create(h, User, code, name));
    public IReadOnlyList<Company> Companies()
    {
        var list = new List<Company>();
        foreach (var e in JsonDocument.Parse(Read(h => Native.erp_companies(h, User))).RootElement.EnumerateArray())
            list.Add(new Company(e.GetProperty("code").GetString()!, e.GetProperty("name").GetString()!));
        return list;
    }
    public void CreateContract(string company, string reference, string title, long valueHalalas)
        => Check(h => Native.erp_contract_create(h, User, company, reference, title, valueHalalas));
    public void SetContractState(string company, string reference, bool close)
        => Check(h => Native.erp_contract_state(h, User, company, reference, close ? 1 : 0));

    public Page Page(string company, Scope scope, SearchMode mode, string term, Scope afterKind, string afterRef, int limit)
    {
        var root = JsonDocument.Parse(Read(h => Native.erp_page(h, User, company, (int)scope, (int)mode, term, (int)afterKind, afterRef, limit))).RootElement;
        var rows = new List<RecordRow>();
        foreach (var e in root.GetProperty("rows").EnumerateArray())
            rows.Add(new RecordRow((Scope)e.GetProperty("kind").GetInt32(), e.GetProperty("ref").GetString()!,
                e.GetProperty("details").GetString()!, e.GetProperty("state").GetString()!,
                e.GetProperty("qty").GetString()!, e.GetProperty("amount").GetString()!));
        var next = root.GetProperty("next");
        return next.ValueKind == JsonValueKind.Null
            ? new Page(rows, Scope.All, null)
            : new Page(rows, (Scope)next.GetProperty("kind").GetInt32(), next.GetProperty("ref").GetString());
    }

    public Kpis Kpis(string company)
    {
        var root = JsonDocument.Parse(Read(h => Native.erp_kpis(h, User, company))).RootElement;
        long[] Arr(string n) => root.GetProperty(n).EnumerateArray().Select(x => x.GetInt64()).ToArray();
        return new Kpis(Arr("workspace"), Arr("company"), root.GetProperty("references").GetInt64());
    }

    public Dashboard Dashboard(string company)
    {
        var root = JsonDocument.Parse(Read(h => Native.erp_dashboard(h, User, company))).RootElement;
        long[] Arr(string n) => root.GetProperty(n).EnumerateArray().Select(x => x.GetInt64()).ToArray();
        var recent = new List<Activity>();
        foreach (var r in root.GetProperty("recent").EnumerateArray())
            recent.Add(new Activity(r.GetProperty("ref").GetString()!, r.GetProperty("action").GetString()!, r.GetProperty("order").GetString()!, r.GetProperty("events").GetInt64()));
        return new Dashboard(Arr("workspace"), Arr("company"), root.GetProperty("references").GetInt64(), recent);
    }

    // purchasing
    public OrderStatement? Order(string company, string reference)
    {
        string? json;
        lock (_gate) json = Take(Native.erp_order(_h, User, company, reference));
        return json is null ? null : JsonSerializer.Deserialize<OrderStatement>(json, Json);
    }
    public void PurchaseOrder(string company, string reference, string title, string date, string item, long qty, long unitPriceHalalas, string taxCode = "standard")
        => Check(h => Native.erp_purchase_order(h, User, company, reference, title, date, item, qty, unitPriceHalalas, taxCode));
    public void SubmitReceipt(string company, string reference, string po, string date, long qty)
        => Check(h => Native.erp_receipt_submit(h, User, company, reference, po, date, qty));
    public void SubmitInvoice(string company, string reference, string po, string date, long qty, long unitPriceHalalas)
        => Check(h => Native.erp_invoice_submit(h, User, company, reference, po, date, qty, unitPriceHalalas));
    public void Approve(string company, string kind, string reference)
        => Check(h => Native.erp_document_approve(h, User, company, kind, reference));
    public Pending Pending(string company, int limit = 50)
    {
        var root = JsonDocument.Parse(Read(h => Native.erp_pending(h, User, company, limit))).RootElement;
        var a = root.GetProperty("approval").EnumerateArray().Select(e => new PendingDocument(
            e.GetProperty("kind").GetString()!, e.GetProperty("ref").GetString()!, e.GetProperty("po").GetString()!,
            e.GetProperty("qty").GetInt64(), e.GetProperty("unit_price_halalas").GetInt64(),
            e.GetProperty("created_by").GetString()!, e.GetProperty("created_at").GetString()!)).ToList();
        var u = root.GetProperty("uninvoiced").EnumerateArray().Select(e => new Uninvoiced(
            e.GetProperty("po").GetString()!, e.GetProperty("received").GetInt64(), e.GetProperty("invoiced").GetInt64(),
            e.GetProperty("title").GetString()!)).ToList();
        return new Pending(a, u);
    }

    // accounts
    public void CreateAccount(string company, string code, string nameAr, string nameEn, string type)
        => Check(h => Native.erp_account_create(h, User, company, code, nameAr, nameEn, type));
    public void Post(string company, string reference, string date, string debit, string credit, long amountHalalas)
        => Check(h => Native.erp_account_post(h, User, company, reference, date, debit, credit, amountHalalas));
    public TrialBalance? TrialBalance(string company, string asOf)
    {
        string? json;
        lock (_gate) json = Take(Native.erp_accounts_report(_h, User, company, asOf, 0));
        return json is null ? null : JsonSerializer.Deserialize<TrialBalance>(json, Json);
    }

    // bulk load and audit
    public void BulkBegin() => Check(h => Native.erp_bulk_begin(h, User));
    public void BulkEnd(bool commit) => Check(h => Native.erp_bulk_end(h, commit ? 1 : 0));
    public bool VerifyAudit(out long badId)
    {
        lock (_gate) return Native.erp_audit_verify(_h, User, out badId) != 0;
    }
    public JsonElement Events(string company, string action, int limit = 100)
        => JsonDocument.Parse(Read(h => Native.erp_events(h, User, company, action, limit))).RootElement;

    /// <summary>A second handle on the same file acting as another user (the native handle is not shared).</summary>
    public static ErpStore As(string path, string user) => new(path, user, bootstrap: false);

    public void Dispose()
    {
        if (!_owns) return;
        lock (_gate)
        {
            if (_h != IntPtr.Zero) { Native.erp_close(_h); _h = IntPtr.Zero; }
        }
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
