using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Headless.XUnit;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Styling;
using NativeErp.Ui;
using NativeErp.Ui.Core;
using Xunit;
using Xunit.Abstractions;

namespace NativeErp.Ui.Tests;

/// <summary>
/// Gate P3, per screen: PNGs in EN/AR x light/dark with a sha256 manifest, pixel-sampled contrast,
/// text bounds inside containers, and the AR layout as the mirror of the EN layout.
/// </summary>
public class ScreenTests(ITestOutputHelper log)
{
    public static IEnumerable<object[]> Screens() =>
        new[] { "shell-empty", "home-clerk", "records", "purchasing-viewer", "accounts", "pam-overview", "pam-department", "pam-inspector-documents", "pam-exceptions", "pam-session", "pdf-inspector", "image-processing", "documents", "documents-approval" }
            .Select(s => new object[] { s });

    /// <summary>The window to capture and how to close everything it opened.</summary>
    private static (Window Shot, Action Close) Open(Workspace w, string screen, Lang lang, ThemeVariant theme)
    {
        if (screen is "pdf-inspector" or "image-processing")
        {
            var main = Shots.Open(w, lang, theme);
            Window tool = screen == "pdf-inspector"
                ? main.OpenPdf(ToolTests.WritePdf(w.Dir))!
                : main.OpenImage(ToolTests.WritePng(w.Dir, 640, 400))!;
            if (tool is Views.PdfWindow pdf) pdf.Objects.SelectedIndex = 0;
            Shots.Settle();
            return (tool, () => { tool.Close(); main.Close(); });
        }
        var win = Build(w, screen, lang, theme);
        return (win, win.Close);
    }

