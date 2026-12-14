using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;

namespace NativeErp.Ui.Core;

/// <summary>P/Invoke surface of src/docstore_api.c.</summary>
internal static partial class Native
{
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_doc_bits(IntPtr s, string user, string company, long doc);
    [LibraryImport(Lib, StringMarshalling = U)] internal static unsafe partial int erp_doc_create(IntPtr s, string user, string company, string title, string mime, byte* bytes, long size, out long doc);
    [LibraryImport(Lib, StringMarshalling = U)] internal static unsafe partial int erp_doc_version(IntPtr s, string user, string company, long doc, byte* bytes, long size, out long version);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_doc_approve(IntPtr s, string user, string company, long doc, long version);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_doc_share(IntPtr s, string user, string company, long doc, string kind, string principal, string permission, string? expiresAt);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_doc_link(IntPtr s, string user, string company, long doc, string type, string id);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial int erp_doc_read(IntPtr s, string user, string company, long doc, long version, out IntPtr bytes, out long size);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_doc_list(IntPtr s, string user, string company, int filter, string term, long after, int limit);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_doc_detail(IntPtr s, string user, string company, long doc);
    [LibraryImport(Lib, StringMarshalling = U)] internal static partial IntPtr erp_doc_for_record(IntPtr s, string user, string company, string type, string id);
    [LibraryImport(Lib, StringMarshalling = U)] internal static unsafe partial int erp_doc_token(IntPtr s, string user, string company, long doc, string permission, int ttlSeconds, byte* token);
    [LibraryImport(Lib, StringMarshalling = U)] internal static unsafe partial int erp_doc_token_check(IntPtr s, string token, string user, long doc, string need, byte* company, int companySize, out int granted);
}

public enum DocFilter { All = 0, Recent = 1, Shared = 2, Linked = 3, Awaiting = 4 }
[Flags] public enum DocBits { None = 0, View = 1, Comment = 2, Edit = 4, Approve = 8 }

public sealed record DocRow(long Id, string Title, string Mime, string State, long Version, long Size,
                            string UpdatedAt, string UpdatedBy, string CreatedBy, long Versions)
{
    public string Kind => DocKinds.Of(Mime);
}
public sealed record DocPage(IReadOnlyList<DocRow> Rows, long? Next);
public sealed record DocVersion(long Id, string Sha256, long Size, string CreatedBy, string CreatedAt, string ApprovedBy, string ApprovedAt);
public sealed record DocShare(string Kind, string Principal, string Permission, string ExpiresAt, string GrantedBy, bool Live);
public sealed record DocLink(string Type, string Id);
public sealed record DocEvent(long Id, string Action, string Stamp, string Data);
public sealed record DocDetail(DocRow Document, string CreatedAt, DocBits Bits, IReadOnlyList<DocVersion> Versions,
                               IReadOnlyList<DocShare> Shares, IReadOnlyList<DocLink> Links, IReadOnlyList<DocEvent> Activity);
/// <summary>A token check that passed: the document's company and the permission both the token and the user hold.</summary>
public sealed record DocGrant(string Company, DocBits Bits);

/// <summary>The four stored formats, their file extensions, and the empty Word/Sheet/Slides files
/// (the document engine's own empty templates converted to OOXML, see Assets/Templates/SOURCES.tsv).</summary>
public static class DocKinds
{
    public const string Word = "application/vnd.openxmlformats-officedocument.wordprocessingml.document";
    public const string Sheet = "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet";
    public const string Slides = "application/vnd.openxmlformats-officedocument.presentationml.presentation";
    public const string Pdf = "application/pdf";

    public static string Of(string mime) => mime switch { Word => "word", Sheet => "sheet", Slides => "slides", Pdf => "pdf", _ => "" };
    public static string Extension(string mime) => mime switch { Word => ".docx", Sheet => ".xlsx", Slides => ".pptx", Pdf => ".pdf", _ => "" };
    public static string? MimeFor(string path) => Path.GetExtension(path).ToLowerInvariant() switch
    {
        ".docx" => Word, ".xlsx" => Sheet, ".pptx" => Slides, ".pdf" => Pdf, _ => null,
    };
    public static string MimeOfKind(string kind) => kind switch { "word" => Word, "sheet" => Sheet, "slides" => Slides, _ => throw new ArgumentOutOfRangeException(nameof(kind)) };

    /// <summary>Bytes of the empty file for "word", "sheet" or "slides".</summary>
    public static byte[] Empty(string kind)
    {
        var ext = Extension(MimeOfKind(kind));
        using var s = typeof(DocKinds).Assembly.GetManifestResourceStream("templates.empty" + ext)
                      ?? throw new InvalidOperationException("missing template " + ext);
        using var m = new MemoryStream();
        s.CopyTo(m);
        return m.ToArray();
    }
}

public sealed partial class ErpStore
{
    public DocBits DocumentBits(string company, long doc)
    {
        lock (_gate)
        {
            var b = Native.erp_doc_bits(_h, User, company, doc);
            if (b < 0) throw new ErpException(Error);
            return (DocBits)b;
        }
    }

    public unsafe long CreateDocument(string company, string title, string mime, byte[] bytes)
    {
        lock (_gate)
            fixed (byte* p = bytes)
                return Native.erp_doc_create(_h, User, company, title, mime, p, bytes.LongLength, out var id) != 0 ? id : throw new ErpException(Error);
    }

