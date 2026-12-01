using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Globalization;
using System.Linq;
using System.Text.Json;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Controls.Templates;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Threading;
using NativeErp.Ui.Core;
using static NativeErp.Ui.Views.Ui;

namespace NativeErp.Ui;

/// <summary>
/// Property and Asset Management: Department → PAM section → work queue. Lists come from the core in
/// keyset pages on a worker thread into a virtualized list; counts come from the maintained summary
/// table; every action is permission-checked in the core, and a control the user cannot use is shown
/// disabled with the reason. Register identifiers (TAG, SERIAL #, P.O., S/LOC) render as entered in a
/// left-to-right run in both languages.
/// </summary>
public sealed partial class MainWindow
{
    public static readonly (string Section, string[] Queues)[] PamSections =
    {
        ("inventory", new[] { "session", "exceptions" }),
        ("transfers", new[] { "approvals", "transfers", "ready", "batches" }),
        ("acquisition", new[] { "flags", "lookups" }),
        ("disposal", new[] { "disposals" }),
        ("register", new[] { "register" }),
    };

    private string _pamDept = "";
    private string _pamSection = "inventory";
    private string _pamQueue = "exceptions";
    private string _pamTerm = "";
    private bool _pamDirty = true;
    private int _pamGeneration;
    private readonly ObservableCollection<PamRow> _pamRows = new();
    private PamPage? _pamLast;
    private Task? _pamLoading;
    private long? _pamSelected;
    private JsonElement? _pamDetail;
    private long _pamSession;
    private string _pamScanResult = "";
    private string _pamInspectorTab = "details";

    public IReadOnlyList<PamRow> PamRows => _pamRows;
    public Task? PamLoading => _pamLoading;
    public string PamQueue => _pamQueue;
    public long? PamSelected => _pamSelected;
    public long PamSessionId => _pamSession;
    public string PamScanResult => _pamScanResult;

    // ---- navigation ---------------------------------------------------------------------------
    public void PamSelectDepartment(string code) { _pamDept = code; _pamSelected = null; _pamDetail = null; _pamDirty = true; Rebuild(); }
    public void PamSelectSection(string section)
    {
        _pamSection = section;
        _pamQueue = PamSections.First(s => s.Section == section).Queues[0];
        _pamSelected = null; _pamDetail = null; _pamDirty = true;
        Rebuild();
    }
    public void PamSelectQueue(string queue)
    {
        _pamSection = PamSections.First(s => s.Queues.Contains(queue)).Section;
        _pamQueue = queue; _pamSelected = null; _pamDetail = null; _pamDirty = true;
        Rebuild();
    }
    public void PamSearch(string term) { _pamTerm = term.Trim(); _pamDirty = true; Rebuild(); }
    public void PamInspectorTab(string tab) { _pamInspectorTab = tab; Rebuild(); }

    /// <summary>Selects a row; the inspector's data loads on a worker thread.</summary>
    public Task PamSelect(long id)
    {
        _pamSelected = id;
        _pamDetail = null;
        var row = _pamRows.FirstOrDefault(r => r.Id == id);
        if (row == null || !PamHasAsset(row) || _store == null) { Rebuild(); return Task.CompletedTask; }
        var store = _store; var company = _company; var generation = _pamGeneration;
        var direct = _pamQueue == "register" ? id : _pamQueue == "flags" ? row.Long("asset") : 0; var tag = row["tag"];
        var done = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        Task.Run(() =>
        {
            var asset = direct > 0 ? direct : store.PamPage(company, "", "register", tag, 0, 5).Rows.FirstOrDefault(r => r["tag"] == tag)?.Id ?? 0;
            return asset > 0 ? store.PamAsset(company, asset) : (JsonElement?)null;
        }).ContinueWith(t => Dispatcher.UIThread.Post(() =>
        {
            try
            {
                if (generation != _pamGeneration || _pamSelected != id) return;
                if (t.IsFaulted) _status = t.Exception!.InnerException!.Message;
                else _pamDetail = t.Result;
                Rebuild();
            }
            finally { done.TrySetResult(); }
        }), TaskScheduler.Default);
        _pamLoading = done.Task;
        Rebuild();
        return done.Task;
    }

    /// <summary>Whether a queue row stands for a register asset the inspector can show.</summary>
    private bool PamHasAsset(PamRow row) => _pamQueue is "register" or "flags" || (_pamQueue != "batches" && _pamQueue != "lookups" && row["tag"].Length > 0);

    // ---- data ---------------------------------------------------------------------------------
    public Task PamReload()
    {
        var generation = ++_pamGeneration;
        _pamRows.Clear();
        _pamLast = null;
        _pamLoading = null;
        _pamDirty = false;
        return PamLoadNext(generation);
    }
    public Task PamLoadNext() => PamLoadNext(_pamGeneration);
    private Task PamLoadNext(int generation)
    {
        if (_store == null || _pamQueue == "session" || (_pamLast != null && !_pamLast.HasMore)) return Task.CompletedTask;
        if (_pamLoading is { IsCompleted: false }) return _pamLoading;
        var store = _store; var company = _company; var dept = _pamDept; var queue = _pamQueue; var term = _pamTerm;
        var after = _pamLast?.Next ?? 0;
        var applied = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        _pamLoading = applied.Task;
        Task.Run(() => store.PamPage(company, dept, queue, term, after, PageSize)).ContinueWith(t => Dispatcher.UIThread.Post(() =>
        {
            try
            {
                if (generation != _pamGeneration) return;
                if (t.IsFaulted) { _status = t.Exception!.InnerException!.Message; return; }
                _pamLast = t.Result;
                foreach (var r in t.Result.Rows) _pamRows.Add(r);
                PamUpdateCount();
            }
            finally { applied.TrySetResult(); }
        }), TaskScheduler.Default);
        return _pamLoading;
    }
    private void PamUpdateCount()
    {
        var all = Avalonia.VisualTree.VisualExtensions.GetVisualDescendants(this).OfType<TextBlock>().ToList();
        var empty = all.FirstOrDefault(t => t.Name == "PamEmpty");
        if (empty != null) empty.IsVisible = _pamRows.Count == 0;
        var count = all.FirstOrDefault(t => t.Name == "PamCount");
        if (count != null)
            count.Text = Loc.T("records.count", _pamRows.Count.ToString("N0", CultureInfo.InvariantCulture) + (_pamLast?.HasMore == true ? "+" : ""));
    }

