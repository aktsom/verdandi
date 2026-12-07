/*
 * oled_draw_bench.c: what one redraw of the screen picture (the oled only, what redraw(false) does) costs in the window, the crisp way and the quick way (skin_set_fast), over some window sizes. the SCREEN colour row
 * of SYSTEM > LOOK asks the bridge for such a redraw on every step (docs/port/m56-screen-lag.md): between whole multiples of 128 x 64 the crisp way enlarges to a multiple with nearest and scales down with the best filter.
 *   oled_draw_bench            prints the table (ms per draw)
 *   oled_draw_bench --check    also fails when the quick way is not at least 5 times cheaper than the crisp one at a window between whole multiples, or costs more than 8 ms (generous: a loaded test machine is slow)
 * built with the real device_skin.c: cc -DNORNS_LINUX_DESKTOP linux/tests/oled_draw_bench.c matron/src/platform/macos/device_skin.c matron/src/platform/macos/window_keys.c $(pkg-config --cflags --libs cairo) -lm
 */
#include <cairo.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "device_skin.h"

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

int main(int argc, char **argv) {
    int check = argc > 1 && strcmp(argv[1], "--check") == 0, fails = 0;
    cairo_surface_t *oled = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 128, 64);
    uint32_t *p = (uint32_t *)cairo_image_surface_get_data(oled);
    int stride = cairo_image_surface_get_stride(oled) / 4;
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 128; x++) {
            int g = ((x / 8 + y / 8) % 16) * 17;
            p[y * stride + x] = (uint32_t)(g << 16 | g << 8 | g);
        }
    }
    cairo_surface_mark_dirty(oled);
    static const int sizes[][2] = {{900, 640}, {1100, 780}, {1440, 900}, {1920, 1080}, {2560, 1440}, {2880, 1800}};
    printf("%-12s %12s %12s %8s\n", "window", "crisp ms", "quick ms", "ratio");
    for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        int w = sizes[i][0], h = sizes[i][1];
        skin_geom_t g;
        skin_geom(w, h, &g);
        cairo_surface_t *canvas = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
        double t[2];
        for (int fast = 0; fast < 2; fast++) {
            skin_set_fast(fast);
            cairo_t *cr = cairo_create(canvas);
            skin_draw_oled(cr, &g, oled); // (warm up)
            double t0 = now_ms();
            const int n = 40;
            for (int k = 0; k < n; k++) {
                skin_draw_oled(cr, &g, oled);
                cairo_surface_flush(canvas);
            }
            t[fast] = (now_ms() - t0) / n;
            cairo_destroy(cr);
        }
        skin_set_fast(0);
        if (check && g.oled_w != 128 * g.oled_px && (t[1] * 5 > t[0] || t[1] > 8.0)) {
            printf("FAIL %dx%d: the quick way (%.2f ms) is not 5 times cheaper than the crisp way (%.2f ms) or is over 8 ms\n", w, h, t[1], t[0]);
            fails++;
        }
        printf("%4dx%-7d %12.2f %12.2f %8.1f   (oled %dx%d, %s)\n", w, h, t[0], t[1], t[1] > 0 ? t[0] / t[1] : 0.0, g.oled_w, g.oled_h,
               g.oled_w == 128 * g.oled_px ? "whole multiple" : "in-between");
        cairo_surface_destroy(canvas);
    }
    if (check) printf(fails == 0 ? "oled_draw_bench: all passed\n" : "oled_draw_bench: %d failed\n", fails);
    return fails == 0 ? 0 : 1;
}
