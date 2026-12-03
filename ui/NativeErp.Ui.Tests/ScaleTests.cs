using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Styling;
using Avalonia.VisualTree;
using NativeErp.Ui.Core;
using Xunit;
using Xunit.Abstractions;

namespace NativeErp.Ui.Tests;

/// <summary>
/// Deterministic generator (fixed seed) that fills a store through the public API in one bulk
/// transaction per step. All codes carry the TEST- prefix; nothing here ships in the app.
/// Documents: contracts, purchase orders, receipts and supplier invoices; receipts and invoices
/// go through submit (clerk) and approve (approver), so every document has its lines, postings,
/// audit events, counters and search rows exactly as the core writes them.
/// </summary>
public sealed class Generator
{
    public const int Seed = 20261201;
    public const int Companies = 4;
    public const string Date = "2026-11-30";
    private static readonly string[] Words =
    {
        "paper", "toner", "cable", "pump", "valve", "filter", "bearing", "sensor", "panel", "switch",
        "ورق", "حبر", "كابل", "مضخة", "صمام", "مرشح", "محمل", "حساس", "لوحة", "مفتاح",
    };
    private readonly Random _rng = new(Seed);
    public long Documents { get; private set; }
    private long _contracts, _orders, _receipts, _invoices;
    public readonly List<(string Company, string Ref)> SampleRefs = new();
    public readonly List<string> SampleLots = new();

    public static string Company(int i) => $"TEST-CO-{i + 1}";

    public void Setup(ErpStore admin)
    {
        for (int c = 0; c < Companies; c++) admin.CreateCompany(Company(c), $"TEST شركة {c + 1}");
        admin.AddUser("TEST-clerk");
        admin.AddUser("TEST-approver");
        for (int c = 0; c < Companies; c++)
        {
            admin.Grant("TEST-clerk", Company(c), "clerk");
            admin.Grant("TEST-approver", Company(c), "approver");
        }
    }

    private string Title()
    {
        var lot = _rng.Next(1_000_000).ToString("D6", CultureInfo.InvariantCulture);
        if (SampleLots.Count < 30 && _rng.Next(1000) == 0) SampleLots.Add("lot-" + lot);
        return $"TEST {Words[_rng.Next(Words.Length)]} {Words[_rng.Next(Words.Length)]} lot-{lot}";
    }

    private void Sample(string company, string reference)
    {
        if (SampleRefs.Count < 30 && _rng.Next(5000) == 0) SampleRefs.Add((company, reference));
    }

    /// <summary>Adds documents until the store holds <paramref name="target"/>, in one transaction.</summary>
    public void FillTo(ErpStore admin, long target)
    {
        var clerk = admin.ActAs("TEST-clerk");
        var approver = admin.ActAs("TEST-approver");
        admin.BulkBegin();
        var committed = false;
        try
        {
            while (Documents < target)
            {
                var company = Company(_rng.Next(Companies));
                if (_rng.Next(10) == 0)
                {
                    var r = $"TEST-C-{++_contracts:D7}";
                    admin.CreateContract(company, r, Title(), _rng.Next(1, 5_000_000));
                    Sample(company, r);
                    Documents++;
                    continue;
                }
                var po = $"TEST-PO-{++_orders:D7}";
                long qty = _rng.Next(1, 50), price = _rng.Next(100, 500_000);
                admin.PurchaseOrder(company, po, Title(), Date, $"TEST-ITEM-{_rng.Next(2000):D4}", qty, price);
                Sample(company, po);
                Documents++;
                if (Documents >= target || _rng.Next(10) < 2) continue;
                var grn = $"TEST-GRN-{++_receipts:D7}";
                var received = _rng.Next(3) == 0 ? _rng.Next(1, (int)qty + 1) : qty;
                clerk.SubmitReceipt(company, grn, po, Date, received);
                approver.Approve(company, "RECEIPT", grn);
                Documents++;
                if (Documents >= target || _rng.Next(10) < 3) continue;
                var inv = $"TEST-INV-{++_invoices:D7}";
                clerk.SubmitInvoice(company, inv, po, Date, received, price);
                approver.Approve(company, "INVOICE", inv);
                Documents++;
            }
            admin.BulkEnd(commit: true);
            committed = true;
        }
        finally { if (!committed) admin.BulkEnd(commit: false); }
    }
}

public class ScaleTests(ITestOutputHelper log)
{
    private static (double p50, double p95) Percentiles(List<double> ms)
    {
        var s = ms.OrderBy(x => x).ToArray();
        double At(double q) => s[Math.Min(s.Length - 1, (int)Math.Ceiling(q * s.Length) - 1)];
        return (At(0.50), At(0.95));
    }

    private void Report(string output, long scale, string metric, List<double>? ms, string value = "")
    {
        var line = ms == null
            ? $"{scale}\t{metric}\t\t\t\t{value}"
            : $"{scale}\t{metric}\t{ms.Count}\t{Percentiles(ms).p50:F2}\t{Percentiles(ms).p95:F2}\t{value}";
        log.WriteLine(line);
        File.AppendAllText(output, line + Environment.NewLine);
    }

    private static List<double> Time(int runs, Func<int, object?> call)
    {
        var list = new List<double>();
        for (int i = 0; i < runs; i++)
        {
            var sw = Stopwatch.StartNew();
            var result = call(i);
            sw.Stop();
            Assert.NotNull(result);
            list.Add(sw.Elapsed.TotalMilliseconds);
        }
        return list;
    }

    private static long WorkingSet()
    {
        GC.Collect();
        GC.WaitForPendingFinalizers();
        GC.Collect();
        using var p = Process.GetCurrentProcess();
        p.Refresh();
        return p.WorkingSet64;
    }