    /// <summary>Runs a write; on success the queue and inspector are reloaded.</summary>
    private bool PamWrite(Action<ErpStore> write)
    {
        if (_store == null) return false;
        var ok = Try(() => write(_store));
        if (ok) { _pamDirty = true; _pamDetail = null; _pamSelected = null; }
        Rebuild();
        return ok;
    }

    // ---- actions (public for tests and keyboard use) ------------------------------------------
    public bool PamVerify(long id) => PamWrite(s => s.PamExceptionVerify(_company, id));
    public bool PamCloseException(long id, bool temporary, string reason) => PamWrite(s => s.PamExceptionClose(_company, id, temporary, reason));
    public bool PamConvert(long id, string moveType, string reason, string returnDate) => PamWrite(s => s.PamExceptionConvert(_company, id, moveType, reason, returnDate));
    public bool PamDecide(long id, bool approve, string note) => PamWrite(s => s.PamTransferDecide(_company, id, approve, note));
    public bool PamWithdraw(long id) => PamWrite(s => s.PamTransferWithdraw(_company, id));
    public bool PamRequestTransfer(string tag, string to, string moveType, string reason, string returnDate) => PamWrite(s => s.PamTransferCreate(_company, tag, to, moveType, reason, returnDate));
    public bool PamNewBatch(string method) => PamWrite(s => s.PamBatchCreate(_company, method));
    public bool PamAddToBatch(long batch, long transfer) => PamWrite(s => s.PamBatchAdd(_company, batch, transfer));
    public bool PamLockBatch(long batch) => PamWrite(s => s.PamBatchLock(_company, batch));
    public bool PamRecord(long batch, long transfer, bool posted, string text) => PamWrite(s => s.PamBatchRecord(_company, batch, transfer, posted, posted ? text : "", posted ? "" : text));
    public bool PamResolve(long asset, string rule, string decision, string value) => PamWrite(s => s.PamFlagResolve(_company, asset, rule, decision, value));
    public bool PamTag(long asset, string tag) => PamWrite(s => s.PamAssignTag(_company, asset, tag));
    public bool PamReview(string kind, string raw, string canonical) => PamWrite(s => s.PamLookupReview(_company, kind, raw, canonical));
    public bool PamRequestDisposal(string tag, string reason) => PamWrite(s => s.PamDisposalRequest(_company, tag, reason));
    public bool PamDecideDisposal(long id, bool approve, string note) => PamWrite(s => s.PamDisposalDecide(_company, id, approve, note));
    public bool PamRemove(long id, string oracleRef) => PamWrite(s => s.PamDisposalRemove(_company, id, oracleRef));
    public bool PamOpenSession(string sLoc)
    {
        if (_store == null) return false;
        long id = 0;
        var ok = Try(() => id = _store.PamSessionOpen(_company, sLoc));
        if (ok) { _pamSession = id; _pamScanResult = ""; }
        Rebuild();
        return ok;
    }
    public int PamScanTag(string tag)
    {
        if (_store == null || _pamSession == 0) return 0;
        int r = 0;
        Try(() => r = _store.PamScan(_company, _pamSession, tag.Trim(), "keyboard"));
        _pamScanResult = r == 0 ? "" : Loc.T("pam.scan." + r, tag.Trim());
        Rebuild();
        FocusNamed("ScanInput");
        return r;
    }
    public bool PamCloseSession()
    {
        if (_store == null || _pamSession == 0) return false;
        var ok = Try(() => _store.PamSessionClose(_company, _pamSession));
        if (ok) { _pamSession = 0; _pamScanResult = ""; _pamDirty = true; }
        Rebuild();
        return ok;
    }
    private void FocusNamed(string name) =>
        Avalonia.VisualTree.VisualExtensions.GetVisualDescendants(this).OfType<TextBox>().FirstOrDefault(t => t.Name == name)?.Focus();

    // ---- layout -------------------------------------------------------------------------------
    private IReadOnlyDictionary<string, long> PamCounts()
    {
        try { return _store?.PamSummary(_company, _pamDept) ?? new Dictionary<string, long>(); }
        catch (ErpException) { return new Dictionary<string, long>(); }
    }

    private Control PamKpis()
    {
        var c = PamCounts();
        long Get(string q) => c.TryGetValue(q, out var v) ? v : 0;
        var flags = c.Where(kv => kv.Key.StartsWith("flag.", StringComparison.Ordinal)).Sum(kv => kv.Value);
        var items = new (string Key, long Value)[]
        {
            ("pam.kpi.assets", Get("assets")), ("pam.kpi.exceptions", Get("exceptions")), ("pam.kpi.transfers", Get("transfers")),
            ("pam.kpi.ready", Get("ready")), ("pam.kpi.flags", flags), ("pam.kpi.disposals", Get("disposals")),
        };
        var grid = new UniformGrid { Columns = items.Length, Name = "Kpis" };
        for (int i = 0; i < items.Length; i++)
        {
            var v = Text(items[i].Value.ToString("N0", CultureInfo.InvariantCulture), 27, "TextPrimary", FontWeight.SemiBold, "Kpi" + i);
            var card = Card(Stack(Sp(1), Text(Loc.T(items[i].Key), 11, "TextSecondary", FontWeight.SemiBold), v), "KpiCard" + i);
            card.Margin = new Thickness(i == 0 ? 0 : Sp(2), 0, i == items.Length - 1 ? 0 : Sp(2), 0);
            grid.Children.Add(card);
        }
        return grid;
    }

