#include "selection.h"
#include "string_utils.h"
#include "term_wide.h"
#include "xmalloc.h"
#include <stdlib.h>
#include <string.h>

/* ---- points and rows ---------------------------------------------------- */

static int sel_cmp(SelPoint a, SelPoint b)
{
    if (a.line != b.line) return (a.line < b.line) ? -1 : 1;
    return (a.col > b.col) - (a.col < b.col);
}

/* The row holding absolute line `line`, or NULL when it has been recycled or
 * lies past the rows the terminal holds. */
static const TermRow *sel_row(const Terminal *t, uint64_t line)
{
    if (line < t->lines_recycled) return NULL;
    uint64_t logical = line - t->lines_recycled;
    if (logical >= (uint64_t)term_logical_rows(t)) return NULL;
    return t->lines[(t->lines_start + (int)logical) % t->lines_capacity];
}

/* The absolute point under a screen cell of the view as scrolled. */
static SelPoint sel_point_at(const Terminal *t, int screen_row, int col)
{
    SelPoint p;
    int logical = term_view_to_logical(t, screen_row);
    if (logical < 0) logical = 0;
    p.line = t->lines_recycled + (uint64_t)logical;
    p.col = (col < 0) ? 0 : (col >= t->cols ? t->cols - 1 : col);
    return p;
}

/* ---- words and lines ---------------------------------------------------- */

static uint32_t sel_cp(const Terminal *t, SelPoint p)
{
    const TermRow *r = sel_row(t, p.line);
    if (!r || p.col < 0 || p.col >= t->cols) return 0;
    /* A continuation reads as its lead's character. */
    return r->cells[term_unit_start(r, t->cols, p.col)].codepoint;
}

/* Step to the previous cell of the same logical line, across a soft wrap. */
static bool sel_prev_cell(const Terminal *t, SelPoint *p)
{
    if (p->col > 0) { p->col--; return true; }
    const TermRow *r = sel_row(t, p->line);
    if (!r || !r->wrapped || p->line == 0 || !sel_row(t, p->line - 1)) return false;
    p->line--;
    p->col = t->cols - 1;
    return true;
}

/* Step to the next cell of the same logical line, across a soft wrap. */
static bool sel_next_cell(const Terminal *t, SelPoint *p)
{
    if (p->col < t->cols - 1) { p->col++; return true; }
    const TermRow *n = sel_row(t, p->line + 1);
    if (!n || !n->wrapped) return false;
    p->line++;
    p->col = 0;
    return true;
}

/* The maximal run of cells of p's class, following soft wraps. A combining
 * mark belongs to the cell before it: pressed on, it takes that cell's class;
 * scanning forward it always continues a word; scanning back it is stepped
 * over to the cell it belongs to. A blank has nothing to combine with, so a
 * mark after a blank keeps a class of its own and joins no blank run. */
static void sel_word_bounds(const Terminal *t, SelPoint p, SelPoint *first, SelPoint *last)
{
    uint32_t pcp = sel_cp(t, p);
    int cls = selection_char_class(pcp);
    SelPoint a = p, b = p, q;
    if (selection_is_combining(pcp)) {
        q = p;
        while (sel_prev_cell(t, &q)) {
            uint32_t cp = sel_cp(t, q);
            if (selection_is_combining(cp)) continue;
            if (selection_char_class(cp) != 0) cls = selection_char_class(cp);
            break;
        }
    }
    for (;;) {
        bool found = false;
        q = a;
        while (sel_prev_cell(t, &q)) {
            if (cls != 0 && selection_is_combining(sel_cp(t, q))) continue;
            found = true;
            break;
        }
        if (!found || selection_char_class(sel_cp(t, q)) != cls) break;
        a = q;
    }
    for (;;) {
        q = b;
        if (!sel_next_cell(t, &q)) break;
        uint32_t cp = sel_cp(t, q);
        if (!(cls != 0 && selection_is_combining(cp)) && selection_char_class(cp) != cls) break;
        b = q;
    }
    *first = a;
    *last = b;
}

