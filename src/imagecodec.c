#define COBJMACROS
#include "imagecodec.h"
#include <wincodec.h>
#include <objidl.h>
#include <oleauto.h>
#include <propidl.h>
#include <stdint.h>
#define DROP(p)                                                                                    \
    do {                                                                                           \
        if (p) {                                                                                   \
            (p)->lpVtbl->Release(p);                                                               \
            (p) = NULL;                                                                            \
        }                                                                                          \
    } while (0)
static HRESULT encode(IWICImagingFactory *factory, IWICBitmapSource *pixels, UINT w, UINT h,
                      int format, int quality, IStream **out, ULONG *bytes) {
    const GUID *containers[] = {&GUID_ContainerFormatJpeg, &GUID_ContainerFormatPng,
                                &GUID_ContainerFormatBmp, &GUID_ContainerFormatGif};
    IWICBitmapEncoder *encoder = NULL;
    IWICBitmapFrameEncode *frame = NULL;
    IPropertyBag2 *bag = NULL;
    IStream *stream = NULL;
    HRESULT hr = CreateStreamOnHGlobal(NULL, TRUE, &stream);
    if (SUCCEEDED(hr))
        hr = IWICImagingFactory_CreateEncoder(factory, containers[format], NULL, &encoder);
    if (SUCCEEDED(hr))
        hr = IWICBitmapEncoder_Initialize(encoder, stream, WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr))
        hr = IWICBitmapEncoder_CreateNewFrame(encoder, &frame, &bag);
    if (SUCCEEDED(hr) && format == 0) {
        PROPBAG2 option = {0};
        option.pstrName = L"ImageQuality";
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_R4;
        v.fltVal = (float)quality / 100.0f;
        hr = bag ? IPropertyBag2_Write(bag, 1, &option, &v) : E_FAIL;
    }
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_Initialize(frame, bag);
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_SetSize(frame, w, h);
    WICPixelFormatGUID fmt =
        format == 0 || format == 2 ? GUID_WICPixelFormat24bppBGR : GUID_WICPixelFormat32bppBGRA;
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_SetPixelFormat(frame, &fmt);
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_WriteSource(frame, pixels, NULL);
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_Commit(frame);
    if (SUCCEEDED(hr))
        hr = IWICBitmapEncoder_Commit(encoder);
    STATSTG st = {0};
    if (SUCCEEDED(hr))
        hr = IStream_Stat(stream, &st, STATFLAG_NONAME);
    if (SUCCEEDED(hr) && (st.cbSize.HighPart || !st.cbSize.LowPart))
        hr = E_FAIL;
    if (SUCCEEDED(hr)) {
        *out = stream;
        *bytes = st.cbSize.LowPart;
        stream = NULL;
    }
    DROP(bag);
    DROP(frame);
    DROP(encoder);
    DROP(stream);
    return hr;
}
static HRESULT rotate(IWICImagingFactory *factory, IWICBitmapSource **src,
                      WICBitmapTransformOptions flags) {
    if (!flags)
        return S_OK;
    IWICBitmapFlipRotator *r = NULL;
    HRESULT hr = IWICImagingFactory_CreateBitmapFlipRotator(factory, &r);
    if (SUCCEEDED(hr))
        hr = IWICBitmapFlipRotator_Initialize(r, *src, flags);
    if (SUCCEEDED(hr)) {
        DROP(*src);
        *src = (IWICBitmapSource *)r;
    } else
        DROP(r);
    return hr;
}
static WICBitmapTransformOptions orientation(IWICBitmapFrameDecode *frame) {
    IWICMetadataQueryReader *reader = NULL;
    PROPVARIANT v;
    PropVariantInit(&v);
    UINT i = 1;
    if (SUCCEEDED(IWICBitmapFrameDecode_GetMetadataQueryReader(frame, &reader))) {
        if (SUCCEEDED(
                IWICMetadataQueryReader_GetMetadataByName(reader, L"/app1/ifd/{ushort=274}", &v)) &&
            v.vt == VT_UI2)
            i = v.uiVal;
        DROP(reader);
    }
    PropVariantClear(&v);
    const WICBitmapTransformOptions map[] = {
        0,
        0,
        WICBitmapTransformFlipHorizontal,
        WICBitmapTransformRotate180,
        WICBitmapTransformFlipVertical,
        WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal,
        WICBitmapTransformRotate90,
        WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal,
        WICBitmapTransformRotate270};
    return i < 9 ? map[i] : 0;
}
static HRESULT write_new(IStream *stream, ULONG n, const wchar_t *path) {
    LARGE_INTEGER zero = {0};
    HRESULT hr = IStream_Seek(stream, zero, STREAM_SEEK_SET, NULL);
    if (FAILED(hr))
        return hr;
    HANDLE file =
        CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return HRESULT_FROM_WIN32(GetLastError());
    BYTE buf[32768];
    while (n && SUCCEEDED(hr)) {
        ULONG need = n > sizeof buf ? sizeof buf : n, got = 0;
        DWORD written = 0;
        hr = IStream_Read(stream, buf, need, &got);
        if (FAILED(hr) || got != need || !WriteFile(file, buf, got, &written, NULL) ||
            written != got) {
            hr = E_FAIL;
            break;
        }
        n -= got;
    }
    if (SUCCEEDED(hr) && !FlushFileBuffers(file))
        hr = HRESULT_FROM_WIN32(GetLastError());
    CloseHandle(file);
    if (FAILED(hr))
        DeleteFileW(path);
    return hr;
}
HRESULT image_convert(const wchar_t *source, const wchar_t *output, const ImageSettings *s,
                      ULONG *bytes) {
    *bytes = 0;
    if (!s || s->format < 0 || s->format > 3 || s->width > 16000 || s->turn > 3 ||
        s->cap_kb > 1000000 || (s->cap_kb && s->format != 0))
        return E_INVALIDARG;
    IWICImagingFactory *f = NULL;
    IWICBitmapDecoder *d = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICBitmapSource *src = NULL;
    IWICBitmapClipper *clip = NULL;
    IWICBitmapScaler *scaled = NULL;
    IStream *stream = NULL;
    UINT w = 0, h = 0;
    HRESULT hr = CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IWICImagingFactory, (void **)&f);
    if (SUCCEEDED(hr))
        hr = IWICImagingFactory_CreateDecoderFromFilename(f, source, NULL, GENERIC_READ,
                                                          WICDecodeMetadataCacheOnDemand, &d);
    if (SUCCEEDED(hr))
        hr = IWICBitmapDecoder_GetFrame(d, 0, &frame);
    if (SUCCEEDED(hr)) {
        src = (IWICBitmapSource *)frame;
        IWICBitmapSource_AddRef(src);
        hr = rotate(f, &src, orientation(frame));
    }
    if (SUCCEEDED(hr))
        hr = IWICBitmapSource_GetSize(src, &w, &h);
    if (SUCCEEDED(hr) && (!w || !h || (uint64_t)w * h > 64000000))
        hr = E_INVALIDARG;
    if (SUCCEEDED(hr) && s->crop) {
        if (s->x < 0 || s->y < 0 || s->w <= 0 || s->h <= 0 || (uint64_t)s->x + s->w > w ||
            (uint64_t)s->y + s->h > h)
            hr = E_INVALIDARG;
        if (SUCCEEDED(hr))
            hr = IWICImagingFactory_CreateBitmapClipper(f, &clip);
        WICRect rect = {s->x, s->y, s->w, s->h};
        if (SUCCEEDED(hr))
            hr = IWICBitmapClipper_Initialize(clip, src, &rect);
        if (SUCCEEDED(hr)) {
            DROP(src);
            src = (IWICBitmapSource *)clip;
            clip = NULL;
        }
    }
    if (SUCCEEDED(hr))
        hr =
            rotate(f, &src,
                   (WICBitmapTransformOptions)(s->turn |
                                               (s->mirror ? WICBitmapTransformFlipHorizontal : 0)));
    if (SUCCEEDED(hr))
        hr = IWICBitmapSource_GetSize(src, &w, &h);
    if (SUCCEEDED(hr) && s->width && s->width != w) {
        uint64_t nh = ((uint64_t)h * s->width + w / 2) / w;
        if (nh == 0)
            nh = 1;
        if (nh > 16000 || nh * s->width > 64000000)
            hr = E_INVALIDARG;
        if (SUCCEEDED(hr))
            hr = IWICImagingFactory_CreateBitmapScaler(f, &scaled);
        if (SUCCEEDED(hr))
            hr = IWICBitmapScaler_Initialize(scaled, src, s->width, (UINT)nh,
                                             WICBitmapInterpolationModeFant);
        if (SUCCEEDED(hr)) {
            w = s->width;
            h = (UINT)nh;
            DROP(src);
            src = (IWICBitmapSource *)scaled;
            scaled = NULL;
        }
    }
    ULONG n = 0;
    if (SUCCEEDED(hr)) {
        for (int q = 95; q >= 5; q -= 5) {
            hr = encode(f, src, w, h, s->format, q, &stream, &n);
            if (FAILED(hr) || !s->cap_kb || n <= s->cap_kb * 1000UL)
                break;
            DROP(stream);
        }
        if (SUCCEEDED(hr) && !stream)
            hr = HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
    }
    if (SUCCEEDED(hr))
        hr = write_new(stream, n, output);
    if (SUCCEEDED(hr))
        *bytes = n;
    DROP(stream);
    DROP(scaled);
    DROP(clip);
    DROP(src);
    DROP(frame);
    DROP(d);
    DROP(f);
    return hr;
}
HRESULT image_save_png(const wchar_t *out, BYTE *pixels, UINT w, UINT h, UINT stride) {
    if (!w || !h || (uint64_t)w * h > 64000000 || (uint64_t)stride * h > UINT32_MAX)
        return E_INVALIDARG;
    IWICImagingFactory *f = NULL;
    IWICBitmap *b = NULL;
    IStream *st = NULL;
    ULONG size = 0;
    HRESULT hr = CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IWICImagingFactory, (void **)&f);
    if (SUCCEEDED(hr))
        hr = IWICImagingFactory_CreateBitmapFromMemory(f, w, h, &GUID_WICPixelFormat32bppBGR,
                                                       stride, stride * h, pixels, &b);
    if (SUCCEEDED(hr))
        hr = encode(f, (IWICBitmapSource *)b, w, h, 1, 95, &st, &size);
    if (SUCCEEDED(hr))
        hr = write_new(st, size, out);
    DROP(st);
    DROP(b);
    DROP(f);
    return hr;
}
