#include "term_origin.h"
#include "unicode_width.h"
#include "siphash.h"
#include "ns_random.h"
#include "term_wide.h"
#include <time.h>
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

/* A streaming 64-bit keyed hash (SipHash-2-4, the terminal's random key) of
 * codepoints, fed as four little-endian bytes each. */
typedef struct { SipHash s; } OHash;
static void oh_init(OHash *o, const Terminal *t) { siphash_init(&o->s, t->origin_key); }
static void oh_add(OHash *o, uint32_t cp)
{
    uint8_t b[4] = { (uint8_t)cp, (uint8_t)(cp >> 8), (uint8_t)(cp >> 16), (uint8_t)(cp >> 24) };
    siphash_update(&o->s, b, 4);
}
static uint64_t oh_final(OHash *o) { return siphash_final(&o->s); }

/* A combining mark enters the hash as this sentinel, then its codepoint, right
 * after the cell it is attached to: no codepoint is 0xFFFFFFFF. */
#define OH_MARK 0xFFFFFFFFu
static void oh_mark(OHash *o, uint32_t cp) { oh_add(o, OH_MARK); oh_add(o, cp); }

/* Hash the marks of cell c of a row (any cell, counted or blank); returns how
 * many there were. */
static int oh_cell_marks(OHash *o, const TermRow *r, int c)
{
    const uint32_t *m = NULL;
    int k = r->marks ? term_marks_get(r, c, &m) : 0;
    for (int j = 0; j < k; j++) oh_mark(o, m[j]);
    return k;
}

/* The print of logical rows [top, bot]: the keyed hash of every counted cell
 * with the combining marks of every cell, and how many cells counted. */
static uint64_t rows_print(const Terminal *t, const OriginRing *g, int top, int bot,
                           uint32_t *count)
{
    OHash h;
    oh_init(&h, t);
    uint32_t n = 0;
    for (int i = top; i <= bot; i++) {
        const TermRow *r = ring_at(g, i);
        if (!r || !r->cells) continue;
        for (int c = 0; c < t->cols; c++) {
            if (c < r->len && cell_counts(r->cells[c].codepoint)) {
                oh_add(&h, r->cells[c].codepoint);
                n++;
            }
            oh_cell_marks(&h, r, c);
        }
    }
    *count = n;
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
 * TERM_ORIGIN_CP of them, len counts all, hash covers all and, in order, every
 * zero-width codepoint as the terminal stores it: a mark after its cell. */
typedef struct {
    uint32_t first[ORIGIN_CHECK_MAX];
    int nfirst;
    int len;
    uint64_t hash;
} CmdShape;

static void cmd_shape(const Terminal *t, const char *cmd, CmdShape *out)
{
    OHash h;
    oh_init(&h, t);
    out->nfirst = 0;
    out->len = 0;
    const unsigned char *p = (const unsigned char *)cmd;
    while (p && *p) {
        uint32_t cp = utf8_next(&p);
        if (cp <= 0x20u || cp == 0x7Fu) continue;
        if (uc_width(cp) == 0) { oh_mark(&h, cp); continue; }
        if (out->nfirst < ORIGIN_CHECK_MAX) out->first[out->nfirst++] = cp;
        out->len++;
        oh_add(&h, cp);
    }
    out->hash = oh_final(&h);
}

/* Do the run [top, bot]'s counted cells read as the stamp's `pre` cells of
 * prompt on the top row (the same keyed hash, pre_hash), then exactly the
 * command and nothing else (exact equality, the final review of 2026-12-12):
 * the same count and the same hash of every codepoint. */
static bool run_equals(const Terminal *t, const OriginRing *g, int top, int bot, int pre,
                       uint64_t pre_hash, const CmdShape *want)
{
    if (want->len <= 0) return false;
    OHash h, hp;
    oh_init(&h, t);
    oh_init(&hp, t);
    int idx = 0;
    for (int i = top; i <= bot; i++) {
        const TermRow *r = ring_at(g, i);
        if (r && r->cells) {
            for (int c = 0; c < t->cols; c++) {
                uint32_t cp = c < r->len ? r->cells[c].codepoint : 0;
                if (cell_counts(cp)) {
                    if (idx >= pre) {
                        int k = idx - pre;
                        if (k >= want->len) return false;
                        if (k < want->nfirst && cp != want->first[k]) return false;
                        oh_add(&h, cp);
                    } else if (i != top) {
                        return false;       /* the prompt is on the top row */
                    } else {
                        oh_add(&hp, cp);
                    }
                    idx++;
                }
                /* The prompt hash does not cover marks, so a mark on a prompt
                 * cell, or on a blank before the command's first cell,
                 * refuses. The command's own marks are in its hash, after
                 * their cell. */
                if (r->marks && term_marks_get(r, c, NULL) > 0) {
                    if (idx <= pre) return false;   /* idx now counts this cell */
                    oh_cell_marks(&h, r, c);
                }
            }
        }
        if (i == top && idx < pre) return false;
    }
    return idx - pre == want->len && oh_final(&hp) == pre_hash && oh_final(&h) == want->hash;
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
    if (t->origin_open != 0) term_origin_seal(t);
    if (t->alt_screen_active || t->cursor.row < 0 || t->cursor.row >= t->rows)
        return 0;
    uint16_t id = t->origin_next;
    t->origin_next = (uint16_t)(id == 65535u ? 1u : id + 1u);
    TermRow *row = t->lines[term_screen_to_phys(t, t->cursor.row)];
    if (!row) return 0;
    int pre = 0;
    OHash hp;
    oh_init(&hp, t);
    for (int c = 0; c < row->len && c < t->cursor.col; c++)
        if (cell_counts(row->cells[c].codepoint)) { oh_add(&hp, row->cells[c].codepoint); pre++; }
    OriginRing g = primary_ring(t);
    clear_id_outside(&g, id, 1, 0);       /* an old row with a reused id */
    row->origin = id;
    row->dirty = true;
    t->origin_open = id;
    t->origin_pre = (uint16_t)pre;
    t->origin_pre_hash = oh_final(&hp);
    CmdShape sh;
    cmd_shape(t, cmd, &sh);
    t->origin_ncp = sh.nfirst;
    memcpy(t->origin_cp, sh.first, sizeof sh.first);
    t->origin_len = sh.len;
    t->origin_hash = sh.hash;
    return id;
}

void term_origin_seal(Terminal *t)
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

    /* The shape the stamp stored (the whole command's count and hash), never
     * text handed in again: no command (len 0): nothing verified, nothing drawn. */
    CmdShape want;
    memcpy(want.first, t->origin_cp, sizeof want.first);
    want.nfirst = t->origin_ncp;
    want.len = t->origin_len;
    want.hash = t->origin_hash;
    if (want.len == 0 || !run_equals(t, &g, top, bot, t->origin_pre, t->origin_pre_hash, &want)) {
        clear_id_outside(&g, id, 1, 0);
        return;
    }
    clear_id_outside(&g, id, top, bot);
    TermOriginSeal *slot = &t->origin_seals[id % TERM_ORIGIN_SEALS];
    /* The seal that held the slot goes, and so does its id from every row of
     * the ring: no run is drawn without a live seal slot. */
    if (slot->id != 0 && slot->id != id) clear_id_outside(&g, slot->id, 1, 0);
    slot->id = id;
    slot->print = rows_print(t, &g, top, bot, &slot->count);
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
            show = run_equals(t, &g, ltop, lbot, t->origin_pre, t->origin_pre_hash, &open_cmd);
        }
        else if (slot->id == id)
        {
            uint32_t cnt;
            uint64_t pr = rows_print(t, &g, ltop, lbot, &cnt);
            show = cnt == slot->count && pr == slot->print;
        }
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

