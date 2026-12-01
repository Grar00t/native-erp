using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text.Json;

namespace NativeErp.Ui.Core;

internal static partial class DocNative
{
    private const string Lib = "erpcore";
    [LibraryImport(Lib, StringMarshalling = StringMarshalling.Utf8)] internal static partial IntPtr doc_pdf_open(string path);
    [LibraryImport(Lib)] internal static partial void doc_pdf_close(IntPtr p);
    [LibraryImport(Lib)] internal static partial int doc_pdf_pages(IntPtr p);
    [LibraryImport(Lib)] internal static partial int doc_pdf_page_size(IntPtr p, int page, out double width, out double height);
    [LibraryImport(Lib)] internal static unsafe partial int doc_pdf_render(IntPtr p, int page, int width, int height, byte* bgra, int stride);
    [LibraryImport(Lib)] internal static partial IntPtr doc_pdf_objects(IntPtr p, int page);
    [LibraryImport(Lib)] internal static partial void doc_free(IntPtr p);
}

public sealed record PdfTextObject(int Index, double Left, double Bottom, double Right, double Top, string Text);

/// <summary>A PDF opened read-only through PDFium (src/pdf.c). Edits are not offered here.</summary>
public sealed class PdfFile : IDisposable
{
    private IntPtr _h;
    public string Path { get; }
    public PdfFile(string path)
    {
        Path = path;
        _h = DocNative.doc_pdf_open(path);
        if (_h == IntPtr.Zero) throw new InvalidOperationException("PDF_OPEN_FAILED");
    }
    public int Pages => DocNative.doc_pdf_pages(_h);
    public (double Width, double Height) Size(int page) =>
        DocNative.doc_pdf_page_size(_h, page, out var w, out var h) != 0 ? (w, h) : (0, 0);

    public unsafe bool Render(int page, int width, int height, IntPtr bgra, int stride) =>
        DocNative.doc_pdf_render(_h, page, width, height, (byte*)bgra, stride) != 0;

    public IReadOnlyList<PdfTextObject> Objects(int page)
    {
        var p = DocNative.doc_pdf_objects(_h, page);
        if (p == IntPtr.Zero) return Array.Empty<PdfTextObject>();
        try
        {
            var list = new List<PdfTextObject>();
            foreach (var e in JsonDocument.Parse(Marshal.PtrToStringUTF8(p)!).RootElement.EnumerateArray())
                list.Add(new PdfTextObject(e.GetProperty("index").GetInt32(), e.GetProperty("left").GetDouble(),
                    e.GetProperty("bottom").GetDouble(), e.GetProperty("right").GetDouble(), e.GetProperty("top").GetDouble(),
                    e.GetProperty("text").GetString() ?? ""));
            return list;
        }
        finally { DocNative.doc_free(p); }
    }
    public void Dispose()
    {
        if (_h != IntPtr.Zero) { DocNative.doc_pdf_close(_h); _h = IntPtr.Zero; }
    }
}
