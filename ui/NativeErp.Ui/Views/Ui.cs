using System;
using System.Collections.Generic;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;

namespace NativeErp.Ui.Views;

/// <summary>Small builders so every view reads its colours, spacing and sizes from Theme/Tokens.axaml.</summary>
internal static class Ui
{
    public static double TokenSize(string key) => (double)Application.Current!.FindResource(key)!;
    public static CornerRadius Radius(string key) => (CornerRadius)Application.Current!.FindResource(key)!;
    public static Thickness Insets(string key) => (Thickness)Application.Current!.FindResource(key)!;
    public static double Sp(int steps) => steps * TokenSize("Space1");
    public static double TypeSize(double size) => TokenSize(size switch
    {
        11 => "TypeCaption", 14 => "TypeBody", 18 => "TypeSubtitle", 22 => "TypeTitle", 27 => "TypeDisplay",
        _ => throw new ArgumentOutOfRangeException(nameof(size), "Use the theme type scale."),
    });

    public static T Brush<T>(this T c, AvaloniaProperty property, string token) where T : Control
    {
        c.Bind(property, c.GetResourceObservable(token));
        return c;
    }

    public static TextBlock Text(string text, double size = 14, string brush = "TextPrimary",
                                 FontWeight weight = FontWeight.Normal, string? name = null)
    {
        var t = new TextBlock { Text = text, FontSize = TypeSize(size), FontWeight = weight, TextWrapping = TextWrapping.Wrap };
        if (name != null) t.Name = name;
        return t.Brush(TextBlock.ForegroundProperty, brush);
    }

    /// <summary>Simple stroke icons used in navigation. Geometry is vector-only; colour comes from theme tokens.</summary>
    public static Control Icon(string name, string brush = "ChromeMuted", double? size = null)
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
            _ => "M8 2 A6 6 0 1 0 8 14 A6 6 0 1 0 8 2",
        };
        return new Avalonia.Controls.Shapes.Path
        {
            Data = StreamGeometry.Parse(data), Width = size ?? TokenSize("IconSize"), Height = size ?? TokenSize("IconSize"), Stretch = Stretch.Uniform,
            StrokeThickness = TokenSize("IconStroke"),
        }.Brush(Avalonia.Controls.Shapes.Shape.StrokeProperty, brush);
    }

    public static Border Card(Control child, string? name = null, double? padding = null)
    {
        var b = new Border
        {
            Child = child, Padding = padding.HasValue ? new Thickness(padding.Value) : Insets("SurfacePadding"),
            CornerRadius = Radius(padding == 0 ? "RadiusTable" : "Radius"), BorderThickness = Insets("HairlineThickness"),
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
        var card = Card(s, name, Sp(8));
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
            Text = text, FontSize = TypeSize(size), FontWeight = weight, TextTrimming = TextTrimming.CharacterEllipsis,
            LineHeight = size == 14 ? TokenSize("BodyLineHeight") : double.NaN,
            VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(Sp(3), 0),
            TextAlignment = numeric ? TextAlignment.Right : TextAlignment.Left,
        };
        if (numeric)
        {
            // Amounts and codes are left-to-right runs inside Arabic layouts.
            t.FlowDirection = FlowDirection.LeftToRight;
            t.FontFamily = (FontFamily)Application.Current!.FindResource("MonoFont")!;
            t.TextAlignment = Loc.Current == Lang.Ar ? TextAlignment.Left : TextAlignment.Right;
        }
        if (text.Length > 0) ToolTip.SetTip(t, text); // full text stays reachable when a narrow column trims it
        Grid.SetColumn(t, column);
        return t.Brush(TextBlock.ForegroundProperty, brush);
    }
}
