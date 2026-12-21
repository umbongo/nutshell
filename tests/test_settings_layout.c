#include "test_framework.h"
#include "settings_layout.h"
#include "ns_scale.h"
#include "ns_type.h"
#include "dlog_types.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- ns_scale (settings_layout's own scale alias was removed in the
 * Design-System Foundation's final migration task; these tests now cover
 * ns_scale() directly, at the exact px/dpi pairs the Settings window uses,
 * so a regression there still gets caught here) ---- */

int test_sl_scale_identity_at_96(void) {
    TEST_BEGIN();
    ASSERT_EQ(ns_scale(168, 96), 168);
    ASSERT_EQ(ns_scale(1, 96), 1);
    ASSERT_EQ(ns_scale(0, 96), 0);
    TEST_END();
}

int test_sl_scale_144_is_one_and_half(void) {
    TEST_BEGIN();
    ASSERT_EQ(ns_scale(96, 144), 144);
    ASSERT_EQ(ns_scale(100, 144), 150);
    TEST_END();
}

int test_sl_scale_never_zero_for_positive_px(void) {
    TEST_BEGIN();
    /* Even a tiny px value at a tiny dpi must not round to zero. */
    ASSERT_TRUE(ns_scale(1, 1) >= 1);
    ASSERT_TRUE(ns_scale(1, 48) >= 1);
    ASSERT_TRUE(ns_scale(1, 96) >= 1);
    TEST_END();
}

int test_sl_scale_monotonic_in_dpi(void) {
    TEST_BEGIN();
    int prev = ns_scale(100, 48);
    int dpis[] = {72, 96, 120, 144, 168, 192, 240};
    for (size_t i = 0; i < sizeof(dpis) / sizeof(dpis[0]); i++) {
        int cur = ns_scale(100, dpis[i]);
        ASSERT_TRUE(cur >= prev);
        prev = cur;
    }
    TEST_END();
}

/* ---- settings_metrics_init ---- */

int test_sl_metrics_init_96_matches_base(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    ASSERT_EQ(m.dpi, 96);
    ASSERT_TRUE(m.nav_w > 0);
    ASSERT_TRUE(m.pad > 0);
    ASSERT_TRUE(m.label_w > 0);
    ASSERT_TRUE(m.gap > 0);
    ASSERT_TRUE(m.row_h > 0);
    ASSERT_TRUE(m.ctrl_h > 0);
    ASSERT_TRUE(m.nav_item_h > 0);
    ASSERT_TRUE(m.btnbar_h > 0);
    ASSERT_TRUE(m.btn_w > 0);
    ASSERT_TRUE(m.btn_h > 0);
    ASSERT_TRUE(m.min_w > 0);
    ASSERT_TRUE(m.min_h > 0);
    TEST_END();
}

int test_sl_metrics_init_dpi_le_zero_treated_96(void) {
    TEST_BEGIN();
    SettingsMetrics zero, neg, base;
    settings_metrics_init(&zero, 0);
    settings_metrics_init(&neg, -50);
    settings_metrics_init(&base, 96);
    ASSERT_EQ(zero.dpi, 96);
    ASSERT_EQ(neg.dpi, 96);
    ASSERT_EQ(zero.nav_w, base.nav_w);
    ASSERT_EQ(neg.nav_w, base.nav_w);
    ASSERT_EQ(zero.min_h, base.min_h);
    TEST_END();
}

int test_sl_metrics_init_null_safe(void) {
    TEST_BEGIN();
    /* Must not crash. */
    settings_metrics_init(NULL, 96);
    settings_metrics_init(NULL, 0);
    TEST_END();
}

int test_sl_metrics_monotonic_with_dpi(void) {
    TEST_BEGIN();
    SettingsMetrics m96, m144, m192;
    settings_metrics_init(&m96, 96);
    settings_metrics_init(&m144, 144);
    settings_metrics_init(&m192, 192);
    ASSERT_TRUE(m144.nav_w >= m96.nav_w);
    ASSERT_TRUE(m192.nav_w >= m144.nav_w);
    ASSERT_TRUE(m144.row_h >= m96.row_h);
    ASSERT_TRUE(m192.row_h >= m144.row_h);
    ASSERT_TRUE(m144.btnbar_h >= m96.btnbar_h);
    ASSERT_TRUE(m144.min_w >= m96.min_w);
    ASSERT_TRUE(m144.min_h >= m96.min_h);
    TEST_END();
}

int test_sl_metrics_never_zero_across_dpis(void) {
    TEST_BEGIN();
    int dpis[] = {48, 72, 96, 120, 144, 168, 192, 240, 288};
    for (size_t i = 0; i < sizeof(dpis) / sizeof(dpis[0]); i++) {
        SettingsMetrics m;
        settings_metrics_init(&m, dpis[i]);
        ASSERT_TRUE(m.nav_w > 0);
        ASSERT_TRUE(m.pad > 0);
        ASSERT_TRUE(m.label_w > 0);
        ASSERT_TRUE(m.gap > 0);
        ASSERT_TRUE(m.row_h > 0);
        ASSERT_TRUE(m.ctrl_h > 0);
        ASSERT_TRUE(m.nav_item_h > 0);
        ASSERT_TRUE(m.btnbar_h > 0);
        ASSERT_TRUE(m.btn_w > 0);
        ASSERT_TRUE(m.btn_h > 0);
        ASSERT_TRUE(m.min_w > 0);
        ASSERT_TRUE(m.min_h > 0);
    }
    TEST_END();
}

/* The label column is wide enough for the longest right-aligned label,
 * "Commands as tool calls:" (a STATIC wraps and clips what does not fit).
 * make wintest measures the real text; this pins the number. */
int test_sl_label_column_width(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    ASSERT_EQ(m.label_w, 168);
    settings_metrics_init(&m, 144);
    ASSERT_EQ(m.label_w, 252);
    /* The default 760-px client leaves the controls room beside it:
     * pane = 760 - nav_w, the widest fixed row (Max total) is 340. */
    settings_metrics_init(&m, 96);
    ASSERT_TRUE(760 - m.nav_w - m.pad - m.label_w - m.gap - m.pad >= 340);
    TEST_END();
}

/* min_h must be big enough for the whole nav list plus the button bar,
 * at every DPI we scale to. */
int test_sl_min_h_fits_full_nav_list(void) {
    TEST_BEGIN();
    int dpis[] = {96, 120, 144, 168, 192, 240};
    for (size_t i = 0; i < sizeof(dpis) / sizeof(dpis[0]); i++) {
        SettingsMetrics m;
        settings_metrics_init(&m, dpis[i]);
        int nav_list_h = m.pad + settings_nav_list_h(&m);
        ASSERT_TRUE(m.min_h >= nav_list_h + m.btnbar_h);
        /* ... and the regions at that height seat the whole list. */
        SettingsRect nav, content, buttons;
        settings_layout_regions(m.min_w, m.min_h, &m, &nav, &content, &buttons);
        ASSERT_TRUE(nav.h >= settings_nav_list_h(&m));
    }
    TEST_END();
}

/* ---- Nav model ---- */

int test_sl_nav_count_is_15(void) {
    TEST_BEGIN();
    ASSERT_EQ(settings_nav_count(), 15);
    TEST_END();
}

int test_sl_nav_at_oob_null(void) {
    TEST_BEGIN();
    ASSERT_NULL(settings_nav_at(-1));
    ASSERT_NULL(settings_nav_at(settings_nav_count()));
    ASSERT_NULL(settings_nav_at(9999));
    TEST_END();
}

int test_sl_nav_headers_well_formed(void) {
    TEST_BEGIN();
    int n = settings_nav_count();
    for (int i = 0; i < n; i++) {
        const SettingsNavEntry *e = settings_nav_at(i);
        ASSERT_NOT_NULL(e);
        ASSERT_NOT_NULL(e->label);
        if (e->is_header) {
            ASSERT_EQ(e->depth, 0);
            ASSERT_EQ(e->page_id, SETTINGS_PAGE_NONE);
        }
    }
    TEST_END();
}

int test_sl_nav_children_well_formed(void) {
    TEST_BEGIN();
    int n = settings_nav_count();
    for (int i = 0; i < n; i++) {
        const SettingsNavEntry *e = settings_nav_at(i);
        if (!e->is_header) {
            ASSERT_TRUE(e->page_id != SETTINGS_PAGE_NONE);
            ASSERT_TRUE(e->page_id >= 0 && e->page_id < SETTINGS_PAGE_COUNT);
            /* every page sits one level under a group header */
            ASSERT_EQ(e->depth, 1);
        }
    }
    TEST_END();
}

int test_sl_nav_exact_sequence(void) {
    TEST_BEGIN();
    ASSERT_EQ(settings_nav_count(), 15);

    struct { int page_id; int depth; int is_header; const char *label; } expect[] = {
        { SETTINGS_PAGE_NONE,         0, 1, "General" },
        { SETTINGS_PAGE_APPEARANCE,   1, 0, "Appearance" },
        { SETTINGS_PAGE_TERMINAL,     1, 0, "Terminal" },
        { SETTINGS_PAGE_LOGGING,      1, 0, "Logging" },
        { SETTINGS_PAGE_NONE,         0, 1, "Connection" },
        { SETTINGS_PAGE_SSH,          1, 0, "SSH" },
        { SETTINGS_PAGE_STARTUP,      1, 0, "Startup" },
        { SETTINGS_PAGE_NONE,         0, 1, "AI Assistant" },
        { SETTINGS_PAGE_AI_PROVIDER,  1, 0, "Provider" },
        { SETTINGS_PAGE_AI_BEHAVIOUR, 1, 0, "Behaviour" },
        { SETTINGS_PAGE_VOICE,        1, 0, "Voice" },
        { SETTINGS_PAGE_AI_WEB,       1, 0, "Web Access" },
        { SETTINGS_PAGE_NONE,         0, 1, "Help" },
        { SETTINGS_PAGE_DEBUG,        1, 0, "Debugging" },
        { SETTINGS_PAGE_ABOUT,        1, 0, "About" },
    };

    for (int i = 0; i < 15; i++) {
        const SettingsNavEntry *e = settings_nav_at(i);
        ASSERT_NOT_NULL(e);
        ASSERT_EQ(e->page_id, expect[i].page_id);
        ASSERT_EQ(e->depth, expect[i].depth);
        ASSERT_EQ(e->is_header, expect[i].is_header);
        ASSERT_STR_EQ(e->label, expect[i].label);
    }
    TEST_END();
}

