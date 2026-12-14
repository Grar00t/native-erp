using Avalonia.VisualTree;
using System;
using System.Linq;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Media;
using Avalonia.Styling;
using NativeErp.Ui;
using Xunit;
using Xunit.Abstractions;

namespace NativeErp.Ui.Tests;

/// <summary>Phase 7: what each screen shows is its own, from the store, and nothing internal leaks.</summary>
public class FillerTests(ITestOutputHelper log)
{
    private static string[] Rendered(Window w) => Tree.VisibleText(w).Select(t => t.Text!).ToArray();
    // Section labels also name the page's counter cards, so look inside the detail card only.
    private static string[] Detail(Window w)
    {
        var pane = Tree.Named<Border>(w, "DetailPane");
        return Tree.VisibleText(w).Where(t => t.GetVisualAncestors().Contains(pane)).Select(t => t.Text!).ToArray();
    }

    private static void NoDeniedCode(Window w, string where)
    {
        var leaked = Rendered(w).Where(t => t.Contains("DENIED:", StringComparison.Ordinal)).ToArray();
        Assert.True(leaked.Length == 0, $"{where}: raw permission code on screen: {string.Join(" | ", leaked)}");
    }

    [AvaloniaTheory]
    [InlineData(Lang.En)]
    [InlineData(Lang.Ar)]
    public void Denied_action_is_shown_as_a_sentence_not_a_code(Lang lang)
    {
        using var w = new Workspace();
        w.SeedRecords();
        var win = Shots.Open(w, lang, ThemeVariant.Light, Workspace.Viewer);
        win.Navigate(Page.Purchasing);
        Assert.False(win.CreateOrder("TEST-PO-9", "TEST-ITEM-9", "TEST", "1", "1.00", Workspace.Date));
        Assert.Contains("DENIED:purchasing.create", win.Status); // the core's code is kept for diagnosis
        Shots.Settle();
        NoDeniedCode(win, "purchasing " + lang);
        var expected = Loc.T("perm.denied", Loc.T("perm.purchasing.create"));
        Assert.Equal(expected, Tree.Named<TextBlock>(win, "StatusLine").Text);
        log.WriteLine($"{lang}: {expected}");
        win.Close();
    }

    [AvaloniaFact]
    public void Every_core_permission_has_a_sentence_in_both_languages()
    {
        // The role seed lists every module.action the core can deny.
        var perms = new[] { "accounts.post", "accounts.view", "pam.admin", "pam.custody", "pam.dispose_approve", "pam.dispose_remove",
            "pam.dispose_request", "pam.import", "pam.post", "pam.receive", "pam.request", "pam.review", "pam.scan", "pam.verify",
            "pam.view", "purchasing.approve", "purchasing.create", "purchasing.view", "records.create", "records.view",
            "workspace.create_company", "workspace.manage_users",
            "documents.view", "documents.create", "documents.edit", "documents.share", "documents.link", "documents.approve", "documents.token" };
        foreach (var lang in new[] { Lang.En, Lang.Ar })
        {
            Loc.Current = lang;
            foreach (var p in perms)
            {
                var text = Loc.Human("Not saved: DENIED:" + p);
                Assert.DoesNotContain("DENIED", text);
                Assert.NotEqual(Loc.T("reason.role"), text); // specific, not the generic fallback
            }
            Assert.Equal(Loc.T("reason.own"), Loc.Human("DENIED:purchasing.approve:MAKER_CHECKER"));
        }
    }

