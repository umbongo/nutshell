#include "renderer.h"
#include "display_buffer.h"
#include "paint_cover.h"
#include "selection.h"
#include "theme.h"
#include "term_colors.h"
#include "term_underline.h"
#include "ns_tokens.h"
#include "dlog.h"
#include "blink.h"
#include "term_runs.h"
#include "glyph_lack.h"
#include "string_utils.h"
#include "../term/term_wide.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include "dwm_util.h" /* also defines DWMWA_USE_IMMERSIVE_DARK_MODE */

static COLORREF to_colorref(uint32_t rgb) {
    /* TermAttr stores 0xRRGGBB, Windows uses 0x00BBGGRR */
    return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

void renderer_init(Renderer *r, const char *fontName, int fontSize, int dpi) {
    if (!r) return;
    r->run_styles = NULL;
    r->run_styles_cap = 0;
    r->lack[0].bits = NULL;
    r->lack[1].bits = NULL;

    int height = -MulDiv(fontSize, dpi, 72);
    r->dpi = dpi;
    r->charAscent = 13;
    r->last_paint_offset = -1;

    r->hFont = CreateFont(height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                          DEFAULT_CHARSET, OUT_TT_PRECIS,
                          CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          FIXED_PITCH | FF_MODERN, fontName);

    r->hBoldFont = CreateFont(height, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_TT_PRECIS,
                              CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              FIXED_PITCH | FF_MODERN, fontName);

    /* Fallback font for characters missing from the primary font (emoji, rare
     * Unicode symbols, etc.).  "Segoe UI Symbol" is present on all Windows 10+
     * systems and covers a broad range of Unicode including box-drawing, arrows,
     * mathematical operators, and many symbol blocks. */
    r->hFallbackFont = CreateFont(height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_TT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                  DEFAULT_PITCH | FF_DONTCARE, "Segoe UI Symbol");
    r->hBoldFallbackFont = CreateFont(height, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                      DEFAULT_CHARSET, OUT_TT_PRECIS,
                                      CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                      DEFAULT_PITCH | FF_DONTCARE, "Segoe UI Symbol");

    if (!r->hFont || !r->hBoldFont) {
        if (r->hFont)     { DeleteObject(r->hFont);     r->hFont = NULL; }
        if (r->hBoldFont) { DeleteObject(r->hBoldFont); r->hBoldFont = NULL; }
        r->charWidth = 8;
        r->charHeight = 16;
        return;
    }

    /* Calculate char dimensions */
    HDC hdc = GetDC(NULL);
    if (!hdc) {
        r->charWidth = 8;
        r->charHeight = 16;
        return;
    }
    HFONT oldFont = SelectObject(hdc, r->hFont);
    TEXTMETRIC tm;
    GetTextMetrics(hdc, &tm);
    r->charWidth = tm.tmAveCharWidth;
    r->charHeight = tm.tmHeight;
    r->charAscent = tm.tmAscent;
    SelectObject(hdc, oldFont);
    ReleaseDC(NULL, hdc);

    r->defaultFg = RGB(0,   0,   0);   /* #000000 — overridden by apply_config_colors() */
    r->defaultBg = RGB(255, 255, 255); /* #FFFFFF — overridden by apply_config_colors() */

    /* Display buffer starts empty — allocated on first draw */
    memset(&r->dispbuf, 0, sizeof(r->dispbuf));
    r->prev_cursor_row = -1;
    r->prev_cursor_col = -1;
}

void renderer_free(Renderer *r) {
    if (!r) return;
    if (r->hFont)             { DeleteObject(r->hFont);             r->hFont = NULL; }
    if (r->hBoldFont)         { DeleteObject(r->hBoldFont);         r->hBoldFont = NULL; }
    if (r->hFallbackFont)     { DeleteObject(r->hFallbackFont);     r->hFallbackFont = NULL; }
    if (r->hBoldFallbackFont) { DeleteObject(r->hBoldFallbackFont); r->hBoldFallbackFont = NULL; }
    glyph_lack_reset(&r->lack[0]);
    glyph_lack_reset(&r->lack[1]);
    dispbuf_free(&r->dispbuf);
    free(r->run_styles);
    r->run_styles = NULL;
    r->run_styles_cap = 0;
}

/* The TermRow shown at screen_row in the view as scrolled. It uses
 * term_view_to_logical() (term.h), the mapping the selection uses too, so
 * the highlight and the copy name the same rows (spec 2026-10-20 section
 * 2.8). */
static TermRow *get_visible_row(Terminal *term, int screen_row) {
    int logical_idx = term_view_to_logical(term, screen_row);
    if (logical_idx < 0 || logical_idx >= term->lines_capacity) return NULL;
    return term->lines[(term->lines_start + logical_idx) % term->lines_capacity];
}

/* Resolve a cell's fg, bg, and bold flag. Every colour decision -- the
 * theme's colour table (designed 0-15 on the light themes, floored above),
 * explicit backgrounds, dim, reverse, the cursor
 * and the selection -- is term_colors_resolve()'s (src/core/term_colors.c,
 * tested natively); this only says which cell is the cursor and which are
 * selected, and converts to COLORREF. */
static void resolve_cell(const TermPalette *pal, const TermCell *cell,
                          const Terminal *term, int row_idx, int col_idx,
                          const Selection *sel,
                          COLORREF *out_fg, COLORREF *out_bg,
                          bool *out_bold)
{
    unsigned draw_flags = 0u;
    if (term_cell_has_cursor(term, row_idx, col_idx))
        draw_flags |= TERM_DRAW_CURSOR;
    if (sel && selection_contains(sel, term, row_idx, col_idx))
        draw_flags |= TERM_DRAW_SELECTED;
    uint32_t fg = 0u, bg = 0u;
    term_colors_resolve(pal, cell, draw_flags, &fg, &bg);
    *out_fg = to_colorref(fg);
    *out_bg = to_colorref(bg);
    *out_bold = (cell->attr.flags & TERM_ATTR_BOLD) != 0;
}

/* Does the primary font lack cp? Remembered per font in r->lack, so GDI is
 * asked once per code point, not once per cell per paint. Beyond the BMP the
 * answer is always yes: GetGlyphIndicesW cannot tell, so the runs draw every
 * such character with the fallback font. The font selected into hdc is
 * restored. */
static bool primary_lacks(Renderer *r, HDC hdc, uint32_t cp, bool bold)
{
    if (cp > 0xFFFFu) return true;
    GlyphLack *g = &r->lack[bold ? 1 : 0];
    GlyphState st = glyph_lack_get(g, cp);
    if (st != GLYPH_UNKNOWN) return st == GLYPH_LACKS;
    HFONT f = bold ? r->hBoldFont : r->hFont;
    if (!f) return false;
    HGDIOBJ prev = SelectObject(hdc, f);
    WCHAR wc = (WCHAR)cp;
    WORD gidx = 0;
    bool lacks = GetGlyphIndicesW(hdc, &wc, 1, &gidx, GGI_MARK_NONEXISTING_GLYPHS)
                     != GDI_ERROR && gidx == 0xFFFF;
    SelectObject(hdc, prev);
    glyph_lack_set(g, cp, lacks);
    return lacks;
}

/* Is the cell at ci a symbol the fallback font draws, which may overhang its
 * blank neighbour? */
static bool symbol_overhangs(Renderer *r, HDC hdc, const TermRow *row, int cols, int ci)
{
    if (!r->hFallbackFont) return false;
    if (!term_glyph_may_overhang(row, cols, ci, r->run_styles)) return false;
    uint32_t cp = cell_text_codepoint(row->cells[ci].codepoint);
    return primary_lacks(r, hdc, cp, r->run_styles[ci].bold);
}

/* The marks on a pair, each drawn on its own over the whole character
 * (term_runs.h, term_mark_placed): the run's text holds the base alone. bf is
 * the font that drew the base. Clipped to the pair; the text colour is the
 * caller's, and so is the selected font, which is restored. */
static void draw_pair_marks(HDC hdc, Renderer *r, const TermRow *row, int col,
                            const WCHAR *base, int base_n, HFONT bf, bool bold, LONG px, LONG py)
{
    const uint32_t *marks = NULL;
    int nm = term_marks_get(row, col, &marks);
    HGDIOBJ prev = GetCurrentObject(hdc, OBJ_FONT);
    int base_w = -1;
    for (int i = 0; i < nm; i++) {
        if (!term_mark_placed(marks[i])) continue;
        WCHAR wc = (WCHAR)marks[i];
        SIZE sz = {0, 0};
        if (base_w < 0) {
            SelectObject(hdc, bf);
            GetTextExtentPoint32W(hdc, base, base_n, &sz);
            base_w = (int)sz.cx;
            SetBkMode(hdc, TRANSPARENT);
        }
        HFONT fb = bold ? r->hBoldFallbackFont : r->hFallbackFont;
        bool lacks = fb && primary_lacks(r, hdc, marks[i], bold);
        SelectObject(hdc, lacks ? fb : bold ? r->hBoldFont : r->hFont);
        sz.cx = 0;
        GetTextExtentPoint32W(hdc, &wc, 1, &sz);
        RECT clip = {px, py, px + 2 * (LONG)r->charWidth, py + r->charHeight};
        ExtTextOutW(hdc, (int)px + term_mark_origin(marks[i], !lacks, base_w, (int)sz.cx,
                                                    r->charWidth),
                    (int)py, ETO_CLIPPED, &clip, &wc, 1, NULL);
    }
    if (base_w >= 0) SetBkMode(hdc, OPAQUE);
    SelectObject(hdc, prev);
}

/* A blinking cell is not underlined while the blink phase hides it. */
static bool cell_underlined(const TermCell *c, bool blink_hidden)
{
    uint32_t cp = c->codepoint;
    uint8_t fl = c->attr.flags;
    blink_cell_apply(blink_hidden, &cp, &fl);
    return (fl & TERM_ATTR_UNDERLINE) != 0;
}

/* Fill the underline bar of every TERM_ATTR_UNDERLINE cell in columns
 * [from, to) of a row, in `colour`, merging neighbours into one bar. The
 * geometry is term_underline_geom()'s. The bar is a background-colour fill
 * (an empty ETO_OPAQUE text out), as the other solid fills here are. The
 * background colour is restored to what the caller had set. */
static void draw_underlines(HDC hdc, const Renderer *r, const TermRow *row,
                            int from, int to, int x, LONG py, COLORREF colour,
                            bool blink_hidden)
{
    int ul_top, ul_h;
    term_underline_geom(r->charHeight, r->charAscent, r->dpi, &ul_top, &ul_h);
    COLORREF saved_bk = GetBkColor(hdc);
    for (int ci = from; ci < to; ) {
        if (!cell_underlined(&row->cells[ci], blink_hidden)) { ci++; continue; }
        int cj = ci;
        while (cj < to && cell_underlined(&row->cells[cj], blink_hidden)) cj++;
        RECT bar = {(LONG)x + (LONG)ci * r->charWidth, py + ul_top,
                    (LONG)x + (LONG)cj * r->charWidth, py + ul_top + ul_h};
        SetBkColor(hdc, colour);
        ExtTextOutW(hdc, bar.left, bar.top, ETO_OPAQUE, &bar, L"", 0, NULL);
        ci = cj;
    }
    SetBkColor(hdc, saved_bk);
}

void renderer_draw(Renderer *r, HDC hdc, Terminal *term, int x, int y, const RECT *paintRect, const Selection *sel) {
    if (!r || !term) return;

    /* Ensure display buffer matches terminal dimensions */
    if (r->dispbuf.rows != term->rows || r->dispbuf.cols != term->cols) {
        dispbuf_resize(&r->dispbuf, term->rows, term->cols);
        if (!r->dispbuf.cells) return;
    }

    LARGE_INTEGER t_start;
    QueryPerformanceCounter(&t_start);
    int rows_in_rect = 0, rows_covered = 0, rows_painted = 0, rows_skipped = 0;
    HFONT oldFont = SelectObject(hdc, r->hFont);
    SetBkMode(hdc, OPAQUE);
    bool cur_bold = false;  /* track which font is selected */

    /* Hide cursor when scrolled back — it's below the visible area */
    int cursor_row = (term->cursor.visible && term->scrollback_offset == 0)
                     ? term->cursor.row : -1;
    int cursor_col = (term->cursor.visible && term->scrollback_offset == 0)
                     ? term->cursor.col : -1;
    /* A selection in view disables the clean-row skip below, so its
     * highlight is painted on rows nothing else dirtied. */
    bool has_sel = sel && selection_in_view(sel, term);
    /* The current theme's colour tables, rebuilt by every ui_theme_resolve(). */
    const TermPalette *pal = &ns_tokens()->term;

    /* If cursor moved, invalidate the old cursor cell in the display buffer
     * so the ghost cursor gets erased on repaint. */
    int prev_row = r->prev_cursor_row;
    int prev_col = r->prev_cursor_col;
    if (prev_row != cursor_row || prev_col != cursor_col) {
        if (prev_row >= 0 && prev_row < r->dispbuf.rows &&
            prev_col >= 0 && prev_col < r->dispbuf.cols) {
            dispbuf_cell_update(&r->dispbuf, prev_row, prev_col,
                                0xFFFFFFFF, 0, 0, 0xFF, 0);  /* force mismatch */
        }
        r->prev_cursor_row = cursor_row;
        r->prev_cursor_col = cursor_col;
    }

    /* If the terminal buffer was swapped (e.g. alt-screen exit), the display
     * buffer shadow is stale — invalidate it to force a full repaint.
     * Also bypass the row-level dirty skip so every row reaches the
     * cell-level shadow check (defense-in-depth). */
    bool force_all_rows = false;
    /* Returning from the scrollback (or moving within it) changes which rows
     * the window shows without dirtying them: paint every row, comparing
     * against the shadow as usual, but do not invalidate it. */
    if (paint_force_rows(term->scrollback_offset, r->last_paint_offset, 0))
        force_all_rows = true;
    if (term->full_redraw_needed) {
        dispbuf_invalidate(&r->dispbuf);
        term->full_redraw_needed = false;
        force_all_rows = true;
        DLOG(DLOG_RENDER, DLOG_TRACE, r->log_sid, "dispbuf.invalidate",
             "why=full_redraw_needed force_all_rows=1");
    }

    /* A row's dirty flag may be cleared only when this paint contained the
     * row's whole rectangle. A partial update region (the 14px gutter
     * exposed when the scrollbar hides for the alternate screen,
     * 2026-10-14) paints only the cells inside it; marking the row clean
     * then strands the rest of the row until some later full-width paint.
     * Left dirty, the row is finished by the next full-window invalidate.
     * A row the paint only partly contained also gets its shadow row
     * poisoned, because GDI clips a cell that straddles the paint edge
     * while the bookkeeping below would record it as painted
     * (src/core/paint_cover.h, display_buffer.h). All range tests are
     * half-open: RECT right and bottom are exclusive. */
    const long content_left  = (long)x;
    const long content_right = (long)x + (long)term->cols * (long)r->charWidth;

    for (int row_idx = 0; row_idx < term->rows; row_idx++) {
        LONG py = (LONG)y + (LONG)row_idx * r->charHeight;

        /* Skip rows outside paint rect */
        if (py + r->charHeight <= paintRect->top || py >= paintRect->bottom) continue;
        rows_in_rect++;

        bool covered = paint_covers_rect(
            (long)paintRect->left, (long)paintRect->top,
            (long)paintRect->right, (long)paintRect->bottom,
            content_left, (long)py,
            content_right, (long)py + (long)r->charHeight) != 0;
        if (covered) rows_covered++;

        TermRow *row = get_visible_row(term, row_idx);
        rows_painted++;   /* undone below if the row turns out clean and is skipped */
        if (!row) {
            /* No terminal content for this row (lines_count < rows after resize).
             * Paint background if the display buffer says these cells are dirty. */
            if (!dispbuf_cell_clean(&r->dispbuf, row_idx, 0,
                                     0, (uint32_t)r->defaultBg, (uint32_t)r->defaultBg, 0, 0)) {
                RECT emptyRect = {x, py, (LONG)x + (LONG)term->cols * r->charWidth, py + r->charHeight};
                SetBkColor(hdc, r->defaultBg);
                ExtTextOutW(hdc, x, (int)py, ETO_OPAQUE, &emptyRect, L"", 0, NULL);
                /* Mark all cells in this row as painted with background */
                for (int c = 0; c < term->cols; c++) {
                    dispbuf_cell_update(&r->dispbuf, row_idx, c,
                                        0, (uint32_t)r->defaultBg, (uint32_t)r->defaultBg, 0, 0);
                }
            }
            continue;
        }

        /* Skip clean rows that don't contain the cursor and aren't selected.
         * When scrolled back, visible rows differ from what was last painted,
         * so we must repaint all of them regardless of dirty flags.
         * Also repaint the previous cursor row to erase the ghost cursor.
         * After a full invalidation (font/zoom/resize) repaint everything. */
        if (!force_all_rows &&
            term->scrollback_offset == 0 &&
            !row->dirty && row_idx != cursor_row && row_idx != prev_row &&
            !has_sel) {
            rows_painted--;
            rows_skipped++;
            continue;
        }

        /* The paint rect's columns: the first whose cell reaches into it (a
         * pair's lead when the rect starts on its continuation) up to the
         * first that starts at or past its right edge. */
        int first_col = 0;
        while (first_col < term->cols &&
               (LONG)x + (LONG)(first_col + 1) * r->charWidth <= paintRect->left)
            first_col++;
        int right_col = first_col;
        while (right_col < term->cols &&
               (LONG)x + (LONG)right_col * r->charWidth < paintRect->right)
            right_col++;
        if (first_col >= right_col) continue;
        first_col = term_unit_start(row, term->cols, first_col);

        /* Each column's resolved style, from the first painted column to the
         * row's end (a run may end past right_col). A pair's halves resolve
         * the cursor together (term_cell_has_cursor). */
        if (!r->run_styles || r->run_styles_cap < term->cols) {
            TermRunStyle *ns = (TermRunStyle *)realloc(r->run_styles,
                (size_t)term->cols * sizeof(TermRunStyle));
            if (!ns) continue;
            r->run_styles = ns;
            r->run_styles_cap = term->cols;
        }
        /* One column left of the paint too: a symbol there may overhang into
         * first_col. */
        int style_from = first_col > 0 ? first_col - 1 : 0;
        for (int ci = style_from; ci < term->cols; ci++) {
            const TermCell *cell = &row->cells[ci];
            COLORREF fg, bg;
            bool bold;
            resolve_cell(pal, cell, term, row_idx, ci, sel, &fg, &bg, &bold);
            uint32_t cp = cell->codepoint;
            uint8_t aflags = cell->attr.flags;
            blink_cell_apply(r->blink_hidden, &cp, &aflags);
            TermRunStyle *st = &r->run_styles[ci];
            st->fg = (uint32_t)fg;
            st->bg = (uint32_t)bg;
            st->bold = bold;
            st->painted = false;
            st->hidden = r->blink_hidden && (cell->attr.flags & TERM_ATTR_BLINK) != 0;
            st->clean = dispbuf_cell_clean(&r->dispbuf, row_idx, ci, cp, (uint32_t)fg,
                                           (uint32_t)bg, aflags,
                                           term_marks_get(row, ci, NULL) > 0 ? 1u : 0u);
        }

        /* A one-cell symbol may overhang a blank neighbour (see the pass after
         * the runs). That neighbour must be repainted whenever the symbol is,
         * or was, painted here, else the overhang's ink would survive a change
         * of the symbol, and so that the overhang is redrawn over the
         * neighbour's fresh fill. Descending, so a forced column does not
         * cascade to the next. */
        for (int ci = term->cols - 2; ci >= style_from; ci--) {
            if (r->run_styles[ci].clean) continue;   /* the pass below redraws its overhang */
            const DisplayCell *old = &r->dispbuf.cells[row_idx * term->cols + ci];
            uint32_t old_cp = cell_text_codepoint(old->codepoint);
            bool was_symbol = old_cp > 0x7Fu && old_cp <= 0x10FFFFu &&
                              primary_lacks(r, hdc, old_cp,
                                            (old->flags & TERM_ATTR_BOLD) != 0);
            if (was_symbol || symbol_overhangs(r, hdc, row, term->cols, ci))
                r->run_styles[ci + 1].clean = false;
        }

        TermRun *run = &r->run;
        for (int col_idx = first_col;
             term_run_next(row, term->cols, col_idx, right_col, r->charWidth,
                           r->run_styles, run);
             col_idx = run->end_col) {
            int run_start = run->start_col;
            int run_len = run->n;
            const WCHAR *run_buf = (const WCHAR *)run->text;
            const INT *run_dx = run->dx;

            /* The shadow now shows every column of the run. */
            for (int ci = run_start; ci < run->end_col; ci++) {
                r->run_styles[ci].painted = true;
                const TermCell *cell = &row->cells[ci];
                uint32_t cp = cell->codepoint;
                uint8_t aflags = cell->attr.flags;
                blink_cell_apply(r->blink_hidden, &cp, &aflags);
                dispbuf_cell_update(&r->dispbuf, row_idx, ci, cp,
                                    r->run_styles[ci].fg, r->run_styles[ci].bg, aflags,
                                    term_marks_get(row, ci, NULL) > 0 ? 1u : 0u);
            }

            /* Select bold/normal font for this run */
            if (run->bold != cur_bold) {
                SelectObject(hdc, run->bold ? r->hBoldFont : r->hFont);
                cur_bold = run->bold;
            }

            COLORREF run_fg = (COLORREF)run->fg;
            COLORREF run_bg = (COLORREF)run->bg;
            SetTextColor(hdc, run_fg);
            SetBkColor(hdc, run_bg);
            LONG px = (LONG)x + (LONG)run_start * r->charWidth;
            int run_cols = run->end_col - run_start;
            RECT runRect = {px, py, px + (LONG)run_cols * r->charWidth, py + r->charHeight};

            /* Check for missing glyphs in non-ASCII runs.  Skip the API call for
             * pure ASCII (common case) to avoid unnecessary Win32 overhead.
             * Surrogate pairs (SMP characters like emoji) always return 0xFFFF from
             * GetGlyphIndicesW since it is a BMP-only API -- they automatically fall
             * through to the fallback path where Uniscribe handles them correctly. */
            bool need_fallback_check = false;
            for (int gi = 0; gi < run_len && !need_fallback_check; gi++) {
                if (run_buf[gi] > 0x7Fu) need_fallback_check = true;
            }
            HFONT fb = run->bold ? r->hBoldFallbackFont : r->hFallbackFont;
            WORD glyph_indices[TERM_RUN_MAX];
            WCHAR primary_buf[TERM_RUN_MAX];
            bool missing[TERM_RUN_MAX];
            bool has_missing = false;
            if (need_fallback_check && fb) {
                GetGlyphIndicesW(hdc, run_buf, (int)run_len, glyph_indices,
                                 GGI_MARK_NONEXISTING_GLYPHS);
                memcpy(primary_buf, run_buf, (size_t)run_len * sizeof(WCHAR));
                for (int ui = 0; ui < run->n_units; ui++) {
                    const TermRunUnit *ru = &run->units[ui];
                    missing[ui] = false;
                    for (int wi = ru->wstart; wi < ru->wstart + ru->wcount; wi++) {
                        if (run_buf[wi] >= 0xDC00u && run_buf[wi] <= 0xDFFFu) continue;
                        if (glyph_indices[wi] == 0xFFFF) { missing[ui] = true; break; }
                    }
                    if (!missing[ui]) continue;
                    has_missing = true;
                    for (int wi = ru->wstart; wi < ru->wstart + ru->wcount; wi++)
                        primary_buf[wi] = L' ';
                }
            }

            /* Draw the entire run with the primary font. The units it lacks are
             * blanks here: GDI would draw them from a linked font, often wider
             * than their cells, and the overdraw below covers only those cells,
             * so a slice of that other glyph stayed in the next one. */
            ExtTextOutW(hdc, (int)px, (int)py, ETO_OPAQUE | ETO_CLIPPED, &runRect,
                        has_missing ? primary_buf : run_buf, (UINT)run_len, run_dx);

            /* Overdraw missing-glyph units using the Unicode fallback font.
             * Each missing unit (one cell or a pair) is redrawn on its own,
             * clipped to its own rectangle, with its whole WCHAR span, so the
             * proportional fallback font stays within the terminal grid. */
            if (has_missing) {
                SelectObject(hdc, fb);
                for (int ui = 0; ui < run->n_units; ui++) {
                    const TermRunUnit *ru = &run->units[ui];
                    if (!missing[ui]) continue;
                    LONG px_c = (LONG)x + (LONG)ru->col * r->charWidth;
                    RECT cellRect = {px_c, py,
                                     px_c + (LONG)ru->cells * r->charWidth,
                                     py + r->charHeight};
                    ExtTextOutW(hdc, (int)px_c, (int)py, ETO_OPAQUE | ETO_CLIPPED,
                                &cellRect, run_buf + ru->wstart, (UINT)ru->wcount,
                                run_dx + ru->wstart);
                }
                /* Restore primary font -- cur_bold remains valid */
                SelectObject(hdc, run->bold ? r->hBoldFont : r->hFont);
            }

            /* The marks on pairs, over the bases drawn above. */
            for (int ui = 0; row->marks && ui < run->n_units; ui++) {
                const TermRunUnit *ru = &run->units[ui];
                if (ru->cells != 2 || r->run_styles[ru->col].hidden) continue;
                draw_pair_marks(hdc, r, row, ru->col, run_buf + ru->wstart, ru->wcount,
                                has_missing && missing[ui] ? fb
                                    : run->bold ? r->hBoldFont : r->hFont,
                                run->bold, (LONG)x + (LONG)ru->col * r->charWidth, py);
            }

            /* Underline (SGR 4): a bar across the full cell width, in the
             * cell's resolved foreground (run_fg: after reverse video, and
             * the cursor's or selection's colour on those cells), so it reads
             * against whatever background the cell has and adjacent
             * underlined cells join. Drawn after the fallback overdraw,
             * whose opaque cell rectangles would cover it. */
            draw_underlines(hdc, r, row, run_start, run->end_col, x, py, run_fg, r->blink_hidden);
        }

        /* Overhang pass. The fallback font draws a symbol the primary font
         * lacks (U+26A0 and its kin) wider than a monospace cell; clipped to
         * its own cell it lost its right third (2026-12-12 report). When the
         * next cell is blank with the same background, the rest of the glyph
         * is drawn into that cell, after the runs so no fill covers it, and
         * only into that cell so the glyph's own cell is not drawn twice. */
        if (r->hFallbackFont) {
            int last = right_col - 1 < term->cols - 2 ? right_col - 1 : term->cols - 2;
            for (int ci = style_from; ci <= last; ci++) {
                /* A run that started earlier repaints clean cells after it:
                 * the blank's opaque fill then erased the overhang. */
                if (r->run_styles[ci].clean && r->run_styles[ci + 1].clean &&
                    !r->run_styles[ci + 1].painted) continue;
                if (!symbol_overhangs(r, hdc, row, term->cols, ci)) continue;
                HFONT fb = r->run_styles[ci].bold ? r->hBoldFallbackFont
                                                  : r->hFallbackFont;
                if (!fb) continue;
                WCHAR gbuf[8];
                INT gdx[8];
                const uint32_t *gmarks = NULL;
                int gn = 0;
                uint32_t gcp = cell_text_codepoint(row->cells[ci].codepoint);
                if (gcp > 0xFFFFu) {
                    gbuf[gn] = (WCHAR)(0xD800u + ((gcp - 0x10000u) >> 10));
                    gdx[gn++] = r->charWidth;
                    gbuf[gn] = (WCHAR)(0xDC00u + ((gcp - 0x10000u) & 0x3FFu));
                    gdx[gn++] = 0;
                } else {
                    gbuf[gn] = (WCHAR)gcp;
                    gdx[gn++] = r->charWidth;
                }
                int gnm = term_marks_get(row, ci, &gmarks);
                for (int mi = 0; mi < gnm && gn < 8; mi++) {
                    if (gmarks[mi] > 0xFFFFu) continue;
                    gbuf[gn] = (WCHAR)gmarks[mi];
                    gdx[gn++] = 0;
                }
                LONG gx = (LONG)x + (LONG)ci * r->charWidth;
                RECT nextRect = {gx + r->charWidth, py, gx + 2 * (LONG)r->charWidth,
                                 py + r->charHeight};
                SelectObject(hdc, fb);
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, (COLORREF)r->run_styles[ci].fg);
                ExtTextOutW(hdc, (int)gx, (int)py, ETO_CLIPPED, &nextRect,
                            gbuf, (UINT)gn, gdx);
                SetBkMode(hdc, OPAQUE);
            }
            SelectObject(hdc, cur_bold ? r->hBoldFont : r->hFont);
        }

        if (covered)
            row->dirty = false;
        else
            dispbuf_invalidate_row(&r->dispbuf, row_idx);
    }

    /* Restore normal font */
    SelectObject(hdc, oldFont);
    /* Only a paint that covered every row settles the offset: a partial
     * paint leaves the next one still forcing rows. */
    if (rows_covered == term->rows)
        r->last_paint_offset = term->scrollback_offset;

    /* What this paint left behind, and the events that describe it. The
     * rows still dirty are the ones a partial update region could not
     * finish (see the `covered` note above); a row that stays dirty paint
     * after paint is the 2026-10-14 symptom, so it is counted here and
     * RENDER_STUCK_DIRTY_PAINTS of them in a row raise render.stuck_dirty. */
    int rows_left_dirty = 0, first_dirty = -1;
    for (int ri = 0; ri < term->rows; ri++) {
        TermRow *vr = get_visible_row(term, ri);
        if (vr && vr->dirty) {
            if (first_dirty < 0) first_dirty = ri;
            rows_left_dirty++;
        }
    }
    r->stat_rows_painted = rows_painted;
    r->stat_rows_skipped = rows_skipped;

    int stuck_paints = 0;
    if (render_stuck_update(&r->stuck, r->log_sid, rows_left_dirty, &stuck_paints))
        DLOG(DLOG_RENDER, DLOG_WARN, r->log_sid, "render.stuck_dirty",
             "src=paint rows=%d paints=%d first_row=%d active=1", rows_left_dirty,
             stuck_paints, first_dirty);

    LARGE_INTEGER t_end, freq;
    QueryPerformanceCounter(&t_end);
    QueryPerformanceFrequency(&freq);
    long long us = (freq.QuadPart > 0)
        ? (long long)((t_end.QuadPart - t_start.QuadPart) * 1000000LL / freq.QuadPart) : 0LL;
    DLOG(DLOG_RENDER, DLOG_TRACE, r->log_sid, "render.draw",
         "rows=%d rows_in_rect=%d rows_covered=%d rows_painted=%d rows_left_dirty=%d "
         "char_h=%d char_w=%d cols=%d x=%d y=%d us=%lld",
         term->rows, rows_in_rect, rows_covered, rows_painted, rows_left_dirty,
         r->charHeight, r->charWidth, term->cols, x, y, us);
}

