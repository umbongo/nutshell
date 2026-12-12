#ifndef TERM_RUNS_H
#define TERM_RUNS_H

/* The run builder: groups a row's cells into drawable runs for one
 * ExtTextOutW each (docs/superpowers/specs/2026-12-05-wide-characters-design.md
 * section 6.6.1). Pure; the renderer resolves colours and draws. */

#include "../term/term.h"
#include <stdbool.h>
#include <stdint.h>

#define TERM_RUN_MAX 1024

/* One column's resolved style, filled by the caller. hidden: the blink-off
 * phase; clean: the display buffer already shows this column; painted: set by
 * the renderer once a run has drawn the column this frame. */
typedef struct { uint32_t fg, bg; bool bold, hidden, clean, painted; } TermRunStyle;

/* A drawn unit: a narrow cell or a pair, with its WCHAR span in the run. */
typedef struct { int col, cells, wstart, wcount; } TermRunUnit;

typedef struct {
    int start_col, end_col;                 /* [start_col, end_col) */
    uint32_t fg, bg; bool bold;             /* the run's style: its first unit's lead */
    int n;  uint16_t text[TERM_RUN_MAX];  int dx[TERM_RUN_MAX];
    int n_units;  TermRunUnit units[TERM_RUN_MAX];
} TermRun;

/* The next run at or after col. False when no dirty unit starts in
 * [term_unit_start(col), right_col). Otherwise the run starts at the first unit
 * that is not clean (all its columns clean and no marks), takes units while the
 * lead's style matches, ends between units, and ends before a unit whose WCHARs
 * would not fit. right_col bounds where a run starts, not where it ends.
 * A hidden unit is one blank of its width, its marks left out. */
bool term_run_next(const TermRow *row, int cols, int col, int right_col, int char_w,
                   const TermRunStyle *styles, TermRun *out);

/* May the one-cell symbol at col draw past its cell? True when it is a narrow
 * non-ASCII cell (the fallback font draws such symbols, and U+26A0 and its
 * kin are wider than a monospace cell), is not hidden, and the next column is
 * a blank cell (empty or a space, no marks) with the same background. The
 * renderer then lets the glyph overhang that cell instead of clipping it. */
bool term_glyph_may_overhang(const TermRow *row, int cols, int col,
                             const TermRunStyle *styles);

#endif
