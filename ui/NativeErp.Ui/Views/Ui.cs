using System.Collections.Generic;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;

namespace NativeErp.Ui.Views;

/// <summary>Small builders so every view reads its colours, spacing and sizes from Theme/Tokens.axaml.</summary>
internal static class Ui
{
    public static double Sp(int steps) => steps * 4; // 4 px grid

    public static T Brush<T>(this T c, AvaloniaProperty property, string token) where T : Control
    {
        c.Bind(property, c.GetResourceObservable(token));
        return c;
    }

    public static TextBlock Text(string text, double size = 14, string brush = "TextPrimary",
                                 FontWeight weight = FontWeight.Normal, string? name = null)
    {
        var t = new TextBlock { Text = text, FontSize = size, FontWeight = weight, TextWrapping = TextWrapping.Wrap };
        if (name != null) t.Name = name;
        return t.Brush(TextBlock.ForegroundProperty, brush);
    }

    public static Border Card(Control child, string? name = null, double padding = 16)
    {
        var b = new Border
        {
            Child = child, Padding = new Thickness(padding), CornerRadius = new CornerRadius(4),
            BorderThickness = new Thickness(1),
        };
        if (name != null) b.Name = name;
        return b.Brush(Border.BackgroundProperty, "Surface").Brush(Border.BorderBrushProperty, "Border");
    }

    public static Button Button(string text, string cls, string? name = null)
    {
        var b = new Button { Content = text };
        b.Classes.Add(cls);
        if (name != null) b.Name = name;
        return b;
    }

    public static StackPanel Stack(double spacing, params Control[] children)
    {
        var s = new StackPanel { Spacing = spacing };
        s.Children.AddRange(children);
        return s;
    }

    public static StackPanel Row(double spacing, params Control[] children)
    {
        var s = new StackPanel { Spacing = spacing, Orientation = Orientation.Horizontal };
        s.Children.AddRange(children);
        return s;
    }

    public static Control Field(string label, TextBox box, string? name = null)
    {
        if (name != null) box.Name = name;
        return Stack(Sp(1), Text(label, 11, "TextSecondary", FontWeight.SemiBold), box);
    }

    /// <summary>Empty state: what is missing and the one action that fixes it.</summary>
    public static Border Empty(string title, string body, Button? action, string name)
    {
        var s = Stack(Sp(2), Text(title, 22, "TextPrimary", FontWeight.SemiBold), Text(body, 14, "TextSecondary"));
        if (action != null)
        {
            action.Margin = new Thickness(0, Sp(2), 0, 0);
            action.HorizontalAlignment = HorizontalAlignment.Left;
            s.Children.Add(action);
        }
        s.MaxWidth = 640;
        s.HorizontalAlignment = HorizontalAlignment.Left;
        var card = Card(s, name, 32);
        card.HorizontalAlignment = HorizontalAlignment.Stretch;
        return card;
    }

    /// <summary>Table columns: fixed widths with one star column; header and rows share them.</summary>
    public static Grid Columns(IReadOnlyList<GridLength> widths)
    {
        var g = new Grid();
        foreach (var w in widths) g.ColumnDefinitions.Add(new ColumnDefinition(w));
        return g;
    }

    public static TextBlock Cell(string text, int column, bool numeric = false, string brush = "TextPrimary",
                                 FontWeight weight = FontWeight.Normal, double size = 14)
    {
        var t = new TextBlock
        {
            Text = text, FontSize = size, FontWeight = weight, TextTrimming = TextTrimming.CharacterEllipsis,
            VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(Sp(3), 0),
            TextAlignment = numeric ? TextAlignment.Right : TextAlignment.Left,
        };
        if (numeric)
        {
            // Amounts and codes are left-to-right runs inside Arabic layouts.
            t.FlowDirection = FlowDirection.LeftToRight;
            t.TextAlignment = Loc.Current == Lang.Ar ? TextAlignment.Left : TextAlignment.Right;
        }
        if (!numeric && text.Length > 0) ToolTip.SetTip(t, text); // full text stays reachable when a narrow column trims it
        Grid.SetColumn(t, column);
        return t.Brush(TextBlock.ForegroundProperty, brush);
    }
}
