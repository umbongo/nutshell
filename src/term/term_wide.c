#include "term_wide.h"
#include "unicode_width.h"
#include "string_utils.h"
#include <stdlib.h>
#include <string.h>

/* The marks of one row: an array of entries, one per column that has marks,
 * in no order. The array doubles when it is full (from 4), so n marked
 * columns cost O(log n) allocations; growing allocates a new array, copies
 * and frees the old one, so a failed growth leaves the store intact. */
typedef struct {
    int      col;
    int      n;
    uint32_t cp[TERM_MARKS_MAX];
} MarkEntry;

struct TermMarks {
    MarkEntry *e;
    int count;
    int cap;
};

bool term_cell_is_lead(const TermCell *c) {
    /* No wide codepoint is below U+1100 (tested against the table). */
    return c->codepoint >= 0x1100u && c->codepoint != TERM_CELL_CONT && uc_width(c->codepoint) == 2;
}

#define is_lead term_cell_is_lead

static MarkEntry *find(const TermMarks *m, int col) {
    if (!m) return NULL;
    for (int i = 0; i < m->count; i++)
        if (m->e[i].col == col) return &m->e[i];
    return NULL;
}

/* Drop the entry at index i; the store is freed with its last entry. */
static void remove_at(TermRow *row, int i) {
    TermMarks *m = row->marks;
    m->e[i] = m->e[m->count - 1];
    m->count--;
    if (m->count == 0) term_marks_free(row);
}

/* A fresh entry for col in row's store, or NULL on out of memory with the
 * row unchanged. The caller fills it. */
static MarkEntry *add_entry(TermRow *row, int col) {
    TermMarks *m = row->marks;
    bool fresh = false;
    if (!m) {
        m = term_calloc(1, sizeof *m);
        if (!m) return NULL;
        fresh = true;
    }
    if (m->count == m->cap) {
        int newcap = m->cap ? m->cap * 2 : 4;
        MarkEntry *grown = term_calloc((size_t)newcap, sizeof *grown);
        if (!grown) {
            if (fresh) free(m);
            return NULL;
        }
        if (m->count > 0) memcpy(grown, m->e, (size_t)m->count * sizeof *grown);
        free(m->e);
        m->e = grown;
        m->cap = newcap;
    }
    row->marks = m;
    MarkEntry *ent = &m->e[m->count++];
    ent->col = col;
    ent->n = 0;
    return ent;
}

int term_marks_attach(TermRow *row, int cols, int col, uint32_t cp) {
    if (!row || col < 0 || col >= cols) return -1;
    MarkEntry *ent = find(row->marks, col);
    if (ent) {
        if (ent->n >= TERM_MARKS_MAX) return -1;
    } else {
        ent = add_entry(row, col);
        if (!ent) return -1;
    }
    ent->cp[ent->n++] = cp;
    return 0;
}

int term_marks_get(const TermRow *row, int col, const uint32_t **out) {
    const MarkEntry *ent = row ? find(row->marks, col) : NULL;
    if (out) *out = ent ? ent->cp : NULL;
    return ent ? ent->n : 0;
}

void term_marks_clear(TermRow *row, int from, int to) {
    if (!row || !row->marks) return;
    for (int i = row->marks->count - 1; i >= 0; i--) {
        int c = row->marks->e[i].col;
        if (c >= from && c < to) {
            remove_at(row, i);
            if (!row->marks) return;
        }
    }
}

void term_marks_shift(TermRow *row, int cols, int from, int n) {
    if (!row || !row->marks || n == 0) return;
    for (int i = row->marks->count - 1; i >= 0; i--) {
        MarkEntry *ent = &row->marks->e[i];
        int c = ent->col;
        if (c < from) continue;
        if (n > 0) {
            if (c + n >= cols) {
                remove_at(row, i);
                if (!row->marks) return;
            } else {
                ent->col = c + n;
            }
        } else {
            if (c < from - n) {
                remove_at(row, i);
                if (!row->marks) return;
            } else {
                ent->col = c + n;
            }
        }
    }
}

int term_marks_copy(const TermRow *src, int src_col, TermRow *dst, int dst_col) {
    const MarkEntry *s = src ? find(src->marks, src_col) : NULL;
    if (!s) {
        term_marks_clear(dst, dst_col, dst_col + 1);
        return 0;
    }
    int n = s->n;                      /* a local copy: src may be dst */
    uint32_t cps[TERM_MARKS_MAX];
    memcpy(cps, s->cp, sizeof cps);
    MarkEntry *d = find(dst->marks, dst_col);
    if (!d) {
        d = add_entry(dst, dst_col);
        if (!d) return -1;
    }
    d->n = n;
    memcpy(d->cp, cps, sizeof cps);
    return 0;
}