/* The whole logical line through `line`: back to the first row that is not a
 * continuation (bounded by the oldest row held), forward over every row whose
 * wrapped flag is set. */
static void sel_line_bounds(const Terminal *t, uint64_t line, SelPoint *first, SelPoint *last)
{
    uint64_t a = line, b = line;
    for (;;) {
        const TermRow *r = sel_row(t, a);
        if (!r || !r->wrapped || a <= t->lines_recycled) break;
        a--;
    }
    for (;;) {
        const TermRow *n = sel_row(t, b + 1);
        if (!n || !n->wrapped) break;
        b++;
    }
    first->line = a;
    first->col = 0;
    last->line = b;
    last->col = t->cols - 1;
}

/* Widen a span so neither end cuts a wide pair: the first moves to its
 * unit's lead, the last to its unit's final cell. */
static void sel_widen(const Terminal *t, SelPoint *first, SelPoint *last)
{
    const TermRow *r = sel_row(t, first->line);
    if (r) first->col = term_unit_start(r, t->cols, first->col);
    r = sel_row(t, last->line);
    if (r) last->col += term_unit_cells(r, t->cols, last->col) - 1;
}

/* The unit under p for the selection's mode: a character (a whole pair), a
 * word or a line. */
static void sel_unit(const Selection *s, const Terminal *t, SelPoint p,
                     SelPoint *first, SelPoint *last)
{
    if (s->mode == SEL_WORD) sel_word_bounds(t, p, first, last);
    else if (s->mode == SEL_LINE) sel_line_bounds(t, p.line, first, last);
    else { *first = p; *last = p; }
    sel_widen(t, first, last);
}

/* ---- write stamps (spec section 2.3) ------------------------------------ */

/* write_gen is a 64-bit counter: it does not wrap in practice, so a plain
 * compare is correct (a 32-bit one misjudged rows stamped 0 by reflow). */
static bool sel_gen_newer(uint64_t row_gen, uint64_t sel_gen)
{
    return row_gen > sel_gen;
}

/* Was any selected row written after the selection's stamp? */
static bool sel_rows_newer(const Selection *s, const Terminal *t)
{
    if (t->write_gen == s->gen) return false;                 /* nothing written since */
    uint64_t ln = (s->start.line < t->lines_recycled) ? t->lines_recycled : s->start.line;
    for (; ln <= s->end.line; ln++) {
        const TermRow *r = sel_row(t, ln);
        if (!r) break;
        if (sel_gen_newer(r->gen, s->gen)) return true;
    }
    return false;
}

/* Cut the four points to the oldest line held; true when any moved. */
static bool sel_trim(Selection *s, const Terminal *t)
{
    SelPoint *pts[4] = { &s->anchor, &s->anchor_end, &s->start, &s->end };
    bool moved = false;
    for (int i = 0; i < 4; i++) {
        if (pts[i]->line < t->lines_recycled) {
            pts[i]->line = t->lines_recycled;
            if (!s->block) pts[i]->col = 0;      /* a block keeps its columns */
            moved = true;
        }
    }
    return moved;
}

static bool sel_row_blank(const Terminal *t, const TermRow *r)
{
    if (!r) return true;      /* no row: nothing in it (unreachable while the live part covers it) */
    for (int c = 0; c < t->cols; c++)
        if (cell_text_codepoint(r->cells[c].codepoint) != (uint32_t)' ') return false;
    return true;
}

/* ---- a growable string -------------------------------------------------- */

typedef struct { char *p; size_t len, cap; } SelBuf;

static void sb_put(SelBuf *b, const char *src, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->len + n + 1) cap *= 2;
        b->p = xrealloc(b->p, cap);
        b->cap = cap;
    }
    memcpy(b->p + b->len, src, n);
    b->len += n;
    b->p[b->len] = '\0';
}

static void sb_cut(SelBuf *b, size_t len)
{
    b->len = len;
    b->p[len] = '\0';
}

