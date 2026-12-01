using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Headless;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Styling;
using Avalonia.Threading;
using Avalonia.VisualTree;
using NativeErp.Ui;
using NativeErp.Ui.Core;

[assembly: AvaloniaTestApplication(typeof(NativeErp.Ui.Tests.TestApp))]
[assembly: Xunit.CollectionBehavior(DisableTestParallelization = true)]

namespace NativeErp.Ui.Tests;

public static class TestApp
{
    // Real Skia rendering so frames contain shaped glyphs, not headless stubs.
    public static AppBuilder BuildAvaloniaApp() => AppBuilder.Configure<App>()
        .UseSkia()
        .WithInterFont()
        .UseHeadless(new AvaloniaHeadlessPlatformOptions { UseHeadlessDrawing = false });
}

/// <summary>A temporary workspace with its own SQLite file. Fixture rows go through the store API and use TEST- codes.</summary>
public sealed class Workspace : IDisposable
{
    public string Dir { get; } = Path.Combine(Path.GetTempPath(), "erp-ui-" + Guid.NewGuid().ToString("N"));
    public string Db => Path.Combine(Dir, "records.sqlite3");
    public Workspace() => Directory.CreateDirectory(Dir);
    public void Dispose() { try { Directory.Delete(Dir, true); } catch (IOException) { } }

    public const string Company = "TEST-CO";
    public const string Date = "2026-11-30";

    public void SeedCompany()
    {
        using var s = new ErpStore(Db);
        s.CreateCompany(Company, "مؤسسة الاختبار TEST");
    }

    public void SeedRecords()
    {
        SeedCompany();
        using var s = new ErpStore(Db);
        s.Write(Operation.Contract, Company, "TEST-C-1", "Office lease TEST", null, "4500000");
        s.Write(Operation.Activate, Company, "TEST-C-1");
        s.Write(Operation.Contract, Company, "TEST-C-2", "صيانة المعدات TEST", null, "1250050");
        s.PurchaseOrder(Company, "TEST-PO-1", "Printer paper A4 TEST", Date, "TEST-ITEM-1", 10, 12550);
        s.Receive(Company, "TEST-GRN-1", "TEST-PO-1", Date, 6);
        s.Invoice(Company, "TEST-INV-1", "TEST-PO-1", Date, 4, 12550);
    }
}

public static class Shots
{
    public static readonly string Root = FindRoot();
    public static string OutDir => Path.Combine(Root, "docs", "screens");

    private static string FindRoot()
    {
        var d = new DirectoryInfo(AppContext.BaseDirectory);
        while (d != null && !File.Exists(Path.Combine(d.FullName, "CMakeLists.txt"))) d = d.Parent;
        return d?.FullName ?? throw new InvalidOperationException("repository root not found");
    }

    public static MainWindow Open(Workspace w, Lang lang, ThemeVariant theme, int width = 1440, int height = 900)
    {
        Application.Current!.RequestedThemeVariant = theme;
        var win = new MainWindow(w.Db, lang) { Width = width, Height = height };
        win.Show();
        Settle();
        return win;
    }

    public static void Settle()
    {
        Dispatcher.UIThread.RunJobs();
        AvaloniaHeadlessPlatform.ForceRenderTimerTick();
        Dispatcher.UIThread.RunJobs();
    }

    public static WriteableBitmap Frame(Window win)
    {
        Settle();
        return win.CaptureRenderedFrame() ?? throw new InvalidOperationException("no frame");
    }

    public static string Save(Window win, string name)
    {
        Directory.CreateDirectory(OutDir);
        var path = Path.Combine(OutDir, name + ".png");
        Frame(win).Save(path);
        Manifest(path);
        return path;
    }

    private static readonly object Gate = new();
    private static void Manifest(string png)
    {
        var commit = Environment.GetEnvironmentVariable("SOURCE_COMMIT") ?? Git("rev-parse", "HEAD");
        var hash = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(png))).ToLowerInvariant();
        var manifest = Path.Combine(OutDir, "manifest.tsv");
        lock (Gate)
        {
            var lines = File.Exists(manifest) ? File.ReadAllLines(manifest).ToList() : new List<string> { "file\tsha256\tcommit" };
            lines.RemoveAll(l => l.StartsWith(Path.GetFileName(png) + "\t"));
            lines.Add($"{Path.GetFileName(png)}\t{hash}\t{commit}");
            var body = lines.Skip(1).OrderBy(l => l, StringComparer.Ordinal);
            File.WriteAllLines(manifest, new[] { lines[0] }.Concat(body));
        }
    }

    private static string Git(params string[] args)
    {
        try
        {
            var p = Process.Start(new ProcessStartInfo("git", args) { WorkingDirectory = Root, RedirectStandardOutput = true })!;
            var s = p.StandardOutput.ReadToEnd().Trim();
            p.WaitForExit();
            return s.Length > 0 ? s : "unknown";
        }
        catch (Exception) { return "unknown"; }
    }
}

