/* tests/test_term_runs.c -- the pure run builder, src/core/term_runs.c
 * (docs/superpowers/specs/2026-12-05-wide-characters-design.md 6.6.1). */

#include "test_framework.h"
#include "term.h"
#include "term_runs.h"
#include "term_wide.h"
#include <stdlib.h>
#include <string.h>

#define CW 10
#define MAXC 1300

static TermRow *row0(Terminal *t) { return t->lines[term_screen_to_phys(t, 0)]; }

static Terminal *mk(int cols, const char *utf8) {
    Terminal *t = term_init(2, cols, 10);
    term_process(t, utf8, strlen(utf8));
    return t;
}

static void styles_init(TermRunStyle *st, int n) {
    for (int i = 0; i < n; i++) {
        st[i].fg = 1; st[i].bg = 2; st[i].bold = false;
        st[i].hidden = false; st[i].clean = false;
    }
}

static TermRun g_run;
static TermRun *run(void) { return &g_run; }

int test_runs_ascii_one_wchar_per_cell(void) {
    TEST_BEGIN();
    Terminal *t = mk(6, "ab");
    TermRunStyle st[MAXC]; styles_init(st, 6);
    TermRun *o = run();
    ASSERT_TRUE(term_run_next(row0(t), 6, 0, 6, CW, st, o));
    ASSERT_EQ(o->start_col, 0);
    ASSERT_EQ(o->end_col, 6);
    ASSERT_EQ(o->n, 6);
    ASSERT_EQ(o->text[0], 'a');
    ASSERT_EQ(o->text[1], 'b');
    ASSERT_EQ(o->text[2], ' ');
    ASSERT_EQ(o->dx[0], 10);
    ASSERT_EQ(o->dx[2], 10);
    term_free(t);
    TEST_END();
}

int test_runs_pair_one_wchar(void) {
    TEST_BEGIN();
    Terminal *t = mk(4, "\xE4\xB8\xAD" "a");
    TermRunStyle st[MAXC]; styles_init(st, 4);
    TermRun *o = run();
    ASSERT_TRUE(term_run_next(row0(t), 4, 0, 4, CW, st, o));
    ASSERT_EQ(o->text[0], 0x4E2D);
    ASSERT_EQ(o->dx[0], 20);
    ASSERT_EQ(o->text[1], 'a');
    ASSERT_EQ(o->dx[1], 10);
    ASSERT_EQ(o->n_units, 3);       /* pair, a, one blank */
    ASSERT_EQ(o->units[0].cells, 2);
    ASSERT_EQ(o->units[0].wstart, 0);
    ASSERT_EQ(o->units[0].wcount, 1);
    ASSERT_EQ(o->units[1].col, 2);
    ASSERT_EQ(o->units[1].wstart, 1);
    ASSERT_EQ(o->units[1].wcount, 1);
    term_free(t);
    TEST_END();
}

int test_runs_surrogate_emoji(void) {
    TEST_BEGIN();
    Terminal *t = mk(4, "\xF0\x9F\x98\x80");
    TermRunStyle st[MAXC]; styles_init(st, 4);
    TermRun *o = run();
    ASSERT_TRUE(term_run_next(row0(t), 4, 0, 4, CW, st, o));
    ASSERT_EQ(o->text[0], 0xD83D);
    ASSERT_EQ(o->text[1], 0xDE00);
    ASSERT_EQ(o->dx[0], 20);
    ASSERT_EQ(o->dx[1], 0);
    ASSERT_EQ(o->units[0].wcount, 2);
    term_free(t);
    TEST_END();
}

int test_runs_marks_zero_dx(void) {
    TEST_BEGIN();
    Terminal *t = mk(4, "e\xCC\x81");
    TermRunStyle st[MAXC]; styles_init(st, 4);
    TermRun *o = run();
    ASSERT_TRUE(term_run_next(row0(t), 4, 0, 4, CW, st, o));
    ASSERT_EQ(o->text[0], 'e');
    ASSERT_EQ(o->text[1], 0x0301);
    ASSERT_EQ(o->dx[0], 10);
    ASSERT_EQ(o->dx[1], 0);
    ASSERT_EQ(o->units[0].wcount, 2);
    ASSERT_EQ(o->units[1].wstart, 2);
    term_free(t);
    TEST_END();
}

