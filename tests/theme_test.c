#include "theme.h"
#include <math.h>
#include <stdio.h>

#define SWATCH(key, r, g, b, role) {#key, r, g, b, role},
static const struct {
    const char *name;
    int r, g, b, roles;
} palette[] = {NATIVE_PALETTE(SWATCH)};
static double linear(int channel) {
    double c = channel / 255.0;
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}
static double luminance(NativeColor key) {
    return 0.2126 * linear(palette[key].r) + 0.7152 * linear(palette[key].g) +
           0.0722 * linear(palette[key].b);
}
int main(void) {
    static const struct {
        NativeColor fg, bg;
        int body;
    } pairs[] = {{NATIVE_CHROME_TEXT, NATIVE_CHROME, 1},
                 {NATIVE_RAIL_IDLE, NATIVE_CHROME, 1},
                 {NATIVE_INK, NATIVE_CANVAS, 1},
                 {NATIVE_INK, NATIVE_CARD, 1},
                 {NATIVE_INK2, NATIVE_CARD, 1},
                 {NATIVE_INK2, NATIVE_CANVAS, 1},
                 {NATIVE_CHROME_TEXT, NATIVE_ACCENT, 1},
                 {NATIVE_ACCENT, NATIVE_CANVAS, 1},
                 {NATIVE_PILL_OK_TEXT, NATIVE_PILL_OK_BG, 1},
                 {NATIVE_PILL_WARN_TEXT, NATIVE_PILL_WARN_BG, 1},
                 {NATIVE_PILL_BAD_TEXT, NATIVE_PILL_BAD_BG, 1},
                 {NATIVE_INK, NATIVE_KPI_PENDING_BG, 1},
                 {NATIVE_AZURE_REF, NATIVE_CARD, 0},
                 {NATIVE_CHART_CYAN, NATIVE_CARD, 0},
                 {NATIVE_CHART_PURPLE, NATIVE_CARD, 0},
                 {NATIVE_CHART_AMBER, NATIVE_CARD, 0},
                 {NATIVE_CHART_SLATE, NATIVE_CARD, 0}};
    int bad = 0;
    for (size_t i = 0; i < sizeof pairs / sizeof *pairs; ++i) {
        NativeColor f = pairs[i].fg, b = pairs[i].bg;
        double a = luminance(f), z = luminance(b);
        double ratio = (fmax(a, z) + 0.05) / (fmin(a, z) + 0.05);
        /* Purple and slate are specified as AA even though the application reserves them for
         * charts. */
        double floor =
            pairs[i].body || f == NATIVE_CHART_PURPLE || f == NATIVE_CHART_SLATE ? 4.5 : 3.0;
        printf("%s #%02X%02X%02X / %s #%02X%02X%02X %.4f floor %.1f\n", palette[f].name,
               palette[f].r, palette[f].g, palette[f].b, palette[b].name, palette[b].r,
               palette[b].g, palette[b].b, ratio, floor);
        if (ratio < floor || (pairs[i].body && !(palette[f].roles & NATIVE_TEXT)))
            ++bad;
    }
    if (palette[NATIVE_AZURE_REF].roles != NATIVE_GRAPHIC)
        ++bad;
#define GRID_VALUE(name, value) NATIVE_##name
    const int metrics[] = {NATIVE_GRID_METRICS(GRID_VALUE)};
#undef GRID_VALUE
    for (size_t i = 0; i < sizeof metrics / sizeof *metrics; ++i)
        if (metrics[i] <= 0 || metrics[i] % NATIVE_UNIT != 0)
            ++bad;
    if (NATIVE_UNIT != 4 || NATIVE_BORDER != 1 || NATIVE_FOCUS_RING != 1 || NATIVE_HOVER_RING != 1)
        ++bad;
    return bad != 0;
}
