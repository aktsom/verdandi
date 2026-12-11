/* pane_pos.c: see pane_pos.h */
#include "pane_pos.h"

static long overlap(int x, int y, int w, int h, const pp_screen_t *s) {
    int x0 = x > s->x ? x : s->x, y0 = y > s->y ? y : s->y;
    int x1 = x + w < s->x + s->w ? x + w : s->x + s->w, y1 = y + h < s->y + s->h ? y + h : s->y + s->h;
    if (x1 <= x0 || y1 <= y0) {
        return 0;
    }
    return (long)(x1 - x0) * (y1 - y0);
}

int pp_visible(int x, int y, int w, int h, int t, const pp_screen_t *screens, int n) {
    for (int i = 0; i < n; i++) {
        const pp_screen_t *s = &screens[i];
        int x0 = x > s->x ? x : s->x, y0 = y > s->y ? y : s->y;
        int x1 = x + w < s->x + s->w ? x + w : s->x + s->w, y1 = y + h < s->y + s->h ? y + h : s->y + s->h;
        if (x1 - x0 >= 40 && y1 - y0 >= 40 && y - t >= s->y) {
            return 1;
        }
    }
    return 0;
}

static int clamp(int v, int lo, int hi) {
    if (hi < lo) {
        return lo; // too big for the screen: the top left corner is the screen's
    }
    return v < lo ? lo : (v > hi ? hi : v);
}

int pp_fit(int *x, int *y, int w, int h, int t, const pp_screen_t *screens, int n) {
    if (n <= 0 || pp_visible(*x, *y, w, h, t, screens, n)) {
        return 0;
    }
    // the screen it overlaps most; none: the nearest (by the distance of the centres)
    int best = 0;
    long best_o = -1;
    for (int i = 0; i < n; i++) {
        long o = overlap(*x - 0, *y - t, w, h + t, &screens[i]);
        if (o > best_o) {
            best_o = o;
            best = i;
        }
    }
    if (best_o <= 0) {
        long best_d = -1;
        for (int i = 0; i < n; i++) {
            long dx = (long)(*x + w / 2) - (screens[i].x + screens[i].w / 2), dy = (long)(*y + h / 2) - (screens[i].y + screens[i].h / 2);
            long d = dx * dx + dy * dy;
            if (best_d < 0 || d < best_d) {
                best_d = d;
                best = i;
            }
        }
    }
    const pp_screen_t *s = &screens[best];
    *x = clamp(*x, s->x, s->x + s->w - w);
    *y = clamp(*y, s->y + t, s->y + s->h - h);
    return 1;
}