/* Every page belongs to the header above it; the Help group holds the last two. */
int test_sl_nav_every_page_under_a_header(void) {
    TEST_BEGIN();
    int n = settings_nav_count();
    int groups = 0, in_group = 0;
    const char *last_header = NULL;
    for (int i = 0; i < n; i++) {
        const SettingsNavEntry *e = settings_nav_at(i);
        if (e->is_header) { groups++; in_group = 0; last_header = e->label; }
        else { ASSERT_NOT_NULL(last_header); in_group++; }
        ASSERT_TRUE(i != 0 || e->is_header);
    }
    ASSERT_EQ(groups, 4);
    ASSERT_EQ(in_group, 2);
    ASSERT_STR_EQ(last_header, "Help");
    int di = settings_nav_index_of_page(SETTINGS_PAGE_DEBUG);
    ASSERT_STR_EQ(settings_nav_at(di - 1)->label, "Help");
    ASSERT_EQ(settings_nav_index_of_page(SETTINGS_PAGE_ABOUT), di + 1);
    TEST_END();
}

/* A page's index moves with the table, but its id (the deep-link key) does not. */
int test_sl_nav_page_ids_stable_for_deep_links(void) {
    TEST_BEGIN();
    ASSERT_EQ(SETTINGS_PAGE_APPEARANCE, 0);
    ASSERT_EQ(SETTINGS_PAGE_DEBUG, 9);
    ASSERT_EQ(SETTINGS_PAGE_ABOUT, 10);
    ASSERT_EQ(SETTINGS_PAGE_COUNT, 11);
    ASSERT_EQ(settings_nav_index_of_page(SETTINGS_PAGE_APPEARANCE), 1);
    ASSERT_EQ(settings_nav_index_of_page(SETTINGS_PAGE_ABOUT), 14);
    TEST_END();
}

int test_sl_nav_indent_headers_and_pages(void) {
    TEST_BEGIN();
    int n = settings_nav_count();
    for (int dpi = 96; dpi <= 192; dpi += 48) {
        for (int i = 0; i < n; i++) {
            const SettingsNavEntry *e = settings_nav_at(i);
            int want = ns_scale(SP_SM + (e->is_header ? 0 : SP_LG), dpi);
            ASSERT_EQ(settings_nav_indent(i, dpi), want);
        }
    }
    ASSERT_EQ(settings_nav_indent(1, 96) - settings_nav_indent(0, 96), SP_LG);
    ASSERT_EQ(settings_nav_indent(-1, 96), 0);
    ASSERT_EQ(settings_nav_indent(n, 96), 0);
    TEST_END();
}

int test_sl_nav_row_heights(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    ASSERT_EQ(m.nav_item_h, SZ_CTRL_H - SP_XS);
    int sum = 0, n = settings_nav_count();
    for (int i = 0; i < n; i++) {
        const SettingsNavEntry *e = settings_nav_at(i);
        int h = settings_nav_row_h(&m, i);
        /* the first header has no gap above it; later headers have SP_SM */
        int want = m.nav_item_h + ((e->is_header && i > 0) ? SP_SM : 0);
        ASSERT_EQ(h, want);
        sum += h;
    }
    ASSERT_EQ(settings_nav_list_h(&m), sum);
    ASSERT_EQ(settings_nav_row_h(&m, -1), 0);
    ASSERT_EQ(settings_nav_row_h(&m, n), 0);
    TEST_END();
}

/* Up/Down: the next page, never a header; stay put at the ends. */
int test_sl_nav_step_skips_headers(void) {
    TEST_BEGIN();
    int app = settings_nav_index_of_page(SETTINGS_PAGE_APPEARANCE);
    int log = settings_nav_index_of_page(SETTINGS_PAGE_LOGGING);
    int ssh = settings_nav_index_of_page(SETTINGS_PAGE_SSH);
    int web = settings_nav_index_of_page(SETTINGS_PAGE_AI_WEB);
    int dbg = settings_nav_index_of_page(SETTINGS_PAGE_DEBUG);
    int abt = settings_nav_index_of_page(SETTINGS_PAGE_ABOUT);
    ASSERT_EQ(settings_nav_step(app, 1), app + 1);
    ASSERT_EQ(settings_nav_step(log, 1), ssh);      /* over "Connection" */
    ASSERT_EQ(settings_nav_step(ssh, -1), log);
    ASSERT_EQ(settings_nav_step(web, 1), dbg);      /* over "Help" */
    ASSERT_EQ(settings_nav_step(dbg, -1), web);
    ASSERT_EQ(settings_nav_step(abt, 1), -1);
    ASSERT_EQ(settings_nav_step(app, -1), -1);      /* "General" above is a header */
    ASSERT_EQ(settings_nav_step(0, 1), app);        /* from a header too */
    ASSERT_EQ(settings_nav_step(-1, 1), -1);
    ASSERT_EQ(settings_nav_step(99, -1), -1);
    ASSERT_EQ(settings_nav_step(app, 0), -1);
    TEST_END();
}

/* Home/End and a click that lands on a header resolve to a real page. */
int test_sl_nav_resolve_lands_on_a_page(void) {
    TEST_BEGIN();
    int n = settings_nav_count();
    int first = settings_nav_first_page();
    for (int i = 0; i < n; i++) {
        for (int dir = -1; dir <= 1; dir += 2) {
            int r = settings_nav_resolve(i, dir);
            ASSERT_TRUE(r >= 0 && r < n);
            ASSERT_FALSE(settings_nav_at(r)->is_header);
            if (!settings_nav_at(i)->is_header) ASSERT_EQ(r, i);
        }
    }
    ASSERT_EQ(settings_nav_resolve(0, 1), first);                 /* Home */
    ASSERT_EQ(settings_nav_resolve(0, -1), first);                /* nothing above */
    int hdr = settings_nav_index_of_page(SETTINGS_PAGE_SSH) - 1;  /* "Connection" */
    ASSERT_EQ(settings_nav_resolve(hdr, 1), hdr + 1);
    ASSERT_EQ(settings_nav_resolve(hdr, -1), hdr - 1);
    TEST_END();
}

int test_sl_nav_page_ids_unique(void) {
    TEST_BEGIN();
    int n = settings_nav_count();
    for (int i = 0; i < n; i++) {
        const SettingsNavEntry *a = settings_nav_at(i);
        if (a->is_header) continue;
        for (int j = i + 1; j < n; j++) {
            const SettingsNavEntry *b = settings_nav_at(j);
            if (b->is_header) continue;
            ASSERT_TRUE(a->page_id != b->page_id);
        }
    }
    TEST_END();
}

int test_sl_nav_covers_every_page(void) {
    TEST_BEGIN();
    for (int pid = 0; pid < SETTINGS_PAGE_COUNT; pid++) {
        int idx = settings_nav_index_of_page(pid);
        ASSERT_TRUE(idx >= 0);
        const SettingsNavEntry *e = settings_nav_at(idx);
        ASSERT_NOT_NULL(e);
        ASSERT_EQ(e->page_id, pid);
        ASSERT_FALSE(e->is_header);
    }
    TEST_END();
}

int test_sl_nav_index_of_page_none_is_invalid(void) {
    TEST_BEGIN();
    ASSERT_EQ(settings_nav_index_of_page(SETTINGS_PAGE_NONE), -1);
    ASSERT_EQ(settings_nav_index_of_page(9999), -1);
    ASSERT_EQ(settings_nav_index_of_page(-99), -1);
    TEST_END();
}

int test_sl_nav_first_page_is_appearance(void) {
    TEST_BEGIN();
    int idx = settings_nav_first_page();
    ASSERT_TRUE(idx >= 0);
    const SettingsNavEntry *e = settings_nav_at(idx);
    ASSERT_NOT_NULL(e);
    ASSERT_FALSE(e->is_header);
    ASSERT_EQ(e->page_id, SETTINGS_PAGE_APPEARANCE);
    TEST_END();
}

/* ---- settings_page_title ---- */

int test_sl_page_title_valid(void) {
    TEST_BEGIN();
    ASSERT_STR_EQ(settings_page_title(SETTINGS_PAGE_APPEARANCE), "General > Appearance");
    ASSERT_STR_EQ(settings_page_title(SETTINGS_PAGE_TERMINAL), "General > Terminal");
    ASSERT_STR_EQ(settings_page_title(SETTINGS_PAGE_LOGGING), "General > Logging");
    ASSERT_STR_EQ(settings_page_title(SETTINGS_PAGE_SSH), "Connection > SSH");
    ASSERT_STR_EQ(settings_page_title(SETTINGS_PAGE_STARTUP), "Connection > Startup");
    ASSERT_STR_EQ(settings_page_title(SETTINGS_PAGE_AI_PROVIDER), "AI Assistant > Provider");
    ASSERT_STR_EQ(settings_page_title(SETTINGS_PAGE_AI_BEHAVIOUR), "AI Assistant > Behaviour");
    ASSERT_STR_EQ(settings_page_title(SETTINGS_PAGE_VOICE), "AI Assistant > Voice");
    ASSERT_STR_EQ(settings_page_title(SETTINGS_PAGE_AI_WEB), "AI Assistant > Web Access");
    ASSERT_STR_EQ(settings_page_title(SETTINGS_PAGE_DEBUG), "Debugging");
    ASSERT_STR_EQ(settings_page_title(SETTINGS_PAGE_ABOUT), "About");
    TEST_END();
}

int test_sl_page_title_oob_null(void) {
    TEST_BEGIN();
    ASSERT_NULL(settings_page_title(SETTINGS_PAGE_NONE));
    ASSERT_NULL(settings_page_title(SETTINGS_PAGE_COUNT));
    ASSERT_NULL(settings_page_title(9999));
    ASSERT_NULL(settings_page_title(-99));
    TEST_END();
}

/* ---- settings_layout_regions ---- */

/* Returns 1 if the three panes tile the client area exactly (no gap, no
 * overlap) and match the expected geometry. Plain bool return so it can be
 * shared between test functions without touching their local _tf_local_fail. */
static int panes_tile_exactly(int client_w, int client_h, const SettingsMetrics *m) {
    SettingsRect nav, content, buttons;
    settings_layout_regions(client_w, client_h, m, &nav, &content, &buttons);

    /* the nav list starts one pad down (the gap above "General") */
    if (nav.x != 0 || nav.y != m->pad) return 0;
    if (nav.w != m->nav_w) return 0;
    if (nav.h != client_h - m->btnbar_h - m->pad) return 0;

    if (content.x != nav.w || content.y != 0) return 0;
    if (content.w != client_w - m->nav_w) return 0;
    if (content.h != client_h - m->btnbar_h) return 0;

    if (buttons.x != 0 || buttons.y != client_h - m->btnbar_h) return 0;
    if (buttons.w != client_w) return 0;
    if (buttons.h != m->btnbar_h) return 0;

    long long total = (long long)nav.w * (nav.h + nav.y) + (long long)content.w * content.h +
                       (long long)buttons.w * buttons.h;
    return total == (long long)client_w * client_h;
}

int test_sl_regions_tile_exactly_96dpi(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    ASSERT_TRUE(panes_tile_exactly(800, 600, &m));
    TEST_END();
}

