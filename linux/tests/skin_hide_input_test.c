/*
 * skin_hide_input_test.c (P2y, S1): the plug-in's window has no MIC / SYS / OFF button. skin_hide_input(1) takes it out of the hit-testing and out of the drawing; the default (0) changes nothing, so the
 * standalone, the Mac and Linux keep the button. device_skin.c built -DNORNS_LINUX_DESKTOP, as on Windows:
 *   cc -std=gnu11 -DNORNS_LINUX_DESKTOP -I matron/src/platform/macos $(pkg-config --cflags cairo) linux/tests/skin_hide_input_test.c matron/src/platform/macos/device_skin.c \
 *      matron/src/platform/macos/window_keys.c -o /tmp/shi $(pkg-config --libs cairo) -lm && /tmp/shi
 */
#include <cairo.h>
#include <stdio.h>
#include <string.h>

#include "device_skin.h"

static int fails = 0;
#define CHECK(c, what)                          \
    do {                                        \
        if (!(c)) {                             \
            fails++;                            \
            printf("FAIL %s\n", what);          \
        }                                       \
    } while (0)

// the ids that any point of the window hits, and the number of points that hit SKIN_MIC
static int count_hits(const skin_geom_t *g, int id) {
    int n = 0;
    for (double y = 0; y < g->h; y += 2) {
        for (double x = 0; x < g->w; x += 2) {
            if (skin_hit(g, x, y) == id) {
                n++;
            }
        }
    }
    return n;
}

// the pixels the buttons row draws, as a checksum of the window image
static unsigned long image_sum(const skin_geom_t *g, int w, int h) {
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t *cr = cairo_create(s);
    skin_state_t st;
    memset(&st, 0, sizeof st);
    st.input = SKIN_INPUT_MIC;
    skin_draw_static(cr, g);
    skin_draw_controls(cr, g, &st);
    cairo_surface_flush(s);
    const unsigned char *d = cairo_image_surface_get_data(s);
    int stride = cairo_image_surface_get_stride(s);
    unsigned long sum = 0;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w * 4; x++) {
            sum = sum * 31 + d[y * stride + x];
        }
    }
    cairo_destroy(cr);
    cairo_surface_destroy(s);
    return sum;
}

int main(void) {
    int w = 992, h = 662;
    skin_geom_t g;
    skin_geom(w, h, &g);
    int mic_before = count_hits(&g, SKIN_MIC), grid_before = count_hits(&g, SKIN_GRID);
    unsigned long img_before = image_sum(&g, w, h);
    CHECK(mic_before > 0, "default: the MIC button can be hit");
    skin_hide_input(1);
    CHECK(skin_control_hidden(SKIN_MIC) == 1 && skin_control_hidden(SKIN_GRID) == 0, "hidden: only MIC");
    CHECK(count_hits(&g, SKIN_MIC) == 0, "hidden: no point of the window hits the MIC button");
    CHECK(count_hits(&g, SKIN_GRID) == grid_before, "hidden: the GRID button is unchanged");
    CHECK(image_sum(&g, w, h) != img_before, "hidden: the window is drawn without the button");
    skin_hide_input(0);
    CHECK(count_hits(&g, SKIN_MIC) == mic_before && image_sum(&g, w, h) == img_before, "default again: as before");
    if (fails) {
        printf("%d failed\n", fails);
        return 1;
    }
    printf("skin hide input: all passed\n");
    return 0;
}
