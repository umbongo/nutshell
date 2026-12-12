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
 * sealed first). Returns the id, or 0 with nothing stamped when t is NULL, the
 * alternate screen is up or the cursor row is outside the screen. */
uint16_t term_origin_stamp(Terminal *t);

/* Close the open id. cmd == NULL just closes it (origin_open = 0). */
void term_origin_seal(Terminal *t, const char *cmd);

/* Auto-wrap from `from` into `to`: `to` takes the open id when `from` has it. */
void term_origin_on_wrap(const Terminal *t, const TermRow *from, TermRow *to);

/* An erase reached `row`: its id goes when clear_open, or when it is not the
 * open one (an open id survives a transient prompt's repaint). */
void term_origin_on_erase(const Terminal *t, TermRow *row, bool clear_open);

#endif
