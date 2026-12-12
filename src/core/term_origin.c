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

/* A streaming 64-bit hash of codepoints. */
typedef struct { uint64_t h; } OHash;
static void oh_init(OHash *o) { o->h = 14695981039346656037ull; }
static void oh_add(OHash *o, uint32_t cp)
{
    for (int b = 0; b < 4; b++) {
        o->h ^= (cp >> (8 * b)) & 0xFFu;
        o->h *= 1099511628211ull;
    }
}
static uint64_t oh_final(const OHash *o) { return o->h; }

/* The print of logical rows [top, bot]: the hash of every counted cell. */
static uint64_t rows_print(const OriginRing *g, int top, int bot)
{
    OHash h;
    oh_init(&h);
    for (int i = top; i <= bot; i++) {
        const TermRow *r = ring_at(g, i);
        if (!r || !r->cells) continue;
        for (int c = 0; c < r->len; c++)
            if (cell_counts(r->cells[c].codepoint)) oh_add(&h, r->cells[c].codepoint);
    }
    return oh_final(&h);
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

/* What a command shows as: its non-blank codepoints. first[] keeps the first
 * TERM_ORIGIN_CP of them, len counts all, hash covers all. */
typedef struct {
    uint32_t first[ORIGIN_CHECK_MAX];
    int nfirst;
    int len;
    uint64_t hash;
} CmdShape;

static void cmd_shape(const char *cmd, CmdShape *out)
{
    OHash h;
    oh_init(&h);
    out->nfirst = 0;
    out->len = 0;
    const unsigned char *p = (const unsigned char *)cmd;
    while (p && *p) {
        uint32_t cp = utf8_next(&p);
        if (cp <= 0x20u || cp == 0x7Fu || uc_width(cp) == 0) continue;
        if (out->nfirst < ORIGIN_CHECK_MAX) out->first[out->nfirst++] = cp;
        out->len++;
        oh_add(&h, cp);
    }
    out->hash = oh_final(&h);
}

/* Do the run [top, bot]'s counted cells read as `pre` cells of prompt on the
 * top row, then exactly the command and nothing else (exact equality, the final
 * review of 2026-12-12): the same count and the same hash of every codepoint. */
static bool run_equals(const OriginRing *g, int top, int bot, int pre, const CmdShape *want)
{
    if (want->len <= 0) return false;
    OHash h;
    oh_init(&h);
    int idx = 0;
    for (int i = top; i <= bot; i++) {
        const TermRow *r = ring_at(g, i);
        if (r && r->cells) {
            for (int c = 0; c < r->len; c++) {
                uint32_t cp = r->cells[c].codepoint;
                if (!cell_counts(cp)) continue;
                if (idx >= pre) {
                    int k = idx - pre;
                    if (k >= want->len) return false;
                    if (k < want->nfirst && cp != want->first[k]) return false;
                    oh_add(&h, cp);
                } else if (i != top) {
                    return false;           /* the prompt is on the top row */
                }
                idx++;
            }
        }
        if (i == top && idx < pre) return false;
    }
    return idx - pre == want->len && oh_final(&h) == want->hash;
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
    OriginRing g = primary_ring(t);
    clear_id_outside(&g, id, 1, 0);       /* an old row with a reused id */
    row->origin = id;
    row->dirty = true;
    t->origin_open = id;
    t->origin_pre = (uint16_t)pre;
    CmdShape sh;
    cmd_shape(cmd, &sh);
    t->origin_ncp = sh.nfirst;
    memcpy(t->origin_cp, sh.first, sizeof sh.first);
    t->origin_len = sh.len;
    t->origin_hash = sh.hash;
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
    CmdShape want;
    cmd_shape(cmd, &want);
    if (want.len == 0 || !run_equals(&g, top, bot, t->origin_pre, &want)) {
        clear_id_outside(&g, id, 1, 0);
        return;
    }
    clear_id_outside(&g, id, top, bot);
    TermOriginSeal *slot = &t->origin_seals[id % TERM_ORIGIN_SEALS];
    /* The seal that held the slot goes, and so does its id from every row of
     * the ring: no run is drawn without a live seal slot. */
    if (slot->id != 0 && slot->id != id) clear_id_outside(&g, slot->id, 1, 0);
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
        {
            CmdShape open_cmd;
            memcpy(open_cmd.first, t->origin_cp, sizeof open_cmd.first);
            open_cmd.nfirst = t->origin_ncp;
            open_cmd.len = t->origin_len;
            open_cmd.hash = t->origin_hash;
            show = run_equals(&g, ltop, lbot, t->origin_pre, &open_cmd);
        }
        else if (slot->id == id)
            show = slot->print == rows_print(&g, ltop, lbot);
        else    /* no live seal: never drawn (final review of 2026-12-12) */
            show = false;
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
