using System;
using System.Globalization;
using System.Linq;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Shapes;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using NativeErp.Ui.Core;
using SkiaSharp;
using static NativeErp.Ui.Views.Ui;

namespace NativeErp.Ui.Views;

/// <summary>PDF inspector: renders a page through PDFium and lists its text objects; selecting
/// one outlines it on the page. Read-only.</summary>
public sealed class PdfWindow : Window
{
    private readonly PdfFile _pdf;
    private int _page;
    public ListBox Objects { get; private set; } = new();
    public int PageIndex => _page;

    public PdfWindow(string path)
    {
        _pdf = new PdfFile(path);
        Title = Loc.T("tools.pdf") + " · " + System.IO.Path.GetFileName(path);
        Width = 1100;
        Height = 800;
        FlowDirection = Loc.Current == Lang.Ar ? FlowDirection.RightToLeft : FlowDirection.LeftToRight;
        FontFamily = (FontFamily)Application.Current!.FindResource("UiFont")!;
        this.Brush(BackgroundProperty, "Canvas");
        Closed += (_, _) => _pdf.Dispose();
        Show(0);
    }

    public void Show(int page)
    {
        _page = Math.Clamp(page, 0, Math.Max(0, _pdf.Pages - 1));
        var (w, h) = _pdf.Size(_page);
        const double scale = 96.0 / 72.0; // points to device-independent pixels
        int pw = Math.Max(1, (int)Math.Ceiling(w * scale)), ph = Math.Max(1, (int)Math.Ceiling(h * scale));
        var bitmap = new WriteableBitmap(new PixelSize(pw, ph), new Vector(96, 96), PixelFormat.Bgra8888, AlphaFormat.Premul);
        using (var fb = bitmap.Lock()) _pdf.Render(_page, pw, ph, fb.Address, fb.RowBytes);

        var canvas = new Canvas { Width = pw, Height = ph, Name = "PdfPage", FlowDirection = FlowDirection.LeftToRight };
        canvas.Children.Add(new Image { Source = bitmap, Width = pw, Height = ph });
        var outline = new Rectangle { StrokeThickness = 2, IsVisible = false, Name = "SelectionOutline" };
        outline.Bind(Shape.StrokeProperty, outline.GetResourceObservable("Accent"));
        canvas.Children.Add(outline);

        var objects = _pdf.Objects(_page);
        Objects = new ListBox
        {
            Name = "PdfObjects", ItemsSource = objects, Classes = { "table" },
            ItemTemplate = new Avalonia.Controls.Templates.FuncDataTemplate<PdfTextObject>((o, _) => o == null ? new Panel() :
                new Border
                {
                    Padding = new Thickness(Sp(3), Sp(2)),
                    Child = Stack(Sp(1), Text(o.Text, 14, "TextPrimary"),
                        Ltr(Text($"#{o.Index} · {o.Left:F0},{o.Bottom:F0} – {o.Right:F0},{o.Top:F0} pt", 11, "TextSecondary"))),
                }),
        };
        Objects.SelectionChanged += (_, _) =>
        {
            if (Objects.SelectedItem is not PdfTextObject o) { outline.IsVisible = false; return; }
            // PDF space has its origin at the bottom left.
            Canvas.SetLeft(outline, o.Left * scale - 2);
            Canvas.SetTop(outline, (h - o.Top) * scale - 2);
            outline.Width = (o.Right - o.Left) * scale + 4;
            outline.Height = (o.Top - o.Bottom) * scale + 4;
            outline.IsVisible = true;
        };

        var prev = Button(Loc.T("pdf.prev"), "secondary", "PdfPrev");
        var next = Button(Loc.T("pdf.next"), "secondary", "PdfNext");
        prev.IsEnabled = _page > 0;
        next.IsEnabled = _page < _pdf.Pages - 1;
        prev.Click += (_, _) => Show(_page - 1);
        next.Click += (_, _) => Show(_page + 1);
        var pageLabel = Text(Loc.T("pdf.page", _page + 1, _pdf.Pages), 14, "TextSecondary", name: "PdfPageLabel");
        pageLabel.VerticalAlignment = VerticalAlignment.Center;
        var bar = Row(Sp(2), prev, next, pageLabel);

        var side = new Grid { RowDefinitions = new RowDefinitions("Auto,*") };
        var heading = Text(Loc.T("pdf.objects"), 18, "TextPrimary", FontWeight.SemiBold);
        heading.Margin = new Thickness(Sp(3), Sp(3));
        side.Children.Add(heading);
        Control list = objects.Count > 0 ? Objects : Text(Loc.T("pdf.none"), 14, "TextSecondary", name: "PdfNoObjects");
        list.Margin = new Thickness(Sp(1), 0);
        Grid.SetRow(list, 1);
        side.Children.Add(list);

        var body = new Grid { ColumnDefinitions = new ColumnDefinitions("*,16,320"), RowDefinitions = new RowDefinitions("Auto,*"), Margin = new Thickness(Sp(6)) };
        bar.Margin = new Thickness(0, 0, 0, Sp(4));
        body.Children.Add(bar);
        var pageView = new ScrollViewer { Content = Card(canvas, "PdfPageCard", 0), HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto };
        Grid.SetRow(pageView, 1);
        body.Children.Add(pageView);
        var sideCard = Card(side, "PdfObjectsCard", 0);
        Grid.SetRow(sideCard, 1);
        Grid.SetColumn(sideCard, 2);
        body.Children.Add(sideCard);
        Content = body;
    }

