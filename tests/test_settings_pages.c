#include "test_framework.h"
#include "settings_pages.h"
#include "voice_config.h"
#include "ns_scale.h"
#include "ns_type.h"
#include <stdio.h>
#include <string.h>

/* The Settings pages' row tables (src/core/settings_pages.c): every page, in
 * every state the dialog can put it in, at every DPI it runs at. */

static const int k_dpis[] = { 96, 120, 144, 192 };
#define NDPI 4

#define CAP SETTINGS_PAGE_ROWS_MAX
#define BEHAVIOUR_H_96 996

/* A row's height in its page: a section straight after the title has SP_XL
 * above it, where any other has SP_MD (settings_page_row_top agrees). */
static int row_h(const SettingsMetrics *m, const SettingsPageRow *rows, int i)
{
    int h = settings_kind_height(m, rows[i].kind, rows[i].lines);
    if (rows[i].kind == SROW_SECTION && i > 0 && rows[i - 1].kind == SROW_TITLE)
        h += ns_scale(SP_XL, m->dpi) - ns_scale(SP_MD, m->dpi);
    return h;
}

/* The widest content a page can have to fit: the window's minimum width, the
 * page host inset by 1, and the page scrollbar's 14 px off. */
static int usable_at_min(const SettingsMetrics *m)
{
    SettingsRect nav, content, buttons;
    settings_layout_regions(m->min_w, m->min_h, m, &nav, &content, &buttons);
    return content.w - 1 - 14;
}

/* The states worth building a page in: for a page with few conditions every
 * subset; for the Voice page (more than a dozen) none, all, each one alone and
 * each pair. `out` gets up to `cap` masks, the count is returned. */
static int states_of(int page, unsigned *out, int cap)
{
    unsigned all = settings_page_conds(page);
    unsigned bits[32];
    int nb = 0;
    for (int b = 0; b < 32; b++)
        if (all & (1u << b)) bits[nb++] = 1u << b;
    int n = 0;
    if (nb <= 10) {
        for (unsigned s = 0; s < (1u << nb) && n < cap; s++) {
            unsigned mask = 0;
            for (int b = 0; b < nb; b++)
                if (s & (1u << b)) mask |= bits[b];
            out[n++] = mask;
        }
        return n;
    }
    out[n++] = 0u;
    out[n++] = all;
    for (int a = 0; a < nb && n < cap; a++) {
        out[n++] = bits[a];
        for (int b = a + 1; b < nb && n < cap; b++) out[n++] = bits[a] | bits[b];
    }
    return n;
}

#define MAX_STATES 600

/* The page's group name above it in the nav list. */
static const char *nav_group_of(int page)
{
    int idx = settings_nav_index_of_page(page);
    for (int i = idx; i >= 0; i--) {
        const SettingsNavEntry *e = settings_nav_at(i);
        if (e && e->is_header) return e->label;
    }
    return NULL;
}

int test_sp_every_page_has_a_table_that_starts_with_its_title(void) {
    TEST_BEGIN();
    for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
        int n = 0;
        const SettingsRowDef *defs = settings_page_defs(p, &n);
        ASSERT_NOT_NULL(defs);
        ASSERT_TRUE(n >= 3);
        ASSERT_EQ(defs[0].kind, SROW_TITLE);
        ASSERT_EQ(defs[0].id, SRID_TITLE_BASE + p);
        ASSERT_EQ(defs[1].kind, SROW_SECTION);     /* grouped from the first row */
    }
    ASSERT_NULL(settings_page_defs(SETTINGS_PAGE_NONE, NULL));
    ASSERT_NULL(settings_page_defs(SETTINGS_PAGE_COUNT, NULL));
    ASSERT_NULL(settings_page_find(SETTINGS_PAGE_VOICE, 99999));
    TEST_END();
}

int test_sp_no_section_repeats_its_page_title(void) {
    TEST_BEGIN();
    for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
        int n = 0;
        const SettingsRowDef *defs = settings_page_defs(p, &n);
        ASSERT_NOT_NULL(defs);
        for (int i = 0; i < n; i++)
            if (defs[i].kind == SROW_SECTION)
                ASSERT_TRUE(strcmp(defs[i].text, settings_page_title(p)) != 0);
    }
    TEST_END();
}

int test_sp_title_and_subtitle_follow_the_nav(void) {
    TEST_BEGIN();
    for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
        const SettingsNavEntry *e = settings_nav_at(settings_nav_index_of_page(p));
        ASSERT_NOT_NULL(e);
        ASSERT_STR_EQ(settings_page_title(p), e->label);
        ASSERT_NOT_NULL(nav_group_of(p));
        ASSERT_STR_EQ(settings_page_subtitle(p), nav_group_of(p));
    }
    ASSERT_STR_EQ(settings_page_title(SETTINGS_PAGE_AI_BEHAVIOUR), "Behaviour");
    ASSERT_STR_EQ(settings_page_subtitle(SETTINGS_PAGE_AI_BEHAVIOUR), "AI assistant");
    ASSERT_STR_EQ(settings_page_title(SETTINGS_PAGE_AI_WEB), "Web access");
    ASSERT_NULL(settings_page_subtitle(SETTINGS_PAGE_NONE));
    ASSERT_NULL(settings_page_subtitle(SETTINGS_PAGE_COUNT));
    TEST_END();
}

