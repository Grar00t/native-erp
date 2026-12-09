using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Text.RegularExpressions;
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
/// Documents: filters on the left, the keyset-paged list in the middle, and the selected document's
/// sharing, versions, activity and approval on the right. Every list, permission bit and history line
/// comes from the core; the page disables what the core's bits do not allow and says why.
/// Word, Sheet and Slides files open as PDF in the PDF inspector (converted by LibreOffice); the
/// document engine is not embedded in the window, so there is no in-window editor.
/// </summary>
public sealed partial class MainWindow
{
    private DocFilter _docFilter = DocFilter.All;
    private string _docTerm = "";
    private long? _docSelected;
    private string _docTab = "sharing";
    private readonly List<DocRow> _docRows = new();
    private long? _docNext;
    private bool _docDirty = true;
    private bool _docFormOpen;
    private (string Type, string Id)? _docLinkTarget;
    private DocDetail? _docDetail;
    private WopiHost? _docHost;

    /// <summary>The document engine (Collabora Online CODE, scripts/docserver.sh) that "Open in editor" uses:
    /// ERP_ENGINE_URL when it names an address on this computer, else none. Tests set it directly.</summary>
    public Uri? DocEngine { get; set; } = EngineFromEnvironment();
    /// <summary>Opens a URL in the system browser; tests replace it to capture the URL.</summary>
    public Func<Uri, bool> OpenInBrowser { get; set; } = Browser;
    /// <summary>The loopback file host the engine reads and saves through, once "Open in editor" has run.</summary>
    public WopiHost? DocHost => _docHost;

    internal static Uri? EngineFromEnvironment() =>
        Uri.TryCreate(Environment.GetEnvironmentVariable("ERP_ENGINE_URL"), UriKind.Absolute, out var u) && u.IsLoopback ? u : null;

    private static bool Browser(Uri url)
    {
        var psi = OperatingSystem.IsWindows() ? new ProcessStartInfo(url.ToString()) { UseShellExecute = true }
                : new ProcessStartInfo(OperatingSystem.IsMacOS() ? "open" : "xdg-open") { UseShellExecute = false };
        if (!OperatingSystem.IsWindows()) psi.ArgumentList.Add(url.ToString());
        try { using var p = Process.Start(psi); return p != null; }
        catch (Exception e) when (e is System.ComponentModel.Win32Exception or InvalidOperationException) { return false; }
    }

    public IReadOnlyList<DocRow> DocRows => _docRows;
    public bool DocHasMore => _docNext != null;
    public DocDetail? DocCurrent => _docDetail;

    public void DocShowFilter(DocFilter filter) { _docFilter = filter; _docDirty = true; _docSelected = null; _status = ""; Rebuild(); }
    public void DocSearch(string term) { _docTerm = term.Trim(); _docDirty = true; _docSelected = null; _status = ""; Rebuild(); }
    public void DocSelect(long id) { _docSelected = id; _status = ""; Rebuild(); }
    public void DocShowTab(string tab) { _docTab = tab; Rebuild(); }
    public void DocShowCreateForm() { _docFormOpen = true; Rebuild(); }
    public void DocMore() { if (_docNext != null) { DocLoad(true); Rebuild(); } }

    /// <summary>Opens the Documents page on one document (from a record's Documents section).</summary>
    public void DocOpenFromRecord(long id)
    {
        _docFilter = DocFilter.All; _docTerm = ""; _docSelected = id; _docDirty = true; _status = "";
        _page = Page.Documents;
        Rebuild();
    }

    /// <summary>Opens the Documents page with the link form filled in for a record.</summary>
    public void DocLinkFrom(string type, string id)
    {
        _docLinkTarget = (type, id); _docFilter = DocFilter.All; _docTerm = ""; _docDirty = true; _status = "";
        _page = Page.Documents;
        Rebuild();
    }

    private void DocLoad(bool more = false)
    {
        if (!more) { _docRows.Clear(); _docNext = null; }
        try
        {
            var page = _store!.Documents(_company, _docFilter, _docTerm, more ? _docNext ?? 0 : 0, PageSize);
            _docRows.AddRange(page.Rows);
            _docNext = page.Next;
        }
        catch (ErpException e) { _docNext = null; _status = DocError(e.Message); }
        _docDirty = false;
    }

