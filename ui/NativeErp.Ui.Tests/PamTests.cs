using System;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Styling;
using Avalonia.VisualTree;
using NativeErp.Ui;
using NativeErp.Ui.Core;
using Xunit;
using Xunit.Abstractions;

namespace NativeErp.Ui.Tests;

/// <summary>PAM through the window: Department → section → queue, the scan → exception → two-custodian
/// transfer → posting batch flow, role gating with reasons, and keyset paging from the core.</summary>
public class PamTests(ITestOutputHelper log)
{
    private const string C = Workspace.Company;

    private static MainWindow Open(Workspace w, string user, string queue)
    {
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light, user);
        win.Navigate(Page.Assets);
        win.PamSelectQueue(queue);
        Load(win);
        return win;
    }
    private static void Load(MainWindow win)
    {
        for (int i = 0; i < 400; i++)
        {
            Shots.Settle();
            if (win.PamLoading is null or { IsCompleted: true }) { Shots.Settle(); Shots.Settle(); return; }
            System.Threading.Thread.Sleep(5);
        }
        throw new TimeoutException("PAM page did not load");
    }
    private static void Select(MainWindow win, long id) { _ = win.PamSelect(id); Load(win); }
    private static T? Named<T>(MainWindow win, string name) where T : Control =>
        win.GetVisualDescendants().OfType<T>().FirstOrDefault(c => c.Name == name);
    private static string Reason(MainWindow win, string button) => Named<TextBlock>(win, button + "Reason")?.Text ?? "";

    [AvaloniaFact]
    public async Task Full_flow_from_scan_to_posted_transfer()
    {
        using var w = new Workspace();
        PamSeed.Seed(w);

        // The scanner cannot verify their own exception; the reason is shown under the button.
        var scanner = Open(w, PamSeed.Inv1, "exceptions");
        // RoomB: KU080158 scanned but registered in RoomA, TEST-KX-1 not in the register, KAIRC001267 not scanned.
        Assert.Equal(new[] { "LOCATION_MISMATCH", "NOT_FOUND", "NOT_IN_REGISTER" }, scanner.PamRows.Select(r => r["kind"]).OrderBy(k => k).ToArray());
        var mismatch = scanner.PamRows.Single(r => r["kind"] == "LOCATION_MISMATCH");
        Assert.Equal(PamSeed.RoomA, mismatch["oracle_s_loc"]);
        Assert.Equal(PamSeed.RoomB, mismatch["scanned_s_loc"]);
        Select(scanner, mismatch.Id);
        Assert.False(Named<Button>(scanner, "Verify")!.IsEnabled);
        Assert.Equal(Loc.T("pam.reason.second"), Reason(scanner, "Verify"));
        Assert.False(await scanner.PamVerify(mismatch.Id));
        Assert.Contains("SAME_PERSON", scanner.Status);
        scanner.Close();

        // A second person verifies and converts.
        var verifier = Open(w, PamSeed.Inv2, "exceptions");
        Select(verifier, mismatch.Id);
        Assert.True(Named<Button>(verifier, "Verify")!.IsEnabled);
        Assert.True(await verifier.PamVerify(mismatch.Id));
        Load(verifier);
        Assert.True(await verifier.PamConvert(mismatch.Id, "PERMANENT", "Room reassigned TEST", ""));
        Load(verifier);
        Assert.DoesNotContain(verifier.PamRows, r => r.Id == mismatch.Id);
        verifier.Close();

        // Origin custodian (RoomA) and destination custodian (RoomB) each see it in their queue.
        foreach (var custodian in new[] { PamSeed.CustA, PamSeed.CustB })
        {
            var win = Open(w, custodian, "approvals");
            var t = Assert.Single(win.PamRows);
            Select(win, t.Id);
            Assert.True(Named<Button>(win, "ApproveTransfer")!.IsEnabled);
            Assert.True(await win.PamDecide(t.Id, true, ""));
            Load(win);
            Assert.Empty(win.PamRows);
            win.Close();
        }

        // The PAM administrator batches, locks and records the Oracle reference.
        var admin = Open(w, PamSeed.PamAdmin, "batches");
        Assert.True(await admin.PamNewBatch("WORKBENCH"));
        Load(admin);
        var batch = Assert.Single(admin.PamRows).Id;
        admin.PamSelectQueue("ready");
        Load(admin);
        var ready = Assert.Single(admin.PamRows);
        Select(admin, ready.Id);
        Assert.True(Named<Button>(admin, "AddToBatch")!.IsEnabled);
        Assert.True(await admin.PamAddToBatch(batch, ready.Id));
        Assert.True(await admin.PamLockBatch(batch));
        Assert.True(await admin.PamRecord(batch, ready.Id, true, "FA-TEST-1"));
        admin.PamSelectQueue("register");
        Load(admin);
        Assert.Equal(PamSeed.RoomB, admin.PamRows.Single(r => r["tag"] == "KU080158")["s_loc"]);
        admin.Close();

        using var s = w.As(PamSeed.PamAdmin);
        Assert.Equal(0, s.PamReconcile(C));
    }

    [AvaloniaFact]
    public void Overview_uses_summary_buckets_keyset_oldest_rows_and_cards_open_queues()
    {
        using var w = new Workspace();
        PamSeed.Seed(w);
        using (var s = w.As(Workspace.Admin))
        {
            var bucket = Assert.Single(s.PamExceptionAge(C, ""));
            Assert.Equal("0-7", bucket["bucket"]);
            Assert.Equal(3, bucket.Long("n"));
            Assert.Equal(3, s.PamOldestExceptions(C, "").Count);
            Assert.Equal(2, s.PamOldestExceptions(C, "", 2).Count);
        }
        var win = Open(w, Workspace.Admin, "overview");
        Assert.True(Tree.Has(win, "OverviewAgeChart"));
        Assert.True(Tree.Has(win, "OverviewOldest"));
        Assert.True(Tree.Has(win, "OverviewUpdated"));
        Assert.Equal("4", Named<TextBlock>(win, "OverviewValue-register")!.Text);
        var card = Named<Button>(win, "OverviewCard-exceptions")!;
        card.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
        Assert.Equal("exceptions", win.PamQueue);
        win.Close();
    }

    [AvaloniaFact]
    public async Task Department_workspace_lists_members_locations_and_gates_admin_actions()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);

        var win = Open(w, Workspace.Admin, "workspace");
        Assert.True(Tree.Has(win, "WorkspaceDept-ENV"));
        Assert.True(Tree.Has(win, "WorkspaceCount-ENV"));
        Assert.Contains(win.GetVisualDescendants().OfType<TextBlock>(), t => t.Text == PamSeed.CustA);
        Assert.Contains(win.GetVisualDescendants().OfType<TextBlock>(), t => t.Text == PamSeed.RoomA);
        Assert.True(Named<Button>(win, "AddMemberMenu")!.IsEnabled);
        Assert.True(Named<Button>(win, "AddLocationMenu")!.IsEnabled);

        using (var s = w.As(Workspace.Admin))
        {
            s.AddUser("TEST-member", "TEST-member");
            s.Grant("TEST-member", C, "viewer");
        }
        Assert.True(await win.PamAddMember("FIRE", "TEST-member", "viewer"));
        Assert.True(await win.PamAddLocation("1.CM.02.301", "BASIC SCIENCE", "FIRE", "TEST-member"));
        using (var s = w.As(Workspace.Admin))
        {
            Assert.Contains(s.PamMembers(C, "FIRE"), r => r["user"] == "TEST-member" && r["role"] == "viewer");
            Assert.Contains(s.PamLocations(C), r => r["s_loc"] == "1.CM.02.301" && r["custodian"] == "TEST-member");
        }
        win.Close();

        var viewer = Open(w, Workspace.Viewer, "workspace");
        foreach (var name in new[] { "AddMemberMenu", "AddLocationMenu" })
        {
            Assert.False(Named<Button>(viewer, name)!.IsEnabled, name);
            Assert.Equal(Loc.T("reason.role"), Reason(viewer, name));
        }
        Assert.False(await viewer.PamAddMember("ENV", "TEST-member", "viewer"));
        Assert.Contains("DENIED:pam.admin", viewer.Status);
        viewer.Close();

        // Membership scopes department queues: a user with the global viewer role but no member row sees no ENV exceptions.
        using (var s = w.As(Workspace.Admin))
        {
            s.AddUser("TEST-outsider", "TEST-outsider");
            s.Grant("TEST-outsider", C, "viewer");
        }
        var outsider = Open(w, "TEST-outsider", "exceptions");
        Assert.Empty(outsider.PamRows);
        outsider.Close();
    }

    [AvaloniaFact]
    public async Task Asset_inspector_lists_documents_and_copies_evidence_into_the_workspace()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var win = Open(w, PamSeed.CustA, "register");
        var row = win.PamRows.First(r => r["tag"] == "KU080158");
        Select(win, row.Id);
        Assert.True(Tree.Has(win, "Tab-documents"), win.Status);
        win.PamInspectorTab("documents");
        Shots.Settle();
        Assert.True(Named<Button>(win, "AddDocument")!.IsEnabled);
        var source = Path.Combine(w.Dir, "transfer-evidence.txt");
        File.WriteAllText(source, "transfer evidence TEST");
        Assert.True(await win.PamAttachDocument(row.Id, "TRANSFER", source));
        win.PamInspectorTab("documents");
        Shots.Settle();
        var copied = Assert.Single(Directory.GetFiles(Path.Combine(w.Dir, "pam-documents")));
        Assert.Equal(File.ReadAllText(source), File.ReadAllText(copied));
        using (var s = w.As(Workspace.Admin))
        {
            var detail = s.PamAsset(C, row.Id);
            var docs = detail.GetProperty("documents");
            var doc = Assert.Single(docs.EnumerateArray());
            Assert.Equal("TRANSFER", doc.GetProperty("kind").GetString());
            Assert.Equal("pam-documents/" + Path.GetFileName(copied), doc.GetProperty("path").GetString());
            Assert.Equal(64, doc.GetProperty("sha256").GetString()!.Length);
        }
        win.Close();

        var viewer = Open(w, Workspace.Viewer, "register");
        Select(viewer, row.Id);
        viewer.PamInspectorTab("documents");
        Shots.Settle();
        Assert.False(Named<Button>(viewer, "AddDocument")!.IsEnabled);
        Assert.Equal(Loc.T("reason.role"), Reason(viewer, "AddDocument"));
        viewer.Close();
    }

    [AvaloniaFact]
    public void Compact_density_toggle_uses_28px_rows_and_saves_the_preference()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        using var preferences = new PreferenceScope(w.Dir);
        var win = Open(w, PamSeed.PamAdmin, "register");
        try
        {
            win.SetCompactDensity(false);
            Load(win);
            var row = win.GetVisualDescendants().OfType<Border>().First(b => b.Name?.StartsWith("PamRow-") == true);
            var comfortable = row.Bounds.Height;
            Assert.Equal(32, comfortable);
            win.SetCompactDensity(true);
            Shots.Settle();
            Assert.True(win.CompactDensity);
            Assert.True(NativeErp.Ui.Workspace.CompactDensity());
            row = win.GetVisualDescendants().OfType<Border>().First(b => b.Name?.StartsWith("PamRow-") == true);
            Assert.True(row.Bounds.Height < comfortable, $"compact {row.Bounds.Height} < comfortable {comfortable}");
            Assert.Equal(28, row.Bounds.Height);
        }
        finally
        {
            win.Close();
        }
    }

    [AvaloniaFact]
    public void Pam_only_user_starts_on_assets_without_recording_a_denial()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        long Denials() { using var s = w.As(Workspace.Admin); return s.Events(C, "DENIED", 500).GetArrayLength(); }
        var before = Denials();
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light, PamSeed.Inv1);
        Load(win);
        Assert.Equal(Page.Assets, win.CurrentPage);
        Assert.Equal("", win.Status);
        win.Close();
        Assert.Equal(before, Denials());
    }

    [AvaloniaFact]
    public async Task Viewer_sees_queues_but_every_action_is_disabled_with_a_reason()
    {
        using var w = new Workspace();
        PamSeed.Seed(w);
        var win = Open(w, Workspace.Viewer, "exceptions");
        Assert.NotNull(Named<Button>(win, "NavAssets"));
        Assert.NotEmpty(win.PamRows);
        Select(win, win.PamRows[0].Id);
        foreach (var name in new[] { "Verify", "Convert", "CloseTemporary", "CloseError" })
        {
            Assert.False(Named<Button>(win, name)!.IsEnabled, name);
            Assert.Equal(Loc.T("reason.role"), Reason(win, name));
        }
        Assert.False(await win.PamVerify(win.PamRows[0].Id));
        Assert.Contains("DENIED:pam.verify", win.Status);
        win.Close();

        // A user without any PAM role does not see the module.
        var clerk = Shots.Open(w, Lang.En, ThemeVariant.Light, Workspace.Clerk);
        Assert.Null(Named<Button>(clerk, "NavAssets"));
        clerk.Close();
    }

    [AvaloniaFact]
    public async Task Session_scans_classify_and_close_into_exceptions()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var win = Open(w, PamSeed.Inv1, "session");
        Assert.True(await win.PamOpenSession(PamSeed.RoomA));
        Assert.Equal(1, await win.PamScanTag("KU080158"));
        Assert.Equal(2, await win.PamScanTag("KAIRC001267"));
        Assert.Equal(3, await win.PamScanTag("TEST-KX-9"));
        Assert.Equal(4, await win.PamScanTag("KU080158"));
        Shots.Settle();
        Load(win);
        Assert.Equal("already scanned", Named<TextBlock>(win, "ScanResult")!.Text);
        Assert.Equal("KU080158", Named<TextBlock>(win, "ScanResultTag")!.Text);
        Assert.StartsWith("Found · 1", Named<TextBlock>(win, "Session-found")!.Text);
        Assert.StartsWith("Missing · 1", Named<TextBlock>(win, "Session-missing")!.Text); // KU080159 (normalised to RoomA)
        Assert.True(await win.PamCloseSession());
        win.PamSelectQueue("exceptions");
        Load(win);
        Assert.Equal(new[] { "LOCATION_MISMATCH", "NOT_FOUND", "NOT_IN_REGISTER" }, win.PamRows.Select(r => r["kind"]).OrderBy(k => k).ToArray());
        win.Close();
    }

    [AvaloniaFact]
    public async Task Data_quality_queue_lists_the_spreadsheet_defects_and_resolves_them()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var win = Open(w, PamSeed.PamAdmin, "flags");
        var rules = win.PamRows.Select(r => r["rule"]).OrderBy(r => r).ToArray();
        Assert.Equal(new[] { "DATE_RECEIVED_UNPARSED", "NO_SERIAL_REASON", "SLOC_FORMAT", "UNTAGGED", "ZERO_COST_BUNDLED" }, rules);
        // Paging one row at a time returns every flag once, including several flags on one asset.
        using (var s = w.As(PamSeed.PamAdmin))
        {
            var seen = new System.Collections.Generic.List<string>();
            long after = 0;
            for (PamPage page; (page = s.PamPage(C, "", "flags", "", after, 1)).Rows.Count > 0; after = page.Rows[^1].Id)
                seen.Add(page.Rows[0]["rule"]);
            Assert.Equal(rules, seen.OrderBy(r => r).ToArray());
        }
        var zero = win.PamRows.Single(r => r["rule"] == "ZERO_COST_BUNDLED");
        Select(win, zero.Id);
        Assert.Equal(Loc.T("pam.rule.ZERO_COST_BUNDLED"), Named<TextBlock>(win, "RuleHelp")!.Text);
        Assert.True(Named<Button>(win, "Component")!.IsEnabled);
        Assert.True(await win.PamResolve(zero.Long("asset"), "ZERO_COST_BUNDLED", "COMPONENT", "KU080158"));
        Load(win);
        Assert.DoesNotContain(win.PamRows, r => r["rule"] == "ZERO_COST_BUNDLED");
        win.PamSelectQueue("lookups");
        Load(win);
        Assert.Contains(win.PamRows, r => r["raw"] == "APP;IED BIOSYST");
        Assert.Contains(win.PamRows, r => r["raw"] == "BSIC SCIENCE");
        Assert.True(await win.PamReview("MANUFACTURER", "APP;IED BIOSYST", "APPLIED BIOSYSTEMS"));
        Load(win);
        Assert.DoesNotContain(win.PamRows, r => r["raw"] == "APP;IED BIOSYST");
        win.Close();
    }

    [AvaloniaFact]
    public void Register_pages_by_key_and_searches_on_the_server()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        using (var a = w.As(Workspace.Admin))
        {
            a.BulkBegin();
            for (int i = 0; i < 250; i++)
                a.PamImport(C, "ENV", "bulk.xlsx", i + 1, new[] { $"TEST-B{i:D4}", "", "Bulk TEST", "", $"SN{i}", "", "", "TEST-PO-B", "1", "", PamSeed.RoomA, "", "", "", "", "" });
            a.BulkEnd(true);
            var first = a.PamPage(C, "", "register", "", 0, 100);
            Assert.Equal(100, first.Rows.Count);
            Assert.True(first.HasMore);
            var second = a.PamPage(C, "", "register", "", first.Next!.Value, 100);
            Assert.True(second.Rows[0].Id > first.Rows[^1].Id);
            Assert.Single(a.PamPage(C, "", "register", "TEST-B0123", 0, 100).Rows);
            Assert.Equal(254, a.PamSummary(C, "ENV")["assets"]);
        }
        var win = Open(w, PamSeed.PamAdmin, "register");
        Assert.Equal(MainWindow.PageSize, win.PamRows.Count); // one page, not the register
        win.PamSearch("KAIRC");
        Load(win);
        Assert.Equal("KAIRC001267", Assert.Single(win.PamRows)["tag"]);
        log.WriteLine("register paged and searched on the server");
        win.Close();
    }
}
