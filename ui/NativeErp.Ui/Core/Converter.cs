using System;
using System.Diagnostics;
using System.IO;

namespace NativeErp.Ui.Core;

/// <summary>Word, Sheet and Slides files to PDF with headless LibreOffice, so the PDF inspector can show
/// and print them. Each conversion runs in its own directory with its own LibreOffice profile.</summary>
public static class Converter
{
    private static readonly Lazy<string?> Found = new(Find);
    public static string? Executable => Found.Value;
    /// <summary>The last command line run, for test receipts.</summary>
    public static string LastCommand { get; private set; } = "";

    private static string? Find()
    {
        var configured = Environment.GetEnvironmentVariable("NATIVE_ERP_SOFFICE");
        if (!string.IsNullOrEmpty(configured)) return File.Exists(configured) ? configured : null;
        var names = OperatingSystem.IsWindows() ? new[] { "soffice.exe" } : new[] { "soffice", "libreoffice" };
        foreach (var dir in (Environment.GetEnvironmentVariable("PATH") ?? "").Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries))
            foreach (var name in names)
                if (File.Exists(Path.Combine(dir, name))) return Path.Combine(dir, name);
        return null;
    }

    public static string ToPdf(byte[] bytes, string extension, string dir)
    {
        var exe = Executable ?? throw new InvalidOperationException("LibreOffice (soffice) was not found");
        Directory.CreateDirectory(dir);
        var input = Path.Combine(dir, "document" + extension);
        File.WriteAllBytes(input, bytes);
        var psi = new ProcessStartInfo(exe) { RedirectStandardOutput = true, RedirectStandardError = true, UseShellExecute = false };
        foreach (var a in new[] { "--headless", "--norestore", "--nolockcheck", "-env:UserInstallation=" + new Uri(Path.Combine(dir, "profile")).AbsoluteUri,
                                  "--convert-to", "pdf", "--outdir", dir, input })
            psi.ArgumentList.Add(a);
        LastCommand = exe + " " + string.Join(" ", psi.ArgumentList);
        using var p = Process.Start(psi) ?? throw new InvalidOperationException("cannot start " + exe);
        var stderr = p.StandardError.ReadToEndAsync();
        _ = p.StandardOutput.ReadToEndAsync();
        if (!p.WaitForExit(120_000)) { p.Kill(true); throw new InvalidOperationException("conversion timed out after 120 s"); }
        var output = Path.Combine(dir, "document.pdf");
        if (p.ExitCode != 0 || !File.Exists(output))
            throw new InvalidOperationException($"conversion failed: exit {p.ExitCode} {stderr.Result.Trim()}");
        return output;
    }
}
