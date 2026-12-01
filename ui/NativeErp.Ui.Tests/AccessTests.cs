using System;
using System.Collections.Generic;
using System.Linq;
using NativeErp.Ui.Core;
using Xunit;
using Xunit.Abstractions;

namespace NativeErp.Ui.Tests;

/// <summary>Gate P5: roles enforced in the C core, called directly through erp_api (no UI).</summary>
public class AccessTests(ITestOutputHelper log)
{
    /// <summary>One table drives the matrix: role, module, action, expected decision.
    /// Every call below goes through the flat C ABI with the acting user.</summary>
    public static readonly (string Role, string Module, string Action, bool Allow)[] Matrix =
    {
        ("admin", "records", "view", true), ("admin", "records", "create", true),
        ("admin", "purchasing", "view", true), ("admin", "purchasing", "create", true),
        ("admin", "purchasing", "approve", true), ("admin", "accounts", "view", true),
        ("admin", "accounts", "post", true), ("admin", "workspace", "manage_users", true),
        ("clerk", "records", "view", true), ("clerk", "records", "create", true),
        ("clerk", "purchasing", "view", true), ("clerk", "purchasing", "create", true),
        ("clerk", "purchasing", "approve", false), ("clerk", "accounts", "view", true),
        ("clerk", "accounts", "post", false), ("clerk", "workspace", "manage_users", false),
        ("approver", "records", "view", true), ("approver", "records", "create", false),
        ("approver", "purchasing", "view", true), ("approver", "purchasing", "create", false),
        ("approver", "purchasing", "approve", true), ("approver", "accounts", "view", true),
        ("approver", "accounts", "post", true), ("approver", "workspace", "manage_users", false),
        ("viewer", "records", "view", true), ("viewer", "records", "create", false),
        ("viewer", "purchasing", "view", true), ("viewer", "purchasing", "create", false),
        ("viewer", "purchasing", "approve", false), ("viewer", "accounts", "view", true),
        ("viewer", "accounts", "post", false), ("viewer", "workspace", "manage_users", false),
        ("none", "records", "view", false), ("none", "purchasing", "view", false),
        ("none", "accounts", "view", false), ("none", "records", "create", false),
    };

    private static int _n;
    private static string Next(string prefix) => $"TEST-{prefix}-{System.Threading.Interlocked.Increment(ref _n)}";

    /// <summary>Performs the module/action through erp_api as <paramref name="s"/>'s user.
    /// Returns true when the core allowed it, false on DENIED; any other failure fails the test.</summary>
    private static bool Act(Workspace w, ErpStore s, string module, string action)
    {
        const string c = Workspace.Company, d = Workspace.Date;
        try
        {
            switch ($"{module}.{action}")
            {
                case "records.view": s.Page(c, Scope.All, SearchMode.List, "", Scope.All, "", 10); break;
                case "records.create": s.CreateContract(c, Next("C"), "TEST matrix", 100); break;
                case "purchasing.view": s.Pending(c); break;
                case "purchasing.create": s.PurchaseOrder(c, Next("PO"), "TEST matrix", d, "TEST-ITEM-M", 1, 100); break;
                case "purchasing.approve":
                {
                    var po = Next("PO"); var grn = Next("GRN");
                    using (var admin = w.As(Workspace.Admin)) admin.PurchaseOrder(c, po, "TEST matrix", d, "TEST-ITEM-M", 1, 100);
                    using (var clerk = w.As(Workspace.Clerk)) clerk.SubmitReceipt(c, grn, po, d, 1);
                    s.Approve(c, "RECEIPT", grn);
                    break;
                }
                case "accounts.view": if (s.TrialBalance(c, d) == null) throw new ErpException(s.Error); break;
                case "accounts.post": s.CreateAccount(c, Next("ACC"), "اختبار", "TEST", "expense"); break;
                case "workspace.manage_users": s.Grant(Workspace.Viewer, c, "viewer"); break; // company-scoped user management
                default: throw new InvalidOperationException(module + "." + action);
            }
            return true;
        }
        catch (ErpException e) when (e.Message.StartsWith("DENIED"))
        {
            return false;
        }
    }

    private static ErpStore ForRole(Workspace w, string role)
    {
        var user = "TEST-role-" + role;
        using (var admin = w.As(Workspace.Admin))
        {
            admin.AddUser(user);
            if (role != "none") admin.Grant(user, Workspace.Company, role);
        }
        return ErpStore.As(w.Db, user);
    }

