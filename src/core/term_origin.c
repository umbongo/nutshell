#include "term_origin.h"

uint16_t term_origin_stamp(Terminal *t)
{
    if (!t) return 0;
    if (t->origin_open != 0) term_origin_seal(t, NULL);
    if (t->alt_screen_active || t->cursor.row < 0 || t->cursor.row >= t->rows)
        return 0;
    uint16_t id = t->origin_next;
    t->origin_next = (uint16_t)(id == 65535u ? 1u : id + 1u);
    TermRow *row = t->lines[term_screen_to_phys(t, t->cursor.row)];
    if (!row) return 0;
    row->origin = id;
    row->dirty = true;
    t->origin_open = id;
    return id;
}

void term_origin_seal(Terminal *t, const char *cmd)
{
    (void)cmd;
    if (t) t->origin_open = 0;
}

void term_origin_on_wrap(const Terminal *t, const TermRow *from, TermRow *to)
{
    if (t->origin_open != 0 && from && to && from->origin == t->origin_open)
        to->origin = t->origin_open;
}

void term_origin_on_erase(const Terminal *t, TermRow *row, bool clear_open)
{
    if (row && (clear_open || row->origin != t->origin_open))
        row->origin = 0;
}