    /// <summary>Runs only when ERP_SCALE_DIR is set: generates, then measures at each step of ERP_SCALE_STEPS.</summary>
    [AvaloniaFact]
    public void Generate_and_measure()
    {
        var dir = Environment.GetEnvironmentVariable("ERP_SCALE_DIR");
        if (string.IsNullOrEmpty(dir)) { log.WriteLine("ERP_SCALE_DIR not set; skipped"); return; }
        var steps = (Environment.GetEnvironmentVariable("ERP_SCALE_STEPS") ?? "100000,500000,1000000")
            .Split(',').Select(long.Parse).ToArray();
        Directory.CreateDirectory(dir);
        var db = Path.Combine(dir, "scale.sqlite3");
        var output = Path.Combine(dir, "measurements.tsv");
        foreach (var f in Directory.GetFiles(dir, "scale.sqlite3*")) File.Delete(f);
        File.WriteAllText(output, "scale\tmetric\truns\tp50_ms\tp95_ms\tvalue" + Environment.NewLine);
        Report(output, 0, "sqlite", null, ErpStore.SqliteVersion + " " + string.Join(",", ErpStore.SqliteOptions().Where(o => o.Contains("FTS"))));

        var gen = new Generator();
        using var admin = new ErpStore(db, "TEST-admin");
        gen.Setup(admin);
        double total = 0;
        foreach (var step in steps)
        {
            var sw = Stopwatch.StartNew();
            gen.FillTo(admin, step);
            sw.Stop();
            total += sw.Elapsed.TotalSeconds;
            Report(output, step, "generation_s", null, $"{sw.Elapsed.TotalSeconds:F1} (cumulative {total:F1}); documents {gen.Documents}");
            Report(output, step, "db_bytes", null, new FileInfo(db).Length.ToString(CultureInfo.InvariantCulture));
            Measure(output, step, admin, gen);
            Scroll(output, step, db);
        }
    }

    private void Measure(string output, long step, ErpStore admin, Generator gen)
    {
        const int runs = 30;
        var company = Generator.Company(0);
        var first = Time(runs, _ => admin.Page(company, Scope.All, SearchMode.List, "", Scope.All, "", MainWindow.PageSize));
        Report(output, step, "first_page_list", first, $"{admin.Page(company, Scope.All, SearchMode.List, "", Scope.All, "", MainWindow.PageSize).Rows.Count} rows");

        var byRef = Time(runs, i =>
        {
            var (c, r) = gen.SampleRefs[i % gen.SampleRefs.Count];
            var p = admin.Page(c, Scope.All, SearchMode.Reference, r, Scope.All, "", MainWindow.PageSize);
            Assert.Contains(p.Rows, x => x.Ref == r);
            return p;
        });
        Report(output, step, "search_reference", byRef, $"{gen.SampleRefs.Count} distinct refs");

        var hits = new List<int>();
        var byText = Time(runs, i =>
        {
            var lot = gen.SampleLots[i % gen.SampleLots.Count];
            var total = 0;
            for (int c = 0; c < Generator.Companies; c++)
                total += admin.Page(Generator.Company(c), Scope.All, SearchMode.Text, lot, Scope.All, "", MainWindow.PageSize).Rows.Count;
            hits.Add(total);
            return total;
        });
        Report(output, step, "search_text_selective_4co", byText, $"term lot-NNNNNN, hits p50 {hits.OrderBy(x => x).ElementAt(hits.Count / 2)}; 4 companies per run");

        var broad = Time(10, _ => admin.Page(company, Scope.All, SearchMode.Text, "cable", Scope.All, "", MainWindow.PageSize));
        Report(output, step, "search_text_broad_first_page", broad, "term 'cable' (1 of 20 words), first page of 100");

        var kpis = Time(runs, _ => admin.Kpis(company));
        var k = admin.Kpis(company);
        Report(output, step, "kpi_strip", kpis, string.Join("/", k.Workspace));

        var n = 0;
        var post = Time(runs, _ => { admin.CreateContract(company, $"TEST-P-{step}-{n++:D3}", "TEST posting probe", 100); return admin; });
        Report(output, step, "post_one_document", post, "contract, own write transaction with fsync");
    }

    private void Scroll(string output, long step, string db)
    {
        Application.Current!.RequestedThemeVariant = ThemeVariant.Light;
        var win = new MainWindow(db, Lang.En, "TEST-admin") { Width = 1440, Height = 900 };
        win.Show();
        Shots.Complete(win.Initialization);
        Shots.Settle();
        win.Navigate(Page.Records);
        Shots.Rows(win);
        var list = Tree.Named<ListBox>(win, "RecordsList");
        var ws0 = WorkingSet();
        var at1k = 0L;
        var sw = Stopwatch.StartNew();
        while (win.LoadedRows.Count < 10_000 && win.HasMoreRows)
        {
            var sv = list.GetVisualDescendants().OfType<ScrollViewer>().First();
            sv.Offset = new Avalonia.Vector(0, sv.Extent.Height);
            Shots.Settle();
            win.LoadNext();
            Shots.Rows(win);
            if (at1k == 0 && win.LoadedRows.Count >= 1000) at1k = WorkingSet();
        }
        sw.Stop();
        var ws1 = WorkingSet();
        var realized = list.GetVisualDescendants().OfType<ListBoxItem>().Count();
        Report(output, step, "scroll_10000_rows", null,
            $"rows {win.LoadedRows.Count} in {sw.Elapsed.TotalSeconds:F1}s; WorkingSet64 {ws0 / 1048576.0:F1} MiB -> {at1k / 1048576.0:F1} (1k rows) -> {ws1 / 1048576.0:F1} MiB (10k rows); growth {(ws1 - ws0) / 1048576.0:F1} MiB; realized row containers {realized}");
        win.Close();
    }
}