    /// <summary>A refusal goes through Loc.Human; a known core code becomes its sentence.</summary>
    private static string DocError(string code)
    {
        if (code.Contains("DENIED:", StringComparison.Ordinal)) return Loc.T("error", code);
        return Loc.Has("doc.error." + code) ? Loc.T("doc.error." + code) : Loc.T("error", code);
    }

    private bool DocTry(Action write)
    {
        try { write(); _status = ""; _docDirty = true; return true; }
        catch (ErpException e) { _status = DocError(e.Message); return false; }
    }

    // ---- actions ---------------------------------------------------------------------------
    /// <summary>A new Word, Sheet or Slides document from the engine's own empty file.</summary>
    public long? DocCreate(string kind, string title)
    {
        long id = 0;
        var ok = DocTry(() => id = _store!.CreateDocument(_company, title.Trim(), DocKinds.MimeOfKind(kind), DocKinds.Empty(kind)));
        if (ok) { _docFormOpen = false; _docSelected = id; _docFilter = DocFilter.All; _docTerm = ""; }
        Rebuild();
        return ok ? id : null;
    }

    public long? DocAddFile(string path)
    {
        var mime = DocKinds.MimeFor(path);
        byte[]? bytes = null;
        if (mime == null) _status = Loc.T("doc.error.UNSUPPORTED_FILE");
        else
            try { bytes = File.ReadAllBytes(path); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { _status = Loc.T("error", e.Message); }
        long id = 0;
        var title = Path.GetFileNameWithoutExtension(path);
        var ok = bytes != null && DocTry(() => id = _store!.CreateDocument(_company, title.Length > 200 ? title[..200] : title, mime!, bytes));
        if (ok) { _docSelected = id; _docFilter = DocFilter.All; _docTerm = ""; }
        Rebuild();
        return ok ? id : null;
    }

    public bool DocUploadVersion(string path)
    {
        if (_docSelected is not long doc) return false;
        byte[]? bytes = null;
        try { bytes = File.ReadAllBytes(path); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { _status = Loc.T("error", e.Message); }
        var ok = bytes != null && DocTry(() => _store!.AddDocumentVersion(_company, doc, bytes));
        Rebuild();
        return ok;
    }

    /// <summary>Expiry is a date (shares end at 23:59:59 UTC that day) or a full UTC time; empty means none.</summary>
    public bool DocShare(string kind, string principal, string permission, string expires)
    {
        if (_docSelected is not long doc) return false;
        var e = expires.Trim();
        if (e.Length == 10) e += "T23:59:59Z";
        var ok = DocTry(() => _store!.ShareDocument(_company, doc, kind, principal.Trim(), permission, e.Length == 0 ? null : e));
        Rebuild();
        return ok;
    }

    public bool DocLink(string type, string id)
    {
        if (_docSelected is not long doc) return false;
        var ok = DocTry(() => _store!.LinkDocument(_company, doc, type, id.Trim()));
        if (ok) _docLinkTarget = null;
        Rebuild();
        return ok;
    }

    public bool DocApprove()
    {
        if (_docSelected is not long doc || _docDetail == null) return false;
        var version = _docDetail.Document.Version;
        var ok = DocTry(() => _store!.ApproveDocument(_company, doc, version));
        Rebuild();
        return ok;
    }

    /// <summary>A version as a PDF file in a new temporary directory: a stored PDF as is, a Word,
    /// Sheet or Slides file converted by LibreOffice. Version 0 is the current one.</summary>
    public string DocPdf(long doc, long version)
    {
        var mime = _store!.DocumentDetail(_company, doc).Document.Mime;
        var bytes = _store!.ReadDocument(_company, doc, version);
        var dir = Path.Combine(Path.GetTempPath(), "native-erp-doc-" + Guid.NewGuid().ToString("N"));
        if (mime != DocKinds.Pdf) return Converter.ToPdf(bytes, DocKinds.Extension(mime), dir);
        Directory.CreateDirectory(dir);
        var path = Path.Combine(dir, "document.pdf");
        File.WriteAllBytes(path, bytes);
        return path;
    }

    /// <summary>Opens the selected document in the engine, in the system browser: with an edit token when
    /// the user may edit it, else a view token (the core issues both and refuses a user without the
    /// permission). A save in the engine reaches the file host as a new version. Returns the page URL.</summary>
    public async Task<Uri?> DocEdit()
    {
        if (_docSelected is not long doc || _docDetail is not { } d || DocEngine is not { } engine) return null;
        var edit = d.Bits.HasFlag(DocBits.Edit);
        try
        {
            _docHost ??= DocStartHost(engine);
            // Ask the engine for its editor before a browser opens on a page that cannot load.
            await _docHost.ActionUrl(DocKinds.Extension(d.Document.Mime).TrimStart('.'), edit);
            var url = _docHost.Launch(_store!, _company, doc, edit, Loc.Current == Lang.Ar ? "ar" : "en");
            _status = OpenInBrowser(url) ? "" : Loc.T("doc.reason.browser");
            Rebuild();
            return _status.Length == 0 ? url : null;
        }
        catch (ErpException e) { _status = DocError(e.Message); }
        catch (Exception e) when (e is HttpRequestException or TaskCanceledException or InvalidOperationException or System.Xml.XmlException)
        { _status = Loc.T("doc.reason.engine.down", engine); }
        Rebuild();
        return null;
    }

    private WopiHost DocStartHost(Uri engine)
    {
        var host = new WopiHost(_path, engine);
        // The host answers on its own threads; a saved version reloads the list and the detail on the UI thread.
        host.Logged += line =>
        {
            if (line.Contains("/contents 200 version", StringComparison.Ordinal))
                Dispatcher.UIThread.Post(() => { if (_store == null) return; _docDirty = true; Rebuild(); });
        };
        Closed += (_, _) => host.Dispose();
        return host;
    }

    public async Task<Views.PdfWindow?> DocOpenPdf(long version)
    {
        if (_docSelected is not long doc) return null;
        string path;
        try { path = await Task.Run(() => DocPdf(doc, version)); }
        catch (ErpException e) { _status = DocError(e.Message); Rebuild(); return null; }
        catch (Exception e) when (e is InvalidOperationException or IOException or UnauthorizedAccessException) { _status = Loc.T("error", e.Message); Rebuild(); return null; }
        var dir = Path.GetDirectoryName(path)!;
        void Clean() { try { Directory.Delete(dir, true); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { } }
        var window = OpenPdf(path);
        if (window == null) Clean(); else window.Closed += (_, _) => Clean();
        return window;
    }

    // ---- page ------------------------------------------------------------------------------
    private Control DocumentsPage()
    {
        if (_docDirty) DocLoad();
        if (_docSelected == null && _docRows.Count > 0) _docSelected = _docRows[0].Id;
        _docDetail = null;
        if (_docSelected is long selected)
            try { _docDetail = _store!.DocumentDetail(_company, selected); }
            catch (ErpException e) { _docSelected = null; _status = DocError(e.Message); }

        var layout = new Grid { Name = "DocLayout" };
        layout.ColumnDefinitions.Add(new ColumnDefinition(184, GridUnitType.Pixel));
        layout.ColumnDefinitions.Add(new ColumnDefinition(1, GridUnitType.Star));
        layout.ColumnDefinitions.Add(new ColumnDefinition(360, GridUnitType.Pixel));

        var filters = Stack(Sp(1));
        foreach (var f in Enum.GetValues<DocFilter>())
        {
            var b = Button(Loc.T("doc.filter." + f.ToString().ToLowerInvariant()), "chip", "DocFilter-" + f);
            b.HorizontalAlignment = HorizontalAlignment.Stretch;
            b.HorizontalContentAlignment = HorizontalAlignment.Left;
            if (f == _docFilter) b.Classes.Add("active");
            var filter = f;
            b.Click += (_, _) => DocShowFilter(filter);
            filters.Children.Add(b);
        }
        var left = Card(filters, "DocFilters", Sp(2));
        left.VerticalAlignment = VerticalAlignment.Top;
        layout.Children.Add(left);

        var center = new Grid { Name = "DocCenter", Margin = new Thickness(Sp(4), 0) };
        center.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        center.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        center.RowDefinitions.Add(new RowDefinition(1, GridUnitType.Star));
        Grid.SetColumn(center, 1);
        layout.Children.Add(center);

        var canCreate = Can("documents.create");
        // Fixed width: the button labels differ in length between languages, and the AR layout must mirror EN.
        var search = new TextBox { Name = "DocSearch", Text = _docTerm, Watermark = Loc.T("doc.search"), VerticalAlignment = VerticalAlignment.Top, Width = 300 };
        search.KeyDown += (_, e) => { if (e.Key == Key.Enter) { DocSearch(search.Text ?? ""); e.Handled = true; } };
        var add = Button(Loc.T("doc.new"), "primary", "DocNew");
        add.Click += (_, _) => DocShowCreateForm();
        var file = Button(Loc.T("doc.addfile"), "secondary", "DocAddFile");
        file.Click += async (_, _) => { var f = await Pick(); if (f != null) DocAddFile(f); };
        add.IsEnabled = file.IsEnabled = canCreate;
        Control actions = Row(Sp(2), file, add);
        if (!canCreate) actions = Stack(Sp(1), actions, Text(Loc.T("reason.role"), 11, "TextSecondary", name: "DocNewReason"));
        actions.Margin = new Thickness(Sp(3), 0, 0, 0);
        var toolbar = new DockPanel { Name = "DocToolbar", LastChildFill = false, Margin = new Thickness(0, 0, 0, Sp(3)) };
        DockPanel.SetDock(actions, Dock.Right);
        DockPanel.SetDock(search, Dock.Left);
        toolbar.Children.Add(actions);
        toolbar.Children.Add(search);
        center.Children.Add(toolbar);

        var middle = Stack(Sp(3));
        if (_docLinkTarget is { } target)
        {
            var (type, id) = target;
            var cancel = Button(Loc.T("form.cancel"), "secondary", "DocLinkCancel");
            cancel.Click += (_, _) => { _docLinkTarget = null; Rebuild(); };
            middle.Children.Add(Card(Stack(Sp(2), Text(Loc.T("doc.linking", Loc.T("doc.record." + type), id), 14, "TextPrimary", name: "DocLinkTargetText"), cancel), "DocLinkTarget"));
        }
        if (_docFormOpen && canCreate) middle.Children.Add(DocCreateForm());
        if (middle.Children.Count > 0)
        {
            middle.Margin = new Thickness(0, 0, 0, Sp(3));
            Grid.SetRow(middle, 1);
            center.Children.Add(middle);
        }
        var list = _docRows.Count == 0 ? DocEmpty(canCreate) : DocTable();
        list.VerticalAlignment = _docRows.Count == 0 ? VerticalAlignment.Top : VerticalAlignment.Stretch;
        Grid.SetRow(list, 2);
        center.Children.Add(list);

        var pane = new ScrollViewer { Name = "DocPaneScroll", Content = DocPane(), HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled };
        Grid.SetColumn(pane, 2);
        layout.Children.Add(pane);
        return layout;
    }

    private static readonly string[] DocColumns = { "doc.col.title", "doc.col.kind", "doc.col.state", "doc.col.updated", "doc.col.versions" };
    private static readonly GridLength[] DocWidths = { new(1, GridUnitType.Star), new(88), new(120), new(104), new(72) };

    private Control DocRowView(DocRow r)
    {
        var g = Columns(Fit(DocColumns, DocWidths));
        g.Height = RowHeight;
        g.Children.Add(Cell(r.Title, 0, weight: FontWeight.SemiBold));
        g.Children.Add(Cell(Loc.T("doc.kind." + r.Kind), 1, brush: "TextSecondary"));
        g.Children.Add(Cell(Loc.T("doc.state." + r.State), 2, brush: "TextSecondary"));
        g.Children.Add(Ltr(Cell(r.UpdatedAt.Length >= 10 ? r.UpdatedAt[..10] : r.UpdatedAt, 3, brush: "TextSecondary")));
        g.Children.Add(Cell(r.Versions.ToString(CultureInfo.InvariantCulture), 4, true));
        return new Border { Child = g, Name = "Row-doc-" + r.Id, BorderThickness = new Thickness(0, 0, 0, 1) }.Brush(Border.BorderBrushProperty, "Border");
    }

    private Control DocTable()
    {
        var head = new Border { Child = Header(DocColumns, DocWidths, 4), BorderThickness = new Thickness(0, 0, 0, 1) }.Brush(Border.BorderBrushProperty, "Border");
        var list = new ListBox
        {
            Name = "DocList", ItemsSource = _docRows.ToList(), Background = Brushes.Transparent, Classes = { "table" },
            ItemTemplate = new FuncDataTemplate<DocRow>((r, _) => r == null ? new Panel() : DocRowView(r)),
            SelectionMode = SelectionMode.Single,
        };
        list.SelectedItem = _docRows.FirstOrDefault(r => r.Id == _docSelected);
        list.SelectionChanged += (_, _) => { if (list.SelectedItem is DocRow r && r.Id != _docSelected) DocSelect(r.Id); };
        var g = new Grid { Name = "DocTable" };
        g.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        g.RowDefinitions.Add(new RowDefinition(1, GridUnitType.Star));
        g.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        g.Children.Add(head);
        Grid.SetRow(list, 1);
        g.Children.Add(list);
        var count = Text(Loc.T(_docNext == null ? "doc.count" : "doc.count.more", _docRows.Count.ToString("N0", CultureInfo.InvariantCulture)), 11, "TextSecondary", name: "DocCount");
        Control foot = count;
        if (_docNext != null)
        {
            var more = Button(Loc.T("doc.more"), "secondary", "DocMore");
            more.Click += (_, _) => DocMore();
            foot = Row(Sp(3), count, more);
            count.VerticalAlignment = VerticalAlignment.Center;
        }
        foot.Margin = new Thickness(Sp(3), Sp(2));
        Grid.SetRow(foot, 2);
        g.Children.Add(foot);
        return Card(g, "DocListCard", 0);
    }

    private Control DocEmpty(bool canCreate)
    {
        if (_docFilter == DocFilter.All && _docTerm.Length == 0)
        {
            Button? action = null;
            if (canCreate) { action = Button(Loc.T("doc.new"), "primary", "DocEmptyNew"); action.Click += (_, _) => DocShowCreateForm(); }
            return Empty(Loc.T("doc.empty.title"), Loc.T(canCreate ? "doc.empty.body" : "doc.empty.body.view"), action, "EmptyState");
        }
        var text = _docTerm.Length > 0 ? Loc.T("doc.nomatch", _docTerm) : Loc.T("doc.empty." + _docFilter.ToString().ToLowerInvariant());
        return Card(Text(text, 14, "TextSecondary", name: "NoMatch"), "DocListCard");
    }

    private static ComboBox Combo(string name, IEnumerable<string> items) =>
        new() { Name = name, ItemsSource = items.ToList(), SelectedIndex = 0, HorizontalAlignment = HorizontalAlignment.Stretch };
    private static Control Labeled(string label, Control c) => Stack(Sp(1), Text(label, 11, "TextSecondary", FontWeight.SemiBold), c);

    private Control DocCreateForm()
    {
        var kinds = new[] { "word", "sheet", "slides" };
        var title = new TextBox { Name = "DocCreateTitle", Width = 280 };
        var kind = Combo("DocCreateKind", kinds.Select(k => Loc.T("doc.kind." + k)));
        kind.Width = 160;
        var save = Button(Loc.T("doc.create"), "primary", "DocCreate");
        var cancel = Button(Loc.T("form.cancel"), "secondary");
        save.Click += (_, _) => DocCreate(kinds[Math.Max(0, kind.SelectedIndex)], title.Text ?? "");
        cancel.Click += (_, _) => { _docFormOpen = false; Rebuild(); };
        return Card(Stack(Sp(3), Text(Loc.T("doc.new"), 18, "TextPrimary", FontWeight.SemiBold),
            Row(Sp(4), Field(Loc.T("doc.create.title"), title), Labeled(Loc.T("doc.create.kind"), kind)),
            Row(Sp(2), save, cancel)), "DocCreateForm");
    }

    private static string Size(long bytes) => bytes < 1024
        ? Loc.T("doc.bytes", bytes.ToString("N0", CultureInfo.InvariantCulture))
        : Loc.T("doc.kib", ((bytes + 1023) / 1024).ToString("N0", CultureInfo.InvariantCulture));

    private static Control Item(string title, bool ltrTitle, params TextBlock[] lines)
    {
        var t = ltrTitle ? LtrText(title, 14, "TextPrimary", FontWeight.SemiBold) : Text(title, 14, "TextPrimary", FontWeight.SemiBold);
        var s = Stack(Sp(1), t);
        s.Children.AddRange(lines);
        return new Border { Child = s, Padding = new Thickness(0, Sp(2)), BorderThickness = new Thickness(0, 1, 0, 0) }.Brush(Border.BorderBrushProperty, "Border");
    }

    private Control DocPane()
    {
        var s = Stack(Sp(3));
        if (_docDetail is not { } d)
        {
            s.Children.Add(Text(Loc.T("detail.title"), 18, "TextPrimary", FontWeight.SemiBold));
            s.Children.Add(Text(Loc.T(_docRows.Count == 0 ? "doc.detail.empty" : "detail.none"), 14, "TextSecondary", name: "DetailEmpty"));
            return Card(s, "DocPane");
        }
        var doc = d.Document;
        var ordered = d.Versions.OrderBy(v => v.Id).ToList();
        int Number(long id) => ordered.FindIndex(v => v.Id == id) + 1;
        var edit = d.Bits.HasFlag(DocBits.Edit);
        var convert = doc.Kind == "pdf" || Converter.Executable != null;

        s.Children.Add(Text(doc.Title, 18, "TextPrimary", FontWeight.SemiBold, "DocTitle"));
        s.Children.Add(Text($"{Loc.T("doc.kind." + doc.Kind)} · {Loc.T("doc.state." + doc.State)}", 14, "TextSecondary", name: "DocState"));
        s.Children.Add(Pair(Loc.T("doc.version"), Loc.T("doc.version.of", Number(doc.Version), ordered.Count), name: "DocVersion"));
        s.Children.Add(Pair(Loc.T("doc.size"), Size(doc.Size)));
        s.Children.Add(Pair(Loc.T("doc.updated"), $"{doc.UpdatedAt} · {doc.UpdatedBy}", true));
        s.Children.Add(Pair(Loc.T("doc.created"), $"{d.CreatedAt} · {doc.CreatedBy}", true));

        var view = Button(Loc.T(doc.Kind == "pdf" ? "doc.open.pdf" : "doc.view.pdf"), "primary", "DocOpen");
        view.Click += async (_, _) => await DocOpenPdf(0);
        var upload = Button(Loc.T("doc.upload"), "secondary", "DocUpload");
        upload.Click += async (_, _) => { var f = await Pick(); if (f != null) DocUploadVersion(f); };
        s.Children.Add(Gate(view, convert, "reason.converter"));
        var editor = Button(Loc.T("doc.edit"), "secondary", "DocEdit");
        editor.Click += async (_, _) => await DocEdit();
        s.Children.Add(Gate(editor, DocEngine != null, "reason.engine"));
        s.Children.Add(Gate(upload, edit, "reason.role"));

        s.Children.Add(Text(Loc.T("doc.links"), 11, "TextSecondary", FontWeight.SemiBold));
        if (d.Links.Count == 0) s.Children.Add(Text(Loc.T("doc.links.none"), 14, "TextSecondary", name: "DocLinksNone"));
        foreach (var l in d.Links) s.Children.Add(Item(l.Id, true, Text(Loc.T("doc.record." + l.Type), 11, "TextSecondary")));
        var types = new[] { "contract", "po", "receipt", "invoice", "asset" };
        var typeBox = Combo("DocLinkType", types.Select(t => Loc.T("doc.record." + t)));
        typeBox.SelectedIndex = Math.Max(0, Array.IndexOf(types, _docLinkTarget?.Type ?? "contract"));
        var idBox = new TextBox { Name = "DocLinkId", Text = _docLinkTarget?.Id ?? "", FlowDirection = FlowDirection.LeftToRight };
        var link = Button(Loc.T("doc.link"), "secondary", "DocLink");
        link.Click += (_, _) => DocLink(types[Math.Max(0, typeBox.SelectedIndex)], idBox.Text ?? "");
        s.Children.Add(FormGrid(Loc.T("doc.link.title"), Gate(link, edit, "reason.role"), Labeled(Loc.T("doc.link.type"), typeBox), Field(Loc.T("doc.link.id"), idBox)));

        var tabs = new WrapPanel { Name = "DocTabs", Margin = new Thickness(0, Sp(2), 0, 0) };
        foreach (var tab in new[] { "sharing", "versions", "activity", "approval" })
        {
            var chip = Button(Loc.T("doc.tab." + tab), "chip", "DocTab-" + tab);
            chip.Margin = new Thickness(0, 0, Sp(1), Sp(1));
            if (tab == _docTab) chip.Classes.Add("active");
            chip.Click += (_, _) => DocShowTab(tab);
            tabs.Children.Add(chip);
        }
        s.Children.Add(tabs);
        s.Children.Add(_docTab switch
        {
            "versions" => DocVersions(d, ordered, convert),
            "activity" => DocActivity(d),
            "approval" => DocApproval(d, ordered),
            _ => DocSharing(d, edit),
        });
        return Card(s, "DocPane");
    }

    private Control DocSharing(DocDetail d, bool edit)
    {
        var s = Stack(Sp(2));
        s.Name = "DocSharingTab";
        if (d.Shares.Count == 0) s.Children.Add(Text(Loc.T("doc.shares.none"), 14, "TextSecondary", name: "DocSharesNone"));
        foreach (var sh in d.Shares)
        {
            var until = sh.ExpiresAt.Length == 0 ? Loc.T("doc.noexpiry") : Loc.T(sh.Live ? "doc.expires" : "doc.expired", sh.ExpiresAt);
            s.Children.Add(Item(sh.Principal, true, Text($"{Loc.T("doc.principal." + sh.Kind)} · {Loc.T("doc.perm." + sh.Permission)} · {until}", 11, "TextSecondary")));
        }
        var kinds = new[] { "user", "role" };
        var perms = new[] { "view", "comment", "edit", "approve" };
        var kind = Combo("DocShareKind", kinds.Select(k => Loc.T("doc.principal." + k)));
        var who = new TextBox { Name = "DocSharePrincipal", FlowDirection = FlowDirection.LeftToRight };
        var perm = Combo("DocSharePermission", perms.Select(p => Loc.T("doc.perm." + p)));
        var expires = new TextBox { Name = "DocShareExpires", FlowDirection = FlowDirection.LeftToRight, Watermark = "YYYY-MM-DD" };
        var go = Button(Loc.T("doc.share"), "secondary", "DocShare");
        go.Click += (_, _) => DocShare(kinds[Math.Max(0, kind.SelectedIndex)], who.Text ?? "", perms[Math.Max(0, perm.SelectedIndex)], expires.Text ?? "");
        s.Children.Add(FormGrid(Loc.T("doc.share.title"), Gate(go, edit, "reason.role"),
            Labeled(Loc.T("doc.share.kind"), kind), Field(Loc.T("doc.share.principal"), who),
            Labeled(Loc.T("doc.share.permission"), perm), Field(Loc.T("doc.share.expires"), expires)));
        return s;
    }

    private Control DocVersions(DocDetail d, List<DocVersion> ordered, bool convert)
    {
        var s = Stack(Sp(2));
        s.Name = "DocVersionsTab";
        for (int i = ordered.Count - 1; i >= 0; i--)
        {
            var v = ordered[i];
            var n = i + 1;
            var open = Button(Loc.T("doc.version.open"), "secondary", "DocVersionOpen-" + n);
            var id = v.Id;
            open.Click += async (_, _) => await DocOpenPdf(id);
            open.IsEnabled = convert;
            open.Margin = new Thickness(0, Sp(1), 0, 0);
            open.HorizontalAlignment = HorizontalAlignment.Left;
            var head = Loc.T("doc.version.n", n) + (v.Id == d.Document.Version ? " · " + Loc.T("doc.current") : "");
            var sub = $"{Size(v.Size)} · {v.CreatedBy} · {v.CreatedAt}" + (v.ApprovedBy.Length > 0 ? " · " + Loc.T("doc.approved.by", v.ApprovedBy) : "");
            var item = (Border)Item(head, false, LtrText("SHA-256 " + v.Sha256[..16] + "…", 11, "TextSecondary"), Text(sub, 11, "TextSecondary"));
            ((StackPanel)item.Child!).Children.Add(open);
            item.Name = "DocVersion-" + n;
            s.Children.Add(item);
        }
        if (!convert) s.Children.Add(Text(Loc.T("reason.converter"), 11, "TextSecondary", name: "DocVersionOpenReason"));
        return s;
    }

    private static readonly Regex LongHash = new("([0-9a-f]{12})[0-9a-f]{52}", RegexOptions.CultureInvariant);

    private static Control DocActivity(DocDetail d)
    {
        var s = Stack(Sp(2));
        s.Name = "DocActivityTab";
        if (d.Activity.Count == 0) s.Children.Add(Text(Loc.T("pam.none.activity"), 14, "TextSecondary"));
        foreach (var e in d.Activity)
        {
            var name = Loc.Has("doc.event." + e.Action) ? Loc.T("doc.event." + e.Action) : e.Action;
            s.Children.Add(Item(name, false, LtrText(e.Stamp, 11, "TextSecondary"),
                                LtrText(LongHash.Replace(e.Data.Replace(";", "; "), "$1…"), 11, "TextSecondary")));
        }
        return s;
    }

    private Control DocApproval(DocDetail d, List<DocVersion> ordered)
    {
        var s = Stack(Sp(2));
        s.Name = "DocApprovalTab";
        var current = ordered.FirstOrDefault(v => v.Id == d.Document.Version);
        if (current == null) return s;
        var n = ordered.IndexOf(current) + 1;
        if (current.ApprovedBy.Length > 0)
        {
            s.Children.Add(Text(Loc.T("doc.approval.done", n, current.ApprovedBy, current.ApprovedAt), 14, "TextPrimary", name: "DocApprovalState"));
            return s;
        }
        s.Children.Add(Text(Loc.T("doc.approval.waiting", n, current.CreatedBy), 14, "TextPrimary", name: "DocApprovalState"));
        var approve = Button(Loc.T("doc.approve"), "primary", "DocApprove");
        approve.Click += (_, _) => DocApprove();
        var holds = d.Bits.HasFlag(DocBits.Approve);
        var own = current.CreatedBy == _user; // the core refuses this too (maker-checker); shown here as the reason
        s.Children.Add(Gate(approve, holds && !own, holds ? "reason.own.version" : "reason.role"));
        return s;
    }

    /// <summary>The Documents section of a contract, order, receipt or invoice.</summary>
    private Control? RecordDocuments(string type, string id)
    {
        if (!Can("documents.view")) return null;
        IReadOnlyList<DocRow> docs;
        try { docs = _store!.DocumentsFor(_company, type, id); }
        catch (ErpException) { return null; }
        var s = Stack(Sp(2));
        s.Name = "RecordDocuments";
        s.Children.Add(Text(Loc.T("doc.section"), 11, "TextSecondary", FontWeight.SemiBold));
        if (docs.Count == 0) s.Children.Add(Text(Loc.T("doc.section.none"), 14, "TextSecondary", name: "RecordDocumentsNone"));
        foreach (var d in docs)
        {
            var b = new Button
            {
                Name = "RecordDocument-" + d.Id, HorizontalAlignment = HorizontalAlignment.Stretch, HorizontalContentAlignment = HorizontalAlignment.Left,
                Content = Text($"{d.Title} · {Loc.T("doc.kind." + d.Kind)} · {Loc.T("doc.state." + d.State)}", 14, "TextPrimary"),
            };
            b.Classes.Add("secondary");
            var docId = d.Id;
            b.Click += (_, _) => DocOpenFromRecord(docId);
            s.Children.Add(b);
        }
        var link = Button(Loc.T("doc.section.link"), "secondary", "RecordDocumentsLink");
        link.HorizontalAlignment = HorizontalAlignment.Left;
        link.Click += (_, _) => DocLinkFrom(type, id);
        s.Children.Add(link);
        return s;
    }
}