int test_sp_ids_are_unique_and_setting_rows_are_their_help_ids(void) {
    TEST_BEGIN();
    for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
        int n = 0;
        const SettingsRowDef *defs = settings_page_defs(p, &n);
        for (int i = 0; i < n; i++) {
            for (int j = i + 1; j < n; j++) ASSERT_TRUE(defs[i].id != defs[j].id);
            const SettingsRowDef *d = &defs[i];
            if (d->kind == SROW_FIELD || d->kind == SROW_CHECK) {
                if (d->help != SH_NONE) {
                    ASSERT_EQ(d->id, d->help);
                    ASSERT_TRUE(d->help >= 0 && d->help < (int)SH_COUNT);
                    ASSERT_EQ(settings_help_get(d->help)->page, p);   /* the row is on its setting's page */
                } else {
                    ASSERT_TRUE(d->id >= (int)SRID_FIRST);
                }
            }
            if (d->kind == SROW_HINT) ASSERT_EQ(d->id, SRID_HINT_BASE + d->help);
            if (d->kind == SROW_SECTION) {
                ASSERT_NOT_NULL(d->text);
                ASSERT_TRUE(d->text[0] != '\0');
                ASSERT_TRUE(strchr(d->text, '&') == NULL);
            }
            ASSERT_TRUE(settings_page_find(p, d->id) == d);
        }
    }
    TEST_END();
}

/* A setting that has a short help has its hint right under it; one that has
 * none has no hint; and no HINT stands anywhere else. */
int test_sp_hint_rows_follow_exactly_the_settings_with_short_help(void) {
    TEST_BEGIN();
    for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
        int n = 0;
        const SettingsRowDef *defs = settings_page_defs(p, &n);
        for (int i = 0; i < n; i++) {
            const SettingsRowDef *d = &defs[i];
            int has_next_hint = i + 1 < n && defs[i + 1].kind == SROW_HINT;
            if ((d->kind == SROW_FIELD || d->kind == SROW_CHECK) && d->help != SH_NONE) {
                int short_text = settings_help_short(d->help)[0] != '\0';
                ASSERT_EQ(has_next_hint, short_text);
                if (has_next_hint) ASSERT_EQ(defs[i + 1].help, d->help);
            } else if (d->kind != SROW_HINT) {
                ASSERT_FALSE(has_next_hint);
            }
            if (d->kind == SROW_HINT) {
                ASSERT_TRUE(i > 0);
                ASSERT_TRUE(defs[i - 1].help == d->help);
                ASSERT_TRUE(settings_help_short(d->help)[0] != '\0');
                ASSERT_EQ(d->need, 0u);          /* a hint is shown with its owner */
                ASSERT_EQ(d->hide, 0u);
                ASSERT_EQ(d->lines, 0);          /* sized from the text */
            }
        }
    }
    TEST_END();
}

/* One hint per setting: a note beside a hint is one that comes and goes with
 * the state (the URL warning, the voice notes), never a standing second
 * caption; and a setting that keeps a NOTE for good has no short help. */
int test_sp_no_setting_has_a_hint_and_a_standing_note(void) {
    TEST_BEGIN();
    for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
        int n = 0;
        const SettingsRowDef *defs = settings_page_defs(p, &n);
        for (int i = 0; i < n; i++) {
            if (defs[i].kind != SROW_NOTE) continue;
            int o = i - 1;
            while (o >= 0 && (defs[o].kind == SROW_HINT || defs[o].kind == SROW_NOTE)) o--;
            ASSERT_TRUE(o >= 0);
            int owner_has_hint = o + 1 < n && defs[o + 1].kind == SROW_HINT;
            if (owner_has_hint) ASSERT_TRUE((defs[i].need | defs[i].hide) != 0u);
            if ((defs[i].need | defs[i].hide) == 0u && defs[o].help != SH_NONE)
                ASSERT_EQ(settings_help_short(defs[o].help)[0], '\0');
            ASSERT_TRUE(defs[i].lines >= 1 && defs[i].lines <= 4);
        }
    }
    /* the per-id table of the plan */
    static const int keeps_note[] = { SH_AUTOCONNECT, SH_DBG_CONTENT };
    for (size_t k = 0; k < sizeof(keeps_note) / sizeof(keeps_note[0]); k++)
        ASSERT_EQ(settings_help_short(keeps_note[k])[0], '\0');
    static const int replaced[] = { SH_SSH_IDLE, SH_AI_CONTEXT_LINES, SH_AI_TOOL_TIMEOUT,
                                    SH_AI_TOOL_ROUNDS, SH_DBG_ENABLE };
    for (size_t k = 0; k < sizeof(replaced) / sizeof(replaced[0]); k++)
        ASSERT_TRUE(settings_help_short(replaced[k])[0] != '\0');
    TEST_END();
}

