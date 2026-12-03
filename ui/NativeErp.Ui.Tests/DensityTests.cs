using System;
using System.Linq;
using System.Threading;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Media;
using Avalonia.Styling;
using Avalonia.VisualTree;
using NativeErp.Ui;
using Xunit;

namespace NativeErp.Ui.Tests;

internal sealed class PreferenceScope : IDisposable
{
    private readonly string? _previous = Environment.GetEnvironmentVariable("NATIVE_ERP_WORKSPACE");

    public PreferenceScope(string directory, bool compact = false)
    {
        Environment.SetEnvironmentVariable("NATIVE_ERP_WORKSPACE", directory);
        NativeErp.Ui.Workspace.SaveCompactDensity(compact);
    }

    public void Dispose() => Environment.SetEnvironmentVariable("NATIVE_ERP_WORKSPACE", _previous);
}

public class DensityTests
{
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
        throw new TimeoutException("PAM rows did not load");
    }

    private static MainWindow Open(Workspace w)
    {
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light, PamSeed.PamAdmin);
        win.Navigate(Page.Assets);
        win.PamSelectQueue("register");
        Load(win);
        return win;
    }

    private static void AssertRows(MainWindow win, double expected)
    {
        var rows = win.GetVisualDescendants().OfType<Border>()
                      .Where(b => b.Name?.StartsWith("PamRow-", StringComparison.Ordinal) == true).ToArray();
        Assert.NotEmpty(rows);
        Assert.All(rows, row => Assert.Equal(expected, row.Bounds.Height));
    }

    [AvaloniaFact]
    public void Density_rows_include_the_divider_in_exact_32_and_28_pixel_heights()
    {
        using var w = new Workspace();
        using var preferences = new PreferenceScope(w.Dir);
        PamSeed.Seed(w, session: false);
        var win = Open(w);
        try
        {
            win.SetCompactDensity(false);
            Load(win);
            AssertRows(win, 32);
            win.SetCompactDensity(true);
            Load(win);
            AssertRows(win, 28);
            Assert.Equal("compact", System.IO.File.ReadAllText(System.IO.Path.Combine(w.Dir, "density.txt")));
            win.SetCompactDensity(false);
            Load(win);
            AssertRows(win, 32);
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public void Reopened_windows_read_preferences_without_changing_existing_window_density()
    {
        using var w = new Workspace();
        using var preferences = new PreferenceScope(w.Dir);
        PamSeed.Seed(w, session: false);
        var first = Open(w);
        MainWindow? second = null;
        MainWindow? reopened = null;
        try
        {
            first.SetCompactDensity(true);
            Load(first);
            second = Open(w);
            Assert.True(second.CompactDensity);
            second.SetCompactDensity(false);
            Load(second);
            Assert.True(first.CompactDensity);
            Assert.False(second.CompactDensity);
            second.Close();
            second = null;
            reopened = Open(w);
            Assert.False(reopened.CompactDensity);
            AssertRows(reopened, 32);
        }
        finally { reopened?.Close(); second?.Close(); first.Close(); }
    }

    [AvaloniaFact]
    public void Visual_gate_keeps_text_that_overflows_its_container_and_window()
    {
        var text = new TextBlock { Name = "OverflowProbe", Text = "TEST overflow must be inspected",
                                   Width = 240, TextWrapping = TextWrapping.NoWrap };
        var border = new Border { Width = 20, Height = 40, Child = text };
        var canvas = new Canvas();
        canvas.Children.Add(border);
        Canvas.SetLeft(border, 180);
        var win = new Window { Width = 200, Height = 100, Content = canvas };
        try
        {
            win.Show();
            Shots.Settle();
            Assert.Contains(text, Tree.VisibleText(win));
            Assert.NotEmpty(ScreenTests.LayoutIssues(win));
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public void Department_members_and_both_table_headers_follow_the_exact_density()
    {
        using var w = new Workspace();
        using var preferences = new PreferenceScope(w.Dir);
        PamSeed.Seed(w, session: false);
        const string arabicUser = "TEST-أمين";
        using (var seed = w.As(Workspace.Admin))
        {
            seed.AddUser(arabicUser, arabicUser);
            seed.Grant(arabicUser, Workspace.Company, "viewer");
            seed.PamMemberAdd(Workspace.Company, "ENV", arabicUser, "viewer");
        }
        var win = Open(w);
        try
        {
            foreach (var compact in new[] { false, true })
            {
                win.SetCompactDensity(compact);
                Load(win);
                var expected = compact ? 28 : 32;
                var assetTable = Tree.Named<Grid>(win, "PamTable");
                var assetHeader = Assert.Single(assetTable.Children.OfType<Border>(), b => Grid.GetRow(b) == 1);
                Assert.Equal(expected, assetHeader.Bounds.Height);
                win.PamSelectQueue("workspace");
                Load(win);
                var members = Tree.Named<Grid>(win, "WorkspaceMembers");
                var header = Assert.Single(members.Children.OfType<Grid>(), g => Grid.GetRow(g) == 0);
                Assert.Equal(expected, header.Bounds.Height);
                var rows = win.GetVisualDescendants().OfType<Border>()
                    .Where(b => b.Name?.StartsWith("WorkspaceMemberRow-", StringComparison.Ordinal) == true).ToArray();
                Assert.NotEmpty(rows);
                Assert.All(rows, row => Assert.Equal(expected, row.Bounds.Height));
                var enteredName = Assert.Single(win.GetVisualDescendants().OfType<TextBlock>(), t => t.Text == arabicUser);
                Assert.True(enteredName.TextLayout.Height <= enteredName.Bounds.Height + 0.5,
                    $"Arabic member needs {enteredName.TextLayout.Height:F1}px inside a {enteredName.Bounds.Height:F1}px row cell");
                win.PamSelectQueue("register");
                Load(win);
            }
        }
        finally { win.Close(); }
    }

    [AvaloniaFact]
    public void Visual_gate_detects_untrimmed_text_layout_overflow_inside_a_narrow_control()
    {
        var text = new TextBlock { Text = "TEST untrimmed content exceeds the allocated width", Width = 40,
                                   TextWrapping = TextWrapping.NoWrap, TextTrimming = TextTrimming.None };
        var border = new Border { Width = 40, Height = 40, Child = text };
        var win = new Window { Width = 300, Height = 160, Content = border };
        try
        {
            win.Show();
            Shots.Settle();
            Assert.True(text.TextLayout.Width > text.Bounds.Width);
            Assert.All(text.TextLayout.TextLines, line => Assert.False(line.HasCollapsed));
            Assert.NotEmpty(ScreenTests.LayoutIssues(win));
        }
        finally { win.Close(); }
    }
}
