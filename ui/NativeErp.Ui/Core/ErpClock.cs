using System;

namespace NativeErp.Ui.Core;

/// <summary>Fixes the core's single clock (C code and SQLite 'now') for deterministic runs. Call before opening a store.</summary>
public static class ErpClock
{
    private static DateTimeOffset _fixed;
    public static void Fix(DateTimeOffset instant) { _fixed = instant; Native.erp_set_clock_ms(instant.ToUnixTimeMilliseconds()); }
    /// <summary>Moves a fixed clock forward; use instead of sleeping so tests stay deterministic.</summary>
    public static void Advance(TimeSpan by) => Fix(_fixed + by);
    public static void UseSystemClock() => Native.erp_set_clock_ms(long.MinValue);
}