int test_sp_warning_notes_are_flagged(void) {
    TEST_BEGIN();
    static const struct { int page, id; } warn[] = {
        { SETTINGS_PAGE_STARTUP, SRID_N_AUTOCONNECT_WARN },
        { SETTINGS_PAGE_AI_PROVIDER, SRID_N_AI_URL_WARN },
        { SETTINGS_PAGE_VOICE, SRID_N_VOICE_URL_WARN },
        { SETTINGS_PAGE_VOICE, SRID_N_VOICE_NO_UK },
        { SETTINGS_PAGE_VOICE, SRID_N_VOICE_TTS_WARN },
        { SETTINGS_PAGE_VOICE, SRID_N_VOICE_BASE_WARN },
        { SETTINGS_PAGE_VOICE, SRID_N_VOICE_GOES_WARN },
        { SETTINGS_PAGE_VOICE, SRID_N_VOICE_KEY_MISSING },
        { SETTINGS_PAGE_DEBUG, SRID_N_DBG_CONTENT },
    };
    for (size_t i = 0; i < sizeof(warn) / sizeof(warn[0]); i++) {
        const SettingsRowDef *d = settings_page_find(warn[i].page, warn[i].id);
        ASSERT_NOT_NULL(d);
        ASSERT_EQ(d->kind, SROW_NOTE);
        ASSERT_TRUE((d->flags & SROW_F_WARN) != 0u);
    }
    const SettingsRowDef *dim = settings_page_find(SETTINGS_PAGE_VOICE, SRID_N_VOICE_DUCK);
    ASSERT_NOT_NULL(dim);
    ASSERT_EQ(dim->flags & SROW_F_WARN, 0u);
    TEST_END();
}

int test_sp_sections_are_one_to_four_per_page(void) {
    TEST_BEGIN();
    for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
        int n = 0;
        const SettingsRowDef *defs = settings_page_defs(p, &n);
        int sections = 0;
        for (int i = 0; i < n; i++)
            if (defs[i].kind == SROW_SECTION) sections++;
        ASSERT_TRUE(sections >= 1 && sections <= 4);
    }
    /* Behaviour is Context, Display, Permissions, Limits, as in the mockup */
    int n = 0;
    const SettingsRowDef *defs = settings_page_defs(SETTINGS_PAGE_AI_BEHAVIOUR, &n);
    static const char *const names[] = { "Context", "Display", "Permissions", "Limits" };
    int k = 0;
    for (int i = 0; i < n; i++)
        if (defs[i].kind == SROW_SECTION) ASSERT_STR_EQ(defs[i].text, names[k++]);
    ASSERT_EQ(k, 4);
    TEST_END();
}

/* A row is shown when its conditions hold; a hint follows its owner. */
int test_sp_conditions_decide_the_rows(void) {
    TEST_BEGIN();
    SettingsPageRow rows[CAP];
    const SettingsRowDef *defs[CAP];
    int n;
    /* Startup: the warning shows only while Auto-connect is ticked */
    n = settings_page_build(SETTINGS_PAGE_STARTUP, 0u, rows, defs, CAP);
    int base = n;
    for (int i = 0; i < n; i++) ASSERT_TRUE(defs[i]->id != SRID_N_AUTOCONNECT_WARN);
    n = settings_page_build(SETTINGS_PAGE_STARTUP, SPC_AUTO_TICKED, rows, defs, CAP);
    ASSERT_EQ(n, base + 1);
    int at = -1;
    for (int i = 0; i < n; i++) if (defs[i]->id == SRID_N_AUTOCONNECT_WARN) at = i;
    ASSERT_TRUE(at > 0);
    ASSERT_EQ(defs[at - 1]->id, SH_AUTOCONNECT);          /* under its tickbox */
    ASSERT_TRUE((rows[at].flags & SROW_F_WARN) != 0u);

    /* Provider: Base URL (and its hint) only for Custom */
    n = settings_page_build(SETTINGS_PAGE_AI_PROVIDER, 0u, rows, defs, CAP);
    base = n;
    for (int i = 0; i < n; i++) {
        ASSERT_TRUE(defs[i]->id != SH_AI_BASE_URL);
        ASSERT_TRUE(defs[i]->id != SRID_HINT_BASE + SH_AI_BASE_URL);
    }
    n = settings_page_build(SETTINGS_PAGE_AI_PROVIDER, SPC_AI_CUSTOM, rows, defs, CAP);
    ASSERT_EQ(n, base + 2);
    n = settings_page_build(SETTINGS_PAGE_AI_PROVIDER, SPC_AI_CUSTOM | SPC_AI_CLEAR, rows, defs, CAP);
    ASSERT_EQ(n, base + 3);
    ASSERT_EQ(defs[0]->kind, SROW_TITLE);

    /* Voice: Advanced is only there with its tickbox, and the live text model
     * only for a provider that has one */
    n = settings_page_build(SETTINGS_PAGE_VOICE, 0u, rows, defs, CAP);
    for (int i = 0; i < n; i++) {
        ASSERT_TRUE(defs[i]->id != SRID_SECT_ADVANCED);
        ASSERT_TRUE(defs[i]->id != SH_VOICE_STT_MODEL);
        ASSERT_TRUE(defs[i]->id != SH_VOICE_TTS_PROVIDER);
    }
    for (int live = 0; live < 2; live++) {
        n = settings_page_build(SETTINGS_PAGE_VOICE,
                                SPC_V_ADVANCED | (live ? SPC_V_LIVE : 0u), rows, defs, CAP);
        int row = 0, sect = 0;
        for (int i = 0; i < n; i++) {
            if (defs[i]->id == SH_VOICE_STT_LIVE_MODEL) row++;
            if (defs[i]->id == SRID_SECT_ADVANCED) sect++;
        }
        ASSERT_EQ(row, live);
        ASSERT_EQ(sect, 1);
    }
    TEST_END();
}