    [AvaloniaFact]
    public void Switching_to_a_company_without_purchasing_leaves_no_denied_read_on_screen()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        using (var admin = w.As(Workspace.Admin))
        {
            admin.CreateCompany("TEST-CO2", "TEST second");
            admin.Grant(PamSeed.Inv1, "TEST-CO2", "clerk"); // purchasing in TEST-CO2, PAM only in TEST-CO
        }
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light, PamSeed.Inv1);
        win.SelectCompany("TEST-CO2");
        Assert.Equal(Page.Home, win.CurrentPage);
        win.SelectCompany(Workspace.Company);
        Assert.Equal(Page.Assets, win.CurrentPage);
        win.PamSelectQueue("exceptions");
        for (int i = 0; i < 400 && win.PamLoading is { IsCompleted: false }; i++) { Shots.Settle(); System.Threading.Thread.Sleep(5); }
        Shots.Settle();
        Assert.Equal("", win.Status);
        NoDeniedCode(win, "PAM after company switch");
        win.Close();
    }

    [AvaloniaFact]
    public void Each_screen_shows_only_its_own_counters_and_they_match_the_store()
    {
        using var w = new Workspace();
        w.SeedRecords();
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light);
        var k = win.Store!.Kpis(Workspace.Company);
        foreach (var (page, kinds) in new[] { (Page.Records, new[] { 1, 2, 3, 4, 5 }), (Page.Purchasing, new[] { 2, 3, 4 }),
                                             (Page.Home, Array.Empty<int>()), (Page.Accounts, Array.Empty<int>()), (Page.Assets, Array.Empty<int>()) })
        {
            win.Navigate(page);
            Shots.Settle();
            for (int i = 0; i < 6; i++)
            {
                var shown = Tree.Has(win, "KpiCard" + i);
                Assert.True(shown == kinds.Contains(i), $"{page}: counter {i} shown={shown}");
                if (shown) Assert.Equal(k.ForCompany(i).ToString("N0"), Tree.Named<TextBlock>(win, "Kpi" + i).Text);
            }
            log.WriteLine($"{page}: counters [{string.Join(",", kinds.Select(i => $"{i}={k.ForCompany(i)}"))}]");
        }
        // The records list agrees with its counters.
        win.Navigate(Page.Records);
        foreach (var (scope, kind) in new[] { (Core.Scope.Contracts, 1), (Core.Scope.Orders, 2), (Core.Scope.Receipts, 3), (Core.Scope.Invoices, 4), (Core.Scope.Ledger, 5) })
            Assert.Equal(k.ForCompany(kind), win.Store.Page(Workspace.Company, scope, Core.SearchMode.List, "", Core.Scope.All, "", MainWindow.PageSize).Rows.Count);
        win.Close();
    }

    [AvaloniaFact]
    public void Order_without_receipts_or_invoices_hides_those_sections()
    {
        using var w = new Workspace();
        w.SeedRecords();
        foreach (var lang in new[] { Lang.En, Lang.Ar })
        {
            var win = Shots.Open(w, lang, ThemeVariant.Light, Workspace.Viewer);
            win.Navigate(Page.Purchasing);
            win.Select("TEST-PO-2"); // two pending, none approved, none invoiced
            Shots.Settle();
            var text = Detail(win);
            Assert.DoesNotContain(lang == Lang.En ? "None" : "لا يوجد", text); // the placeholder string this phase deleted
            Assert.DoesNotContain(Loc.T("po.receipts"), text);
            Assert.DoesNotContain(Loc.T("po.invoices"), text);
            win.Select("TEST-PO-1"); // one receipt, one invoice
            Shots.Settle();
            text = Detail(win);
            Assert.Contains(Loc.T("po.receipts"), text);
            Assert.Contains(Loc.T("po.invoices"), text);
            win.Close();
        }
    }

    [AvaloniaFact]
    public void Brand_is_one_left_to_right_run_in_both_languages()
    {
        using var w = new Workspace();
        w.SeedRecords();
        foreach (var lang in new[] { Lang.En, Lang.Ar })
        {
            var win = Shots.Open(w, lang, ThemeVariant.Light);
            var brand = Tree.Named<TextBlock>(win, "Brand");
            Assert.Equal("Native ERP", brand.Text);
            Assert.Equal(FlowDirection.LeftToRight, brand.FlowDirection);
            Assert.Single(brand.TextLayout.TextLines);
            win.Close();
        }
    }

    [AvaloniaFact]
    public void Page_titles_stay_on_one_line_at_the_minimum_window_size()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        foreach (var lang in new[] { Lang.En, Lang.Ar })
        {
            var win = Shots.Open(w, lang, ThemeVariant.Light, Workspace.Admin, 1280, 720);
            foreach (var page in new[] { Page.Home, Page.Records, Page.Purchasing, Page.Accounts, Page.Assets })
            {
                win.Navigate(page);
                Shots.Settle();
                var title = Tree.Named<TextBlock>(win, "PageTitle");
                Assert.True(title.TextLayout.TextLines.Count == 1, $"{lang} {page}: '{title.Text}' wraps to {title.TextLayout.TextLines.Count} lines");
            }
            win.Close();
        }
    }
}
