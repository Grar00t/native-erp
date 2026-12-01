using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using NativeErp.Ui.Core;
using NativeErp.Ui.Views;
using static NativeErp.Ui.Views.Ui;

namespace NativeErp.Ui;

public enum Page { Overview, Records, Purchasing, Accounts }

/// <summary>
/// The shell: left navigation by module, top bar (company switcher, Ctrl+K search, language),
/// and a content area. Every number on screen is read from the SQLite store through ErpStore.
/// </summary>
public sealed class MainWindow : Window
{
    private readonly string _path;
    private ErpStore? _store;
    private string _company = "";
    private Page _page = Page.Overview;
    private Scope _scope = Scope.All;
    private string _term = "";
    private string? _selectedRef;
    private string _status = "";
    private bool _companyFormOpen, _contractFormOpen, _orderFormOpen;

    public MainWindow(string path, Lang lang)
    {
        _path = path;
        Loc.Current = lang;
        Title = Loc.T("app");
        Width = 1440;
        Height = 900;
        MinWidth = 1280;
        MinHeight = 720;
        this.Brush(BackgroundProperty, "Canvas");
        FontFamily = (FontFamily)Application.Current!.FindResource("UiFont")!;
        Open();
        KeyDown += OnKey;
        Closed += (_, _) => { _store?.Dispose(); _store = null; };
        Rebuild();
    }

    // ---- state and data access -------------------------------------------------------------
    public ErpStore? Store => _store;
    public string Company => _company;
    public Page CurrentPage => _page;
    public string Status => _status;

    private void Open()
    {
        try { _store = new ErpStore(_path); _status = ""; }
        catch (Exception e) { _store = null; _status = e.Message; }
        var companies = Companies();
        if (companies.Count > 0 && companies.All(c => c.Code != _company)) _company = companies[0].Code;
    }

    private IReadOnlyList<Company> Companies()
    {
        try { return _store?.Companies() ?? Array.Empty<Company>(); }
        catch (ErpException) { return Array.Empty<Company>(); }
    }

    public void SetLanguage(Lang lang)
    {
        Loc.Current = lang;
        try { Workspace.SaveLanguage(lang); } catch (Exception) { /* preference only */ }
        Rebuild();
    }

    public void Navigate(Page page) { _page = page; _selectedRef = null; Rebuild(); }
    public void SelectCompany(string code) { _company = code; _selectedRef = null; Rebuild(); }
    public void SetSearch(string term)
    {
        _term = term;
        if (_page is Page.Overview or Page.Accounts) _page = Page.Records;
        Rebuild();
        FocusSearch();
    }
    public void SetScope(Scope scope) { _scope = scope; Rebuild(); }
    public void Select(string? reference) { _selectedRef = reference; Rebuild(); }
    public void ShowCompanyForm() { _companyFormOpen = true; Rebuild(); }
    public void ShowContractForm() { _contractFormOpen = true; Rebuild(); }
    public void ShowOrderForm() { _orderFormOpen = true; Rebuild(); }

    private TextBox? SearchBox() => Avalonia.VisualTree.VisualExtensions.GetVisualDescendants(this)
        .OfType<TextBox>().FirstOrDefault(t => t.Name == "Search");
    private void FocusSearch() => SearchBox()?.Focus();

    private void OnKey(object? sender, KeyEventArgs e)
    {
        if (e.Key == Key.K && e.KeyModifiers.HasFlag(KeyModifiers.Control))
        {
            var box = SearchBox();
            box?.Focus();
            box?.SelectAll();
            e.Handled = true;
        }
    }

    private bool Try(Action write)
    {
        try { write(); _status = ""; return true; }
        catch (ErpException e) { _status = Loc.T("error", e.Message); return false; }
    }

    // ---- layout ----------------------------------------------------------------------------
    public void Rebuild()
    {
        FlowDirection = Loc.Current == Lang.Ar ? FlowDirection.RightToLeft : FlowDirection.LeftToRight;
        Title = Loc.T("app");
        var root = new Grid { Name = "Root" };
        root.ColumnDefinitions.Add(new ColumnDefinition(232, GridUnitType.Pixel));
        root.ColumnDefinitions.Add(new ColumnDefinition(1, GridUnitType.Star));
        root.RowDefinitions.Add(new RowDefinition(56, GridUnitType.Pixel));
        root.RowDefinitions.Add(new RowDefinition(1, GridUnitType.Star));

        var nav = BuildNav();
        Grid.SetRowSpan(nav, 2);
        root.Children.Add(nav);

        var top = BuildTopBar();
        Grid.SetColumn(top, 1);
        root.Children.Add(top);

        var scroller = new ScrollViewer
        {
            Name = "Content", Content = BuildPage(), Padding = new Thickness(Sp(6)),
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
        };
        Grid.SetColumn(scroller, 1);
        Grid.SetRow(scroller, 1);
        root.Children.Add(scroller);
        Content = root;
    }