/* Debugging: unticked, the page is the tickbox, its hint and the current file. */
int test_sp_debug_unticked_is_the_tickbox_its_hint_and_the_current_file(void) {
    TEST_BEGIN();
    SettingsPageRow rows[CAP];
    const SettingsRowDef *defs[CAP];
    int n = settings_page_build(SETTINGS_PAGE_DEBUG, 0u, rows, defs, CAP);
    ASSERT_EQ(n, 6);
    ASSERT_EQ(defs[0]->kind, SROW_TITLE);
    ASSERT_EQ(defs[1]->kind, SROW_SECTION);
    ASSERT_EQ(defs[2]->id, SH_DBG_ENABLE);
    ASSERT_EQ(defs[3]->id, SRID_HINT_BASE + SH_DBG_ENABLE);
    ASSERT_EQ(defs[4]->kind, SROW_SECTION);
    ASSERT_EQ(defs[5]->id, SH_DBG_CURRENT);
    /* ticked: every setting appears, with its hint, and the folder note */
    int m = settings_page_build(SETTINGS_PAGE_DEBUG, SPC_DBG_ON, rows, defs, CAP);
    int nd = 0;
    settings_page_defs(SETTINGS_PAGE_DEBUG, &nd);
    ASSERT_EQ(m, nd);
    int fields = 0;
    for (int i = 0; i < m; i++)
        if (defs[i]->kind == SROW_FIELD || defs[i]->kind == SROW_CHECK) fields++;
    ASSERT_EQ(fields, 1 + 6 + 3 + 3 + 1);   /* enable, levels, marks, files, current */
    ASSERT_EQ(defs[m - 1]->id, SRID_N_DBG_FOLDER);
    /* the content warning sits under its tickbox, in the warning colour, with no hint */
    int at = -1;
    for (int i = 0; i < m; i++) if (defs[i]->id == SRID_N_DBG_CONTENT) at = i;
    ASSERT_TRUE(at > 0);
    ASSERT_EQ(defs[at - 1]->id, SH_DBG_CONTENT);
    ASSERT_EQ(rows[at].kind, SROW_NOTE);
    ASSERT_EQ(rows[at].lines, 2);
    ASSERT_TRUE((rows[at].flags & SROW_F_WARN) != 0u);
    for (int i = 0; i < m; i++) ASSERT_TRUE(defs[i]->id != SRID_HINT_BASE + SH_DBG_CONTENT);
    TEST_END();
}

int test_sp_hint_lines_follow_the_text(void) {
    TEST_BEGIN();
    ASSERT_EQ(settings_hint_lines(SH_COLOUR_SCHEME), 2);   /* 61 characters */
    ASSERT_EQ(settings_hint_lines(SH_SSH_IDLE), 2);
    ASSERT_EQ(settings_hint_lines(SH_DBG_SCREENSHOT), 2);
    for (int id = 0; id < (int)SH_COUNT; id++) {
        size_t len = strlen(settings_help_short(id));
        if (len == 0) continue;
        int lines = settings_hint_lines(id);
        ASSERT_TRUE(lines == 1 || lines == 2);
        ASSERT_EQ(lines, len <= (size_t)SETTINGS_HINT_LINE_CHARS ? 1 : 2);
    }
    SettingsPageRow rows[CAP];
    const SettingsRowDef *defs[CAP];
    int n = settings_page_build(SETTINGS_PAGE_APPEARANCE, 0u, rows, defs, CAP);
    for (int i = 0; i < n; i++)
        if (rows[i].kind == SROW_HINT) ASSERT_EQ(rows[i].lines, settings_hint_lines(defs[i]->help));
    TEST_END();
}