    private Control PamPage()
    {
        IReadOnlyList<PamDepartment> depts = Array.Empty<PamDepartment>();
        try { depts = _store!.PamDepartments(_company); } catch (ErpException e) { _status = e.Message; }

        var deptCombo = new ComboBox
        {
            Name = "PamDepartment", Width = 240, VerticalAlignment = VerticalAlignment.Center,
            ItemsSource = new[] { Loc.T("pam.dept.all") }.Concat(depts.Select(d => d.Name)).ToList(),
            SelectedIndex = Math.Max(0, depts.ToList().FindIndex(d => d.Code == _pamDept) + 1),
        };
        deptCombo.SelectionChanged += (_, _) =>
        {
            var code = deptCombo.SelectedIndex <= 0 ? "" : depts[deptCombo.SelectedIndex - 1].Code;
            if (code != _pamDept) PamSelectDepartment(code);
        };
        var sections = Row(Sp(2));
        sections.Name = "PamSections";
        foreach (var (section, _) in PamSections)
        {
            var chip = Button(Loc.T("pam.section." + section), "chip", "PamSection-" + section);
            if (section == _pamSection) chip.Classes.Add("active");
            chip.Click += (_, _) => PamSelectSection(section);
            sections.Children.Add(chip);
        }
        var top = new DockPanel { LastChildFill = false, Name = "PamTop" };
        DockPanel.SetDock(deptCombo, Dock.Left);
        sections.Margin = new Thickness(Sp(4), 0, 0, 0);
        sections.VerticalAlignment = VerticalAlignment.Center;
        DockPanel.SetDock(sections, Dock.Left);
        top.Children.Add(deptCombo);
        top.Children.Add(sections);

        var counts = PamCounts();
        var queues = Row(Sp(2));
        queues.Name = "PamQueues";
        foreach (var q in PamSections.First(s => s.Section == _pamSection).Queues)
        {
            var label = Loc.T("pam.queue." + q);
            var key = q switch { "exceptions" => "exceptions", "transfers" => "transfers", "ready" => "ready", "disposals" => "disposals", _ => "" };
            if (key.Length > 0 && counts.TryGetValue(key, out var n)) label += " · " + n.ToString("N0", CultureInfo.InvariantCulture);
            var chip = Button(label, "chip", "PamQueue-" + q);
            if (q == _pamQueue) chip.Classes.Add("active");
            chip.Click += (_, _) => PamSelectQueue(q);
            queues.Children.Add(chip);
        }
        queues.Margin = new Thickness(0, Sp(3), 0, Sp(4));

        var layout = new Grid { Name = "PamLayout" };
        layout.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        layout.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        layout.RowDefinitions.Add(new RowDefinition(1, GridUnitType.Star));
        layout.Children.Add(top);
        Grid.SetRow(queues, 1);
        layout.Children.Add(queues);

        Control body;
        if (depts.Count == 0)
            body = Scroll(Empty(Loc.T("pam.empty.dept.title"), Loc.T("pam.empty.dept.body"), null, "EmptyState"));
        else if (_pamQueue == "session")
            body = Scroll(PamSessionView());
        else
        {
            if (_pamDirty) _ = PamReload();
            body = PamMasterDetail(PamTable(), PamInspector());
        }
        Grid.SetRow(body, 2);
        layout.Children.Add(body);
        return layout;
    }

    private static Control PamMasterDetail(Control master, Control detail)
    {
        var g = new Grid { Name = "MasterDetail" };
        g.ColumnDefinitions.Add(new ColumnDefinition(1, GridUnitType.Star));
        g.ColumnDefinitions.Add(new ColumnDefinition(360, GridUnitType.Pixel));
        var scroll = new ScrollViewer { Content = detail, Name = "InspectorScroll", HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled };
        scroll.Margin = new Thickness(Sp(4), 0, 0, 0);
        Grid.SetColumn(scroll, 1);
        g.Children.Add(master);
        g.Children.Add(scroll);
        return g;
    }

    /// <summary>Columns per queue: (header key, row field, width, identifier rendered LTR).</summary>
    private static (string Key, string Field, GridLength Width, bool Ltr)[] PamColumnsFor(string queue)
    {
        GridLength W(double px) => new(px);
        var star = new GridLength(1, GridUnitType.Star);
        return queue switch
        {
            "exceptions" => new[] { ("pam.col.type", "kind", W(168), false), ("pam.col.tag", "tag", W(116), true), ("pam.col.description", "description", star, false),
                ("pam.col.oracle", "oracle_s_loc", W(116), true), ("pam.col.scanned", "scanned_s_loc", W(124), true), ("pam.col.age", "age_days", W(88), true), ("pam.col.state", "state", W(96), false) },
            "approvals" or "transfers" => new[] { ("pam.col.tag", "tag", W(120), true), ("pam.col.description", "description", star, false), ("pam.col.from", "from_s_loc", W(120), true),
                ("pam.col.to", "to_s_loc", W(120), true), ("pam.col.move", "move_type", W(104), false), ("pam.col.state", "state", W(104), false) },
            "ready" => new[] { ("pam.col.tag", "tag", W(120), true), ("pam.col.description", "description", star, false), ("pam.col.from", "from_s_loc", W(120), true),
                ("pam.col.to", "to_s_loc", W(120), true), ("pam.col.state", "state", W(104), false) },
            "batches" => new[] { ("pam.col.batch", "id", W(72), true), ("pam.col.method", "method", star, false), ("pam.col.lines", "lines", W(72), true),
                ("pam.col.posted", "posted", W(72), true), ("pam.col.failed", "failed", W(72), true), ("pam.col.state", "state", W(112), false) },
            "flags" => new[] { ("pam.col.rule", "rule", W(200), false), ("pam.col.tag", "tag_raw", W(120), true), ("pam.col.description", "description", star, false),
                ("pam.col.entered", "detail", W(160), true) },
            "lookups" => new[] { ("pam.col.kind", "kind", W(150), false), ("pam.col.entered", "raw", star, true), ("pam.col.rows", "rows", W(72), true) },
            "disposals" => new[] { ("pam.col.tag", "tag", W(120), true), ("pam.col.description", "description", star, false), ("pam.col.cost", "cost_raw", W(104), true),
                ("pam.col.reason", "reason", W(160), false), ("pam.col.state", "state", W(104), false) },
            _ => new[] { ("pam.col.tag", "tag", W(120), true), ("pam.col.description", "description", star, false), ("pam.col.serial", "serial_raw", W(120), true),
                ("pam.col.po", "po", W(96), true), ("pam.col.cost", "cost_raw", W(96), true), ("pam.col.sloc", "s_loc", W(120), true) },
        };
    }