int test_sl_regions_tile_exactly_144dpi(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 144);
    ASSERT_TRUE(panes_tile_exactly(1100, 820, &m));
    TEST_END();
}

int test_sl_regions_nondegenerate_at_min_size(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    SettingsRect nav, content, buttons;
    settings_layout_regions(m.min_w, m.min_h, &m, &nav, &content, &buttons);
    ASSERT_TRUE(nav.w > 0);
    ASSERT_TRUE(nav.h > 0);
    ASSERT_TRUE(content.w > 0);
    ASSERT_TRUE(content.h > 0);
    ASSERT_TRUE(buttons.w > 0);
    ASSERT_TRUE(buttons.h > 0);
    TEST_END();
}

int test_sl_regions_nondegenerate_at_min_size_144dpi(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 144);
    SettingsRect nav, content, buttons;
    settings_layout_regions(m.min_w, m.min_h, &m, &nav, &content, &buttons);
    ASSERT_TRUE(nav.w > 0);
    ASSERT_TRUE(nav.h > 0);
    ASSERT_TRUE(content.w > 0);
    ASSERT_TRUE(content.h > 0);
    ASSERT_TRUE(buttons.w > 0);
    ASSERT_TRUE(buttons.h > 0);
    TEST_END();
}

int test_sl_regions_null_out_pointers_safe(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    /* No crash with any subset of NULL out pointers. */
    settings_layout_regions(800, 600, &m, NULL, NULL, NULL);
    SettingsRect nav;
    settings_layout_regions(800, 600, &m, &nav, NULL, NULL);
    SettingsRect content;
    settings_layout_regions(800, 600, &m, NULL, &content, NULL);
    SettingsRect buttons;
    settings_layout_regions(800, 600, &m, NULL, NULL, &buttons);
    ASSERT_TRUE(nav.w == m.nav_w);
    ASSERT_TRUE(content.w == 800 - m.nav_w);
    ASSERT_TRUE(buttons.h == m.btnbar_h);
    TEST_END();
}

int test_sl_regions_null_metrics_safe(void) {
    TEST_BEGIN();
    SettingsRect nav, content, buttons;
    /* Must not crash even without metrics. */
    settings_layout_regions(800, 600, NULL, &nav, &content, &buttons);
    TEST_END();
}

/* ---- settings_row_rects ---- */

int test_sl_row_rects_pitch(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    int content_w = 500;

    SettingsRect label0, ctrl0, label3, ctrl3;
    settings_row_rects(0, content_w, 0, 0, &m, &label0, &ctrl0);
    settings_row_rects(3, content_w, 0, 0, &m, &label3, &ctrl3);

    ASSERT_EQ(label3.y - label0.y, 3 * m.row_h);
    ASSERT_EQ(ctrl3.y - ctrl0.y, 3 * m.row_h);
    TEST_END();
}

int test_sl_row_rects_label_ctrl_no_overlap(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    int content_w = 500;
    for (int row = 0; row < 6; row++) {
        SettingsRect label, ctrl;
        settings_row_rects(row, content_w, 0, 0, &m, &label, &ctrl);
        /* x-ranges must be disjoint: label ends at or before ctrl begins */
        ASSERT_TRUE(label.x + label.w <= ctrl.x);
    }
    TEST_END();
}

int test_sl_row_rects_ctrl_stretch_stays_in_content(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    int content_w = 500;
    SettingsRect label, ctrl;
    settings_row_rects(1, content_w, 0, 0, &m, &label, &ctrl);
    ASSERT_TRUE(ctrl.x >= 0);
    ASSERT_TRUE(ctrl.x + ctrl.w <= content_w);
    ASSERT_TRUE(ctrl.w > 0);
    TEST_END();
}

int test_sl_row_rects_ctrl_explicit_width(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    int content_w = 500;
    SettingsRect label, ctrl;
    settings_row_rects(0, content_w, 60, 0, &m, &label, &ctrl);
    ASSERT_EQ(ctrl.w, 60);
    ASSERT_TRUE(ctrl.x + ctrl.w <= content_w);
    TEST_END();
}

int test_sl_row_rects_y_offset_scrolls_up(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    int content_w = 500;
    SettingsRect label_no_off, ctrl_no_off, label_off, ctrl_off;
    settings_row_rects(2, content_w, 0, 0, &m, &label_no_off, &ctrl_no_off);
    settings_row_rects(2, content_w, 0, 40, &m, &label_off, &ctrl_off);
    ASSERT_EQ(label_no_off.y - label_off.y, 40);
    ASSERT_EQ(ctrl_no_off.y - ctrl_off.y, 40);
    TEST_END();
}

int test_sl_row_rects_null_out_pointers_safe(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    settings_row_rects(0, 500, 0, 0, &m, NULL, NULL);
    SettingsRect label;
    settings_row_rects(0, 500, 0, 0, &m, &label, NULL);
    SettingsRect ctrl;
    settings_row_rects(0, 500, 0, 0, &m, NULL, &ctrl);
    TEST_END();
}

int test_sl_row_rects_null_metrics_safe(void) {
    TEST_BEGIN();
    SettingsRect label, ctrl;
    settings_row_rects(0, 500, 0, 0, NULL, &label, &ctrl);
    TEST_END();
}

/* ---- settings_page_height ---- */

int test_sl_page_height_zero_rows(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    ASSERT_EQ(settings_page_height(0, &m), m.pad * 2);
    TEST_END();
}

int test_sl_page_height_scales_with_rows(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    ASSERT_EQ(settings_page_height(5, &m), m.pad * 2 + 5 * m.row_h);
    TEST_END();
}

int test_sl_page_height_monotonic(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    int prev = settings_page_height(0, &m);
    for (int rows = 1; rows <= 10; rows++) {
        int cur = settings_page_height(rows, &m);
        ASSERT_TRUE(cur > prev);
        prev = cur;
    }
    TEST_END();
}

/* ---- Scroll maths ---- */

int test_sl_scroll_max_zero_when_fits(void) {
    TEST_BEGIN();
    ASSERT_EQ(settings_scroll_max(400, 400), 0);
    ASSERT_EQ(settings_scroll_max(400, 300), 0);
    ASSERT_EQ(settings_scroll_max(400, 0), 0);
    TEST_END();
}

int test_sl_scroll_max_positive_when_overflow(void) {
    TEST_BEGIN();
    ASSERT_EQ(settings_scroll_max(400, 600), 200);
    ASSERT_EQ(settings_scroll_max(100, 101), 1);
    TEST_END();
}

int test_sl_scroll_max_never_negative(void) {
    TEST_BEGIN();
    ASSERT_TRUE(settings_scroll_max(0, 0) >= 0);
    ASSERT_TRUE(settings_scroll_max(1000, -50) >= 0);
    TEST_END();
}

int test_sl_scroll_clamp_within_range(void) {
    TEST_BEGIN();
    ASSERT_EQ(settings_scroll_clamp(50, 200), 50);
    ASSERT_EQ(settings_scroll_clamp(0, 200), 0);
    ASSERT_EQ(settings_scroll_clamp(200, 200), 200);
    TEST_END();
}

int test_sl_scroll_clamp_negative_pins_zero(void) {
    TEST_BEGIN();
    ASSERT_EQ(settings_scroll_clamp(-1, 200), 0);
    ASSERT_EQ(settings_scroll_clamp(-1000, 200), 0);
    TEST_END();
}

int test_sl_scroll_clamp_over_max_pins_max(void) {
    TEST_BEGIN();
    ASSERT_EQ(settings_scroll_clamp(300, 200), 200);
    ASSERT_EQ(settings_scroll_clamp(999999, 200), 200);
    TEST_END();
}

int test_sl_scroll_to_show_in_view_unchanged(void) {
    TEST_BEGIN();
    ASSERT_EQ(settings_scroll_to_show(100, 150, 30, 200, 1000), 100);
    ASSERT_EQ(settings_scroll_to_show(100, 100, 200, 200, 1000), 100);
    TEST_END();
}

int test_sl_scroll_to_show_above_scrolls_up(void) {
    TEST_BEGIN();
    ASSERT_EQ(settings_scroll_to_show(300, 120, 30, 200, 1000), 120);
    TEST_END();
}

int test_sl_scroll_to_show_below_scrolls_just_enough(void) {
    TEST_BEGIN();
    /* bottom at 500 must land on the viewport's bottom edge: 500 - 200 */
    ASSERT_EQ(settings_scroll_to_show(0, 470, 30, 200, 1000), 300);
    TEST_END();
}

int test_sl_scroll_to_show_taller_than_view_top_aligned(void) {
    TEST_BEGIN();
    ASSERT_EQ(settings_scroll_to_show(0, 400, 300, 200, 1000), 400);
    ASSERT_EQ(settings_scroll_to_show(900, 400, 300, 200, 1000), 400);
    TEST_END();
}

int test_sl_scroll_to_show_clamped_at_both_ends(void) {
    TEST_BEGIN();
    ASSERT_EQ(settings_scroll_to_show(50, -20, 30, 200, 1000), 0);
    ASSERT_EQ(settings_scroll_to_show(0, 990, 30, 200, 1000), 800);
    ASSERT_EQ(settings_scroll_to_show(10, 50, 30, 200, 100), 0);
    TEST_END();
}

/* Source-reading gate: the Settings window registers its controls in a fixed
 * table (MAX_SETTINGS_CTRLS) and add_ctrl() refuses one when it is full, so a
 * row past the cap is silently dropped. Count the registrations in the source
 * and keep a margin of 8 under the cap. */
#define SETTINGS_CTRL_MARGIN 8

static char *sl_read_whole(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long len = ftell(f);
    if (len < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)len + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)len, f);
    buf[rd] = '\0';
    fclose(f);
    return buf;
}

static int sl_count_in(const char *line, const char *needle)
{
    int n = 0;
    for (const char *p = line; (p = strstr(p, needle)) != NULL; p += strlen(needle))
        n++;
    return n;
}