int test_sp_the_control_budget_holds(void) {
    TEST_BEGIN();
    ASSERT_TRUE(settings_pages_ctrl_total() <= MAX_SETTINGS_CTRLS);
    int total = 0;
    for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
        SettingsPageRow rows[CAP];
        unsigned all = settings_page_conds(p);
        int n = settings_page_build(p, all, rows, NULL, CAP);
        ASSERT_TRUE(n > 0 && n < CAP);            /* the row buffer is never the limit */
        int nd = 0;
        (void)settings_page_defs(p, &nd);
        ASSERT_TRUE(n <= nd);
        total += nd - 1;                          /* minus the title */
    }
    ASSERT_EQ(total, settings_pages_ctrl_total());
    TEST_END();
}

/* The whole page, in every state and at every DPI: its height is its rows
 * (settings_page_rows_height), every rect lies inside the page, and the
 * rects of one row never overlap. */
#define BAD(why) do { printf("  row %d (kind %d): %s\n", i, (int)rows[i].kind, why); return 0; } while (0)

static int check_rects(const SettingsMetrics *m, const SettingsPageRow *rows, int n,
                       int usable_w, int page_h)
{
    int bottom_of_prev = 0;
    for (int i = 0; i < n; i++) {
        SettingsRowGeom g;
        settings_page_row_geom(m, rows, n, i, usable_w, 0, &g);
        const SettingsRect *all[5] = { &g.label, &g.ctrl, &g.extra, &g.extra2, &g.rule };
        for (int k = 0; k < 5; k++) {
            const SettingsRect *r = all[k];
            if (r->w == 0 && r->h == 0) continue;
            if (r->w <= 0 || r->h <= 0) BAD("an empty rect that is not all zero");
            if (r->x < m->pad) BAD("left of the page's pad");
            if (r->x + r->w > usable_w - m->pad) BAD("past the page's right pad");
            if (r->y < m->pad) BAD("above the page");
            if (r->y + r->h > page_h - m->pad) BAD("below the page");
        }
        /* the control's companions sit left to right, apart */
        if (g.extra.w > 0 && g.ctrl.x + g.ctrl.w > g.extra.x) BAD("the extra overlaps the control");
        if (g.extra2.w > 0 && g.extra.w > 0 && g.extra.x + g.extra.w > g.extra2.x) BAD("extra2 overlaps extra");
        if (rows[i].kind == SROW_FIELD && g.label.w > 0 && g.ctrl.w > 0 &&
            g.label.x + g.label.w > g.ctrl.x) BAD("the label overlaps the control");
        /* rows follow one another down the page */
        int top = settings_page_row_top(m, rows, n, i);
        if (top < bottom_of_prev) BAD("starts above the row before it");
        bottom_of_prev = top + row_h(m, rows, i);
    }
    return bottom_of_prev + m->pad == page_h;
}

int test_sp_every_page_in_every_state_fits_at_every_dpi(void) {
    TEST_BEGIN();
    for (int di = 0; di < NDPI; di++) {
        SettingsMetrics m;
        settings_metrics_init(&m, k_dpis[di]);
        int widths[2] = { usable_at_min(&m), m.def_w - m.nav_w - 15 };
        for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
            static unsigned states[MAX_STATES];
            int ns = states_of(p, states, MAX_STATES);
            ASSERT_TRUE(ns >= 1);
            for (int s = 0; s < ns; s++) {
                SettingsPageRow rows[CAP];
                int n = settings_page_build(p, states[s], rows, NULL, CAP);
                ASSERT_TRUE(n >= 3);
                int sum = 2 * m.pad;
                for (int i = 0; i < n; i++)
                    sum += row_h(&m, rows, i);
                int h = settings_page_rows_height(&m, rows, n);
                ASSERT_EQ(h, sum);
                for (int w = 0; w < 2; w++) {
                    if (!check_rects(&m, rows, n, widths[w], h))
                        printf("  page %d state %#x dpi %d width %d\n", p, states[s], k_dpis[di], widths[w]);
                    ASSERT_TRUE(check_rects(&m, rows, n, widths[w], h));
                }
            }
        }
    }
    TEST_END();
}

/* The state count is what the test says it is: Voice is covered by pairs. */
int test_sp_the_states_cover_each_condition_alone(void) {
    TEST_BEGIN();
    static unsigned states[MAX_STATES];
    int ns = states_of(SETTINGS_PAGE_VOICE, states, MAX_STATES);
    unsigned all = settings_page_conds(SETTINGS_PAGE_VOICE);
    ASSERT_TRUE(ns < MAX_STATES);   /* not cut short */
    for (int b = 0; b < 32; b++) {
        if (!(all & (1u << b))) continue;
        int found = 0;
        for (int s = 0; s < ns; s++) if (states[s] == (1u << b)) found = 1;
        ASSERT_TRUE(found);
    }
    TEST_END();
}

/* A hint follows its owner: when the owner is hidden the hint is too, and in
 * every state a hint's owner is the row just above it. */