    private static string PamValue(PamRow r, string field) => field switch
    {
        "kind" or "state" or "move_type" or "rule" or "method" => Loc.T("pam.v." + r[field]),
        _ => r[field],
    };

    private Control PamRowView(PamRow r, (string Key, string Field, GridLength Width, bool Ltr)[] cols)
    {
        var row = Columns(cols.Select(c => c.Width).ToList());
        row.Height = 32;
        for (int i = 0; i < cols.Length; i++)
        {
            var t = Cell(PamValue(r, cols[i].Field), i, false, i == 0 ? "TextPrimary" : "TextPrimary", i == 0 ? FontWeight.SemiBold : FontWeight.Normal);
            if (cols[i].Ltr)
            {
                t.FlowDirection = FlowDirection.LeftToRight;
                t.TextAlignment = Loc.Current == Lang.Ar ? TextAlignment.Right : TextAlignment.Left;
                t.FontFamily = (FontFamily)Application.Current!.FindResource("MonoFont")!;
            }
            row.Children.Add(t);
        }
        return new Border { Child = row, Name = "PamRow-" + r.Id, BorderThickness = new Thickness(0, 0, 0, 1) }
            .Brush(Border.BorderBrushProperty, "Border");
    }

    private Control PamTable()
    {
        var cols = PamColumnsFor(_pamQueue);
        var header = Columns(cols.Select(c => c.Width).ToList());
        header.Height = 32;
        for (int i = 0; i < cols.Length; i++)
            header.Children.Add(Cell(Loc.T(cols[i].Key), i, false, "TextSecondary", FontWeight.SemiBold, 11));
        var head = new Border { Child = header, BorderThickness = new Thickness(0, 0, 0, 1) }.Brush(Border.BorderBrushProperty, "Border");
        head.Brush(Border.BackgroundProperty, "SurfaceAlt");

        var list = new ListBox
        {
            Name = "PamList", ItemsSource = _pamRows, Background = Brushes.Transparent, Classes = { "table" },
            ItemTemplate = new FuncDataTemplate<PamRow>((r, _) => r == null ? new Panel() : PamRowView(r, cols)),
            SelectionMode = SelectionMode.Single,
        };
        list.SelectedItem = _pamRows.FirstOrDefault(r => r.Id == _pamSelected);
        list.SelectionChanged += (_, _) =>
        {
            if (list.SelectedItem is PamRow r && r.Id != _pamSelected) _ = PamSelect(r.Id);
        };
        list.AddHandler(ScrollViewer.ScrollChangedEvent, (_, _) =>
        {
            var sv = Avalonia.VisualTree.VisualExtensions.GetVisualDescendants(list).OfType<ScrollViewer>().FirstOrDefault();
            if (sv != null && sv.Offset.Y + sv.Viewport.Height >= sv.Extent.Height - 32 * 20) _ = PamLoadNext();
        });

        var search = new TextBox { Name = "PamSearch", Text = _pamTerm, Watermark = Loc.T("pam.search"), Width = 320, FlowDirection = FlowDirection.LeftToRight };
        search.KeyDown += (_, e) => { if (e.Key == Key.Enter) { PamSearch(search.Text ?? ""); e.Handled = true; } };
        var toolbar = new DockPanel { LastChildFill = false, Margin = new Thickness(Sp(3), Sp(3)) };
        toolbar.Children.Add(search);
        if (_pamQueue == "batches")
        {
            var method = new ComboBox { Name = "BatchMethod", Width = 180, ItemsSource = new[] { "WORKBENCH", "MASS", "API" }.Select(m => Loc.T("pam.v." + m)).ToList(), SelectedIndex = 1 };
            var create = Button(Loc.T("pam.batch.new"), "primary", "NewBatch");
            create.Click += (_, _) => PamNewBatch(new[] { "WORKBENCH", "MASS", "API" }[Math.Max(0, method.SelectedIndex)]);
            var gated = Gate(create, Can("pam.post"), "reason.role");
            var pair = Row(Sp(2), method, gated);
            DockPanel.SetDock(pair, Dock.Right);
            toolbar.Children.Add(pair);
        }

        var count = Text(Loc.T("records.loading"), 11, "TextSecondary", name: "PamCount");
        count.Margin = new Thickness(Sp(3), Sp(2));
        var empty = Text(Loc.T(_pamTerm.Length > 0 ? "records.nomatch" : "pam.empty." + _pamQueue), 14, "TextSecondary", name: "PamEmpty");
        empty.Margin = new Thickness(Sp(3), Sp(4));
        empty.IsVisible = _pamLast != null && _pamRows.Count == 0;

        var g = new Grid { Name = "PamTable" };
        g.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        g.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        g.RowDefinitions.Add(new RowDefinition(1, GridUnitType.Star));
        g.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        g.Children.Add(toolbar);
        Grid.SetRow(head, 1);
        g.Children.Add(head);
        Grid.SetRow(list, 2);
        Grid.SetRow(empty, 2);
        Grid.SetRow(count, 3);
        g.Children.Add(list);
        g.Children.Add(empty);
        g.Children.Add(count);
        var card = Card(g, "PamCard", 0);
        if (_pamLast != null) Dispatcher.UIThread.Post(PamUpdateCount);
        return card;
    }

    // ---- inspector ----------------------------------------------------------------------------
    private static string Stamp(string iso) => iso.Length >= 16 ? iso[..10] + " " + iso[11..16] : iso;

