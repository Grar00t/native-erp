using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Threading;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Styling;
using NativeErp.Ui;
using NativeErp.Ui.Core;
using Xunit;
using Xunit.Abstractions;

namespace NativeErp.Ui.Tests;

/// <summary>Phase 9: documents through the core, the local file host (WOPI), LibreOffice and the screens.</summary>
public class DocumentsTests(ITestOutputHelper log)
{
    private const string Co = Workspace.Company;
    internal static string Sha(byte[] b) => Convert.ToHexString(SHA256.HashData(b)).ToLowerInvariant();
    internal static readonly HttpClient Http = new(new HttpClientHandler { UseProxy = false }) { Timeout = TimeSpan.FromSeconds(30) };

    internal static byte[] Content(string kind, string dir) => kind == "pdf" ? File.ReadAllBytes(ToolTests.WritePdf(dir)) : DocKinds.Empty(kind);
    internal static string Mime(string kind) => kind == "pdf" ? DocKinds.Pdf : DocKinds.MimeOfKind(kind);

    internal static byte[] Rewrite(byte[] package, string part, Func<string, string> edit)
    {
        using var m = new MemoryStream();
        m.Write(package);
        using (var zip = new ZipArchive(m, ZipArchiveMode.Update, leaveOpen: true))
        {
            var entry = zip.GetEntry(part) ?? throw new InvalidOperationException("no " + part);
            string xml;
            using (var r = new StreamReader(entry.Open())) xml = r.ReadToEnd();
            entry.Delete();
            using var w = new StreamWriter(zip.CreateEntry(part).Open(), new UTF8Encoding(false));
            w.Write(edit(xml));
        }
        return m.ToArray();
    }

    /// <summary>A changed, still valid file of the same format: a comment after the PDF's %%EOF, or a
    /// subject in the OOXML core properties.</summary>
    internal static byte[] Changed(byte[] file, string kind, string note) => kind == "pdf"
        ? file.Concat(Encoding.ASCII.GetBytes("\n% " + note + "\n")).ToArray()
        : Rewrite(file, "docProps/core.xml", xml =>
        {
            Assert.Contains("xmlns:dc=", xml);
            xml = Regex.Replace(xml, "<dc:subject>[^<]*</dc:subject>|<dc:subject/>", "");
            return xml.Replace("</cp:coreProperties>", $"<dc:subject>{note}</dc:subject></cp:coreProperties>");
        });

    /// <summary>The empty Word file with one paragraph of text (right-to-left when rtl).</summary>
    internal static byte[] WordWith(string text, bool rtl) => Rewrite(DocKinds.Empty("word"), "word/document.xml", xml =>
    {
        Assert.Contains("<w:body>", xml);
        var p = rtl
            ? $"<w:p><w:pPr><w:bidi/></w:pPr><w:r><w:rPr><w:rtl/><w:sz w:val=\"44\"/><w:szCs w:val=\"44\"/></w:rPr><w:t>{text}</w:t></w:r></w:p>"
            : $"<w:p><w:r><w:rPr><w:sz w:val=\"44\"/></w:rPr><w:t>{text}</w:t></w:r></w:p>";
        return xml.Replace("<w:body>", "<w:body>" + p);
    });

    internal static HttpResponseMessage Get(WopiHost h, string path, string access) =>
        Http.GetAsync(new Uri(h.Base, path + "?access_token=" + Uri.EscapeDataString(access))).GetAwaiter().GetResult();

    internal static HttpResponseMessage Put(WopiHost h, long doc, string access, byte[] body)
    {
        var req = new HttpRequestMessage(HttpMethod.Post, new Uri(h.Base, $"wopi/files/{doc}/contents?access_token={Uri.EscapeDataString(access)}"))
        { Content = new ByteArrayContent(body) };
        req.Headers.Add("X-WOPI-Override", "PUT");
        return Http.Send(req);
    }

    /// <summary>The host logs a request after answering it; wait for line n.</summary>
    internal static string Line(List<string> lines, int n)
    {
        for (int i = 0; i < 400; i++) { lock (lines) if (lines.Count > n) return lines[n]; Thread.Sleep(5); }
        throw new Xunit.Sdk.XunitException("no host log line " + n);
    }

