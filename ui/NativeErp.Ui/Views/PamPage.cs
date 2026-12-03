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
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using NativeErp.Ui.Core;
using static NativeErp.Ui.Views.Ui;
using ShapePath = Avalonia.Controls.Shapes.Path;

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
        ("overview", new[] { "overview" }),
        ("workspace", new[] { "workspace" }),
        ("inventory", new[] { "session", "exceptions" }),
        ("transfers", new[] { "awaiting", "approvals", "transfers", "ready", "batches" }),
        ("acquisition", new[] { "flags", "lookups" }),
        ("disposal", new[] { "disposals" }),
        ("register", new[] { "register" }),
    };

    private string _pamDept = "";
    private string _pamSection = "overview";
    private string _pamQueue = "overview";
    private string _pamTerm = "";
    private bool _pamDirty = true;
    private int _pamGeneration;
    private readonly ObservableCollection<PamRow> _pamRows = new();
    private PamPage? _pamLast;
    private Task? _pamLoading;
    private bool _pamListSlow, _pamListError;
    private long? _pamSelected;
    private JsonElement? _pamDetail;
    private long _pamSession;
    private string _pamScanResult = "";
    private string _pamScanTag = "";
    private JsonElement? _pamSessionView;
    private long _pamSessionViewId;
    private Task? _pamSessionLoading;
    private bool _pamSessionSlow;
    private bool _pamSessionError;
    private int _pamSessionGeneration;
    private sealed record PamActionData(long DraftBatch, IReadOnlyList<PamRow> Lines);
    private PamActionData? _pamActionData;
    private string _pamActionKey = "";
    private Task? _pamActionLoading;
    private bool _pamActionSlow;
    private bool _pamActionError;
    private int _pamActionGeneration;
    private Task? _pamWriteLoading;
    private bool _pamWriteBusy;
    private string _pamInspectorTab = "details";
    private sealed record PamShellData(IReadOnlyList<PamDepartment> Departments, IReadOnlyList<PamRow> Locations,
                                       IReadOnlyList<PamRow> Members, IReadOnlyDictionary<string, long> AllCounts,
                                       IReadOnlyDictionary<string, IReadOnlyDictionary<string, long>> DepartmentCounts);
    private sealed record PamOverviewData(IReadOnlyDictionary<string, long> Counts,
                                           IReadOnlyList<PamRow> AgeBuckets,
                                           IReadOnlyList<PamRow> OldestExceptions, string UpdatedAt);
    private PamOverviewData? _pamOverview;
    private Task? _pamOverviewLoading;
    private (string Company, string Department)? _pamOverviewScope;
    private int _pamOverviewGeneration;
    private bool _pamOverviewSlow, _pamOverviewError;
    private PamShellData? _pamShell;
    private Task? _pamShellLoading;
    private int _pamShellGeneration;
    private bool _pamShellSlow, _pamShellError;
    private string _pamWorkspaceDept = "";
    private string _pamWorkspaceAction = "";

    public IReadOnlyList<PamRow> PamRows => _pamRows;
    public Task? PamLoading => _permissionLoading is { IsCompleted: false } ? _permissionLoading :
        _pamWriteLoading is { IsCompleted: false } ? _pamWriteLoading :
        _pamDocumentsLoading is { IsCompleted: false } ? _pamDocumentsLoading :
        _pamLoading is { IsCompleted: false } ? _pamLoading :
        _pamShellLoading is { IsCompleted: false } ? _pamShellLoading :
        _pamOverviewLoading is { IsCompleted: false } ? _pamOverviewLoading :
        _pamSessionLoading is { IsCompleted: false } ? _pamSessionLoading :
        _pamActionLoading is { IsCompleted: false } ? _pamActionLoading :
        _pamLoading ?? _pamShellLoading ?? _pamOverviewLoading ?? _pamSessionLoading ??
        _pamActionLoading ?? _pamDocumentsLoading ?? _pamWriteLoading ?? _permissionLoading;
    public string PamQueue => _pamQueue;
    public long? PamSelected => _pamSelected;
    public long PamSessionId => _pamSession;
    public string PamScanResult => _pamScanResult;

    // ---- navigation ---------------------------------------------------------------------------
    public void PamSelectDepartment(string code) { _pamDept = code; PamInvalidateSelection(); _pamDirty = true; Rebuild(); }
    public void PamSelectSection(string section)
    {
        _pamSection = section;
        _pamQueue = PamSections.First(s => s.Section == section).Queues[0];
        PamInvalidateSelection(); _pamDirty = true;
        Rebuild();
    }
    public void PamSelectQueue(string queue)
    {
        _pamSection = PamSections.First(s => s.Queues.Contains(queue)).Section;
        _pamQueue = queue; PamInvalidateSelection(); _pamDirty = true;
        Rebuild();
    }
    public void PamSearch(string term) { _pamTerm = term.Trim(); PamInvalidateSelection(); _pamDirty = true; Rebuild(); }
    public void PamInspectorTab(string tab) { _pamInspectorTab = tab; Rebuild(); }
    public void PamWorkspaceSelect(string department) { _pamWorkspaceDept = department; Rebuild(); }
    public void PamWorkspaceAction(string action) { _pamWorkspaceAction = _pamWorkspaceAction == action ? "" : action; Rebuild(); }

    private void PamShellInvalidate()
    {
        _pamShell = null;
        _pamShellLoading = null;
        _pamShellSlow = false;
        _pamShellError = false;
        _pamShellGeneration++;
        PamOverviewInvalidate();
    }

    private void PamOverviewInvalidate()
    {
        _pamOverview = null;
        _pamOverviewLoading = null;
        _pamOverviewScope = null;
        _pamOverviewSlow = _pamOverviewError = false;
        _pamOverviewGeneration++;
    }

    // A department change refreshes all overview values together. An old completion cannot
    // replace the values for a newer department or company selection.
    private Task PamEnsureOverview()
    {
        if (_closed || _store == null) return Task.CompletedTask;
        var scope = (_company, _pamDept);
        if (_pamOverviewScope == scope && _pamOverviewLoading != null) return _pamOverviewLoading;
        var store = _store;
        var company = _company;
        var department = _pamDept;
        var generation = ++_pamOverviewGeneration;
        _pamOverviewScope = scope;
        _pamOverview = null;
        _pamOverviewSlow = _pamOverviewError = false;
        var done = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        _pamOverviewLoading = done.Task;
        Task.Run(() =>
        {
            var summary = store.PamSummaryRows(company, department);
            var counts = summary.ToDictionary(r => r["queue"], r => r.Long("n"));
            var updated = summary.Select(r => r["updated_at"]).Where(v => v.Length > 0)
                                 .OrderBy(v => v, StringComparer.Ordinal).LastOrDefault() ?? "";
            return new PamOverviewData(counts, store.PamExceptionAge(company, department),
                                       store.PamOldestExceptions(company, department, 5), updated);
        }).ContinueWith(t => Dispatcher.UIThread.Post(() =>
        {
            try
            {
                if (_closed || company != _company || generation != _pamOverviewGeneration ||
                    _pamOverviewScope != scope) return;
                _pamOverviewSlow = false;
                if (t.IsFaulted) { _pamOverviewError = true; _status = t.Exception!.GetBaseException().Message; }
                else _pamOverview = t.Result;
                Rebuild();
            }
            finally { done.TrySetResult(); }
        }), TaskScheduler.Default);
        Task.Delay(150).ContinueWith(_ => Dispatcher.UIThread.Post(() =>
        {
            if (!_closed && company == _company && generation == _pamOverviewGeneration &&
                _pamOverviewScope == scope && !done.Task.IsCompleted)
            { _pamOverviewSlow = true; Rebuild(); }
        }), TaskScheduler.Default);
        return done.Task;
    }

    private void PamInvalidateSelection()
    {
        _pamGeneration++;
        _pamSelected = null;
        _pamDetail = null;
        _pamLoading = null;
        _pamListSlow = _pamListError = false;
        _pamActionGeneration++;
        _pamActionKey = "";
        _pamActionData = null;
        _pamActionLoading = null;
        _pamActionSlow = _pamActionError = false;
        PamDocumentsReset();
        PamOverviewInvalidate();
    }

    private void PamInvalidateReads()
    {
        PamInvalidateSelection();
        PamShellInvalidate();
        PamSessionInvalidate();
        _pamDirty = true;
    }

    /// <summary>Departments, locations, members and summary counts load once per company on a worker thread.</summary>
    private Task PamEnsureShell()
    {
        if (_pamShell != null || _pamShellError || _closed) return Task.CompletedTask;
        if (_pamShellLoading is { IsCompleted: false } || _store == null) return _pamShellLoading ?? Task.CompletedTask;
        var generation = _pamShellGeneration;
        var store = _store; var company = _company;
        var done = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        _pamShellLoading = done.Task;
        Task.Run(() =>
        {
            var departments = store.PamDepartments(company);
            var locations = store.PamLocations(company);
            var members = store.PamMembers(company, "");
            var counts = departments.ToDictionary(d => d.Code, d => (IReadOnlyDictionary<string, long>)store.PamSummary(company, d.Code));
            return new PamShellData(departments, locations, members, store.PamSummary(company, ""), counts);
        }).ContinueWith(t => Dispatcher.UIThread.Post(() =>
        {
            try
            {
                if (_closed || generation != _pamShellGeneration || company != _company) return;
                _pamShellSlow = false;
                if (t.IsFaulted) { _pamShellError = true; _status = t.Exception!.GetBaseException().Message; }
                else _pamShell = t.Result;
                Rebuild();
            }
            finally { done.TrySetResult(); }
        }), TaskScheduler.Default);
        Task.Delay(150).ContinueWith(_ => Dispatcher.UIThread.Post(() =>
        {
            if (!_closed && generation == _pamShellGeneration && company == _company && !done.Task.IsCompleted)
            { _pamShellSlow = true; Rebuild(); }
        }), TaskScheduler.Default);
        return done.Task;
    }

    /// <summary>Selects a row; the inspector's data loads on a worker thread.</summary>
    public Task PamSelect(long id)
    {
        if (_closed) return Task.CompletedTask;
        _pamSelected = id;
        _pamDetail = null;
        PamDocumentsReset();
        var row = _pamRows.FirstOrDefault(r => r.Id == id);
        if (row == null || !PamHasAsset(row) || _store == null) { Rebuild(); return Task.CompletedTask; }
        var store = _store; var company = _company; var generation = _pamGeneration; var documentGeneration = _pamDocumentGeneration;
        var direct = _pamQueue == "register" ? id : row.Long("asset"); var tag = row["tag"];
        var done = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        Task.Run(() =>
        {
            var asset = direct > 0 ? direct : store.PamPage(company, "", "register", tag, 0, 5).Rows.FirstOrDefault(r => r["tag"] == tag)?.Id ?? 0;
            return asset > 0 ? new PamInspection(asset, store.PamAsset(company, asset), store.PamDocuments(company, asset)) : null;
        }).ContinueWith(t => Dispatcher.UIThread.Post(() =>
        {
            try
            {
                if (_closed || company != _company || generation != _pamGeneration ||
                    _pamSelected != id || documentGeneration != _pamDocumentGeneration) return;
                if (t.IsFaulted) _status = t.Exception!.InnerException!.Message;
                else if (t.Result is { } result)
                {
                    _pamDetail = result.Detail;
                    _pamDocumentAsset = result.Asset;
                    _pamDocumentsPage = result.Documents;
                    _pamDocuments.AddRange(result.Documents.Rows);
                }
                Rebuild();
            }
            finally { done.TrySetResult(); }
        }), TaskScheduler.Default);
        _pamLoading = done.Task;
        Rebuild();
        return done.Task;
    }

    private void PamSessionInvalidate()
    {
        _pamSessionGeneration++;
        _pamSessionView = null;
        _pamSessionViewId = 0;
        _pamSessionLoading = null;
        _pamSessionSlow = false;
        _pamSessionError = false;
    }

    /// <summary>Session lists load off the UI thread; skeleton rows appear only when the read exceeds 150 ms.</summary>
    private Task PamEnsureSessionView()
    {
        if (_store == null || _pamSession == 0 || _closed || _pamSessionError) return Task.CompletedTask;
        if (_pamSessionViewId == _pamSession && _pamSessionView != null) return Task.CompletedTask;
        if (_pamSessionLoading is { IsCompleted: false } && _pamSessionViewId == _pamSession) return _pamSessionLoading;
        var store = _store; var company = _company; var id = _pamSession;
        var generation = ++_pamSessionGeneration;
        _pamSessionViewId = id;
        var done = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        _pamSessionLoading = done.Task;
        Task.Run(() => store.PamSession(company, id)).ContinueWith(t => Dispatcher.UIThread.Post(() =>
        {
            try
            {
                if (_closed || company != _company || generation != _pamSessionGeneration || _pamSession != id) return;
                _pamSessionSlow = false;
                if (t.IsFaulted) { _pamSessionError = true; _status = t.Exception!.GetBaseException().Message; }
                else _pamSessionView = t.Result;
                Rebuild();
            }
            finally { done.TrySetResult(); }
        }), TaskScheduler.Default);
        Task.Delay(150).ContinueWith(_ => Dispatcher.UIThread.Post(() =>
        {
            if (!_closed && company == _company && generation == _pamSessionGeneration && !done.Task.IsCompleted && _pamSession == id)
            { _pamSessionSlow = true; Rebuild(); }
        }), TaskScheduler.Default);
        return done.Task;
    }

    /// <summary>Draft-batch and batch-line reads used by inspector actions load off the UI thread.</summary>
    private Task PamEnsureActionData(long batch)
    {
        if (_closed || _store == null || _pamQueue is not "ready" and not "batches") return Task.CompletedTask;
        var key = _company + ":" + _pamDept + ":" + _pamQueue + ":" + batch;
        if (_pamActionKey == key && _pamActionData != null) return Task.CompletedTask;
        if (_pamActionKey == key && _pamActionError) return Task.CompletedTask;
        if (_pamActionKey == key && _pamActionLoading is { IsCompleted: false }) return _pamActionLoading;
        var store = _store; var company = _company; var department = _pamDept; var queue = _pamQueue;
        var generation = ++_pamActionGeneration;
        _pamActionKey = key; _pamActionData = null; _pamActionSlow = _pamActionError = false;
        var done = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        _pamActionLoading = done.Task;
        Task.Run(() =>
        {
            long draft = 0;
            IReadOnlyList<PamRow> lines = Array.Empty<PamRow>();
            if (queue == "ready")
                draft = store.PamDraftBatch(company, department)?.Id ?? 0;
            else
                lines = store.PamBatchLines(company, batch);
            return new PamActionData(draft, lines);
        }).ContinueWith(t => Dispatcher.UIThread.Post(() =>
        {
            try
            {
                if (_closed || company != _company || queue != _pamQueue || generation != _pamActionGeneration || _pamActionKey != key) return;
                _pamActionSlow = false;
                if (t.IsFaulted) { _pamActionError = true; _status = t.Exception!.GetBaseException().Message; }
                else _pamActionData = t.Result;
                Rebuild();
            }
            finally { done.TrySetResult(); }
        }), TaskScheduler.Default);
        Task.Delay(150).ContinueWith(_ => Dispatcher.UIThread.Post(() =>
        {
            if (!_closed && generation == _pamActionGeneration && !done.Task.IsCompleted && _pamActionKey == key)
            { _pamActionSlow = true; Rebuild(); }
        }), TaskScheduler.Default);
        return done.Task;
    }

    private Control PamActionLoading()
    {
        if (_pamActionError) return Text(Loc.T("pam.load.failed"), 14, "Danger");
        if (!_pamActionSlow) return new Border { Height = RowHeight };
        return new Border { Height = RowHeight, CornerRadius = Radius("RadiusTable"), Name = "ActionSkeleton" }.Brush(Border.BackgroundProperty, "Track");
    }

    private Control PamSkeleton(string name)
    {
        var s = Stack(Sp(2));
        s.Name = name;
        for (var i = 0; i < 3; i++)
            s.Children.Add(new Border { Height = RowHeight, CornerRadius = Radius("RadiusTable") }.Brush(Border.BackgroundProperty, "Track"));
        return Card(s, name + "Card");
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
        _pamListSlow = _pamListError = false;
        _pamDirty = false;
        return PamLoadNext(generation);
    }
    public Task PamLoadNext() => PamLoadNext(_pamGeneration);
    private Task PamLoadNext(int generation)
    {
        if (_closed || _store == null || _pamListError || _pamQueue is "session" or "overview" or "workspace" || (_pamLast != null && !_pamLast.HasMore)) return Task.CompletedTask;
        if (_pamLoading is { IsCompleted: false }) return _pamLoading;
        var store = _store; var company = _company; var dept = _pamDept; var queue = _pamQueue; var term = _pamTerm;
        var after = _pamLast?.Next ?? 0;
        var applied = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        _pamLoading = applied.Task;
        new Services.PamStoreService(store).ReadPageAsync(company, dept, queue, term, after, PageSize).ContinueWith(t => Dispatcher.UIThread.Post(() =>
        {
            try
            {
                if (_closed || company != _company || queue != _pamQueue || generation != _pamGeneration) return;
                var hadSkeleton = _pamListSlow;
                _pamListSlow = false;
                if (t.IsFaulted) { _pamListError = true; _status = t.Exception!.GetBaseException().Message; Rebuild(); return; }
                _pamLast = t.Result;
                foreach (var r in t.Result.Rows) _pamRows.Add(r);
                PamUpdateCount();
                if (hadSkeleton) Rebuild();
            }
            finally { applied.TrySetResult(); }
        }), TaskScheduler.Default);
        Task.Delay(150).ContinueWith(_ => Dispatcher.UIThread.Post(() =>
        {
            if (!_closed && generation == _pamGeneration && !applied.Task.IsCompleted && _pamRows.Count == 0)
            { _pamListSlow = true; Rebuild(); }
        }), TaskScheduler.Default);
        return _pamLoading;
    }
    private void PamUpdateCount()
    {
        var all = Avalonia.VisualTree.VisualExtensions.GetVisualDescendants(this).OfType<TextBlock>().ToList();
        var empty = all.FirstOrDefault(t => t.Name == "PamEmpty");
        if (empty != null) empty.IsVisible = !_pamListError && _pamLast != null && _pamRows.Count == 0;
        var count = all.FirstOrDefault(t => t.Name == "PamCount");
        if (count != null)
            count.Text = _pamListError ? Loc.T("pam.load.failed") : Loc.T("records.count", _pamRows.Count.ToString("N0", CultureInfo.InvariantCulture) + (_pamLast?.HasMore == true ? "+" : ""));
    }

    /// <summary>Captures company and handle before dispatch, then publishes only to the same live workspace.</summary>
    private Task<T> PamRun<T>(Func<ErpStore, string, T> write, Action<T> apply, T failure)
    {
        if (_closed || _store == null || _pamWriteBusy) return Task.FromResult(failure);
        var store = _store; var company = _company;
        _pamWriteBusy = true;
        var done = new TaskCompletionSource<T>(TaskCreationOptions.RunContinuationsAsynchronously);
        _pamWriteLoading = done.Task;
        Task.Run(() => write(store, company)).ContinueWith(t => Dispatcher.UIThread.Post(() =>
        {
            var result = t.IsCompletedSuccessfully ? t.Result : failure;
            try
            {
                _pamWriteBusy = false;
                if (t.IsFaulted) _ = t.Exception;
                if (_closed) return;
                if (company != _company) { Rebuild(); return; }
                if (t.IsFaulted) _status = t.Exception!.GetBaseException().Message;
                else { _status = ""; apply(result); }
                Rebuild();
            }
            finally { done.TrySetResult(result); }
        }), TaskScheduler.Default);
        Rebuild();
        return done.Task;
    }

    private Task<bool> PamWrite(Action<ErpStore, string> write) => PamRun((s, company) =>
    {
        write(s, company);
        return true;
    }, _ => { PamInvalidateSelection(); PamShellInvalidate(); _pamDirty = true; }, false);

    // ---- actions (public for tests and keyboard use) ------------------------------------------
    public Task<bool> PamAddMember(string department, string user, string role) => PamWrite((s, c) => s.PamMemberAdd(c, department, user, role));
    public Task<bool> PamAddLocation(string sLoc, string mLoc, string department, string custodian) => PamWrite((s, c) => s.PamLocationAdd(c, sLoc, mLoc, department, custodian));
    public Task<bool> PamVerify(long id) => PamWrite((s, c) => s.PamExceptionVerify(c, id));
    public Task<bool> PamCloseException(long id, bool temporary, string reason) => PamWrite((s, c) => s.PamExceptionClose(c, id, temporary, reason));
    public Task<bool> PamConvert(long id, string moveType, string reason, string returnDate) => PamWrite((s, c) => s.PamExceptionConvert(c, id, moveType, reason, returnDate));
    public Task<bool> PamDecide(long id, bool approve, string note) => PamWrite((s, c) => s.PamTransferDecide(c, id, approve, note));
    public Task<bool> PamWithdraw(long id) => PamWrite((s, c) => s.PamTransferWithdraw(c, id));
    public Task<bool> PamRequestTransfer(string tag, string to, string moveType, string reason, string returnDate) => PamWrite((s, c) => s.PamTransferCreate(c, tag, to, moveType, reason, returnDate));
    public Task<bool> PamNewBatch(string method) => PamWrite((s, c) => s.PamBatchCreate(c, method));
    public Task<bool> PamAddToBatch(long batch, long transfer) => PamWrite((s, c) => s.PamBatchAdd(c, batch, transfer));
    public Task<bool> PamLockBatch(long batch) => PamWrite((s, c) => s.PamBatchLock(c, batch));
    public Task<bool> PamRecord(long batch, long transfer, bool posted, string text) => PamWrite((s, c) => s.PamBatchRecord(c, batch, transfer, posted, posted ? text : "", posted ? "" : text));
    public Task<bool> PamResolve(long asset, string rule, string decision, string value) => PamWrite((s, c) => s.PamFlagResolve(c, asset, rule, decision, value));
    public Task<bool> PamTag(long asset, string tag) => PamWrite((s, c) => s.PamAssignTag(c, asset, tag));
    public Task<bool> PamReview(string kind, string raw, string canonical) => PamWrite((s, c) => s.PamLookupReview(c, kind, raw, canonical));
    public Task<bool> PamRequestDisposal(string tag, string reason) => PamWrite((s, c) => s.PamDisposalRequest(c, tag, reason));
    public Task<bool> PamDecideDisposal(long id, bool approve, string note) => PamWrite((s, c) => s.PamDisposalDecide(c, id, approve, note));
    public Task<bool> PamRemove(long id, string oracleRef) => PamWrite((s, c) => s.PamDisposalRemove(c, id, oracleRef));

    private async Task PamPickDocument(long asset, ComboBox kind)
    {
        var files = await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions { AllowMultiple = false, Title = Loc.T("pam.document.add") });
        var source = files.FirstOrDefault()?.TryGetLocalPath();
        if (source != null) await PamAttachDocument(asset, kind.SelectedIndex == 1 ? "DISPOSAL" : "TRANSFER", source);
    }

    public async Task<bool> PamOpenSession(string sLoc) => await PamRun((s, c) => s.PamSessionOpen(c, sLoc), id =>
    {
        _pamSession = id; _pamScanResult = _pamScanTag = ""; PamSessionInvalidate();
    }, 0L) > 0;

    public Task<int> PamScanTag(string tag)
    {
        var session = _pamSession;
        if (session == 0) return Task.FromResult(0);
        var value = tag.Trim();
        return PamRun((s, c) => s.PamScan(c, session, value, "keyboard"), result =>
        {
            PamSessionInvalidate();
            _pamScanResult = Loc.T("pam.scan.label." + result);
            _pamScanTag = value;
            Dispatcher.UIThread.Post(() => { if (!_closed) FocusNamed("ScanInput"); });
        }, 0);
    }

    public Task<bool> PamCloseSession()
    {
        var session = _pamSession;
        if (session == 0) return Task.FromResult(false);
        return PamRun((s, c) => { s.PamSessionClose(c, session); return true; }, _ =>
        {
            _pamSession = 0; _pamScanResult = _pamScanTag = ""; _pamDirty = true;
            PamSessionInvalidate(); PamShellInvalidate();
        }, false);
    }
    private void FocusNamed(string name) =>
        Avalonia.VisualTree.VisualExtensions.GetVisualDescendants(this).OfType<TextBox>().FirstOrDefault(t => t.Name == name)?.Focus();

    // ---- layout -------------------------------------------------------------------------------
    private IReadOnlyDictionary<string, long> PamCounts()
    {
        if (_pamShell == null) return new Dictionary<string, long>();
        if (_pamDept.Length == 0) return _pamShell.AllCounts;
        return _pamShell.DepartmentCounts.TryGetValue(_pamDept, out var counts) ? counts : new Dictionary<string, long>();
    }

    private Control PamKpis()
    {
        if (_pamShell == null) return _pamShellSlow ? PamSkeleton("PamKpiSkeleton") : new Border { Height = RowHeight };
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
        _ = PamEnsureShell();
        IReadOnlyList<PamDepartment> depts = _pamShell?.Departments ?? Array.Empty<PamDepartment>();

        var deptCombo = new ComboBox
        {
            Name = "PamDepartment", Width = 240, VerticalAlignment = VerticalAlignment.Center,
            ItemsSource = new[] { Loc.T("pam.dept.all") }.Concat(depts.Select(d => d.Name)).ToList(),
            ItemTemplate = PamRecordItems(Loc.T("pam.dept.all")),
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
            var key = q switch { "exceptions" => "exceptions", "transfers" or "awaiting" => "transfers", "ready" => "ready", "disposals" => "disposals", _ => "" };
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
        if (_pamQueue is not "workspace" and not "session" and not "overview")
        {
            if (_pamDirty) _ = PamReload();
            body = PamMasterDetail(PamTable(), PamInspector());
        }
        else if (_pamShell == null)
            body = _pamShellError ? Card(Text(Loc.T("pam.load.failed"), 14, "Danger")) :
                _pamShellSlow ? PamSkeleton("PamShellSkeleton") : Card(new Border { Height = RowHeight }, "PamLoadingCard");
        else if (depts.Count == 0)
            body = Scroll(Empty(Loc.T("pam.empty.dept.title"), Loc.T("pam.empty.dept.body"), null, "EmptyState"));
        else if (_pamQueue == "overview")
            body = Scroll(PamOverview());
        else if (_pamQueue == "workspace")
            body = Scroll(PamWorkspace());
        else
            body = Scroll(PamSessionView());
        Grid.SetRow(body, 2);
        layout.Children.Add(body);
        return layout;
    }

    // ---- overview -------------------------------------------------------------------------------
    private Control PamOverview()
    {
        _ = PamEnsureOverview();
        if (_pamOverview == null)
            return _pamOverviewError ? Card(Text(Loc.T("pam.load.failed"), 14, "Danger"), "OverviewError") :
                _pamOverviewSlow ? PamSkeleton("OverviewSkeleton") :
                Card(new Border { Height = RowHeight }, "OverviewLoading");
        var overview = _pamOverview;
        var counts = overview.Counts;
        long Get(string q) => counts.TryGetValue(q, out var v) ? v : 0;
        var flags = counts.Where(kv => kv.Key.StartsWith("flag.", StringComparison.Ordinal)).Sum(kv => kv.Value);
        var items = new (string Key, long Value, string Queue)[]
        {
            ("pam.kpi.assets", Get("assets"), "register"), ("pam.kpi.exceptions", Get("exceptions"), "exceptions"),
            ("pam.kpi.transfers", Get("transfers"), "awaiting"), ("pam.kpi.ready", Get("ready"), "ready"),
            ("pam.kpi.flags", flags, "flags"), ("pam.kpi.disposals", Get("disposals"), "disposals"),
        };
        var root = Stack(Sp(4));
        root.Name = "PamOverview";
        var cards = new UniformGrid { Columns = items.Length, Name = "OverviewCards" };
        for (int i = 0; i < items.Length; i++)
        {
            var item = items[i];
            var body = Stack(Sp(1), Text(Loc.T(item.Key), 11, "TextSecondary", FontWeight.SemiBold),
                Text(item.Value.ToString("N0", CultureInfo.InvariantCulture), 27, "TextPrimary", FontWeight.SemiBold, "OverviewValue-" + item.Queue));
            var card = new Button
            {
                Name = "OverviewCard-" + item.Queue, Content = body, Margin = new Thickness(Sp(1), 0),
                HorizontalAlignment = HorizontalAlignment.Stretch, HorizontalContentAlignment = HorizontalAlignment.Left,
            };
            card.Classes.Add("overviewcard");
            card.Click += (_, _) => PamSelectQueue(item.Queue);
            cards.Children.Add(card);
        }
        root.Children.Add(cards);
        var asOf = Row(Sp(1), Text(Loc.T("pam.overview.asof"), 11, "TextSecondary"), LtrText(overview.UpdatedAt, 11, "TextSecondary"));
        asOf.Name = "OverviewUpdated";
        root.Children.Add(asOf);

        var lower = new Grid { Name = "OverviewLower" };
        lower.ColumnDefinitions.Add(new ColumnDefinition(1, GridUnitType.Star));
        lower.ColumnDefinitions.Add(new ColumnDefinition(Sp(4), GridUnitType.Pixel));
        lower.ColumnDefinitions.Add(new ColumnDefinition(1, GridUnitType.Star));

        var chart = Stack(Sp(2), Text(Loc.T("pam.overview.age"), 14, "TextPrimary", FontWeight.SemiBold));
        var byBucket = overview.AgeBuckets.ToDictionary(r => r["bucket"], r => r.Long("n"));
        var names = new[] { "0-7", "8-30", ">30" };
        var max = names.Select(n => byBucket.TryGetValue(n, out var v) ? v : 0).Max();
        var scale = Math.Max(1, max);
        foreach (var name in names)
        {
            var n = byBucket.TryGetValue(name, out var v) ? v : 0;
            var row = new Grid();
            row.ColumnDefinitions.Add(new ColumnDefinition(Sp(12), GridUnitType.Pixel));
            row.ColumnDefinitions.Add(new ColumnDefinition(1, GridUnitType.Star));
            row.ColumnDefinitions.Add(new ColumnDefinition(Sp(10), GridUnitType.Pixel));
            var label = LtrText(name, 11, "TextSecondary");
            label.VerticalAlignment = VerticalAlignment.Center;
            var lane = new Border { Height = Sp(3), CornerRadius = Radius("RadiusTable"), Name = "OverviewAgeLane-" + name }.Brush(Border.BackgroundProperty, "Track");
            var proportions = new Grid();
            proportions.ColumnDefinitions.Add(new ColumnDefinition(n, GridUnitType.Star));
            proportions.ColumnDefinitions.Add(new ColumnDefinition(scale - n, GridUnitType.Star));
            var bar = new Border { Name = "OverviewAgeBar-" + name }.Brush(Border.BackgroundProperty, "Accent");
            proportions.Children.Add(bar);
            lane.Child = proportions;
            lane.VerticalAlignment = VerticalAlignment.Center;
            Grid.SetColumn(lane, 1);
            var value = LtrText(n.ToString("N0", CultureInfo.InvariantCulture), 11, "TextPrimary", FontWeight.SemiBold);
            value.Name = "OverviewAgeValue-" + name;
            value.VerticalAlignment = VerticalAlignment.Center;
            value.HorizontalAlignment = Loc.Current == Lang.Ar ? HorizontalAlignment.Left : HorizontalAlignment.Right;
            Grid.SetColumn(value, 2);
            row.Children.Add(label); row.Children.Add(lane); row.Children.Add(value);
            chart.Children.Add(row);
        }
        var axis = new Grid { Name = "OverviewAgeAxis" };
        axis.ColumnDefinitions.Add(new ColumnDefinition(Sp(12), GridUnitType.Pixel));
        axis.ColumnDefinitions.Add(new ColumnDefinition(1, GridUnitType.Star));
        axis.ColumnDefinitions.Add(new ColumnDefinition(Sp(10), GridUnitType.Pixel));
        var ticks = new Grid();
        var zero = LtrText("0", 11, "TextSecondary");
        zero.Name = "OverviewAgeAxisZero";
        zero.HorizontalAlignment = HorizontalAlignment.Left;
        var maximum = LtrText(max.ToString("N0", CultureInfo.InvariantCulture), 11, "TextSecondary");
        maximum.Name = "OverviewAgeAxisMaximum";
        maximum.HorizontalAlignment = HorizontalAlignment.Right;
        ticks.Children.Add(zero);
        ticks.Children.Add(maximum);
        Grid.SetColumn(ticks, 1);
        axis.Children.Add(ticks);
        chart.Children.Add(axis);
        var chartCard = Card(chart, "OverviewAgeChart");
        lower.Children.Add(chartCard);

        var oldest = Stack(Sp(2), Text(Loc.T("pam.overview.oldest"), 14, "TextPrimary", FontWeight.SemiBold));
        if (overview.OldestExceptions.Count == 0)
            oldest.Children.Add(Text(Loc.T("pam.overview.empty"), 14, "TextSecondary"));
        foreach (var e in overview.OldestExceptions)
        {
            var row = new Grid();
            row.ColumnDefinitions.Add(new ColumnDefinition(Sp(27), GridUnitType.Pixel));
            row.ColumnDefinitions.Add(new ColumnDefinition(1, GridUnitType.Star));
            row.ColumnDefinitions.Add(new ColumnDefinition(Sp(14), GridUnitType.Pixel));
            var tag = LtrText(e["tag"], 14, "TextPrimary", FontWeight.SemiBold);
            var desc = Text(e["description"], 14, "TextSecondary");
            Grid.SetColumn(desc, 1);
            var age = LtrText(e["age_days"], 14, "TextPrimary", FontWeight.SemiBold);
            age.HorizontalAlignment = Loc.Current == Lang.Ar ? HorizontalAlignment.Left : HorizontalAlignment.Right;
            Grid.SetColumn(age, 2);
            row.Children.Add(tag); row.Children.Add(desc); row.Children.Add(age);
            oldest.Children.Add(new Border
            {
                Name = "OverviewOldestRow-" + e.Id, Child = row,
                Padding = new Thickness(0, Sp(2)), BorderThickness = Insets("TopDividerThickness"),
            }.Brush(Border.BorderBrushProperty, "Border"));
        }
        oldest.Children.Add(Text(Loc.T("pam.overview.agecol"), 11, "TextSecondary"));
        var oldestCard = Card(oldest, "OverviewOldest");
        Grid.SetColumn(oldestCard, 2);
        lower.Children.Add(oldestCard);
        root.Children.Add(lower);
        return root;
    }

    // ---- department workspace ------------------------------------------------------------------
    private long PamOpenCount(IReadOnlyDictionary<string, long> counts)
    {
        long Get(string key) => counts.TryGetValue(key, out var n) ? n : 0;
        var flags = counts.Where(kv => kv.Key.StartsWith("flag.", StringComparison.Ordinal)).Sum(kv => kv.Value);
        return Get("exceptions") + Get("transfers") + Get("ready") + Get("disposals") + flags;
    }

    private Control PamWorkspace()
    {
        var shell = _pamShell!;
        var departments = shell.Departments;
        var selected = departments.Any(d => d.Code == _pamWorkspaceDept) ? _pamWorkspaceDept : departments[0].Code;
        var mono = (FontFamily)Application.Current!.FindResource("MonoFont")!;

        var left = Stack(Sp(2));
        left.Name = "WorkspaceDepartments";
        foreach (var dept in departments)
        {
            shell.DepartmentCounts.TryGetValue(dept.Code, out var counts);
            var open = PamOpenCount(counts ?? new Dictionary<string, long>());
            var caption = LtrText(dept.Name, 14, "TextPrimary", dept.Code == selected ? FontWeight.SemiBold : FontWeight.Normal);
            caption.VerticalAlignment = VerticalAlignment.Center;
            var number = Text(open.ToString("N0", CultureInfo.InvariantCulture), 11, "TextPrimary", FontWeight.SemiBold, "WorkspaceCount-" + dept.Code);
            number.HorizontalAlignment = HorizontalAlignment.Center;
            number.VerticalAlignment = VerticalAlignment.Center;
            var badge = new Border
            {
                Child = number, MinWidth = Sp(8), Height = Sp(6), CornerRadius = Radius("RadiusSmall"),
                Padding = new Thickness(Sp(2), 0), VerticalAlignment = VerticalAlignment.Center,
            }.Brush(Border.BackgroundProperty, "SurfaceAlt").Brush(Border.BorderBrushProperty, "Border");
            badge.BorderThickness = Insets("HairlineThickness");
            var line = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
            line.Children.Add(caption);
            Grid.SetColumn(badge, 1);
            line.Children.Add(badge);
            var pick = new Button { Content = line, Name = "WorkspaceDept-" + dept.Code, HorizontalAlignment = HorizontalAlignment.Stretch, HorizontalContentAlignment = HorizontalAlignment.Stretch };
            pick.Classes.Add("secondary");
            var code = dept.Code;
            pick.Click += (_, _) => PamWorkspaceSelect(code);
            left.Children.Add(pick);
        }

        var right = Stack(Sp(4));
        right.Name = "WorkspaceDetail";
        var title = LtrText(departments.First(d => d.Code == selected).Name, 22, "TextPrimary", FontWeight.SemiBold);
        title.Name = "WorkspaceTitle";
        right.Children.Add(title);

        var addMember = Button(Loc.T("pam.workspace.addmember"), "primary", "AddMemberMenu");
        addMember.Click += (_, _) => PamWorkspaceAction("member");
        var addLocation = Button(Loc.T("pam.workspace.addlocation"), "secondary", "AddLocationMenu");
        addLocation.Click += (_, _) => PamWorkspaceAction("location");
        right.Children.Add(Row(Sp(2), Gate(addMember, Can("pam.admin"), "reason.role"), Gate(addLocation, Can("pam.admin"), "reason.role")));

        if (_pamWorkspaceAction == "member")
        {
            var user = Box("MemberUser", Loc.T("pam.workspace.user"));
            var roles = new[] { "custodian", "inventory", "pam_admin", "approver", "viewer" };
            var role = new ComboBox { Name = "MemberRole", ItemsSource = roles.Select(r => Loc.T("pam.role." + r)).ToList(), SelectedIndex = 4, HorizontalAlignment = HorizontalAlignment.Stretch };
            var save = Button(Loc.T("form.save"), "primary", "SaveMember");
            save.Click += async (_, _) => await PamAddMember(selected, (user.Text ?? "").Trim(), roles[Math.Max(0, role.SelectedIndex)]);
            right.Children.Add(Card(Stack(Sp(3), Text(Loc.T("pam.workspace.addmember"), 18, "TextPrimary", FontWeight.SemiBold),
                Field(Loc.T("pam.workspace.user"), user), Stack(Sp(1), Text(Loc.T("pam.workspace.role"), 11, "TextSecondary", FontWeight.SemiBold), role),
                Row(Sp(2), Gate(save, Can("pam.admin") && !_pamWriteBusy, _pamWriteBusy ? "pam.saving" : "reason.role"))), "MemberForm"));
        }
        else if (_pamWorkspaceAction == "location")
        {
            var sloc = Box("LocationSLoc", Loc.T("pam.workspace.sloc"));
            var mloc = Box("LocationMLoc", Loc.T("pam.workspace.mloc"), false);
            var custodian = Box("LocationCustodian", Loc.T("pam.workspace.custodian"));
            var save = Button(Loc.T("form.save"), "primary", "SaveLocation");
            save.Click += async (_, _) => await PamAddLocation((sloc.Text ?? "").Trim(), (mloc.Text ?? "").Trim(), selected, (custodian.Text ?? "").Trim());
            right.Children.Add(Card(Stack(Sp(3), Text(Loc.T("pam.workspace.addlocation"), 18, "TextPrimary", FontWeight.SemiBold),
                Field(Loc.T("pam.workspace.sloc"), sloc), Field(Loc.T("pam.workspace.mloc"), mloc), Field(Loc.T("pam.workspace.custodian"), custodian),
                Row(Sp(2), Gate(save, Can("pam.admin") && !_pamWriteBusy, _pamWriteBusy ? "pam.saving" : "reason.role"))), "LocationForm"));
        }

        var members = shell.Members.Where(m => m["department"] == selected).ToList();
        var widths = new[] { new GridLength(180), new GridLength(140), new GridLength(1, GridUnitType.Star), new GridLength(160) };
        var table = new Grid { Name = "WorkspaceMembers" };
        table.RowDefinitions.Add(new RowDefinition(RowHeight, GridUnitType.Pixel));
        var header = Columns(widths.ToList());
        header.Height = RowHeight;
        var keys = new[] { "pam.workspace.user", "pam.workspace.role", "pam.workspace.locations", "pam.workspace.groups" };
        for (int i = 0; i < keys.Length; i++) header.Children.Add(Cell(Loc.T(keys[i]), i, false, "TextSecondary", FontWeight.SemiBold, 11));
        Grid.SetRow(header, 0);
        table.Children.Add(header);
        var rows = Stack(0);
        rows.Name = "WorkspaceMemberRows";
        foreach (var member in members)
        {
            var user = member["user"];
            var locations = string.Join(", ", shell.Locations.Where(l => l["department"] == selected && l["custodian"] == user).Select(l => l["s_loc"]));
            var groups = string.Join(", ", shell.Members.Where(m => m["user"] == user).Select(m => m["department"]).Distinct());
            var values = new[] { user, Loc.T("pam.role." + member["role"]), locations.Length > 0 ? locations : Loc.T("pam.empty.value"), groups };
            var line = Columns(widths.ToList());
            line.Height = RowHeight - TokenSize("BorderWidth");
            for (int i = 0; i < values.Length; i++)
            {
                var cell = Cell(values[i], i, false, "TextPrimary", i == 0 ? FontWeight.SemiBold : FontWeight.Normal);
                if (i != 1)
                {
                    cell.FlowDirection = FlowDirection.LeftToRight;
                    cell.TextAlignment = Loc.Current == Lang.Ar ? TextAlignment.Right : TextAlignment.Left;
                    cell.FontFamily = mono;
                }
                line.Children.Add(cell);
            }
            rows.Children.Add(new Border { Child = line, Height = RowHeight, CornerRadius = Radius("RadiusTable"), Name = "WorkspaceMemberRow-" + user, BorderThickness = Insets("TableDividerThickness") }.Brush(Border.BorderBrushProperty, "Border"));
        }
        var rowScroll = new ScrollViewer { Content = rows, VerticalScrollBarVisibility = ScrollBarVisibility.Auto };
        Grid.SetRow(rowScroll, 1);
        table.RowDefinitions.Add(new RowDefinition(1, GridUnitType.Star));
        table.Children.Add(rowScroll);
        if (members.Count == 0)
        {
            var empty = Text(Loc.T("pam.workspace.none"), 14, "TextSecondary", name: "WorkspaceNoMembers");
            empty.Margin = new Thickness(Sp(3), Sp(3));
            Grid.SetRow(empty, 1);
            table.Children.Add(empty);
        }
        right.Children.Add(Card(table, "WorkspaceMembersCard", 0));

        var layout = new Grid { Name = "PamWorkspace" };
        layout.ColumnDefinitions.Add(new ColumnDefinition(280, GridUnitType.Pixel));
        layout.ColumnDefinitions.Add(new ColumnDefinition(Sp(4), GridUnitType.Pixel));
        layout.ColumnDefinitions.Add(new ColumnDefinition(1, GridUnitType.Star));
        layout.Children.Add(Card(left, "WorkspaceDepartmentsCard"));
        var rightCard = Card(right, "WorkspaceDetailCard");
        Grid.SetColumn(rightCard, 2);
        layout.Children.Add(rightCard);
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
            "awaiting" or "approvals" or "transfers" => new[] { ("pam.col.tag", "tag", W(120), true), ("pam.col.description", "description", star, false), ("pam.col.from", "from_s_loc", W(120), true),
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
        row.Height = RowHeight - TokenSize("BorderWidth");
        for (int i = 0; i < cols.Length; i++)
        {
            if (cols[i].Field == "state")
            {
                var state = HistoryStatus(r["state"]);
                state.Margin = new Thickness(Sp(3), 0);
                state.VerticalAlignment = VerticalAlignment.Center;
                Grid.SetColumn(state, i);
                row.Children.Add(state);
                continue;
            }
            var t = Cell(PamValue(r, cols[i].Field), i, false, i == 0 ? "TextPrimary" : "TextPrimary", i == 0 ? FontWeight.SemiBold : FontWeight.Normal);
            if (cols[i].Ltr)
            {
                t.FlowDirection = FlowDirection.LeftToRight;
                t.TextAlignment = Loc.Current == Lang.Ar ? TextAlignment.Right : TextAlignment.Left;
                t.FontFamily = (FontFamily)Application.Current!.FindResource("MonoFont")!;
            }
            row.Children.Add(t);
        }
        return new Border { Child = row, Height = RowHeight, CornerRadius = Radius("RadiusTable"), Name = "PamRow-" + r.Id, BorderThickness = Insets("TableDividerThickness") }
            .Brush(Border.BorderBrushProperty, "Border");
    }

    private Control PamTable()
    {
        var cols = PamColumnsFor(_pamQueue);
        var header = Columns(cols.Select(c => c.Width).ToList());
        header.Height = RowHeight - TokenSize("BorderWidth");
        for (int i = 0; i < cols.Length; i++)
            header.Children.Add(Cell(Loc.T(cols[i].Key), i, false, "TextSecondary", FontWeight.SemiBold, 11));
        var head = new Border { Child = header, Height = RowHeight, CornerRadius = Radius("RadiusTable"), BorderThickness = Insets("TableDividerThickness") }.Brush(Border.BorderBrushProperty, "Border");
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
            create.Click += async (_, _) => await PamNewBatch(new[] { "WORKBENCH", "MASS", "API" }[Math.Max(0, method.SelectedIndex)]);
            var gated = Gate(create, Can("pam.post") && !_pamWriteBusy, _pamWriteBusy ? "pam.saving" : "reason.role");
            var pair = Row(Sp(2), method, gated);
            DockPanel.SetDock(pair, Dock.Right);
            toolbar.Children.Add(pair);
        }

        var count = Text(Loc.T(_pamListError ? "pam.load.failed" : "records.loading"), 11, "TextSecondary", name: "PamCount");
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
        if (_pamListSlow && _pamRows.Count == 0)
        {
            var skeleton = PamSkeleton("QueueSkeleton");
            Grid.SetRow(skeleton, 2);
            g.Children.Add(skeleton);
        }
        var card = Card(g, "PamCard", 0);
        if (_pamLast != null) Dispatcher.UIThread.Post(PamUpdateCount);
        return card;
    }

    // ---- inspector ----------------------------------------------------------------------------
    private static string Stamp(string iso) => iso;

    private static TextBlock LtrText(string text, double size = 14, string brush = "TextPrimary", FontWeight weight = FontWeight.Normal)
    {
        var t = Text(text, size, brush, weight);
        t.FlowDirection = FlowDirection.LeftToRight;
        t.TextAlignment = Loc.Current == Lang.Ar ? TextAlignment.Right : TextAlignment.Left;
        t.FontFamily = (FontFamily)Application.Current!.FindResource("MonoFont")!;
        return t;
    }
    private static IDataTemplate PamRecordItems(string? localizedItem = null) =>
        new FuncDataTemplate<string>((value, _) =>
        {
            var data = value ?? "";
            var label = data == localizedItem ? Text(data) : LtrText(data);
            label.TextWrapping = TextWrapping.NoWrap;
            label.TextTrimming = TextTrimming.CharacterEllipsis;
            ToolTip.SetTip(label, data);
            return label;
        });

    private static Control Pair(string label, string value, bool ltr = false, string? name = null)
    {
        var v = ltr ? LtrText(value.Length == 0 ? Loc.T("pam.empty.value") : value) : Text(value.Length == 0 ? Loc.T("pam.empty.value") : value);
        if (name != null) v.Name = name;
        return Stack(Sp(1), Text(label, 11, "TextSecondary", FontWeight.SemiBold), v);
    }

    private static Control Glyph(string name, string brush = "TextSecondary", double? size = null)
    {
        var data = name switch
        {
            "details" => "M3 1 H10 L14 5 V15 H3 Z M5 7 H12 V8 H5 Z M5 10 H12 V11 H5 Z",
            "custody" => "M8 1 A7 7 0 1 0 8 15 A7 7 0 1 0 8 1 M7 3 H9 V8 L12 10 L11 12 L7 9 Z",
            "transfers" => "M2 5 H9 L7 3 L8 1 L13 6 L8 11 L7 9 L9 7 H2 Z M14 11 H7 L9 13 L8 15 L3 10 L8 5 L9 7 L7 9 H14 Z",
            "activity" => "M1 9 H4 L6 3 L9 13 L11 9 H15 V11 H10 L9 15 L6 6 L5 11 H1 Z",
            "documents" => "M1 4 H6 L8 6 H15 V14 H1 Z M2 2 H5 L6 3 H2 Z",
            "success" => "M8 1 A7 7 0 1 0 8 15 A7 7 0 1 0 8 1 M4 8 L7 11 L12 5 L11 4 L7 8 L5 7 Z",
            "warning" => "M8 1 L15 15 H1 Z M7 6 H9 V10 H7 Z M7 11 H9 V13 H7 Z",
            "danger" => "M5 1 H11 L15 5 V11 L11 15 H5 L1 11 V5 Z M5 5 L11 11 L10 12 L4 6 Z M11 5 L5 11 L6 12 L12 6 Z",
            _ => "M8 1 A7 7 0 1 0 8 15 A7 7 0 1 0 8 1 M7 4 H9 V6 H7 Z M7 7 H9 V12 H7 Z",
        };
        return new ShapePath { Data = StreamGeometry.Parse(data), Width = size ?? TokenSize("SmallIconSize"), Height = size ?? TokenSize("SmallIconSize"), Stretch = Stretch.Uniform }
            .Brush(Avalonia.Controls.Shapes.Shape.FillProperty, brush);
    }

    private Control StatusChip(string status)
    {
        var (icon, brush) = status switch
        {
            "active" => ("success", "Success"),
            "transfer" => ("transfers", "Info"),
            "quality" => ("warning", "Warning"),
            "disposal" => ("warning", "Warning"),
            _ => ("danger", "Danger"),
        };
        var content = Row(Sp(1), Glyph(icon, brush), Text(Loc.T("pam.status." + status), 11, brush, FontWeight.SemiBold));
        return new Border { Child = content, Padding = new Thickness(Sp(2), Sp(1)), CornerRadius = Radius("RadiusSmall"), BorderThickness = Insets("HairlineThickness") }
            .Brush(Border.BackgroundProperty, "Surface").Brush(Border.BorderBrushProperty, brush);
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
        if (_pamDetail is { } d && d.TryGetProperty("asset", out var assets) && assets.GetArrayLength() > 0)
        {
            var a = assets[0];
            string F(string n) => a.TryGetProperty(n, out var v) && v.ValueKind != JsonValueKind.Null ? (v.ValueKind == JsonValueKind.String ? v.GetString()! : v.GetRawText()) : "";
            var tagText = F("tag").Length > 0 ? F("tag") : F("tag_raw");
            var status = F("retired_ref").Length > 0 ? "removed" : F("open_disposal") == "1" ? "disposal" :
                F("open_transfer") == "1" ? "transfer" : F("open_flags") != "0" && F("open_flags").Length > 0 ? "quality" : "active";
            var heading = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), Name = "AssetHeading" };
            var tag = LtrText(tagText, 18, "TextPrimary", FontWeight.SemiBold);
            tag.TextWrapping = TextWrapping.NoWrap;
            tag.TextTrimming = TextTrimming.CharacterEllipsis;
            tag.VerticalAlignment = VerticalAlignment.Center;
            ToolTip.SetTip(tag, tagText);
            var chipStatus = StatusChip(status);
            chipStatus.Margin = new Thickness(Sp(2), 0, 0, 0);
            Grid.SetColumn(chipStatus, 1);
            heading.Children.Add(tag);
            heading.Children.Add(chipStatus);
            s.Children.Add(heading);
            s.Children.Add(Text(F("description"), 14, "TextSecondary"));
            var tabs = new WrapPanel { Name = "InspectorTabs" };
            foreach (var tab in new[] { "details", "custody", "transfers", "activity", "documents" })
            {
                var content = Row(Sp(1), Glyph(tab), Text(Loc.T("pam.tab." + tab), 11, "TextSecondary"));
                var chip = new Button { Name = "Tab-" + tab, Content = content };
                chip.Classes.Add("chip");
                chip.Margin = new Thickness(0, 0, Sp(1), Sp(1));
                if (tab == _pamInspectorTab) chip.Classes.Add("active");
                chip.Click += (_, _) => PamInspectorTab(tab);
                tabs.Children.Add(chip);
            }
            s.Children.Add(tabs);
            switch (_pamInspectorTab)
            {
                case "custody": s.Children.Add(PamHistory(d, "custody")); break;
                case "transfers": s.Children.Add(PamHistory(d, "transfers")); break;
                case "activity": s.Children.Add(PamHistory(d, "activity")); break;
                case "documents": s.Children.Add(PamDocuments(a)); break;
                default:
                    void FieldValue(string key, string raw, string reviewed = "", string reviewedKey = "pam.field.reviewed")
                    {
                        s.Children.Add(Pair(Loc.T(key), raw, true));
                        if (reviewed.Length > 0) s.Children.Add(Pair(Loc.T(reviewedKey), reviewed, true));
                    }
                    FieldValue("pam.field.tag", tagText);
                    FieldValue("pam.field.stock", F("stock_no"));
                    FieldValue("pam.field.hr", F("hr"));
                    FieldValue("pam.field.serial", F("serial_raw"), F("serial_reason"), "pam.field.serialreason");
                    FieldValue("pam.field.manufacturer", F("manufacturer_raw"), F("manufacturer_reviewed"));
                    FieldValue("pam.field.cc", F("cc"));
                    FieldValue("pam.field.po", F("po"));
                    FieldValue("pam.field.cost", F("cost_raw"), F("cost_halalas").Length > 0 ? Money.Format(F("cost_halalas")) : "", "pam.field.costsar");
                    FieldValue("pam.field.mloc", F("m_loc_raw"), F("m_loc_reviewed"));
                    FieldValue("pam.field.sloc", F("s_loc_raw"), F("s_loc_raw") != F("s_loc") ? F("s_loc") : "");
                    FieldValue("pam.field.received", F("date_received_raw"), F("date_received"));
                    FieldValue("pam.field.date", F("date_raw"), F("date"));
                    FieldValue("pam.field.category", F("cat"));
                    FieldValue("pam.field.month", F("month"));
                    if (F("month").Length > 0) s.Children.Add(Text(Loc.T("pam.undocumented"), 11, "TextSecondary"));
                    FieldValue("pam.field.remarks", F("remarks"));
                    if (F("remarks").Length > 0) s.Children.Add(Text(Loc.T("pam.undocumented"), 11, "TextSecondary"));
                    FieldValue("pam.field.source", F("source_file"));
                    FieldValue("pam.field.row", F("source_row"));
                    break;
            }
        }
        else if (PamHasAsset(row))
            s.Children.Add(Text(Loc.T("records.loading"), 14, "TextSecondary"));
        var actions = PamActions(row);
        if (actions != null) s.Children.Add(actions);
        return Card(s, "Inspector");
    }

    private static Control PamHistory(JsonElement detail, string part)
    {
        var history = Stack(Sp(2));
        if (!detail.TryGetProperty(part, out var rows) || rows.GetArrayLength() == 0)
        {
            history.Children.Add(Text(Loc.T("pam.none." + part), 14, "TextSecondary"));
            return history;
        }
        foreach (var row in rows.EnumerateArray())
        {
            string Value(string name) => row.TryGetProperty(name, out var value) && value.ValueKind != JsonValueKind.Null
                ? (value.ValueKind == JsonValueKind.String ? value.GetString()! : value.GetRawText()) : "";
            var body = Stack(Sp(2));
            void Record(string key, string field) => body.Children.Add(Pair(Loc.T(key), Value(field), true));
            if (part == "activity")
            {
                Record("pam.history.action", "action");
                Record("pam.history.recorded", "stamp");
            }
            else
            {
                Record("pam.col.from", "from_s_loc");
                Record("pam.col.to", "to_s_loc");
                if (part == "custody")
                {
                    Record("pam.history.reference", "oracle_ref");
                    Record("pam.history.recorded", "recorded_at");
                }
                else
                {
                    body.Children.Add(HistoryStatus(Value("state")));
                    body.Children.Add(Pair(Loc.T("pam.col.move"), Loc.T("pam.v." + Value("move_type"))));
                    Record("pam.history.requestedby", "requested_by");
                    Record("pam.history.requestedat", "requested_at");
                }
            }
            history.Children.Add(new Border { Child = body, Padding = new Thickness(0, Sp(2)), BorderThickness = Insets("TopDividerThickness") }
                .Brush(Border.BorderBrushProperty, "Border"));
        }
        return history;
    }

    private static Control HistoryStatus(string state)
    {
        var (icon, token) = state switch
        {
            "APPROVED" or "POSTED" or "COMPLETED" => ("success", "Success"),
            "FAILED" or "REJECTED" => ("danger", "Danger"),
            "PENDING" or "SUBMITTED" => ("warning", "Warning"),
            _ => ("info", "Info"),
        };
        var label = Text(Loc.T("pam.v." + state), 11, token);
        label.TextWrapping = TextWrapping.NoWrap;
        label.TextTrimming = TextTrimming.CharacterEllipsis;
        label.VerticalAlignment = VerticalAlignment.Center;
        ToolTip.SetTip(label, label.Text);
        var content = new Grid();
        content.ColumnDefinitions.Add(new ColumnDefinition(GridLength.Auto));
        content.ColumnDefinitions.Add(new ColumnDefinition(Sp(1), GridUnitType.Pixel));
        content.ColumnDefinitions.Add(new ColumnDefinition(1, GridUnitType.Star));
        var glyph = Glyph(icon, token);
        glyph.VerticalAlignment = VerticalAlignment.Center;
        content.Children.Add(glyph);
        Grid.SetColumn(label, 2);
        content.Children.Add(label);
        var status = new Border { Child = content, CornerRadius = Radius("RadiusSmall") }
            .Brush(Border.BackgroundProperty, "Surface");
        status.Classes.Add("pam-status");
        return status;
    }

    /// <summary>A text input; identifiers, dates and amounts are typed left to right in both languages.</summary>
    private static TextBox Box(string name, string watermark, bool ltr = true)
    {
        var box = new TextBox { Name = name, Watermark = watermark, HorizontalAlignment = HorizontalAlignment.Stretch };
        if (ltr)
        {
            box.FlowDirection = FlowDirection.LeftToRight;
            box.FontFamily = (FontFamily)Application.Current!.FindResource("MonoFont")!;
        }
        return box;
    }

    /// <summary>The actions for the selected row, each gated with its reason.</summary>
    private Control? PamActions(PamRow r)
    {
        var s = Stack(Sp(2), Text(Loc.T("pam.actions"), 11, "TextSecondary", FontWeight.SemiBold));
        s.Name = "PamActions";
        Control Primary(string key, string name, bool allowed, string reason, Func<Task> click)
        {
            var b = Button(Loc.T(key), "primary", name);
            b.HorizontalAlignment = HorizontalAlignment.Stretch;
            b.HorizontalContentAlignment = HorizontalAlignment.Center;
            b.Click += async (_, _) => await click();
            return Gate(b, allowed && !_pamWriteBusy, _pamWriteBusy && allowed ? "pam.saving" : reason);
        }
        Control Secondary(string key, string name, bool allowed, string reason, Func<Task> click)
        {
            var b = Button(Loc.T(key), "secondary", name);
            b.HorizontalAlignment = HorizontalAlignment.Stretch;
            b.HorizontalContentAlignment = HorizontalAlignment.Center;
            b.Click += async (_, _) => await click();
            return Gate(b, allowed && !_pamWriteBusy, _pamWriteBusy && allowed ? "pam.saving" : reason);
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
            case "awaiting":
            case "approvals":
            case "transfers":
            {
                // Origin and destination approvals side by side.
                var sides = Columns(new[] { new GridLength(1, GridUnitType.Star), new GridLength(Sp(2)), new GridLength(1, GridUnitType.Star) });
                sides.Name = "ApprovalSides";
                var origin = Stack(Sp(1), Text(Loc.T("pam.side.origin"), 11, "TextSecondary", FontWeight.SemiBold), LtrText(r["origin_custodian"]), HistoryStatus(r["origin_state"]));
                var dest = Stack(Sp(1), Text(Loc.T("pam.side.dest"), 11, "TextSecondary", FontWeight.SemiBold), LtrText(r["dest_custodian"]), HistoryStatus(r["dest_state"]));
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
                _ = PamEnsureActionData(0);
                if (_pamActionData == null) { s.Children.Add(PamActionLoading()); break; }
                var draft = _pamActionData.DraftBatch;
                s.Children.Add(Primary("pam.batch.add", "AddToBatch", Can("pam.post") && draft > 0, Can("pam.post") ? "pam.reason.nobatch" : "reason.role", () => PamAddToBatch(draft, id)));
                break;
            }
            case "batches":
            {
                _ = PamEnsureActionData(id);
                if (_pamActionData == null) { s.Children.Add(PamActionLoading()); break; }
                var lines = _pamActionData.Lines;
                s.Children.Add(Primary("pam.batch.lock", "LockBatch", Can("pam.post") && r["state"] == "DRAFT" && lines.Count > 0,
                    !Can("pam.post") ? "reason.role" : r["state"] != "DRAFT" ? "pam.reason.locked" : "pam.reason.empty", () => PamLockBatch(id)));
                foreach (var line in lines)
                {
                    var t = line.Id;
                    s.Children.Add(LtrText($"{line["tag"]} · {line["from_s_loc"]} → {line["to_s_loc"]}", 14, "TextPrimary", FontWeight.SemiBold));
                    s.Children.Add(Text(Loc.T("pam.v." + line["status"]), 11, "TextSecondary"));
                    if (line["oracle_ref"].Length > 0) s.Children.Add(LtrText(line["oracle_ref"], 11, "TextSecondary"));
                    if (line["message"].Length > 0) s.Children.Add(LtrText(line["message"], 11, "TextSecondary"));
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
                var value = Box("FlagValue", rule == "SLOC_UNKNOWN" ? "" : Loc.T("pam.value." + rule));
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
                IReadOnlyList<PamRow> locations = _pamShell?.Locations ?? Array.Empty<PamRow>();
                var to = new ComboBox { Name = "TransferTo", ItemsSource = locations.Select(l => l["s_loc"]).ToList(), ItemTemplate = PamRecordItems(), HorizontalAlignment = HorizontalAlignment.Stretch };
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
        IReadOnlyList<PamRow> locations = (_pamShell?.Locations ?? Array.Empty<PamRow>())
            .Where(l => _pamDept.Length == 0 || l["department"] == _pamDept).ToList();

        if (_pamSession == 0)
        {
            var loc = new ComboBox { Name = "SessionLocation", Width = 240, ItemsSource = locations.Select(l => l["s_loc"]).ToList(), ItemTemplate = PamRecordItems(), SelectedIndex = locations.Count > 0 ? 0 : -1 };
            var start = Button(Loc.T("pam.session.start"), "primary", "StartSession");
            start.Click += async (_, _) => { if (loc.SelectedItem is string l) await PamOpenSession(l); };
            var gated = Gate(start, Can("pam.scan") && locations.Count > 0 && !_pamWriteBusy,
                _pamWriteBusy && Can("pam.scan") ? "pam.saving" : locations.Count == 0 ? "pam.reason.nolocation" : "reason.role");
            var card = Empty(Loc.T("pam.session.none.title"), Loc.T("pam.session.none.body"), null, "EmptyState");
            ((StackPanel)card.Child!).Children.Add(Row(Sp(2), loc, gated));
            return card;
        }

        _ = PamEnsureSessionView();
        if (_pamSessionView is not { } view)
            return _pamSessionError ? Card(Text(Loc.T("pam.load.failed"), 14, "Danger")) :
                _pamSessionSlow ? PamSkeleton("SessionSkeleton") : Card(new Border { Height = RowHeight }, "SessionLoadingCard");
        var sLoc = view.ValueKind == JsonValueKind.Object && view.GetProperty("session").GetArrayLength() > 0 ? view.GetProperty("session")[0].GetProperty("s_loc").GetString()! : "";
        var input = new TextBox { Name = "ScanInput", Width = 320, Watermark = Loc.T("pam.scan.hint"), FlowDirection = FlowDirection.LeftToRight };
        input.IsEnabled = Can("pam.scan") && !_pamWriteBusy;
        input.KeyDown += async (_, e) => { if (e.Key == Key.Enter && (input.Text ?? "").Trim().Length > 0) { e.Handled = true; await PamScanTag(input.Text!); } };
        var close = Button(Loc.T("pam.session.close"), "secondary", "CloseSession");
        close.Click += async (_, _) => await PamCloseSession();
        var scanTag = LtrText(_pamScanTag);
        scanTag.Name = "ScanResultTag";
        var header = Stack(Sp(2), Row(Sp(2), Text(Loc.T("pam.session.at"), 18, "TextPrimary", FontWeight.SemiBold), LtrText(sLoc, 18, "TextPrimary", FontWeight.SemiBold)),
            Row(Sp(2), input, Gate(close, Can("pam.scan") && !_pamWriteBusy, _pamWriteBusy && Can("pam.scan") ? "pam.saving" : "reason.role")),
            Row(Sp(2), scanTag, Text(_pamScanResult, 14, "TextPrimary", name: "ScanResult")));
        Dispatcher.UIThread.Post(() => { if (!_closed) FocusNamed("ScanInput"); });

        var columns = Columns(new[] { new GridLength(1, GridUnitType.Star), new GridLength(Sp(4)),
            new GridLength(1, GridUnitType.Star), new GridLength(Sp(4)), new GridLength(1, GridUnitType.Star) });
        columns.Name = "SessionColumns";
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
                    Padding = new Thickness(0, Sp(2)), BorderThickness = Insets("TopDividerThickness"),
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