    private Control BuildNav()
    {
        var items = new StackPanel { Spacing = Sp(1), Margin = new Thickness(Sp(3), Sp(4)) };
        var brand = Row(Sp(2),
            new Border { Width = 28, Height = 28, CornerRadius = new CornerRadius(6), Child = Text("N", 14, "AccentText", FontWeight.Bold) }
                .Brush(Border.BackgroundProperty, "Accent"),
            Text(Loc.T("app"), 16, "ChromeText", FontWeight.SemiBold));
        ((TextBlock)((Border)brand.Children[0]).Child!).HorizontalAlignment = HorizontalAlignment.Center;
        ((TextBlock)((Border)brand.Children[0]).Child!).VerticalAlignment = VerticalAlignment.Center;
        ((TextBlock)brand.Children[1]).VerticalAlignment = VerticalAlignment.Center;
        brand.Margin = new Thickness(Sp(2), 0, 0, Sp(6));
        items.Children.Add(brand);
        foreach (var (page, key) in new[] { (Page.Overview, "nav.overview"), (Page.Records, "nav.records"),
                                            (Page.Purchasing, "nav.purchasing"), (Page.Accounts, "nav.accounts") })
        {
            var b = Button(Loc.T(key), "nav", "Nav" + page);
            if (page == _page) b.Classes.Add("active");
            b.Click += (_, _) => Navigate(page);
            items.Children.Add(b);
        }
        var footer = Text(Loc.T("nav.workspace"), 12, "ChromeMuted");
        footer.Margin = new Thickness(Sp(5), 0, Sp(5), Sp(4));
        footer.VerticalAlignment = VerticalAlignment.Bottom;
        var g = new Grid { Name = "Nav" };
        g.Children.Add(items);
        g.Children.Add(footer);
        return new Border { Child = g }.Brush(Border.BackgroundProperty, "Chrome");
    }

    private Control BuildTopBar()
    {
        var companies = Companies();
        Control switcher;
        if (companies.Count == 0)
        {
            switcher = Text(Loc.T("company.none"), 14, "TextSecondary", name: "CompanySwitcher");
            ((TextBlock)switcher).VerticalAlignment = VerticalAlignment.Center;
        }
        else
        {
            var combo = new ComboBox
            {
                Name = "CompanySwitcher", Width = 280, VerticalAlignment = VerticalAlignment.Center,
                ItemsSource = companies.Select(c => $"{c.Name} · {c.Code}").ToList(),
                SelectedIndex = Math.Max(0, companies.ToList().FindIndex(c => c.Code == _company)),
            };
            combo.SelectionChanged += (_, _) =>
            {
                if (combo.SelectedIndex >= 0 && companies[combo.SelectedIndex].Code != _company)
                    SelectCompany(companies[combo.SelectedIndex].Code);
            };
            switcher = combo;
        }

        var search = new TextBox
        {
            Name = "Search", Text = _term, Watermark = Loc.T("search.hint") + "   " + Loc.T("search.key"),
            Width = 360, VerticalAlignment = VerticalAlignment.Center, IsVisible = companies.Count > 0,
        };
        search.KeyDown += (_, e) => { if (e.Key == Key.Enter) { SetSearch(search.Text ?? ""); e.Handled = true; } };

        var lang = Button(Loc.T("lang.toggle"), "secondary", "LangToggle");
        lang.VerticalAlignment = VerticalAlignment.Center;
        lang.Width = 96;
        lang.HorizontalContentAlignment = HorizontalAlignment.Center;
        lang.Click += (_, _) => SetLanguage(Loc.Current == Lang.En ? Lang.Ar : Lang.En);

        var g = new Grid { Name = "TopBar", Margin = new Thickness(Sp(6), 0) };
        g.ColumnDefinitions.Add(new ColumnDefinition(GridLength.Auto));
        g.ColumnDefinitions.Add(new ColumnDefinition(1, GridUnitType.Star));
        g.ColumnDefinitions.Add(new ColumnDefinition(GridLength.Auto));
        g.ColumnDefinitions.Add(new ColumnDefinition(GridLength.Auto));
        g.Children.Add(switcher);
        Grid.SetColumn(search, 2);
        search.Margin = new Thickness(Sp(4), 0);
        g.Children.Add(search);
        Grid.SetColumn(lang, 3);
        g.Children.Add(lang);
        return new Border { Child = g, BorderThickness = new Thickness(0, 0, 0, 1) }
            .Brush(Border.BackgroundProperty, "Surface").Brush(Border.BorderBrushProperty, "Border");
    }