static void fill_solid(HDC hdc, int l, int t, int r, int b, COLORREF c)
{
    if (r <= l || b <= t) return;
    RECT rc = { l, t, r, b };
    HBRUSH br = CreateSolidBrush(c);
    if (!br) return;
    FillRect(hdc, &rc, br);
    DeleteObject(br);
}

void renderer_draw_origin_margin(HDC hdc, int x0, int w, int bar_w,
                                 const OriginBarSeg *segs, int n,
                                 COLORREF bg, COLORREF bar)
{
    if (!hdc || w <= 0 || (n > 0 && !segs)) return;
    if (bar_w > w) bar_w = w;
    if (bar_w < 0) bar_w = 0;
    for (int i = 0; i < n; i++) {
        if (segs[i].run >= 0 && bar_w > 0) {
            fill_solid(hdc, x0, segs[i].top, x0 + bar_w, segs[i].bottom, bar);
            fill_solid(hdc, x0 + bar_w, segs[i].top, x0 + w, segs[i].bottom, bg);
        } else {
            fill_solid(hdc, x0, segs[i].top, x0 + w, segs[i].bottom, bg);
        }
    }
}

void renderer_apply_theme(HWND hwnd, COLORREF bg_colorref)
{
    /* Convert COLORREF (0x00BBGGRR) to 0x00RRGGBB for theme_is_dark */
    unsigned int r = (unsigned int)( bg_colorref        & 0xFF);
    unsigned int g = (unsigned int)((bg_colorref >>  8) & 0xFF);
    unsigned int b = (unsigned int)((bg_colorref >> 16) & 0xFF);
    unsigned int bg_rgb = (r << 16) | (g << 8) | b;
    BOOL dark = theme_is_dark(bg_rgb) ? TRUE : FALSE;
    /* Silently a no-op on older Windows versions and if dwmapi.dll can't be
     * loaded at all -- that is fine (ns_dwm_set_dark_mode, dwm_util.h). */
    ns_dwm_set_dark_mode(hwnd, dark);
}

#endif