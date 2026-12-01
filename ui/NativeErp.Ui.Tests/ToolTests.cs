using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Styling;
using NativeErp.Ui.Core;
using NativeErp.Ui.Views;
using SkiaSharp;
using Xunit;
using Xunit.Abstractions;

namespace NativeErp.Ui.Tests;

/// <summary>The windows_desktop checks for the document tools: PDF inspector window, real PDF
/// page has selectable objects, image processing window.</summary>
public class ToolTests(ITestOutputHelper log)
{
    /// <summary>Writes a real two-page PDF (Helvetica text objects, valid xref) for PDFium to parse.</summary>
    public static string WritePdf(string dir)
    {
        var path = Path.Combine(dir, "TEST-document.pdf");
        var objects = new List<string>
        {
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R 6 0 R] /Count 2 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /F1 5 0 R >> >> /Contents 4 0 R >>",
            Stream("BT /F1 24 Tf 72 760 Td (TEST invoice INV-0001) Tj ET\nBT /F1 12 Tf 72 720 Td (Amount due 1,250.00 SAR) Tj ET"),
            "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /F1 5 0 R >> >> /Contents 7 0 R >>",
            Stream("BT /F1 12 Tf 72 760 Td (TEST second page) Tj ET"),
        };
        var sb = new StringBuilder("%PDF-1.4\n");
        var offsets = new List<int>();
        for (int i = 0; i < objects.Count; i++)
        {
            offsets.Add(Encoding.ASCII.GetByteCount(sb.ToString()));
            sb.Append($"{i + 1} 0 obj\n{objects[i]}\nendobj\n");
        }
        var xref = Encoding.ASCII.GetByteCount(sb.ToString());
        sb.Append($"xref\n0 {objects.Count + 1}\n0000000000 65535 f \n");
        foreach (var o in offsets) sb.Append($"{o:D10} 00000 n \n");
        sb.Append($"trailer\n<< /Size {objects.Count + 1} /Root 1 0 R >>\nstartxref\n{xref}\n%%EOF\n");
        File.WriteAllText(path, sb.ToString(), Encoding.ASCII);
        return path;

        static string Stream(string content) => $"<< /Length {Encoding.ASCII.GetByteCount(content)} >>\nstream\n{content}\nendstream";
    }

    public static string WritePng(string dir, int width, int height)
    {
        var path = Path.Combine(dir, "TEST-image.png");
        using var bmp = new SKBitmap(width, height);
        using (var c = new SKCanvas(bmp))
        {
            c.Clear(SKColors.White);
            using var paint = new SKPaint { Color = new SKColor(0x16, 0x68, 0xDC) };
            c.DrawRect(0, 0, width / 2f, height / 3f, paint); // top-left block marks orientation
        }
        using var data = bmp.Encode(SKEncodedImageFormat.Png, 100);
        File.WriteAllBytes(path, data.ToArray());
        return path;
    }

    [AvaloniaFact]
    public void PDF_inspector_window_and_real_PDF_page_has_selectable_objects()
    {
        using var w = new Workspace();
        var main = Shots.Open(w, Lang.En, ThemeVariant.Light);
        var pdf = main.OpenPdf(WritePdf(w.Dir))!;
        Assert.NotNull(pdf);
        Shots.Settle();
        Assert.True(Tree.Has(pdf, "PdfPage"), "PDF inspector window");
        var items = pdf.Objects.ItemsSource!.Cast<PdfTextObject>().ToList();
        Assert.Equal(2, items.Count);
        Assert.Contains(items, o => o.Text == "TEST invoice INV-0001");
        pdf.Objects.SelectedIndex = 0;
        Shots.Settle();
        var outline = Tree.Named<Avalonia.Controls.Shapes.Rectangle>(pdf, "SelectionOutline");
        Assert.True(outline.IsVisible && outline.Width > 100, "selecting an object outlines it on the page");
        Click(pdf, "PdfNext");
        Assert.Equal(1, pdf.PageIndex);
        Assert.Single(pdf.Objects.ItemsSource!.Cast<PdfTextObject>());
        Click(pdf, "PdfPrev");
        pdf.Objects.SelectedIndex = 0;
        Shots.Settle();
        log.WriteLine(string.Join(" | ", items.Select(o => $"#{o.Index} '{o.Text}' {o.Left:F0},{o.Bottom:F0}-{o.Right:F0},{o.Top:F0}")));
        pdf.Close();
        main.Close();
    }

    [AvaloniaFact]
    public void Image_processing_window_rotates_flips_resizes_and_saves_a_new_file()
    {
        using var w = new Workspace();
        var main = Shots.Open(w, Lang.En, ThemeVariant.Light);
        var source = WritePng(w.Dir, 400, 300);
        var img = main.OpenImage(source)!;
        Shots.Settle();
        Assert.True(Tree.Has(img, "ImageView"), "image processing window");
        Click(img, "ImageRotate");
        Assert.Equal((300, 400), (img.Current.Width, img.Current.Height));
        Click(img, "ImageFlip");
        Tree.Named<TextBox>(img, "ImageWidth").Text = "150";
        Click(img, "ImageResize");
        Assert.Equal((150, 200), (img.Current.Width, img.Current.Height));
        var output = Path.Combine(w.Dir, "TEST-output.png");
        Assert.True(img.SavePng(output));
        Assert.False(img.SavePng(output), "an existing file is never overwritten");
        Assert.False(img.SavePng(source));
        using var saved = SKBitmap.Decode(output);
        Assert.Equal((150, 200), (saved.Width, saved.Height));
        Assert.Equal(400, SKBitmap.Decode(source).Width);
        // Rotated 90° clockwise then mirrored: the blue block that was top-left is now top-left again.
        var corner = saved.GetPixel(5, 5);
        Assert.True(corner.Blue > 200 && corner.Red < 60, $"corner pixel {corner}");
        img.Close();
        main.Close();
    }

    private static void Click(Window win, string name)
    {
        Tree.Named<Button>(win, name).RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
        Shots.Settle();
    }
}