    private Control BuildPage()
    {
        var page = new StackPanel { Spacing = Sp(6), Name = "PageBody" };
        if (_store == null)
        {
            page.Children.Add(Empty(Loc.T("unavailable"), _status, null, "EmptyState"));
            return page;
        }
        var title = Loc.T(_page switch
        {
            Page.Records => "records.title", Page.Purchasing => "purchasing.title",
            Page.Accounts => "accounts.title", _ => "overview.title",
        });
        page.Children.Add(Text(title, 28, "TextPrimary", FontWeight.SemiBold, "PageTitle"));
        page.Children.Add(BuildKpis());
        if (_status.Length > 0) page.Children.Add(Text(_status, 14, "Danger", name: "StatusLine"));

        if (Companies().Count == 0)
        {
            page.Children.Add(_companyFormOpen ? CompanyForm() : EmptyCompany());
            return page;
        }
        page.Children.Add(_page switch
        {
            Page.Records => RecordsPage(),
            Page.Purchasing => PurchasingPage(),
            Page.Accounts => AccountsPage(),
            _ => OverviewPage(),
        });
        return page;
    }

    private Control BuildKpis()
    {
        Dashboard? d = null;
        try { d = _store!.Dashboard(_company); } catch (ErpException) { }
        var keys = new[] { "kpi.companies", "kpi.contracts", "kpi.orders", "kpi.receipts", "kpi.invoices", "kpi.journal" };
        var grid = new UniformGrid { Columns = keys.Length, Name = "Kpis" };
        for (int i = 0; i < keys.Length; i++)
        {
            // Workspace-wide counts. Missing data shows a dash, never a placeholder number.
            var value = d == null ? "—" : d.Workspace[i].ToString("N0", CultureInfo.InvariantCulture);
            var v = Text(value, 28, "TextPrimary", FontWeight.SemiBold, "Kpi" + i);
            var card = Card(Stack(Sp(1), Text(Loc.T(keys[i]), 12, "TextSecondary", FontWeight.SemiBold), v), "KpiCard" + i);
            card.Margin = new Thickness(i == 0 ? 0 : Sp(2), 0, i == keys.Length - 1 ? 0 : Sp(2), 0);
            grid.Children.Add(card);
        }
        return grid;
    }

    private Control EmptyCompany()
    {
        var create = Button(Loc.T("empty.company.action"), "primary", "CreateCompany");
        create.Click += (_, _) => ShowCompanyForm();
        return Empty(Loc.T("empty.company.title"), Loc.T("empty.company.body"), create, "EmptyState");
    }

    private Control CompanyForm()
    {
        var code = new TextBox { Name = "CompanyCode", Width = 240, FlowDirection = FlowDirection.LeftToRight };
        var name = new TextBox { Name = "CompanyName", Width = 360 };
        var save = Button(Loc.T("form.save"), "primary", "SaveCompany");
        var cancel = Button(Loc.T("form.cancel"), "secondary");
        save.Click += (_, _) => CreateCompany(code.Text ?? "", name.Text ?? "");
        cancel.Click += (_, _) => { _companyFormOpen = false; Rebuild(); };
        return Card(Stack(Sp(4), Text(Loc.T("empty.company.action"), 20, "TextPrimary", FontWeight.SemiBold),
            Row(Sp(4), Field(Loc.T("form.code"), code), Field(Loc.T("form.name"), name)),
            Row(Sp(2), save, cancel)), "CompanyForm", 24);
    }

    public bool CreateCompany(string code, string name)
    {
        if (!Try(() => _store!.CreateCompany(code.Trim(), name.Trim()))) { Rebuild(); return false; }
        _company = code.Trim();
        _companyFormOpen = false;
        Rebuild();
        return true;
    }

    // ---- overview --------------------------------------------------------------------------
    private Control OverviewPage()
    {
        Dashboard? d = null;
        try { d = _store!.Dashboard(_company); } catch (ErpException) { }
        var widths = new[] { new GridLength(1, GridUnitType.Star), new GridLength(160), new GridLength(160), new GridLength(96) };
        var body = new StackPanel { Name = "RecentTable" };
        var header = Columns(widths);
        header.Height = 36;
        header.Children.Add(Cell(Loc.T("col.ref"), 0, brush: "TextSecondary", weight: FontWeight.SemiBold, size: 12));
        header.Children.Add(Cell(Loc.T("col.kind"), 1, brush: "TextSecondary", weight: FontWeight.SemiBold, size: 12));
        header.Children.Add(Cell(Loc.T("po.ref"), 2, brush: "TextSecondary", weight: FontWeight.SemiBold, size: 12));
        header.Children.Add(Cell("#", 3, true, "TextSecondary", FontWeight.SemiBold, 12));
        body.Children.Add(new Border { Child = header, BorderThickness = new Thickness(0, 0, 0, 1) }.Brush(Border.BorderBrushProperty, "Border"));
        if (d == null || d.Recent.Count == 0)
        {
            var none = Text(Loc.T("overview.recent.empty"), 14, "TextSecondary", name: "RecentEmpty");
            none.Margin = new Thickness(Sp(3), Sp(4));
            body.Children.Add(none);
        }
        else foreach (var a in d.Recent)
        {
            var row = Columns(widths);
            row.Height = 40;
            row.Children.Add(Cell(a.Ref, 0));
            row.Children.Add(Cell(ActionName(a.Action), 1, brush: "TextSecondary"));
            row.Children.Add(Cell(a.Order, 2, brush: "TextSecondary"));
            row.Children.Add(Cell(a.Events.ToString(CultureInfo.InvariantCulture), 3, true));
            body.Children.Add(row);
        }
        return Card(Stack(Sp(3), Text(Loc.T("overview.recent"), 16, "TextPrimary", FontWeight.SemiBold), body), "RecentCard");
    }