int test_settings_ctrl_table_has_room(void) {
    TEST_BEGIN();
    /* The table's capacity moved to settings_internal.h with the dialog state. */
    char *main_src = sl_read_whole("src/ui/settings.c");
    char *hdr_src = sl_read_whole("src/ui/settings_internal.h");
    char *src = NULL;
    if (main_src && hdr_src) {
        size_t a = strlen(main_src), b = strlen(hdr_src);
        src = (char *)malloc(a + b + 2);
        if (src) { memcpy(src, hdr_src, b); src[b] = '\n'; memcpy(src + b + 1, main_src, a + 1); }
    }
    free(main_src);
    free(hdr_src);
    if (!src) {
        const char *ci = getenv("CI");
        if (ci && ci[0]) {
            printf("  src/ui/settings.c not readable under CI\n");
            ASSERT_TRUE(0);
        } else {
            printf("  [settings] src/ui/settings.c not readable from cwd -- skipping\n");
        }
        TEST_END();
    }
    int cap = 0, count = 0;
    for (char *line = src; line && *line; ) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        const char *t = line;
        while (*t == ' ' || *t == '\t') t++;
        if (strncmp(t, "#define MAX_SETTINGS_CTRLS", 26) == 0) {
            cap = atoi(t + 26);
        } else if (strncmp(t, "/*", 2) != 0 && *t != '*' && strncmp(t, "//", 2) != 0) {
            /* Creation sites pass the window data as `nd`; the helpers'
             * own `d` calls (inside dbg_add) are not registrations. */
            count += sl_count_in(t, "add_ctrl(nd,");
            int dbg = sl_count_in(t, "dbg_add(nd,");
            if (dbg && strstr(t, "SDBG_LEVEL_RENDER + cat"))
                count += dbg * (int)DLOG_CAT_COUNT;   /* the per-category loop */
            else
                count += dbg;
        }
        line = nl ? nl + 1 : NULL;
    }
    free(src);
    ASSERT_TRUE(cap > 0);
    ASSERT_TRUE(count > 0);
    if (count > cap - SETTINGS_CTRL_MARGIN)
        printf("  Settings registers %d controls; MAX_SETTINGS_CTRLS is %d "
               "(needs a margin of %d)\n", count, cap, SETTINGS_CTRL_MARGIN);
    ASSERT_TRUE(count <= cap - SETTINGS_CTRL_MARGIN);
    TEST_END();
}

int test_sl_scroll_clamp_zero_max(void) {
    TEST_BEGIN();
    ASSERT_EQ(settings_scroll_clamp(0, 0), 0);
    ASSERT_EQ(settings_scroll_clamp(50, 0), 0);
    ASSERT_EQ(settings_scroll_clamp(-50, 0), 0);
    TEST_END();
}

/* ---- settings_initial_placement ---- */

int test_sl_initial_1080p_fits_behaviour(void) {
    TEST_BEGIN();
    SettingsMetrics m; settings_metrics_init(&m, 96);
    int cw = 0, ch = 0, wx = 0, wy = 0;
    settings_initial_placement(&m, 22, 0, 0, 1920, 1032, 16, 39, &cw, &ch, &wx, &wy);
    ASSERT_EQ(cw, 760);
    ASSERT_EQ(ch, 744);
    ASSERT_EQ(wx, (1920 - 776) / 2);
    ASSERT_EQ(wy, (1032 - 783) / 2);
    TEST_END();
}

int test_sl_initial_scroll_expectations(void) {
    TEST_BEGIN();
    SettingsMetrics m; settings_metrics_init(&m, 96);
    int cw = 0, ch = 0, wx = 0, wy = 0;
    settings_initial_placement(&m, 22, 0, 0, 1920, 1032, 16, 39, &cw, &ch, &wx, &wy);
    ASSERT_EQ(settings_page_height(22, &m), 688);
    ASSERT_EQ(settings_page_height(21, &m), 658);
    ASSERT_EQ(settings_scroll_max(ch - m.btnbar_h, settings_page_height(22, &m)), 0);
    ASSERT_EQ(settings_scroll_max(688, settings_page_height(21, &m)), 0);
    TEST_END();
}

int test_sl_initial_follows_row_count(void) {
    TEST_BEGIN();
    SettingsMetrics m; settings_metrics_init(&m, 96);
    int cw = 0, ch = 0, wx = 0, wy = 0;
    settings_initial_placement(&m, 17, 0, 0, 1920, 1032, 16, 39, &cw, &ch, &wx, &wy);
    ASSERT_EQ(ch, 594);
    TEST_END();
}

int test_sl_initial_laptop_height(void) {
    TEST_BEGIN();
    SettingsMetrics m; settings_metrics_init(&m, 96);
    int cw = 0, ch = 0, wx = 0, wy = 0;
    settings_initial_placement(&m, 22, 0, 0, 1366, 728, 16, 39, &cw, &ch, &wx, &wy);
    ASSERT_EQ(ch, 641);
    ASSERT_EQ(settings_scroll_max(641 - m.btnbar_h, 688), 103);
    TEST_END();
}

int test_sl_initial_tiny_work_area(void) {
    TEST_BEGIN();
    SettingsMetrics m; settings_metrics_init(&m, 96);
    int cw = 0, ch = 0, wx = 0, wy = 0;
    settings_initial_placement(&m, 22, 0, 0, 640, 400, 16, 39, &cw, &ch, &wx, &wy);
    ASSERT_EQ(cw, m.min_w);
    ASSERT_EQ(cw, 620);
    /* the floor is the nav list plus the button bar, which outgrew the 420 base */
    ASSERT_TRUE(m.min_h >= 420);
    ASSERT_EQ(m.min_h, m.pad + settings_nav_list_h(&m) + m.btnbar_h);
    /* ... but the 400 px work area caps it: the window fits, nav list scrolls */
    ASSERT_TRUE(m.min_h > 400 - 39);
    ASSERT_EQ(ch, 400 - 39);
    ASSERT_EQ(wx, (640 - (m.min_w + 16)) / 2);
    ASSERT_EQ(wy, 0);
    TEST_END();
}

/* A short work area (768 px at 150%, 1080 px at 200%): the window fits it, the
 * button bar is on screen, and the capped minimum track size agrees. */