    private static TextBlock LtrText(string text, double size = 14, string brush = "TextPrimary", FontWeight weight = FontWeight.Normal)
    {
        var t = Text(text, size, brush, weight);
        t.FlowDirection = FlowDirection.LeftToRight;
        t.TextAlignment = Loc.Current == Lang.Ar ? TextAlignment.Right : TextAlignment.Left;
        return t;
    }
    private static Control Pair(string label, string value, bool ltr = false, string? name = null)
    {
        var v = ltr ? LtrText(value.Length == 0 ? "—" : value) : Text(value.Length == 0 ? "—" : value);
        if (name != null) v.Name = name;
        return Stack(Sp(1), Text(label, 11, "TextSecondary", FontWeight.SemiBold), v);
    }

    private Control PamInspector()
    {
        var s = Stack(Sp(3));
        var row = _pamRows.FirstOrDefault(r => r.Id == _pamSelected);
        if (row == null)
        {
            s.Children.Add(Text(Loc.T("detail.title"), 18, "TextPrimary", FontWeight.SemiBold));
            s.Children.Add(Text(Loc.T("detail.none"), 14, "TextSecondary", name: "DetailEmpty"));
            return Card(s, "Inspector");
        }
        var actions = PamActions(row);
        if (actions != null) s.Children.Add(actions);

        if (_pamDetail is { } d && d.TryGetProperty("asset", out var assets) && assets.GetArrayLength() > 0)
        {
            var a = assets[0];
            string F(string n) => a.TryGetProperty(n, out var v) && v.ValueKind != JsonValueKind.Null ? (v.ValueKind == JsonValueKind.String ? v.GetString()! : v.GetRawText()) : "";
            s.Children.Add(LtrText(F("tag").Length > 0 ? F("tag") : F("tag_raw"), 18, "TextPrimary", FontWeight.SemiBold));
            s.Children.Add(Text(F("description"), 14, "TextSecondary"));
            var tabs = Row(Sp(1));
            tabs.Name = "InspectorTabs";
            foreach (var tab in new[] { "details", "custody", "transfers", "activity" })
            {
                var chip = Button(Loc.T("pam.tab." + tab), "chip", "Tab-" + tab);
                if (tab == _pamInspectorTab) chip.Classes.Add("active");
                chip.Click += (_, _) => PamInspectorTab(tab);
                tabs.Children.Add(chip);
            }
            s.Children.Add(tabs);
            switch (_pamInspectorTab)
            {
                case "custody": s.Children.Add(PamHistory(d, "custody", r => $"{r("from_s_loc")} → {r("to_s_loc")}", r => $"{r("oracle_ref")} · {r("recorded_at")}", "pam.none.custody")); break;
                case "transfers": s.Children.Add(PamHistory(d, "transfers", r => $"{r("from_s_loc")} → {r("to_s_loc")}", r => $"{Loc.T("pam.v." + r("state"))} · {Loc.T("pam.v." + r("move_type"))} · {r("requested_by")}", "pam.none.transfers")); break;
                case "activity": s.Children.Add(PamHistory(d, "activity", r => r("action"), r => r("stamp"), "pam.none.activity")); break;
                default:
                    // Register fields in spreadsheet order; reviewed values beside the as-entered ones.
                    s.Children.Add(Pair("TAG", F("tag").Length > 0 ? F("tag") : F("tag_raw"), true));
                    s.Children.Add(Pair("STOCK NO", F("stock_no"), true));
                    s.Children.Add(Pair("HR", F("hr"), true));
                    s.Children.Add(Pair("SERIAL #", F("serial_raw") + (F("serial_reason").Length > 0 ? " · " + F("serial_reason") : ""), true));
                    s.Children.Add(Pair("MANUFACTURER", F("manufacturer_raw") + (F("manufacturer_reviewed").Length > 0 ? " → " + F("manufacturer_reviewed") : ""), true));
                    s.Children.Add(Pair("CC", F("cc"), true));
                    s.Children.Add(Pair("P.O.", F("po"), true));
                    s.Children.Add(Pair("COST", F("cost_raw") + (F("cost_halalas").Length > 0 ? " · SAR " + Money.Format(F("cost_halalas")) : ""), true));
                    s.Children.Add(Pair("M/LOC", F("m_loc_raw") + (F("m_loc_reviewed").Length > 0 ? " → " + F("m_loc_reviewed") : ""), true));
                    s.Children.Add(Pair("S/LOC", F("s_loc_raw") == F("s_loc") ? F("s_loc") : F("s_loc_raw") + " → " + F("s_loc"), true));
                    s.Children.Add(Pair("DATE RECEIVED", F("date_received_raw") + (F("date_received").Length > 0 ? " · " + F("date_received") : ""), true));
                    s.Children.Add(Pair("DATE", F("date_raw") + (F("date").Length > 0 ? " · " + F("date") : ""), true));
                    s.Children.Add(Pair("CAT", F("cat"), true));
                    s.Children.Add(Pair("MONTH", F("month") + (F("month").Length > 0 ? " · " + Loc.T("pam.undocumented") : ""), true));
                    s.Children.Add(Pair("REMARKS", F("remarks") + (F("remarks").Length > 0 ? " · " + Loc.T("pam.undocumented") : ""), true));
                    s.Children.Add(Pair(Loc.T("pam.source"), $"{F("source_file")} · {F("source_row")}", true));
                    break;
            }
        }
        else if (PamHasAsset(row))
            s.Children.Add(Text(Loc.T("records.loading"), 14, "TextSecondary"));
        return Card(s, "Inspector");
    }

