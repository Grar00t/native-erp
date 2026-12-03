using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text.Json;

namespace NativeErp.Ui.Core;

/// <summary>P/Invoke surface of src/pam_api.c.</summary>
internal static partial class Native
{
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_department_add(IntPtr s, string user, string company, string code, string nameEn, string nameAr);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_location_add(IntPtr s, string user, string company, string sLoc, string mLoc, string department, string custodian);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_member_add(IntPtr s, string user, string company, string department, string member, string role);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_import(IntPtr s, string user, string company, string department, string file, long row, string fields, out long asset);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_lookup_review(IntPtr s, string user, string company, string kind, string raw, string canonical);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_flag_resolve(IntPtr s, string user, string company, long asset, string rule, string decision, string value);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_assign_tag(IntPtr s, string user, string company, long asset, string tag);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_session_open(IntPtr s, string user, string company, string sLoc, out long session);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_scan(IntPtr s, string user, string company, long session, string tag, string device);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_session_close(IntPtr s, string user, string company, long session);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_exception_verify(IntPtr s, string user, string company, long id);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_exception_close(IntPtr s, string user, string company, long id, int temporary, string reason);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_exception_convert(IntPtr s, string user, string company, long id, string moveType, string reason, string returnDate, out long transfer);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_transfer_create(IntPtr s, string user, string company, string tag, string toSLoc, string moveType, string reason, string returnDate, out long id);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_transfer_decide(IntPtr s, string user, string company, long id, int approve, string note);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_transfer_withdraw(IntPtr s, string user, string company, long id);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_batch_create(IntPtr s, string user, string company, string method, out long batch);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_batch_add(IntPtr s, string user, string company, long batch, long transfer);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_batch_lock(IntPtr s, string user, string company, long batch);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_batch_record(IntPtr s, string user, string company, long batch, long transfer, int posted, string oracleRef, string message);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_disposal_request(IntPtr s, string user, string company, string tag, string reason, out long id);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_disposal_decide(IntPtr s, string user, string company, long id, int approve, string note);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_disposal_remove(IntPtr s, string user, string company, long id, string oracleRef);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_document_validate(IntPtr s, string user, string company, long asset, string kind);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_pam_documents(IntPtr s, string user, string company, long asset, long after, int limit);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_document_add(IntPtr s, string user, string company, long asset, string kind, string path, string sha256, out long document);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_pam_reconcile(IntPtr s, string user, string company, out long drift);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_pam_departments(IntPtr s, string user, string company);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_pam_locations(IntPtr s, string user, string company);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_pam_members(IntPtr s, string user, string company, string department);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_pam_summary(IntPtr s, string user, string company, string department);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_pam_exception_age(IntPtr s, string user, string company, string department);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_pam_oldest_exceptions(IntPtr s, string user, string company, string department, string afterStamp, long afterId, long limit);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_pam_page(IntPtr s, string user, string company, string department, string queue, string term, long after, int limit);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_pam_asset(IntPtr s, string user, string company, long id);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_pam_session(IntPtr s, string user, string company, long session);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_pam_batch_lines(IntPtr s, string user, string company, long batch);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_pam_draft_batch(IntPtr s, string user, string company, string department);
}

/// <summary>One row of a PAM list, keyed by the column names the core returns.</summary>
public sealed class PamRow
{
    private readonly Dictionary<string, JsonElement> _cells;
    public PamRow(JsonElement e) => _cells = e.EnumerateObject().ToDictionary(p => p.Name, p => p.Value.Clone());
    public long Id => Long("id");
    public string this[string name] => _cells.TryGetValue(name, out var v) ? v.ValueKind switch
    {
        JsonValueKind.String => v.GetString()!,
        JsonValueKind.Number => v.GetRawText(),
        _ => "",
    } : "";
    public long Long(string name) => _cells.TryGetValue(name, out var v) && v.ValueKind == JsonValueKind.Number ? v.GetInt64() : 0;
    public bool IsNull(string name) => !_cells.TryGetValue(name, out var v) || v.ValueKind == JsonValueKind.Null;
}

public sealed record PamPage(IReadOnlyList<PamRow> Rows, long? Next)
{
    public bool HasMore => Next != null;
}
public sealed record PamDepartment(string Code, string NameEn, string NameAr)
{
    public string Name => NativeErp.Ui.Loc.Current == NativeErp.Ui.Lang.Ar ? NameAr : NameEn;
}