/* Append the text of cells c0..c1 of r (a continuation adds nothing); *keep
 * becomes the end of the last cell that is not a plain blank. */
static void sel_put_cells(SelBuf *b, const TermRow *r, int c0, int c1, size_t *keep)
{
    for (int c = c0; c <= c1; c++) {
        char u8[TERM_CELL_TEXT_MAX];
        size_t n = term_cell_text(r, c, u8);
        if (n == 0) continue;
        sb_put(b, u8, n);
        if (!(n == 1 && u8[0] == ' ')) *keep = b->len;
    }
}

/* The extend body: the unit under p joined with the anchor unit. */
static void sel_apply_point(Selection *s, const Terminal *t, SelPoint p)
{
    SelPoint first, last;
    if (s->block) {                                /* the rectangle of anchor and p */
        SelPoint a = s->anchor;
        s->start.line = (p.line < a.line) ? p.line : a.line;
        s->end.line = (p.line > a.line) ? p.line : a.line;
        s->start.col = (p.col < a.col) ? p.col : a.col;
        s->end.col = (p.col > a.col) ? p.col : a.col;
        s->valid = true;
        s->gen = t->write_gen;
        return;
    }
    sel_unit(s, t, p, &first, &last);
    s->start = (sel_cmp(first, s->anchor) < 0) ? first : s->anchor;
    s->end = (sel_cmp(last, s->anchor_end) > 0) ? last : s->anchor_end;
    s->valid = true;
    s->gen = t->write_gen;
}

/* ---- the API ------------------------------------------------------------ */

void selection_pixel_to_cell(int px, int py, int char_w, int char_h,
                             int y_offset, int rows, int cols,
                             int *out_row, int *out_col)
{
    int col = (char_w > 0) ? (px / char_w) : 0;
    int row = (char_h > 0) ? ((py - y_offset) / char_h) : 0;
    if (row >= rows) row = rows - 1;
    if (col >= cols) col = cols - 1;
    if (row < 0) row = 0;
    if (col < 0) col = 0;
    if (out_row) *out_row = row;
    if (out_col) *out_col = col;
}

int selection_autoscroll_step(int py, int top_px, int bottom_px, int char_h)
{
    int ch = (char_h > 0) ? char_h : 1;
    if (py < top_px) return -(1 + (top_px - py) / ch);
    if (py >= bottom_px) return 1 + (py - bottom_px + 1) / ch;
    return 0;
}

void selection_begin(Selection *s, const Terminal *t, int screen_row, int col,
                     int click_count, int px, int py)
{
    if (!s) return;
    memset(s, 0, sizeof(*s));
    if (!t) return;
    s->mode = (click_count >= 3) ? SEL_LINE : (click_count == 2 ? SEL_WORD : SEL_STREAM);
    sel_unit(s, t, sel_point_at(t, screen_row, col), &s->anchor, &s->anchor_end);
    s->start = s->anchor;
    s->end = s->anchor_end;
    /* A press alone selects nothing; a double or triple click selects its
     * word or line at once (PuTTY highlights it on the press). */
    s->valid = (s->mode != SEL_STREAM);
    s->epoch = t->epoch;
    s->gen = t->write_gen;
    s->active = true;
    s->press_x = s->last_x = px;
    s->press_y = s->last_y = py;
}

void selection_begin_block(Selection *s, const Terminal *t, int screen_row, int col,
                           int px, int py)
{
    if (!s) return;
    selection_begin(s, t, screen_row, col, 1, px, py);
    s->block = (t != NULL);
}

bool selection_block_modifiers(bool alt, bool ctrl)
{
    return alt && !ctrl;
}

int selection_press_clicks(bool block, int counted_clicks)
{
    return block ? 1 : counted_clicks;
}