    private static TextBlock Ltr(TextBlock t) { t.FlowDirection = FlowDirection.LeftToRight; return t; }
}

/// <summary>Image processing: rotate, flip and resize with Skia, then save a new PNG.
/// The source file is never overwritten.</summary>
public sealed class ImageWindow : Window
{
    private SKBitmap _image;
    private readonly Image _view = new() { Name = "ImageView", Stretch = Stretch.Uniform };
    private readonly TextBlock _size = Text("", 14, "TextSecondary", name: "ImageSize");
    public SKBitmap Current => _image;

    public ImageWindow(string path)
    {
        _image = SKBitmap.Decode(path) ?? throw new InvalidOperationException("IMAGE_DECODE_FAILED");
        Title = Loc.T("tools.image") + " · " + System.IO.Path.GetFileName(path);
        Width = 1000;
        Height = 760;
        FlowDirection = Loc.Current == Lang.Ar ? FlowDirection.RightToLeft : FlowDirection.LeftToRight;
        FontFamily = (FontFamily)Application.Current!.FindResource("UiFont")!;
        this.Brush(BackgroundProperty, "Canvas");

        var rotate = Button(Loc.T("image.rotate"), "secondary", "ImageRotate");
        var flip = Button(Loc.T("image.flip"), "secondary", "ImageFlip");
        var width = new TextBox { Name = "ImageWidth", Width = 120, FlowDirection = FlowDirection.LeftToRight };
        var resize = Button(Loc.T("image.resize"), "secondary", "ImageResize");
        rotate.Click += (_, _) => Rotate();
        flip.Click += (_, _) => Flip();
        resize.Click += (_, _) => { if (int.TryParse(width.Text, NumberStyles.None, CultureInfo.InvariantCulture, out var w)) Resize(w); };
        var widthLabel = Text(Loc.T("image.width"), 11, "TextSecondary", FontWeight.SemiBold);
        widthLabel.VerticalAlignment = _size.VerticalAlignment = VerticalAlignment.Center;
        // Fixed widths keep the toolbar's geometry identical in English and Arabic.
        rotate.Width = 120; flip.Width = 96; resize.Width = 120; widthLabel.Width = 96;
        foreach (var b in new[] { rotate, flip, resize }) b.HorizontalContentAlignment = HorizontalAlignment.Center;
        var bar = Row(Sp(2), rotate, flip, widthLabel, width, resize, _size);
        bar.Margin = new Thickness(0, 0, 0, Sp(4));
        var body = new Grid { RowDefinitions = new RowDefinitions("Auto,*"), Margin = new Thickness(Sp(6)) };
        body.Children.Add(bar);
        var card = Card(_view, "ImageCard");
        Grid.SetRow(card, 1);
        body.Children.Add(card);
        Content = body;
        Refresh();
    }

    private void Replace(SKBitmap next) { _image.Dispose(); _image = next; Refresh(); }

    public void Rotate()
    {
        var r = new SKBitmap(_image.Height, _image.Width, _image.ColorType, _image.AlphaType);
        using (var c = new SKCanvas(r))
        {
            c.Translate(r.Width, 0);
            c.RotateDegrees(90);
            c.DrawBitmap(_image, 0, 0);
        }
        Replace(r);
    }

    public void Flip()
    {
        var r = new SKBitmap(_image.Width, _image.Height, _image.ColorType, _image.AlphaType);
        using (var c = new SKCanvas(r))
        {
            c.Scale(-1, 1, _image.Width / 2f, 0);
            c.DrawBitmap(_image, 0, 0);
        }
        Replace(r);
    }

    /// <summary>Resizes to <paramref name="width"/> px, keeping the aspect ratio. Width is capped at 16,000 px.</summary>
    public bool Resize(int width)
    {
        if (width < 1 || width > 16_000) return false;
        var height = Math.Max(1, (int)((long)_image.Height * width / _image.Width));
        var r = _image.Resize(new SKImageInfo(width, height, _image.ColorType, _image.AlphaType), SKFilterQuality.Medium);
        if (r == null) return false;
        Replace(r);
        return true;
    }

    /// <summary>Writes a new PNG; refuses to overwrite an existing file.</summary>
    public bool SavePng(string path)
    {
        if (System.IO.File.Exists(path)) return false;
        using var data = _image.Encode(SKEncodedImageFormat.Png, 100);
        using var f = System.IO.File.Open(path, System.IO.FileMode.CreateNew);
        data.SaveTo(f);
        return true;
    }

    private void Refresh()
    {
        using var data = _image.Encode(SKEncodedImageFormat.Png, 100);
        using var stream = data.AsStream();
        _view.Source = new Bitmap(stream);
        _size.Text = Loc.T("image.size", _image.Width, _image.Height);
    }
}
