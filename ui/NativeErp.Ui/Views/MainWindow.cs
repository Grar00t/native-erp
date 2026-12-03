using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Globalization;
using System.Linq;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Controls.Templates;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using NativeErp.Ui.Core;
using NativeErp.Ui.Views;
using static NativeErp.Ui.Views.Ui;

namespace NativeErp.Ui;

public enum Page { Home, Records, Purchasing, Accounts, Assets }

/// <summary>
/// The shell: left navigation by module, top bar (company switcher, Ctrl+K search, language),
/// and a content area. Every number on screen is read from the SQLite store through ErpStore,
/// and every call names the acting user; the C core decides. The UI only hides or disables
/// controls the user's roles do not allow, and says why next to a disabled control.
/// </summary>
public sealed partial class MainWindow : Window
{
    public const int PageSize = 100;
    private readonly string _path;
    private readonly string _user;
    private ErpStore? _store;
    private bool _compactDensity = Workspace.CompactDensity();
    private double RowHeight => (double)Application.Current!.FindResource(_compactDensity ? "RowHeightCompact" : "RowHeight")!;
    private string _company = "";
    private Page _page = Page.Home;
    private Scope _scope = Scope.All;
    private string _term = "";
    private string? _selectedRef;
    private string _status = "";
    private bool _companyFormOpen, _contractFormOpen, _orderFormOpen;
    private HashSet<string> _perms = new();
    private HashSet<string> _workspacePerms = new();
    private IReadOnlyList<Company> _companies = Array.Empty<Company>();
    private IReadOnlyDictionary<string, HashSet<string>> _companyPermissions = new Dictionary<string, HashSet<string>>();
    private bool _initializing = true, _initializingSlow, _closed;
    private Task? _permissionLoading;
    private int _permissionGeneration;

    // Records list: virtualized, filled page by page off the UI thread.
    private readonly ObservableCollection<RecordRow> _rows = new();
    private Core.Page? _lastPage;
    private Task? _loading;
    private int _generation;

    public MainWindow(string path, Lang lang, string user)
    {
        _path = path;
        _user = user;
        Loc.Current = lang;
        Title = Loc.T("app");
        Width = 1440;
        Height = 900;
        MinWidth = 1280;
        MinHeight = 720;
        this.Brush(BackgroundProperty, "Canvas");
        FontFamily = (FontFamily)Application.Current!.FindResource("UiFont")!;
        Initialization = Open();
        KeyDown += OnKey;
        Closed += (_, _) =>
        {
            _closed = true;
            _generation++;
            _permissionGeneration++;
            PamInvalidateReads();
            var store = _store;
            _store = null;
            // Native disposal takes the same mutex as reads; never wait for it on the UI thread.
            if (store != null) _ = Task.Run(store.Dispose);
        };
        Rebuild();
    }

    // ---- state and data access -------------------------------------------------------------
    public ErpStore? Store => _store;
    public string Company => _company;
    public Page CurrentPage => _page;
    public string Status => _status;
    public IReadOnlyList<RecordRow> LoadedRows => _rows;
    public bool HasMoreRows => _lastPage?.HasMore == true;
    public Task? Loading => _loading;
    public Task Initialization { get; }

    private sealed record WindowData(ErpStore Store, IReadOnlyList<Company> Companies,
        HashSet<string> WorkspacePermissions, IReadOnlyDictionary<string, HashSet<string>> Permissions);

    private static WindowData ReadWindowData(ErpStore store)
    {
        var companies = store.Companies();
        return new WindowData(store, companies, store.Permissions("*"),
            companies.ToDictionary(c => c.Code, c => store.Permissions(c.Code)));
    }

    private void ApplyWindowData(WindowData data)
    {
        _companies = data.Companies;
        _workspacePerms = data.WorkspacePermissions;
        _companyPermissions = data.Permissions;
        ApplyPermissions();
    }

    private void ApplyPermissions() => _perms = _companyPermissions.TryGetValue(_company, out var p) ? p : _workspacePerms;

    private Task Open()
    {
        var done = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        Task.Run(() =>
        {
            var store = new ErpStore(_path, _user);
            try { return ReadWindowData(store); }
            catch { store.Dispose(); throw; }
        }).ContinueWith(t => Dispatcher.UIThread.Post(() =>
        {
            try
            {
                if (_closed)
                {
                    if (t.IsCompletedSuccessfully) _ = Task.Run(t.Result.Store.Dispose);
                    return;
                }
                _initializing = false;
                if (t.IsFaulted) _status = t.Exception!.GetBaseException().Message;
                else
                {
                    _store = t.Result.Store;
                    if (t.Result.Companies.Count > 0 && t.Result.Companies.All(c => c.Code != _company))
                        _company = t.Result.Companies[0].Code;
                    ApplyWindowData(t.Result);
                    _status = "";
                    if (!Can("purchasing.view") && Can("pam.view")) _page = Page.Assets;
                }
                Rebuild();
            }
            finally { done.TrySetResult(); }
        }), TaskScheduler.Default);
        Task.Delay(150).ContinueWith(_ => Dispatcher.UIThread.Post(() =>
        {
            if (_initializing && !_closed) { _initializingSlow = true; Rebuild(); }
        }), TaskScheduler.Default);
        return done.Task;
    }

    private void RefreshPermissions()
    {
        try
        {
            if (_store != null) ApplyWindowData(ReadWindowData(_store));
        }
        catch (ErpException) { _perms = new(); _workspacePerms = new(); }
    }

    private Task RefreshPermissionsAsync()
    {
        if (_store == null || _closed) return Task.CompletedTask;
        var store = _store; var company = _company; var generation = ++_permissionGeneration;
        var done = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        _permissionLoading = done.Task;
        Task.Run(() => ReadWindowData(store)).ContinueWith(t => Dispatcher.UIThread.Post(() =>
        {
            try
            {
                if (_closed || company != _company || generation != _permissionGeneration) return;
                if (t.IsFaulted)
                {
                    _perms = new(); _workspacePerms = new();
                    _status = t.Exception!.GetBaseException().Message;
                }
                else ApplyWindowData(t.Result);
                Rebuild();
            }
            finally { done.TrySetResult(); }
        }), TaskScheduler.Default);
        return done.Task;
    }