int test_sl_small_work_area_fits_with_button_bar(void) {
    TEST_BEGIN();
    static const struct { int dpi, work_w, work_h; } cases[] = {
        { 144, 1366, 768 }, { 192, 1920, 1080 }, { 96, 640, 400 }, { 144, 800, 600 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        SettingsMetrics m; settings_metrics_init(&m, cases[i].dpi);
        int ncw = ns_scale(16, cases[i].dpi), nch = ns_scale(39, cases[i].dpi);
        int cw = 0, ch = 0, wx = 0, wy = 0;
        settings_initial_placement(&m, 22, 0, 0, cases[i].work_w, cases[i].work_h,
                                   ncw, nch, &cw, &ch, &wx, &wy);
        ASSERT_TRUE(ch + nch <= cases[i].work_h);
        ASSERT_TRUE(cw + ncw <= cases[i].work_w);
        ASSERT_TRUE(wy >= 0 && wy + ch + nch <= cases[i].work_h);
        SettingsRect nav, content, buttons;
        settings_layout_regions(cw, ch, &m, &nav, &content, &buttons);
        ASSERT_TRUE(buttons.y + buttons.h == ch);          /* the bar is on screen */
        ASSERT_TRUE(nav.h > 0 && content.h > 0);
        int mw = 0, mh = 0;
        settings_min_window_size_capped(&m, ncw, nch, cases[i].work_w, cases[i].work_h,
                                        &mw, &mh);
        ASSERT_TRUE(mw <= cases[i].work_w && mh <= cases[i].work_h);
        ASSERT_TRUE(mh >= m.btnbar_h + nch);
        ASSERT_TRUE(mh <= m.min_h + nch);
        /* a roomy work area leaves the plain floor untouched */
        settings_min_window_size_capped(&m, ncw, nch, 100000, 100000, &mw, &mh);
        ASSERT_EQ(mh, m.min_h + nch);
        ASSERT_EQ(mw, m.min_w + ncw);
        settings_min_window_size_capped(&m, ncw, nch, 0, 0, &mw, &mh);   /* unknown: uncapped */
        ASSERT_EQ(mh, m.min_h + nch);
    }
    settings_min_window_size_capped(NULL, 1, 1, 1, 1, NULL, NULL);
    TEST_END();
}

int test_sl_initial_narrow_clamps_width(void) {
    TEST_BEGIN();
    SettingsMetrics m; settings_metrics_init(&m, 96);
    int cw = 0, ch = 0, wx = 0, wy = 0;
    settings_initial_placement(&m, 22, 0, 0, 700, 1032, 16, 39, &cw, &ch, &wx, &wy);
    ASSERT_EQ(cw, 700 - 16 - 48);
    TEST_END();
}

int test_sl_initial_144dpi_capped(void) {
    TEST_BEGIN();
    SettingsMetrics m; settings_metrics_init(&m, 144);
    int cw = 0, ch = 0, wx = 0, wy = 0;
    settings_initial_placement(&m, 22, 0, 0, 1920, 1008, 24, 57, &cw, &ch, &wx, &wy);
    ASSERT_EQ(ch, 879);
    ASSERT_TRUE(wx >= 0);
    ASSERT_TRUE(wy >= 0);
    ASSERT_TRUE(wx + cw + 24 <= 1920);
    ASSERT_TRUE(wy + ch + 57 <= 1008);
    TEST_END();
}

int test_sl_initial_negative_origin(void) {
    TEST_BEGIN();
    SettingsMetrics m; settings_metrics_init(&m, 96);
    int cw = 0, ch = 0, wx = 0, wy = 0;
    settings_initial_placement(&m, 22, -1920, -200, 1920, 1032, 16, 39, &cw, &ch, &wx, &wy);
    ASSERT_TRUE(wx >= -1920);
    ASSERT_TRUE(wx + cw + 16 <= 0);
    ASSERT_TRUE(wy >= -200);
    ASSERT_TRUE(wy + ch + 39 <= 832);
    ASSERT_EQ(wx, -1348);
    ASSERT_EQ(wy, -76);
    TEST_END();
}

/* ---- A DPI change (WM_DPICHANGED): the same layout at 96/120/144/192 ---- */

static const int k_dpis[] = { 96, 120, 144, 192 };
#define N_DPIS ((int)(sizeof(k_dpis) / sizeof(k_dpis[0])))

int test_sl_dpi_metrics_scale_with_dpi(void) {
    TEST_BEGIN();
    for (int i = 0; i < N_DPIS; i++) {
        SettingsMetrics m;
        settings_metrics_init(&m, k_dpis[i]);
        ASSERT_EQ(m.dpi, k_dpis[i]);
        ASSERT_EQ(m.nav_w, ns_scale(168, k_dpis[i]));
        ASSERT_EQ(m.label_w, ns_scale(168, k_dpis[i]));
        ASSERT_EQ(m.row_h, ns_scale(30, k_dpis[i]));
        ASSERT_EQ(m.min_w, ns_scale(620, k_dpis[i]));
        /* A row's control always fits in its row, at every scale. */
        ASSERT_TRUE(m.ctrl_h <= m.row_h);
        ASSERT_TRUE(m.btn_h <= m.btnbar_h);
    }
    TEST_END();
}

int test_sl_dpi_min_size_scales(void) {
    TEST_BEGIN();
    SettingsMetrics prev;
    settings_metrics_init(&prev, 96);
    for (int i = 1; i < N_DPIS; i++) {
        SettingsMetrics m;
        settings_metrics_init(&m, k_dpis[i]);
        ASSERT_TRUE(m.min_w > prev.min_w);
        ASSERT_TRUE(m.min_h > prev.min_h);
        /* The scale is the DPI ratio, to within a pixel of rounding. */
        int want_w = 620 * k_dpis[i] / 96;
        ASSERT_TRUE(m.min_w >= want_w - 1 && m.min_w <= want_w + 1);
        prev = m;
    }
    TEST_END();
}

int test_sl_dpi_min_window_adds_the_frame(void) {
    TEST_BEGIN();
    for (int i = 0; i < N_DPIS; i++) {
        SettingsMetrics m;
        settings_metrics_init(&m, k_dpis[i]);
        int w = 0, h = 0;
        settings_min_window_size(&m, ns_scale(16, k_dpis[i]),
                                 ns_scale(39, k_dpis[i]), &w, &h);
        ASSERT_EQ(w, m.min_w + ns_scale(16, k_dpis[i]));
        ASSERT_EQ(h, m.min_h + ns_scale(39, k_dpis[i]));
    }
    int w = 7, h = 7;
    settings_min_window_size(NULL, 1, 1, &w, &h);
    ASSERT_EQ(w, 7);                      /* a NULL metrics writes nothing */
    settings_min_window_size(NULL, 1, 1, NULL, NULL);   /* and nulls are safe */
    TEST_END();
}

int test_sl_dpi_min_size_regions_dont_overlap(void) {
    TEST_BEGIN();
    for (int i = 0; i < N_DPIS; i++) {
        SettingsMetrics m;
        settings_metrics_init(&m, k_dpis[i]);
        SettingsRect nav, content, buttons;
        settings_layout_regions(m.min_w, m.min_h, &m, &nav, &content, &buttons);
        ASSERT_EQ(nav.x + nav.w, content.x);              /* side by side   */
        ASSERT_EQ(content.x + content.w, m.min_w);        /* no clipping    */
        ASSERT_EQ(nav.y + nav.h, buttons.y);              /* nav above bar  */
        ASSERT_EQ(content.y + content.h, buttons.y);
        ASSERT_EQ(buttons.y + buttons.h, m.min_h);
        ASSERT_TRUE(content.w > m.label_w + m.gap + 2 * m.pad);  /* a control fits */
        /* The Save/Cancel pair and the footer fit the bar. */
        ASSERT_TRUE(2 * m.btn_w + m.gap + 2 * m.pad < buttons.w);
    }
    TEST_END();
}

int test_sl_dpi_rows_stay_inside_the_page(void) {
    TEST_BEGIN();
    for (int i = 0; i < N_DPIS; i++) {
        SettingsMetrics m;
        settings_metrics_init(&m, k_dpis[i]);
        SettingsRect nav, content, buttons;
        settings_layout_regions(m.min_w, m.min_h, &m, &nav, &content, &buttons);
        for (int row = 0; row < 20; row++) {
            SettingsRect l, c;
            settings_row_rects(row, content.w, 0, 0, &m, &l, &c);
            ASSERT_TRUE(l.x >= 0 && c.x >= l.x + l.w);      /* no overlap   */
            ASSERT_TRUE(c.x + c.w <= content.w);            /* no clipping  */
            ASSERT_TRUE(l.y == c.y && c.h <= m.row_h);
        }
    }
    TEST_END();
}

int test_sl_scroll_rescale(void) {
    TEST_BEGIN();
    ASSERT_EQ(settings_scroll_rescale(0, 96, 192), 0);
    ASSERT_EQ(settings_scroll_rescale(100, 96, 192), 200);
    ASSERT_EQ(settings_scroll_rescale(200, 192, 96), 100);
    ASSERT_EQ(settings_scroll_rescale(100, 96, 144), 150);
    ASSERT_EQ(settings_scroll_rescale(100, 120, 120), 100);
    ASSERT_EQ(settings_scroll_rescale(-5, 96, 192), 0);        /* never negative */
    ASSERT_EQ(settings_scroll_rescale(100, 0, 192), 100);      /* bad dpi: unchanged */
    ASSERT_EQ(settings_scroll_rescale(100, 96, 0), 100);
    /* There and back again returns to within a pixel. */
    int there = settings_scroll_rescale(333, 96, 120);
    int back = settings_scroll_rescale(there, 120, 96);
    ASSERT_TRUE(back >= 332 && back <= 334);
    TEST_END();
}

/* ---- Row layout: no row's content past the page at the minimum width ---- */

/* The widest case the dialog has: the page scrolls, so the scrollbar's 14 px
 * come off the width as well. */
#define TEST_CSB_W 14

static int usable_at_min(const SettingsMetrics *m)
{
    SettingsRect nav, content, buttons;
    settings_layout_regions(m->min_w, m->min_h, m, &nav, &content, &buttons);
    return content.w - 1 - TEST_CSB_W;   /* the page host is inset by 1 */
}

int test_sl_row_layout_matches_plain_rects_when_it_fits(void) {
    TEST_BEGIN();
    SettingsMetrics m; settings_metrics_init(&m, 96);
    SettingsRowSpec sp = { 340, 260, 0, 0, 0 };   /* the Keep-at-most row */
    SettingsRowGeom g;
    settings_row_layout(&m, 3, 1000, 0, &sp, &g);
    ASSERT_EQ(g.ctrl.x, m.pad + m.label_w + m.gap);
    ASSERT_EQ(g.ctrl.w, 70);                       /* asked width, kept   */
    ASSERT_EQ(g.extra.x, g.ctrl.x + 70 + m.gap);
    ASSERT_EQ(g.extra.w, 260);
    SettingsRowSpec st = { 0, 84, 56, 0, 0 };     /* a stretched row     */
    settings_row_layout(&m, 3, 1000, 0, &st, &g);
    ASSERT_EQ(g.extra2.w, 56);
    ASSERT_EQ(g.extra2.x + g.extra2.w, 1000 - m.pad);
    ASSERT_EQ(g.extra.x + g.extra.w + m.gap, g.extra2.x);
    ASSERT_EQ(g.ctrl.x + g.ctrl.w + m.gap, g.extra.x);
    TEST_END();
}

int test_sl_row_layout_null_safe(void) {
    TEST_BEGIN();
    SettingsMetrics m; settings_metrics_init(&m, 96);
    SettingsRowSpec sp = { 0, 0, 0, 0, 0 };
    SettingsRowGeom g;
    settings_row_layout(NULL, 0, 500, 0, &sp, &g);
    settings_row_layout(&m, 0, 500, 0, NULL, &g);
    settings_row_layout(&m, 0, 500, 0, &sp, NULL);
    SettingsRowSpec out;
    ASSERT_EQ(settings_debug_slot_spec(-1, &out), 0);
    ASSERT_EQ(settings_debug_slot_spec(SDBG_COUNT, &out), 0);
    ASSERT_EQ(settings_debug_slot_spec(SDBG_NOTE, NULL), 0);
    ASSERT_EQ(settings_debug_slot_spec(SDBG_MAX_TOTAL, &out), 1);
    ASSERT_EQ(out.extra_w, 260);
    TEST_END();
}

static int debug_rows_fit_at(int dpi)
{
    SettingsMetrics m; settings_metrics_init(&m, dpi);
    int usable = usable_at_min(&m);
    SettingsDebugPos pos[SDBG_COUNT];
    (void)settings_debug_layout(1, pos);
    for (int s = 0; s < SDBG_COUNT; s++) {
        if (!pos[s].visible) continue;
        SettingsRowSpec sp;
        if (!settings_debug_slot_spec(s, &sp)) return 0;
        SettingsRowGeom g;
        settings_row_layout(&m, pos[s].row, usable, 0, &sp, &g);
        int right = usable - m.pad;
        if (g.ctrl.w <= 0) return 0;
        if (g.ctrl.x + g.ctrl.w > right) return 0;                 /* past the page */
        if (g.extra.w > 0 && g.extra.x + g.extra.w > right) return 0;
        if (g.extra2.w > 0 && g.extra2.x + g.extra2.w > right) return 0;
        if (g.extra.w > 0 && g.ctrl.x + g.ctrl.w > g.extra.x) return 0;   /* overlap */
        if (g.extra2.w > 0 && g.extra.w > 0 && g.extra.x + g.extra.w > g.extra2.x) return 0;
        if (!sp.full_w && g.label.x + g.label.w > g.ctrl.x) return 0;
    }
    return 1;
}

int test_sl_debug_rows_fit_at_min_width_96(void) {
    TEST_BEGIN();
    ASSERT_TRUE(debug_rows_fit_at(96));
    TEST_END();
}

int test_sl_debug_rows_fit_at_min_width_144(void) {
    TEST_BEGIN();
    ASSERT_TRUE(debug_rows_fit_at(144));
    TEST_END();
}

int test_sl_debug_rows_fit_at_min_width_120_and_192(void) {
    TEST_BEGIN();
    ASSERT_TRUE(debug_rows_fit_at(120));
    ASSERT_TRUE(debug_rows_fit_at(192));
    TEST_END();
}

int test_sl_debug_keep_at_most_edit_keeps_its_width(void) {
    TEST_BEGIN();
    /* At the minimum width the "using N MB" text gives way, not the edit. */
    int dpis[2] = { 96, 144 };
    for (int i = 0; i < 2; i++) {
        SettingsMetrics m; settings_metrics_init(&m, dpis[i]);
        SettingsRowSpec sp;
        ASSERT_EQ(settings_debug_slot_spec(SDBG_MAX_TOTAL, &sp), 1);
        SettingsRowGeom g;
        settings_row_layout(&m, 14, usable_at_min(&m), 0, &sp, &g);
        ASSERT_EQ(g.ctrl.w, ns_scale(70, dpis[i]));
        ASSERT_TRUE(g.extra.w > ns_scale(100, dpis[i]));   /* the text still has room */
        ASSERT_TRUE(g.extra.w < ns_scale(260, dpis[i]));   /* and was the part cut    */
    }
    TEST_END();
}

int test_sl_row_layout_tiny_page_never_negative(void) {
    TEST_BEGIN();
    SettingsMetrics m; settings_metrics_init(&m, 96);
    SettingsRowSpec sp = { 340, 260, 0, 0, 0 };
    SettingsRowGeom g;
    settings_row_layout(&m, 1, 100, 0, &sp, &g);   /* narrower than the label column */
    ASSERT_TRUE(g.ctrl.w >= 0);
    ASSERT_TRUE(g.extra.w >= 0);
    TEST_END();
}

/* ---- Row kinds (Task 7) ---- */

static const int k_kind_dpis[] = { 96, 144, 192 };
#define KIND_NDPI 3

static SettingsPageRow row_of(SettingsRowKind k, int lines)
{
    SettingsPageRow r;
    memset(&r, 0, sizeof(r));
    r.kind = k;
    r.lines = lines;
    return r;
}

static int rect_is_zero(const SettingsRect *r)
{
    return r->x == 0 && r->y == 0 && r->w == 0 && r->h == 0;
}

int test_sl_metrics_have_the_grid_and_the_column_limits(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        ASSERT_EQ(m.label_min_w, ns_scale(96, d));
        ASSERT_EQ(m.ctrl_min_w, ns_scale(160, d));
        ASSERT_EQ(m.form_ctrl_h, ns_scale(SZ_CTRL_H, d));
        ASSERT_EQ(m.form_field_h, ns_scale(SZ_CTRL_H + 2 * SP_XS, d));
        ASSERT_EQ(m.form_check_h, ns_scale(SZ_CHECK + SP_XS, d));
    }
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    ASSERT_EQ(m.form_ctrl_h, 28);
    ASSERT_EQ(m.form_field_h, 36);
    ASSERT_EQ(m.form_check_h, 24);
    /* The old row path is untouched until the pages move over. */
    ASSERT_EQ(m.row_h, 30);
    ASSERT_EQ(m.ctrl_h, 22);
    TEST_END();
}

