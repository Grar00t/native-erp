using System;
using System.Linq;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Threading;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Styling;
using Avalonia.VisualTree;
using NativeErp.Ui;
using NativeErp.Ui.Core;
using Xunit;

namespace NativeErp.Ui.Tests;

public class PamOverviewTests
{
    private const string C = Workspace.Company;

    private static void Load(MainWindow win)
    {
        for (var i = 0; i < 1000; i++)
        {
            Shots.Settle();
            if (win.PamLoading is null or { IsCompleted: true })
            {
                Shots.Settle();
                if (win.PamLoading is null or { IsCompleted: true }) return;
            }
            Thread.Sleep(5);
        }
        throw new TimeoutException("PAM overview did not load");
    }

    [AvaloniaFact]
    public void Selected_department_scopes_cards_chart_and_oldest_list_together()
    {
        using var w = new Workspace();
        PamSeed.Seed(w);
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light);
        try
        {
            win.Navigate(Page.Assets);
            win.PamSelectQueue("overview");
            Load(win);
            Assert.Equal("3", Tree.Named<TextBlock>(win, "OverviewValue-exceptions").Text);
            Assert.Contains(win.GetVisualDescendants().OfType<TextBlock>(), t => t.Text == "KU080158");

            win.PamSelectDepartment("FIRE");
            Load(win);
            Assert.Equal("0", Tree.Named<TextBlock>(win, "OverviewValue-register").Text);
            Assert.Equal("0", Tree.Named<TextBlock>(win, "OverviewValue-exceptions").Text);
            Assert.DoesNotContain(win.GetVisualDescendants().OfType<TextBlock>(), t => t.Text == "KU080158");
            Assert.Contains(win.GetVisualDescendants().OfType<TextBlock>(), t => t.Text == Loc.T("pam.overview.empty"));
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public void Company_switch_replaces_the_overview_and_retains_the_core_timestamp()
    {
        using var w = new Workspace();
        PamSeed.Seed(w);
        const string second = "TEST-SECOND";
        using (var admin = w.As(Workspace.Admin))
        {
            admin.CreateCompany(second, "TEST second company");
            admin.PamDepartmentAdd(second, "ENV", "TEST second department", "قسم الاختبار الثاني");
            admin.PamMemberAdd(second, "ENV", Workspace.Admin, "pam_admin");
            admin.PamLocationAdd(second, "1.SE.01.001", "TEST", "ENV", Workspace.Admin);
            var session = admin.PamSessionOpen(second, "1.SE.01.001");
            admin.PamScan(second, session, "TEST-SECOND-EX", "test");
            admin.PamSessionClose(second, session);
        }
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light);
        try
        {
            win.Navigate(Page.Assets);
            win.PamSelectQueue("overview");
            Load(win);
            win.PamSelectDepartment("FIRE");
            win.PamSelectDepartment("ENV");
            Load(win);
            Assert.Equal("3", Tree.Named<TextBlock>(win, "OverviewValue-exceptions").Text);
            win.SelectCompany(second);
            Load(win);
            Assert.Equal("1", Tree.Named<TextBlock>(win, "OverviewValue-exceptions").Text);
            Assert.Equal("1", Tree.Named<TextBlock>(win, "OverviewAgeValue-0-7").Text);
            Assert.Contains(win.GetVisualDescendants().OfType<TextBlock>(), t => t.Text == "TEST-SECOND-EX");
            Assert.DoesNotContain(win.GetVisualDescendants().OfType<TextBlock>(), t => t.Text == "KU080158");
            using var reader = w.As(Workspace.Admin);
            var updated = reader.PamSummaryRows(second, "").Select(r => r["updated_at"]).Max();
            Assert.Contains(Tree.Named<StackPanel>(win, "OverviewUpdated").Children.OfType<TextBlock>(), t => t.Text == updated);
        }
        finally { win.Close(); }
    }

    [Fact]
    public void Oldest_exception_page_limits_cannot_disable_the_native_limit()
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        using var s = w.As(PamSeed.Inv1);
        var session = s.PamSessionOpen(C, PamSeed.RoomA);
        for (var i = 0; i < 103; i++) s.PamScan(C, session, $"TEST-EX-{i:D3}", "test");
        s.PamSessionClose(C, session);