    public bool Can(string permission) => _perms.Contains(permission);

    private IReadOnlyList<Company> Companies() => _companies;

    public void SetLanguage(Lang lang)
    {
        Loc.Current = lang;
        try { Workspace.SaveLanguage(lang); } catch (Exception) { /* preference only */ }
        Rebuild();
    }

    public void SetCompactDensity(bool compact)
    {
        _compactDensity = compact;
        try { Workspace.SaveCompactDensity(compact); } catch (Exception) { /* preference only */ }
        Rebuild();
    }
    public bool CompactDensity => _compactDensity;

    public void Navigate(Page page) { _page = page; _selectedRef = null; PamInvalidateSelection(); _pamDirty = true; _status = ""; Rebuild(); }
    public void SelectCompany(string code)
    {
        _company = code;
        _selectedRef = null;
        _pamDept = "";
        _pamWorkspaceDept = "";
        _pamSession = 0;
        _pamScanResult = "";
        _pamScanTag = "";
        PamInvalidateReads();
        ApplyPermissions();
        _ = RefreshPermissionsAsync();
        Rebuild();
    }
    public void SetSearch(string term)
    {
        _term = term;
        if (_page is Page.Home or Page.Accounts) _page = Page.Records;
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

    /// <summary>A control the user's roles allow is returned as is; otherwise it is disabled and
    /// returned with the reason underneath, because a disabled control shows no tooltip.</summary>
    private static Control Gate(Button button, bool allowed, string reasonKey)
    {
        button.IsEnabled = allowed;
        if (allowed) return button;
        var reason = Text(Loc.T(reasonKey), 11, "TextSecondary", name: button.Name + "Reason");
        return Stack(Sp(1), button, reason);
    }

    // ---- document tools ------------------------------------------------------------------------
    private async Task<string?> Pick()
    {
        var files = await StorageProvider.OpenFilePickerAsync(new Avalonia.Platform.Storage.FilePickerOpenOptions { AllowMultiple = false });
        return files.Count > 0 ? files[0].TryGetLocalPath() : null;
    }

    public Views.PdfWindow? OpenPdf(string path)
    {
        try { var w = new Views.PdfWindow(path); w.Show(); return w; }
        catch (InvalidOperationException e) { _status = Loc.T("error", e.Message); Rebuild(); return null; }
    }

    public Views.ImageWindow? OpenImage(string path)
    {
        try { var w = new Views.ImageWindow(path); w.Show(); return w; }
        catch (InvalidOperationException e) { _status = Loc.T("error", e.Message); Rebuild(); return null; }
    }

    // ---- layout ----------------------------------------------------------------------------
    public void Rebuild()
    {
        if (_closed) return;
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

        var content = BuildPage();
        Grid.SetColumn(content, 1);
        Grid.SetRow(content, 1);
        root.Children.Add(content);
        Content = root;
    }

    private static Button NavButton(string text, string name, string icon, string brush)
    {
        var glyph = Icon(icon, brush);
        glyph.Name = name + "Icon";
        glyph.HorizontalAlignment = HorizontalAlignment.Center;
        glyph.VerticalAlignment = VerticalAlignment.Center;
        var label = new TextBlock { Text = text, FontSize = TypeSize(14), VerticalAlignment = VerticalAlignment.Center };
        var content = Columns(new[] { new GridLength(Sp(6)), new GridLength(1, GridUnitType.Star) });
        content.Children.Add(glyph);
        Grid.SetColumn(label, 1);
        content.Children.Add(label);
        var button = new Button { Content = content, Name = name };
        AutomationProperties.SetName(button, text);
        button.Classes.Add("nav");
        return button;
    }

    private static void NavKeys(Button button, StackPanel items)
    {
        button.KeyDown += (_, e) =>
        {
            if (e.Key is not (Key.Up or Key.Down)) return;
            var buttons = items.Children.OfType<Button>().Where(b => b.IsEffectivelyVisible && b.IsEnabled).ToList();
            var index = buttons.IndexOf(button);
            if (index < 0 || buttons.Count == 0) return;
            var delta = e.Key == Key.Down ? 1 : -1;
            buttons[(index + delta + buttons.Count) % buttons.Count].Focus(NavigationMethod.Directional);
            e.Handled = true;
        };
    }

    private Control BuildNav()
    {
        var items = new StackPanel { Spacing = Sp(1), Margin = new Thickness(Sp(3), Sp(4)) };
        var mark = new Border { Width = TokenSize("BrandMarkSize"), Height = TokenSize("BrandMarkSize"), CornerRadius = Radius("RadiusSmall"), Child = Text("N", 14, "AccentText", FontWeight.Bold) }
            .Brush(Border.BackgroundProperty, "Accent");
        ((TextBlock)mark.Child!).HorizontalAlignment = HorizontalAlignment.Center;
        ((TextBlock)mark.Child!).VerticalAlignment = VerticalAlignment.Center;
        var name = Text(Loc.T("app"), 18, "ChromeText", FontWeight.SemiBold);
        name.VerticalAlignment = VerticalAlignment.Center;
        var brand = Row(Sp(2), mark, name);
        brand.Margin = new Thickness(Sp(2), 0, 0, Sp(6));
        items.Children.Add(brand);
        foreach (var (page, key, perm, icon, brush) in new[] { (Page.Home, "nav.home", "purchasing.view", "home", "ChromeMuted"),
                                                  (Page.Records, "nav.records", "records.view", "sheet", "Success"),
                                                  (Page.Purchasing, "nav.purchasing", "purchasing.view", "purchasing", "ChromeMuted"),
                                                  (Page.Accounts, "nav.accounts", "accounts.view", "accounts", "ChromeMuted"),
                                                  (Page.Assets, "nav.assets", "pam.view", "assets", "ChromeMuted") })
        {
            if (!Can(perm) && _company.Length > 0) continue; // hidden: no role grants the module
            var b = NavButton(Loc.T(key), "Nav" + page, icon, brush);
            if (page == _page) b.Classes.Add("active");
            b.Click += (_, _) => Navigate(page);
            NavKeys(b, items);
            items.Children.Add(b);
        }
        var tools = Text(Loc.T("nav.tools"), 11, "ChromeMuted", FontWeight.SemiBold);
        tools.Margin = new Thickness(Sp(3), Sp(6), 0, Sp(1));
        items.Children.Add(tools);
        var pdf = NavButton(Loc.T("tools.pdf"), "NavPdf", "pdf", "Danger");
        pdf.Click += async (_, _) => { var f = await Pick(); if (f != null) OpenPdf(f); };
        var image = NavButton(Loc.T("tools.image"), "NavImage", "image", "Info");
        image.Click += async (_, _) => { var f = await Pick(); if (f != null) OpenImage(f); };
        NavKeys(pdf, items);
        NavKeys(image, items);
        items.Children.Add(pdf);
        items.Children.Add(image);
        var userValue = LtrText(_user, 11, "ChromeMuted");
        userValue.Name = "UserLabel";
        var footer = Stack(Sp(1), Text(Loc.T("user.caption"), 11, "ChromeMuted"), userValue);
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
                ItemsSource = companies,
                ItemTemplate = new FuncDataTemplate<Company>((item, _) =>
                {
                    var name = LtrText(item?.Name ?? "");
                    name.TextWrapping = TextWrapping.NoWrap;
                    name.TextTrimming = TextTrimming.CharacterEllipsis;
                    ToolTip.SetTip(name, item?.Name ?? "");
                    var code = LtrText(item?.Code ?? "", 11, "TextSecondary");
                    code.MaxWidth = Sp(24);
                    code.Margin = new Thickness(Sp(2), 0, 0, 0);
                    code.TextWrapping = TextWrapping.NoWrap;
                    code.TextTrimming = TextTrimming.CharacterEllipsis;
                    ToolTip.SetTip(code, item?.Code ?? "");
                    var line = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
                    line.Children.Add(name);
                    Grid.SetColumn(code, 1);
                    line.Children.Add(code);
                    return line;
                }),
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
            Width = 360, VerticalAlignment = VerticalAlignment.Center, IsVisible = companies.Count > 0 && Can("records.view"),
        };
        search.KeyDown += (_, e) => { if (e.Key == Key.Enter) { SetSearch(search.Text ?? ""); e.Handled = true; } };

        var lang = Button(Loc.T("lang.toggle"), "secondary", "LangToggle");
        lang.VerticalAlignment = VerticalAlignment.Center;
        lang.Width = 96;
        lang.HorizontalContentAlignment = HorizontalAlignment.Center;
        lang.Click += (_, _) => SetLanguage(Loc.Current == Lang.En ? Lang.Ar : Lang.En);

        var density = Button(Loc.T(_compactDensity ? "density.compact" : "density.comfortable"), "secondary", "DensityToggle");
        density.VerticalAlignment = VerticalAlignment.Center;
        density.Width = 112;
        density.HorizontalContentAlignment = HorizontalAlignment.Center;
        density.Margin = new Thickness(Sp(2), 0, 0, 0);
        density.Click += (_, _) => SetCompactDensity(!_compactDensity);

        var g = new Grid { Name = "TopBar", Margin = new Thickness(Sp(6), 0) };
        g.ColumnDefinitions.Add(new ColumnDefinition(GridLength.Auto));
        g.ColumnDefinitions.Add(new ColumnDefinition(1, GridUnitType.Star));
        g.ColumnDefinitions.Add(new ColumnDefinition(GridLength.Auto));
        g.ColumnDefinitions.Add(new ColumnDefinition(GridLength.Auto));
        g.ColumnDefinitions.Add(new ColumnDefinition(GridLength.Auto));
        g.Children.Add(switcher);
        Grid.SetColumn(search, 2);
        search.Margin = new Thickness(Sp(4), 0);
        g.Children.Add(search);
        Grid.SetColumn(lang, 3);
        g.Children.Add(lang);
        Grid.SetColumn(density, 4);
        g.Children.Add(density);
        return new Border { Child = g, BorderThickness = Insets("TableDividerThickness") }
            .Brush(Border.BackgroundProperty, "Surface").Brush(Border.BorderBrushProperty, "Border");
    }

