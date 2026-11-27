#define COBJMACROS
#include "imagecodec.h"
#include <wincodec.h>
#include <stdio.h>
#include <stdint.h>
#include <wchar.h>
#include <stdlib.h>
#define CK(x)                                                                                      \
    do {                                                                                           \
        ++n;                                                                                       \
        if (!(x)) {                                                                                \
            fprintf(stderr, "image FAIL line %d: %s\n", __LINE__, #x);                             \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
static int bitmap(const wchar_t *path) {
    FILE *f = _wfopen(path, L"wbx");
    if (!f)
        return 0;
    BITMAPFILEHEADER b = {0};
    BITMAPINFOHEADER h = {0};
    b.bfType = 0x4d42;
    b.bfOffBits = sizeof b + sizeof h;
    b.bfSize = b.bfOffBits + 128 * 96 * 3;
    h.biSize = sizeof h;
    h.biWidth = 128;
    h.biHeight = 96;
    h.biPlanes = 1;
    h.biBitCount = 24;
    fwrite(&b, sizeof b, 1, f);
    fwrite(&h, sizeof h, 1, f);
    uint32_t seed = 1;
    for (int i = 0; i < 128 * 96 * 3; i++) {
        seed = seed * 1664525u + 1013904223u;
        fputc((int)(seed >> 24), f);
    }
    return fclose(f) == 0;
}
static int dimensions(const wchar_t *path, UINT *w, UINT *h) {
    IWICImagingFactory *f = NULL;
    IWICBitmapDecoder *d = NULL;
    IWICBitmapFrameDecode *p = NULL;
    HRESULT rc = CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IWICImagingFactory, (void **)&f);
    if (SUCCEEDED(rc))
        rc = IWICImagingFactory_CreateDecoderFromFilename(f, path, NULL, GENERIC_READ,
                                                          WICDecodeMetadataCacheOnDemand, &d);
    if (SUCCEEDED(rc))
        rc = IWICBitmapDecoder_GetFrame(d, 0, &p);
    if (SUCCEEDED(rc))
        rc = IWICBitmapFrameDecode_GetSize(p, w, h);
    if (p)
        IWICBitmapFrameDecode_Release(p);
    if (d)
        IWICBitmapDecoder_Release(d);
    if (f)
        IWICImagingFactory_Release(f);
    return SUCCEEDED(rc);
}
int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    int n = 0;
    wchar_t dir[MAX_PATH], input[MAX_PATH], output[MAX_PATH];
    CK(MultiByteToWideChar(CP_ACP, 0, argv[1], -1, dir, MAX_PATH) > 0);
    swprintf(input, MAX_PATH, L"%ls/sensor.bmp", dir);
    CK(bitmap(input));
    CK(SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED)));
    ImageSettings s = {0};
    s.width = 50;
    s.turn = 1;
    s.mirror = 1;
    s.crop = 1;
    s.x = 2;
    s.y = 3;
    s.w = 100;
    s.h = 50;
    for (int format = 0; format < 4; format++) {
        s.format = format;
        s.cap_kb = format == 0 ? 3 : 0;
        swprintf(output, MAX_PATH, L"%ls/converted-%d", dir, format);
        ULONG bytes = 0;
        CK(SUCCEEDED(image_convert(input, output, &s, &bytes)));
        CK(bytes > 0 && (!s.cap_kb || bytes <= s.cap_kb * 1000));
        UINT w, h;
        CK(dimensions(output, &w, &h) && w == 50 && h == 100);
        CK(FAILED(image_convert(input, output, &s, &bytes)));
    }
    s.format = 0;
    s.cap_kb = 1;
    s.width = 800;
    swprintf(output, MAX_PATH, L"%ls/too-large.jpg", dir);
    ULONG bytes = 1;
    CK(FAILED(image_convert(input, output, &s, &bytes)) && bytes == 0);
    CK(GetFileAttributesW(output) == INVALID_FILE_ATTRIBUTES);
    CoUninitialize();
    printf("image assertions=%d\n", n);
    return 0;
}