/// <summary>Spreadsheet cells for one register row, in the order the department files use.</summary>
public static class PamColumns
{
    public static readonly string[] Names =
        { "TAG", "STOCK NO", "ASSET DESCRIPTION", "HR", "SERIAL #", "MANUFACTURER", "CC", "P.O.", "COST", "M/LOC", "S/LOC",
          "DATE RECEIVED", "DATE", "CAT", "MONTH", "REMARKS" };
}

public sealed partial class ErpStore
{
    private static IReadOnlyList<PamRow> Rows(JsonElement array) => array.EnumerateArray().Select(e => new PamRow(e)).ToList();
    private long CheckId(Func<IntPtr, (int Ok, long Id)> call)
    {
        lock (_gate)
        {
            ThrowIfDisposed();
            var (ok, id) = call(_h);
            if (ok == 0) throw new ErpException(Error);
            return id;
        }
    }

    public void PamDepartmentAdd(string company, string code, string nameEn, string nameAr)
        => Check(h => Native.erp_pam_department_add(h, User, company, code, nameEn, nameAr));
    public void PamLocationAdd(string company, string sLoc, string mLoc, string department, string custodian)
        => Check(h => Native.erp_pam_location_add(h, User, company, sLoc, mLoc, department, custodian));
    public void PamMemberAdd(string company, string department, string member, string role)
        => Check(h => Native.erp_pam_member_add(h, User, company, department, member, role));
    public long PamImport(string company, string department, string file, long row, IReadOnlyList<string> cells)
    {
        if (cells.Count != PamColumns.Names.Length) throw new ArgumentException("16 cells expected", nameof(cells));
        var joined = string.Join('\u001f', cells);
        return CheckId(h => (Native.erp_pam_import(h, User, company, department, file, row, joined, out var id), id));
    }
    public void PamLookupReview(string company, string kind, string raw, string canonical)
        => Check(h => Native.erp_pam_lookup_review(h, User, company, kind, raw, canonical));
    public void PamFlagResolve(string company, long asset, string rule, string decision, string value)
        => Check(h => Native.erp_pam_flag_resolve(h, User, company, asset, rule, decision, value));
    public void PamAssignTag(string company, long asset, string tag)
        => Check(h => Native.erp_pam_assign_tag(h, User, company, asset, tag));
    public long PamSessionOpen(string company, string sLoc)
        => CheckId(h => (Native.erp_pam_session_open(h, User, company, sLoc, out var id), id));
    /// <summary>1 found, 2 unexpected, 3 not in register, 4 repeat.</summary>
    public int PamScan(string company, long session, string tag, string device)
    {
        lock (_gate)
        {
            ThrowIfDisposed();
            var r = Native.erp_pam_scan(_h, User, company, session, tag, device);
            if (r == 0) throw new ErpException(Error);
            return r;
        }
    }
    public void PamSessionClose(string company, long session) => Check(h => Native.erp_pam_session_close(h, User, company, session));
    public void PamExceptionVerify(string company, long id) => Check(h => Native.erp_pam_exception_verify(h, User, company, id));
    public void PamExceptionClose(string company, long id, bool temporary, string reason)
        => Check(h => Native.erp_pam_exception_close(h, User, company, id, temporary ? 1 : 0, reason));
    public long PamExceptionConvert(string company, long id, string moveType, string reason, string returnDate)
        => CheckId(h => (Native.erp_pam_exception_convert(h, User, company, id, moveType, reason, returnDate, out var t), t));
    public long PamTransferCreate(string company, string tag, string toSLoc, string moveType, string reason, string returnDate)
        => CheckId(h => (Native.erp_pam_transfer_create(h, User, company, tag, toSLoc, moveType, reason, returnDate, out var t), t));
    public void PamTransferDecide(string company, long id, bool approve, string note)
        => Check(h => Native.erp_pam_transfer_decide(h, User, company, id, approve ? 1 : 0, note));
    public void PamTransferWithdraw(string company, long id) => Check(h => Native.erp_pam_transfer_withdraw(h, User, company, id));
    public long PamBatchCreate(string company, string method)
        => CheckId(h => (Native.erp_pam_batch_create(h, User, company, method, out var b), b));
    public void PamBatchAdd(string company, long batch, long transfer) => Check(h => Native.erp_pam_batch_add(h, User, company, batch, transfer));
    public void PamBatchLock(string company, long batch) => Check(h => Native.erp_pam_batch_lock(h, User, company, batch));
    public void PamBatchRecord(string company, long batch, long transfer, bool posted, string oracleRef, string message)
        => Check(h => Native.erp_pam_batch_record(h, User, company, batch, transfer, posted ? 1 : 0, oracleRef, message));
    public long PamDisposalRequest(string company, string tag, string reason)
        => CheckId(h => (Native.erp_pam_disposal_request(h, User, company, tag, reason, out var d), d));
    public void PamDisposalDecide(string company, long id, bool approve, string note)
        => Check(h => Native.erp_pam_disposal_decide(h, User, company, id, approve ? 1 : 0, note));
    public void PamDisposalRemove(string company, long id, string oracleRef)
        => Check(h => Native.erp_pam_disposal_remove(h, User, company, id, oracleRef));
    public void PamDocumentValidate(string company, long asset, string kind)
        => Check(h => Native.erp_pam_document_validate(h, User, company, asset, kind));
    public PamPage PamDocuments(string company, long asset, long after = 0, int limit = 50)
    {
        using var json = JsonDocument.Parse(Read(h => Native.erp_pam_documents(h, User, company, asset, after, limit)));
        var root = json.RootElement;
        var next = root.GetProperty("next");
        return new PamPage(Rows(root.GetProperty("rows")), next.ValueKind == JsonValueKind.Null ? null : next.GetInt64());
    }
    public long PamDocumentAdd(string company, long asset, string kind, string path, string sha256)
        => CheckId(h => (Native.erp_pam_document_add(h, User, company, asset, kind, path, sha256, out var d), d));
    public long PamReconcile(string company) => CheckId(h => (Native.erp_pam_reconcile(h, User, company, out var d), d));

