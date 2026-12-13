/* origin_bar.c -- see origin_bar.h. */
#include "origin_bar.h"

#include <stddef.h>

/* The pixel band of run r, given the rows bound and the end of what earlier
 * runs covered (cur). Returns 0 when nothing is left to draw. */
static int run_band(const TermOriginRun *r, int rows, int y0, int char_h,
                    int inset, int cur, int *top, int *bottom) {
    int first = r->first_row;
    int last = r->last_row;
    if (last < first || last < 0 || first >= rows) return 0;
    int inset_here = (r->starts_here && first >= 0) ? inset : 0;
    if (first < 0) first = 0;
    if (last > rows - 1) last = rows - 1;
    int t = y0 + first * char_h + inset_here;
    int b = y0 + (last + 1) * char_h;
    if (t < cur) t = cur;
    if (b <= t) return 0;
    *top = t;
    *bottom = b;
    return 1;
}

static int put_seg(OriginBarSeg *out, int n, int max, int top, int bottom,
                   int run) {
    if (n >= max || top >= bottom) return n;
    out[n].top = top;
    out[n].bottom = bottom;
    out[n].run = run;
    return n + 1;
}

int origin_bar_layout(const TermOriginRun *runs, int n, int rows, int y0,
                      int char_h, int inset, OriginBarSeg *out, int max) {
    if (!out || max <= 0 || rows <= 0 || char_h <= 0) return 0;
    if (inset < 0) inset = 0;
    int end = y0 + rows * char_h;
    int cur = y0;
    int count = 0;
    for (int i = 0; runs && i < n && count < max; i++) {
        int top, bottom;
        if (!run_band(&runs[i], rows, y0, char_h, inset, cur, &top, &bottom))
            continue;
        count = put_seg(out, count, max, cur, top, -1);
        count = put_seg(out, count, max, top, bottom, i);
        cur = bottom;
    }
    count = put_seg(out, count, max, cur, end, -1);
    return count;
}

int origin_bar_hit(const TermOriginRun *runs, int n, int y0, int char_h,
                   int inset, int y) {
    if (!runs || char_h <= 0 || y < y0) return -1;
    if (inset < 0) inset = 0;
    int cur = y0;
    for (int i = 0; i < n; i++) {
        int top, bottom;
        /* rows is unbounded here: the caller passes only the view's runs */
        if (!run_band(&runs[i], 0x7fffffff / 2, y0, char_h, inset, cur, &top,
                      &bottom))
            continue;
        if (y >= top && y < bottom) return i;
        cur = bottom;
    }
    return -1;
}
