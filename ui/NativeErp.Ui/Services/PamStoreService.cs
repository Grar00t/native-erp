using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using NativeErp.Ui.Core;

namespace NativeErp.Ui.Services;

/// <summary>Bounded native reads run on workers; callers decide when another cursor page is needed.</summary>
public sealed class PamStoreService(ErpStore store)
{
    public Task<PamPage> ReadPageAsync(string company, string department, string queue, string term,
        long after, int pageSize, CancellationToken cancellationToken = default)
    {
        if (pageSize is < 1 or > 500) throw new ArgumentOutOfRangeException(nameof(pageSize));
        if (after < 0) throw new ArgumentOutOfRangeException(nameof(after));
        return Task.Run(() =>
        {
            cancellationToken.ThrowIfCancellationRequested();
            var page = store.PamPage(company, department, queue, term, after, pageSize);
            cancellationToken.ThrowIfCancellationRequested();
            return page;
        }, cancellationToken);
    }

    public async IAsyncEnumerable<PamRow> ReadRowsAsync(string company, string department, string queue,
        string term = "", int pageSize = 100, [EnumeratorCancellation] CancellationToken cancellationToken = default)
    {
        long cursor = 0;
        while (true)
        {
            var page = await ReadPageAsync(company, department, queue, term, cursor, pageSize, cancellationToken).ConfigureAwait(false);
            foreach (var row in page.Rows)
            {
                cancellationToken.ThrowIfCancellationRequested();
                yield return row;
            }
            if (page.Next is not { } next) yield break;
            if (next <= cursor) throw new InvalidOperationException("PAM_CURSOR_NOT_ADVANCING");
            cursor = next;
        }
    }
}