    private static string ActionName(string action) => action switch
    {
        "CONTRACT" or "ACTIVATE" or "CLOSE" => Loc.T("kind.1"),
        "PURCHASE" => Loc.T("kind.2"),
        "RECEIVE" => Loc.T("kind.3"),
        "INVOICE" => Loc.T("kind.4"),
        "JOURNAL" => Loc.T("kind.5"),
        _ => Loc.T("kind.6"),
    };

    // ---- records ---------------------------------------------------------------------------
    private IReadOnlyList<RecordRow> Rows(Scope scope)
    {
        try { return _store!.Search(_company, scope, _term); }
        catch (ErpException e) { _status = e.Message; return Array.Empty<RecordRow>(); }
    }

    private Control RecordsPage()
    {
        var chips = Row(Sp(2));
        chips.Name = "ScopeChips";
        foreach (var (scope, key) in new[] { (Scope.All, "scope.all"), (Scope.Contracts, "scope.contracts"),
                     (Scope.Orders, "scope.orders"), (Scope.Receipts, "scope.receipts"),
                     (Scope.Invoices, "scope.invoices"), (Scope.Ledger, "scope.journal") })
        {
            var chip = Button(Loc.T(key), "chip", "Scope" + scope);
            if (scope == _scope) chip.Classes.Add("active");
            chip.Click += (_, _) => SetScope(scope);
            chips.Children.Add(chip);
        }
        var add = Button(Loc.T("records.new"), "primary", "NewContract");
        add.Click += (_, _) => ShowContractForm();
        var toolbar = new DockPanel { LastChildFill = false };
        DockPanel.SetDock(chips, Dock.Left);
        DockPanel.SetDock(add, Dock.Right);
        toolbar.Children.Add(chips);
        toolbar.Children.Add(add);

        var stack = Stack(Sp(4), toolbar);
        if (_contractFormOpen) stack.Children.Add(ContractForm());
        var rows = Rows(_scope);
        if (rows.Count == 0 && _term.Length == 0 && _scope == Scope.All)
        {
            var first = Button(Loc.T("records.new"), "primary", "EmptyNewContract");
            first.Click += (_, _) => ShowContractForm();
            if (!_contractFormOpen) stack.Children.Add(Empty(Loc.T("records.empty.title"), Loc.T("records.empty.body"), first, "EmptyState"));
            return stack;
        }
        stack.Children.Add(MasterDetail(RecordsTable(rows), RecordDetail(rows.FirstOrDefault(r => r.Ref == _selectedRef))));
        return stack;
    }

    private static readonly GridLength[] RecordWidths =
    {
        new(128), new(168), new(1, GridUnitType.Star), new(96), new(64), new(136),
    };

    private Control RecordsTable(IReadOnlyList<RecordRow> rows)
    {
        var table = new StackPanel { Name = "RecordsTable" };
        var header = Columns(RecordWidths);
        header.Height = 36;
        string[] cols = { "col.kind", "col.ref", "col.details", "col.state", "col.qty", "col.amount" };
        for (int i = 0; i < cols.Length; i++)
            header.Children.Add(Cell(Loc.T(cols[i]), i, i >= 4, "TextSecondary", FontWeight.SemiBold, 12));
        table.Children.Add(new Border { Child = header, BorderThickness = new Thickness(0, 0, 0, 1) }.Brush(Border.BorderBrushProperty, "Border"));
        if (rows.Count == 0)
        {
            var none = Text(Loc.T("records.nomatch"), 14, "TextSecondary", name: "NoMatch");
            none.Margin = new Thickness(Sp(3), Sp(4));
            table.Children.Add(none);
        }
        foreach (var r in rows.Take(500))
        {
            var row = Columns(RecordWidths);
            row.Height = 40;
            row.Children.Add(Cell(Loc.T("kind." + (int)r.Kind), 0, brush: "TextSecondary"));
            var reference = Cell(r.Ref, 1, weight: FontWeight.SemiBold);
            reference.FlowDirection = FlowDirection.LeftToRight;
            reference.TextAlignment = Loc.Current == Lang.Ar ? TextAlignment.Right : TextAlignment.Left;
            row.Children.Add(reference);
            row.Children.Add(Cell(r.Details, 2));
            row.Children.Add(Cell(StateName(r.State), 3, brush: "TextSecondary"));
            row.Children.Add(Cell(r.Qty, 4, true));
            row.Children.Add(Cell(r.Amount.Length == 0 ? "" : Money.Format(r.Amount), 5, true));
            var border = new Border { Child = row, Name = "Row-" + r.Ref, Cursor = new Cursor(StandardCursorType.Hand), BorderThickness = new Thickness(0, 0, 0, 1) }
                .Brush(Border.BorderBrushProperty, "Border");
            if (r.Ref == _selectedRef) border.Brush(Border.BackgroundProperty, "Selection");
            var reference2 = r.Ref;
            border.PointerPressed += (_, _) => Select(reference2);
            table.Children.Add(border);
        }
        var count = Text(Loc.T("records.count", rows.Count.ToString(CultureInfo.InvariantCulture)), 12, "TextSecondary", name: "RecordCount");
        count.Margin = new Thickness(Sp(3), Sp(3), Sp(3), 0);
        table.Children.Add(count);
        return Card(table, "RecordsCard", 0);
    }