    public unsafe long AddDocumentVersion(string company, long doc, byte[] bytes)
    {
        lock (_gate)
            fixed (byte* p = bytes)
                return Native.erp_doc_version(_h, User, company, doc, p, bytes.LongLength, out var v) != 0 ? v : throw new ErpException(Error);
    }

    public void ApproveDocument(string company, long doc, long version) => Check(h => Native.erp_doc_approve(h, User, company, doc, version));
    public void ShareDocument(string company, long doc, string kind, string principal, string permission, string? expiresAt = null)
        => Check(h => Native.erp_doc_share(h, User, company, doc, kind, principal, permission, string.IsNullOrWhiteSpace(expiresAt) ? null : expiresAt.Trim()));
    public void LinkDocument(string company, long doc, string recordType, string recordId)
        => Check(h => Native.erp_doc_link(h, User, company, doc, recordType, recordId));

    /// <summary>The bytes of a version (0: the current one), checked against its SHA-256 by the core.</summary>
    public byte[] ReadDocument(string company, long doc, long version = 0)
    {
        lock (_gate)
        {
            if (Native.erp_doc_read(_h, User, company, doc, version, out var p, out var n) == 0) throw new ErpException(Error);
            try
            {
                var b = new byte[n];
                if (n > 0) Marshal.Copy(p, b, 0, checked((int)n));
                return b;
            }
            finally { Native.erp_free(p); }
        }
    }

    private static DocRow Row(JsonElement e) => new(
        e.GetProperty("id").GetInt64(), e.GetProperty("title").GetString()!, e.GetProperty("mime").GetString()!,
        e.GetProperty("state").GetString()!, e.GetProperty("version").GetInt64(), e.GetProperty("size").GetInt64(),
        e.GetProperty("updated_at").GetString()!, e.GetProperty("updated_by").GetString()!,
        e.GetProperty("created_by").GetString()!, e.GetProperty("versions").GetInt64());

    /// <summary>One keyset page; pass the previous page's Next as after (0 for the first page).</summary>
    public DocPage Documents(string company, DocFilter filter, string term, long after = 0, int limit = 100)
    {
        var root = JsonDocument.Parse(Read(h => Native.erp_doc_list(h, User, company, (int)filter, term, after, limit))).RootElement;
        var next = root.GetProperty("next");
        return new DocPage(root.GetProperty("rows").EnumerateArray().Select(Row).ToList(),
                           next.ValueKind == JsonValueKind.Null ? null : next.GetInt64());
    }

    public IReadOnlyList<DocRow> DocumentsFor(string company, string recordType, string recordId)
        => JsonDocument.Parse(Read(h => Native.erp_doc_for_record(h, User, company, recordType, recordId))).RootElement
            .EnumerateArray().Select(Row).ToList();

    public DocDetail DocumentDetail(string company, long doc)
    {
        var root = JsonDocument.Parse(Read(h => Native.erp_doc_detail(h, User, company, doc))).RootElement;
        string S(JsonElement e, string n) => e.GetProperty(n).GetString()!;
        return new DocDetail(Row(root.GetProperty("document")), S(root, "created_at"), (DocBits)root.GetProperty("bits").GetInt32(),
            root.GetProperty("versions").EnumerateArray().Select(v => new DocVersion(v.GetProperty("id").GetInt64(), S(v, "sha256"),
                v.GetProperty("size").GetInt64(), S(v, "created_by"), S(v, "created_at"), S(v, "approved_by"), S(v, "approved_at"))).ToList(),
            root.GetProperty("shares").EnumerateArray().Select(v => new DocShare(S(v, "kind"), S(v, "principal"), S(v, "permission"),
                S(v, "expires_at"), S(v, "granted_by"), v.GetProperty("live").GetInt32() == 1)).ToList(),
            root.GetProperty("links").EnumerateArray().Select(v => new DocLink(S(v, "type"), S(v, "id"))).ToList(),
            root.GetProperty("activity").EnumerateArray().Select(v => new DocEvent(v.GetProperty("id").GetInt64(), S(v, "action"),
                S(v, "stamp"), S(v, "data"))).ToList());
    }

    /// <summary>A bearer token for the local file host: this document, this user, one permission.</summary>
    public unsafe string DocumentToken(string company, long doc, string permission, int ttlSeconds)
    {
        var buffer = new byte[65];
        lock (_gate)
            fixed (byte* p = buffer)
                if (Native.erp_doc_token(_h, User, company, doc, permission, ttlSeconds, p) == 0) throw new ErpException(Error);
        return Encoding.ASCII.GetString(buffer, 0, 64);
    }

    /// <summary>Checks a file-host token for this user and document; a refusal is recorded by the core and thrown.</summary>
    public unsafe DocGrant CheckDocumentToken(string token, long doc, string need)
    {
        var company = new byte[97];
        int granted;
        lock (_gate)
            fixed (byte* p = company)
                if (Native.erp_doc_token_check(_h, token, User, doc, need, p, company.Length, out granted) == 0) throw new ErpException(Error);
        var n = Array.IndexOf(company, (byte)0);
        return new DocGrant(Encoding.UTF8.GetString(company, 0, n < 0 ? company.Length : n), (DocBits)granted);
    }
}
