using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Xml.Linq;

namespace NativeErp.Ui.Core;

/// <summary>
/// The local file host the document engine reads and writes through (WOPI CheckFileInfo, GetFile,
/// PutFile, Lock/Unlock). It listens on 127.0.0.1 only and decides nothing itself: every request
/// carries a token the core issued for one document, one user and one permission, and the core
/// checks it on every call and records each refusal. PutFile adds a version; nothing is overwritten.
/// </summary>
public sealed class WopiHost : IDisposable
{
    public const long MaxBytes = 256L << 20; // the core refuses larger content
    public const int TokenSeconds = 3600;     // the core's maximum token lifetime

    private readonly ErpStore _store;
    private readonly HttpListener _listener = new();
    private readonly Task _loop;
    private readonly Dictionary<long, (string Id, DateTime Until)> _locks = new();
    private readonly Dictionary<string, (long Doc, string Ext, string Access, long UntilMs, string Lang, bool Edit)> _launches = new();
    private readonly object _gate = new();
    private readonly HttpClient _http = new(new HttpClientHandler { UseProxy = false }) { Timeout = TimeSpan.FromSeconds(10) };

    public Uri Base { get; }
    public Uri? Engine { get; }
    /// <summary>One line per request: method, path, status, outcome. No token values.</summary>
    public event Action<string>? Logged;

    public WopiHost(string db, Uri? engine = null)
    {
        _store = new ErpStore(db, "wopi-host", bootstrap: false); // every call acts as the token's user
        Engine = engine;
        var host = Environment.GetEnvironmentVariable("WOPI_HOST") ?? "127.0.0.1";
        var ip = IPAddress.TryParse(host, out var parsed) ? parsed : IPAddress.Any;
        var probe = new TcpListener(ip, 0);
        probe.Start();
        var port = ((IPEndPoint)probe.LocalEndpoint).Port;
        probe.Stop();
        Base = new Uri($"http://{host}:{port}/");
        _listener.Prefixes.Add(host is "127.0.0.1" or "localhost" ? Base.ToString() : $"http://+:{port}/");
        _listener.Start();
        _loop = Task.Run(Serve);
    }

    /// <summary>The access token the engine presents: the user (base64url) and the core's token.</summary>
    public static string AccessToken(string user, string token) =>
        Convert.ToBase64String(Encoding.UTF8.GetBytes(user)).TrimEnd('=').Replace('+', '-').Replace('/', '_') + "." + token;

    private static bool ParseToken(string access, out string user, out string token)
    {
        user = token = "";
        var dot = access.IndexOf('.');
        if (dot <= 0 || access.Length - dot - 1 != 64) return false;
        try
        {
            var b = access[..dot].Replace('-', '+').Replace('_', '/');
            user = Encoding.UTF8.GetString(Convert.FromBase64String(b.PadRight(b.Length + (4 - b.Length % 4) % 4, '=')));
        }
        catch (FormatException) { return false; }
        token = access[(dot + 1)..];
        return user.Length is > 0 and <= 96;
    }

    public string WopiSrc(long doc) => new Uri(Base, "wopi/files/" + doc.ToString(CultureInfo.InvariantCulture)).ToString();

    /// <summary>Issues a token as <paramref name="actor"/> and returns a one-time page URL that opens the
    /// document in the engine. The core refuses (and records) a user without the permission.</summary>
    public Uri Launch(ErpStore actor, string company, long doc, bool edit, string lang)
    {
        var detail = actor.DocumentDetail(company, doc);
        var token = actor.DocumentToken(company, doc, edit ? "edit" : "view", TokenSeconds);
        var id = Convert.ToHexString(RandomNumberGenerator.GetBytes(16)).ToLowerInvariant();
        var until = DateTimeOffset.UtcNow.AddSeconds(TokenSeconds).ToUnixTimeMilliseconds();
        lock (_gate) _launches[id] = (doc, DocKinds.Extension(detail.Document.Mime).TrimStart('.'), AccessToken(actor.User, token), until, lang, edit);
        return new Uri(Base, "host/" + id);
    }

    /// <summary>The engine's editor (or viewer) URL for a file extension, read from its discovery XML.</summary>
    public async Task<string> ActionUrl(string ext, bool edit)
    {
        if (Engine == null) throw new InvalidOperationException("no document engine configured");
        var xml = XDocument.Parse(await _http.GetStringAsync(new Uri(Engine, "hosting/discovery")));
        var actions = xml.Descendants("action").Where(a => (string?)a.Attribute("ext") == ext).ToList();
        var pick = actions.FirstOrDefault(a => (string?)a.Attribute("name") == (edit ? "edit" : "view"))
                   ?? actions.FirstOrDefault() ?? throw new InvalidOperationException("engine has no action for ." + ext);
        return Regex.Replace((string)pick.Attribute("urlsrc")!, "<[^>]*>", "").TrimEnd('?', '&');
    }

