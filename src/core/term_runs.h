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
 * A hidden unit is one blank of its width, its marks left out. Conjoining
 * Hangul jamo stored as marks are drawn joined with their base, as the
 * precomposed syllable (the cell keeps the jamo). The marks term_mark_placed()
 * accepts are left out of a pair's text: the renderer places them. */
bool term_run_next(const TermRow *row, int cols, int col, int right_col, int char_w,
                   const TermRunStyle *styles, TermRun *out);

/* Whether a mark on a pair is drawn on its own, at term_mark_origin(). GDI
 * sets a mark over the one cell before it, so in a pair's text it would land
 * on the right half. False for what has no ink of its own (joiners, variation
 * selectors, format characters), for conjoining jamo and beyond the BMP. */
bool term_mark_placed(uint32_t cp);

/* Where to draw a mark on a pair, in pixels from the pair's left edge, so that
 * it lies over the whole character. base_w and mark_w are the advances GDI
 * gives the base and the mark alone, char_w the cell's width. The primary
 * font's marks are drawn for a cell (mark_in_primary), the East Asian ones
 * (U+302A-U+302F, U+3099, U+309A) for the full character, and any other
 * around its origin, or across its advance when it has one. */
int term_mark_origin(uint32_t cp, bool mark_in_primary, int base_w, int mark_w, int char_w);

/* May the one-cell symbol at col draw past its cell? True when it is a narrow
 * non-ASCII cell (the fallback font draws such symbols, and U+26A0 and its
 * kin are wider than a monospace cell), is not hidden, and the next column is
 * a blank cell (empty or a space, no marks) with the same background. The
 * renderer then lets the glyph overhang that cell instead of clipping it. */
bool term_glyph_may_overhang(const TermRow *row, int cols, int col,
                             const TermRunStyle *styles);

#endif
