using System;
using System.Collections.Generic;
using System.Linq;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Media.TextFormatting;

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

    /// <summary>Simple stroke icons used in navigation. Geometry is vector-only; colour comes from theme tokens.</summary>
    public static Control Icon(string name, string brush = "ChromeMuted", double size = 16)
    {
        var data = name switch
        {
            "home" => "M2 8 L8 2 L14 8 M4 7 V14 H12 V7",
            "sheet" => "M2 2 H14 V14 H2 Z M2 6 H14 M2 10 H14 M6 2 V14 M10 2 V14",
            "purchasing" => "M2 3 H4 L6 11 H13 L15 5 H5 M6 14 A1 1 0 1 0 6.1 14 M12 14 A1 1 0 1 0 12.1 14",
            "accounts" => "M4 1 H12 V15 H4 Z M6 4 H10 M6 7 H10 M6 10 H8 M10 10 H10.1",
            "assets" => "M2 2 H8 L14 8 L8 14 L2 8 Z M5 5 H5.1",
            "pdf" => "M3 1 H10 L14 5 V15 H3 Z M10 1 V5 H14 M5 10 H12 M5 13 H10",
            "image" => "M2 3 H14 V13 H2 Z M4 11 L7 8 L9 10 L11 7 L14 11 M5 5 A1 1 0 1 0 5.1 5",
            "docs" => "M1 4 H6 L8 6 H15 V14 H1 Z M4 9 H12 M4 11.5 H10",
            _ => "M8 2 A6 6 0 1 0 8 14 A6 6 0 1 0 8 2",
        };
        return new Avalonia.Controls.Shapes.Path
        {
            Data = StreamGeometry.Parse(data), Width = size, Height = size, Stretch = Stretch.Uniform,
            StrokeThickness = 1.4,
        }.Brush(Avalonia.Controls.Shapes.Shape.StrokeProperty, brush);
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

    public readonly record struct ColumnSpec(GridLength Width, double Min);

    public static Grid Columns(IReadOnlyList<ColumnSpec> columns)
    {
        var g = new Grid();
        foreach (var c in columns) g.ColumnDefinitions.Add(new ColumnDefinition(c.Width) { MinWidth = c.Min });
        return g;
    }

    /// <summary>Column widths sized from the header text in the current language: a fixed column grows to
    /// hold the header's longest word, a star column gets it as its minimum. Headers wrap between words,
    /// so no header is ever cut.</summary>
    public static ColumnSpec[] Fit(IReadOnlyList<string> headerKeys, IReadOnlyList<GridLength> widths)
    {
        var result = new ColumnSpec[widths.Count];
        for (int i = 0; i < widths.Count; i++)
        {
            var need = Math.Ceiling(LongestWord(Loc.T(headerKeys[i]), 11, FontWeight.SemiBold) + 2 * Sp(3) + 2);
            var w = widths[i];
            result[i] = w.IsAbsolute ? new ColumnSpec(new GridLength(Math.Max(w.Value, need)), 0) : new ColumnSpec(w, need);
        }
        return result;
    }

    public static double LongestWord(string text, double size, FontWeight weight)
    {
        var family = (FontFamily)Application.Current!.FindResource("UiFont")!;
        var typeface = new Typeface(family, FontStyle.Normal, weight);
        return text.Split(' ', StringSplitOptions.RemoveEmptyEntries)
            .Select(word => { using var l = new TextLayout(word, typeface, size, null); return l.WidthIncludingTrailingWhitespace; })
            .DefaultIfEmpty(0).Max();
    }

    /// <summary>A header cell: full text, wrapped between words, aligned with its column's values.</summary>
    public static TextBlock HeaderCell(string text, int column, bool numeric)
    {
        var t = new TextBlock
        {
            Text = text, FontSize = 11, FontWeight = FontWeight.SemiBold, TextWrapping = TextWrapping.Wrap,
            VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(Sp(3), Sp(1)),
            TextAlignment = numeric ? TextAlignment.End : TextAlignment.Start,
        };
        t.Classes.Add("head");
        Grid.SetColumn(t, column);
        return t.Brush(TextBlock.ForegroundProperty, "TextSecondary");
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
