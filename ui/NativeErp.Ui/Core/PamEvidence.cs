using System;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;

namespace NativeErp.Ui.Core;

/// <summary>Local evidence I/O. Call on a worker after the core authorizes the action.</summary>
internal static class PamEvidence
{
    private const string Prefix = "pam-documents/";
    private const int BufferSize = 64 * 1024;

    private static void RejectLink(string path)
    {
        if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            throw new IOException("UNSAFE_DOCUMENT_PATH");
    }

    private static string DirectoryPath(string workspace)
    {
        var root = Path.GetFullPath(workspace);
        RejectLink(root);
        var directory = Path.Combine(root, "pam-documents");
        if (Directory.Exists(directory) || File.Exists(directory)) RejectLink(directory);
        return directory;
    }

    private static string Resolve(string workspace, string relative)
    {
        if (!relative.StartsWith(Prefix, StringComparison.Ordinal))
            throw new IOException("UNSAFE_DOCUMENT_PATH");
        var name = relative[Prefix.Length..];
        if (name.Length == 0 || name is "." or ".." || name.IndexOfAny(new[] { '/', '\\', ':' }) >= 0)
            throw new IOException("UNSAFE_DOCUMENT_PATH");
        foreach (var c in name)
            if (char.IsControl(c)) throw new IOException("UNSAFE_DOCUMENT_PATH");
        var path = Path.Combine(DirectoryPath(workspace), name);
        if (File.Exists(path)) RejectLink(path);
        return path;
    }

    private static string Filename(string source)
    {
        var name = Path.GetFileName(source);
        var safe = new StringBuilder();
        var bytes = 0;
        foreach (var rune in name.EnumerateRunes())
        {
            var value = rune.ToString();
            if (rune.Value < 32 || rune.Value == 127 || value.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 || value is "/" or "\\" or ":")
                value = "_";
            var length = Encoding.UTF8.GetByteCount(value);
            if (bytes + length > 120) break;
            safe.Append(value);
            bytes += length;
        }
        return safe.Length == 0 ? "document" : safe.ToString();
    }

    /// <summary>Stages a bounded stream, hashes the copied bytes, and registers a unique final path.</summary>
    public static void Attach(ErpStore store, string company, long asset, string kind, string source, string workspace)
    {
        // An unauthorized/invalid action must not create any file or directory.
        store.PamDocumentValidate(company, asset, kind);
        var directory = DirectoryPath(workspace);
        var createdDirectory = !Directory.Exists(directory);
        var token = Guid.NewGuid().ToString("N");
        var relative = Prefix + asset + "-" + token + "-" + Filename(source);
        var final = Path.Combine(directory, relative[Prefix.Length..]);
        var staging = Path.Combine(directory, "." + token + ".part");
        var finalCreated = false;
        var registered = false;
        try
        {
            Directory.CreateDirectory(directory);
            RejectLink(directory);
            string digest;
            using (var input = new FileStream(source, FileMode.Open, FileAccess.Read, FileShare.Read, BufferSize, FileOptions.SequentialScan))
            using (var output = new FileStream(staging, FileMode.CreateNew, FileAccess.Write, FileShare.None, BufferSize, FileOptions.SequentialScan))
            using (var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256))
            {
                var buffer = new byte[BufferSize];
                int count;
                while ((count = input.Read(buffer, 0, buffer.Length)) != 0)
                {
                    output.Write(buffer, 0, count);
                    hash.AppendData(buffer, 0, count);
                }
                output.Flush(flushToDisk: true);
                digest = Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant();
            }
            RejectLink(directory);
            File.Move(staging, final, overwrite: false);
            finalCreated = true;
            store.PamDocumentAdd(company, asset, kind, relative, digest);
            registered = true;
        }
        finally
        {
            if (!registered)
            {
                if (finalCreated) File.Delete(final);
                File.Delete(staging);
                if (createdDirectory && Directory.Exists(directory) && !Directory.EnumerateFileSystemEntries(directory).Any())
                    Directory.Delete(directory);
            }
        }
    }

    /// <summary>Returns a status code for the actual workspace file; metadata comes from the core.</summary>
    public static string Verify(string workspace, string relative, string expectedDigest)
    {
        try
        {
            var path = Resolve(workspace, relative);
            using var input = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, BufferSize, FileOptions.SequentialScan);
            var actual = SHA256.HashData(input);
            var expected = Convert.FromHexString(expectedDigest);
            return expected.Length == actual.Length && CryptographicOperations.FixedTimeEquals(actual, expected) ? "verified" : "mismatch";
        }
        catch (FileNotFoundException) { return "missing"; }
        catch (DirectoryNotFoundException) { return "missing"; }
        catch (IOException e) when (e.Message == "UNSAFE_DOCUMENT_PATH") { return "unsafe"; }
    }
}
