/* origin_bar.h -- geometry of the AI command bar in the terminal's left
 * margin. Pure: no Win32. Spec:
 * docs/superpowers/specs/2026-12-05-ai-command-marker-design.md section 8. */
#ifndef NUTSHELL_ORIGIN_BAR_H
#define NUTSHELL_ORIGIN_BAR_H

#include "term_origin.h"

/* A vertical band [top, bottom) in pixels. run is the index into the runs
 * array for a bar, -1 for background. */
typedef struct {
    int top;
    int bottom;
    int run;
} OriginBarSeg;

/* Split [y0, y0 + rows * char_h) into background and bar segments, in order,
 * without overlap or zero-height segments. A run's bar spans its rows; its
 * top is moved down by inset (background) when starts_here. Runs that are
 * reversed or outside [0, rows) are clamped or skipped; a run overlapping an
 * earlier one loses the overlap. 2 * n + 1 segments always suffice; past max
 * it stops. Returns the number written. */
int origin_bar_layout(const TermOriginRun *runs, int n, int rows, int y0,
                      int char_h, int inset, OriginBarSeg *out, int max);

/* The index of the run whose bar contains pixel row y, or -1 (the inset
 * pixels are not a hit). */
int origin_bar_hit(const TermOriginRun *runs, int n, int y0, int char_h,
                   int inset, int y);

#endif