    private async Task Serve()
    {
        while (true)
        {
            HttpListenerContext c;
            try { c = await _listener.GetContextAsync(); }
            catch (Exception e) when (e is HttpListenerException or ObjectDisposedException or InvalidOperationException) { return; }
            var line = $"{c.Request.HttpMethod} {c.Request.Url!.AbsolutePath}";
            try { line += " " + await Handle(c); }
            catch (Exception e) when (e is not OutOfMemoryException)
            {
                line += $" 500 {e.GetType().Name}";
                Send(c, 500, Array.Empty<byte>(), "text/plain");
            }
            Logged?.Invoke(line);
        }
    }

    private static void Send(HttpListenerContext c, int status, byte[] body, string type, Dictionary<string, string>? headers = null)
    {
        try
        {
            c.Response.StatusCode = status;
            c.Response.ContentType = type;
            c.Response.Headers["Cache-Control"] = "no-store";
            foreach (var (k, v) in headers ?? new()) c.Response.Headers[k] = v;
            c.Response.ContentLength64 = body.Length;
            c.Response.OutputStream.Write(body);
            c.Response.Close();
        }
        catch (Exception e) when (e is HttpListenerException or ObjectDisposedException or System.IO.IOException) { }
    }

    private static void Json(HttpListenerContext c, object value, Dictionary<string, string>? headers = null) =>
        Send(c, 200, JsonSerializer.SerializeToUtf8Bytes(value), "application/json", headers);

    private async Task<string> Handle(HttpListenerContext c)
    {
        var parts = c.Request.Url!.AbsolutePath.Trim('/').Split('/');
        var method = c.Request.HttpMethod;
        if (parts.Length == 2 && parts[0] == "host" && method == "GET") return await HostPage(c, parts[1]);
        if (parts.Length < 3 || parts[0] != "wopi" || parts[1] != "files"
            || !long.TryParse(parts[2], NumberStyles.None, CultureInfo.InvariantCulture, out var doc) || doc <= 0)
        { Send(c, 404, Array.Empty<byte>(), "text/plain"); return "404"; }

        var contents = parts.Length == 4 && parts[3] == "contents";
        if (parts.Length > 4 || (parts.Length == 4 && !contents)) { Send(c, 404, Array.Empty<byte>(), "text/plain"); return "404"; }
        var overrideOp = c.Request.Headers["X-WOPI-Override"] ?? "";
        var need = method == "GET" ? "view" : "edit";
        if (!ParseToken(c.Request.QueryString["access_token"] ?? "", out var user, out var token))
        { Send(c, 401, Array.Empty<byte>(), "text/plain"); return "401 MALFORMED_TOKEN"; }
        var actor = _store.ActAs(user);
        DocGrant grant;
        try { grant = actor.CheckDocumentToken(token, doc, need); }
        catch (ErpException e) { Send(c, 401, Array.Empty<byte>(), "text/plain"); return "401 " + e.Message; }

        if (method == "GET" && !contents) return CheckFileInfo(c, actor, grant, doc);
        if (method == "GET") { var v = actor.DocumentDetail(grant.Company, doc).Document.Version; Send(c, 200, actor.ReadDocument(grant.Company, doc), "application/octet-stream", new() { ["X-WOPI-ItemVersion"] = v.ToString(CultureInfo.InvariantCulture) }); return "200"; }
        if (method == "POST" && contents) return PutFile(c, actor, grant, doc);
        if (method == "POST") return LockOp(c, doc, overrideOp, c.Request.Headers["X-WOPI-Lock"] ?? "", c.Request.Headers["X-WOPI-OldLock"]);
        Send(c, 405, Array.Empty<byte>(), "text/plain");
        return "405";
    }

    private static string CheckFileInfo(HttpListenerContext c, ErpStore actor, DocGrant grant, long doc)
    {
        var d = actor.DocumentDetail(grant.Company, doc).Document;
        var write = grant.Bits.HasFlag(DocBits.Edit);
        Json(c, new Dictionary<string, object>
        {
            ["BaseFileName"] = d.Title + DocKinds.Extension(d.Mime), ["Size"] = d.Size, ["Version"] = d.Version.ToString(CultureInfo.InvariantCulture),
            ["OwnerId"] = d.CreatedBy, ["UserId"] = actor.User, ["UserFriendlyName"] = actor.User,
            ["UserCanWrite"] = write, ["ReadOnly"] = !write, ["SupportsUpdate"] = write, ["SupportsLocks"] = true,
            ["UserCanNotWriteRelative"] = true, ["UserCanRename"] = false, ["DisablePrint"] = false, ["DisableExport"] = false,
            ["LastModifiedTime"] = d.UpdatedAt,
        });
        return "200 " + (write ? "write" : "read");
    }

