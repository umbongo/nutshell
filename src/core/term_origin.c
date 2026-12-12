#include "term_origin.h"
#include "unicode_width.h"
#include <string.h>

#define ORIGIN_CHECK_MAX TERM_ORIGIN_CP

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

/* Does the run [top, bot] show want[0..n) as the command? The counted cells
 * of the rows are read in order (KMP). The match must either (a) start on the
 * top row at or after counted cell `pre` (the stamp column: the echo, not the
 * prompt), or (b) for a command of 4 or more codepoints, end at the run's last
 * counted cell (a line the editor redrew shifted, under a shorter prompt). */
static bool run_shows(const OriginRing *g, int top, int bot, const uint32_t *want, int n,
                      int pre)
{
    if (n <= 0) return false;
    int fail[ORIGIN_CHECK_MAX] = {0};
    for (int i = 1, k = 0; i < n; i++) {
        while (k > 0 && want[i] != want[k]) k = fail[k - 1];
        if (want[i] == want[k]) k++;
        fail[i] = k;
    }
    int matched = 0, idx = 0, top_cnt = 0, last_end = -1;
    bool start_ok = false;
    for (int i = top; i <= bot; i++) {
        const TermRow *r = ring_at(g, i);
        if (r && r->cells) {
            for (int c = 0; c < r->len; c++) {
                uint32_t cp = r->cells[c].codepoint;
                if (!cell_counts(cp)) continue;
                while (matched > 0 && cp != want[matched]) matched = fail[matched - 1];
                if (cp == want[matched]) matched++;
                if (matched == n) {
                    int s = idx - n + 1;
                    last_end = idx;
                    /* On the top row the count is still running: every cell so
                     * far is on it. Later, a start before top_cnt is on it. */
                    if (s >= pre && (i == top || s < top_cnt)) start_ok = true;
                    matched = fail[n - 1];
                }
                idx++;
            }
        }
        if (i == top) top_cnt = idx;
    }
    return start_ok || (n >= 4 && last_end == idx - 1);
}

/* Rows carrying `id` that are continuation rows of a wrap (TermRow.wrapped)
 * extend a run upward from i; the run is its top row plus only the contiguous
 * continuation rows below it (review of 2026-12-12). */
static int run_top(const OriginRing *g, int i, uint16_t id)
{
    while (i > 0) {
        const TermRow *r = ring_at(g, i);
        if (!r || !r->wrapped || id_at(g, i - 1) != id) break;
        i--;
    }
    return i;
}

static int run_bottom(const OriginRing *g, int i, uint16_t id)
{
    while (i + 1 < g->count) {
        const TermRow *r = ring_at(g, i + 1);
        if (!r || !r->wrapped || r->origin != id) break;
        i++;
    }
    return i;
}

/* Remove `id` from every primary-ring row outside [keep_top, keep_bot]
 * (keep_top > keep_bot keeps none). */
static void clear_id_outside(const OriginRing *g, uint16_t id, int keep_top, int keep_bot)
{
    for (int i = 0; i < g->count; i++) {
        if (i >= keep_top && i <= keep_bot) continue;
        TermRow *r = ring_at(g, i);
        if (r && r->origin == id) { r->origin = 0; r->dirty = true; }
    }
}

uint16_t term_origin_stamp(Terminal *t, const char *cmd)
{
    if (!t) return 0;
    if (t->origin_open != 0) term_origin_seal(t, NULL);
    if (t->alt_screen_active || t->cursor.row < 0 || t->cursor.row >= t->rows)
        return 0;
    uint16_t id = t->origin_next;
    t->origin_next = (uint16_t)(id == 65535u ? 1u : id + 1u);
    TermRow *row = t->lines[term_screen_to_phys(t, t->cursor.row)];
    if (!row) return 0;
    int pre = 0;
    for (int c = 0; c < row->len && c < t->cursor.col; c++)
        if (cell_counts(row->cells[c].codepoint)) pre++;
    row->origin = id;
    row->dirty = true;
    t->origin_open = id;
    t->origin_pre = (uint16_t)pre;
    t->origin_ncp = cmd ? cmd_codepoints(cmd, t->origin_cp) : 0;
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
    if (bot < 0) {                    /* not found: nothing verified, nothing drawn */
        clear_id_outside(&g, id, 1, 0);
        return;
    }
    int top = run_top(&g, bot, id);
    bot = run_bottom(&g, bot, id);

    /* No command to check against: nothing verified, nothing drawn. */
    uint32_t want[ORIGIN_CHECK_MAX];
    int n = cmd ? cmd_codepoints(cmd, want) : 0;
    if (n == 0 || !run_shows(&g, top, bot, want, n, t->origin_pre)) {
        clear_id_outside(&g, id, 1, 0);
        return;
    }
    clear_id_outside(&g, id, top, bot);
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
            const TermRow *r2 = l2 < g.count ? ring_at(&g, l2) : NULL;
            if (!r2 || r2->origin != id || !r2->wrapped) break;
            e++;
        }
        int ltop = run_top(&g, term_view_to_logical(t, r), id);
        int lbot = run_bottom(&g, term_view_to_logical(t, e), id);
        const TermOriginSeal *slot = &t->origin_seals[id % TERM_ORIGIN_SEALS];
        bool show;
        if (id == t->origin_open)
            show = run_shows(&g, ltop, lbot, t->origin_cp, t->origin_ncp, t->origin_pre);
        else if (slot->id == id)
            show = slot->print == rows_print(&g, ltop, lbot);
        else    /* the slot was reused: kept only in history, where rows no longer change */
            show = lbot < g.count - t->rows;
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
    /* An open id stays on a row that is not a continuation: a transient prompt
     * repaints the stamped row. A continuation row erased whole is no longer
     * one, so it loses the open id too (a redraw that wraps again carries it
     * back). */
    if (row && (clear_open || row->origin != t->origin_open || row->wrapped))
        row->origin = 0;
}
