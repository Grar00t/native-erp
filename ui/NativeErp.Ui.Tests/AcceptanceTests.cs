using System.Linq;
using Avalonia.Controls;
using Avalonia.Headless;
using Avalonia.Headless.XUnit;
using Avalonia.Input;
using Avalonia.Styling;
using NativeErp.Ui;
using NativeErp.Ui.Core;
using Xunit;

namespace NativeErp.Ui.Tests;

/// <summary>
/// The windows_desktop checks of the Win32 acceptance script that apply to the ERP shell, run headless.
/// Quick Assist, Remote Desktop, image processing and the PDF inspector are not ported.
/// </summary>
public class AcceptanceTests
{
    [AvaloniaFact]
    public void Empty_start()
    {
        using var w = new Workspace();
        var win = Shots.Open(w, Lang.Ar, ThemeVariant.Light);
        Assert.True(Tree.Has(win, "EmptyState"));
        Assert.True(Tree.Has(win, "CreateCompany"));
        for (int i = 0; i < 6; i++) Assert.Equal("0", Tree.Named<TextBlock>(win, "Kpi" + i).Text);
        Assert.Equal(Avalonia.Media.FlowDirection.RightToLeft, win.FlowDirection);
        win.Close();
    }

    [AvaloniaFact]
    public void English_layout()
    {
        using var w = new Workspace();
        var win = Shots.Open(w, Lang.Ar, ThemeVariant.Light);
        Click(win, "LangToggle");
        Assert.Equal(Avalonia.Media.FlowDirection.LeftToRight, win.FlowDirection);
        Assert.Equal("Create company", Tree.Named<Button>(win, "CreateCompany").Content);
        Assert.Equal("Overview", Tree.Named<Button>(win, "NavOverview").Content);
        win.Close();
    }

    [AvaloniaFact]
    public void Create_company()
    {
        using var w = new Workspace();
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light);
        Tree.Named<Button>(win, "CreateCompany").Focus();
        win.ShowCompanyForm();
        Shots.Settle();
        Tree.Named<TextBox>(win, "CompanyCode").Text = "TEST-CO";
        Tree.Named<TextBox>(win, "CompanyName").Text = "TEST company";
        Click(win, "SaveCompany");
        Assert.Equal("TEST-CO", win.Company);
        Assert.Equal("1", Tree.Named<TextBlock>(win, "Kpi0").Text);
        Assert.False(Tree.Has(win, "EmptyState"));
        win.Close();
    }

    [AvaloniaFact]
    public void Contract_visible()
    {
        using var w = new Workspace();
        w.SeedCompany();
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light);
        win.Navigate(Page.Records);
        Click(win, "EmptyNewContract");
        Tree.Named<TextBox>(win, "ContractRef").Text = "TEST-C-9";
        Tree.Named<TextBox>(win, "ContractTitle").Text = "TEST lease";
        Tree.Named<TextBox>(win, "ContractValue").Text = "1,500.25";
        Click(win, "SaveContract");
        Assert.True(Tree.Has(win, "Row-TEST-C-9"), win.Status);
        Assert.Contains(Tree.VisibleText(win), t => t.Text == "1,500.25");
        Assert.Equal("1", Tree.Named<TextBlock>(win, "Kpi1").Text);
        win.Close();
    }

    [AvaloniaFact]
    public void Search_includes_and_excludes()
    {
        using var w = new Workspace();
        w.SeedRecords();
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light);
        win.KeyPress(Key.K, RawInputModifiers.Control, PhysicalKey.K, "k");
        Shots.Settle();
        Assert.True(Tree.Named<TextBox>(win, "Search").IsFocused, "Ctrl+K focuses search");
        win.SetSearch("lease");
        Assert.True(Tree.Has(win, "Row-TEST-C-1"));
        Assert.False(Tree.Has(win, "Row-TEST-C-2"));
        Assert.False(Tree.Has(win, "Row-TEST-PO-1"));
        win.SetSearch("TEST-PO");
        Assert.True(Tree.Has(win, "Row-TEST-PO-1"));
        Assert.False(Tree.Has(win, "Row-TEST-C-1"));
        win.SetSearch("no-such-reference");
        Assert.True(Tree.Has(win, "NoMatch"));
        win.Close();
    }

    [AvaloniaFact]
    public void Contract_persists_after_restart()
    {
        using var w = new Workspace();
        w.SeedCompany();
        var first = Shots.Open(w, Lang.En, ThemeVariant.Light);
        first.Navigate(Page.Records);
        Assert.True(first.CreateContract("TEST-C-7", "TEST restart", "10"), first.Status);
        first.Close();
        Assert.Null(first.Store);
        var second = Shots.Open(w, Lang.En, ThemeVariant.Light);
        second.Navigate(Page.Records);
        Assert.True(Tree.Has(second, "Row-TEST-C-7"));
        second.Close();
    }

    [AvaloniaFact]
    public void Purchase_flow_updates_order_statement_and_ledger()
    {
        using var w = new Workspace();
        w.SeedCompany();
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light);
        win.Navigate(Page.Purchasing);
        Assert.True(win.CreateOrder("TEST-PO-5", "TEST-ITEM-5", "TEST cables", "8", "20.00", Workspace.Date), win.Status);
        Assert.True(win.Receive("TEST-PO-5", "TEST-GRN-5", "8"), win.Status);
        Assert.True(win.Invoice("TEST-PO-5", "TEST-INV-5", "8", "20.00"), win.Status);
        var o = win.Store!.Order(Workspace.Company, "TEST-PO-5")!;
        Assert.Equal((8, 8, 8), (o.Ordered, o.Received, o.Invoiced));
        Assert.False(win.Receive("TEST-PO-5", "TEST-GRN-6", "1")); // over-receipt is refused by the core
        win.Navigate(Page.Accounts);
        var tb = win.Store.TrialBalance(Workspace.Company, "2099-12-31")!;
        Assert.Equal(tb.DebitHalalas, tb.CreditHalalas);
        Assert.True(Tree.Has(win, "TrialBalanceTable"));
        win.Close();
    }

    [AvaloniaFact]
    public void Clean_exit()
    {
        using var w = new Workspace();
        w.SeedRecords();
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light);
        win.Close();
        Assert.Null(win.Store);
        using var reopened = new ErpStore(w.Db); // no lock left behind
        Assert.Single(reopened.Companies());
    }

    private static void Click(Window win, string name)
    {
        var b = Tree.Named<Button>(win, name);
        b.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
        Shots.Settle();
    }
}