    /// <summary>Title, KPI strip and status on top; the page body fills the rest. The records list
    /// scrolls itself (virtualized); every other body sits in a scroll viewer.</summary>
    private Control BuildPage()
    {
        var page = new Grid { Name = "PageBody", Margin = new Thickness(Sp(6)) };
        page.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        page.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        page.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        page.RowDefinitions.Add(new RowDefinition(1, GridUnitType.Star));
        void Put(Control c, int row, double? gap = null) { c.Margin = new Thickness(0, 0, 0, row < 3 ? gap ?? Sp(6) : 0); Grid.SetRow(c, row); page.Children.Add(c); }

        if (_initializing)
        {
            Put(_initializingSlow ? PamSkeleton("WorkspaceSkeleton") : new Border { Height = RowHeight }, 3);
            return page;
        }
        if (_store == null)
        {
            Put(Empty(Loc.T("unavailable"), _status, null, "EmptyState"), 3);
            return page;
        }
        var companies = Companies();
        if (companies.Count == 0 && !_workspacePerms.Contains("workspace.create_company"))
        {
            Put(Empty(Loc.T("noaccess.title"), Loc.T("noaccess.body"), null, "EmptyState"), 3);
            return page;
        }
        var title = Loc.T(_page switch
        {
            Page.Records => "records.title", Page.Purchasing => "purchasing.title",
            Page.Accounts => "accounts.title", Page.Assets => "pam.title", _ => "home.title",
        });
        Put(Text(title, 27, "TextPrimary", FontWeight.SemiBold, "PageTitle"), 0);
        if (_page != Page.Assets) Put(BuildKpis(), 1);
        if (_status.Length > 0)
        {
            if (_page == Page.Assets)
            {
                var diagnostic = LtrText(_status, 14, "Danger");
                diagnostic.Name = "StatusLine";
                var icon = Glyph("danger", "Danger");
                icon.Name = "PamErrorIcon";
                var caption = Row(Sp(1), icon, Text(Loc.T("pam.error.caption"), 14, "Danger", name: "PamErrorCaption"));
                Put(Stack(Sp(1), caption, diagnostic), 2, Sp(4));
            }
            else Put(Text(_status, 14, "Danger", name: "StatusLine"), 2, Sp(4));
        }

        Control body;
        if (companies.Count == 0)
            body = Scroll(_companyFormOpen ? CompanyForm() : EmptyCompany());
        else
            body = _page switch
            {
                Page.Records => RecordsPage(),
                Page.Purchasing => Scroll(PurchasingPage()),
                Page.Accounts => Scroll(AccountsPage()),
                Page.Assets => PamPage(),
                _ => Scroll(HomePage()),
            };
        Put(body, 3);
        return page;
    }