/// <summary>Pixel measurements on a rendered frame: WCAG contrast from sampled colours.</summary>
public static class Pixels
{
    public readonly record struct Rgb(byte R, byte G, byte B);

    public static unsafe Rgb[] Region(WriteableBitmap bmp, PixelRect r)
    {
        using var fb = bmp.Lock();
        var list = new List<Rgb>();
        var x0 = Math.Max(0, r.X); var y0 = Math.Max(0, r.Y);
        var x1 = Math.Min(fb.Size.Width, r.Right); var y1 = Math.Min(fb.Size.Height, r.Bottom);
        for (int y = y0; y < y1; y++)
        {
            var row = (byte*)fb.Address + y * fb.RowBytes;
            for (int x = x0; x < x1; x++)
            {
                var p = row + x * 4;
                // Bgra8888 opaque frame (window background is always painted).
                list.Add(fb.Format == PixelFormat.Rgba8888 ? new Rgb(p[0], p[1], p[2]) : new Rgb(p[2], p[1], p[0]));
            }
        }
        return list.ToArray();
    }

    public static double Luminance(Rgb c)
    {
        static double Ch(byte v) { var s = v / 255.0; return s <= 0.04045 ? s / 12.92 : Math.Pow((s + 0.055) / 1.055, 2.4); }
        return 0.2126 * Ch(c.R) + 0.7152 * Ch(c.G) + 0.0722 * Ch(c.B);
    }

    public static double Ratio(Rgb a, Rgb b)
    {
        double la = Luminance(a), lb = Luminance(b);
        return (Math.Max(la, lb) + 0.05) / (Math.Min(la, lb) + 0.05);
    }

    /// <summary>Background is the modal colour of the text box; ink is the sampled colour farthest from it.</summary>
    public static (Rgb bg, Rgb ink, double ratio) TextContrast(WriteableBitmap bmp, PixelRect r)
    {
        var px = Region(bmp, r);
        if (px.Length == 0) return (default, default, 0);
        var bg = px.GroupBy(p => p).OrderByDescending(g => g.Count()).First().Key;
        var ink = px.OrderByDescending(p => Ratio(p, bg)).First();
        return (bg, ink, Ratio(ink, bg));
    }
}

public static class Tree
{
    public static IEnumerable<Visual> All(Visual root)
    {
        if (root is TopLevel top) { Dispatcher.UIThread.RunJobs(); top.UpdateLayout(); }
        return new[] { root }.Concat(root.GetVisualDescendants());
    }

    public static Rect Bounds(Visual v, Visual root)
    {
        // Transform the whole rectangle: under RightToLeft the local origin maps to the right edge.
        var m = v.TransformToVisual(root);
        return m is null ? new Rect(double.NaN, double.NaN, 0, 0) : new Rect(v.Bounds.Size).TransformToAABB(m.Value);
    }

    public static T Named<T>(Window w, string name) where T : Control =>
        All(w).OfType<T>().FirstOrDefault(c => c.Name == name) ?? throw new Xunit.Sdk.XunitException($"no {typeof(T).Name} named {name}");

    public static bool Has(Window w, string name) => All(w).OfType<Control>().Any(c => c.Name == name);

    /// <summary>Text the user can see: non-empty, visible, and not inside a disabled control.</summary>
    public static IEnumerable<TextBlock> VisibleText(Window w) =>
        All(w).OfType<TextBlock>().Where(t => !string.IsNullOrWhiteSpace(t.Text) && t.IsEffectivelyVisible
                                               && t.IsEffectivelyEnabled && t.Bounds.Width > 0 && t.Bounds.Height > 0
                                               && InViewport(t, w));

    /// <summary>Fully inside every scroll viewport above it, i.e. on screen in this frame.</summary>
    public static bool InViewport(Visual v, Window w)
    {
        var b = Bounds(v, w);
        if (b.Right > w.Bounds.Width + 0.5 || b.Bottom > w.Bounds.Height + 0.5) return false;
        foreach (var s in Avalonia.VisualTree.VisualExtensions.GetVisualAncestors(v).OfType<ScrollViewer>())
        {
            var sb = Bounds(s, w);
            if (b.Y < sb.Y - 0.5 || b.Bottom > sb.Bottom + 0.5) return false;
        }
        return true;
    }
}
