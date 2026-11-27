#ifndef NATIVE_ERP_IMAGE_H
#define NATIVE_ERP_IMAGE_H
#include <windows.h>
typedef struct {
    int format; /* 0 JPEG, 1 PNG, 2 BMP, 3 GIF */
    UINT width, cap_kb, turn, mirror;
    int crop;
    LONG x, y, w, h;
} ImageSettings;
HRESULT image_save_png(const wchar_t *out, BYTE *pixels, UINT w, UINT h, UINT stride);
HRESULT image_convert(const wchar_t *source, const wchar_t *output, const ImageSettings *settings,
                      ULONG *bytes);
#endif