    [Theory]
    [InlineData("word")]
    [InlineData("sheet")]
    [InlineData("slides")]
    [InlineData("pdf")]
    public void File_host_round_trip_adds_a_version_and_keeps_the_earlier_one(string kind)
    {
        using var w = new Workspace();
        w.SeedCompany();
        using var clerk = w.As(Workspace.Clerk);
        var v1 = Content(kind, w.Dir);
        var doc = clerk.CreateDocument(Co, "TEST-round-trip-" + kind, Mime(kind), v1);
        var before = clerk.DocumentDetail(Co, doc);
        using var host = new WopiHost(w.Db);
        var lines = new List<string>();
        host.Logged += l => { lock (lines) lines.Add(l); };
        var access = WopiHost.AccessToken(clerk.User, clerk.DocumentToken(Co, doc, "edit", 300));

        var info = Get(host, $"wopi/files/{doc}", access);
        Assert.Equal(HttpStatusCode.OK, info.StatusCode);
        var json = JsonDocument.Parse(info.Content.ReadAsStringAsync().Result).RootElement;
        Assert.Equal(v1.LongLength, json.GetProperty("Size").GetInt64());
        Assert.True(json.GetProperty("UserCanWrite").GetBoolean());
        Assert.Equal("TEST-round-trip-" + kind + DocKinds.Extension(Mime(kind)), json.GetProperty("BaseFileName").GetString());
        Assert.Equal(Sha(v1), Sha(Get(host, $"wopi/files/{doc}/contents", access).Content.ReadAsByteArrayAsync().Result));

        var v2 = Changed(v1, kind, "TEST round trip " + kind);
        var put = Put(host, doc, access, v2);
        Assert.Equal(HttpStatusCode.OK, put.StatusCode);
        var after = clerk.DocumentDetail(Co, doc);
        var current = after.Versions.Single(v => v.Id == after.Document.Version);
        Assert.Equal(before.Versions.Count + 1, after.Versions.Count);
        Assert.Equal(Sha(v2), current.Sha256);
        Assert.NotEqual(before.Versions.Single().Sha256, current.Sha256);
        Assert.Equal(after.Document.Version.ToString(), put.Headers.GetValues("X-WOPI-ItemVersion").Single());
        Assert.Equal(Sha(v1), Sha(clerk.ReadDocument(Co, doc, before.Document.Version))); // the earlier version, byte for byte
        Assert.Equal(Sha(v2), Sha(Get(host, $"wopi/files/{doc}/contents", access).Content.ReadAsByteArrayAsync().Result));
        log.WriteLine($"{kind}: v1 sha256 {Sha(v1)[..16]} {v1.Length} B -> v2 sha256 {Sha(v2)[..16]} {v2.Length} B; versions {before.Versions.Count} -> {after.Versions.Count}");
        for (int i = 0; i < 4; i++) log.WriteLine("  host: " + Line(lines, i));
    }

    [Fact]
    public void File_host_refuses_expired_wrong_document_wrong_user_unknown_and_edit_with_a_view_token()
    {
        using var w = new Workspace();
        w.SeedCompany();
        using var clerk = w.As(Workspace.Clerk);
        var a = clerk.CreateDocument(Co, "TEST-token-a", DocKinds.Word, DocKinds.Empty("word"));
        var b = clerk.CreateDocument(Co, "TEST-token-b", DocKinds.Word, DocKinds.Empty("word"));
        using var host = new WopiHost(w.Db);
        var lines = new List<string>();
        host.Logged += l => { lock (lines) lines.Add(l); };
        var view = clerk.DocumentToken(Co, a, "view", 300);
        var edit = clerk.DocumentToken(Co, a, "edit", 300);
        var shortLived = clerk.DocumentToken(Co, a, "view", 1);
        Assert.Equal(HttpStatusCode.OK, Get(host, $"wopi/files/{a}", WopiHost.AccessToken(Workspace.Clerk, view)).StatusCode);
        Assert.Contains("200 read", Line(lines, 0)); // a view token reports UserCanWrite false
        Thread.Sleep(2100);

        var deniedBefore = clerk.DocumentDetail(Co, a).Activity.Count(e => e.Action == "DENIED");
        var cases = new (string Name, Func<HttpResponseMessage> Call, string Reason)[]
        {
            ("expired", () => Get(host, $"wopi/files/{a}", WopiHost.AccessToken(Workspace.Clerk, shortLived)), "TOKEN_EXPIRED"),
            ("wrong document", () => Get(host, $"wopi/files/{b}/contents", WopiHost.AccessToken(Workspace.Clerk, edit)), "TOKEN_WRONG_DOC"),
            ("wrong user", () => Get(host, $"wopi/files/{a}", WopiHost.AccessToken(Workspace.Approver, edit)), "TOKEN_WRONG_USER"),
            ("edit with a view token", () => Put(host, a, WopiHost.AccessToken(Workspace.Clerk, view), Changed(DocKinds.Empty("word"), "word", "TEST")), "TOKEN_PERMISSION"),
            ("unknown token", () => Get(host, $"wopi/files/{a}", WopiHost.AccessToken(Workspace.Clerk, new string('0', 64))), "TOKEN_UNKNOWN"),
        };
        var n = 1;
        foreach (var (name, call, reason) in cases)
        {
            var r = call();
            var line = Line(lines, n++);
            log.WriteLine($"{name}: HTTP {(int)r.StatusCode}; host: {line}");
            Assert.Equal(HttpStatusCode.Unauthorized, r.StatusCode);
            Assert.EndsWith("401 DENIED:documents.token:" + reason, line);
        }
        var detail = clerk.DocumentDetail(Co, a);
        Assert.Single(detail.Versions); // the refused PutFile stored nothing
        var denied = detail.Activity.Where(e => e.Action == "DENIED").Select(e => e.Data).ToList();
        log.WriteLine($"DENIED events on DOC-{a} in {Co}: {deniedBefore} -> {denied.Count}");
        foreach (var reason in new[] { "TOKEN_EXPIRED", "TOKEN_WRONG_USER", "TOKEN_PERMISSION" })
            Assert.Contains(denied, d => d.Contains("reason=" + reason, StringComparison.Ordinal));
    }