    private static Control PamHistory(JsonElement d, string part, Func<Func<string, string>, string> title, Func<Func<string, string>, string> sub, string emptyKey)
    {
        var s = Stack(Sp(2));
        if (!d.TryGetProperty(part, out var arr) || arr.GetArrayLength() == 0) { s.Children.Add(Text(Loc.T(emptyKey), 14, "TextSecondary")); return s; }
        foreach (var e in arr.EnumerateArray())
        {
            string R(string n) => e.TryGetProperty(n, out var v) && v.ValueKind != JsonValueKind.Null ? (v.ValueKind == JsonValueKind.String ? v.GetString()! : v.GetRawText()) : "";
            s.Children.Add(new Border
            {
                Child = Stack(Sp(1), LtrText(title(R), 14, "TextPrimary", FontWeight.SemiBold), LtrText(sub(R), 11, "TextSecondary")),
                Padding = new Thickness(0, Sp(2)), BorderThickness = new Thickness(0, 1, 0, 0),
            }.Brush(Border.BorderBrushProperty, "Border"));
        }
        return s;
    }

    /// <summary>A text input; identifiers, dates and amounts are typed left to right in both languages.</summary>
    private static TextBox Box(string name, string watermark, bool ltr = true)
    {
        var box = new TextBox { Name = name, Watermark = watermark, HorizontalAlignment = HorizontalAlignment.Stretch };
        if (ltr) box.FlowDirection = FlowDirection.LeftToRight;
        return box;
    }