int test_sp_a_hint_is_never_orphaned(void) {
    TEST_BEGIN();
    for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
        static unsigned states[MAX_STATES];
        int ns = states_of(p, states, MAX_STATES);
        for (int s = 0; s < ns; s++) {
            SettingsPageRow rows[CAP];
            const SettingsRowDef *defs[CAP];
            int n = settings_page_build(p, states[s], rows, defs, CAP);
            for (int i = 0; i < n; i++) {
                if (defs[i]->kind != SROW_HINT) continue;
                ASSERT_TRUE(i > 0);
                ASSERT_TRUE(defs[i - 1]->help == defs[i]->help);
                ASSERT_TRUE(rows[i - 1].kind == SROW_FIELD || rows[i - 1].kind == SROW_CHECK);
            }
        }
    }
    TEST_END();
}

/* The System instructions box is the stretch row: given the viewport it fills
 * the leftover to within one line, and never shrinks the page below its rows. */
int test_sp_the_instructions_box_fills_the_leftover(void) {
    TEST_BEGIN();
    int stretchers = 0;
    for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
        SettingsPageRow rows[CAP];
        int n = settings_page_build(p, settings_page_conds(p), rows, NULL, CAP);
        if (settings_page_stretch_index(rows, n) >= 0) stretchers++;
    }
    ASSERT_EQ(stretchers, 1);
    for (int di = 0; di < NDPI; di++) {
        SettingsMetrics m;
        settings_metrics_init(&m, k_dpis[di]);
        SettingsPageRow rows[CAP];
        const SettingsRowDef *defs[CAP];
        int n = settings_page_build(SETTINGS_PAGE_AI_BEHAVIOUR, 0u, rows, defs, CAP);
        int at = settings_page_stretch_index(rows, n);
        ASSERT_TRUE(at > 0);
        ASSERT_EQ(defs[at]->id, SH_AI_SYSTEM_NOTES);
        int own = rows[at].lines;
        int base_h = settings_page_rows_height(&m, rows, n);
        /* a viewport as tall as the page: no change */
        ASSERT_EQ(settings_page_stretch_lines(&m, rows, n, base_h, at), own);
        /* a short viewport: the page scrolls, the box keeps its own lines */
        ASSERT_EQ(settings_page_stretch_lines(&m, rows, n, base_h / 2, at), own);
        /* taller viewports: the page ends within one line of the viewport's bottom */
        for (int extra = 1; extra < 400; extra += 37) {
            int avail = base_h + extra;
            int lines = settings_page_stretch_lines(&m, rows, n, avail, at);
            ASSERT_TRUE(lines >= own);
            rows[at].lines = lines;
            int h = settings_page_rows_height(&m, rows, n);
            ASSERT_TRUE(h <= avail);
            ASSERT_TRUE(avail - h < m.form_ctrl_h);
            rows[at].lines = own;
        }
    }
    TEST_END();
}

/* The window opens at the mockup's size whatever the page; the page's own
 * height only decides whether it scrolls. Behaviour (the page the mockup
 * shows; 1028 px before the sections were tightened) is longer than the
 * viewport, so it scrolls; its height at 96 dpi is pinned here. */
int test_sp_the_window_opens_at_the_mockups_size(void) {
    TEST_BEGIN();
    for (int di = 0; di < NDPI; di++) {
        int d = k_dpis[di];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        int cw = 0, ch = 0, wx = 0, wy = 0;
        int ncw = ns_scale(16, d), nch = ns_scale(39, d);
        settings_initial_placement(&m, 0, 0, 20000, 20000, ncw, nch, &cw, &ch, &wx, &wy);
        ASSERT_EQ(cw, m.def_w);
        ASSERT_EQ(ch, m.def_h);
        /* a short work area keeps the work-area cap */
        settings_initial_placement(&m, 0, 0, 1366, 600, ncw, nch, &cw, &ch, &wx, &wy);
        ASSERT_TRUE(ch + nch <= 600);
        SettingsPageRow rows[CAP];
        int n = settings_page_build(SETTINGS_PAGE_AI_BEHAVIOUR, 0u, rows, NULL, CAP);
        ASSERT_TRUE(settings_page_rows_height(&m, rows, n) > m.def_h - m.btnbar_h);
    }
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    SettingsPageRow rows[CAP];
    int n = settings_page_build(SETTINGS_PAGE_AI_BEHAVIOUR, 0u, rows, NULL, CAP);
    ASSERT_EQ(settings_page_rows_height(&m, rows, n), BEHAVIOUR_H_96);
    TEST_END();
}

/* The dialog records a tip for each label, control and companion that has a
 * help id: at most four to a row, so the table is never short. */
int test_sp_the_tip_table_holds_every_helped_control(void) {
    TEST_BEGIN();
    int helped = 0;
    for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
        int n = 0;
        const SettingsRowDef *defs = settings_page_defs(p, &n);
        for (int i = 0; i < n; i++)
            if (defs[i].help != SH_NONE && defs[i].kind != SROW_HINT) helped++;
    }
    ASSERT_TRUE(helped > 60);
    ASSERT_TRUE(4 * helped <= SETTINGS_TIPS_MAX);
    ASSERT_TRUE(settings_pages_ctrl_total() <= MAX_SETTINGS_CTRLS);
    TEST_END();
}