    private static ScrollViewer Scroll(Control c) => new()
    {
        Name = "Content", Content = c, Padding = new Thickness(0, 0, Sp(3), 0), // gutter for the scrollbar
        HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled,
    };

    private Control BuildKpis()
    {
        // Workspace counters from the summary table; a dash when they cannot be read.
        Kpis? k = null;
        if (_company.Length > 0) { try { k = _store!.Kpis(_company); } catch (ErpException) { } }
        var keys = new[] { "kpi.companies", "kpi.contracts", "kpi.orders", "kpi.receipts", "kpi.invoices", "kpi.journal" };
        var grid = new UniformGrid { Columns = keys.Length, Name = "Kpis" };
        for (int i = 0; i < keys.Length; i++)
        {
            var value = k != null ? k.Workspace[i].ToString("N0", CultureInfo.InvariantCulture)
                      : _company.Length == 0 ? "0" : "—";
            var v = Text(value, 27, "TextPrimary", FontWeight.SemiBold, "Kpi" + i);
            var card = Card(Stack(Sp(1), Text(Loc.T(keys[i]), 11, "TextSecondary", FontWeight.SemiBold), v), "KpiCard" + i);
            card.Margin = new Thickness(i == 0 ? 0 : Sp(2), 0, i == keys.Length - 1 ? 0 : Sp(2), 0);
            grid.Children.Add(card);
        }
        return grid;
    }

    private Control EmptyCompany()
    {
        var create = Button(Loc.T("empty.company.action"), "primary", "CreateCompany");
        create.Click += (_, _) => ShowCompanyForm();
        var allowed = _workspacePerms.Contains("workspace.create_company");
        var card = Empty(Loc.T("empty.company.title"), Loc.T("empty.company.body"), null, "EmptyState");
        var stack = (StackPanel)card.Child!;
        var gated = Gate(create, allowed, "reason.nocompany");
        gated.Margin = new Thickness(0, Sp(2), 0, 0);
        gated.HorizontalAlignment = HorizontalAlignment.Left;
        stack.Children.Add(gated);
        return card;
    }

    private Control CompanyForm()
    {
        var code = new TextBox { Name = "CompanyCode", Width = 240, FlowDirection = FlowDirection.LeftToRight };
        var name = new TextBox { Name = "CompanyName", Width = 360 };
        var save = Button(Loc.T("form.save"), "primary", "SaveCompany");
        var cancel = Button(Loc.T("form.cancel"), "secondary");
        save.Click += (_, _) => CreateCompany(code.Text ?? "", name.Text ?? "");
        cancel.Click += (_, _) => { _companyFormOpen = false; Rebuild(); };
        return Card(Stack(Sp(4), Text(Loc.T("empty.company.action"), 22, "TextPrimary", FontWeight.SemiBold),
            Row(Sp(4), Field(Loc.T("form.code"), code), Field(Loc.T("form.name"), name)),
            Row(Sp(2), save, cancel)), "CompanyForm", 24);
    }

    public bool CreateCompany(string code, string name)
    {
        if (!Try(() => _store!.CreateCompany(code.Trim(), name.Trim()))) { Rebuild(); return false; }
        _company = code.Trim();
        _companyFormOpen = false;
        RefreshPermissions();
        Rebuild();
        return true;
    }

