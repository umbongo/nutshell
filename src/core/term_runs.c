#include "term_runs.h"
#include "string_utils.h"
#include "unicode_width.h"
#include "../term/term_wide.h"

static int cp_wchars(uint32_t cp) { return cp > 0xFFFFu ? 2 : 1; }

static bool unit_clean(const TermRow *row, int col, int cells, const TermRunStyle *st)
{
    for (int i = 0; i < cells; i++)
        if (!st[col + i].clean) return false;
    return term_marks_get(row, col, NULL) == 0;
}

static void put_cp(TermRun *out, uint32_t cp, int dx)
{
    if (cp > 0xFFFFu) {
        out->text[out->n] = (uint16_t)(0xD800u + ((cp - 0x10000u) >> 10));
        out->dx[out->n++] = dx;
        out->text[out->n] = (uint16_t)(0xDC00u + ((cp - 0x10000u) & 0x3FFu));
        out->dx[out->n++] = 0;
    } else {
        out->text[out->n] = (uint16_t)cp;
        out->dx[out->n++] = dx;
    }
}

bool term_mark_placed(uint32_t cp)
{
    if (cp > 0xFFFFu || uc_width(cp) != 0) return false;
    if ((cp >= 0x1160u && cp <= 0x11FFu) || (cp >= 0xD7B0u && cp <= 0xD7FFu)) return false;
    if (cp == 0x034Fu || cp == 0x061Cu || cp == 0xFEFFu) return false;
    if (cp >= 0x180Bu && cp <= 0x180Fu) return false;
    if (cp >= 0x200Bu && cp <= 0x206Fu) return false;
    if (cp >= 0xFE00u && cp <= 0xFE0Fu) return false;
    return !(cp >= 0xFFF9u && cp <= 0xFFFBu);
}

int term_mark_origin(uint32_t cp, bool mark_in_primary, int base_w, int mark_w, int char_w)
{
    if (base_w <= 0 || base_w > 2 * char_w) base_w = 2 * char_w;
    if ((cp >= 0x302Au && cp <= 0x302Fu) || cp == 0x3099u || cp == 0x309Au) return 0;
    if (mark_in_primary) return (base_w - char_w) / 2;
    return (base_w - (mark_w > 0 ? mark_w : 0)) / 2;
}

bool term_run_next(const TermRow *row, int cols, int col, int right_col, int char_w,
                   const TermRunStyle *styles, TermRun *out)
{
    if (!row || !styles || !out || col < 0 || col >= cols) return false;
    if (right_col > cols) right_col = cols;
    int u = term_unit_start(row, cols, col);
    while (u < right_col) {
        int cells = term_unit_cells(row, cols, u);
        if (!unit_clean(row, u, cells, styles)) break;
        u += cells;
    }
    if (u >= right_col) return false;

    out->start_col = u;
    out->fg = styles[u].fg;
    out->bg = styles[u].bg;
    out->bold = styles[u].bold;
    out->n = 0;
    out->n_units = 0;

    while (u < cols) {
        const TermRunStyle *s = &styles[u];
        if (s->fg != out->fg || s->bg != out->bg || s->bold != out->bold) break;
        int cells = term_unit_cells(row, cols, u);
        uint32_t base = row->cells[u].codepoint;
        if (base == TERM_CELL_CONT) base = 0;        /* an orphan draws blank */
        else base = cell_text_codepoint(base);
        const uint32_t *marks = NULL;
        int nm = s->hidden ? 0 : term_marks_get(row, u, &marks);
        if (s->hidden || base == 0) base = ' ';
        int m0 = 0;
        for (uint32_t syl; m0 < nm && (syl = uc_hangul_compose(base, marks[m0])) != 0; m0++)
            base = syl;
        int need = cp_wchars(base);
        for (int i = m0; i < nm; i++) need += cp_wchars(marks[i]);
        if (out->n + need > TERM_RUN_MAX || out->n_units >= TERM_RUN_MAX) break;

        TermRunUnit *ru = &out->units[out->n_units++];
        ru->col = u;
        ru->cells = cells;
        ru->wstart = out->n;
        put_cp(out, base, cells * char_w);
        for (int i = m0; i < nm; i++)
            if (cells == 1 || !term_mark_placed(marks[i])) put_cp(out, marks[i], 0);
        ru->wcount = out->n - ru->wstart;
        u += cells;
    }
    out->end_col = u;
    return out->n_units > 0;
}

bool term_glyph_may_overhang(const TermRow *row, int cols, int col,
                             const TermRunStyle *styles)
{
    if (!row || !styles || col < 0 || col + 1 >= cols) return false;
    if (styles[col].hidden) return false;
    uint32_t cp = row->cells[col].codepoint;
    if (cp == TERM_CELL_CONT) return false;
    cp = cell_text_codepoint(cp);   /* C0, DEL and C1 draw as a blank */
    if (cp <= 0x7Fu) return false;
    if (term_unit_cells(row, cols, col) != 1) return false;
    if (cell_text_codepoint(row->cells[col + 1].codepoint) != (uint32_t)' ')
        return false;   /* only a cell drawn blank; TERM_CELL_CONT is not */
    if (term_marks_get(row, col + 1, NULL) > 0) return false;
    return styles[col].bg == styles[col + 1].bg;
}