int test_sl_kind_heights_follow_the_grid(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        ASSERT_EQ(settings_kind_height(&m, SROW_TITLE, 1),
                  ns_scale(SZ_CTRL_H, d) + ns_scale(SZ_TAG_H, d));
        ASSERT_EQ(settings_kind_height(&m, SROW_SECTION, 1),
                  ns_scale(SP_XL, d) + ns_scale(SP_XL, d) + ns_scale(SP_SM, d));
        ASSERT_EQ(settings_kind_height(&m, SROW_FIELD, 1), m.form_field_h);
        ASSERT_EQ(settings_kind_height(&m, SROW_CHECK, 1), m.form_check_h);
        ASSERT_EQ(settings_kind_height(&m, SROW_WIDE, 1), m.form_field_h);
        ASSERT_EQ(settings_kind_height(&m, SROW_FIELD, 3), m.form_field_h + 2 * m.form_ctrl_h);
        ASSERT_EQ(settings_kind_height(&m, SROW_WIDE, 3), m.form_field_h + 2 * m.form_ctrl_h);
        ASSERT_EQ(settings_kind_height(&m, SROW_FIELD, 0), m.form_field_h);
        ASSERT_EQ(settings_kind_height(&m, SROW_FIELD, -4), m.form_field_h);
        ASSERT_EQ(settings_kind_height(&m, SROW_FIELD, 999),
                  m.form_field_h + (SROW_LINES_MAX - 1) * m.form_ctrl_h);
        /* A hint is one or two caption lines, a note one to four. */
        int h1 = settings_kind_height(&m, SROW_HINT, 1);
        int h2 = settings_kind_height(&m, SROW_HINT, 2);
        ASSERT_EQ(h2 - h1, ns_scale(SP_LG, d));
        ASSERT_EQ(settings_kind_height(&m, SROW_HINT, 5), h2);
        ASSERT_EQ(settings_kind_height(&m, SROW_HINT, 0), h1);
        ASSERT_TRUE(h1 > 0);
        int n1 = settings_kind_height(&m, SROW_NOTE, 1);
        ASSERT_EQ(n1, h1);
        ASSERT_EQ(settings_kind_height(&m, SROW_NOTE, 4) - n1, 3 * ns_scale(SP_LG, d));
        ASSERT_EQ(settings_kind_height(&m, SROW_NOTE, 9), settings_kind_height(&m, SROW_NOTE, 4));
        ASSERT_EQ(settings_kind_height(&m, SROW_NOTE, -1), n1);
        ASSERT_EQ(settings_kind_height(&m, SROW_KIND_COUNT, 1), 0);
        ASSERT_EQ(settings_kind_height(NULL, SROW_FIELD, 1), 0);
    }
    /* The mockup's grid at 96 dpi, measured at 1.5x: a 28 control in a 36 pitch,
     * a 24 checkbox pitch. */
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    ASSERT_EQ(settings_kind_height(&m, SROW_FIELD, 1), 36);
    ASSERT_EQ(settings_kind_height(&m, SROW_CHECK, 1), 24);
    ASSERT_EQ(settings_kind_height(&m, SROW_FIELD, 4), 36 + 3 * 28);
    TEST_END();
}

int test_sl_kind_field_label_column_and_control_column(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        SettingsPageRow rows[1] = { row_of(SROW_FIELD, 1) };
        int usable = ns_scale(560, d);
        SettingsRowGeom g;
        settings_page_row_geom(&m, rows, 1, 0, usable, 0, &g);
        ASSERT_EQ(g.label.x, m.pad);
        ASSERT_EQ(g.label.w, m.label_w);
        /* The label box ends one gap short of the control column. */
        ASSERT_EQ(g.label.x + g.label.w + m.gap, g.ctrl.x);
        ASSERT_EQ(g.ctrl.x + g.ctrl.w, usable - m.pad);
        ASSERT_EQ(g.ctrl.h, m.form_ctrl_h);
        ASSERT_EQ(g.label.h, m.form_ctrl_h);
        ASSERT_EQ(g.label.y, g.ctrl.y);
        /* Centred in the field pitch below the page's top pad: SP_XS each side. */
        ASSERT_EQ(g.ctrl.y, m.pad + (m.form_field_h - m.form_ctrl_h) / 2);
        ASSERT_EQ(g.ctrl.y - m.pad, ns_scale(SP_XS, d));
        ASSERT_TRUE(rect_is_zero(&g.rule));
        ASSERT_TRUE(rect_is_zero(&g.extra));
        /* The scroll offset moves the row up. */
        SettingsRowGeom s;
        settings_page_row_geom(&m, rows, 1, 0, usable, 7, &s);
        ASSERT_EQ(s.ctrl.y, g.ctrl.y - 7);
        ASSERT_EQ(s.ctrl.x, g.ctrl.x);
    }
    TEST_END();
}

int test_sl_kind_field_pitch_and_companions_on_the_grid(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 120);
    SettingsPageRow rows[3] = { row_of(SROW_FIELD, 1), row_of(SROW_FIELD, 1), row_of(SROW_FIELD, 1) };
    rows[1].spec.ctrl_w = 300;
    rows[1].spec.extra_w = 80;
    rows[2].spec.extra2_w = 40;
    rows[2].spec.extra_w = 60;
    SettingsRowGeom g[3];
    for (int r = 0; r < 3; r++) {
        settings_page_row_geom(&m, rows, 3, r, 700, 5, &g[r]);
        ASSERT_EQ(g[r].ctrl.h, m.form_ctrl_h);
        if (r > 0) ASSERT_EQ(g[r].ctrl.y - g[r - 1].ctrl.y, m.form_field_h);
    }
    /* A companion sits level with the control and is as tall. */
    ASSERT_EQ(g[1].extra.y, g[1].ctrl.y);
    ASSERT_EQ(g[1].extra.h, m.form_ctrl_h);
    ASSERT_TRUE(g[1].extra.w > 0);
    ASSERT_EQ(g[2].extra2.h, m.form_ctrl_h);
    ASSERT_TRUE(g[2].extra2.x > g[2].extra.x);
    ASSERT_TRUE(rect_is_zero(&g[0].extra) && rect_is_zero(&g[0].extra2));
    TEST_END();
}

int test_sl_kind_check_sits_in_the_control_column(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        SettingsPageRow rows[3] = { row_of(SROW_FIELD, 1), row_of(SROW_CHECK, 1),
                                    row_of(SROW_CHECK, 1) };
        int usable = ns_scale(560, d);
        SettingsRowGeom f, c, c2;
        settings_page_row_geom(&m, rows, 3, 0, usable, 0, &f);
        settings_page_row_geom(&m, rows, 3, 1, usable, 0, &c);
        settings_page_row_geom(&m, rows, 3, 2, usable, 0, &c2);
        ASSERT_EQ(c.ctrl.x, f.ctrl.x);
        ASSERT_EQ(c.ctrl.w, f.ctrl.w);
        ASSERT_EQ(c.ctrl.h, ns_scale(SZ_CHECK, d));
        ASSERT_TRUE(rect_is_zero(&c.label));
        ASSERT_TRUE(rect_is_zero(&c.rule));
        ASSERT_TRUE(rect_is_zero(&c.extra));
        /* The box is at the top of its pitch, which follows the field's. */
        ASSERT_EQ(c.ctrl.y, m.pad + m.form_field_h);
        ASSERT_EQ(c2.ctrl.y - c.ctrl.y, m.form_check_h);
        ASSERT_EQ(m.form_check_h - c.ctrl.h, ns_scale(SP_XS, d));
    }
    TEST_END();
}

int test_sl_kind_hint_is_sp_xs_under_its_control(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        for (int lines = 1; lines <= 2; lines++) {
            SettingsPageRow rows[3] = { row_of(SROW_FIELD, 1), row_of(SROW_HINT, lines),
                                        row_of(SROW_FIELD, 1) };
            int usable = ns_scale(560, d);
            SettingsRowGeom f, h, next;
            settings_page_row_geom(&m, rows, 3, 0, usable, 0, &f);
            settings_page_row_geom(&m, rows, 3, 1, usable, 0, &h);
            settings_page_row_geom(&m, rows, 3, 2, usable, 0, &next);
            ASSERT_EQ(h.ctrl.y - (f.ctrl.y + f.ctrl.h), ns_scale(SP_XS, d));
            ASSERT_EQ(h.ctrl.x, f.ctrl.x);
            ASSERT_EQ(h.ctrl.w, f.ctrl.w);
            ASSERT_EQ(h.ctrl.h, lines * ns_scale(SP_LG, d));
            ASSERT_TRUE(rect_is_zero(&h.label));
            /* The next row's control keeps its own padding below the hint. */
            ASSERT_TRUE(next.ctrl.y >= h.ctrl.y + h.ctrl.h);
        }
    }
    TEST_END();
}

