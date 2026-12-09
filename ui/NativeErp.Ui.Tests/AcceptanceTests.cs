using System;
using System.Linq;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Headless;
using Avalonia.Headless.XUnit;
using Avalonia.Input;
using Avalonia.Styling;
using Avalonia.Media;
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
        for (int i = 0; i < 6; i++) Assert.False(Tree.Has(win, "KpiCard" + i), "no counters before a company exists");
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
        Assert.Contains(Tree.VisibleText(win), t => t.Text == "Home");
        win.Close();
    }

    [AvaloniaFact]
    public void Navigation_icons_align_and_use_file_type_accents()
    {
        using var w = new Workspace();
        w.SeedCompany();
        string[] names = { "NavHome", "NavRecords", "NavPurchasing", "NavAccounts", "NavAssets", "NavPdf", "NavImage" };

        var english = Shots.Open(w, Lang.En, ThemeVariant.Light);
        foreach (var name in names) Assert.True(Tree.Has(english, name + "Icon"), name);
        Assert.Equal("Home", AutomationProperties.GetName(Tree.Named<Button>(english, "NavHome")));
        Assert.Equal("PDF inspector", AutomationProperties.GetName(Tree.Named<Button>(english, "NavPdf")));
        var lefts = names.Select(name => Tree.Bounds(Tree.Named<Control>(english, name + "Icon"), english).X).ToArray();
        Assert.All(lefts, x => Assert.Equal(lefts[0], x, 1));
        var pdf = Tree.Named<Avalonia.Controls.Shapes.Path>(english, "NavPdfIcon");
        var sheet = Tree.Named<Avalonia.Controls.Shapes.Path>(english, "NavRecordsIcon");
        var danger = ((ISolidColorBrush)pdf.Stroke!).Color;
        var success = ((ISolidColorBrush)sheet.Stroke!).Color;
        var image = Tree.Named<Avalonia.Controls.Shapes.Path>(english, "NavImageIcon");
        var info = ((ISolidColorBrush)image.Stroke!).Color;
        Assert.True(danger.R > danger.G && danger.R > danger.B, "PDF icon uses the red Danger token");
        Assert.True(success.G > success.R && success.G > success.B, "sheet icon uses the green Success token");
        Assert.True(info.B > info.R && info.B > info.G, "image icon uses the blue Info token");
        var englishHome = Tree.Bounds(Tree.Named<Control>(english, "NavHomeIcon"), english);
        var width = english.Bounds.Width;
        english.Close();

        var arabic = Shots.Open(w, Lang.Ar, ThemeVariant.Light);
        var rights = names.Select(name => Tree.Bounds(Tree.Named<Control>(arabic, name + "Icon"), arabic).Right).ToArray();
        Assert.All(rights, x => Assert.Equal(rights[0], x, 1));
        var arabicHome = Tree.Bounds(Tree.Named<Control>(arabic, "NavHomeIcon"), arabic);
        Assert.Equal(width - englishHome.Right, arabicHome.X, 1);
        arabic.Close();
    }

    [AvaloniaFact]
    public void Navigation_supports_keyboard_focus_and_activation()
    {
        using var w = new Workspace();
        w.SeedCompany();
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light);
        var home = Tree.Named<Button>(win, "NavHome");
        home.Focus();
        Shots.Settle();
        Assert.True(home.IsFocused);
        win.KeyPress(Key.Down, RawInputModifiers.None, PhysicalKey.ArrowDown, null);
        Shots.Settle();
        var records = Tree.Named<Button>(win, "NavRecords");
        Assert.True(records.IsFocused, "Down moves from Home to Records");
        Assert.Equal(new Thickness(1), records.BorderThickness);
        var focusBrush = Assert.IsType<SolidColorBrush>(records.BorderBrush);
        var frame = Shots.Frame(win);
        var rb = Tree.Bounds(records, win);
        var ringPixels = Pixels.Region(frame, new PixelRect((int)rb.X, (int)rb.Y, (int)rb.Width, (int)rb.Height));
        var ring = ringPixels.Count(p => Math.Abs(p.R - focusBrush.Color.R) <= 3 &&
                                         Math.Abs(p.G - focusBrush.Color.G) <= 3 &&
                                         Math.Abs(p.B - focusBrush.Color.B) <= 3);
        Assert.True(ring >= 4, $"focus ring rendered in {ring} pixels");
        win.KeyPress(Key.Up, RawInputModifiers.None, PhysicalKey.ArrowUp, null);
        Shots.Settle();
        Assert.True(home.IsFocused, "Up moves back to Home");
        win.KeyPress(Key.Tab, RawInputModifiers.None, PhysicalKey.Tab, "\t");
        Shots.Settle();
        Assert.True(records.IsFocused, "Tab also moves from Home to Records");
        win.KeyPress(Key.Enter, RawInputModifiers.None, PhysicalKey.Enter, "\r");
        Shots.Settle();
        Assert.True(Tree.Has(win, "RecordsTable"), "Enter activates the focused navigation item");
        win.Close();
    }

    [Fact]
    public void Every_string_key_has_english_and_arabic_text()
    {
        var field = typeof(Loc).GetField("S", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Static);
        var strings = (System.Collections.Generic.IReadOnlyDictionary<string, (string En, string Ar)>)field!.GetValue(null)!;
        Assert.NotEmpty(strings);
        foreach (var (key, value) in strings)
        {
            Assert.False(string.IsNullOrWhiteSpace(value.En), key);
            Assert.False(string.IsNullOrWhiteSpace(value.Ar), key);
            Assert.NotEqual(key, value.En);
            Assert.NotEqual(key, value.Ar);
        }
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
        Assert.Single(win.Store.Companies());
        Assert.False(Tree.Has(win, "EmptyState"));
        win.Navigate(Page.Records); // the new company's counters start at zero
        for (int i = 1; i <= 5; i++) Assert.Equal("0", Tree.Named<TextBlock>(win, "Kpi" + i).Text);
        win.Close();
    }

    [AvaloniaFact]
    public void Contract_visible()
    {
        using var w = new Workspace();
        w.SeedCompany();
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light);
        win.Navigate(Page.Records);
        Shots.Rows(win);
        Assert.True(Tree.Named<TextBlock>(win, "NoMatch").IsVisible, "empty list names the first action");
        Click(win, "NewContract");
        Tree.Named<TextBox>(win, "ContractRef").Text = "TEST-C-9";
        Tree.Named<TextBox>(win, "ContractTitle").Text = "TEST lease";
        Tree.Named<TextBox>(win, "ContractValue").Text = "1,500.25";
        Click(win, "SaveContract");
        Shots.Rows(win);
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
        Shots.Rows(win);
        Assert.True(Tree.Has(win, "Row-TEST-C-1"));
        Assert.False(Tree.Has(win, "Row-TEST-C-2"));
        Assert.False(Tree.Has(win, "Row-TEST-PO-1"));
        win.SetSearch("TEST-PO");
        Shots.Rows(win);
        Assert.True(Tree.Has(win, "Row-TEST-PO-1"));
        Assert.False(Tree.Has(win, "Row-TEST-C-1"));
        win.SetSearch("no-such-reference");
        Shots.Rows(win);
        Assert.True(Tree.Named<TextBlock>(win, "NoMatch").IsVisible);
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
        Shots.Rows(second);
        Assert.True(Tree.Has(second, "Row-TEST-C-7"));
        second.Close();
    }

    [AvaloniaFact]
    public void Purchase_flow_with_maker_checker_updates_statement_and_ledger()
    {
        using var w = new Workspace();
        w.SeedCompany();
        var admin = Shots.Open(w, Lang.En, ThemeVariant.Light);
        admin.Navigate(Page.Purchasing);
        Assert.True(admin.CreateOrder("TEST-PO-5", "TEST-ITEM-5", "TEST cables", "8", "20.00", Workspace.Date), admin.Status);
        admin.Close();

        var clerk = Shots.Open(w, Lang.En, ThemeVariant.Light, Workspace.Clerk);
        clerk.Navigate(Page.Purchasing);
        Assert.True(clerk.SubmitReceipt("TEST-PO-5", "TEST-GRN-5", "8"), clerk.Status);
        clerk.Navigate(Page.Home);
        Assert.False(Tree.Named<Button>(clerk, "Approve-TEST-GRN-5").IsEnabled, "a clerk cannot approve");
        Assert.False(clerk.ApproveDocument("RECEIPT", "TEST-GRN-5"));
        Assert.Contains("DENIED", clerk.Status);
        clerk.Close();

        var approver = Shots.Open(w, Lang.En, ThemeVariant.Light, Workspace.Approver);
        Assert.True(Tree.Named<Button>(approver, "Approve-TEST-GRN-5").IsEnabled);
        Click(approver, "Approve-TEST-GRN-5");
        Assert.Equal((8L, 8L, 0L), Statement(approver, "TEST-PO-5"));
        Assert.True(Tree.Has(approver, "Uninvoiced-TEST-PO-5"));
        approver.Close();

        clerk = Shots.Open(w, Lang.En, ThemeVariant.Light, Workspace.Clerk);
        Assert.True(clerk.SubmitInvoice("TEST-PO-5", "TEST-INV-5", "8", "20.00"), clerk.Status);
        Assert.True(clerk.SubmitReceipt("TEST-PO-5", "TEST-GRN-6", "1"), clerk.Status); // refused later, at approval
        clerk.Close();
        approver = Shots.Open(w, Lang.En, ThemeVariant.Light, Workspace.Approver);
        Assert.True(approver.ApproveDocument("INVOICE", "TEST-INV-5"), approver.Status);
        Assert.False(approver.ApproveDocument("RECEIPT", "TEST-GRN-6"), "receipt beyond the ordered quantity");
        Assert.Equal((8L, 8L, 8L), Statement(approver, "TEST-PO-5"));
        approver.Navigate(Page.Accounts);
        var tb = approver.Store!.TrialBalance(Workspace.Company, "2099-12-31")!;
        Assert.Equal(tb.DebitHalalas, tb.CreditHalalas);
        Assert.True(Tree.Has(approver, "TrialBalanceTable"));
        approver.Close();
    }

    private static (long, long, long) Statement(MainWindow win, string po)
    {
        var o = win.Store!.Order(Workspace.Company, po)!;
        return (o.Ordered, o.Received, o.Invoiced);
    }

    [AvaloniaFact]
    public void Clean_exit()
    {
        using var w = new Workspace();
        w.SeedRecords();
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light);
        win.Close();
        Assert.Null(win.Store);
        using var reopened = w.As(Workspace.Admin); // no lock left behind
        Assert.Single(reopened.Companies());
    }

    private static void Click(Window win, string name)
    {
        var b = Tree.Named<Button>(win, name);
        b.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
        Shots.Settle();
    }
}
