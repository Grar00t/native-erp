using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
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

/// <summary>A temporary workspace with its own SQLite file. Fixture rows go through the store API and use TEST- codes.
/// Users: TEST-admin (first user, admin of every company), TEST-clerk, TEST-approver, TEST-viewer.</summary>
public sealed class Workspace : IDisposable
{
    public string Dir { get; } = Path.Combine(Path.GetTempPath(), "erp-ui-" + Guid.NewGuid().ToString("N"));
    public string Db => Path.Combine(Dir, "records.sqlite3");
    public Workspace() => Directory.CreateDirectory(Dir);
    public void Dispose() { try { Directory.Delete(Dir, true); } catch (IOException) { } }

    public const string Company = "TEST-CO";
    public const string Date = "2026-11-30";
    public const string Admin = "TEST-admin", Clerk = "TEST-clerk", Approver = "TEST-approver", Viewer = "TEST-viewer";

    public ErpStore As(string user) => user == Admin ? new ErpStore(Db, Admin) : ErpStore.As(Db, user);

    public void SeedCompany()
    {
        using var s = new ErpStore(Db, Admin);
        s.CreateCompany(Company, "مؤسسة الاختبار TEST");
        foreach (var (u, role) in new[] { (Clerk, "clerk"), (Approver, "approver"), (Viewer, "viewer") })
        {
            s.AddUser(u, u);
            s.Grant(u, Company, role);
        }
    }

    public void SeedRecords()
    {
        SeedCompany();
        using (var s = As(Admin))
        {
            s.CreateContract(Company, "TEST-C-1", "Office lease TEST", 4500000);
            s.SetContractState(Company, "TEST-C-1", close: false);
            s.CreateContract(Company, "TEST-C-2", "صيانة المعدات TEST", 1250050);
            s.PurchaseOrder(Company, "TEST-PO-1", "Printer paper A4 TEST", Date, "TEST-ITEM-1", 10, 12550);
            s.PurchaseOrder(Company, "TEST-PO-2", "Toner TEST", Date, "TEST-ITEM-2", 3, 41000);
        }
        using var clerk = As(Clerk);
        using var approver = As(Approver);
        clerk.SubmitReceipt(Company, "TEST-GRN-1", "TEST-PO-1", Date, 6);
        approver.Approve(Company, "RECEIPT", "TEST-GRN-1");
        clerk.SubmitInvoice(Company, "TEST-INV-1", "TEST-PO-1", Date, 4, 12550);
        approver.Approve(Company, "INVOICE", "TEST-INV-1");
        clerk.SubmitReceipt(Company, "TEST-GRN-2", "TEST-PO-2", Date, 2); // stays pending
    }
}

/// <summary>PAM fixtures: two departments, two locations with different custodians, rows carrying the
/// spreadsheet defects seen in the department files, and one closed inventory session.</summary>
public static class PamSeed
{
    public const string Inv1 = "TEST-inv-1", Inv2 = "TEST-inv-2", CustA = "TEST-cust-a", CustB = "TEST-cust-b", PamAdmin = "TEST-pam-admin";
    public const string RoomA = "1.CM.01.380", RoomB = "1.CB.GR.304";