    private static string StateName(string state) =>
        state is "DRAFT" or "ACTIVE" or "CLOSED" ? Loc.T("state." + state) : state;

    private Control RecordDetail(RecordRow? r)
    {
        var s = Stack(Sp(3), Text(Loc.T("detail.title"), 16, "TextPrimary", FontWeight.SemiBold));
        if (r == null)
            s.Children.Add(Text(Loc.T("detail.none"), 14, "TextSecondary", name: "DetailEmpty"));
        else
        {
            void Pair(string key, string value, bool ltr = false)
            {
                var v = Text(value, 14, "TextPrimary");
                if (ltr) { v.FlowDirection = FlowDirection.LeftToRight; v.TextAlignment = Loc.Current == Lang.Ar ? TextAlignment.Right : TextAlignment.Left; }
                s.Children.Add(Stack(Sp(1), Text(Loc.T(key), 12, "TextSecondary", FontWeight.SemiBold), v));
            }
            Pair("col.kind", Loc.T("kind." + (int)r.Kind));
            Pair("col.ref", r.Ref, true);
            Pair("col.details", r.Details);
            if (r.State.Length > 0) Pair("col.state", StateName(r.State));
            if (r.Qty.Length > 0) Pair("col.qty", r.Qty, true);
            if (r.Amount.Length > 0) Pair("col.amount", Money.Format(r.Amount), true);
        }
        return Card(s, "DetailPane");
    }

    private static Control MasterDetail(Control master, Control detail)
    {
        var g = new Grid { Name = "MasterDetail" };
        g.ColumnDefinitions.Add(new ColumnDefinition(1, GridUnitType.Star));
        g.ColumnDefinitions.Add(new ColumnDefinition(320, GridUnitType.Pixel));
        detail.Margin = new Thickness(Sp(4), 0, 0, 0);
        detail.VerticalAlignment = VerticalAlignment.Top;
        master.VerticalAlignment = VerticalAlignment.Top;
        Grid.SetColumn(detail, 1);
        g.Children.Add(master);
        g.Children.Add(detail);
        return g;
    }

    private Control ContractForm()
    {
        var reference = new TextBox { Name = "ContractRef", Width = 200, FlowDirection = FlowDirection.LeftToRight };
        var title = new TextBox { Name = "ContractTitle", Width = 320 };
        var value = new TextBox { Name = "ContractValue", Width = 160, FlowDirection = FlowDirection.LeftToRight };
        var save = Button(Loc.T("form.save"), "primary", "SaveContract");
        var cancel = Button(Loc.T("form.cancel"), "secondary");
        save.Click += (_, _) => CreateContract(reference.Text ?? "", title.Text ?? "", value.Text ?? "");
        cancel.Click += (_, _) => { _contractFormOpen = false; Rebuild(); };
        return Card(Stack(Sp(4), Text(Loc.T("records.new"), 16, "TextPrimary", FontWeight.SemiBold),
            Row(Sp(4), Field(Loc.T("contract.ref"), reference), Field(Loc.T("contract.title"), title), Field(Loc.T("contract.value"), value)),
            Row(Sp(2), save, cancel)), "ContractForm");
    }

    public bool CreateContract(string reference, string title, string sar)
    {
        if (!Money.TryParse(sar, out var halalas)) { _status = Loc.T("error", "INVALID_AMOUNT"); Rebuild(); return false; }
        var ok = Try(() => _store!.Write(Operation.Contract, _company, reference.Trim(), title.Trim(), null,
            halalas.ToString(CultureInfo.InvariantCulture)));
        if (ok) { _contractFormOpen = false; _selectedRef = reference.Trim(); }
        Rebuild();
        return ok;
    }