    /// <summary>The actions for the selected row, each gated with its reason.</summary>
    private Control? PamActions(PamRow r)
    {
        var s = Stack(Sp(2), Text(Loc.T("pam.actions"), 11, "TextSecondary", FontWeight.SemiBold));
        s.Name = "PamActions";
        Control Primary(string key, string name, bool allowed, string reason, Action click)
        {
            var b = Button(Loc.T(key), "primary", name);
            b.HorizontalAlignment = HorizontalAlignment.Stretch;
            b.HorizontalContentAlignment = HorizontalAlignment.Center;
            b.Click += (_, _) => click();
            return Gate(b, allowed, reason);
        }
        Control Secondary(string key, string name, bool allowed, string reason, Action click)
        {
            var b = Button(Loc.T(key), "secondary", name);
            b.HorizontalAlignment = HorizontalAlignment.Stretch;
            b.HorizontalContentAlignment = HorizontalAlignment.Center;
            b.Click += (_, _) => click();
            return Gate(b, allowed, reason);
        }
        var id = r.Id;
        switch (_pamQueue)
        {
            case "exceptions":
            {
                var mine = r["scanned_by"] == _user;
                var state = r["state"];
                // Evidence as separate fields: identifiers never sit inside an Arabic sentence.
                var evidence = Stack(Sp(2), Pair(Loc.T("pam.ev.time"), Stamp(r["scanned_at"]), true, "EvidenceTime"),
                    Pair(Loc.T("pam.ev.scanner"), r["scanned_by"], true, "EvidenceScanner"),
                    Pair(Loc.T("pam.ev.room"), r["scanned_s_loc"].Length > 0 ? r["scanned_s_loc"] : r["oracle_s_loc"], true, "EvidenceRoom"));
                evidence.Name = "Evidence";
                s.Children.Add(evidence);
                s.Children.Add(Primary("pam.verify", "Verify", Can("pam.verify") && !mine && state == "OPEN",
                    !Can("pam.verify") ? "reason.role" : mine ? "pam.reason.second" : "pam.reason.verified", () => PamVerify(id)));
                var reason = Box("ConvertReason", Loc.T("pam.reason"), false);
                var type = new ComboBox { Name = "MoveType", ItemsSource = new[] { Loc.T("pam.v.PERMANENT"), Loc.T("pam.v.TEMPORARY") }, SelectedIndex = 0, HorizontalAlignment = HorizontalAlignment.Stretch };
                var back = Box("ReturnDate", Loc.T("pam.return"));
                var convertible = r["kind"] == "LOCATION_MISMATCH";
                s.Children.Add(type); s.Children.Add(back); s.Children.Add(reason);
                s.Children.Add(Primary("pam.convert", "Convert", Can("pam.request") && convertible && state == "VERIFYING",
                    !Can("pam.request") ? "reason.role" : !convertible ? "pam.reason.notmismatch" : "pam.reason.second",
                    () => PamConvert(id, type.SelectedIndex == 1 ? "TEMPORARY" : "PERMANENT", reason.Text ?? "", back.Text ?? "")));
                s.Children.Add(Secondary("pam.close.temporary", "CloseTemporary", Can("pam.verify"), "reason.role", () => PamCloseException(id, true, reason.Text ?? "")));
                s.Children.Add(Secondary("pam.close.error", "CloseError", Can("pam.verify"), "reason.role", () => PamCloseException(id, false, reason.Text ?? "")));
                break;
            }
            case "approvals":
            case "transfers":
            {
                // Origin and destination approvals side by side.
                var sides = new Grid { ColumnDefinitions = new ColumnDefinitions("*,8,*"), Name = "ApprovalSides" };
                var origin = Stack(Sp(1), Text(Loc.T("pam.side.origin"), 11, "TextSecondary", FontWeight.SemiBold), LtrText(r["origin_custodian"]), Text(Loc.T("pam.v." + r["origin_state"]), 14, "TextPrimary", FontWeight.SemiBold));
                var dest = Stack(Sp(1), Text(Loc.T("pam.side.dest"), 11, "TextSecondary", FontWeight.SemiBold), LtrText(r["dest_custodian"]), Text(Loc.T("pam.v." + r["dest_state"]), 14, "TextPrimary", FontWeight.SemiBold));
                Grid.SetColumn(dest, 2);
                sides.Children.Add(origin);
                sides.Children.Add(dest);
                s.Children.Add(sides);
                s.Children.Add(Text(r["reason"], 14, "TextSecondary"));
                var mine = (r["origin_custodian"] == _user && r["origin_state"] == "PENDING") || (r["dest_custodian"] == _user && r["dest_state"] == "PENDING");
                var own = r["requested_by"] == _user;
                var note = Box("DecisionNote", Loc.T("pam.note"), false);
                s.Children.Add(note);
                var reasonKey = !Can("pam.custody") ? "reason.role" : own ? "pam.reason.own" : "pam.reason.notcustodian";
                s.Children.Add(Primary("action.approve", "ApproveTransfer", Can("pam.custody") && mine && !own && r["state"] == "SUBMITTED", reasonKey, () => PamDecide(id, true, note.Text ?? "")));
                s.Children.Add(Secondary("pam.reject", "RejectTransfer", Can("pam.custody") && mine && !own && r["state"] == "SUBMITTED", reasonKey, () => PamDecide(id, false, note.Text ?? "")));
                if (own) s.Children.Add(Secondary("pam.withdraw", "Withdraw", r["state"] == "SUBMITTED", "pam.reason.decided", () => PamWithdraw(id)));
                break;
            }
            case "ready":
            {
                long draft = 0;
                try { draft = _store!.PamPage(_company, "", "batches", "", 0, 500).Rows.LastOrDefault(b => b["state"] == "DRAFT")?.Id ?? 0; } catch (ErpException) { }
                s.Children.Add(Primary("pam.batch.add", "AddToBatch", Can("pam.post") && draft > 0, Can("pam.post") ? "pam.reason.nobatch" : "reason.role", () => PamAddToBatch(draft, id)));
                break;
            }
            case "batches":
            {
                var lines = Array.Empty<PamRow>() as IReadOnlyList<PamRow>;
                try { lines = _store!.PamBatchLines(_company, id); } catch (ErpException) { }
                s.Children.Add(Primary("pam.batch.lock", "LockBatch", Can("pam.post") && r["state"] == "DRAFT" && lines.Count > 0,
                    !Can("pam.post") ? "reason.role" : r["state"] != "DRAFT" ? "pam.reason.locked" : "pam.reason.empty", () => PamLockBatch(id)));
                foreach (var line in lines)
                {
                    var t = line.Id;
                    s.Children.Add(LtrText($"{line["tag"]} · {line["from_s_loc"]} → {line["to_s_loc"]}", 14, "TextPrimary", FontWeight.SemiBold));
                    s.Children.Add(Text(Loc.T("pam.v." + line["status"]) + (line["oracle_ref"].Length > 0 ? " · " + line["oracle_ref"] : "") + (line["message"].Length > 0 ? " · " + line["message"] : ""), 11, "TextSecondary"));
                    if (line["status"] == "READY" && r["state"] == "LOCKED")
                    {
                        var box = Box("LineText-" + t, Loc.T("pam.oracle.ref"));
                        s.Children.Add(box);
                        s.Children.Add(Row(Sp(2),
                            Primary("pam.posted", "Posted-" + t, Can("pam.post"), "reason.role", () => PamRecord(id, t, true, box.Text ?? "")),
                            Secondary("pam.failed", "Failed-" + t, Can("pam.post"), "reason.role", () => PamRecord(id, t, false, box.Text ?? ""))));
                    }
                }
                break;
            }
            case "flags":
            {
                var rule = r["rule"];
                id = r.Long("asset");
                s.Children.Add(Text(Loc.T("pam.rule." + rule), 14, "TextPrimary", name: "RuleHelp"));
                var value = Box("FlagValue", Loc.T("pam.value." + rule));
                if (rule == "UNTAGGED")
                {
                    s.Children.Add(value);
                    s.Children.Add(Primary("pam.assign", "AssignTag", Can("pam.receive"), "reason.role", () => PamTag(id, value.Text ?? "")));
                }
                else if (rule == "ZERO_COST_BUNDLED")
                {
                    s.Children.Add(value);
                    s.Children.Add(Primary("pam.decide.component", "Component", Can("pam.review"), "reason.role", () => PamResolve(id, rule, "COMPONENT", value.Text ?? "")));
                    s.Children.Add(Secondary("pam.decide.finance", "Finance", Can("pam.review"), "reason.role", () => PamResolve(id, rule, "FINANCE", value.Text ?? "")));
                    s.Children.Add(Secondary("pam.decide.confirmed", "Confirmed", Can("pam.review"), "reason.role", () => PamResolve(id, rule, "CONFIRMED", value.Text ?? "")));
                }
                else
                {
                    var decision = rule switch
                    {
                        "SLOC_FORMAT" => "ACCEPT", "SLOC_UNKNOWN" => "LOCATION_ADDED", "NO_SERIAL_REASON" => "REASON",
                        "COST_UNPARSED" => "AMOUNT", _ => "DATE",
                    };
                    if (rule != "SLOC_UNKNOWN") s.Children.Add(value);
                    s.Children.Add(Primary("pam.resolve", "Resolve", Can("pam.review"), "reason.role", () => PamResolve(id, rule, decision, value.Text ?? "")));
                }
                break;
            }
            case "lookups":
            {
                var canonical = Box("Canonical", Loc.T("pam.canonical"));
                s.Children.Add(LtrText(r["raw"], 14, "TextPrimary", FontWeight.SemiBold));
                s.Children.Add(canonical);
                s.Children.Add(Primary("pam.review", "ReviewLookup", Can("pam.review"), "reason.role", () => PamReview(r["kind"], r["raw"], canonical.Text ?? "")));
                break;
            }
            case "disposals":
            {
                var own = r["requested_by"] == _user;
                var note = Box("DisposalNote", Loc.T("pam.note"), false);
                s.Children.Add(note);
                if (r["state"] == "SUBMITTED")
                {
                    var reasonKey = !Can("pam.dispose_approve") ? "reason.role" : "pam.reason.own";
                    s.Children.Add(Primary("action.approve", "ApproveDisposal", Can("pam.dispose_approve") && !own, reasonKey, () => PamDecideDisposal(id, true, note.Text ?? "")));
                    s.Children.Add(Secondary("pam.reject", "RejectDisposal", Can("pam.dispose_approve") && !own, reasonKey, () => PamDecideDisposal(id, false, note.Text ?? "")));
                }
                else
                {
                    var reference = Box("RetireRef", Loc.T("pam.oracle.ref"));
                    s.Children.Add(reference);
                    s.Children.Add(Primary("pam.remove", "RemoveAsset", Can("pam.dispose_remove"), "reason.role", () => PamRemove(id, reference.Text ?? "")));
                }
                break;
            }
            case "register":
            {
                IReadOnlyList<PamRow> locations = Array.Empty<PamRow>();
                try { locations = _store!.PamLocations(_company); } catch (ErpException) { }
                var to = new ComboBox { Name = "TransferTo", ItemsSource = locations.Select(l => l["s_loc"]).ToList(), HorizontalAlignment = HorizontalAlignment.Stretch, FlowDirection = FlowDirection.LeftToRight };
                var type = new ComboBox { Name = "MoveType", ItemsSource = new[] { Loc.T("pam.v.PERMANENT"), Loc.T("pam.v.TEMPORARY") }, SelectedIndex = 0, HorizontalAlignment = HorizontalAlignment.Stretch };
                var back = Box("ReturnDate", Loc.T("pam.return"));
                var reason = Box("TransferReason", Loc.T("pam.reason"), false);
                s.Children.Add(to); s.Children.Add(type); s.Children.Add(back); s.Children.Add(reason);
                var tag = r["tag"];
                s.Children.Add(Primary("pam.request", "RequestTransfer", Can("pam.request") && tag.Length > 0, tag.Length > 0 ? "reason.role" : "pam.reason.untagged",
                    () => PamRequestTransfer(tag, to.SelectedItem as string ?? "", type.SelectedIndex == 1 ? "TEMPORARY" : "PERMANENT", reason.Text ?? "", back.Text ?? "")));
                s.Children.Add(Secondary("pam.dispose", "RequestDisposal", Can("pam.dispose_request") && tag.Length > 0, tag.Length > 0 ? "reason.role" : "pam.reason.untagged",
                    () => PamRequestDisposal(tag, reason.Text ?? "")));
                break;
            }
            default:
                return null;
        }
        return s;
    }