    public IReadOnlyList<PamDepartment> PamDepartments(string company)
        => JsonDocument.Parse(Read(h => Native.erp_pam_departments(h, User, company))).RootElement.EnumerateArray()
            .Select(e => new PamDepartment(e.GetProperty("code").GetString()!, e.GetProperty("name_en").GetString()!, e.GetProperty("name_ar").GetString()!))
            .ToList();
    public IReadOnlyList<PamRow> PamLocations(string company)
        => Rows(JsonDocument.Parse(Read(h => Native.erp_pam_locations(h, User, company))).RootElement);
    public IReadOnlyList<PamRow> PamMembers(string company, string department)
        => Rows(JsonDocument.Parse(Read(h => Native.erp_pam_members(h, User, company, department))).RootElement);
    public IReadOnlyList<PamRow> PamSummaryRows(string company, string department)
        => Rows(JsonDocument.Parse(Read(h => Native.erp_pam_summary(h, User, company, department))).RootElement);
    /// <summary>Queue counts from the maintained summary table ("" = all departments).</summary>
    public IReadOnlyDictionary<string, long> PamSummary(string company, string department)
        => PamSummaryRows(company, department).ToDictionary(r => r["queue"], r => r.Long("n"));
    public IReadOnlyList<PamRow> PamExceptionAge(string company, string department)
        => Rows(JsonDocument.Parse(Read(h => Native.erp_pam_exception_age(h, User, company, department))).RootElement);
    public IReadOnlyList<PamRow> PamOldestExceptions(string company, string department, int limit = 5,
                                                    string afterStamp = "", long afterId = 0)
        => Rows(JsonDocument.Parse(Read(h => Native.erp_pam_oldest_exceptions(h, User, company, department, afterStamp, afterId, limit))).RootElement);
    public PamPage PamPage(string company, string department, string queue, string term, long after, int limit)
    {
        var root = JsonDocument.Parse(Read(h => Native.erp_pam_page(h, User, company, department, queue, term, after, limit))).RootElement;
        var next = root.GetProperty("next");
        return new PamPage(Rows(root.GetProperty("rows")), next.ValueKind == JsonValueKind.Null ? null : next.GetInt64());
    }
    public JsonElement PamAsset(string company, long id)
        => JsonDocument.Parse(Read(h => Native.erp_pam_asset(h, User, company, id))).RootElement.Clone();
    public JsonElement PamSession(string company, long session)
        => JsonDocument.Parse(Read(h => Native.erp_pam_session(h, User, company, session))).RootElement.Clone();
    public IReadOnlyList<PamRow> PamBatchLines(string company, long batch)
        => Rows(JsonDocument.Parse(Read(h => Native.erp_pam_batch_lines(h, User, company, batch))).RootElement);
    public PamRow? PamDraftBatch(string company, string department)
        => Rows(JsonDocument.Parse(Read(h => Native.erp_pam_draft_batch(h, User, company, department))).RootElement).SingleOrDefault();
}