    [AvaloniaFact]
    public void Hidden_actions_are_refused_and_recorded_by_the_core_when_called_directly()
    {
        using var w = new Workspace();
        w.SeedRecords();
        long doc;
        using (var admin = w.As(Workspace.Admin)) doc = admin.CreateDocument(Co, "TEST-hidden", DocKinds.Word, DocKinds.Empty("word"));

        var win = Shots.Open(w, Lang.En, ThemeVariant.Light, Workspace.Viewer);
        win.Navigate(Page.Documents);
        Assert.False(Tree.Named<Button>(win, "DocNew").IsEnabled);
        Assert.False(Tree.Named<Button>(win, "DocAddFile").IsEnabled);
        Assert.Equal(Loc.T("reason.role"), Tree.Named<TextBlock>(win, "DocNewReason").Text);
        Assert.False(Tree.Named<Button>(win, "DocUpload").IsEnabled);
        Assert.False(Tree.Named<Button>(win, "DocShare").IsEnabled);
        win.Close();
        win = Shots.Open(w, Lang.En, ThemeVariant.Light, Workspace.Admin);
        win.DocOpenFromRecord(doc);
        win.DocShowTab("approval");
        Assert.False(Tree.Named<Button>(win, "DocApprove").IsEnabled);
        Assert.Equal(Loc.T("reason.own.version"), Tree.Named<TextBlock>(win, "DocApproveReason").Text);
        win.Close();

        using var viewer = w.As(Workspace.Viewer);
        using var maker = w.As(Workspace.Admin);
        var calls = new (string Name, Action Call, string Code)[]
        {
            ("viewer creates", () => viewer.CreateDocument(Co, "TEST-x", DocKinds.Word, DocKinds.Empty("word")), "DENIED:documents.create"),
            ("viewer uploads a version", () => viewer.AddDocumentVersion(Co, doc, Changed(DocKinds.Empty("word"), "word", "TEST")), "DENIED:documents.edit"),
            ("viewer shares", () => viewer.ShareDocument(Co, doc, "user", Workspace.Viewer, "edit"), "DENIED:documents.share"),
            ("viewer links", () => viewer.LinkDocument(Co, doc, "contract", "TEST-C-1"), "DENIED:documents.link"),
            ("maker approves own version", () => maker.ApproveDocument(Co, doc, maker.DocumentDetail(Co, doc).Document.Version), "DENIED:documents.approve:MAKER_CHECKER"),
        };
        foreach (var (name, call, code) in calls)
        {
            var e = Assert.Throws<ErpException>(call);
            log.WriteLine($"{name}: {e.Message}");
            Assert.StartsWith(code, e.Message);
        }
        var activity = maker.DocumentDetail(Co, doc).Activity;
        // create has no document yet, so its refusal is recorded against no document; the other three are on DOC-n
        Assert.Equal(3, activity.Count(e => e.Action == "DENIED" && e.Data.Contains("user=" + Workspace.Viewer + ";", StringComparison.Ordinal)));
        Assert.Contains(activity, e => e.Action == "DENIED" && e.Data.Contains("reason=MAKER_CHECKER", StringComparison.Ordinal));
        Assert.Single(maker.DocumentDetail(Co, doc).Versions);
    }