void selection_extend(Selection *s, const Terminal *t, int screen_row, int col,
                      int px, int py, int drag_cx, int drag_cy)
{
    if (!s || !t || !s->active) return;
    s->last_x = px;
    s->last_y = py;
    if (s->epoch != t->epoch) return;              /* selection_sync() ends the drag */
    (void)sel_trim(s, t);                          /* a recycled anchor cannot come back */
    if (s->mode == SEL_STREAM && !s->valid &&
        abs(px - s->press_x) < drag_cx && abs(py - s->press_y) < drag_cy)
        return;                                    /* still a click */
    sel_apply_point(s, t, sel_point_at(t, screen_row, col));
}

/* Is p nearer the start than the end: by line, then by column. */
static bool sel_nearer_start(const Selection *s, SelPoint p)
{
    uint64_t ds = (p.line > s->start.line) ? p.line - s->start.line : s->start.line - p.line;
    uint64_t de = (p.line > s->end.line) ? p.line - s->end.line : s->end.line - p.line;
    if (ds != de) return ds < de;
    int cs = abs(p.col - s->start.col), ce = abs(p.col - s->end.col);
    return cs < ce;                                /* ties go to the end */
}

int selection_click_count(int prev_count, bool within)
{
    return within ? (prev_count % 3) + 1 : 1;
}

void selection_extend_from(Selection *s, const Terminal *t, int screen_row, int col,
                           int px, int py)
{
    if (!s || !t) return;
    if (!s->valid || s->epoch != t->epoch) {
        selection_begin(s, t, screen_row, col, 1, px, py);
        return;
    }
    (void)sel_trim(s, t);
    SelPoint p = sel_point_at(t, screen_row, col);
    bool move_start;
    if (sel_cmp(p, s->start) < 0) move_start = true;
    else if (sel_cmp(p, s->end) > 0) move_start = false;
    else move_start = sel_nearer_start(s, p);
    if (s->block) {
        /* The corner nearest the click moves; the opposite one is the anchor. */
        SelPoint c[4] = { { s->start.line, s->start.col }, { s->start.line, s->end.col },
                          { s->end.line, s->start.col },   { s->end.line, s->end.col } };
        int best = 0;
        uint64_t bl = 0;
        int bc = 0;
        for (int i = 0; i < 4; i++) {
            uint64_t dl = (p.line > c[i].line) ? p.line - c[i].line : c[i].line - p.line;
            int dc = abs(p.col - c[i].col);
            if (i == 0 || dl < bl || (dl == bl && dc < bc)) { best = i; bl = dl; bc = dc; }
        }
        s->anchor = s->anchor_end = c[3 - best];
        s->press_x = s->last_x = px;
        s->press_y = s->last_y = py;
        s->active = true;
        sel_apply_point(s, t, p);
        return;
    }
    /* The end that stays becomes the anchor unit, so a later drag extends by
     * whole units from it. */
    SelPoint keep = move_start ? s->end : s->start;
    sel_unit(s, t, keep, &s->anchor, &s->anchor_end);
    s->press_x = s->last_x = px;
    s->press_y = s->last_y = py;
    s->active = true;
    sel_apply_point(s, t, p);
}

bool selection_finish(Selection *s, const Terminal *t)
{
    if (!s) return false;
    if (!s->active) return s->valid;
    s->active = false;
    if (!t || s->epoch != t->epoch) {
        selection_clear(s);
        return false;
    }
    s->gen = t->write_gen;
    return s->valid;
}

void selection_clear(Selection *s)
{
    if (s) memset(s, 0, sizeof(*s));
}

void selection_select_all(Selection *s, const Terminal *t)
{
    if (!s) return;
    selection_clear(s);
    if (!t) return;
    int last = term_logical_rows(t) - 1;
    while (last >= 0 &&
           sel_row_blank(t, t->lines[(t->lines_start + last) % t->lines_capacity]))
        last--;
    if (last < 0) return;                          /* an empty terminal: nothing */
    s->mode = SEL_STREAM;
    s->start.line = t->lines_recycled;
    s->start.col = 0;
    s->end.line = t->lines_recycled + (uint64_t)last;
    s->end.col = t->cols - 1;
    s->anchor = s->start;
    s->anchor_end = s->end;
    s->epoch = t->epoch;
    s->gen = t->write_gen;
    s->valid = true;
}