    [Fact]
    public void Permission_matrix_matches_the_table()
    {
        using var w = new Workspace();
        w.SeedCompany();
        var users = new Dictionary<string, ErpStore>();
        var mismatches = new List<string>();
        try
        {
            foreach (var role in Matrix.Select(m => m.Role).Distinct()) users[role] = ForRole(w, role);
            foreach (var (role, module, action, allow) in Matrix)
            {
                var got = Act(w, users[role], module, action);
                log.WriteLine($"{role,-9} {module,-11} {action,-13} expected {(allow ? "allow" : "deny "),-5} got {(got ? "allow" : "deny")}");
                if (got != allow) mismatches.Add($"{role} {module}.{action}: expected {allow}, got {got}");
            }
        }
        finally { foreach (var s in users.Values) s.Dispose(); }
        Assert.True(mismatches.Count == 0, string.Join("; ", mismatches));
        log.WriteLine($"matrix rows: {Matrix.Length}, mismatches: 0");
    }

    /// <summary>Every action the UI hides or disables for a viewer, called directly through the C ABI.</summary>
    [Fact]
    public void Hidden_actions_called_directly_are_denied_and_recorded_in_the_hash_chain()
    {
        using var w = new Workspace();
        w.SeedRecords();
        using var viewer = w.As(Workspace.Viewer);
        using var clerk = w.As(Workspace.Clerk);
        using var admin = w.As(Workspace.Admin);
        const string c = Workspace.Company, d = Workspace.Date;
        admin.SubmitReceipt(c, "TEST-GRN-8", "TEST-PO-2", d, 1); // admin is maker here
        var calls = new (string Name, Action Call)[]
        {
            ("create company", () => viewer.CreateCompany("TEST-CO-2", "TEST")),
            ("create contract", () => viewer.CreateContract(c, "TEST-C-9", "TEST", 1)),
            ("contract state", () => viewer.SetContractState(c, "TEST-C-2", close: false)),
            ("purchase order", () => viewer.PurchaseOrder(c, "TEST-PO-9", "TEST", d, "TEST-ITEM-9", 1, 1)),
            ("submit receipt", () => viewer.SubmitReceipt(c, "TEST-GRN-9", "TEST-PO-2", d, 1)),
            ("submit invoice", () => viewer.SubmitInvoice(c, "TEST-INV-9", "TEST-PO-1", d, 1, 12550)),
            ("approve", () => viewer.Approve(c, "RECEIPT", "TEST-GRN-2")),
            ("create account", () => viewer.CreateAccount(c, "TEST-ACC", "اختبار", "TEST", "expense")),
            ("post journal", () => viewer.Post(c, "TEST-J-1", d, "INVENTORY", "AP", 100)),
            ("add user", () => viewer.AddUser("TEST-intruder")),
            ("grant role", () => viewer.Grant(Workspace.Viewer, c, "admin")),
            ("bulk load", () => viewer.BulkBegin()),
            ("clerk approves", () => clerk.Approve(c, "RECEIPT", "TEST-GRN-2")),
            ("maker approves own receipt", () => admin.Approve(c, "RECEIPT", "TEST-GRN-8")),
        };
        var before = admin.Events(c, "DENIED", 1000).GetArrayLength() + admin.Events("*", "DENIED", 1000).GetArrayLength();
        foreach (var (name, call) in calls)
        {
            var e = Assert.Throws<ErpException>(call);
            Assert.StartsWith("DENIED", e.Message);
            log.WriteLine($"{name}: {e.Message}");
        }
        var after = admin.Events(c, "DENIED", 1000).GetArrayLength() + admin.Events("*", "DENIED", 1000).GetArrayLength();
        Assert.Equal(calls.Length, after - before);
        Assert.Contains(admin.Events(c, "DENIED", 1000).EnumerateArray(), e => e.GetProperty("data").GetString()!.Contains("reason=MAKER_CHECKER"));
        Assert.True(admin.VerifyAudit(out var bad), $"chain breaks at event {bad}");
        Assert.Null(admin.Order(c, "TEST-PO-9"));
        Assert.Equal(2, admin.Pending(c).Approval.Count); // TEST-GRN-2 and TEST-GRN-8 still wait
        log.WriteLine($"denied calls: {calls.Length}, DENIED events added: {after - before}, audit_verify: ok");
    }

    [Fact]
    public void Unknown_user_is_denied_everything_and_cannot_bootstrap_a_used_store()
    {
        using var w = new Workspace();
        w.SeedCompany();
        using var stranger = new ErpStore(w.Db, "TEST-stranger"); // bootstrap is a no-op once users exist
        Assert.Empty(stranger.Companies());
        Assert.StartsWith("DENIED", Assert.Throws<ErpException>(() => stranger.Kpis(Workspace.Company)).Message);
        Assert.Empty(stranger.Permissions(Workspace.Company));
    }
}
