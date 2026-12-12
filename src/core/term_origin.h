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
 * the open run its check: its first 16 non-blank codepoints are kept, and the
 * run is drawn only while its rows show them (NULL: never drawn while open).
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

/* Close the open id. The run's rows must show the first 16 non-blank
 * codepoints of cmd (contiguously, in order); if so a print of their text is
 * stored in slot id % TERM_ORIGIN_SEALS, otherwise the run's ids are removed.
 * The echo must start at or after the stamp column, or (4 or more codepoints)
 * end the run. cmd == NULL, no codepoints, a run not found or a failed check
 * remove the id from every row of the primary ring: nothing unverified is
 * ever drawn. */
void term_origin_seal(Terminal *t, const char *cmd);

/* The runs to draw for the current view, in view order, at most max. A run is a
 * row carrying the id plus the contiguous wrap-continuation rows below it. A
 * sealed run is returned only while its rows still have the stored print (one
 * whose slot was reused by a later id is returned only when it lies wholly
 * above the screen); an open run only while its rows pass the check against the
 * kept command codepoints.
 * 0 for NULL or while the alternate screen is up. */
int term_origin_view_runs(const Terminal *t, TermOriginRun *out, int max);

/* Auto-wrap from `from` into `to`: `to` takes the open id when `from` has it. */
void term_origin_on_wrap(const Terminal *t, const TermRow *from, TermRow *to);

/* An erase reached `row`: its id goes when clear_open, when it is not the open
 * one, or when the row is a wrap continuation (an open id on a row that is not
 * a continuation survives a transient prompt's repaint). */
void term_origin_on_erase(const Terminal *t, TermRow *row, bool clear_open);

#endif