/* Only the About blurb is a dim wide row. */
int test_sp_only_the_about_blurb_is_dim(void) {
    TEST_BEGIN();
    int dim = 0;
    for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
        int n = 0;
        const SettingsRowDef *defs = settings_page_defs(p, &n);
        for (int i = 0; i < n; i++)
            if (defs[i].flags & SROW_F_DIM) {
                dim++;
                ASSERT_EQ(defs[i].id, SRID_ABOUT_BLURB);
                ASSERT_EQ(defs[i].kind, SROW_WIDE);
            }
    }
    ASSERT_EQ(dim, 1);
    TEST_END();
}

int test_sp_build_is_safe_with_bad_arguments(void) {
    TEST_BEGIN();
    SettingsPageRow rows[4];
    ASSERT_EQ(settings_page_build(SETTINGS_PAGE_NONE, 0u, rows, NULL, 4), 0);
    ASSERT_EQ(settings_page_build(SETTINGS_PAGE_COUNT, 0u, rows, NULL, 4), 0);
    ASSERT_EQ(settings_page_build(SETTINGS_PAGE_VOICE, 0u, rows, NULL, 4), 4);   /* cut at cap */
    ASSERT_EQ(settings_page_build(SETTINGS_PAGE_VOICE, 0u, NULL, NULL, 0), 0);
    ASSERT_TRUE(settings_page_build(SETTINGS_PAGE_VOICE, 0u, NULL, NULL, CAP) > 4);
    ASSERT_EQ(settings_page_stretch_index(NULL, 3), -1);
    ASSERT_EQ(settings_row_shown(NULL, 0u), 0);
    ASSERT_EQ(settings_page_conds(SETTINGS_PAGE_NONE), 0u);
    TEST_END();
}

/* Where the row with this id comes in the page built for `conds`, or -1. */
static int voice_at(unsigned conds, int id)
{
    const SettingsRowDef *defs[CAP];
    int n = settings_page_build(SETTINGS_PAGE_VOICE, conds, NULL, defs, CAP);
    for (int i = 0; i < n; i++)
        if (defs[i]->id == id) return i;
    return -1;
}

/* The page's rows for a state, through the same two steps the dialog takes. */
static unsigned voice_conds(const VoicePageState *in)
{
    VoicePageRows r;
    voice_page_rows(in, &r);
    return settings_voice_conds(&r, in->advanced, 0, 0, 0);
}

int test_sp_voice_rows_follow_the_page_state(void)
{
    TEST_BEGIN();
    VoicePageState in;
    memset(&in, 0, sizeof in);
    in.voice = in.assistant = in.has_key = 1;
    in.provider = "mistral";
    unsigned c = voice_conds(&in);
    ASSERT_TRUE(voice_at(c, SH_VOICE_ENABLE) < voice_at(c, SH_VOICE_STT_PROVIDER));
    ASSERT_TRUE(voice_at(c, SH_VOICE_STT_PROVIDER) < voice_at(c, SH_VOICE_STT_KEY));
    ASSERT_TRUE(voice_at(c, SH_VOICE_STT_KEY) < voice_at(c, SH_VOICE_DIFFERENT));
    ASSERT_TRUE(voice_at(c, SH_VOICE_DIFFERENT) < voice_at(c, SH_VOICE_AI_VOICE));
    ASSERT_EQ(voice_at(c, SH_VOICE_WIN_VOICE), -1);
    ASSERT_EQ(voice_at(c, SH_VOICE_STT_URL), -1);
    ASSERT_EQ(voice_at(c, SH_VOICE_TTS_KEY), -1);
    ASSERT_TRUE(voice_at(c, SH_VOICE_MODE) < voice_at(c, SH_VOICE_PTT_KEY));
    ASSERT_TRUE(voice_at(c, SH_VOICE_PTT_KEY) < voice_at(c, SH_VOICE_DEVICE));
    ASSERT_TRUE(voice_at(c, SH_VOICE_DEVICE) < voice_at(c, SH_VOICE_ADVANCED));
    ASSERT_EQ(voice_at(c, SH_VOICE_LANGUAGE), -1);

    /* two providers: the reading one, its key and where replies go */
    in.provider = "groq";
    in.different = 1;
    in.reader = "elevenlabs";
    c = voice_conds(&in);
    ASSERT_TRUE(voice_at(c, SH_VOICE_DIFFERENT) < voice_at(c, SH_VOICE_TTS_PROVIDER));
    ASSERT_TRUE(voice_at(c, SH_VOICE_TTS_PROVIDER) < voice_at(c, SH_VOICE_TTS_KEY));
    ASSERT_TRUE(voice_at(c, SH_VOICE_TTS_KEY) < voice_at(c, SRID_N_VOICE_READS_GO));
    ASSERT_TRUE(voice_at(c, SRID_N_VOICE_READS_GO) < voice_at(c, SH_VOICE_AI_VOICE));

    /* Windows reads: its own voice row, and no reading key */
    in.different = 0;
    c = voice_conds(&in);
    ASSERT_TRUE(voice_at(c, SH_VOICE_WIN_VOICE) >= 0);
    ASSERT_TRUE(voice_at(c, SH_VOICE_WIN_VOICE) < voice_at(c, SRID_N_VOICE_WINDOWS_READS));
    ASSERT_EQ(voice_at(c, SH_VOICE_AI_VOICE), -1);

    /* advanced: below its tickbox, which is the last row of Talking */
    in.advanced = 1;
    in.key_mode = VOICE_MODE_HOLD;
    c = voice_conds(&in);
    ASSERT_EQ(voice_at(c, SRID_SECT_ADVANCED), voice_at(c, SH_VOICE_ADVANCED) + 1);
    ASSERT_TRUE(voice_at(c, SH_VOICE_PTT_MODE) < voice_at(c, SH_VOICE_MIC_DELAY));
    ASSERT_EQ(voice_at(c, SH_VOICE_PAUSE), -1);
    in.finish = VFIN_CONVERSE;
    c = voice_conds(&in);
    ASSERT_EQ(voice_at(c, SH_VOICE_PTT_MODE), -1);
    ASSERT_EQ(voice_at(c, SH_VOICE_MIC_DELAY), -1);
    ASSERT_TRUE(voice_at(c, SH_VOICE_PAUSE) >= 0);
    ASSERT_TRUE(voice_at(c, SH_VOICE_MUTE_SPEAKING) >= 0);
    TEST_END();
}

