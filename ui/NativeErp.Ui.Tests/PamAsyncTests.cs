using System;
using System.Diagnostics;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.Headless.XUnit;
using Avalonia.Styling;
using NativeErp.Ui;
using NativeErp.Ui.Core;
using Xunit;

namespace NativeErp.Ui.Tests;

public class PamAsyncTests
{
    private const string C = Workspace.Company;

    [Fact]
    public async Task Async_keyset_stream_reads_real_pages_and_honors_cancellation()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        using var store = w.As(PamSeed.Inv1);
        var reader = new NativeErp.Ui.Services.PamStoreService(store);
        var ids = new System.Collections.Generic.List<long>();
        await foreach (var row in reader.ReadRowsAsync(C, "ENV", "register", pageSize: 1)) ids.Add(row.Id);
        Assert.Equal(4, ids.Count);
        Assert.Equal(ids.OrderBy(id => id).Distinct(), ids);
        using var cancellation = new CancellationTokenSource();
        await using var cursor = reader.ReadRowsAsync(C, "ENV", "register", pageSize: 1, cancellationToken: cancellation.Token).GetAsyncEnumerator();
        Assert.True(await cursor.MoveNextAsync());
        cancellation.Cancel();
        await Assert.ThrowsAnyAsync<OperationCanceledException>(async () => await cursor.MoveNextAsync());
        await Assert.ThrowsAsync<ArgumentOutOfRangeException>(async () => await reader.ReadPageAsync(C, "ENV", "register", "", 0, -1));
    }

    private static MainWindow Open(Workspace w, string queue, string user = PamSeed.Inv1)
    {
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light, user);
        win.Navigate(Page.Assets);
        win.PamSelectQueue(queue);
        Wait(win);
        return win;
    }

    private static void Wait(MainWindow win)
    {
        var until = Stopwatch.StartNew();
        do
        {
            Shots.Settle();
            if (win.PamLoading is null or { IsCompleted: true })
            {
                Shots.Settle();
                if (win.PamLoading is null or { IsCompleted: true }) return;
            }
            Thread.Sleep(5);
        } while (until.Elapsed < TimeSpan.FromSeconds(5));
        throw new TimeoutException(win.Status);
    }

    // Hold the actual store mutex; every query still executes against the real native store.
    private sealed class BusyStore : IDisposable
    {
        private readonly ManualResetEventSlim _held = new();
        private readonly ManualResetEventSlim _release = new();
        private readonly Task _holder;
        public BusyStore(ErpStore store)
        {
            var gate = typeof(ErpStore).GetField("_gate", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(store)!;
            _holder = Task.Run(() =>
            {
                lock (gate)
                {
                    _held.Set();
                    _release.Wait(TimeSpan.FromSeconds(3));
                }
            });
            Assert.True(_held.Wait(TimeSpan.FromSeconds(3)));
        }
        public void Dispose()
        {
            _release.Set();
            _holder.GetAwaiter().GetResult();
            _held.Dispose();
            _release.Dispose();
        }
    }

    [AvaloniaTheory]
    [InlineData(Lang.En)]
    [InlineData(Lang.Ar)]
    public void Viewer_denial_keeps_raw_diagnostic_separate_from_localized_caption(Lang lang)
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var win = Shots.Open(w, lang, ThemeVariant.Light, Workspace.Viewer);
        try
        {
            win.Navigate(Page.Assets);
            win.PamSelectQueue("workspace");
            Wait(win);
            Assert.False(Tree.Named<Button>(win, "AddMemberMenu").IsEnabled);
            Assert.Equal(Loc.T("reason.role"), Tree.Named<TextBlock>(win, "AddMemberMenuReason").Text);
            Assert.False(Shots.Complete(win.PamAddMember("ENV", PamSeed.Inv2, "inventory")));
            var diagnostic = Tree.Named<TextBlock>(win, "StatusLine");
            Assert.StartsWith("DENIED:pam.admin", diagnostic.Text);
            Assert.Equal(win.Status, diagnostic.Text);
            Assert.Equal(FlowDirection.LeftToRight, diagnostic.FlowDirection);
            Assert.Equal((FontFamily)Application.Current!.FindResource("MonoFont")!, diagnostic.FontFamily);
            var caption = Tree.Named<TextBlock>(win, "PamErrorCaption");
            Assert.NotEqual("pam.error.caption", caption.Text);
            Assert.Equal(Loc.T("pam.error.caption"), caption.Text);
            Assert.DoesNotContain("DENIED", caption.Text);
            Assert.True(Tree.Has(win, "PamErrorIcon"));
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public void Company_refresh_keeps_UI_responsive_and_shows_delayed_shell_skeleton()
    {
        using var w = new Workspace();
        PamSeed.Seed(w);
        var win = Open(w, "workspace");
        try
        {
            using (new BusyStore(win.Store!))
            {
                var elapsed = Stopwatch.StartNew();
                win.SelectCompany(C);
                Assert.True(elapsed.ElapsedMilliseconds < 150, $"UI waited {elapsed.ElapsedMilliseconds} ms for the store");
                Shots.Settle();
                Assert.False(Tree.Has(win, "PamShellSkeleton"));
                Thread.Sleep(180);
                Shots.Settle();
                Assert.True(Tree.Has(win, "PamShellSkeleton"));
                var responsive = false;
                Avalonia.Threading.Dispatcher.UIThread.Post(() => responsive = true);
                Shots.Settle();
                Assert.True(responsive);
            }
            Wait(win);
            Assert.True(Tree.Has(win, "WorkspaceMembers"));
            Assert.False(Tree.Has(win, "PamShellSkeleton"));
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public void Overview_read_shows_delayed_skeleton_and_discards_the_old_department()
    {
        using var w = new Workspace();
        PamSeed.Seed(w);
        var win = Open(w, "overview", Workspace.Admin);
        try
        {
            using (new BusyStore(win.Store!))
            {
                var elapsed = Stopwatch.StartNew();
                win.PamSelectDepartment("FIRE");
                Assert.True(elapsed.ElapsedMilliseconds < 150);
                Shots.Settle();
                Assert.False(Tree.Has(win, "OverviewSkeleton"));
                Thread.Sleep(180);
                Shots.Settle();
                Assert.True(Tree.Has(win, "OverviewSkeleton"));
                win.PamSelectDepartment("ENV");
                Shots.Settle();
                Assert.False(Tree.Has(win, "OverviewSkeleton"));
            }
            Wait(win);
            Assert.Equal("3", Tree.Named<TextBlock>(win, "OverviewValue-exceptions").Text);
            Assert.False(Tree.Has(win, "OverviewSkeleton"));
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public void PAM_write_does_not_wait_for_the_store_on_the_UI_thread()
    {
        using var w = new Workspace();
        PamSeed.Seed(w);
        var win = Open(w, "exceptions");
        try
        {
            object operation;
            using (new BusyStore(win.Store!))
            {
                var elapsed = Stopwatch.StartNew();
                operation = win.PamVerify(win.PamRows[0].Id);
                Assert.True(elapsed.ElapsedMilliseconds < 150, $"UI action waited {elapsed.ElapsedMilliseconds} ms");
                Assert.IsAssignableFrom<Task>(operation);
            }
            Wait(win);
            Assert.Contains("SAME_PERSON", win.Status);
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public void Closing_a_window_does_not_wait_for_a_busy_native_store()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var win = Open(w, "register");
        using (new BusyStore(win.Store!))
        {
            var elapsed = Stopwatch.StartNew();
            win.Close();
            Assert.True(elapsed.ElapsedMilliseconds < 150, $"Close waited {elapsed.ElapsedMilliseconds} ms");
        }
    }

    [AvaloniaFact]
    public void New_company_replaces_an_inflight_shell_load_and_clears_old_session()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        using (var seed = w.As(Workspace.Admin))
        {
            seed.CreateCompany("TEST-SECOND", "Second workspace TEST");
            seed.Grant(PamSeed.Inv1, "TEST-SECOND", "inventory");
            seed.PamDepartmentAdd("TEST-SECOND", "SECOND", "Second department TEST", "القسم الثاني TEST");
            seed.PamMemberAdd("TEST-SECOND", "SECOND", PamSeed.Inv1, "inventory");
            seed.PamLocationAdd("TEST-SECOND", "1.CM.02.301", "TEST", "SECOND", PamSeed.Inv1);
        }
        var win = Open(w, "workspace");
        try
        {
            Assert.True(Shots.Complete(win.PamOpenSession(PamSeed.RoomA)));
            Assert.True(win.PamSessionId > 0);
            using (new BusyStore(win.Store!))
            {
                win.SelectCompany(C);
                win.SelectCompany("TEST-SECOND");
            }
            Wait(win);
            Assert.True(Tree.Has(win, "WorkspaceDept-SECOND"), win.Status);
            Assert.False(Tree.Has(win, "WorkspaceDept-ENV"));
            Assert.Equal(0, win.PamSessionId);
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public void Company_selection_refreshes_permissions_on_a_worker()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var win = Open(w, "workspace");
        try
        {
            Assert.False(win.Can("pam.admin"));
            using (var admin = w.As(Workspace.Admin)) admin.Grant(PamSeed.Inv1, C, "pam_admin");
            using (new BusyStore(win.Store!))
            {
                var elapsed = Stopwatch.StartNew();
                win.SelectCompany(C);
                Assert.True(elapsed.ElapsedMilliseconds < 150);
            }
            Wait(win);
            Assert.True(win.Can("pam.admin"));
            Assert.True(Tree.Named<Button>(win, "AddMemberMenu").IsEnabled);
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public void Session_read_shows_delayed_skeleton_then_real_rows()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var win = Open(w, "workspace");
        try
        {
            Assert.True(Shots.Complete(win.PamOpenSession(PamSeed.RoomA)));
            using (new BusyStore(win.Store!))
            {
                win.PamSelectQueue("session");
                Shots.Settle();
                Assert.False(Tree.Has(win, "SessionSkeleton"));
                Thread.Sleep(180);
                Shots.Settle();
                Assert.True(Tree.Has(win, "SessionSkeleton"));
            }
            Wait(win);
            Assert.False(Tree.Has(win, "SessionSkeleton"));
            Assert.True(Tree.Has(win, "Session-missing"));
        }
        finally { win.Close(); }
    }

    [AvaloniaTheory]
    [InlineData("ready")]
    [InlineData("batches")]
    public void Inspector_action_reads_show_delayed_skeleton_then_real_actions(string queue)
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        long transfer, batch;
        using (var admin = w.As(Workspace.Admin))
        {
            transfer = admin.PamTransferCreate(C, "KU080158", PamSeed.RoomB, "PERMANENT", "TEST move", "");
            batch = admin.PamBatchCreate(C, "WORKBENCH");
        }
        using (var origin = w.As(PamSeed.CustA)) origin.PamTransferDecide(C, transfer, true, "");
        using (var destination = w.As(PamSeed.CustB)) destination.PamTransferDecide(C, transfer, true, "");
        if (queue == "batches")
            using (var admin = w.As(Workspace.Admin)) admin.PamBatchAdd(C, batch, transfer);
        var win = Open(w, queue, Workspace.Admin);
        try
        {
            using (new BusyStore(win.Store!))
            {
                _ = win.PamSelect(queue == "ready" ? transfer : batch);
                Shots.Settle();
                Assert.False(Tree.Has(win, "ActionSkeleton"));
                Thread.Sleep(180);
                Shots.Settle();
                Assert.True(Tree.Has(win, "ActionSkeleton"));
            }
            Wait(win);
            Assert.False(Tree.Has(win, "ActionSkeleton"));
            Assert.True(Tree.Named<Button>(win, queue == "ready" ? "AddToBatch" : "LockBatch").IsEnabled, win.Status);
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public void Completed_write_keeps_its_result_when_company_changes()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        using (var admin = w.As(Workspace.Admin))
        {
            admin.CreateCompany("TEST-SECOND", "Second TEST");
            admin.PamDepartmentAdd("TEST-SECOND", "SECOND", "Second TEST", "الثاني TEST");
            admin.PamMemberAdd("TEST-SECOND", "SECOND", Workspace.Admin, "pam_admin");
        }
        var win = Open(w, "workspace", Workspace.Admin);
        try
        {
            win.PamWorkspaceAction("member");
            Task<bool> write;
            using (new BusyStore(win.Store!))
            {
                write = win.PamNewBatch("WORKBENCH");
                win.SelectCompany("TEST-SECOND");
            }
            Assert.True(Shots.Complete(write));
            Wait(win);
            Assert.Equal("TEST-SECOND", win.Company);
            Assert.True(Tree.Named<Button>(win, "SaveMember").IsEnabled);
            using var verify = w.As(Workspace.Admin);
            Assert.Single(verify.PamPage(C, "", "batches", "", 0, 10).Rows);
            Assert.Empty(verify.PamPage("TEST-SECOND", "", "batches", "", 0, 10).Rows);
        }
        finally { win.Close(); }
    }
}
