#include "term_origin.h"
#include "unicode_width.h"
#include <string.h>

#define ORIGIN_CHECK_MAX 16

/* The primary ring: the live one, or the saved one while the alternate screen
 * is up. */
typedef struct {
    TermRow **lines;
    int start, capacity, count, cursor_row;
} OriginRing;

static OriginRing primary_ring(const Terminal *t)
{
    OriginRing g;
    if (t->alt_screen_active) {
        g.lines = t->primary_lines;
        g.start = t->primary_lines_start;
        g.capacity = t->primary_lines_capacity;
        g.count = t->primary_lines_count;
        g.cursor_row = t->primary_cursor.row;
    } else {
        g.lines = t->lines;
        g.start = t->lines_start;
        g.capacity = t->lines_capacity;
        g.count = t->lines_count;
        g.cursor_row = t->cursor.row;
    }
    return g;
}

static TermRow *ring_at(const OriginRing *g, int i)
{
    if (!g->lines || g->capacity <= 0 || i < 0 || i >= g->count) return NULL;
    return g->lines[(g->start + i) % g->capacity];
}

static uint16_t id_at(const OriginRing *g, int i)
{
    const TermRow *r = ring_at(g, i);
    return r ? r->origin : 0;
}

/* The one cell-reading rule of the print and the check. */
static bool cell_counts(uint32_t cp)
{
    return cp != 0 && cp != 0x20u && cp != TERM_CELL_CONT;
}

static uint32_t fnv_add(uint32_t h, uint32_t cp)
{
    for (int b = 0; b < 4; b++) {
        h ^= (cp >> (8 * b)) & 0xFFu;
        h *= 16777619u;
    }
    return h;
}

/* The print of logical rows [top, bot]. */
static uint32_t rows_print(const OriginRing *g, int top, int bot)
{
    uint32_t h = 2166136261u;
    for (int i = top; i <= bot; i++) {
        const TermRow *r = ring_at(g, i);
        if (!r || !r->cells) continue;
        for (int c = 0; c < r->len; c++)
            if (cell_counts(r->cells[c].codepoint)) h = fnv_add(h, r->cells[c].codepoint);
    }
    return h;
}

/* Decode one UTF-8 codepoint; an invalid byte is U+FFFD and takes one byte. */
static uint32_t utf8_next(const unsigned char **pp)
{
    const unsigned char *p = *pp;
    unsigned char b = *p;
    int n = 0;
    uint32_t cp = 0, min = 0;
    if (b < 0x80u) { *pp = p + 1; return b; }
    if (b >= 0xC2u && b <= 0xDFu) { n = 1; cp = b & 0x1Fu; min = 0x80u; }
    else if (b >= 0xE0u && b <= 0xEFu) { n = 2; cp = b & 0x0Fu; min = 0x800u; }
    else if (b >= 0xF0u && b <= 0xF4u) { n = 3; cp = b & 0x07u; min = 0x10000u; }
    else { *pp = p + 1; return 0xFFFDu; }
    for (int i = 1; i <= n; i++) {
        if ((p[i] & 0xC0u) != 0x80u) { *pp = p + 1; return 0xFFFDu; }
        cp = (cp << 6) | (p[i] & 0x3Fu);
    }
    if (cp < min || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
        *pp = p + 1;
        return 0xFFFDu;
    }
    *pp = p + n + 1;
    return cp;
}

/* The command's first 16 non-blank codepoints; returns how many. */
static int cmd_codepoints(const char *cmd, uint32_t out[ORIGIN_CHECK_MAX])
{
    int n = 0;
    const unsigned char *p = (const unsigned char *)cmd;
    while (*p && n < ORIGIN_CHECK_MAX) {
        uint32_t cp = utf8_next(&p);
        if (cp <= 0x20u || cp == 0x7Fu || uc_width(cp) == 0) continue;
        out[n++] = cp;
    }
    return n;
}

/* Do rows [top, bot]'s counted cells contain want[0..n) contiguously? (KMP) */
static bool rows_show(const OriginRing *g, int top, int bot, const uint32_t *want, int n)
{
    int fail[ORIGIN_CHECK_MAX] = {0};
    for (int i = 1, k = 0; i < n; i++) {
        while (k > 0 && want[i] != want[k]) k = fail[k - 1];
        if (want[i] == want[k]) k++;
        fail[i] = k;
    }
    int matched = 0;
    for (int i = top; i <= bot; i++) {
        const TermRow *r = ring_at(g, i);
        if (!r || !r->cells) continue;
        for (int c = 0; c < r->len; c++) {
            uint32_t cp = r->cells[c].codepoint;
            if (!cell_counts(cp)) continue;
            while (matched > 0 && cp != want[matched]) matched = fail[matched - 1];
            if (cp == want[matched] && ++matched == n) return true;
        }
    }
    return false;
}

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
    if (!t || t->origin_open == 0) return;
    uint16_t id = t->origin_open;
    t->origin_open = 0;
    OriginRing g = primary_ring(t);
    int top_row = g.count >= t->rows ? g.count - t->rows : 0;
    int cur = top_row + g.cursor_row;
    if (cur >= g.count) cur = g.count - 1;
    int bot = -1;
    for (int i = cur; i >= 0; i--)
        if (id_at(&g, i) == id) { bot = i; break; }
    if (bot < 0) return;
    int top = bot;
    while (top > 0 && id_at(&g, top - 1) == id) top--;

    uint32_t want[ORIGIN_CHECK_MAX];
    if (cmd) {
        int n = cmd_codepoints(cmd, want);
        if (n == 0 || !rows_show(&g, top, bot, want, n)) {
            for (int i = top; i <= bot; i++) {
                TermRow *r = ring_at(&g, i);
                if (r) { r->origin = 0; r->dirty = true; }
            }
            return;
        }
    }
    TermOriginSeal *slot = &t->origin_seals[id % TERM_ORIGIN_SEALS];
    slot->id = id;
    slot->print = rows_print(&g, top, bot);
}

int term_origin_view_runs(const Terminal *t, TermOriginRun *out, int max)
{
    if (!t || !out || max <= 0 || t->alt_screen_active) return 0;
    OriginRing g = primary_ring(t);
    int l0 = term_view_to_logical(t, 0);
    int n = 0;
    int r = 0;
    while (r < t->rows && n < max) {
        int l = term_view_to_logical(t, r);
        uint16_t id = l >= 0 && l < g.count ? id_at(&g, l) : 0;
        if (id == 0) { r++; continue; }
        int e = r;
        while (e + 1 < t->rows) {
            int l2 = term_view_to_logical(t, e + 1);
            if (l2 >= g.count || id_at(&g, l2) != id) break;
            e++;
        }
        int ltop = term_view_to_logical(t, r);
        int lbot = term_view_to_logical(t, e);
        while (ltop > 0 && id_at(&g, ltop - 1) == id) ltop--;
        while (lbot + 1 < g.count && id_at(&g, lbot + 1) == id) lbot++;
        const TermOriginSeal *slot = &t->origin_seals[id % TERM_ORIGIN_SEALS];
        bool show = id == t->origin_open || slot->id != id
                 || slot->print == rows_print(&g, ltop, lbot);
        if (show) {
            out[n].id = id;
            out[n].first_row = r;
            out[n].last_row = e;
            out[n].starts_here = ltop >= l0;
            out[n].ends_here = lbot <= term_view_to_logical(t, t->rows - 1);
            n++;
        }
        r = e + 1;
    }
    return n;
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
