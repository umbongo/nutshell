#ifndef TERM_WIDE_H
#define TERM_WIDE_H

/* The two-cell character model of the terminal buffer: continuation cells,
 * the per-cell combining-mark store and the repair of broken pairs
 * (docs/superpowers/specs/2026-12-05-wide-characters-design.md sections 6.1
 * and 6.2). A wide character is a lead cell (a codepoint of width 2)
 * followed by a cell holding TERM_CELL_CONT. */

#include "term.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TERM_MARKS_MAX 16
#define TERM_CELL_TEXT_MAX (4 * (1 + TERM_MARKS_MAX))   /* a base and 16 marks as UTF-8 */

/* The allocator of everything that may fail without ending the process:
 * term_set_calloc()'s hook when one is installed, else calloc. buffer.c. */
void *term_calloc(size_t n, size_t size);

/* Attach a combining mark to the cell at col. 0 attached; -1 dropped (col is
 * outside [0, cols), the cell holds 16 marks already, or memory ran
 * out); the row is unchanged then. */
int term_marks_attach(TermRow *row, int cols, int col, uint32_t cp);

/* The marks of col, in the order attached: the count 0..16, *out the codepoints
 * (NULL for 0), valid until the store changes. */
int term_marks_get(const TermRow *row, int col, const uint32_t **out);

/* Drop the marks of columns [from, to). */
void term_marks_clear(TermRow *row, int from, int to);

/* Move marks with the cells under an insert or a delete in a row of `cols`
 * columns. n > 0: the marks of [from, cols - n) move right by n, the marks
 * that would pass the end are dropped, [from, from + n) end empty.
 * n < 0: the marks of [from - n, cols) move left by -n, those of
 * [from, from - n) are dropped. */
void term_marks_shift(TermRow *row, int cols, int from, int n);

/* Give dst's cell dst_col a copy of src's marks at src_col (none if src has
 * none). 0; -1 on out of memory, dst unchanged. */
int term_marks_copy(const TermRow *src, int src_col, TermRow *dst, int dst_col);

/* Free the whole store; row->marks becomes NULL. */
void term_marks_free(TermRow *row);

/* Make the pairs of columns [from, to) whole again: scanning [from - 1, to],
 * a continuation without a lead before it and a lead without a continuation
 * after it become blank cells (codepoint 0, attributes kept, marks cleared).
 * Does nothing in a row of fewer than 2 columns; never changes row->len. */
void term_row_fix_pairs(TermRow *row, int cols, int from, int to);

/* Whether the cell is the lead of a wide pair: a codepoint of width 2. */
bool term_cell_is_lead(const TermCell *c);

/* col - 1 when col is a continuation after a lead, else col. */
int term_unit_start(const TermRow *row, int cols, int col);

/* 2 for a lead whose continuation follows, else 1. */
int term_unit_cells(const TermRow *row, int cols, int col);

/* The text of the cell at col as UTF-8 into out (room for TERM_CELL_TEXT_MAX):
 * the base as cell_text_codepoint maps it, then its marks. Returns the byte
 * count; 0 for a continuation. No NUL is written. */
size_t term_cell_text(const TermRow *row, int col, char *out);

/* The columns of a row of `cols` that hold text: cols, less 1 when wide_pad
 * is set and the last cell is blank (the pad is not text). */
int term_row_text_cols(const TermRow *row, int cols);

/* Whether the cell at (screen_row, col) is part of the cursor's character: the
 * cursor is visible, the view is at the live screen (scrollback_offset 0), the
 * rows match and both columns have the same unit start. A pending wrap (the
 * cursor column at cols) draws no cursor. */
bool term_cell_has_cursor(const Terminal *term, int screen_row, int col);

/* Spec 6.1's invariant over every live row and the saved primary screen's:
 * each continuation follows a lead, each lead (in a row of 2 or more
 * columns) is followed by a continuation, and no continuation carries marks. */
bool term_check_pairs(const Terminal *term);

#endif