    // ---- purchasing ------------------------------------------------------------------------
    private Control PurchasingPage()
    {
        var add = Button(Loc.T("purchasing.new"), "primary", "NewOrder");
        add.Click += (_, _) => ShowOrderForm();
        var bar = new DockPanel { LastChildFill = false };
        DockPanel.SetDock(add, Dock.Right);
        bar.Children.Add(add);
        var stack = Stack(Sp(4), bar);
        if (_orderFormOpen) stack.Children.Add(OrderForm());
        var orders = Rows(Scope.Orders);
        if (orders.Count == 0 && _term.Length == 0)
        {
            if (!_orderFormOpen)
            {
                var first = Button(Loc.T("purchasing.new"), "primary", "EmptyNewOrder");
                first.Click += (_, _) => ShowOrderForm();
                stack.Children.Add(Empty(Loc.T("purchasing.empty.title"), Loc.T("purchasing.empty.body"), first, "EmptyState"));
            }
            return stack;
        }
        var selected = _selectedRef ?? orders.FirstOrDefault()?.Ref;
        var table = RecordsTable(orders);
        stack.Children.Add(MasterDetail(table, OrderDetail(selected)));
        return stack;
    }

    private static string Today() => DateTime.UtcNow.ToString("yyyy-MM-dd", CultureInfo.InvariantCulture);

    private Control OrderForm()
    {
        TextBox Box(string name, double width, bool ltr = true) =>
            new() { Name = name, Width = width, FlowDirection = ltr ? FlowDirection.LeftToRight : FlowDirection };
        var reference = Box("OrderRef", 160);
        var item = Box("OrderItem", 140);
        var title = Box("OrderTitle", 240, false);
        var qty = Box("OrderQty", 96);
        var price = Box("OrderPrice", 140);
        var date = Box("OrderDate", 120);
        date.Text = Today();
        var save = Button(Loc.T("form.save"), "primary", "SaveOrder");
        var cancel = Button(Loc.T("form.cancel"), "secondary");
        save.Click += (_, _) => CreateOrder(reference.Text ?? "", item.Text ?? "", title.Text ?? "", qty.Text ?? "", price.Text ?? "", date.Text ?? "");
        cancel.Click += (_, _) => { _orderFormOpen = false; Rebuild(); };
        var fields = new WrapPanel();
        foreach (var f in new[] { Field(Loc.T("po.ref"), reference), Field(Loc.T("po.item"), item), Field(Loc.T("po.title"), title),
                     Field(Loc.T("po.qty"), qty), Field(Loc.T("po.price"), price), Field(Loc.T("po.date"), date) })
        {
            f.Margin = new Thickness(0, 0, Sp(4), Sp(3));
            fields.Children.Add(f);
        }
        return Card(Stack(Sp(3), Text(Loc.T("purchasing.new"), 16, "TextPrimary", FontWeight.SemiBold), fields, Row(Sp(2), save, cancel)), "OrderForm");
    }

    public bool CreateOrder(string reference, string item, string title, string qty, string price, string date)
    {
        if (!long.TryParse(qty, NumberStyles.None, CultureInfo.InvariantCulture, out var q) || !Money.TryParse(price, out var p))
        { _status = Loc.T("error", "INVALID_QUANTITY_OR_PRICE"); Rebuild(); return false; }
        var ok = Try(() => _store!.PurchaseOrder(_company, reference.Trim(), title.Trim(), date.Trim(), item.Trim(), q, p));
        if (ok) { _orderFormOpen = false; _selectedRef = reference.Trim(); }
        Rebuild();
        return ok;
    }

    public bool Receive(string po, string reference, string qty)
    {
        var ok = long.TryParse(qty, NumberStyles.None, CultureInfo.InvariantCulture, out var q)
                 && Try(() => _store!.Receive(_company, reference.Trim(), po, Today(), q));
        if (!ok && _status.Length == 0) _status = Loc.T("error", "INVALID_QUANTITY");
        _selectedRef = po;
        Rebuild();
        return ok;
    }

    public bool Invoice(string po, string reference, string qty, string price)
    {
        var ok = long.TryParse(qty, NumberStyles.None, CultureInfo.InvariantCulture, out var q) && Money.TryParse(price, out var p)
                 && Try(() => _store!.Invoice(_company, reference.Trim(), po, Today(), q, p));
        if (!ok && _status.Length == 0) _status = Loc.T("error", "INVALID_QUANTITY_OR_PRICE");
        _selectedRef = po;
        Rebuild();
        return ok;
    }

