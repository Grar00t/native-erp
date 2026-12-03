using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Threading;
using NativeErp.Ui.Core;
using static NativeErp.Ui.Views.Ui;

namespace NativeErp.Ui;

public sealed partial class MainWindow
{
    private sealed record PamInspection(long Asset, JsonElement Detail, PamPage Documents);
    private readonly List<PamRow> _pamDocuments = new();
    private readonly Dictionary<long, string> _pamDocumentChecks = new();
    private PamPage? _pamDocumentsPage;
    private Task? _pamDocumentsLoading;
    private long _pamDocumentAsset;
    private int _pamDocumentGeneration;

    private void PamDocumentsReset()
    {
        _pamDocumentGeneration++;
        _pamDocuments.Clear();
        _pamDocumentChecks.Clear();
        _pamDocumentsPage = null;
        _pamDocumentAsset = 0;
        _pamDocumentsLoading = null;
    }

    /// <summary>The core validates before local I/O and rechecks permission during registration.</summary>
    public Task<bool> PamAttachDocument(long asset, string kind, string sourcePath)
    {
        if (_closed || _store == null) return Task.FromResult(false);
        var company = _company; var selected = _pamSelected; var path = _path; var user = _user;
        var generation = _pamDocumentGeneration;
        var root = Path.GetDirectoryName(Path.GetFullPath(path))!;
        var done = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        Task.Run(() =>
        {
            // The copy may outlive its window: its worker owns this handle through registration.
            using var store = ErpStore.As(path, user);
            PamEvidence.Attach(store, company, asset, kind, sourcePath, root);
        })
            .ContinueWith(t => Dispatcher.UIThread.Post(async () =>
            {
                try
                {
                    if (_closed || company != _company || generation != _pamDocumentGeneration || !IsVisible)
                    {
                        done.TrySetResult(t.IsCompletedSuccessfully);
                        return;
                    }
                    if (t.IsFaulted)
                    {
                        _status = t.Exception!.GetBaseException().Message;
                        Rebuild();
                        done.TrySetResult(false);
                        return;
                    }
                    _status = "";
                    if (selected != null && selected == _pamSelected) await PamSelect(selected.Value);
                    else Rebuild();
                    done.TrySetResult(true);
                }
                catch (Exception e) { done.TrySetException(e); }
            }), TaskScheduler.Default);
        return done.Task;
    }

    public Task PamLoadMoreDocuments()
    {
        if (_closed || _store == null || _pamDocumentAsset == 0 || _pamDocumentsPage?.Next is not { } after)
            return Task.CompletedTask;
        if (_pamDocumentsLoading is { IsCompleted: false }) return _pamDocumentsLoading;
        var store = _store; var company = _company; var asset = _pamDocumentAsset;
        var generation = _pamDocumentGeneration;
        var done = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        _pamDocumentsLoading = done.Task;
        Task.Run(() => store.PamDocuments(company, asset, after)).ContinueWith(t => Dispatcher.UIThread.Post(() =>
        {
            try
            {
                if (_closed || generation != _pamDocumentGeneration || company != _company || !IsVisible) return;
                if (t.IsFaulted) _status = t.Exception!.GetBaseException().Message;
                else
                {
                    _pamDocumentsPage = t.Result;
                    _pamDocuments.AddRange(t.Result.Rows);
                }
                Rebuild();
            }
            finally { done.TrySetResult(); }
        }), TaskScheduler.Default);
        return done.Task;
    }