int test_runs_start_on_continuation_backs_up(void) {
    TEST_BEGIN();
    Terminal *t = mk(4, "\xE4\xB8\xAD" "a");
    TermRunStyle st[MAXC]; styles_init(st, 4);
    TermRun *o = run();
    ASSERT_TRUE(term_run_next(row0(t), 4, 1, 4, CW, st, o));
    ASSERT_EQ(o->start_col, 0);
    ASSERT_EQ(o->units[0].col, 0);
    ASSERT_EQ(o->units[0].cells, 2);
    ASSERT_EQ(o->units[1].col, 2);
    ASSERT_EQ(o->units[1].cells, 1);
    ASSERT_EQ(o->units[1].wstart, 1);
    ASSERT_EQ(o->units[1].wcount, 1);
    term_free(t);
    TEST_END();
}

int test_runs_style_break_between_units(void) {
    TEST_BEGIN();
    Terminal *t = mk(3, "\xE4\xB8\xAD" "a");
    TermRunStyle st[MAXC]; styles_init(st, 3);
    TermRun *o = run();
    st[1].fg = 99;   /* the continuation only: the lead's style rules */
    ASSERT_TRUE(term_run_next(row0(t), 3, 0, 3, CW, st, o));
    ASSERT_EQ(o->end_col, 3);
    ASSERT_EQ(o->fg, 1u);
    styles_init(st, 3);
    st[2].fg = 99;
    ASSERT_TRUE(term_run_next(row0(t), 3, 0, 3, CW, st, o));
    ASSERT_EQ(o->end_col, 2);
    ASSERT_EQ(o->n, 1);
    ASSERT_TRUE(term_run_next(row0(t), 3, 2, 3, CW, st, o));
    ASSERT_EQ(o->start_col, 2);
    ASSERT_EQ(o->fg, 99u);
    term_free(t);
    TEST_END();
}

int test_runs_buffer_full_never_splits(void) {
    TEST_BEGIN();
    int cols = 1200;
    Terminal *t = term_init(2, cols, 10);
    for (int i = 0; i < 600; i++) term_process(t, "\xF0\x9F\x98\x80", 4);
    TermRunStyle *st = (TermRunStyle *)malloc(sizeof(TermRunStyle) * (size_t)cols);
    styles_init(st, cols);
    TermRun *o = run();
    int col = 0, runs = 0;
    while (col < cols && term_run_next(row0(t), cols, col, cols, CW, st, o)) {
        ASSERT_TRUE(o->n <= TERM_RUN_MAX);
        ASSERT_EQ(o->start_col, col);
        ASSERT_EQ((o->end_col - o->start_col) % 2, 0);
        ASSERT_EQ(o->n, (o->end_col - o->start_col));   /* 2 WCHARs per 2 cols */
        col = o->end_col;
        runs++;
        if (_tf_local_fail) break;
    }
    ASSERT_EQ(col, cols);
    ASSERT_TRUE(runs >= 2);
    free(st);
    term_free(t);
    TEST_END();
}

int test_runs_buffer_full_large_units(void) {
    TEST_BEGIN();
    int cols = 1200;
    Terminal *t = term_init(2, cols, 10);
    for (int i = 0; i < cols; i++) {
        term_process(t, "e", 1);
        for (int m = 0; m < 16; m++) term_process(t, "\xCC\x81", 2);
    }
    TermRunStyle *st = (TermRunStyle *)malloc(sizeof(TermRunStyle) * (size_t)cols);
    styles_init(st, cols);
    TermRun *o = run();
    int col = 0, runs = 0;
    while (col < cols && term_run_next(row0(t), cols, col, cols, CW, st, o)) {
        ASSERT_TRUE(o->n <= TERM_RUN_MAX);
        ASSERT_EQ(o->start_col, col);
        ASSERT_EQ(o->n, 17 * (o->end_col - o->start_col));
        ASSERT_TRUE(o->end_col > o->start_col);
        col = o->end_col;
        runs++;
        if (_tf_local_fail) break;
    }
    ASSERT_EQ(col, cols);
    ASSERT_TRUE(runs >= 20);
    free(st);
    term_free(t);
    TEST_END();
}

