/* term_origin.h -- which screen rows hold a command the AI assistant sent.
 * Each TermRow carries a 16-bit id (0 = none). The dispatcher stamps the
 * cursor row when it sends a command; the id follows auto-wrap while it is
 * open and is sealed at the next prompt. Spec:
 * docs/superpowers/specs/2026-12-05-ai-command-marker-design.md section 5, 6.
 * Portable: no Win32. */
#ifndef NUTSHELL_TERM_ORIGIN_H
#define NUTSHELL_TERM_ORIGIN_H

#include "term.h"

/* Stamp the cursor row with a new id and make it the open one (any open id is
 * closed first, without approval). cmd, the command about to be sent, gives
 * the open run its check: the count and a hash of all its non-blank codepoints
 * are kept, and the run is drawn only while its rows show the stamp's prompt
 * cells and then exactly the command, nothing more (NULL: never drawn while
 * open).
 * Returns the id, or 0 with nothing stamped when t is NULL, the alternate
 * screen is up or the cursor row is outside the screen. */
uint16_t term_origin_stamp(Terminal *t, const char *cmd);

/* A sealed run as the paint query returns it: view rows (0 = top of the view
 * as scrolled), inclusive. starts_here is false when the run continues above
 * the view, ends_here when it continues below. */
typedef struct {
    uint16_t id;
    int first_row;
    int last_row;
    bool starts_here;
    bool ends_here;
} TermOriginRun;

/* Close the open id. The run's counted cells must be the stamp's prompt cells
 * on the top row and then exactly the command's non-blank codepoints (same
 * count, same hash: no extra text before the stamp column or after the
 * command, final review of 2026-12-12), all read from what the stamp stored
 * (the whole command, not a head re-supplied at the seal); if so a print of the run's text is
 * stored in slot id % TERM_ORIGIN_SEALS, otherwise the run's ids are removed.
 * A stamp without a command (NULL, no codepoints), a run not found or a failed check remove the id
 * from every row of the primary ring: nothing unverified is ever drawn. */
void term_origin_seal(Terminal *t);

/* The runs to draw for the current view, in view order, at most max. A run is a
 * row carrying the id plus the contiguous wrap-continuation rows below it. A
 * sealed run is returned only while its rows still have the stored print (one
 * whose slot was reused by a later id was cleared from the ring at the
 * eviction, so none is drawn without a live seal slot); an open run only while its rows pass the check against the
 * kept command codepoints.
 * 0 for NULL or while the alternate screen is up. */
int term_origin_view_runs(const Terminal *t, TermOriginRun *out, int max);

/* Auto-wrap from `from` into `to`: `to` takes the open id when `from` has it. */
void term_origin_on_wrap(const Terminal *t, const TermRow *from, TermRow *to);

/* An erase reached `row`: its id goes when clear_open, when it is not the open
 * one, or when the row is a wrap continuation (an open id on a row that is not
 * a continuation survives a transient prompt's repaint). */
void term_origin_on_erase(Terminal *t, TermRow *row, bool clear_open);

/* The parser's hooks for a row that carries an id other than the open one (the
 * parser tests row->origin != 0 first, so a row without an id costs one
 * compare). Each clears the id when the change reaches the row's text:
 *  - on_write: a character is stored at col; kept only when no counted cell
 *    changes: the cell already held the same codepoint (a repaint of identical
 *    text) or a blank is written over an empty cell, and `inserted` is
 *    false: an insert-mode write shifts the row's cells and clears the id;
 *  - on_cells_erased: cells [from, to) were blanked (a wide pair the range cuts
 *    counts whole); cleared when any counted cell was removed;
 *  - on_cells_shifted: ICH or DCH at col moved the cells from col rightwards;
 *  - on_row_changed: a combining mark was attached.
 * Whenever one clears a sealed row's id it also zeroes that id's seal slot, so no
 * other row of the run is drawn again, even after a reflow. */
void term_origin_on_write(Terminal *t, TermRow *row, int col, uint32_t cp, bool inserted);
void term_origin_on_cells_erased(Terminal *t, TermRow *row, int from, int to);
void term_origin_on_cells_shifted(Terminal *t, TermRow *row, int col);
void term_origin_on_row_changed(Terminal *t, TermRow *row);

/* Test hook: replace the terminal's print key (a sealed print made under the
 * old key then no longer matches). term_init() draws a random one. */
void term_origin_set_key(Terminal *t, const uint8_t key[16]);

/* term_init's call: draw the terminal's 16-byte print key from the system's
 * random source (ns_random_bytes). */
void term_origin_init(Terminal *t);

#endif
