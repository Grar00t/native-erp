using System;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Media;
using Avalonia.Styling;
using Avalonia.VisualTree;
using NativeErp.Ui;
using NativeErp.Ui.Core;
using Xunit;

namespace NativeErp.Ui.Tests;

public class PamDocumentTests
{
    private const string C = Workspace.Company;
    private static void Load(MainWindow win)
    {
        for (var i = 0; i < 400; i++)
        {
            Shots.Settle();
            if (win.PamLoading is null or { IsCompleted: true }) { Shots.Settle(); return; }
            Thread.Sleep(5);
        }
        throw new TimeoutException("PAM read did not finish");
    }
    private static MainWindow Open(Workspace w, string user, Lang lang = Lang.En)
    {
        var win = Shots.Open(w, lang, ThemeVariant.Light, user);
        win.Navigate(Page.Assets);
        win.PamSelectQueue("register");
        Load(win);
        return win;
    }
    private static long Asset(Workspace w)
    {
        using var s = w.As(Workspace.Admin);
        return s.PamPage(C, "", "register", "KU080158", 0, 1).Rows.Single().Id;
    }
    private static string Source(Workspace w)
    {
        var path = Path.Combine(w.Dir, "evidence.txt");
        File.WriteAllText(path, "Transfer evidence TEST\nبيانات الإثبات\n");
        return path;
    }
    private static void NoEvidenceFiles(Workspace w)
    {
        var directory = Path.Combine(w.Dir, "pam-documents");
        Assert.False(Directory.Exists(directory), "A rejected action created an evidence directory");
    }

