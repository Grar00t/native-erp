using System;
using System.IO;
using NativeErp.Ui;
using Xunit;

namespace NativeErp.Ui.Tests;

/// <summary>Binds the README's statements about identity and storage.</summary>
public class WorkspaceTests
{
    [Fact]
    public void Acting_user_is_the_operating_system_account_and_no_password_is_stored()
    {
        Assert.Equal(Environment.UserName, NativeErp.Ui.Workspace.User());
        using var w = new Workspace();
        w.SeedCompany();
        using (var s = w.As(Workspace.Admin)) s.CreateContract(Workspace.Company, "TEST-C-1", "TEST", 1);
        // The users table has no secret column: identification only.
        var bytes = File.ReadAllText(w.Db, System.Text.Encoding.Latin1);
        Assert.Contains("CREATE TABLE users(name TEXT PRIMARY KEY", bytes);
        Assert.DoesNotContain("password", bytes, StringComparison.OrdinalIgnoreCase);
    }

    [Fact]
    public void First_user_of_an_empty_workspace_becomes_administrator()
    {
        using var w = new Workspace();
        using var first = w.As(Workspace.Admin);
        Assert.Contains("workspace.create_company", first.Permissions("*"));
        using var second = new NativeErp.Ui.Core.ErpStore(w.Db, "TEST-second");
        Assert.Empty(second.Permissions("*"));
    }
}