void term_marks_free(TermRow *row) {
    if (!row || !row->marks) return;
    free(row->marks->e);
    free(row->marks);
    row->marks = NULL;
}

static void blank_cell(TermRow *row, int col) {
    row->cells[col].codepoint = 0u;
    /* the broken half keeps its own background, loses fg and flags (bce) */
    row->cells[col].attr = term_attr_blank(&row->cells[col].attr);
    term_marks_clear(row, col, col + 1);
}

void term_row_fix_pairs(TermRow *row, int cols, int from, int to) {
    if (!row || cols < 2) return;
    int lo = from - 1 < 0 ? 0 : from - 1;
    int hi = to > cols - 1 ? cols - 1 : to;
    for (int i = lo; i <= hi; i++) {
        TermCell *c = &row->cells[i];
        if (c->codepoint == TERM_CELL_CONT) {
            if (i == 0 || !is_lead(&row->cells[i - 1])) blank_cell(row, i);
        } else if (is_lead(c)) {
            if (i + 1 >= cols || row->cells[i + 1].codepoint != TERM_CELL_CONT) blank_cell(row, i);
        }
    }
}

int term_unit_start(const TermRow *row, int cols, int col) {
    if (!row || col <= 0 || col >= cols) return col;
    if (row->cells[col].codepoint == TERM_CELL_CONT && is_lead(&row->cells[col - 1])) return col - 1;
    return col;
}

int term_unit_cells(const TermRow *row, int cols, int col) {
    if (!row || col < 0 || col + 1 >= cols) return 1;
    if (is_lead(&row->cells[col]) && row->cells[col + 1].codepoint == TERM_CELL_CONT) return 2;
    return 1;
}

bool term_cell_has_cursor(const Terminal *term, int screen_row, int col) {
    if (!term || !term->cursor.visible || term->scrollback_offset != 0) return false;
    if (screen_row != term->cursor.row) return false;
    if (screen_row < 0 || screen_row >= term->rows || col < 0 || col >= term->cols) return false;
    const TermRow *row = term->lines[term_screen_to_phys(term, screen_row)];
    int cc = term->cursor.col;
    if (cc >= term->cols) return false;   /* a pending wrap draws no cursor */
    if (cc < 0) cc = 0;
    if (!row) return col == cc;
    return term_unit_start(row, term->cols, col) == term_unit_start(row, term->cols, cc);
}

static bool row_pairs_ok(const TermRow *row, int cols) {
    if (!row) return true;
    if (cols >= 2) {
        for (int i = 0; i < cols; i++) {
            const TermCell *c = &row->cells[i];
            if (c->codepoint == TERM_CELL_CONT) {
                if (i == 0 || !is_lead(&row->cells[i - 1])) return false;
                if (term_marks_get(row, i, NULL) != 0) return false;
            } else if (is_lead(c)) {
                if (i + 1 >= cols || row->cells[i + 1].codepoint != TERM_CELL_CONT) return false;
            }
        }
    }
    return true;
}

static bool ring_pairs_ok(TermRow **lines, int capacity, int start, int count, int cols) {
    if (!lines || capacity <= 0) return true;
    for (int i = 0; i < count; i++)
        if (!row_pairs_ok(lines[(start + i) % capacity], cols)) return false;
    return true;
}

bool term_check_pairs(const Terminal *term) {
    if (!term) return true;
    if (!ring_pairs_ok(term->lines, term->lines_capacity, term->lines_start,
                       term->lines_count, term->cols))
        return false;
    if (term->alt_screen_active &&
        !ring_pairs_ok(term->primary_lines, term->primary_lines_capacity,
                       term->primary_lines_start, term->primary_lines_count, term->cols))
        return false;
    return true;
}

size_t term_cell_text(const TermRow *row, int col, char *out) {
    uint32_t base = row->cells[col].codepoint;
    if (base == TERM_CELL_CONT) return 0;
    size_t n = (size_t)utf8_encode(cell_text_codepoint(base), out);
    const uint32_t *m = NULL;
    int k = term_marks_get(row, col, &m);
    for (int i = 0; i < k; i++)
        n += (size_t)utf8_encode(m[i], out + n);
    return n;
}

int term_row_text_cols(const TermRow *row, int cols) {
    if (row->wide_pad && cols > 0 && row->cells[cols - 1].codepoint == 0) return cols - 1;
    return cols;
}