    [AvaloniaFact]
    public async Task Viewer_direct_attachment_action_is_denied_before_creating_any_file()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var asset = Asset(w);
        var source = Source(w);
        var win = Open(w, Workspace.Viewer);
        try
        {
            Assert.False(await win.PamAttachDocument(asset, "TRANSFER", source));
            Assert.Contains("DENIED:pam.request", win.Status);
            NoEvidenceFiles(w);
            using var s = w.As(Workspace.Admin);
            Assert.Empty(s.PamAsset(C, asset).GetProperty("documents").EnumerateArray());
        }
        finally { win.Close(); }
    }

    [AvaloniaTheory]
    [InlineData("INVALID", false)]
    [InlineData("TRANSFER", true)]
    public async Task Invalid_document_metadata_is_rejected_before_creating_any_file(string kind, bool unknownAsset)
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var asset = unknownAsset ? long.MaxValue : Asset(w);
        var source = Source(w);
        var win = Open(w, PamSeed.CustA);
        try
        {
            Assert.False(await win.PamAttachDocument(asset, kind, source));
            NoEvidenceFiles(w);
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public async Task Attachments_keep_each_registered_file_and_hash_the_stored_bytes()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var asset = Asset(w);
        var source = Source(w);
        var win = Open(w, PamSeed.CustA);
        try
        {
            Assert.True(await win.PamAttachDocument(asset, "TRANSFER", source), win.Status);
            Assert.True(await win.PamAttachDocument(asset, "TRANSFER", source), win.Status);
            var files = Directory.GetFiles(Path.Combine(w.Dir, "pam-documents"));
            Assert.Equal(2, files.Length);
            using var s = w.As(Workspace.Admin);
            var documents = s.PamAsset(C, asset).GetProperty("documents").EnumerateArray().ToArray();
            Assert.Equal(2, documents.Length);
            Assert.Equal(2, documents.Select(d => d.GetProperty("path").GetString()).Distinct().Count());
            foreach (var document in documents)
            {
                var relative = document.GetProperty("path").GetString()!;
                Assert.StartsWith("pam-documents/", relative);
                using var stored = File.OpenRead(Path.Combine(w.Dir, relative));
                var actual = Convert.ToHexString(SHA256.HashData(stored)).ToLowerInvariant();
                Assert.Equal(document.GetProperty("sha256").GetString(), actual);
                Assert.Equal(File.ReadAllText(source), File.ReadAllText(Path.Combine(w.Dir, relative)));
            }
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public async Task Attachment_rejects_a_linked_evidence_directory_without_writing_outside_workspace()
    {
        using var w = new Workspace();
        using var outside = new Workspace();
        PamSeed.Seed(w, session: false);
        var asset = Asset(w);
        var source = Source(w);
        Directory.CreateSymbolicLink(Path.Combine(w.Dir, "pam-documents"), outside.Dir);
        var win = Open(w, PamSeed.CustA);
        try
        {
            Assert.False(await win.PamAttachDocument(asset, "TRANSFER", source));
            Assert.Empty(Directory.GetFiles(outside.Dir));
            using var s = w.As(Workspace.Admin);
            Assert.Empty(s.PamAsset(C, asset).GetProperty("documents").EnumerateArray());
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public async Task Arabic_inspector_keeps_document_data_in_separate_monospace_runs()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var asset = Asset(w);
        var source = Source(w);
        var win = Open(w, PamSeed.CustA, Lang.Ar);
        try
        {
            _ = win.PamSelect(asset); Load(win);
            Assert.True(await win.PamAttachDocument(asset, "TRANSFER", source), win.Status);
            win.PamInspectorTab("documents"); Shots.Settle();
            using var s = w.As(Workspace.Admin);
            var document = s.PamAsset(C, asset).GetProperty("documents")[0];
            var mono = (FontFamily)Application.Current!.FindResource("MonoFont")!;
            var documentTab = Tree.Named<StackPanel>(win, "DocumentsTab");
            foreach (var field in new[] { "path", "sha256", "added_by", "added_at" })
            {
                var expected = document.GetProperty(field).GetString();
                var block = Assert.Single(documentTab.GetVisualDescendants().OfType<TextBlock>(), t => t.Text == expected);
                Assert.Equal(FlowDirection.LeftToRight, block.FlowDirection);
                Assert.Equal(mono, block.FontFamily);
            }
            var kind = Tree.Named<ComboBox>(win, "DocumentKind");
            Assert.Equal(Loc.T("pam.document.kind.TRANSFER"), kind.SelectedItem);
            win.PamInspectorTab("details"); Shots.Settle();
            Assert.Contains(win.GetVisualDescendants().OfType<TextBlock>(), t => t.Text == Loc.T("pam.field.serial"));
            Assert.DoesNotContain(win.GetVisualDescendants().OfType<TextBlock>(), t => t.Text == "SERIAL #");
        }
        finally { win.Close(); }
    }

    [AvaloniaTheory]
    [InlineData("verified", true)]
    [InlineData("mismatch", false)]
    [InlineData("missing", false)]
    public async Task Member_viewer_can_verify_matching_changed_and_missing_local_evidence(string expected, bool matches)
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var asset = Asset(w);
        var writer = Open(w, PamSeed.CustA);
        try { Assert.True(await writer.PamAttachDocument(asset, "DISPOSAL", Source(w)), writer.Status); }
        finally { writer.Close(); }
        long document;
        string path;
        using (var s = w.As(Workspace.Admin))
        {
            var metadata = Assert.Single(s.PamDocuments(C, asset).Rows);
            document = metadata.Id;
            path = Path.Combine(w.Dir, metadata["path"]);
        }
        if (expected == "mismatch") File.AppendAllText(path, "changed TEST");
        if (expected == "missing") File.Delete(path);
        var viewer = Open(w, Workspace.Viewer);
        try
        {
            _ = viewer.PamSelect(asset); Load(viewer);
            viewer.PamInspectorTab("documents"); Shots.Settle();
            Assert.True(Tree.Named<Button>(viewer, "VerifyDocument-" + document).IsEnabled);
            Assert.Equal(matches, await viewer.PamVerifyDocument(asset, document));
            Assert.Equal(Loc.T("pam.document." + expected), Tree.Named<TextBlock>(viewer, "DocumentCheck-" + document).Text);
        }
        finally { viewer.Close(); }
    }

    [AvaloniaFact]
    public async Task Document_pages_advance_by_key_without_duplicates_and_load_more_in_the_inspector()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var asset = Asset(w);
        const string digest = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
        using (var s = w.As(PamSeed.CustA))
        {
            for (var i = 0; i < 55; i++) s.PamDocumentAdd(C, asset, "TRANSFER", "pam-documents/page-" + i + ".txt", digest);
            var first = s.PamDocuments(C, asset, limit: 2);
            Assert.Equal(2, first.Rows.Count);
            Assert.True(first.HasMore);
            var second = s.PamDocuments(C, asset, first.Next!.Value, 2);
            Assert.True(second.Rows[0].Id > first.Rows[^1].Id);
            Assert.Throws<ErpException>(() => s.PamDocuments(C, asset, -1));
            Assert.Throws<ErpException>(() => s.PamDocuments(C, asset, limit: 101));
        }
        var viewer = Open(w, Workspace.Viewer);
        try
        {
            _ = viewer.PamSelect(asset); Load(viewer);
            viewer.PamInspectorTab("documents"); Shots.Settle();
            int Entries() => viewer.GetVisualDescendants().OfType<Border>().Count(b => b.Name?.StartsWith("DocumentEntry-", StringComparison.Ordinal) == true);
            Assert.Equal(50, Entries());
            Assert.True(Tree.Has(viewer, "MoreDocuments"));
            await viewer.PamLoadMoreDocuments(); Shots.Settle();
            Assert.Equal(55, Entries());
            Assert.False(Tree.Has(viewer, "MoreDocuments"));
        }
        finally { viewer.Close(); }
    }

    [AvaloniaFact]
    public async Task Registration_failure_removes_new_evidence_and_preserves_registered_files()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var asset = Asset(w);
        var source = Source(w);
        var win = Open(w, PamSeed.CustA);
        try
        {
            Assert.True(await win.PamAttachDocument(asset, "TRANSFER", source), win.Status);
            var original = Assert.Single(Directory.GetFiles(Path.Combine(w.Dir, "pam-documents")));
            var bytes = File.ReadAllBytes(original);
            ExecuteSql(w.Db, "CREATE TRIGGER reject_document_test BEFORE INSERT ON pam_document BEGIN SELECT RAISE(ABORT,'TEST_REGISTRATION_FAILURE'); END");
            Assert.False(await win.PamAttachDocument(asset, "TRANSFER", source));
            Assert.Contains("TEST_REGISTRATION_FAILURE", win.Status);
            Assert.Equal(original, Assert.Single(Directory.GetFiles(Path.Combine(w.Dir, "pam-documents"))));
            Assert.Equal(bytes, File.ReadAllBytes(original));
            using var s = w.As(Workspace.Admin);
            Assert.Single(s.PamDocuments(C, asset).Rows);
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public async Task User_outside_the_asset_department_cannot_attach_or_read_document_metadata()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var asset = Asset(w);
        const string outsider = "TEST-doc-outsider";
        using (var admin = w.As(Workspace.Admin))
        {
            admin.AddUser(outsider, outsider);
            admin.Grant(outsider, C, "custodian");
        }
        var win = Open(w, outsider);
        try
        {
            Assert.False(await win.PamAttachDocument(asset, "TRANSFER", Source(w)));
            NoEvidenceFiles(w);
            using var s = w.As(outsider);
            Assert.Throws<ErpException>(() => s.PamDocuments(C, asset));
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public async Task Verification_rejects_a_file_link_even_when_the_target_digest_matches()
    {
        using var w = new Workspace();
        using var outside = new Workspace();
        PamSeed.Seed(w, session: false);
        var asset = Asset(w);
        var external = Source(outside);
        Directory.CreateDirectory(Path.Combine(w.Dir, "pam-documents"));
        File.CreateSymbolicLink(Path.Combine(w.Dir, "pam-documents", "proof.txt"), external);
        long document;
        using (var s = w.As(PamSeed.CustA))
        using (var source = File.OpenRead(external))
        {
            var digest = Convert.ToHexString(SHA256.HashData(source)).ToLowerInvariant();
            document = s.PamDocumentAdd(C, asset, "TRANSFER", "pam-documents/proof.txt", digest);
        }
        var viewer = Open(w, Workspace.Viewer);
        try
        {
            _ = viewer.PamSelect(asset); Load(viewer);
            viewer.PamInspectorTab("documents"); Shots.Settle();
            Assert.False(await viewer.PamVerifyDocument(asset, document));
            Assert.Equal(Loc.T("pam.document.unsafe"), Tree.Named<TextBlock>(viewer, "DocumentCheck-" + document).Text);
        }
        finally { viewer.Close(); }
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SqliteOpen([MarshalAs(UnmanagedType.LPUTF8Str)] string path, out IntPtr database);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SqliteExecute(IntPtr database, [MarshalAs(UnmanagedType.LPUTF8Str)] string sql, IntPtr callback, IntPtr argument, IntPtr error);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SqliteClose(IntPtr database);

    // A real SQLite constraint failure proves cleanup after authorization and file copying succeed.
    private static void ExecuteSql(string path, string sql)
    {
        var library = NativeLibrary.Load(OperatingSystem.IsWindows() ? "winsqlite3.dll" : OperatingSystem.IsMacOS() ? "libsqlite3.dylib" : "libsqlite3.so.0");
        IntPtr database = IntPtr.Zero;
        var close = Marshal.GetDelegateForFunctionPointer<SqliteClose>(NativeLibrary.GetExport(library, "sqlite3_close"));
        try
        {
            var open = Marshal.GetDelegateForFunctionPointer<SqliteOpen>(NativeLibrary.GetExport(library, "sqlite3_open"));
            var execute = Marshal.GetDelegateForFunctionPointer<SqliteExecute>(NativeLibrary.GetExport(library, "sqlite3_exec"));
            Assert.Equal(0, open(path, out database));
            Assert.Equal(0, execute(database, sql, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero));
        }
        finally
        {
            if (database != IntPtr.Zero) close(database);
            NativeLibrary.Free(library);
        }
    }
}
