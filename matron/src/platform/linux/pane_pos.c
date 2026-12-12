/* pane_pos.c: see pane_pos.h */
#include "pane_pos.h"

#include <stddef.h>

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

int pp_screen_of(int x, int y, const pp_screen_t *screens, int n) {
    int best = -1;
    long best_d = -1;
    for (int i = 0; i < n; i++) {
        const pp_screen_t *s = &screens[i];
        if (x >= s->x && x < s->x + s->w && y >= s->y && y < s->y + s->h) {
            return i;
        }
        long dx = x < s->x ? s->x - x : (x >= s->x + s->w ? x - (s->x + s->w - 1) : 0);
        long dy = y < s->y ? s->y - y : (y >= s->y + s->h ? y - (s->y + s->h - 1) : 0);
        long d = dx * dx + dy * dy;
        if (best_d < 0 || d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

int pp_size(int saved_w, int saved_h, int saved_uw, int saved_uh, int uw, int uh, int t, const pp_screen_t *s, int *w, int *h) {
    if (saved_w <= 0 || saved_h <= 0 || saved_uw <= 0 || saved_uh <= 0 || uw <= 0 || uh <= 0) {
        return 0;
    }
    double ww, hh;
    if (saved_uw == uw && saved_uh == uh) {
        ww = saved_w;
        hh = saved_h;
    } else {
        double k = (double)saved_w / saved_uw, k2 = (double)saved_h / saved_uh;
        if (k2 < k) {
            k = k2;
        }
        ww = uw * k;
        hh = uh * k;
    }
    // on the screen: the whole window (the title bar too) inside the usable area, the shape kept
    if (s != NULL && s->w > 0 && s->h > 0) {
        double f = 1.0;
        if (ww > s->w) {
            f = s->w / ww;
        }
        if (hh + t > s->h && (s->h - t) / hh < f) {
            f = (s->h - t) / hh;
        }
        if (f < 1.0 && f > 0) {
            ww *= f;
            hh *= f;
        }
    }
    // not under the minimum (a third of the units), the shape kept
    double fmin_ = 1.0;
    if (ww < uw / 3.0) {
        fmin_ = (uw / 3.0) / ww;
    }
    if (hh < uh / 3.0 && (uh / 3.0) / hh > fmin_) {
        fmin_ = (uh / 3.0) / hh;
    }
    if (fmin_ > 1.0) {
        ww *= fmin_;
        hh *= fmin_;
    }
    *w = (int)(ww + 0.5);
    *h = (int)(hh + 0.5);
    return 1;
}