int test_sl_kind_hint_under_a_tall_field_a_check_and_a_wide_row(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        int sp = ns_scale(SP_XS, d);
        SettingsPageRow rows[8] = { row_of(SROW_FIELD, 4), row_of(SROW_HINT, 1),
                                    row_of(SROW_CHECK, 1), row_of(SROW_HINT, 2),
                                    row_of(SROW_WIDE, 3), row_of(SROW_HINT, 1),
                                    row_of(SROW_NOTE, 3), row_of(SROW_FIELD, 1) };
        int usable = ns_scale(640, d);
        SettingsRowGeom g[8];
        for (int r = 0; r < 8; r++) settings_page_row_geom(&m, rows, 8, r, usable, 0, &g[r]);
        ASSERT_EQ(g[1].ctrl.y - (g[0].ctrl.y + g[0].ctrl.h), sp);
        ASSERT_EQ(g[3].ctrl.y - (g[2].ctrl.y + g[2].ctrl.h), sp);
        ASSERT_EQ(g[5].ctrl.y - (g[4].ctrl.y + g[4].ctrl.h), sp);
        /* Under a field or a check: the control column. */
        ASSERT_EQ(g[1].ctrl.x, g[0].ctrl.x);
        ASSERT_EQ(g[3].ctrl.x, g[2].ctrl.x);
        /* Under a wide row there is no label column: from the pad, full width,
         * and a note stacked after that hint keeps to the same place. */
        ASSERT_EQ(g[5].ctrl.x, m.pad);
        ASSERT_EQ(g[5].ctrl.w, usable - 2 * m.pad);
        ASSERT_EQ(g[6].ctrl.x, m.pad);
        ASSERT_EQ(g[6].ctrl.w, usable - 2 * m.pad);
        ASSERT_EQ(g[6].ctrl.y, g[5].ctrl.y + g[5].ctrl.h + sp);
    }
    /* A hint with no owner (first row, or after a section) is as under a field. */
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    SettingsPageRow rows[3] = { row_of(SROW_HINT, 1), row_of(SROW_SECTION, 1), row_of(SROW_HINT, 1) };
    SettingsRowGeom a, b;
    settings_page_row_geom(&m, rows, 3, 0, 560, 0, &a);
    settings_page_row_geom(&m, rows, 3, 2, 560, 0, &b);
    ASSERT_EQ(a.ctrl.x, m.pad + m.label_w + m.gap);
    ASSERT_EQ(b.ctrl.x, a.ctrl.x);
    TEST_END();
}

int test_sl_kind_note_is_a_caption_of_up_to_four_lines(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        for (int lines = 1; lines <= 4; lines++) {
            SettingsPageRow rows[3] = { row_of(SROW_CHECK, 1), row_of(SROW_NOTE, lines),
                                        row_of(SROW_FIELD, 1) };
            int usable = ns_scale(560, d);
            SettingsRowGeom c, n, next;
            settings_page_row_geom(&m, rows, 3, 0, usable, 0, &c);
            settings_page_row_geom(&m, rows, 3, 1, usable, 0, &n);
            settings_page_row_geom(&m, rows, 3, 2, usable, 0, &next);
            ASSERT_EQ(n.ctrl.x, c.ctrl.x);
            ASSERT_EQ(n.ctrl.w, c.ctrl.w);
            ASSERT_EQ(n.ctrl.h, lines * ns_scale(SP_LG, d));
            ASSERT_EQ(n.ctrl.y - (c.ctrl.y + c.ctrl.h), ns_scale(SP_XS, d));
            ASSERT_TRUE(n.ctrl.y + n.ctrl.h <= next.ctrl.y);
            ASSERT_TRUE(rect_is_zero(&n.label) && rect_is_zero(&n.rule));
        }
        /* The warning flag is the painter's: geometry is the same. */
        SettingsPageRow rows[2] = { row_of(SROW_CHECK, 1), row_of(SROW_NOTE, 2) };
        SettingsRowGeom plain, warn;
        settings_page_row_geom(&m, rows, 2, 1, 600, 0, &plain);
        rows[1].flags = SROW_F_WARN;
        settings_page_row_geom(&m, rows, 2, 1, 600, 0, &warn);
        ASSERT_EQ(plain.ctrl.x, warn.ctrl.x);
        ASSERT_EQ(plain.ctrl.y, warn.ctrl.y);
        ASSERT_EQ(plain.ctrl.w, warn.ctrl.w);
        ASSERT_EQ(plain.ctrl.h, warn.ctrl.h);
    }
    TEST_END();
}

int test_sl_kind_unused_rects_are_all_zero(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        SettingsPageRow rows[8] = { row_of(SROW_TITLE, 1), row_of(SROW_SECTION, 1),
                                    row_of(SROW_FIELD, 1), row_of(SROW_CHECK, 1),
                                    row_of(SROW_HINT, 1), row_of(SROW_WIDE, 2),
                                    row_of(SROW_NOTE, 2), row_of(SROW_FIELD, 3) };
        /* Which of label, ctrl, extra, extra2, rule each kind uses. */
        static const int used[8][5] = {
            { 1, 1, 0, 0, 0 }, { 1, 0, 0, 0, 1 }, { 1, 1, 0, 0, 0 }, { 0, 1, 0, 0, 0 },
            { 0, 1, 0, 0, 0 }, { 0, 1, 0, 0, 0 }, { 0, 1, 0, 0, 0 }, { 1, 1, 0, 0, 0 } };
        for (int r = 0; r < 8; r++) {
            SettingsRowGeom g;
            memset(&g, 0x5a, sizeof(g));
            settings_page_row_geom(&m, rows, 8, r, ns_scale(600, d), 11, &g);
            const SettingsRect *rs[5] = { &g.label, &g.ctrl, &g.extra, &g.extra2, &g.rule };
            for (int k = 0; k < 5; k++) {
                if (used[r][k]) {
                    ASSERT_TRUE(rs[k]->w > 0 && rs[k]->h > 0);
                } else {
                    ASSERT_TRUE(rect_is_zero(rs[k]));
                }
            }
        }
    }
    TEST_END();
}

int test_sl_kind_section_spacing_and_rule(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        SettingsPageRow rows[3] = { row_of(SROW_FIELD, 1), row_of(SROW_SECTION, 1),
                                    row_of(SROW_FIELD, 1) };
        int usable = ns_scale(560, d);
        SettingsRowGeom s, before, after;
        settings_page_row_geom(&m, rows, 3, 0, usable, 0, &before);
        settings_page_row_geom(&m, rows, 3, 1, usable, 0, &s);
        settings_page_row_geom(&m, rows, 3, 2, usable, 0, &after);
        int slot_top = settings_page_row_top(&m, rows, 3, 1);
        /* SP_XL above the heading, SP_SM below it. */
        ASSERT_EQ(s.label.y - slot_top, ns_scale(SP_XL, d));
        ASSERT_EQ(settings_page_row_top(&m, rows, 3, 2) - (s.label.y + s.label.h),
                  ns_scale(SP_SM, d));
        ASSERT_EQ(s.label.x, m.pad);
        ASSERT_EQ(s.label.w, usable - 2 * m.pad);
        /* The rule: a hairline across the page, level with the heading's middle. */
        ASSERT_EQ(s.rule.h, STROKE_HAIRLINE);
        ASSERT_EQ(s.rule.x, m.pad);
        ASSERT_EQ(s.rule.w, usable - 2 * m.pad);
        ASSERT_TRUE(s.rule.y >= s.label.y && s.rule.y + s.rule.h <= s.label.y + s.label.h);
        ASSERT_TRUE(s.rule.y - s.label.y <= s.label.h / 2);
        ASSERT_TRUE(s.label.y + s.label.h - (s.rule.y + s.rule.h) <= s.label.h / 2 + 1);
        ASSERT_TRUE(rect_is_zero(&s.ctrl) && rect_is_zero(&s.extra));
        /* The row after it starts below the heading. */
        ASSERT_TRUE(after.ctrl.y > s.label.y + s.label.h);
        ASSERT_TRUE(before.ctrl.y + before.ctrl.h < s.label.y);
    }
    TEST_END();
}

int test_sl_section_rule_starts_after_the_heading_text(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        SettingsPageRow rows[1] = { row_of(SROW_SECTION, 1) };
        int usable = ns_scale(560, d);
        SettingsRowGeom s;
        settings_page_row_geom(&m, rows, 1, 0, usable, 0, &s);
        int tw = ns_scale(70, d);
        int x = settings_section_rule_x(&m, &s, tw);
        ASSERT_EQ(x, s.label.x + tw + ns_scale(SP_SM, d));
        ASSERT_TRUE(x > s.rule.x && x < s.rule.x + s.rule.w);
        /* No text: just the gap. Negative width counts as none. */
        ASSERT_EQ(settings_section_rule_x(&m, &s, 0), s.label.x + ns_scale(SP_SM, d));
        ASSERT_EQ(settings_section_rule_x(&m, &s, -50), s.label.x + ns_scale(SP_SM, d));
        /* Text wider than the page: the rule is empty at its right end, never
         * negative. */
        ASSERT_EQ(settings_section_rule_x(&m, &s, usable * 3), s.rule.x + s.rule.w);
    }
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    SettingsRowGeom g;
    memset(&g, 0, sizeof(g));
    ASSERT_EQ(settings_section_rule_x(NULL, &g, 10), 0);
    ASSERT_EQ(settings_section_rule_x(&m, NULL, 10), 0);
    TEST_END();
}

int test_sl_kind_title_has_heading_and_subtitle(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        SettingsPageRow rows[2] = { row_of(SROW_TITLE, 1), row_of(SROW_SECTION, 1) };
        int usable = ns_scale(560, d);
        SettingsRowGeom t, s;
        settings_page_row_geom(&m, rows, 2, 0, usable, 0, &t);
        settings_page_row_geom(&m, rows, 2, 1, usable, 0, &s);
        ASSERT_EQ(t.label.x, m.pad);
        ASSERT_EQ(t.label.y, m.pad);
        ASSERT_EQ(t.label.w, usable - 2 * m.pad);
        ASSERT_EQ(t.label.h, ns_scale(SZ_CTRL_H, d));
        ASSERT_EQ(t.ctrl.x, m.pad);
        ASSERT_EQ(t.ctrl.y, t.label.y + t.label.h);
        ASSERT_EQ(t.ctrl.h, ns_scale(SZ_TAG_H, d));
        ASSERT_TRUE(rect_is_zero(&t.rule));
        /* A section straight after the title still has SP_XL above it. */
        ASSERT_EQ(s.label.y - (t.ctrl.y + t.ctrl.h), ns_scale(SP_XL, d));
    }
    TEST_END();
}

int test_sl_kind_wide_and_multiline_rows(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        SettingsPageRow rows[2] = { row_of(SROW_WIDE, 3), row_of(SROW_FIELD, 4) };
        int usable = ns_scale(560, d);
        SettingsRowGeom w, f;
        settings_page_row_geom(&m, rows, 2, 0, usable, 0, &w);
        settings_page_row_geom(&m, rows, 2, 1, usable, 0, &f);
        /* Wide: no label, across the page, in SZ_CTRL_H line units. */
        ASSERT_TRUE(rect_is_zero(&w.label));
        ASSERT_EQ(w.ctrl.x, m.pad);
        ASSERT_EQ(w.ctrl.x + w.ctrl.w, usable - m.pad);
        ASSERT_EQ(w.ctrl.h, 3 * m.form_ctrl_h);
        ASSERT_EQ(w.ctrl.y, m.pad + (m.form_field_h - m.form_ctrl_h) / 2);
        ASSERT_EQ(settings_kind_height(&m, SROW_WIDE, 3), m.form_field_h + 2 * m.form_ctrl_h);
        /* A multi-line edit stays in the control column; its label is level
         * with the edit's first line. */
        ASSERT_EQ(f.ctrl.x, m.pad + m.label_w + m.gap);
        ASSERT_EQ(f.ctrl.h, 4 * m.form_ctrl_h);
        ASSERT_EQ(f.label.y, f.ctrl.y);
        ASSERT_EQ(f.label.h, m.form_ctrl_h);
        /* SP_XS below the last line, inside its slot. */
        ASSERT_EQ(settings_page_row_top(&m, rows, 2, 2) - (f.ctrl.y + f.ctrl.h), ns_scale(SP_XS, d));
    }
    TEST_END();
}