int test_runs_pair_clean_only_if_both(void) {
    TEST_BEGIN();
    Terminal *t = mk(4, "\xE4\xB8\xAD" "ab");
    TermRunStyle st[MAXC]; styles_init(st, 4);
    TermRun *o = run();
    st[0].clean = true;            /* lead clean, continuation dirty */
    ASSERT_TRUE(term_run_next(row0(t), 4, 0, 4, CW, st, o));
    ASSERT_EQ(o->start_col, 0);
    st[1].clean = true;            /* both clean: skipped */
    ASSERT_TRUE(term_run_next(row0(t), 4, 0, 4, CW, st, o));
    ASSERT_EQ(o->start_col, 2);
    term_free(t);
    TEST_END();
}

int test_runs_marks_never_clean(void) {
    TEST_BEGIN();
    Terminal *t = mk(3, "e\xCC\x81");
    TermRunStyle st[MAXC]; styles_init(st, 3);
    for (int i = 0; i < 3; i++) st[i].clean = true;
    st[1].clean = false;
    TermRun *o = run();
    ASSERT_TRUE(term_run_next(row0(t), 3, 0, 3, CW, st, o));
    ASSERT_EQ(o->start_col, 0);    /* 'e' has a mark: not skipped */
    ASSERT_EQ(o->n, 4);            /* e, mark, two blanks */
    term_free(t);
    TEST_END();
}

int test_runs_hidden_unit_blank(void) {
    TEST_BEGIN();
    Terminal *t = mk(4, "\xE4\xB8\xAD");
    TermRun *o = run();
    TermRunStyle st[MAXC]; styles_init(st, 4);
    ASSERT_EQ(term_marks_attach(row0(t), 4, 0, 0x301), 0);
    st[0].hidden = true;
    ASSERT_TRUE(term_run_next(row0(t), 4, 0, 4, CW, st, o));
    ASSERT_EQ(o->text[0], ' ');
    ASSERT_EQ(o->dx[0], 20);
    ASSERT_EQ(o->units[0].wcount, 1);
    ASSERT_EQ(o->text[1], ' ');      /* the next blank cell, not the mark */
    ASSERT_EQ(o->dx[1], 10);
    term_free(t);
    TEST_END();
}

int test_runs_none_left(void) {
    TEST_BEGIN();
    Terminal *t = mk(4, "\xE4\xB8\xAD" "a");
    TermRunStyle st[MAXC]; styles_init(st, 4);
    for (int i = 0; i < 4; i++) st[i].clean = true;
    TermRun *o = run();
    ASSERT_FALSE(term_run_next(row0(t), 4, 0, 4, CW, st, o));
    st[3].clean = false;
    ASSERT_FALSE(term_run_next(row0(t), 4, 0, 3, CW, st, o));   /* right_col bounds the start */
    ASSERT_TRUE(term_run_next(row0(t), 4, 0, 4, CW, st, o));
    ASSERT_EQ(o->start_col, 3);
    term_free(t);
    TEST_END();
}

/* A one-cell symbol the primary font lacks is drawn by the fallback font and
 * may be wider than its cell; it may spill into the next cell only when that
 * cell is blank, has the same background and is not itself a glyph. The
 * bytes are the maintainer's 2026-12-12 log: U+26A0, then CSI 3 G. */
int test_runs_overhang_after_symbol_blank_next(void) {
    TEST_BEGIN();
    Terminal *t = mk(6, "\xE2\x9A\xA0\x1b[3GA");
    TermRunStyle st[MAXC]; styles_init(st, 6);
    ASSERT_EQ(row0(t)->cells[0].codepoint, 0x26A0u);
    ASSERT_TRUE(term_glyph_may_overhang(row0(t), 6, 0, st));
    term_free(t);
    t = mk(6, "\xE2\x9A\xA0 A");          /* a written space is blank too */
    ASSERT_TRUE(term_glyph_may_overhang(row0(t), 6, 0, st));
    term_free(t);
    TEST_END();
}