    [AvaloniaTheory]
    [InlineData("word")]
    [InlineData("sheet")]
    [InlineData("slides")]
    public void Every_version_converts_to_a_pdf_the_inspector_opens(string kind)
    {
        Assert.True(Converter.Executable != null, "LibreOffice (soffice) on PATH, or NATIVE_ERP_SOFFICE, is required");
        using var w = new Workspace();
        w.SeedRecords();
        long doc;
        using (var clerk = w.As(Workspace.Clerk))
        {
            doc = clerk.CreateDocument(Co, "TEST-convert-" + kind, DocKinds.MimeOfKind(kind), DocKinds.Empty(kind));
            clerk.AddDocumentVersion(Co, doc, Changed(DocKinds.Empty(kind), kind, "TEST version 2"));
        }
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light, Workspace.Clerk);
        win.DocOpenFromRecord(doc);
        var versions = win.DocCurrent!.Versions.OrderBy(v => v.Id).ToList();
        Assert.Equal(2, versions.Count);
        foreach (var (v, n) in versions.Select((v, i) => (v, i + 1)))
        {
            var sw = Stopwatch.StartNew();
            var pdf = win.DocPdf(doc, v.Id);
            var ms = sw.ElapsedMilliseconds;
            int pages;
            using (var f = new PdfFile(pdf)) pages = f.Pages;
            Assert.True(pages > 0, $"{kind} version {n}: no pages");
            var inspector = win.OpenPdf(pdf)!;
            Shots.Settle();
            Assert.Equal(Loc.T("pdf.page", 1, pages), Tree.Named<TextBlock>(inspector, "PdfPageLabel").Text);
            inspector.Close();
            log.WriteLine($"{kind} version {n} (sha256 {v.Sha256[..16]}): {pages} page(s), {new FileInfo(pdf).Length} B, {ms} ms");
            log.WriteLine("  command: " + Converter.LastCommand);
            Directory.Delete(Path.GetDirectoryName(pdf)!, true);
        }
        win.Close();
    }

    [AvaloniaFact]
    public void Contract_shows_its_documents_and_links_a_new_one()
    {
        using var w = new Workspace();
        w.SeedRecords();
        long linked, other;
        using (var clerk = w.As(Workspace.Clerk))
        {
            linked = clerk.CreateDocument(Co, "TEST-lease-scan", DocKinds.Pdf, File.ReadAllBytes(ToolTests.WritePdf(w.Dir)));
            clerk.LinkDocument(Co, linked, "contract", "TEST-C-1");
            other = clerk.CreateDocument(Co, "TEST-lease-annex", DocKinds.Word, DocKinds.Empty("word"));
        }
        var win = Shots.Open(w, Lang.Ar, ThemeVariant.Light, Workspace.Admin);
        win.Navigate(Page.Records);
        Shots.Rows(win);
        win.Select("TEST-C-1");
        Shots.Rows(win);
        Assert.True(Tree.Has(win, "RecordDocument-" + linked));
        Assert.False(Tree.Has(win, "RecordDocument-" + other));
        win.DocLinkFrom("contract", "TEST-C-2");
        Assert.Equal(Page.Documents, win.CurrentPage);
        Assert.Equal("TEST-C-2", Tree.Named<TextBox>(win, "DocLinkId").Text);
        win.DocSelect(other);
        Assert.True(win.DocLink("contract", "TEST-C-2"), win.Status);
        using var check = w.As(Workspace.Admin);
        Assert.Equal(new[] { other }, check.DocumentsFor(Co, "contract", "TEST-C-2").Select(d => d.Id));
        Assert.False(win.DocLink("contract", "TEST-C-404"));
        Assert.Equal(Loc.T("doc.error.UNKNOWN_RECORD"), win.Status);
        win.Close();
    }

    [AvaloniaFact]
    public void Filters_search_and_paging_come_from_the_core()
    {
        using var w = new Workspace();
        w.SeedRecords();
        using (var clerk = w.As(Workspace.Clerk))
            for (int i = 1; i <= 105; i++)
                clerk.CreateDocument(Co, $"TEST-ledger-{i:000}", DocKinds.Word, DocKinds.Empty("word"));
        long shared;
        using (var admin = w.As(Workspace.Admin))
        {
            shared = admin.CreateDocument(Co, "TEST-budget", DocKinds.Sheet, DocKinds.Empty("sheet"));
            admin.ShareDocument(Co, shared, "user", Workspace.Viewer, "comment");
        }
        var win = Shots.Open(w, Lang.En, ThemeVariant.Light, Workspace.Viewer);
        win.Navigate(Page.Documents);
        Assert.Equal(MainWindow.PageSize, win.DocRows.Count);
        Assert.True(win.DocHasMore);
        win.DocMore();
        Assert.Equal(106, win.DocRows.Count);
        Assert.Equal(106, win.DocRows.Select(r => r.Id).Distinct().Count());
        Assert.False(win.DocHasMore);
        win.DocShowFilter(DocFilter.Shared);
        Assert.Equal(new[] { shared }, win.DocRows.Select(r => r.Id));
        win.DocShowFilter(DocFilter.All);
        win.DocSearch("ledger-10");
        Assert.Equal(new[] { "TEST-ledger-105", "TEST-ledger-104", "TEST-ledger-103", "TEST-ledger-102", "TEST-ledger-101", "TEST-ledger-100" },
                     win.DocRows.Select(r => r.Title));
        win.DocSearch("le");
        Assert.Empty(win.DocRows);
        Assert.Equal(Loc.T("doc.error.TERM_TOO_SHORT"), win.Status);
        win.Close();
    }
}