    // ---- inventory session --------------------------------------------------------------------
    private Control PamSessionView()
    {
        IReadOnlyList<PamRow> locations = Array.Empty<PamRow>();
        try { locations = _store!.PamLocations(_company).Where(l => _pamDept.Length == 0 || l["department"] == _pamDept).ToList(); }
        catch (ErpException e) { _status = e.Message; }

        if (_pamSession == 0)
        {
            var loc = new ComboBox { Name = "SessionLocation", Width = 240, ItemsSource = locations.Select(l => l["s_loc"]).ToList(), SelectedIndex = locations.Count > 0 ? 0 : -1, FlowDirection = FlowDirection.LeftToRight };
            var start = Button(Loc.T("pam.session.start"), "primary", "StartSession");
            start.Click += (_, _) => { if (loc.SelectedItem is string l) PamOpenSession(l); };
            var gated = Gate(start, Can("pam.scan") && locations.Count > 0, locations.Count == 0 ? "pam.reason.nolocation" : "reason.role");
            var card = Empty(Loc.T("pam.session.none.title"), Loc.T("pam.session.none.body"), null, "EmptyState");
            ((StackPanel)card.Child!).Children.Add(Row(Sp(2), loc, gated));
            return card;
        }

        JsonElement view = default;
        try { view = _store!.PamSession(_company, _pamSession); } catch (ErpException e) { _status = e.Message; }
        var sLoc = view.ValueKind == JsonValueKind.Object && view.GetProperty("session").GetArrayLength() > 0 ? view.GetProperty("session")[0].GetProperty("s_loc").GetString()! : "";
        var input = new TextBox { Name = "ScanInput", Width = 320, Watermark = Loc.T("pam.scan.hint"), FlowDirection = FlowDirection.LeftToRight };
        input.KeyDown += (_, e) => { if (e.Key == Key.Enter && (input.Text ?? "").Trim().Length > 0) { PamScanTag(input.Text!); e.Handled = true; } };
        var close = Button(Loc.T("pam.session.close"), "secondary", "CloseSession");
        close.Click += (_, _) => PamCloseSession();
        var header = Stack(Sp(2), Row(Sp(2), Text(Loc.T("pam.session.at"), 18, "TextPrimary", FontWeight.SemiBold), LtrText(sLoc, 18, "TextPrimary", FontWeight.SemiBold)),
            Row(Sp(2), input, close), Text(_pamScanResult, 14, "TextPrimary", name: "ScanResult"));
        Dispatcher.UIThread.Post(() => FocusNamed("ScanInput"));

        var columns = new Grid { ColumnDefinitions = new ColumnDefinitions("*,16,*,16,*"), Name = "SessionColumns" };
        int col = 0;
        foreach (var part in new[] { "found", "unexpected", "missing" })
        {
            var list = Stack(Sp(2));
            var items = view.ValueKind == JsonValueKind.Object ? view.GetProperty(part) : default;
            var n = items.ValueKind == JsonValueKind.Array ? items.GetArrayLength() : 0;
            list.Children.Add(Text(Loc.T("pam.session." + part, n.ToString(CultureInfo.InvariantCulture)), 18, "TextPrimary", FontWeight.SemiBold, "Session-" + part));
            if (n == 0) list.Children.Add(Text(Loc.T("pam.none"), 14, "TextSecondary"));
            else foreach (var e in items.EnumerateArray())
            {
                string R(string k) => e.TryGetProperty(k, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString()! : "";
                list.Children.Add(new Border
                {
                    Child = Stack(Sp(1), LtrText(R("tag"), 14, "TextPrimary", FontWeight.SemiBold), Text(R("description").Length > 0 ? R("description") : Loc.T("pam.notinregister"), 11, "TextSecondary")),
                    Padding = new Thickness(0, Sp(2)), BorderThickness = new Thickness(0, 1, 0, 0),
                }.Brush(Border.BorderBrushProperty, "Border"));
            }
            var card = Card(list, "SessionCard-" + part);
            card.VerticalAlignment = VerticalAlignment.Top;
            Grid.SetColumn(card, col);
            columns.Children.Add(card);
            col += 2;
        }
        return Stack(Sp(4), Card(header, "SessionHeader"), columns);
    }
}