    private string PutFile(HttpListenerContext c, ErpStore actor, DocGrant grant, long doc)
    {
        var presented = c.Request.Headers["X-WOPI-Lock"] ?? "";
        lock (_gate)
            if (_locks.TryGetValue(doc, out var held) && held.Until > DateTime.UtcNow && held.Id != presented)
            { Send(c, 409, Array.Empty<byte>(), "text/plain", new() { ["X-WOPI-Lock"] = held.Id }); return "409 LOCKED"; }
        if (c.Request.ContentLength64 > MaxBytes) { Send(c, 413, Array.Empty<byte>(), "text/plain"); return "413"; }
        using var body = new System.IO.MemoryStream();
        c.Request.InputStream.CopyTo(body);
        if (body.Length > MaxBytes) { Send(c, 413, Array.Empty<byte>(), "text/plain"); return "413"; }
        long version;
        try { version = actor.AddDocumentVersion(grant.Company, doc, body.ToArray()); }
        catch (ErpException e) { Send(c, e.Message.StartsWith("DENIED", StringComparison.Ordinal) ? 401 : 400, Array.Empty<byte>(), "text/plain"); return "refused " + e.Message; }
        Json(c, new Dictionary<string, object> { ["LastModifiedTime"] = DateTime.UtcNow.ToString("o", CultureInfo.InvariantCulture) },
             new() { ["X-WOPI-ItemVersion"] = version.ToString(CultureInfo.InvariantCulture) });
        return "200 version " + version.ToString(CultureInfo.InvariantCulture);
    }

    private string LockOp(HttpListenerContext c, long doc, string op, string id, string? old)
    {
        lock (_gate)
        {
            _locks.TryGetValue(doc, out var held);
            var live = held.Id != null && held.Until > DateTime.UtcNow;
            string Conflict() { Send(c, 409, Array.Empty<byte>(), "text/plain", new() { ["X-WOPI-Lock"] = live ? held.Id : "" }); return "409 " + op; }
            switch (op)
            {
                case "GET_LOCK": Send(c, 200, Array.Empty<byte>(), "text/plain", new() { ["X-WOPI-Lock"] = live ? held.Id : "" }); return "200 GET_LOCK";
                case "LOCK" when old != null:
                case "REFRESH_LOCK":
                    if (!live || held.Id != (old ?? id)) return Conflict();
                    _locks[doc] = (id, DateTime.UtcNow.AddMinutes(30));
                    break;
                case "LOCK":
                    if (live && held.Id != id) return Conflict();
                    _locks[doc] = (id, DateTime.UtcNow.AddMinutes(30));
                    break;
                case "UNLOCK":
                    if (!live || held.Id != id) return Conflict();
                    _locks.Remove(doc);
                    break;
                default:
                    Send(c, 501, Array.Empty<byte>(), "text/plain");
                    return "501 " + op;
            }
        }
        Send(c, 200, Array.Empty<byte>(), "text/plain");
        return "200 " + op;
    }

    /// <summary>One-time page that posts the access token to the engine in a form body, so the token
    /// never appears in a URL.</summary>
    private async Task<string> HostPage(HttpListenerContext c, string id)
    {
        (long Doc, string Ext, string Access, long UntilMs, string Lang, bool Edit) launch;
        lock (_gate)
        {
            if (!_launches.Remove(id, out launch) || launch.UntilMs < DateTimeOffset.UtcNow.ToUnixTimeMilliseconds())
            { Send(c, 404, Array.Empty<byte>(), "text/plain"); return "404 LAUNCH"; }
        }
        var action = await ActionUrl(launch.Ext, launch.Edit);
        var lang = launch.Lang == "ar" ? "ar" : "en";
        var url = $"{action}{(action.Contains('?') ? "&" : "?")}WOPISrc={Uri.EscapeDataString(WopiSrc(launch.Doc))}&lang={lang}";
        string A(string s) => WebUtility.HtmlEncode(s);
        var html = $"<!DOCTYPE html><html lang=\"{lang}\"><head><meta charset=\"utf-8\"><title>document</title></head><body style=\"margin:0\">" +
                   $"<form id=\"f\" target=\"ed\" method=\"post\" action=\"{A(url)}\">" +
                   $"<input type=\"hidden\" name=\"access_token\" value=\"{A(launch.Access)}\">" +
                   $"<input type=\"hidden\" name=\"access_token_ttl\" value=\"{launch.UntilMs.ToString(CultureInfo.InvariantCulture)}\"></form>" +
                   "<iframe name=\"ed\" style=\"border:0;width:100vw;height:100vh;display:block\"></iframe>" +
                   "<script>document.getElementById('f').submit()</script></body></html>";
        Send(c, 200, Encoding.UTF8.GetBytes(html), "text/html; charset=utf-8");
        return "200 LAUNCH";
    }

    public void Dispose()
    {
        try { _listener.Stop(); _listener.Close(); } catch (ObjectDisposedException) { }
        try { _loop.Wait(TimeSpan.FromSeconds(2)); } catch (AggregateException) { }
        _http.Dispose();
        _store.Dispose();
    }
}