/// <summary>The document engine through the file host: runs only when ERP_ENGINE_URL names a running
/// engine (scripts/docserver.sh start), selected with --filter Category=Engine.</summary>
[Trait("Category", "Engine")]
public class EngineTests(ITestOutputHelper log)
{
    private const string Shot = """
        const { chromium } = require('playwright');
        (async () => {
          const [url, out] = process.argv.slice(2);
          const browser = await chromium.launch();
          const page = await browser.newPage({ viewport: { width: 1440, height: 900 }, deviceScaleFactor: 1 });
          const external = new Set();
          page.on('request', r => { const h = new URL(r.url()).hostname; if (h !== '127.0.0.1' && h !== 'localhost') external.add(h); });
          await page.goto(url);
          const frame = await (await page.waitForSelector('iframe[name=ed]')).contentFrame();
          await frame.waitForSelector('canvas', { timeout: 60000 });
          await page.waitForTimeout(12000);
          // The engine opens a first-run tour for a new browser profile; it takes keyboard focus, so close it
          // first and report what was closed.
          const open = () => frame.evaluate(() => [...document.querySelectorAll('[role=dialog],[role=alertdialog],dialog[open],.ui-dialog')]
            .filter(e => e.getClientRects().length > 0 && getComputedStyle(e).visibility !== 'hidden')
            .map(e => (e.innerText || '').trim().split('\n')[0]));
          const dismissed = [];
          for (let i = 0; i < 3; i++) {
            const titles = await open();
            if (titles.length === 0) break;
            dismissed.push(...titles);
            await page.keyboard.press('Escape');
            await page.waitForTimeout(700);
            if ((await open()).length === 0) break;
            const close = frame.locator('[role=dialog] button[aria-label], .ui-dialog-titlebar-close').first();
            if (await close.count()) { await close.click(); await page.waitForTimeout(700); }
          }
          const stillOpen = await open();
          await page.screenshot({ path: out });
          await page.mouse.click(560, 400);
          await page.keyboard.press('Control+End');
          await page.keyboard.type(' TEST engine edit');
          await page.keyboard.press('Control+s');
          await page.waitForTimeout(10000);
          await page.close();
          console.log(JSON.stringify({ chromium: browser.version(), external: [...external], dismissed, stillOpen }));
          await browser.close();
        })().catch(e => { console.error(e.message); process.exit(1); });
        """;