    private Control OrderDetail(string? po)
    {
        var s = Stack(Sp(3));
        var o = po == null ? null : _store!.Order(_company, po);
        if (o == null)
        {
            s.Children.Add(Text(Loc.T("detail.none"), 14, "TextSecondary", name: "DetailEmpty"));
            return Card(s, "DetailPane");
        }
        var head = Text(o.PurchaseOrder, 16, "TextPrimary", FontWeight.SemiBold);
        head.FlowDirection = FlowDirection.LeftToRight;
        head.TextAlignment = Loc.Current == Lang.Ar ? TextAlignment.Right : TextAlignment.Left;
        s.Children.Add(head);
        s.Children.Add(Text(o.Description, 14, "TextSecondary"));
        s.Children.Add(Progress(o));
        var unit = Text(Loc.T("po.price") + ": " + Money.Format(o.UnitPriceHalalas), 14, "TextSecondary");
        s.Children.Add(unit);

        void Docs(string key, List<OrderDocument> docs, bool priced)
        {
            s.Children.Add(Text(Loc.T(key), 12, "TextSecondary", FontWeight.SemiBold));
            if (docs.Count == 0) s.Children.Add(Text(Loc.T("po.none"), 14, "TextSecondary"));
            foreach (var d in docs)
            {
                var line = Text(priced ? $"{d.Reference}  ×{d.Quantity}  @ {Money.Format(d.UnitPriceHalalas)}" : $"{d.Reference}  ×{d.Quantity}", 14, "TextPrimary");
                line.FlowDirection = FlowDirection.LeftToRight;
                line.TextAlignment = Loc.Current == Lang.Ar ? TextAlignment.Right : TextAlignment.Left;
                s.Children.Add(line);
            }
        }
        Docs("po.receipts", o.Receipts, false);
        Docs("po.invoices", o.Invoices, true);

        if (o.ToReceive > 0)
        {
            var rref = new TextBox { Name = "ReceiptRef", FlowDirection = FlowDirection.LeftToRight };
            var rqty = new TextBox { Name = "ReceiptQty", Text = o.ToReceive.ToString(CultureInfo.InvariantCulture), FlowDirection = FlowDirection.LeftToRight };
            var go = Button(Loc.T("form.save"), "secondary", "SaveReceipt");
            go.Click += (_, _) => Receive(o.PurchaseOrder, rref.Text ?? "", rqty.Text ?? "");
            s.Children.Add(FormGrid(Loc.T("po.receive"), go, Field(Loc.T("po.docref"), rref), Field(Loc.T("po.qty"), rqty)));
        }
        if (o.AvailableToInvoice > 0)
        {
            var iref = new TextBox { Name = "InvoiceRef", FlowDirection = FlowDirection.LeftToRight };
            var iqty = new TextBox { Name = "InvoiceQty", Text = o.AvailableToInvoice.ToString(CultureInfo.InvariantCulture), FlowDirection = FlowDirection.LeftToRight };
            var iprice = new TextBox { Name = "InvoicePrice", Text = Money.Format(o.UnitPriceHalalas), FlowDirection = FlowDirection.LeftToRight };
            var go = Button(Loc.T("form.save"), "secondary", "SaveInvoice");
            go.Click += (_, _) => Invoice(o.PurchaseOrder, iref.Text ?? "", iqty.Text ?? "", iprice.Text ?? "");
            s.Children.Add(FormGrid(Loc.T("po.invoice"), go, Field(Loc.T("po.docref"), iref), Field(Loc.T("po.qty"), iqty), Field(Loc.T("po.price"), iprice)));
        }
        return Card(s, "DetailPane");
    }

    /// <summary>A titled two-column field grid with its action, separated from the section above by a rule.</summary>
    private static Control FormGrid(string title, Button action, params Control[] fields)
    {
        var g = new Grid { ColumnDefinitions = new ColumnDefinitions("*,12,*") };
        for (int i = 0; i < fields.Length; i++)
        {
            if (i % 2 == 0) g.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
            fields[i].Margin = new Thickness(0, 0, 0, Sp(2));
            Grid.SetRow(fields[i], i / 2);
            Grid.SetColumn(fields[i], i % 2 == 0 ? 0 : 2);
            g.Children.Add(fields[i]);
        }
        action.Classes.Remove("secondary");
        action.Classes.Add("primary");
        var rule = new Border { Height = 1, Margin = new Thickness(0, Sp(2), 0, Sp(1)) }.Brush(Border.BackgroundProperty, "Border");
        return Stack(Sp(2), rule, Text(title, 14, "TextPrimary", FontWeight.SemiBold), g, action);
    }

