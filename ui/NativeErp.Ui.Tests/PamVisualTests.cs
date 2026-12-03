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

public class PamVisualTests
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
        throw new TimeoutException("PAM visual state did not load");
    }

    internal static long AwaitingTransfer(Workspace w)
    {
        using var requester = w.As(PamSeed.Inv1);
        var id = requester.PamTransferCreate(Workspace.Company, "KU080158", PamSeed.RoomB, "PERMANENT", "TEST room reassigned", "");
        using var origin = w.As(PamSeed.CustA);
        origin.PamTransferDecide(Workspace.Company, id, true, "");
        return id;
    }

    private static Color Token(Control owner, string key) => ((ISolidColorBrush)owner.FindResource(owner.ActualThemeVariant, key)!).Color;

    private static void Status(Border status, string state, string token)
    {
        Assert.Equal(Token(status, "Surface"), ((ISolidColorBrush)status.Background!).Color);
        var label = Assert.Single(status.GetVisualDescendants().OfType<TextBlock>());
        Assert.Equal(Loc.T("pam.v." + state), label.Text);
        Assert.Equal(Token(status, token), ((ISolidColorBrush)label.Foreground!).Color);
        var icon = Assert.Single(status.GetVisualDescendants().OfType<Avalonia.Controls.Shapes.Path>());
        Assert.Equal(Token(status, token), ((ISolidColorBrush)icon.Fill!).Color);
        Assert.NotNull(ToolTip.GetTip(label));
    }

    [AvaloniaTheory]
    [InlineData(Lang.En)]
    [InlineData(Lang.Ar)]
    public void Queue_and_approval_states_have_an_icon_and_label_on_a_safe_surface(Lang lang)
    {
        using var w = new Workspace();
        using var preferences = new PreferenceScope(w.Dir, compact: true);
        PamSeed.Seed(w, session: false);
        var transfer = AwaitingTransfer(w);
        var win = Shots.Open(w, lang, ThemeVariant.Light, Workspace.Viewer);
        try
        {
            win.Navigate(Page.Assets);
            win.PamSelectQueue("awaiting");
            Load(win);
            var row = Tree.Named<Border>(win, "PamRow-" + transfer);
            var state = Assert.Single(row.GetVisualDescendants().OfType<Border>(), b => b.Classes.Contains("pam-status"));
            Status(state, "SUBMITTED", "Warning");
            Assert.Equal(28, row.Bounds.Height);
            _ = win.PamSelect(transfer);
            Load(win);
            var sides = Tree.Named<StackPanel>(win, "PamActions").GetVisualDescendants().OfType<Border>()
                .Where(b => b.Classes.Contains("pam-status")).ToArray();
            Assert.Equal(2, sides.Length);
            Status(sides[0], "APPROVED", "Success");
            Status(sides[1], "PENDING", "Warning");
            Assert.False(Tree.Named<Button>(win, "ApproveTransfer").IsEnabled);
            Assert.Equal(Loc.T("reason.role"), Tree.Named<TextBlock>(win, "ApproveTransferReason").Text);
        }
        finally { win.Close(); }
    }

    private static void RecordItem(ComboBox selector, string value)
    {
        Assert.Equal(FlowDirection.RightToLeft, selector.FlowDirection);
        var item = Assert.Single(selector.GetVisualDescendants().OfType<TextBlock>(), t => t.Text == value);
        Assert.Equal(FlowDirection.LeftToRight, item.FlowDirection);
        Assert.Equal((FontFamily)Application.Current!.FindResource("MonoFont")!, item.FontFamily);
        Assert.Equal(value, ToolTip.GetTip(item));
    }

    [AvaloniaFact]
    public void Arabic_record_selectors_keep_values_ltr_mono_and_roles_localized()
    {
        using var w = new Workspace();
        using var preferences = new PreferenceScope(w.Dir);
        PamSeed.Seed(w, session: false);
        var win = Shots.Open(w, Lang.Ar, ThemeVariant.Light, Workspace.Admin);
        try
        {
            win.Navigate(Page.Assets);
            win.PamSelectQueue("session");
            win.PamSelectDepartment("ENV");
            Load(win);
            using var reader = w.As(Workspace.Admin);
            RecordItem(Tree.Named<ComboBox>(win, "PamDepartment"), reader.PamDepartments(Workspace.Company).Single(d => d.Code == "ENV").Name);
            RecordItem(Tree.Named<ComboBox>(win, "SessionLocation"), PamSeed.RoomB);

            win.PamSelectQueue("register");
            Load(win);
            _ = win.PamSelect(win.PamRows.Single(r => r["tag"] == "KU080158").Id);
            Load(win);
            var destination = Tree.Named<ComboBox>(win, "TransferTo");
            destination.SelectedIndex = 0;
            Shots.Settle();
            RecordItem(destination, PamSeed.RoomB);

            win.PamSelectQueue("workspace");
            Load(win);
            win.PamWorkspaceAction("member");
            Shots.Settle();
            var roles = Tree.Named<ComboBox>(win, "MemberRole");
            Assert.Equal(Loc.T("pam.role.viewer"), roles.SelectedItem);
            Assert.DoesNotContain("pam.role.", roles.SelectedItem!.ToString());
            win.PamSelectDepartment("");
            Load(win);
            Assert.Equal(Loc.T("pam.dept.all"), Tree.Named<ComboBox>(win, "PamDepartment").SelectedItem);
        }
        finally { win.Close(); }
    }
}