    // ---- home: pending work ------------------------------------------------------------------
    private Control HomePage()
    {
        Pending? p = null;
        try { p = _store!.Pending(_company); } catch (ErpException e) { _status = e.Message; }
        var approvals = Stack(Sp(3), Text(Loc.T("home.approval"), 18, "TextPrimary", FontWeight.SemiBold));
        if (p == null || p.Approval.Count == 0)
            approvals.Children.Add(Text(Loc.T("home.approval.empty"), 14, "TextSecondary", name: "ApprovalEmpty"));
        else foreach (var d in p.Approval)
        {
            var line = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), Name = "Pending-" + d.Ref };
            var label = Stack(Sp(1),
                Ltr(Text($"{d.Ref} · {d.Po} · ×{d.Qty}", 14, "TextPrimary", FontWeight.SemiBold)),
                Text(Loc.T("doc." + d.Kind) + " · " + Loc.T("home.by", d.CreatedBy), 11, "TextSecondary"));
            line.Children.Add(label);
            var approve = Button(Loc.T("action.approve"), "primary", "Approve-" + d.Ref);
            var kind = d.Kind; var reference = d.Ref;
            approve.Click += (_, _) => ApproveDocument(kind, reference);
            var own = d.CreatedBy == _user;
            var gated = Gate(approve, Can("purchasing.approve") && !own, own ? "reason.own" : "reason.role");
            if (gated != approve) ((Control)((StackPanel)gated).Children[1]).MaxWidth = 280;
            Grid.SetColumn(gated, 1);
            line.Children.Add(gated);
            approvals.Children.Add(new Border { Child = line, Padding = new Thickness(0, Sp(2)), BorderThickness = Insets("TopDividerThickness") }
                .Brush(Border.BorderBrushProperty, "Border"));
        }
        var uninvoiced = Stack(Sp(3), Text(Loc.T("home.uninvoiced"), 18, "TextPrimary", FontWeight.SemiBold));
        if (p == null || p.Uninvoiced.Count == 0)
            uninvoiced.Children.Add(Text(Loc.T("home.uninvoiced.empty"), 14, "TextSecondary", name: "UninvoicedEmpty"));
        else foreach (var u in p.Uninvoiced)
        {
            var line = Stack(Sp(1), Ltr(Text(u.Po, 14, "TextPrimary", FontWeight.SemiBold)), Text(u.Title, 14, "TextSecondary"),
                Text(Loc.T("home.received", u.Received.ToString(CultureInfo.InvariantCulture), u.Invoiced.ToString(CultureInfo.InvariantCulture)), 11, "TextSecondary"));
            line.Name = "Uninvoiced-" + u.Po;
            uninvoiced.Children.Add(new Border { Child = line, Padding = new Thickness(0, Sp(2)), BorderThickness = Insets("TopDividerThickness") }
                .Brush(Border.BorderBrushProperty, "Border"));
        }
        var g = Columns(new[] { new GridLength(1, GridUnitType.Star), new GridLength(Sp(4)), new GridLength(1, GridUnitType.Star) });
        g.Name = "HomeGrid";
        var left = Card(approvals, "ApprovalCard");
        var right = Card(uninvoiced, "UninvoicedCard");
        left.VerticalAlignment = right.VerticalAlignment = VerticalAlignment.Top;
        Grid.SetColumn(right, 2);
        g.Children.Add(left);
        g.Children.Add(right);
        return g;
    }

    private static TextBlock Ltr(TextBlock t)
    {
        t.FlowDirection = FlowDirection.LeftToRight;
        t.TextAlignment = Loc.Current == Lang.Ar ? TextAlignment.Right : TextAlignment.Left;
        return t;
    }

    public bool ApproveDocument(string kind, string reference)
    {
        var ok = Try(() => _store!.Approve(_company, kind, reference));
        Rebuild();
        return ok;
    }

    // ---- records: keyset pages into a virtualized list -----------------------------------------
    private static readonly GridLength[] RecordWidths =
    {
        new(128), new(168), new(1, GridUnitType.Star), new(96), new(64), new(136),
    };

    /// <summary>Starts a fresh list and loads its first page on a worker thread.</summary>
    public Task ReloadRows()
    {
        var generation = ++_generation;
        _rows.Clear();
        _lastPage = null;
        _loading = null;
        return LoadNext(generation);
    }

    /// <summary>Appends the next page; the store call runs off the UI thread.</summary>
    public Task LoadNext() => LoadNext(_generation);

    private Task LoadNext(int generation)
    {
        if (_store == null || (_lastPage != null && !_lastPage.HasMore)) return Task.CompletedTask;
        // One fetch at a time; the task completes only after its rows are on the UI thread.
        if (_loading is { IsCompleted: false }) return _loading;
        var store = _store; var company = _company; var scope = _scope; var term = _term;
        var afterKind = _lastPage?.NextKind ?? Scope.All; var afterRef = _lastPage?.NextRef ?? "";
        var mode = term.Length == 0 ? SearchMode.List : SearchMode.Text;
        var applied = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        _loading = applied.Task;
        Task.Run(() => store.Page(company, scope, mode, term, afterKind, afterRef, PageSize))
            .ContinueWith(t => Dispatcher.UIThread.Post(() =>
            {
                try
                {
                    if (generation != _generation) return;
                    if (t.IsFaulted) { _status = t.Exception!.InnerException!.Message; return; }
                    _lastPage = t.Result;
                    foreach (var r in t.Result.Rows) _rows.Add(r);
                    UpdateCount();
                }
                finally { applied.TrySetResult(); }
            }), TaskScheduler.Default);
        return _loading;
    }

    private void UpdateCount()
    {
        var empty = Avalonia.VisualTree.VisualExtensions.GetVisualDescendants(this).OfType<TextBlock>().FirstOrDefault(t => t.Name == "NoMatch");
        if (empty != null) empty.IsVisible = _rows.Count == 0;
        var count = Avalonia.VisualTree.VisualExtensions.GetVisualDescendants(this).OfType<TextBlock>().FirstOrDefault(t => t.Name == "RecordCount");
        if (count != null)
            count.Text = Loc.T("records.count", _rows.Count.ToString("N0", CultureInfo.InvariantCulture) + (HasMoreRows ? "+" : ""));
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
        var gatedAdd = Gate(add, Can("records.create"), "reason.role");
        var toolbar = new DockPanel { LastChildFill = false };
        DockPanel.SetDock(chips, Dock.Left);
        DockPanel.SetDock(gatedAdd, Dock.Right);
        toolbar.Children.Add(chips);
        toolbar.Children.Add(gatedAdd);

        var layout = new Grid { Name = "RecordsLayout" };
        layout.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        layout.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        layout.RowDefinitions.Add(new RowDefinition(1, GridUnitType.Star));
        toolbar.Margin = new Thickness(0, 0, 0, Sp(4));
        layout.Children.Add(toolbar);
        if (_contractFormOpen)
        {
            var form = ContractForm();
            form.Margin = new Thickness(0, 0, 0, Sp(4));
            Grid.SetRow(form, 1);
            layout.Children.Add(form);
        }
        var table = RecordsTable();
        var detail = RecordDetail(_rows.FirstOrDefault(r => r.Ref == _selectedRef));
        var md = MasterDetail(table, detail);
        Grid.SetRow(md, 2);
        layout.Children.Add(md);
        var keep = _selectedRef;
        _ = ReloadRows().ContinueWith(_ => Dispatcher.UIThread.Post(() =>
        {
            var r = _rows.FirstOrDefault(x => x.Ref == keep);
            if (r != null) RefreshDetail(r);
        }), TaskScheduler.Default);
        return layout;
    }

    private Control RowView(RecordRow r)
    {
        var row = Columns(RecordWidths);
        row.Height = RowHeight - TokenSize("BorderWidth");
        row.Children.Add(Cell(Loc.T("kind." + (int)r.Kind), 0, brush: "TextSecondary"));
        var reference = Cell(r.Ref, 1, weight: FontWeight.SemiBold);
        reference.FlowDirection = FlowDirection.LeftToRight;
        reference.TextAlignment = Loc.Current == Lang.Ar ? TextAlignment.Right : TextAlignment.Left;
        row.Children.Add(reference);
        row.Children.Add(Cell(r.Details, 2));
        row.Children.Add(Cell(StateName(r.State), 3, brush: "TextSecondary"));
        row.Children.Add(Cell(r.Qty, 4, true));
        row.Children.Add(Cell(r.Amount.Length == 0 ? "" : Money.Format(r.Amount), 5, true));
        return new Border { Child = row, Height = RowHeight, CornerRadius = Radius("RadiusTable"), Name = "Row-" + r.Ref, BorderThickness = Insets("TableDividerThickness") }
            .Brush(Border.BorderBrushProperty, "Border");
    }

    private Control RecordsTable()
    {
        var header = Columns(RecordWidths);
        header.Height = RowHeight - TokenSize("BorderWidth");
        string[] cols = { "col.kind", "col.ref", "col.details", "col.state", "col.qty", "col.amount" };
        for (int i = 0; i < cols.Length; i++)
            header.Children.Add(Cell(Loc.T(cols[i]), i, i >= 4, "TextSecondary", FontWeight.SemiBold, 11));
        var head = new Border { Child = header, Height = RowHeight, CornerRadius = Radius("RadiusTable"), BorderThickness = Insets("TableDividerThickness") }.Brush(Border.BorderBrushProperty, "Border");

        // ListBox uses a VirtualizingStackPanel: only visible rows have controls.
        var list = new ListBox
        {
            Name = "RecordsList", ItemsSource = _rows, Background = Brushes.Transparent, Classes = { "table" },
            ItemTemplate = new FuncDataTemplate<RecordRow>((r, _) => r == null ? new Panel() : RowView(r)),
            SelectionMode = SelectionMode.Single,
        };
        list.SelectionChanged += (_, _) =>
        {
            if (list.SelectedItem is RecordRow r && r.Ref != _selectedRef) { _selectedRef = r.Ref; RefreshDetail(r); }
        };
        list.AddHandler(ScrollViewer.ScrollChangedEvent, (_, _) =>
        {
            var sv = Avalonia.VisualTree.VisualExtensions.GetVisualDescendants(list).OfType<ScrollViewer>().FirstOrDefault();
            if (sv != null && sv.Offset.Y + sv.Viewport.Height >= sv.Extent.Height - 32 * 20) _ = LoadNext();
        });
        var count = Text(Loc.T("records.loading"), 11, "TextSecondary", name: "RecordCount");
        count.Margin = new Thickness(Sp(3), Sp(2));
        var empty = Text(_term.Length > 0 ? Loc.T("records.nomatch") : Loc.T("records.empty.body"), 14, "TextSecondary", name: "NoMatch");
        empty.Margin = new Thickness(Sp(3), Sp(4));
        empty.IsVisible = false;

        var g = new Grid { Name = "RecordsTable" };
        g.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        g.RowDefinitions.Add(new RowDefinition(1, GridUnitType.Star));
        g.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        g.Children.Add(head);
        Grid.SetRow(list, 1);
        Grid.SetRow(empty, 1);
        Grid.SetRow(count, 2);
        g.Children.Add(list);
        g.Children.Add(empty);
        g.Children.Add(count);
        return Card(g, "RecordsCard", 0);
    }

    private void RefreshDetail(RecordRow r)
    {
        var pane = Avalonia.VisualTree.VisualExtensions.GetVisualDescendants(this).OfType<Border>().FirstOrDefault(b => b.Name == "DetailPane");
        if (pane?.Parent is Grid g)
        {
            var next = RecordDetail(r);
            next.Margin = pane.Margin;
            next.VerticalAlignment = VerticalAlignment.Top;
            Grid.SetColumn(next, 1);
            g.Children.Remove(pane);
            g.Children.Add(next);
        }
    }

    private static string StateName(string state) =>
        state is "DRAFT" or "ACTIVE" or "CLOSED" ? Loc.T("state." + state) : state;

    private Control RecordDetail(RecordRow? r)
    {
        var s = Stack(Sp(3), Text(Loc.T("detail.title"), 18, "TextPrimary", FontWeight.SemiBold));
        if (r == null)
            s.Children.Add(Text(Loc.T("detail.none"), 14, "TextSecondary", name: "DetailEmpty"));
        else
        {
            void Pair(string key, string value, bool ltr = false)
            {
                var v = Text(value, 14, "TextPrimary");
                if (ltr) Ltr(v);
                s.Children.Add(Stack(Sp(1), Text(Loc.T(key), 11, "TextSecondary", FontWeight.SemiBold), v));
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
        return Card(Stack(Sp(4), Text(Loc.T("records.new"), 18, "TextPrimary", FontWeight.SemiBold),
            Row(Sp(4), Field(Loc.T("contract.ref"), reference), Field(Loc.T("contract.title"), title), Field(Loc.T("contract.value"), value)),
            Row(Sp(2), save, cancel)), "ContractForm");
    }

    public bool CreateContract(string reference, string title, string sar)
    {
        if (!Money.TryParse(sar, out var halalas)) { _status = Loc.T("error", "INVALID_AMOUNT"); Rebuild(); return false; }
        var ok = Try(() => _store!.CreateContract(_company, reference.Trim(), title.Trim(), halalas));
        if (ok) { _contractFormOpen = false; _selectedRef = reference.Trim(); }
        Rebuild();
        return ok;
    }

    // ---- purchasing ------------------------------------------------------------------------
    private IReadOnlyList<RecordRow> Orders()
    {
        try { return _store!.Page(_company, Scope.Orders, _term.Length == 0 ? SearchMode.List : SearchMode.Text, _term, Scope.All, "", PageSize).Rows; }
        catch (ErpException e) { _status = e.Message; return Array.Empty<RecordRow>(); }
    }

    private Control PurchasingPage()
    {
        var add = Button(Loc.T("purchasing.new"), "primary", "NewOrder");
        add.Click += (_, _) => ShowOrderForm();
        var gated = Gate(add, Can("purchasing.create"), "reason.role");
        var bar = new DockPanel { LastChildFill = false };
        DockPanel.SetDock(gated, Dock.Right);
        bar.Children.Add(gated);
        var stack = Stack(Sp(4), bar);
        if (_orderFormOpen) stack.Children.Add(OrderForm());
        var orders = Orders();
        if (orders.Count == 0 && _term.Length == 0)
        {
            if (!_orderFormOpen)
                stack.Children.Add(Empty(Loc.T("purchasing.empty.title"), Loc.T("purchasing.empty.body"), null, "EmptyState"));
            return stack;
        }
        var selected = _selectedRef ?? orders.FirstOrDefault()?.Ref;
        var master = StaticTable(orders, selected);
        master.VerticalAlignment = VerticalAlignment.Top;
        stack.Children.Add(MasterDetail(master, OrderDetail(selected)));
        return stack;
    }

    private Control StaticTable(IReadOnlyList<RecordRow> rows, string? selected)
    {
        var table = new StackPanel { Name = "RecordsTable" };
        var header = Columns(RecordWidths);
        header.Height = RowHeight - TokenSize("BorderWidth");
        string[] cols = { "col.kind", "col.ref", "col.details", "col.state", "col.qty", "col.amount" };
        for (int i = 0; i < cols.Length; i++)
            header.Children.Add(Cell(Loc.T(cols[i]), i, i >= 4, "TextSecondary", FontWeight.SemiBold, 11));
        table.Children.Add(new Border { Child = header, Height = RowHeight, CornerRadius = Radius("RadiusTable"), BorderThickness = Insets("TableDividerThickness") }.Brush(Border.BorderBrushProperty, "Border"));
        foreach (var r in rows)
        {
            var v = (Border)RowView(r);
            if (r.Ref == selected) v.Brush(Border.BackgroundProperty, "Selection");
            var reference = r.Ref;
            v.PointerPressed += (_, _) => Select(reference);
            table.Children.Add(v);
        }
        return Card(table, "RecordsCard", 0);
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
        return Card(Stack(Sp(3), Text(Loc.T("purchasing.new"), 18, "TextPrimary", FontWeight.SemiBold), fields, Row(Sp(2), save, cancel)), "OrderForm");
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

    public bool SubmitReceipt(string po, string reference, string qty)
    {
        var ok = long.TryParse(qty, NumberStyles.None, CultureInfo.InvariantCulture, out var q)
                 && Try(() => _store!.SubmitReceipt(_company, reference.Trim(), po, Today(), q));
        if (!ok && _status.Length == 0) _status = Loc.T("error", "INVALID_QUANTITY");
        _selectedRef = po;
        Rebuild();
        return ok;
    }

    public bool SubmitInvoice(string po, string reference, string qty, string price)
    {
        var ok = long.TryParse(qty, NumberStyles.None, CultureInfo.InvariantCulture, out var q) && Money.TryParse(price, out var p)
                 && Try(() => _store!.SubmitInvoice(_company, reference.Trim(), po, Today(), q, p));
        if (!ok && _status.Length == 0) _status = Loc.T("error", "INVALID_QUANTITY_OR_PRICE");
        _selectedRef = po;
        Rebuild();
        return ok;
    }

    private Control OrderDetail(string? po)
    {
        var s = Stack(Sp(3));
        OrderStatement? o = null;
        try { o = po == null ? null : _store!.Order(_company, po); } catch (ErpException) { }
        if (o == null)
        {
            s.Children.Add(Text(Loc.T("detail.none"), 14, "TextSecondary", name: "DetailEmpty"));
            return Card(s, "DetailPane");
        }
        s.Children.Add(Ltr(Text(o.PurchaseOrder, 18, "TextPrimary", FontWeight.SemiBold)));
        s.Children.Add(Text(o.Description, 14, "TextSecondary"));
        s.Children.Add(Progress(o));
        s.Children.Add(Text(Loc.T("po.price") + ": " + Money.Format(o.UnitPriceHalalas), 14, "TextSecondary"));

        void Docs(string key, List<OrderDocument> docs, bool priced)
        {
            s.Children.Add(Text(Loc.T(key), 11, "TextSecondary", FontWeight.SemiBold));
            if (docs.Count == 0) s.Children.Add(Text(Loc.T("po.none"), 14, "TextSecondary"));
            foreach (var d in docs)
                s.Children.Add(Ltr(Text(priced ? $"{d.Reference}  ×{d.Quantity}  @ {Money.Format(d.UnitPriceHalalas)}" : $"{d.Reference}  ×{d.Quantity}", 14, "TextPrimary")));
        }
        Docs("po.receipts", o.Receipts, false);
        Docs("po.invoices", o.Invoices, true);

        Pending? pending = null;
        try { pending = _store!.Pending(_company, 500); } catch (ErpException) { }
        var waiting = pending?.Approval.Where(d => d.Po == o.PurchaseOrder).ToList() ?? new();
        if (waiting.Count > 0)
        {
            s.Children.Add(Text(Loc.T("po.pending"), 11, "TextSecondary", FontWeight.SemiBold));
            foreach (var d in waiting)
                s.Children.Add(Ltr(Text($"{d.Ref}  ×{d.Qty}  · {d.CreatedBy}", 14, "TextPrimary")));
        }

        var canCreate = Can("purchasing.create");
        if (o.ToReceive > 0)
        {
            var rref = new TextBox { Name = "ReceiptRef", FlowDirection = FlowDirection.LeftToRight, IsEnabled = canCreate };
            var rqty = new TextBox { Name = "ReceiptQty", Text = o.ToReceive.ToString(CultureInfo.InvariantCulture), FlowDirection = FlowDirection.LeftToRight, IsEnabled = canCreate };
            var go = Button(Loc.T("po.submit.receipt"), "primary", "SaveReceipt");
            go.Click += (_, _) => SubmitReceipt(o.PurchaseOrder, rref.Text ?? "", rqty.Text ?? "");
            s.Children.Add(FormGrid(Loc.T("po.receive"), Gate(go, canCreate, "reason.role"), Field(Loc.T("po.docref"), rref), Field(Loc.T("po.qty"), rqty)));
        }
        if (o.AvailableToInvoice > 0)
        {
            var iref = new TextBox { Name = "InvoiceRef", FlowDirection = FlowDirection.LeftToRight, IsEnabled = canCreate };
            var iqty = new TextBox { Name = "InvoiceQty", Text = o.AvailableToInvoice.ToString(CultureInfo.InvariantCulture), FlowDirection = FlowDirection.LeftToRight, IsEnabled = canCreate };
            var iprice = new TextBox { Name = "InvoicePrice", Text = Money.Format(o.UnitPriceHalalas), FlowDirection = FlowDirection.LeftToRight, IsEnabled = canCreate };
            var go = Button(Loc.T("po.submit.invoice"), "primary", "SaveInvoice");
            go.Click += (_, _) => SubmitInvoice(o.PurchaseOrder, iref.Text ?? "", iqty.Text ?? "", iprice.Text ?? "");
            s.Children.Add(FormGrid(Loc.T("po.invoice"), Gate(go, canCreate, "reason.role"), Field(Loc.T("po.docref"), iref), Field(Loc.T("po.qty"), iqty), Field(Loc.T("po.price"), iprice)));
        }
        return Card(s, "DetailPane");
    }

    /// <summary>A titled two-column field grid with its action, separated from the section above by a rule.</summary>
    private static Control FormGrid(string title, Control action, params Control[] fields)
    {
        var g = Columns(new[] { new GridLength(1, GridUnitType.Star), new GridLength(Sp(3)), new GridLength(1, GridUnitType.Star) });
        for (int i = 0; i < fields.Length; i++)
        {
            if (i % 2 == 0) g.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
            fields[i].Margin = new Thickness(0, 0, 0, Sp(2));
            Grid.SetRow(fields[i], i / 2);
            Grid.SetColumn(fields[i], i % 2 == 0 ? 0 : 2);
            g.Children.Add(fields[i]);
        }
        var rule = new Border { Height = TokenSize("BorderWidth"), Margin = new Thickness(0, Sp(2), 0, Sp(1)) }.Brush(Border.BackgroundProperty, "Border");
        action.HorizontalAlignment = HorizontalAlignment.Left;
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
            var n = Text(value.ToString(CultureInfo.InvariantCulture), 11, "TextPrimary", FontWeight.SemiBold);
            n.FlowDirection = FlowDirection.LeftToRight;
            DockPanel.SetDock(n, Dock.Right);
            label.Children.Add(n);
            label.Children.Add(Text(Loc.T(key), 11, "TextSecondary"));
            var track = new Border { Height = Sp(2), CornerRadius = Radius("RadiusTable") }.Brush(Border.BackgroundProperty, "SurfaceAlt");
            var fill = new Border { Height = Sp(2), CornerRadius = Radius("RadiusTable") }.Brush(Border.BackgroundProperty, "Accent");
            var ratio = o.Ordered == 0 ? 0 : (int)(value * 1000 / o.Ordered);
            var bar = new Grid();
            bar.ColumnDefinitions.Add(new ColumnDefinition(ratio, GridUnitType.Star));
            bar.ColumnDefinitions.Add(new ColumnDefinition(1000 - ratio, GridUnitType.Star));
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
            stack.Children.Add(Empty(Loc.T("accounts.empty.title"), Loc.T("accounts.empty.body"), null, "EmptyState"));
            return stack;
        }
        var widths = new[] { new GridLength(160), new GridLength(1, GridUnitType.Star), new GridLength(110), new GridLength(150), new GridLength(150) };
        var table = new StackPanel { Name = "TrialBalanceTable" };
        var header = Columns(widths);
        header.Height = RowHeight - TokenSize("BorderWidth");
        string[] cols = { "col.code", "col.name", "col.type", "col.debit", "col.credit" };
        for (int i = 0; i < cols.Length; i++)
            header.Children.Add(Cell(Loc.T(cols[i]), i, i >= 3, "TextSecondary", FontWeight.SemiBold, 11));
        table.Children.Add(new Border { Child = header, Height = RowHeight, CornerRadius = Radius("RadiusTable"), BorderThickness = Insets("TableDividerThickness") }.Brush(Border.BorderBrushProperty, "Border"));
        foreach (var a in rows)
        {
            var r = Columns(widths);
            r.Height = RowHeight - TokenSize("BorderWidth");
            var code = Cell(a.Code, 0, weight: FontWeight.SemiBold);
            Ltr(code);
            r.Children.Add(code);
            var name = Loc.Current == Lang.Ar ? a.NameAr : a.NameEn;
            r.Children.Add(Cell(name.Length > 0 ? name : a.Code, 1));
            r.Children.Add(Cell(Loc.T("type." + a.Type), 2, brush: "TextSecondary"));
            r.Children.Add(Cell(a.DebitHalalas == 0 ? "" : Money.Format(a.DebitHalalas), 3, true));
            r.Children.Add(Cell(a.CreditHalalas == 0 ? "" : Money.Format(a.CreditHalalas), 4, true));
            table.Children.Add(new Border { Child = r, Height = RowHeight, CornerRadius = Radius("RadiusTable"), BorderThickness = Insets("TableDividerThickness") }.Brush(Border.BorderBrushProperty, "Border"));
        }
        var total = Columns(widths);
        total.Height = RowHeight;
        total.Children.Add(Cell(Loc.T("accounts.total"), 0, weight: FontWeight.SemiBold));
        total.Children.Add(Cell(Money.Format(tb.DebitHalalas), 3, true, weight: FontWeight.SemiBold));
        total.Children.Add(Cell(Money.Format(tb.CreditHalalas), 4, true, weight: FontWeight.SemiBold));
        table.Children.Add(total);
        stack.Children.Add(Card(table, "TrialBalanceCard", 0));
        return stack;
    }
}