    /// <summary>Each screen with the user whose role it shows: the clerk sees an Approve control
    /// disabled with its reason (own document); the viewer sees purchasing actions disabled.</summary>
    private static MainWindow Build(Workspace w, string screen, Lang lang, ThemeVariant theme)
    {
        if (screen.StartsWith("pam-", StringComparison.Ordinal)) PamSeed.Seed(w, session: screen is "pam-exceptions" or "pam-overview");
        else if (screen != "shell-empty") w.SeedRecords();
        if (screen == "pam-inspector-documents")
        {
            var evidence = Path.Combine(w.Dir, "evidence.txt");
            File.WriteAllText(evidence, "evidence TEST");
            using var seed = w.As(PamSeed.CustA);
            var asset = seed.PamPage(Workspace.Company, "", "register", "KU080158", 0, 1).Rows.Single().Id;
            var hash = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(evidence))).ToLowerInvariant();
            seed.PamDocumentAdd(Workspace.Company, asset, "TRANSFER", "pam-documents/evidence.txt", hash);
        }
        long lease = 0;
        if (screen.StartsWith("documents", StringComparison.Ordinal))
        {
            // Four formats; the lease has two versions, a contract link and a share; the budget is approved.
            using var clerk = w.As(Workspace.Clerk);
            using var approver = w.As(Workspace.Approver);
            var budget = clerk.CreateDocument(Workspace.Company, "TEST-Budget 2027", DocKinds.Sheet, DocKinds.Empty("sheet"));
            approver.ApproveDocument(Workspace.Company, budget, approver.DocumentDetail(Workspace.Company, budget).Document.Version);
            clerk.CreateDocument(Workspace.Company, "عرض مجلس الإدارة TEST", DocKinds.Slides, DocKinds.Empty("slides"));
            clerk.CreateDocument(Workspace.Company, "TEST-invoice scan INV-1", DocKinds.Pdf, File.ReadAllBytes(ToolTests.WritePdf(w.Dir)));
            lease = clerk.CreateDocument(Workspace.Company, "عقد إيجار المكتب TEST", DocKinds.Word, DocKinds.Empty("word"));
            clerk.AddDocumentVersion(Workspace.Company, lease, DocumentsTests.Changed(DocKinds.Empty("word"), "word", "TEST version 2"));
            clerk.LinkDocument(Workspace.Company, lease, "contract", "TEST-C-1");
            clerk.ShareDocument(Workspace.Company, lease, "user", Workspace.Viewer, "comment", "2027-06-30T23:59:59Z");
        }
        var user = screen switch
        {
            "home-clerk" => Workspace.Clerk, "purchasing-viewer" => Workspace.Viewer,
            "accounts" => Workspace.Approver, "documents" => Workspace.Clerk, "documents-approval" => Workspace.Approver, "pam-department" => Workspace.Admin, "pam-overview" => Workspace.Admin, "pam-inspector-documents" => PamSeed.CustA, "pam-exceptions" => PamSeed.Inv1, "pam-session" => PamSeed.Inv1, _ => Workspace.Admin,
        };
        var win = Shots.Open(w, lang, theme, user);
        switch (screen)
        {
            case "records": win.Navigate(Page.Records); Shots.Rows(win); win.Select("TEST-C-1"); Shots.Rows(win); break;
            case "purchasing-viewer": win.Navigate(Page.Purchasing); win.Select("TEST-PO-2"); break;
            case "accounts": win.Navigate(Page.Accounts); break;
            case "documents": win.DocEngine = null; win.DocOpenFromRecord(lease); win.DocShowTab("versions"); break;
            case "documents-approval": win.DocEngine = null; win.DocOpenFromRecord(lease); win.DocShowTab("approval"); break;
            case "pam-overview":
                win.Navigate(Page.Assets); win.PamSelectQueue("overview"); PamWait(win);
                break;
            case "pam-department":
                win.Navigate(Page.Assets); win.PamSelectQueue("workspace"); PamWait(win);
                break;
            case "pam-inspector-documents":
                win.Navigate(Page.Assets); win.PamSelectQueue("register"); PamWait(win);
                _ = win.PamSelect(win.PamRows.First(r => r["tag"] == "KU080158").Id); PamWait(win);
                win.PamInspectorTab("documents");
                break;
            case "pam-exceptions":
                win.Navigate(Page.Assets); win.PamSelectQueue("exceptions"); PamWait(win);
                _ = win.PamSelect(win.PamRows.First(r => r["kind"] == "LOCATION_MISMATCH").Id); PamWait(win);
                break;
            case "pam-session":
                win.Navigate(Page.Assets); win.PamSelectQueue("session");
                win.PamOpenSession(PamSeed.RoomA); win.PamScanTag("KU080158"); win.PamScanTag("KAIRC001267"); win.PamScanTag("TEST-KX-9");
                break;
        }
        Shots.Settle();
        return win;
    }

    private static bool InView(Visual v, Window w) => Tree.InViewport(v, w) && v.Bounds.Width > 0;

    private static void PamWait(MainWindow win)
    {
        for (int i = 0; i < 400 && win.PamLoading is { IsCompleted: false }; i++) { Shots.Settle(); System.Threading.Thread.Sleep(5); }
        Shots.Settle(); Shots.Settle();
    }

    /// <summary>Rendered-pixel checks for the four navigation associations: neutral, sheet green,
    /// PDF red and image blue. Every caller already covers EN/AR x light/dark.</summary>
    private static void AssertNavAssociationPixels(Window win, WriteableBitmap frame, string evidence)
    {
        static bool Neutral(Pixels.Rgb p)
        {
            var high = Math.Max(p.R, Math.Max(p.G, p.B));
            var low = Math.Min(p.R, Math.Min(p.G, p.B));
            return high - low <= 48;
        }
        var cases = new (string Name, string Hue, Func<Pixels.Rgb, bool> Match)[]
        {
            ("NavHomeIcon", "neutral", p => Neutral(p)),
            ("NavRecordsIcon", "sheet green", p => p.G > p.R + 20 && p.G > p.B + 15),
            ("NavPdfIcon", "PDF red", p => p.R > p.G + 30 && p.R > p.B + 30),
            ("NavImageIcon", "image blue", p => p.B > p.R + 25 && p.B > p.G + 15),
        };
        foreach (var (name, hue, match) in cases)
        {
            var icon = Tree.Named<Control>(win, name);
            var b = Tree.Bounds(icon, win);
            var rect = new PixelRect((int)Math.Floor(b.X) - 1, (int)Math.Floor(b.Y) - 1,
                                     (int)Math.Ceiling(b.Width) + 2, (int)Math.Ceiling(b.Height) + 2);
            var pixels = Pixels.Region(frame, rect);
            Assert.NotEmpty(pixels);
            var background = pixels.GroupBy(p => p).OrderByDescending(g => g.Count()).First().Key;
            var ink = pixels.Where(p => Pixels.Ratio(p, background) > 1.25).ToArray();
            var count = ink.Count(match);
            Assert.True(count >= 2, $"{evidence} {name}: only {count} rendered {hue} pixels");
        }
    }

    [AvaloniaTheory]
    [MemberData(nameof(Screens))]
    public void Screen_renders_and_passes_pixel_and_layout_checks(string screen)
    {
        var geometry = new Dictionary<Lang, Dictionary<string, Rect>>();
        double width = 0;
        foreach (var lang in new[] { Lang.En, Lang.Ar })
        foreach (var (theme, tname) in new[] { (ThemeVariant.Light, "light"), (ThemeVariant.Dark, "dark") })
        {
            using var w = new Workspace();
            var (win, close) = Open(w, screen, lang, theme);
            var name = $"{screen}-{(lang == Lang.En ? "en" : "ar")}-{tname}";
            Shots.Save(win, name);
            var frame = Shots.Frame(win);
            width = win.Bounds.Width;
            if (screen == "home-clerk") AssertNavAssociationPixels(win, frame, name);

            // Contrast from pixels: body text >= 4.5:1, large text (>= 18 px) >= 3:1.
            var failures = new List<string>();
            double minimum = double.MaxValue;
            foreach (var t in Tree.VisibleText(win))
            {
                var b = Tree.Bounds(t, win);
                var rect = new PixelRect((int)Math.Floor(b.X), (int)Math.Floor(b.Y), (int)Math.Ceiling(b.Width), (int)Math.Ceiling(b.Height));
                var (_, _, ratio) = Pixels.TextContrast(frame, rect);
                var need = t.FontSize >= 18 ? 3.0 : 4.5;
                minimum = Math.Min(minimum, ratio);
                if (ratio < need) failures.Add($"{t.Text} {ratio:F2} < {need}");
            }
            log.WriteLine($"{name}: min sampled contrast {minimum:F2}");
            Assert.True(failures.Count == 0, $"{name} contrast: " + string.Join("; ", failures));

            // Layout: every text bound lies inside its container, and no visible text is ellipsized.
            var layout = new List<string>();
            foreach (var t in Tree.VisibleText(win))
            {
                var tb = Tree.Bounds(t, win);
                var container = t.GetVisualAncestors().OfType<Decorator>().FirstOrDefault()
                                ?? (Visual)win;
                var cb = Tree.Bounds(container, win);
                const double tol = 0.5;
                if (tb.X < cb.X - tol || tb.Y < cb.Y - tol || tb.Right > cb.Right + tol || tb.Bottom > cb.Bottom + tol)
                    layout.Add($"'{t.Text}' {tb} outside {container.GetType().Name} {cb}");
                if (t.TextLayout.TextLines.Any(l => l.HasCollapsed) && ToolTip.GetTip(t) is null)
                    layout.Add($"'{t.Text}' is truncated");
                if (tb.Right > win.Bounds.Width + tol || tb.X < -tol)
                    layout.Add($"'{t.Text}' outside the window");
                if (t.Text!.Contains("DENIED:", StringComparison.Ordinal))
                    layout.Add($"'{t.Text}' shows a raw permission code");
            }
            // Table headers: full text, never ellipsized (a tooltip does not excuse it), never broken inside a word.
            var headers = Tree.All(win).OfType<TextBlock>().Where(t => t.Classes.Contains("head") && t.IsEffectivelyVisible && InView(t, win)).ToList();
            foreach (var h in headers)
            {
                var words = h.Text!.Split(' ', StringSplitOptions.RemoveEmptyEntries).Length;
                if (h.TextLayout.TextLines.Any(l => l.HasCollapsed)) layout.Add($"header '{h.Text}' is clipped");
                if (h.TextLayout.TextLines.Count > words) layout.Add($"header '{h.Text}' breaks inside a word");
                var hb = Tree.Bounds(h, win);
                var cell = Tree.Bounds((Visual)h.GetVisualAncestors().OfType<Grid>().First(), win);
                if (hb.X < cell.X - 0.5 || hb.Right > cell.Right + 0.5) layout.Add($"header '{h.Text}' {hb} outside its row {cell}");
            }
            log.WriteLine($"{name}: {headers.Count} headers unclipped");
            Assert.True(layout.Count == 0, $"{name} layout: " + string.Join("; ", layout));

            if (tname == "light")
                geometry[lang] = Tree.All(win).OfType<Control>()
                    // Virtualized rows are realized on demand; their list container is compared instead.
                    .Where(c => c.Name != null && !c.Name.StartsWith("Row-") && c.TemplatedParent == null && c.IsEffectivelyVisible
                                && c is Border or Grid or ScrollViewer or TextBox or UniformGrid)
                    .GroupBy(c => c.Name!).ToDictionary(g => g.Key, g => Tree.Bounds(g.First(), win));
            close();
        }

        // Mirror: each named container in AR sits at W - (x + w) of its EN position with the same width.
        // Vertical positions are not compared: Arabic and Latin fonts have different line heights.
        var mirror = new List<string>();
        foreach (var (key, en) in geometry[Lang.En])
        {
            if (!geometry[Lang.Ar].TryGetValue(key, out var ar)) { mirror.Add($"{key} missing in AR"); continue; }
            var expected = width - en.Right;
            if (Math.Abs(ar.X - expected) > 1 || Math.Abs(ar.Width - en.Width) > 1)
                mirror.Add($"{key}: EN {en} AR {ar} expected x {expected:F1}");
        }
        Assert.True(mirror.Count == 0, $"{screen} mirror: " + string.Join("; ", mirror));
        log.WriteLine($"{screen}: {geometry[Lang.En].Count} named containers mirrored");
    }
}

internal static class VisualExtensions
{
    public static IEnumerable<Visual> GetVisualAncestors(this Visual v)
    {
        for (var p = Avalonia.VisualTree.VisualExtensions.GetVisualParent(v); p != null; p = Avalonia.VisualTree.VisualExtensions.GetVisualParent(p))
            yield return p;
    }
}