    /// <summary>Ordered / received / invoiced as three proportional bars, numbers from the order statement.</summary>
    private static Control Progress(OrderStatement o)
    {
        var s = Stack(Sp(2));
        s.Name = "OrderProgress";
        foreach (var (key, value) in new[] { ("po.ordered", o.Ordered), ("po.received", o.Received), ("po.invoiced", o.Invoiced) })
        {
            var label = new DockPanel();
            var n = Text(value.ToString(CultureInfo.InvariantCulture), 12, "TextPrimary", FontWeight.SemiBold);
            n.FlowDirection = FlowDirection.LeftToRight;
            DockPanel.SetDock(n, Dock.Right);
            label.Children.Add(n);
            label.Children.Add(Text(Loc.T(key), 12, "TextSecondary"));
            var track = new Border { Height = 6, CornerRadius = new CornerRadius(3) }.Brush(Border.BackgroundProperty, "SurfaceAlt");
            var fill = new Border { Height = 6, CornerRadius = new CornerRadius(3), HorizontalAlignment = HorizontalAlignment.Left }
                .Brush(Border.BackgroundProperty, "Accent");
            var ratio = o.Ordered == 0 ? 0 : (int)(value * 1000 / o.Ordered);
            var bar = new Grid();
            bar.ColumnDefinitions.Add(new ColumnDefinition(ratio, GridUnitType.Star));
            bar.ColumnDefinitions.Add(new ColumnDefinition(1000 - ratio, GridUnitType.Star));
            fill.HorizontalAlignment = HorizontalAlignment.Stretch;
            bar.Children.Add(track);
            Grid.SetColumnSpan(track, 2);
            bar.Children.Add(fill);
            s.Children.Add(Stack(Sp(1), label, bar));
        }
        return s;
    }

    // ---- accounts --------------------------------------------------------------------------
    private string _asOf = "";

    private Control AccountsPage()
    {
        if (_asOf.Length == 0) _asOf = Today();
        var asOf = new TextBox { Name = "AsOf", Text = _asOf, Width = 140, FlowDirection = FlowDirection.LeftToRight };
        asOf.KeyDown += (_, e) => { if (e.Key == Key.Enter) { _asOf = asOf.Text ?? ""; Rebuild(); } };
        var stack = Stack(Sp(4), Row(Sp(3), Field(Loc.T("accounts.asof"), asOf)));
        TrialBalance? tb = null;
        try { tb = _store!.TrialBalance(_company, _asOf); } catch (ErpException) { }
        if (tb == null) { stack.Children.Add(Text(Loc.T("error", _store!.Error), 14, "Danger", name: "StatusLine")); return stack; }
        var rows = tb.Accounts.Where(a => a.DebitHalalas != 0 || a.CreditHalalas != 0).ToList();
        if (rows.Count == 0)
        {
            var go = Button(Loc.T("purchasing.new"), "primary", "EmptyGoPurchasing");
            go.Click += (_, _) => { Navigate(Page.Purchasing); ShowOrderForm(); };
            stack.Children.Add(Empty(Loc.T("accounts.empty.title"), Loc.T("accounts.empty.body"), go, "EmptyState"));
            return stack;
        }
        var widths = new[] { new GridLength(160), new GridLength(1, GridUnitType.Star), new GridLength(110), new GridLength(150), new GridLength(150) };
        var table = new StackPanel { Name = "TrialBalanceTable" };
        var header = Columns(widths);
        header.Height = 36;
        string[] cols = { "col.code", "col.name", "col.type", "col.debit", "col.credit" };
        for (int i = 0; i < cols.Length; i++)
            header.Children.Add(Cell(Loc.T(cols[i]), i, i >= 3, "TextSecondary", FontWeight.SemiBold, 12));
        table.Children.Add(new Border { Child = header, BorderThickness = new Thickness(0, 0, 0, 1) }.Brush(Border.BorderBrushProperty, "Border"));
        foreach (var a in rows)
        {
            var r = Columns(widths);
            r.Height = 40;
            var code = Cell(a.Code, 0, weight: FontWeight.SemiBold);
            code.FlowDirection = FlowDirection.LeftToRight;
            code.TextAlignment = Loc.Current == Lang.Ar ? TextAlignment.Right : TextAlignment.Left;
            r.Children.Add(code);
            var name = Loc.Current == Lang.Ar ? a.NameAr : a.NameEn;
            r.Children.Add(Cell(name.Length > 0 ? name : a.Code, 1));
            r.Children.Add(Cell(Loc.T("type." + a.Type), 2, brush: "TextSecondary"));
            r.Children.Add(Cell(a.DebitHalalas == 0 ? "" : Money.Format(a.DebitHalalas), 3, true));
            r.Children.Add(Cell(a.CreditHalalas == 0 ? "" : Money.Format(a.CreditHalalas), 4, true));
            table.Children.Add(new Border { Child = r, BorderThickness = new Thickness(0, 0, 0, 1) }.Brush(Border.BorderBrushProperty, "Border"));
        }
        var total = Columns(widths);
        total.Height = 44;
        total.Children.Add(Cell(Loc.T("accounts.total"), 0, weight: FontWeight.SemiBold));
        total.Children.Add(Cell(Money.Format(tb.DebitHalalas), 3, true, weight: FontWeight.SemiBold));
        total.Children.Add(Cell(Money.Format(tb.CreditHalalas), 4, true, weight: FontWeight.SemiBold));
        table.Children.Add(total);
        stack.Children.Add(Card(table, "TrialBalanceCard", 0));
        return stack;
    }
}