int test_sl_stretch_lines_fill_the_leftover_height(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        SettingsPageRow rows[4] = { row_of(SROW_TITLE, 1), row_of(SROW_FIELD, 1),
                                    row_of(SROW_WIDE, 3), row_of(SROW_HINT, 1) };
        int base = settings_page_rows_height(&m, rows, 4);
        /* No room to spare, or less: the row keeps its own lines (the page scrolls). */
        ASSERT_EQ(settings_page_stretch_lines(&m, rows, 4, base, 2), 3);
        ASSERT_EQ(settings_page_stretch_lines(&m, rows, 4, base - 50, 2), 3);
        ASSERT_EQ(settings_page_stretch_lines(&m, rows, 4, 0, 2), 3);
        /* Just short of one more line: no change; with one more line's room: +1. */
        ASSERT_EQ(settings_page_stretch_lines(&m, rows, 4, base + m.form_ctrl_h - 1, 2), 3);
        ASSERT_EQ(settings_page_stretch_lines(&m, rows, 4, base + m.form_ctrl_h, 2), 4);
        /* The result fills the room without overflowing it. */
        for (int extra = 0; extra < 6 * m.form_ctrl_h; extra += 7) {
            int avail = base + extra;
            rows[2].lines = 3;
            int n = settings_page_stretch_lines(&m, rows, 4, avail, 2);
            rows[2].lines = n;
            int h = settings_page_rows_height(&m, rows, 4);
            ASSERT_TRUE(h <= avail);
            ASSERT_TRUE(h + m.form_ctrl_h > avail);
        }
        /* A field can stretch as well. */
        rows[2].lines = 3;
        ASSERT_EQ(settings_page_stretch_lines(&m, rows, 4, base + 2 * m.form_ctrl_h, 1), 3);
        /* Clamped to SROW_LINES_MAX. */
        ASSERT_EQ(settings_page_stretch_lines(&m, rows, 4, base + 1000 * m.form_ctrl_h, 2),
                  SROW_LINES_MAX);
        /* Only a FIELD or a WIDE row stretches. */
        ASSERT_EQ(settings_page_stretch_lines(&m, rows, 4, base + 500, 0), 0);
        ASSERT_EQ(settings_page_stretch_lines(&m, rows, 4, base + 500, 3), 0);
        ASSERT_EQ(settings_page_stretch_lines(&m, rows, 4, base + 500, 4), 0);
        ASSERT_EQ(settings_page_stretch_lines(&m, rows, 4, base + 500, -1), 0);
        ASSERT_EQ(settings_page_stretch_lines(&m, NULL, 4, base + 500, 2), 0);
        ASSERT_EQ(settings_page_stretch_lines(NULL, rows, 4, base + 500, 2), 0);
    }
    TEST_END();
}

int test_sl_kind_page_height_is_the_sum(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        SettingsPageRow rows[8] = {
            row_of(SROW_TITLE, 1), row_of(SROW_SECTION, 1), row_of(SROW_FIELD, 1),
            row_of(SROW_HINT, 1), row_of(SROW_CHECK, 1), row_of(SROW_HINT, 2),
            row_of(SROW_WIDE, 2), row_of(SROW_NOTE, 3) };
        int sum = 0;
        for (int r = 0; r < 8; r++) {
            ASSERT_EQ(settings_page_row_top(&m, rows, 8, r), m.pad + sum);
            sum += settings_kind_height(&m, rows[r].kind, rows[r].lines);
        }
        ASSERT_EQ(settings_page_row_top(&m, rows, 8, 8), m.pad + sum);
        ASSERT_EQ(settings_page_rows_height(&m, rows, 8), 2 * m.pad + sum);
        /* Out-of-range indexes clamp; an empty page is just its padding. */
        ASSERT_EQ(settings_page_row_top(&m, rows, 8, 99), m.pad + sum);
        ASSERT_EQ(settings_page_row_top(&m, rows, 8, -3), m.pad);
        ASSERT_EQ(settings_page_rows_height(&m, rows, 0), 2 * m.pad);
        ASSERT_EQ(settings_page_rows_height(&m, NULL, 5), 2 * m.pad);
        ASSERT_EQ(settings_page_rows_height(NULL, rows, 8), 0);
    }
    /* The geometry scales: 192 dpi is twice 96. */
    SettingsMetrics a, b;
    settings_metrics_init(&a, 96);
    settings_metrics_init(&b, 192);
    SettingsPageRow rows[5] = { row_of(SROW_TITLE, 1), row_of(SROW_SECTION, 1),
                                row_of(SROW_FIELD, 1), row_of(SROW_CHECK, 1),
                                row_of(SROW_HINT, 2) };
    ASSERT_EQ(settings_page_rows_height(&b, rows, 5), 2 * settings_page_rows_height(&a, rows, 5));
    TEST_END();
}

int test_sl_kind_narrow_pages_shrink_the_label_column(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        int floor_w = m.label_min_w;
        int min_ctrl = m.ctrl_min_w;
        /* Roomy: the column keeps its width. */
        ASSERT_EQ(settings_label_col_w(&m, ns_scale(900, d)), m.label_w);
        int prev = m.label_w + 1;
        for (int w96 = 700; w96 >= 280; w96 -= 20) {
            int usable = ns_scale(w96, d);
            int lw = settings_label_col_w(&m, usable);
            ASSERT_TRUE(lw <= m.label_w);
            ASSERT_TRUE(lw >= floor_w);
            ASSERT_TRUE(lw <= prev);   /* narrower page, never a wider column */
            prev = lw;
            SettingsPageRow rows[7] = { row_of(SROW_TITLE, 1), row_of(SROW_SECTION, 1),
                                        row_of(SROW_FIELD, 1), row_of(SROW_CHECK, 1),
                                        row_of(SROW_HINT, 2), row_of(SROW_WIDE, 2),
                                        row_of(SROW_NOTE, 3) };
            for (int r = 0; r < 7; r++) {
                SettingsRowGeom g;
                settings_page_row_geom(&m, rows, 7, r, usable, 0, &g);
                SettingsRect rs[3] = { g.label, g.ctrl, g.rule };
                for (int k = 0; k < 3; k++) {
                    if (rs[k].w == 0) continue;
                    ASSERT_TRUE(rs[k].x >= m.pad);
                    ASSERT_TRUE(rs[k].x + rs[k].w <= usable - m.pad);
                }
            }
            SettingsRowGeom f;
            settings_page_row_geom(&m, rows, 7, 2, usable, 0, &f);
            ASSERT_EQ(f.label.w, lw);
            ASSERT_EQ(f.ctrl.x, m.pad + lw + m.gap);
            /* The control column keeps its floor while the label can give. */
            if (lw > floor_w) ASSERT_TRUE(f.ctrl.w >= min_ctrl);
        }
    }
    TEST_END();
}

int test_sl_kind_companions_stay_inside_the_page(void) {
    TEST_BEGIN();
    for (int i = 0; i < KIND_NDPI; i++) {
        int d = k_kind_dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        SettingsPageRow rows[1] = { row_of(SROW_FIELD, 1) };
        rows[0].spec.extra_w = 70;
        rows[0].spec.extra2_w = 70;
        for (int w96 = 700; w96 >= 360; w96 -= 40) {
            int usable = ns_scale(w96, d);
            SettingsRowGeom g;
            settings_page_row_geom(&m, rows, 1, 0, usable, 0, &g);
            ASSERT_TRUE(g.ctrl.x + g.ctrl.w <= usable - m.pad);
            ASSERT_TRUE(g.extra.w == 0 || g.extra.x + g.extra.w <= usable - m.pad);
            ASSERT_TRUE(g.extra2.w == 0 || g.extra2.x + g.extra2.w <= usable - m.pad);
        }
    }
    TEST_END();
}

/* Every text row's box holds a line of its font, at every DPI up to 192. */
int test_sl_kind_boxes_hold_their_fonts(void) {
    TEST_BEGIN();
    static const int dpis[] = { 96, 120, 144, 168, 192 };
    for (int i = 0; i < 5; i++) {
        int d = dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        SettingsPageRow rows[6] = { row_of(SROW_TITLE, 1), row_of(SROW_SECTION, 1),
                                    row_of(SROW_FIELD, 1), row_of(SROW_HINT, 2),
                                    row_of(SROW_CHECK, 1), row_of(SROW_NOTE, 4) };
        SettingsRowGeom g[6];
        for (int r = 0; r < 6; r++) settings_page_row_geom(&m, rows, 6, r, ns_scale(600, d), 0, &g[r]);
        ASSERT_TRUE(g[0].label.h >= ns_type_line_px(FONT_HEADING, d));
        ASSERT_TRUE(g[0].ctrl.h >= ns_type_line_px(FONT_BODY, d));       /* the subtitle */
        ASSERT_TRUE(g[1].label.h >= ns_type_line_px(FONT_TITLE, d));
        ASSERT_TRUE(g[2].ctrl.h >= ns_type_line_px(FONT_BODY, d));
        ASSERT_TRUE(g[2].label.h >= ns_type_line_px(FONT_BODY, d));
        ASSERT_TRUE(g[4].ctrl.h >= ns_type_line_px(FONT_BODY, d));
        /* A hint or note is whole caption lines. */
        int cap = ns_type_line_px(FONT_CAPTION, d);
        ASSERT_TRUE(g[3].ctrl.h / 2 >= cap);
        ASSERT_EQ(g[3].ctrl.h % 2, 0);
        ASSERT_TRUE(g[5].ctrl.h / 4 >= cap);
        ASSERT_EQ(g[5].ctrl.h % 4, 0);
    }
    TEST_END();
}

int test_sl_kind_bad_arguments_write_nothing(void) {
    TEST_BEGIN();
    SettingsMetrics m;
    settings_metrics_init(&m, 96);
    SettingsPageRow rows[1] = { row_of(SROW_FIELD, 1) };
    SettingsRowGeom g;
    memset(&g, 0x5a, sizeof(g));
    settings_page_row_geom(&m, rows, 1, 1, 500, 0, &g);
    settings_page_row_geom(&m, rows, 1, -1, 500, 0, &g);
    settings_page_row_geom(&m, NULL, 1, 0, 500, 0, &g);
    settings_page_row_geom(NULL, rows, 1, 0, 500, 0, &g);
    ASSERT_EQ(g.ctrl.x, 0x5a5a5a5a);
    settings_page_row_geom(&m, rows, 1, 0, 500, 0, NULL);
    TEST_END();
}
