/* tests/test_settings_label_win.c -- Win32 test that, at the dialog's default
 * width, every Settings label fits where it is drawn, on one line, with 10%
 * to spare: a FIELD row's label in the right-aligned label column (a STATIC
 * wraps rather than clips, so a label wider than the column shows its tail cut
 * off: 150% scaling once showed "Commands as tool" with "calls:" lost), and a
 * CHECK row's text in the control column beside its box (ns_check ellipsises
 * it, which is the right thing only on a window narrower than the default).
 * The rows come from settings_page_defs, so a new setting is covered without
 * touching this file. Built only by `make wintest`. */

#ifdef _WIN32

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "test_framework.h"
#include "settings_help.h"
#include "settings_layout.h"
#include "settings_pages.h"
#include "custom_scrollbar.h"
#include "ns_scale.h"
#include "ns_font.h"

/* Width of `txt` in the body font that `dc` already holds. */
static int text_w(HDC dc, const char *txt)
{
    SIZE sz;
    if (!GetTextExtentPoint32A(dc, txt, (int)strlen(txt), &sz)) return 1 << 20;
    return (int)sz.cx;
}

/* Wine substitutes a narrower face than Segoe UI, so require 10% headroom
 * rather than a bare fit. */
static int fits(int text, int room)
{
    return text * 100 <= room * 90;
}

int test_settings_label_win_labels_fit_column(void)
{
    TEST_BEGIN();
    static const int dpis[] = {96, 144};
    HDC dc = GetDC(NULL);
    ASSERT_NOT_NULL(dc);
    int checked = 0;
    for (size_t di = 0; di < sizeof(dpis) / sizeof(dpis[0]); di++) {
        const int dpi = dpis[di];
        SettingsMetrics m;
        settings_metrics_init(&m, dpi);
        /* The page at the dialog's default width, with the scrollbar its
         * taller pages show (the worst case for the control column). */
        const int usable_w = m.def_w - m.nav_w - 1 - CSB_WIDTH;
        const int lw = settings_label_col_w(&m, usable_w);
        const int ctrl_col = usable_w - m.pad - (m.pad + lw + m.gap);
        HGDIOBJ old = SelectObject(dc, ns_font(FONT_BODY, dpi));
        for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
            int n = 0;
            const SettingsRowDef *defs = settings_page_defs(p, &n);
            for (int i = 0; i < n; i++) {
                const SettingsRowDef *d = &defs[i];
                if (d->help == SH_NONE || d->kind == SROW_HINT) continue;
                const char *txt = settings_help_get(d->help)->label;
                int room;
                if (d->kind == SROW_FIELD && d->help != SH_DBG_RECORDER) {
                    room = lw;                      /* the label column */
                } else if (d->kind == SROW_CHECK) {
                    room = ctrl_col - settings_check_text_dx(dpi);
                } else if (d->kind == SROW_FIELD) { /* the recorder's box, its level combo beside it */
                    room = ns_scale(d->spec.ctrl_w - d->spec.extra_w, dpi) - m.gap -
                           settings_check_text_dx(dpi);
                } else {
                    continue;
                }
                int w = text_w(dc, txt);
                if (!fits(w, room))
                    printf("  page %d '%s' is %d px at %d dpi, room %d px\n",
                           p, txt, w, dpi, room);
                ASSERT_TRUE(fits(w, room));
                checked++;
            }
        }
        SelectObject(dc, old);
    }
    ReleaseDC(NULL, dc);
    ASSERT_TRUE(checked > 100);   /* every labelled row, twice */
    TEST_END();
}

#endif /* _WIN32 */