    public static void Seed(Workspace w, bool session = true)
    {
        w.SeedCompany();
        using (var s = w.As(Workspace.Admin))
        {
            foreach (var (u, role) in new[] { (Inv1, "inventory"), (Inv2, "inventory"), (CustA, "custodian"), (CustB, "custodian"), (PamAdmin, "pam_admin") })
            {
                s.AddUser(u, u);
                s.Grant(u, Workspace.Company, role);
            }
            s.PamDepartmentAdd(Workspace.Company, "ENV", "Environmental", "البيئة");
            s.PamDepartmentAdd(Workspace.Company, "FIRE", "Fire Department", "إدارة الإطفاء");
            s.PamLocationAdd(Workspace.Company, RoomA, "BASIC SCIENCE", "ENV", CustA);
            s.PamLocationAdd(Workspace.Company, RoomB, "BASIC SCIENCE", "ENV", CustB);
            foreach (var (u, role) in new[] { (Workspace.Admin, "pam_admin"), (Inv1, "inventory"), (Inv2, "inventory"),
                                              (CustA, "custodian"), (CustB, "custodian"), (PamAdmin, "pam_admin"),
                                              (Workspace.Approver, "approver"), (Workspace.Viewer, "viewer") })
                s.PamMemberAdd(Workspace.Company, "ENV", u, role);
        }
        using (var a = w.As(PamAdmin))
        {
            string[] Row(string tag, string desc, string serial, string maker, string po, string cost, string mloc, string sloc, string received) =>
                new[] { tag, "TEST-ST-1", desc, "", serial, maker, "TEST-CC", po, cost, mloc, sloc, received, "", "TEST-CAT", "JULY", "JUND" };
            a.PamImport(Workspace.Company, "ENV", "environmental.xlsx", 1, Row("KU080158", "Microscope TEST", "SN-1", "APP;IED BIOSYST", "TEST-PO-7", "4,500.00", "BSIC SCIENCE", RoomA, "15-Feb-15"));
            a.PamImport(Workspace.Company, "ENV", "environmental.xlsx", 2, Row("KU080159", "Monitor TEST", "N/A", "MOLECWLAR DEV", "TEST-PO-7", "0", "BASIC SCIENCE", "1.CM.01. 380", "15-Feb-15"));
            a.PamImport(Workspace.Company, "ENV", "environmental.xlsx", 3, Row("N/A", "CPU TEST", "SN-3", "APP;IED BIOSYST", "TEST-PO-8", "100", "BASIC SCIENCE", RoomB, "not a date"));
            a.PamImport(Workspace.Company, "ENV", "environmental.xlsx", 4, Row("KAIRC001267", "Centrifuge TEST", "SN-4", "MOLECWLAR DEV", "TEST-PO-9", "250", "BASIC SCIENCE", RoomB, ""));
        }
        if (!session) return;
        using var inv = w.As(Inv1);
        var id = inv.PamSessionOpen(Workspace.Company, RoomB);
        inv.PamScan(Workspace.Company, id, "KU080158", "test");
        inv.PamScan(Workspace.Company, id, "TEST-KX-1", "test");
        inv.PamSessionClose(Workspace.Company, id);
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

    public static MainWindow Open(Workspace w, Lang lang, ThemeVariant theme, string user = Workspace.Admin, int width = 1440, int height = 900)
    {
        Application.Current!.RequestedThemeVariant = theme;
        var win = new MainWindow(w.Db, lang, user) { Width = width, Height = height };
        win.Show();
        Complete(win.Initialization);
        Settle();
        return win;
    }

    public static void Complete(System.Threading.Tasks.Task task)
    {
        var elapsed = Stopwatch.StartNew();
        while (!task.IsCompleted && elapsed.Elapsed < TimeSpan.FromSeconds(5))
        {
            Settle();
            System.Threading.Thread.Sleep(5);
        }
        if (!task.IsCompleted) throw new TimeoutException("UI operation did not complete");
        task.GetAwaiter().GetResult();
        Settle();
    }

    public static T Complete<T>(System.Threading.Tasks.Task<T> task)
    {
        Complete((System.Threading.Tasks.Task)task);
        return task.GetAwaiter().GetResult();
    }

    /// <summary>Waits for the records list's worker-thread page load and lays the window out again.</summary>
    public static void Rows(MainWindow win)
    {
        for (int i = 0; i < 200; i++)
        {
            Settle();
            if (win.Loading is null or { IsCompleted: true }) { Settle(); Settle(); return; }
            System.Threading.Thread.Sleep(5);
        }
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

    private static IEnumerable<TextBlock> ShownText(Window w) =>
        All(w).OfType<TextBlock>().Where(t => !string.IsNullOrWhiteSpace(t.Text) && t.IsEffectivelyVisible
                                               && t.Bounds.Width > 0 && t.Bounds.Height > 0);

    /// <summary>Text eligible for pixel sampling. Window overflow is left for the layout gate.</summary>
    public static IEnumerable<TextBlock> VisibleText(Window w) =>
        ShownText(w).Where(t => t.IsEffectivelyEnabled && InViewport(t, w));

    /// <summary>Inspect partial overflow too; only content entirely scrolled away is omitted.</summary>
    public static IEnumerable<TextBlock> LayoutText(Window w) =>
        ShownText(w).Where(t => InScrollRegion(t, w, fullyVisible: false));

    public static bool InViewport(Visual v, Window w) => InScrollRegion(v, w, fullyVisible: true);

    private static bool InScrollRegion(Visual v, Window w, bool fullyVisible)
    {
        var b = Bounds(v, w);
        foreach (var s in Avalonia.VisualTree.VisualExtensions.GetVisualAncestors(v).OfType<ScrollViewer>())
        {
            var sb = Bounds(s, w);
            if (fullyVisible)
            {
                if (b.Y < sb.Y - 0.5 || b.Bottom > sb.Bottom + 0.5) return false;
            }
            else
            {
                if (s.VerticalScrollBarVisibility != ScrollBarVisibility.Disabled && s.Extent.Height > s.Viewport.Height + 0.5
                    && (b.Bottom <= sb.Y || b.Y >= sb.Bottom)) return false;
                if (s.HorizontalScrollBarVisibility != ScrollBarVisibility.Disabled && s.Extent.Width > s.Viewport.Width + 0.5
                    && (b.Right <= sb.X || b.X >= sb.Right)) return false;
            }
        }
        return true;
    }
}
