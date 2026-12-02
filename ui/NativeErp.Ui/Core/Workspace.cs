using System;
using System.IO;

namespace NativeErp.Ui;

/// <summary>Same workspace rules as the Win32 shell: NATIVE_ERP_WORKSPACE or the per-user data directory.</summary>
public static class Workspace
{
    public static string Directory()
    {
        var dir = Environment.GetEnvironmentVariable("NATIVE_ERP_WORKSPACE");
        if (string.IsNullOrEmpty(dir))
            dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "NativeERP");
        System.IO.Directory.CreateDirectory(dir);
        return dir;
    }
    /// <summary>The acting user is the operating-system account name. This identifies; it does not
    /// authenticate: anyone who can write the database file can bypass the application.</summary>
    public static string User() => Environment.UserName;
    public static string DefaultPath() => Path.Combine(Directory(), "records.sqlite3");
    public static Lang Language() =>
        File.Exists(Path.Combine(Directory(), "language.txt")) &&
        File.ReadAllText(Path.Combine(Directory(), "language.txt")).Trim() == "en" ? Lang.En : Lang.Ar;
    public static void SaveLanguage(Lang lang) =>
        File.WriteAllText(Path.Combine(Directory(), "language.txt"), lang == Lang.En ? "en" : "ar");
    public static bool CompactDensity() =>
        File.Exists(Path.Combine(Directory(), "density.txt")) &&
        File.ReadAllText(Path.Combine(Directory(), "density.txt")).Trim() == "compact";
    public static void SaveCompactDensity(bool compact) =>
        File.WriteAllText(Path.Combine(Directory(), "density.txt"), compact ? "compact" : "comfortable");
}