int test_runs_overhang_refused(void) {
    TEST_BEGIN();
    TermRunStyle st[MAXC]; styles_init(st, 6);
    Terminal *t = mk(6, "\xE2\x9A\xA0" "A");       /* next cell holds text */
    ASSERT_FALSE(term_glyph_may_overhang(row0(t), 6, 0, st));
    term_free(t);
    t = mk(6, "a ");                               /* ASCII never overhangs */
    ASSERT_FALSE(term_glyph_may_overhang(row0(t), 6, 0, st));
    term_free(t);
    t = mk(6, "\xE2\x9A\xA0");
    st[1].bg = 3;                                  /* a different background */
    ASSERT_FALSE(term_glyph_may_overhang(row0(t), 6, 0, st));
    st[1].bg = 2;
    st[0].hidden = true;                           /* blink-off phase */
    ASSERT_FALSE(term_glyph_may_overhang(row0(t), 6, 0, st));
    st[0].hidden = false;
    ASSERT_TRUE(term_glyph_may_overhang(row0(t), 6, 0, st));
    ASSERT_FALSE(term_glyph_may_overhang(row0(t), 6, 5, st));  /* blank, not a glyph */
    ASSERT_FALSE(term_glyph_may_overhang(row0(t), 6, -1, st));
    ASSERT_FALSE(term_glyph_may_overhang(NULL, 6, 0, st));
    term_free(t);
    t = mk(6, "\xE4\xB8\xAD");                     /* a pair has its own two cells */
    ASSERT_FALSE(term_glyph_may_overhang(row0(t), 6, 0, st));
    term_free(t);
    t = mk(2, "\xE2\x9A\xA0");                     /* last column: nowhere to go */
    t->cursor.col = 1;
    term_process(t, "\xE2\x9A\xA0", 3);
    ASSERT_FALSE(term_glyph_may_overhang(row0(t), 2, 1, st));
    term_free(t);
    TEST_END();
}

/* A C1 control is stored in the cell but drawn as a blank (cell_text_codepoint),
 * so it is not a symbol to overhang; a combining mark on the next cell or a
 * wide pair's continuation as the next cell is not a blank neighbour. */
int test_runs_overhang_refused_c1_mark_cont(void) {
    TEST_BEGIN();
    TermRunStyle st[MAXC]; styles_init(st, 6);
    Terminal *t = mk(6, "\xC2\x85 ");
    ASSERT_EQ(row0(t)->cells[0].codepoint, 0x85u);
    ASSERT_FALSE(term_glyph_may_overhang(row0(t), 6, 0, st));
    term_free(t);
    t = mk(6, "\xE2\x9A\xA0 \xCC\x81");          /* a mark on the blank next cell */
    ASSERT_TRUE(term_marks_get(row0(t), 1, NULL) > 0);
    ASSERT_FALSE(term_glyph_may_overhang(row0(t), 6, 0, st));
    term_free(t);
    t = mk(6, "\xE2\x9A\xA0");
    ASSERT_TRUE(term_glyph_may_overhang(row0(t), 6, 0, st));
    row0(t)->cells[1].codepoint = TERM_CELL_CONT;  /* not a blank cell */
    ASSERT_FALSE(term_glyph_may_overhang(row0(t), 6, 0, st));
    term_free(t);
    t = mk(6, "\xE2\x9A\xA0\x1b[3G\xC2\x85");   /* a C1 next cell draws blank */
    ASSERT_TRUE(term_glyph_may_overhang(row0(t), 6, 0, st));
    term_free(t);
    TEST_END();
}

/* Conjoining jamo reach the terminal as a wide consonant with marks. The run
 * draws the syllable they spell; the cell keeps the jamo, so a copy gives
 * back what the host sent. */