    [Theory]
    [InlineData("en")]
    [InlineData("ar")]
    public void Engine_renders_a_stored_document_and_saves_an_edit_as_a_new_version(string lang)
    {
        var engine = Environment.GetEnvironmentVariable("ERP_ENGINE_URL");
        Assert.False(string.IsNullOrEmpty(engine), "set ERP_ENGINE_URL to a running engine (scripts/docserver.sh start)");
        using var w = new Workspace();
        w.SeedCompany();
        using var clerk = w.As(Workspace.Clerk);
        var bytes = DocumentsTests.WordWith(lang == "ar" ? "عقد إيجار المكتب TEST — النسخة الأولى" : "Office lease TEST — first version", lang == "ar");
        var doc = clerk.CreateDocument(Workspace.Company, lang == "ar" ? "عقد الإيجار TEST" : "TEST-office-lease", DocKinds.Word, bytes);
        using var host = new WopiHost(w.Db, new Uri(engine!));
        var lines = new List<string>();
        host.Logged += l => { lock (lines) lines.Add(l); };
        var url = host.Launch(clerk, Workspace.Company, doc, edit: true, lang);

        var script = Path.Combine(w.Dir, "shot.js");
        File.WriteAllText(script, Shot);
        var png = Path.Combine(Shots.Root, "docs", "engine", $"documents-docx-{lang}.png");
        var psi = new ProcessStartInfo("node") { RedirectStandardOutput = true, RedirectStandardError = true, WorkingDirectory = w.Dir };
        foreach (var a in new[] { script, url.ToString(), png }) psi.ArgumentList.Add(a);
        var sw = Stopwatch.StartNew();
        using var p = Process.Start(psi)!;
        var stdout = p.StandardOutput.ReadToEndAsync();
        var stderr = p.StandardError.ReadToEndAsync();
        Assert.True(p.WaitForExit(180_000), "browser did not finish in 180 s");
        log.WriteLine($"node exit {p.ExitCode} after {sw.ElapsedMilliseconds} ms: {stdout.Result.Trim()} {stderr.Result.Trim()}");
        // The engine releases its lock when it unloads the closed document; keep the host up until then (at most 30 s).
        bool Unlocked() { lock (lines) return lines.Any(l => l == $"POST /wopi/files/{doc} 200 UNLOCK"); }
        var wait = Stopwatch.StartNew();
        while (!Unlocked() && wait.ElapsedMilliseconds < 30_000) Thread.Sleep(200);
        log.WriteLine($"unlock seen after {wait.ElapsedMilliseconds} ms: {Unlocked()}");
        string[] seen;
        lock (lines) seen = lines.ToArray();
        foreach (var l in seen) log.WriteLine("host: " + l);
        Assert.Equal(0, p.ExitCode);
        var result = JsonDocument.Parse(stdout.Result.Trim().Split('\n').Last()).RootElement;
        Assert.Equal(0, result.GetProperty("external").GetArrayLength()); // the page made no request off this machine

        Assert.Contains(seen, l => l.StartsWith($"GET /wopi/files/{doc} 200 write", StringComparison.Ordinal));
        Assert.Contains(seen, l => l.StartsWith($"GET /wopi/files/{doc}/contents 200", StringComparison.Ordinal));
        Assert.Contains(seen, l => Regex.IsMatch(l, $@"^POST /wopi/files/{doc}/contents 200 version \d+$"));
        var detail = clerk.DocumentDetail(Workspace.Company, doc);
        Assert.True(detail.Versions.Count >= 2, "the engine's save did not add a version");
        Assert.NotEqual(DocumentsTests.Sha(bytes), detail.Versions.Single(v => v.Id == detail.Document.Version).Sha256);
        Assert.Equal(DocumentsTests.Sha(bytes), DocumentsTests.Sha(clerk.ReadDocument(Workspace.Company, doc, detail.Versions.Min(v => v.Id))));

        var image = Regex.Match(File.ReadAllText(Path.Combine(Shots.Root, "scripts", "docserver.sh")), "IMAGE=\"([^\"]+)\"").Groups[1].Value;
        var manifest = Path.Combine(Shots.Root, "docs", "engine", "manifest.tsv");
        var rows = File.ReadAllLines(manifest).Where(l => !l.StartsWith(Path.GetFileName(png) + "\t", StringComparison.Ordinal)).ToList();
        rows.Add($"{Path.GetFileName(png)}\t{DocumentsTests.Sha(File.ReadAllBytes(png))}\t{image}\t{lang}\theadless Chromium {result.GetProperty("chromium").GetString()} (Playwright) via WopiHost, versions {detail.Versions.Count}");
        File.WriteAllLines(manifest, new[] { rows[0] }.Concat(rows.Skip(1).OrderBy(l => l, StringComparer.Ordinal)));
    }
}