bool selection_contains(const Selection *s, const Terminal *t, int screen_row, int col)
{
    if (!s || !t || !s->valid || s->epoch != t->epoch) return false;
    int logical = term_view_to_logical(t, screen_row);
    if (logical < 0) return false;
    uint64_t line = t->lines_recycled + (uint64_t)logical;
    if (line < s->start.line || line > s->end.line) return false;
    if (s->block) {
        /* A pair is in the rectangle when either half is. */
        const TermRow *br = sel_row(t, line);
        int u0 = col, u1 = col;
        if (br && col >= 0 && col < t->cols) {
            u0 = term_unit_start(br, t->cols, col);
            u1 = u0 + term_unit_cells(br, t->cols, u0) - 1;
        }
        if (u1 < s->start.col || u0 > s->end.col) return false;
    } else {
        if (line == s->start.line && col < s->start.col) return false;
        if (line == s->end.line && col > s->end.col) return false;
    }
    if (!s->active) {
        /* Written since the release: no longer what was selected, so the
         * highlight goes row by row as the output overwrites it. */
        const TermRow *r = sel_row(t, line);
        if (!r || sel_gen_newer(r->gen, s->gen)) return false;
    }
    return true;
}

bool selection_in_view(const Selection *s, const Terminal *t)
{
    if (!s || !t || !s->valid || s->epoch != t->epoch || t->rows <= 0) return false;
    uint64_t top = t->lines_recycled + (uint64_t)term_view_to_logical(t, 0);
    uint64_t bottom = top + (uint64_t)(t->rows - 1);
    return s->start.line <= bottom && s->end.line >= top;
}

/* The rectangle as text: each row's slice is one line with trailing blanks
 * trimmed, a row too short for the left edge an empty line, CRLF between
 * lines. Wrapped flags are ignored (a block is by screen row). A wide pair is
 * copied whole when either half lies in the rectangle, and the pad cell a
 * wrapped row may end in is skipped; a cell's combining marks go with it. A
 * stray mark cell at the left edge (its base lies outside the rectangle) is
 * left out. Like the stream copy, trailing empty lines are dropped,
 * so a rectangle over nothing copies "". */
static void sel_copy_block(const Selection *s, const Terminal *t, SelBuf *b)
{
    uint64_t first = (s->start.line < t->lines_recycled) ? t->lines_recycled : s->start.line;
    for (uint64_t ln = first; ln <= s->end.line; ln++) {
        const TermRow *r = sel_row(t, ln);
        if (!r) break;
        if (ln != first) sb_put(b, "\r\n", 2);
        int c0 = s->start.col, c1 = s->end.col;
        if (c1 > t->cols - 1) c1 = t->cols - 1;
        int text_cols = term_row_text_cols(r, t->cols);
        c0 = term_unit_start(r, t->cols, c0);
        c1 += term_unit_cells(r, t->cols, c1) - 1;
        if (c1 > text_cols - 1) c1 = text_cols - 1;
        /* Not r->len: insert-character moves cells right without raising it. */
        while (c1 + 1 < text_cols && selection_is_combining(r->cells[c1 + 1].codepoint)) c1++;
        while (c0 <= c1 && selection_is_combining(r->cells[c0].codepoint)) c0++;
        size_t keep = b->len;
        sel_put_cells(b, r, c0, c1, &keep);
        sb_cut(b, keep);
    }
    while (b->len >= 2 && b->p[b->len - 2] == '\r' && b->p[b->len - 1] == '\n')
        sb_cut(b, b->len - 2);
}