/* One warning for a moved clear-text reading address, Advanced open or not. */
int test_sp_voice_one_base_warning(void)
{
    TEST_BEGIN();
    VoicePageState in;
    memset(&in, 0, sizeof in);
    in.voice = in.assistant = in.has_key = 1;
    in.provider = "mistral";
    in.base_elsewhere = in.reader_insecure = 1;
    unsigned c = voice_conds(&in);
    ASSERT_EQ(voice_at(c, SRID_N_VOICE_GOES_WARN), voice_at(c, SRID_N_VOICE_READS_GO) + 1);
    ASSERT_EQ(voice_at(c, SRID_N_VOICE_BASE_WARN), -1);
    in.advanced = 1;
    c = voice_conds(&in);
    ASSERT_EQ(voice_at(c, SRID_N_VOICE_GOES_WARN), -1);
    ASSERT_TRUE(voice_at(c, SRID_N_VOICE_BASE_WARN) >= 0);
    /* Play's error sits under the voice row and its Speed row */
    ASSERT_EQ(voice_at(c | SPC_V_PLAY_NOTE, SRID_N_VOICE_PLAY),
              voice_at(c, SH_VOICE_AI_VOICE) >= 0 ? voice_at(c, SH_VOICE_AI_VOICE) + 2
                                                  : voice_at(c, SH_VOICE_WIN_VOICE) + 2);
    ASSERT_EQ(voice_at(c, SRID_N_VOICE_PLAY), -1);
    TEST_END();
}

int test_sp_voice_conds_for_what_the_dialog_adds(void)
{
    TEST_BEGIN();
    VoicePageRows r;
    memset(&r, 0, sizeof r);
    ASSERT_EQ(settings_voice_conds(&r, 0, 1, 0, 0), 0u);   /* no language row: no verdict */
    r.language = 1;
    ASSERT_EQ(settings_voice_conds(&r, 1, 1, 1, 1),
              SPC_V_ADVANCED | SPC_V_LANG_OTHER | SPC_V_KEY_OTHER | SPC_V_TEST_NOTE);
    ASSERT_EQ(settings_voice_conds(NULL, 1, 1, 1, 1), 0u);
    TEST_END();
}

/* Speed sits directly under the voice, whoever reads, without Advanced. */
int test_sp_voice_speed_row_under_the_voice(void)
{
    TEST_BEGIN();
    int n = 0, at = -1;
    const SettingsRowDef *defs = settings_page_defs(SETTINGS_PAGE_VOICE, &n);
    for (int i = 0; i < n; i++)
        if (defs[i].id == SH_VOICE_SPEED) at = i;
    ASSERT_TRUE(at > 0 && at + 1 < n);
    ASSERT_EQ(defs[at - 1].id, SH_VOICE_AI_VOICE);
    ASSERT_EQ(defs[at - 2].id, SH_VOICE_WIN_VOICE);
    ASSERT_EQ(defs[at + 1].id, SRID_N_VOICE_PLAY);
    ASSERT_EQ(defs[at].kind, SROW_FIELD);
    ASSERT_EQ(defs[at].need, 0u);
    ASSERT_EQ(defs[at].hide, 0u);
    ASSERT_STR_EQ(settings_help_get(SH_VOICE_SPEED)->label, "Speed:");
    TEST_END();
}