/* A row of a sealed run loses its id for good: the id's seal goes too, so no
 * row of the run is drawn again, not even after a reflow joins the rows back
 * into the same text (Fable review of f047c8b, F3). */
static void kill_row_id(Terminal *t, TermRow *row)
{
    uint16_t id = row->origin;
    row->origin = 0;
    if (id != 0 && t->origin_seals[id % TERM_ORIGIN_SEALS].id == id)
        t->origin_seals[id % TERM_ORIGIN_SEALS].id = 0;
}

void term_origin_on_erase(Terminal *t, TermRow *row, bool clear_open)
{
    /* An open id stays on a row that is not a continuation: a transient prompt
     * repaints the stamped row. A continuation row erased whole is no longer
     * one, so it loses the open id too (a redraw that wraps again carries it
     * back). */
    if (row && (clear_open || row->origin != t->origin_open || row->wrapped))
        kill_row_id(t, row);
}

void term_origin_set_key(Terminal *t, const uint8_t key[16])
{
    if (t && key) memcpy(t->origin_key, key, 16);
}

void term_origin_init(Terminal *t)
{
    if (!ns_random_bytes(t->origin_key, sizeof t->origin_key)) {
        /* No system source: a key from the clock and the terminal's address, so
         * that terminals still differ. Weaker, but never a constant. */
        uint64_t seed[2] = { (uint64_t)time(NULL), (uint64_t)(uintptr_t)t };
        memcpy(t->origin_key, seed, sizeof seed);
    }
}

/* ---- Writes that change a sealed row (final review of 2026-12-12) ---------
 * The parser calls these only when row->origin != 0. An open id belongs to the
 * echo being written and is judged by the check, never cleared here. */

static bool row_sealed(const Terminal *t, const TermRow *row)
{
    return row->origin != 0 && row->origin != t->origin_open;
}

void term_origin_on_write(Terminal *t, TermRow *row, int col, uint32_t cp, bool inserted)
{
    if (!row_sealed(t, row)) return;
    uint32_t old = col >= 0 && col < t->cols && row->cells ? row->cells[col].codepoint : 0;
    /* The same codepoint (a repaint of identical text) keeps the mark; so does
     * a blank over an empty cell: no counted cell changes. */
    if (!inserted && (old == cp || (old == 0 && cp == 0x20u))) return;
    kill_row_id(t, row);
}

void term_origin_on_cells_erased(Terminal *t, TermRow *row, int from, int to)
{
    if (!row_sealed(t, row) || !row->cells) return;
    if (from < 0) from = 0;
    if (to > t->cols) to = t->cols;
    if (from > 0 && from < t->cols && row->cells[from].codepoint == TERM_CELL_CONT) from--;
    if (to < t->cols && row->cells[to].codepoint == TERM_CELL_CONT) to++;
    for (int c = from; c < to && c < t->cols; c++)
        if (cell_counts(row->cells[c].codepoint)) { kill_row_id(t, row); return; }
}

void term_origin_on_cells_shifted(Terminal *t, TermRow *row, int col)
{
    if (!row_sealed(t, row) || !row->cells) return;
    for (int c = col < 0 ? 0 : col; c < t->cols; c++)
        if (cell_counts(row->cells[c].codepoint)) { kill_row_id(t, row); return; }
}

void term_origin_on_row_changed(Terminal *t, TermRow *row)
{
    if (row_sealed(t, row)) kill_row_id(t, row);
}