char *selection_copy_text(const Selection *s, const Terminal *t, size_t *out_len)
{
    SelBuf b = { NULL, 0, 0 };
    sb_put(&b, "", 0);                             /* always a string */
    if (out_len) *out_len = 0;
    if (!s || !t || !s->valid || s->epoch != t->epoch) return b.p;
    /* Stale: copy nothing. The const API cannot clear it; selection_sync(),
     * which the window calls before every copy, does. */
    if (!s->active && sel_rows_newer(s, t)) return b.p;

    if (s->block) {
        sel_copy_block(s, t, &b);
        if (out_len) *out_len = b.len;
        return b.p;
    }
    uint64_t first = s->start.line;
    int first_col = s->start.col;
    if (first < t->lines_recycled) {               /* its head has been recycled */
        first = t->lines_recycled;
        first_col = 0;
    }
    size_t keep = 0;   /* end of the current logical line's last non-blank cell */
    for (uint64_t ln = first; ln <= s->end.line; ln++) {
        const TermRow *r = sel_row(t, ln);
        if (!r) break;
        if (ln != first && !r->wrapped) {          /* a new logical line */
            sb_cut(&b, keep);                      /* trim the one just finished */
            sb_put(&b, "\r\n", 2);
            keep = b.len;
        }
        int c0 = (ln == first) ? first_col : 0;
        int c1 = (ln == s->end.line) ? s->end.col : t->cols - 1;
        if (c1 > t->cols - 1) c1 = t->cols - 1;
        c0 = term_unit_start(r, t->cols, c0);
        int text_cols = term_row_text_cols(r, t->cols);
        if (c1 > text_cols - 1) c1 = text_cols - 1;
        sel_put_cells(&b, r, c0, c1, &keep);
    }
    sb_cut(&b, keep);
    /* Trailing empty rows are dropped: no CRLF after the last line. */
    while (b.len >= 2 && b.p[b.len - 2] == '\r' && b.p[b.len - 1] == '\n')
        sb_cut(&b, b.len - 2);
    if (out_len) *out_len = b.len;
    return b.p;
}

bool selection_sync(Selection *s, const Terminal *t)
{
    if (!s || !t || (!s->valid && !s->active)) return false;
    if (s->epoch != t->epoch || s->end.line < t->lines_recycled) {
        selection_clear(s);              /* renumbered or replaced, or all recycled */
        return true;
    }
    bool changed = sel_trim(s, t);
    if (!s->active) {
        if (sel_rows_newer(s, t)) {
            selection_clear(s);
            return true;
        }
        /* No selected row is newer than the stamp, so none is newer than
         * now: compare later writes against now, and the next call with
         * nothing written is two compares. */
        s->gen = t->write_gen;
    }
    return changed;
}

int selection_char_class(uint32_t cp)
{
    if (cell_text_codepoint(cp) == (uint32_t)' ') return 0;
    if ((cp >= '0' && cp <= '9') || (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') ||
        cp == '_' || cp == '-' || cp == '.' || cp == '/' || cp == '~' || cp == ':' || cp == '@')
        return 1;
    if ((cp >= 0xC0u && cp <= 0x2AFu && cp != 0xD7u && cp != 0xF7u) ||
        (cp >= 0x370u && cp <= 0x52Fu))
        return 1;
    return 2 + (int)cp;
}

bool selection_is_combining(uint32_t cp)
{
    return (cp >= 0x0300u && cp <= 0x036Fu) || (cp >= 0x1AB0u && cp <= 0x1AFFu) ||
           (cp >= 0x1DC0u && cp <= 0x1DFFu) || (cp >= 0x20D0u && cp <= 0x20FFu) ||
           (cp >= 0xFE20u && cp <= 0xFE2Fu);
}

/* ---- the lone-Alt-tap decision ------------------------------------------ */

void alt_tap_key_down(AltTap *a, bool repeat)
{
    if (!a) return;
    if (!repeat) a->used = false;                  /* a fresh press, not auto-repeat */
    a->alt_down = true;
}

void alt_tap_mouse_press(AltTap *a)
{
    if (!a) return;
    a->used = true;                                /* alt_down is the key-down's to set */
}

bool alt_tap_key_up(AltTap *a)
{
    if (!a) return false;
    bool swallow = a->used;
    a->alt_down = false;
    a->used = false;
    return swallow;
}

void alt_tap_reset(AltTap *a)
{
    if (a) memset(a, 0, sizeof(*a));
}