        Assert.Equal(5, s.PamOldestExceptions(C, "ENV", -1).Count);
        Assert.Equal(100, s.PamOldestExceptions(C, "ENV", int.MaxValue).Count);
    }

    [AvaloniaFact]
    public void Every_overview_card_opens_the_queue_represented_by_its_summary()
    {
        using var w = new Workspace();
        PamSeed.Seed(w);
        long ready;
        using (var inventory = w.As(PamSeed.Inv1))
        {
            inventory.PamTransferCreate(C, "KU080159", PamSeed.RoomB, "PERMANENT", "TEST-awaiting", "");
            ready = inventory.PamTransferCreate(C, "KU080158", PamSeed.RoomB, "PERMANENT", "TEST-ready", "");
        }
        using (var origin = w.As(PamSeed.CustA)) origin.PamTransferDecide(C, ready, true, "");
        using (var destination = w.As(PamSeed.CustB))
        {
            destination.PamTransferDecide(C, ready, true, "");
            destination.PamDisposalRequest(C, "KAIRC001267", "TEST-disposal");
        }
        using var reader = w.As(Workspace.Admin);
        var summary = reader.PamSummary(C, "");
        var queues = new[]
        {
            ("register", summary["assets"]), ("exceptions", summary["exceptions"]),
            ("awaiting", summary["transfers"]), ("ready", summary["ready"]),
            ("flags", summary.Where(kv => kv.Key.StartsWith("flag.", StringComparison.Ordinal)).Sum(kv => kv.Value)),
            ("disposals", summary["disposals"]),
        };
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light);
        try
        {
            win.Navigate(Page.Assets);
            foreach (var (queue, expected) in queues)
            {
                win.PamSelectQueue("overview");
                Load(win);
                Assert.Equal(expected.ToString("N0", CultureInfo.InvariantCulture), Tree.Named<TextBlock>(win, "OverviewValue-" + queue).Text);
                Tree.Named<Button>(win, "OverviewCard-" + queue).RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
                Load(win);
                Assert.Equal(queue, win.PamQueue);
                Assert.Equal(expected, win.PamRows.Count);
                if (queue == "awaiting") Assert.All(win.PamRows, row => Assert.Equal("SUBMITTED", row["state"]));
            }
        }
        finally { win.Close(); }
    }

    [AvaloniaTheory]
    [InlineData(Lang.En)]
    [InlineData(Lang.Ar)]
    public void Empty_awaiting_card_opens_a_localized_empty_queue(Lang lang)
    {
        using var w = new Workspace();
        PamSeed.Seed(w, session: false);
        var win = Shots.Open(w, lang, ThemeVariant.Light);
        try
        {
            win.Navigate(Page.Assets);
            win.PamSelectQueue("overview");
            Load(win);
            Assert.Equal("0", Tree.Named<TextBlock>(win, "OverviewValue-awaiting").Text);
            Tree.Named<Button>(win, "OverviewCard-awaiting").RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Load(win);
            Assert.Equal("awaiting", win.PamQueue);
            Assert.Empty(win.PamRows);
            var empty = Tree.Named<TextBlock>(win, "PamEmpty");
            Assert.True(empty.IsVisible);
            Assert.NotEqual("pam.empty.awaiting", Loc.T("pam.empty.awaiting"));
            Assert.Equal(Loc.T("pam.empty.awaiting"), empty.Text);
        }
        finally { win.Close(); }
    }

    [AvaloniaTheory]
    [InlineData(Lang.En)]
    [InlineData(Lang.Ar)]
    public void Age_chart_starts_at_zero_and_bars_fit_their_lanes(Lang lang)
    {
        using var w = new Workspace();
        PamSeed.Seed(w);
        var win = Shots.Open(w, lang, ThemeVariant.Light);
        try
        {
            win.Navigate(Page.Assets);
            win.PamSelectQueue("overview");
            Load(win);
            Assert.Equal("0", Tree.Named<TextBlock>(win, "OverviewAgeAxisZero").Text);
            Assert.Equal("3", Tree.Named<TextBlock>(win, "OverviewAgeValue-0-7").Text);
            foreach (var bucket in new[] { "0-7", "8-30", ">30" })
            {
                var lane = Tree.Bounds(Tree.Named<Border>(win, "OverviewAgeLane-" + bucket), win);
                var bar = Tree.Bounds(Tree.Named<Border>(win, "OverviewAgeBar-" + bucket), win);
                Assert.InRange(bar.Width, 0, lane.Width + 0.5);
                Assert.InRange(bar.X, lane.X - 0.5, lane.Right + 0.5);
                Assert.InRange(bar.Right, lane.X - 0.5, lane.Right + 0.5);
                if (bucket == "0-7") Assert.InRange(Math.Abs(bar.Width - lane.Width), 0, 0.5);
                else Assert.InRange(bar.Width, 0, 0.5);
            }
            var zero = Tree.Bounds(Tree.Named<TextBlock>(win, "OverviewAgeAxisZero"), win);
            var maximum = Tree.Bounds(Tree.Named<TextBlock>(win, "OverviewAgeAxisMaximum"), win);
            Assert.True(lang == Lang.En ? zero.X < maximum.X : zero.X > maximum.X);
        }
        finally { win.Close(); }
    }

    [Fact]
    public void Age_summary_includes_exact_seven_and_thirty_day_boundaries()
    {
        using var w = new Workspace();
        SeedEmptyDepartmentExceptions(w, 5);
        WithSqlite(w.Db, "UPDATE pam_exception SET scanned_at=datetime('now', CASE tag " +
            "WHEN 'TEST-AGE-00' THEN '-12 hours' WHEN 'TEST-AGE-01' THEN '-180 hours' " +
            "WHEN 'TEST-AGE-02' THEN '-204 hours' WHEN 'TEST-AGE-03' THEN '-732 hours' " +
            "ELSE '-756 hours' END) WHERE department='FIRE'");
        using var s = w.As(PamSeed.Inv1);
        var buckets = s.PamExceptionAge(C, "FIRE").ToDictionary(r => r["bucket"], r => r.Long("n"));
        Assert.Equal(2, buckets["0-7"]);
        Assert.Equal(2, buckets["8-30"]);
        Assert.Equal(1, buckets[">30"]);
        Assert.Empty(s.PamExceptionAge(C, "ENV"));
    }

    [Fact]
    public void Oldest_pages_use_timestamp_and_id_so_equal_timestamps_have_no_gaps()
    {
        using var w = new Workspace();
        SeedEmptyDepartmentExceptions(w, 5);
        WithSqlite(w.Db, "UPDATE pam_exception SET scanned_at='2026-01-01T00:00:00.000Z' WHERE department='FIRE'");
        using var s = w.As(PamSeed.Inv1);
        var first = s.PamOldestExceptions(C, "FIRE", 2);
        Assert.Equal(2, first.Count);
        var second = s.PamOldestExceptions(C, "FIRE", 2, first[^1]["scanned_at"], first[^1].Id);
        Assert.Equal(2, second.Count);
        var third = s.PamOldestExceptions(C, "FIRE", 2, second[^1]["scanned_at"], second[^1].Id);
        Assert.Single(third);
        Assert.Empty(s.PamOldestExceptions(C, "FIRE", 2, third[^1]["scanned_at"], third[^1].Id));
        var ids = first.Concat(second).Concat(third).Select(r => r.Id).ToArray();
        Assert.Equal(ids.OrderBy(id => id).ToArray(), ids);
        Assert.Equal(5, ids.Distinct().Count());
        Assert.Empty(s.PamOldestExceptions(C, "ENV"));
    }

    private static void SeedEmptyDepartmentExceptions(Workspace w, int count)
    {
        PamSeed.Seed(w, session: false);
        using (var admin = w.As(Workspace.Admin))
        {
            admin.PamMemberAdd(C, "FIRE", PamSeed.Inv1, "inventory");
            admin.PamLocationAdd(C, "1.FI.01.001", "TEST", "FIRE", PamSeed.CustA);
        }
        using var s = w.As(PamSeed.Inv1);
        var session = s.PamSessionOpen(C, "1.FI.01.001");
        for (var i = 0; i < count; i++) s.PamScan(C, session, $"TEST-AGE-{i:D2}", "test");
        s.PamSessionClose(C, session);
    }

    // Only the historical timestamps of this disposable fixture need a raw write; all rows
    // are created by the real core workflow. Use the same OS SQLite library as the C core.
    private static void WithSqlite(string path, string sql)
    {
        var windows = OperatingSystem.IsWindows();
        var result = windows ? Sqlite.OpenWindows(path, out var db) : Sqlite.OpenUnix(path, out db);
        Assert.Equal(0, result);
        try { Assert.Equal(0, windows ? Sqlite.ExecWindows(db, sql, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero) : Sqlite.ExecUnix(db, sql, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero)); }
        finally { Assert.Equal(0, windows ? Sqlite.CloseWindows(db) : Sqlite.CloseUnix(db)); }
    }

    private static class Sqlite
    {
        [DllImport("sqlite3", EntryPoint = "sqlite3_open", CallingConvention = CallingConvention.Cdecl)]
        internal static extern int OpenUnix([MarshalAs(UnmanagedType.LPUTF8Str)] string path, out IntPtr db);
        [DllImport("sqlite3", EntryPoint = "sqlite3_exec", CallingConvention = CallingConvention.Cdecl)]
        internal static extern int ExecUnix(IntPtr db, [MarshalAs(UnmanagedType.LPUTF8Str)] string sql, IntPtr callback, IntPtr argument, IntPtr error);
        [DllImport("sqlite3", EntryPoint = "sqlite3_close", CallingConvention = CallingConvention.Cdecl)]
        internal static extern int CloseUnix(IntPtr db);
        [DllImport("winsqlite3", EntryPoint = "sqlite3_open", CallingConvention = CallingConvention.Cdecl)]
        internal static extern int OpenWindows([MarshalAs(UnmanagedType.LPUTF8Str)] string path, out IntPtr db);
        [DllImport("winsqlite3", EntryPoint = "sqlite3_exec", CallingConvention = CallingConvention.Cdecl)]
        internal static extern int ExecWindows(IntPtr db, [MarshalAs(UnmanagedType.LPUTF8Str)] string sql, IntPtr callback, IntPtr argument, IntPtr error);
        [DllImport("winsqlite3", EntryPoint = "sqlite3_close", CallingConvention = CallingConvention.Cdecl)]
        internal static extern int CloseWindows(IntPtr db);
    }
}