int test_runs_jamo_drawn_as_syllable(void) {
    TEST_BEGIN();
    Terminal *t = mk(6, "\xE1\x84\x92\xE1\x85\xA1\xE1\x86\xAB" "|");   /* 1112 1161 11AB */
    TermRunStyle st[MAXC]; styles_init(st, 6);
    TermRun *o = run();
    ASSERT_TRUE(term_run_next(row0(t), 6, 0, 6, CW, st, o));
    ASSERT_EQ(o->text[0], 0xD55C);
    ASSERT_EQ(o->dx[0], 20);
    ASSERT_EQ(o->units[0].wcount, 1);
    ASSERT_EQ(o->text[1], '|');
    ASSERT_EQ(row0(t)->cells[0].codepoint, 0x1112u);
    ASSERT_EQ(term_marks_get(row0(t), 0, NULL), 2);
    term_free(t);
    t = mk(6, "\xE1\x84\x80\xE1\x85\xA1\xCC\x81");      /* a mark after the syllable */
    ASSERT_TRUE(term_run_next(row0(t), 6, 0, 6, CW, st, o));
    ASSERT_EQ(o->text[0], 0xAC00);
    ASSERT_EQ(o->units[0].wcount, 1);
    term_free(t);
    t = mk(6, "\xE1\x84\x80\xE1\x86\xA8");              /* no vowel: drawn as sent */
    ASSERT_TRUE(term_run_next(row0(t), 6, 0, 6, CW, st, o));
    ASSERT_EQ(o->text[0], 0x1100);
    ASSERT_EQ(o->text[1], 0x11A8);
    ASSERT_EQ(o->units[0].wcount, 2);
    term_free(t);
    TEST_END();
}

/* A pair's text holds its base alone: the renderer draws the marks over the
 * whole character. What has no ink stays in the text. */
int test_runs_pair_marks_left_to_the_renderer(void) {
    TEST_BEGIN();
    Terminal *t = mk(6, "\xE4\xB8\xAD\xCC\x81" "|");    /* 4E2D 0301 | */
    TermRunStyle st[MAXC]; styles_init(st, 6);
    TermRun *o = run();
    ASSERT_TRUE(term_run_next(row0(t), 6, 0, 6, CW, st, o));
    ASSERT_EQ(o->text[0], 0x4E2D);
    ASSERT_EQ(o->dx[0], 20);
    ASSERT_EQ(o->units[0].wcount, 1);
    ASSERT_EQ(o->text[1], '|');
    term_free(t);
    t = mk(6, "\xE2\x9C\x85\xEF\xB8\x8F");              /* 2705 FE0F */
    ASSERT_TRUE(term_run_next(row0(t), 6, 0, 6, CW, st, o));
    ASSERT_EQ(o->text[0], 0x2705);
    ASSERT_EQ(o->text[1], 0xFE0F);
    ASSERT_EQ(o->units[0].wcount, 2);
    term_free(t);
    TEST_END();
}

int test_runs_mark_placed_and_origin(void) {
    TEST_BEGIN();
    ASSERT_TRUE(term_mark_placed(0x0301u));
    ASSERT_TRUE(term_mark_placed(0x3099u));
    ASSERT_TRUE(term_mark_placed(0x20DDu));
    ASSERT_FALSE(term_mark_placed(0x200Du));
    ASSERT_FALSE(term_mark_placed(0xFE0Fu));
    ASSERT_FALSE(term_mark_placed(0x1161u));
    ASSERT_FALSE(term_mark_placed(0xE0100u));
    ASSERT_FALSE(term_mark_placed('a'));
    /* cells of 14 pixels, a 24 pixel ideograph */
    ASSERT_EQ(term_mark_origin(0x0301u, true, 24, 0, 14), 5);     /* its cell centred on it */
    ASSERT_EQ(term_mark_origin(0x0338u, false, 24, 0, 14), 12);   /* drawn round its origin */
    ASSERT_EQ(term_mark_origin(0x0E34u, false, 24, 14, 14), 5);   /* its advance centred */
    ASSERT_EQ(term_mark_origin(0x3099u, false, 24, 0, 14), 0);    /* drawn for a full character */
    ASSERT_EQ(term_mark_origin(0x0301u, true, 0, 0, 14), 7);      /* unknown base: the pair */
    ASSERT_EQ(term_mark_origin(0x0301u, true, 40, 0, 14), 7);     /* never past the pair */
    TEST_END();
}