    /// <summary>Read-authorized verification hashes the current local file against fresh core metadata.</summary>
    public Task<bool> PamVerifyDocument(long asset, long document)
    {
        if (_closed || _store == null || document <= 0) return Task.FromResult(false);
        var store = _store; var company = _company; var generation = _pamDocumentGeneration;
        var root = Path.GetDirectoryName(Path.GetFullPath(_path))!;
        var done = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        _pamDocumentChecks[document] = "verifying";
        Rebuild();
        Task.Run(() =>
        {
            var metadata = store.PamDocuments(company, asset, document - 1, 1).Rows.FirstOrDefault(r => r.Id == document);
            return metadata == null ? "missing" : PamEvidence.Verify(root, metadata["path"], metadata["sha256"]);
        }).ContinueWith(t => Dispatcher.UIThread.Post(() =>
        {
            try
            {
                var state = t.IsFaulted ? "unavailable" : t.Result;
                if (!_closed && generation == _pamDocumentGeneration && company == _company && IsVisible)
                {
                    _pamDocumentChecks[document] = state;
                    if (t.IsFaulted) _status = t.Exception!.GetBaseException().Message;
                    Rebuild();
                }
                done.TrySetResult(state == "verified");
            }
            catch (Exception e) { done.TrySetException(e); }
        }), TaskScheduler.Default);
        return done.Task;
    }

    private Control PamDocuments(JsonElement asset)
    {
        var body = Stack(Sp(2));
        body.Name = "DocumentsTab";
        var assetId = asset.GetProperty("id").GetInt64();
        var kind = new ComboBox
        {
            Name = "DocumentKind", ItemsSource = new[] { Loc.T("pam.document.kind.TRANSFER"), Loc.T("pam.document.kind.DISPOSAL") },
            SelectedIndex = 0, HorizontalAlignment = HorizontalAlignment.Stretch,
        };
        var add = Button(Loc.T("pam.document.add"), "secondary", "AddDocument");
        add.HorizontalAlignment = HorizontalAlignment.Stretch;
        add.Click += async (_, _) => await PamPickDocument(assetId, kind);
        body.Children.Add(Stack(Sp(1), Text(Loc.T("pam.document.kind"), 11, "TextSecondary", FontWeight.SemiBold),
            kind, Gate(add, Can("pam.request"), "reason.role")));
        if (_pamDocuments.Count == 0)
            body.Children.Add(Text(Loc.T("pam.none.documents"), 14, "TextSecondary"));
        foreach (var document in _pamDocuments)
        {
            var documentId = document.Id;
            var entry = Stack(Sp(2),
                Row(Sp(1), Glyph("documents"), Text(Loc.T("pam.document.kind." + document["kind"]), 14, "TextPrimary", FontWeight.SemiBold)),
                Pair(Loc.T("pam.document.path"), document["path"], true, "DocumentPath"),
                Pair(Loc.T("pam.document.digest"), document["sha256"], true),
                Pair(Loc.T("pam.document.addedby"), document["added_by"], true),
                Pair(Loc.T("pam.document.addedat"), document["added_at"], true));
            var verify = Button(Loc.T("pam.document.verify"), "secondary", "VerifyDocument-" + documentId);
            verify.Click += async (_, _) => await PamVerifyDocument(assetId, documentId);
            entry.Children.Add(Gate(verify, Can("pam.view"), "reason.role"));
            if (_pamDocumentChecks.TryGetValue(documentId, out var state))
            {
                var (icon, token) = state switch
                {
                    "verified" => ("success", "Success"),
                    "verifying" => ("info", "Info"),
                    _ => ("danger", "Danger"),
                };
                entry.Children.Add(new Border
                {
                    Child = Row(Sp(1), Glyph(icon, token), Text(Loc.T("pam.document." + state), 11, token, name: "DocumentCheck-" + documentId)),
                }.Brush(Border.BackgroundProperty, "Surface"));
            }
            body.Children.Add(new Border { Name = "DocumentEntry-" + documentId, Child = entry, Padding = new Thickness(0, Sp(2)), BorderThickness = Insets("TopDividerThickness") }
                .Brush(Border.BorderBrushProperty, "Border"));
        }
        if (_pamDocumentsPage?.HasMore == true)
        {
            var more = Button(Loc.T("pam.document.more"), "secondary", "MoreDocuments");
            more.Click += async (_, _) => await PamLoadMoreDocuments();
            body.Children.Add(more);
        }
        return body;
    }
}
