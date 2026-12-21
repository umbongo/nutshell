#include "settings_layout.h"
#include "ns_scale.h"
#include "ns_type.h"
#include <stddef.h>

/* ---- Nav table -----------------------------------------------------------
 * Single source of truth for the two-level category list: group headers
 * (non-selectable) interleaved with the pages they contain, in display
 * order. See docs/superpowers/specs/2026-08-29-settings-window-redesign-design.md
 * for the category structure this encodes. */

static const SettingsNavEntry NAV_TABLE[] = {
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

#define NAV_TABLE_COUNT ((int)(sizeof(NAV_TABLE) / sizeof(NAV_TABLE[0])))

void settings_metrics_init(SettingsMetrics *m, int dpi)
{
    if (!m) return;
    if (dpi <= 0) dpi = 96;

    m->dpi        = dpi;
    m->nav_w      = ns_scale(168, dpi);
    m->pad        = ns_scale(14, dpi);
    m->label_w    = ns_scale(168, dpi);
    m->gap        = ns_scale(10, dpi);
    m->row_h      = ns_scale(30, dpi);
    m->ctrl_h     = ns_scale(22, dpi);
    m->nav_item_h = ns_scale(SZ_CTRL_H - SP_XS, dpi);
    m->btnbar_h   = ns_scale(56, dpi);
    m->btn_w      = ns_scale(82, dpi);
    m->btn_h      = ns_scale(26, dpi);
    m->min_w      = ns_scale(620, dpi);
    m->label_min_w = ns_scale(96, dpi);
    m->ctrl_min_w  = ns_scale(160, dpi);
    m->form_ctrl_h  = ns_scale(SZ_CTRL_H, dpi);
    m->form_field_h = ns_scale(SZ_CTRL_H + 2 * SP_XS, dpi);
    m->form_check_h = ns_scale(SZ_CHECK + SP_XS, dpi);

    /* min_h must always be large enough to show the whole nav list (every
     * header and page, no scrolling) plus the button bar underneath it,
     * at whatever DPI we scaled to — derive the floor rather than trust a
     * fixed base value to stay ahead of the nav list as it grows. The nav
     * pane starts `pad` down (settings_layout_regions), so the floor counts
     * that gap once. On a work area shorter than this the callers cap it
     * (settings_min_window_size_capped) and the nav list scrolls. */
    int suggested_min_h = ns_scale(420, dpi);
    int nav_list_h = m->pad + settings_nav_list_h(m);
    int required_min_h = nav_list_h + m->btnbar_h;
    m->min_h = (suggested_min_h > required_min_h) ? suggested_min_h : required_min_h;
}

/* ---- Nav model ------------------------------------------------------------ */

int settings_nav_count(void)
{
    return NAV_TABLE_COUNT;
}

const SettingsNavEntry *settings_nav_at(int index)
{
    if (index < 0 || index >= NAV_TABLE_COUNT) return NULL;
    return &NAV_TABLE[index];
}

const char *settings_page_title(int page_id)
{
    switch (page_id) {
        case SETTINGS_PAGE_APPEARANCE:   return "General > Appearance";
        case SETTINGS_PAGE_TERMINAL:     return "General > Terminal";
        case SETTINGS_PAGE_LOGGING:      return "General > Logging";
        case SETTINGS_PAGE_SSH:          return "Connection > SSH";
        case SETTINGS_PAGE_STARTUP:      return "Connection > Startup";
        case SETTINGS_PAGE_AI_PROVIDER:  return "AI Assistant > Provider";
        case SETTINGS_PAGE_AI_BEHAVIOUR: return "AI Assistant > Behaviour";
        case SETTINGS_PAGE_VOICE:        return "AI Assistant > Voice";
        case SETTINGS_PAGE_AI_WEB:       return "AI Assistant > Web Access";
        case SETTINGS_PAGE_DEBUG:        return "Debugging";
        case SETTINGS_PAGE_ABOUT:        return "About";
        default:                         return NULL;
    }
}

int settings_nav_row_h(const SettingsMetrics *m, int index)
{
    const SettingsNavEntry *e = settings_nav_at(index);
    if (!m || !e) return 0;
    /* A header after the first sits SP_SM lower: the gap between groups. */
    return m->nav_item_h + ((e->is_header && index > 0) ? ns_scale(SP_SM, m->dpi) : 0);
}

int settings_nav_list_h(const SettingsMetrics *m)
{
    int h = 0;
    for (int i = 0; i < NAV_TABLE_COUNT; i++) h += settings_nav_row_h(m, i);
    return h;
}

int settings_nav_indent(int index, int dpi)
{
    const SettingsNavEntry *e = settings_nav_at(index);
    if (!e) return 0;
    return ns_scale(SP_SM + ((e->depth > 0) ? SP_LG : 0), dpi);
}

int settings_nav_step(int index, int dir)
{
    if (index < 0 || index >= NAV_TABLE_COUNT || dir == 0) return -1;
    int step = (dir > 0) ? 1 : -1;
    for (int i = index + step; i >= 0 && i < NAV_TABLE_COUNT; i += step)
        if (!NAV_TABLE[i].is_header) return i;
    return -1;
}

int settings_nav_resolve(int index, int dir)
{
    if (index >= 0 && index < NAV_TABLE_COUNT && !NAV_TABLE[index].is_header)
        return index;
    int step = (dir < 0) ? -1 : 1;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = index; i >= 0 && i < NAV_TABLE_COUNT; i += step)
            if (!NAV_TABLE[i].is_header) return i;
        step = -step;
    }
    return settings_nav_first_page();
}

int settings_nav_index_of_page(int page_id)
{
    if (page_id == SETTINGS_PAGE_NONE) return -1;

    for (int i = 0; i < NAV_TABLE_COUNT; i++) {
        if (!NAV_TABLE[i].is_header && NAV_TABLE[i].page_id == page_id) return i;
    }
    return -1;
}

int settings_nav_first_page(void)
{
    for (int i = 0; i < NAV_TABLE_COUNT; i++) {
        if (!NAV_TABLE[i].is_header) return i;
    }
    return -1;
}

/* ---- Regions --------------------------------------------------------------
 * Panes tile the client area exactly:
 *   +----------+----------------------------+
 *   |          |                            |
 *   |   nav    |          content           |
 *   |          |                            |
 *   +----------+----------------------------+
 *   |              buttons                  |
 *   +----------------------------------------+
 *
 * The nav pane starts m->pad below the top (the gap above "General"); the
 * content pane and button bar are flush as drawn. */

void settings_layout_regions(int client_w, int client_h,
                             const SettingsMetrics *m,
                             SettingsRect *nav,
                             SettingsRect *content,
                             SettingsRect *buttons)
{
    if (!m) return;

    int btnbar_h = m->btnbar_h;
    int upper_h = client_h - btnbar_h;
    if (upper_h < 0) upper_h = 0;

    if (nav) {
        nav->x = 0;
        nav->y = (upper_h < m->pad) ? upper_h : m->pad;
        nav->w = m->nav_w;
        nav->h = upper_h - nav->y;
    }

    if (content) {
        content->x = m->nav_w;
        content->y = 0;
        content->w = client_w - m->nav_w;
        content->h = upper_h;
    }

    if (buttons) {
        buttons->x = 0;
        buttons->y = upper_h;
        buttons->w = client_w;
        buttons->h = btnbar_h;
    }
}

/* ---- Rows ------------------------------------------------------------------
 * Row `row` occupies the vertical slot [pad + row*row_h, pad + (row+1)*row_h)
 * (before y_offset is subtracted for scrolling). The control is vertically
 * centred within that slot; the label matches it so the two stay aligned. */

void settings_row_rects(int row, int content_w, int ctrl_w, int y_offset,
                        const SettingsMetrics *m,
                        SettingsRect *label, SettingsRect *ctrl)
{
    if (!m) return;

    int row_top = m->pad + row * m->row_h - y_offset;
    int vpad = (m->row_h - m->ctrl_h) / 2;
    if (vpad < 0) vpad = 0;
    int y = row_top + vpad;

    int ctrl_x = m->pad + m->label_w + m->gap;

    if (label) {
        label->x = m->pad;
        label->y = y;
        label->w = m->label_w;
        label->h = m->ctrl_h;
    }

    if (ctrl) {
        int w = ctrl_w > 0 ? ctrl_w : (content_w - ctrl_x - m->pad);
        if (w < 0) w = 0;
        ctrl->x = ctrl_x;
        ctrl->y = y;
        ctrl->w = w;
        ctrl->h = m->ctrl_h;
    }
}

void settings_row_layout(const SettingsMetrics *m, int row, int usable_w,
                         int y_offset, const SettingsRowSpec *spec,
                         SettingsRowGeom *g)
{
    if (!m || !spec || !g) return;
    int cw = spec->ctrl_w > 0 ? ns_scale(spec->ctrl_w, m->dpi) : 0;
    settings_row_rects(row, usable_w, cw, y_offset, m, &g->label, &g->ctrl);
    if (spec->full_w) {
        g->ctrl.x = m->pad;
        g->ctrl.w = cw > 0 ? cw : usable_w - 2 * m->pad;
        if (g->ctrl.w < 0) g->ctrl.w = 0;
    }
    g->extra = g->ctrl;
    g->extra.w = 0;
    g->extra2 = g->extra;
    g->rule.x = g->rule.y = g->rule.w = g->rule.h = 0;

    int w2 = spec->extra2_w > 0 ? ns_scale(spec->extra2_w, m->dpi) : 0;
    int we = (spec->extra_w > 0 && !spec->extra_off) ? ns_scale(spec->extra_w, m->dpi) : 0;
    int gap_e = (spec->extra_w > 0 && !spec->extra_off) ? m->gap : 0;

    /* The width the main control was asked for, before the row is cut to the
     * page: an explicit total less its companions. */
    int own = -1;
    if (cw > 0) {
        own = cw - (w2 > 0 ? w2 + m->gap : 0) - (we > 0 ? we + gap_e : 0);
        if (own < 0) own = 0;
        int room = usable_w - m->pad - g->ctrl.x;   /* nothing past the page */
        if (room < 0) room = 0;
        if (g->ctrl.w > room) g->ctrl.w = room;
    }

    if (spec->extra2_w > 0) {
        int new_w = g->ctrl.w - w2 - m->gap;
        if (new_w < 0) new_w = 0;
        g->extra2.x = g->ctrl.x + new_w + m->gap;
        g->extra2.w = w2;
        g->ctrl.w = new_w;
    }
    if (spec->extra_w > 0) {
        int new_w = g->ctrl.w - we - gap_e;
        if (new_w < 0) new_w = 0;
        if (own >= 0 && new_w < own) {
            /* Cut to the page: the companion gives way, the control keeps
             * its width while the row has room for it. */
            int room_e = g->ctrl.w - own - gap_e;
            if (room_e < 0) room_e = 0;
            we = room_e;
            new_w = g->ctrl.w - we - (we > 0 ? gap_e : 0);
            if (new_w < 0) new_w = 0;
        }
        g->extra.x = g->ctrl.x + new_w + m->gap;
        g->extra.w = we;
        g->ctrl.w = new_w;
    }
}

int settings_page_height(int rows, const SettingsMetrics *m)
{
    if (!m) return 0;
    if (rows < 0) rows = 0;
    return m->pad * 2 + rows * m->row_h;
}

/* ---- Row kinds -------------------------------------------------------------
 * See settings_layout.h. All the vertical sizes come from the SP_* / SZ_*
 * grid, scaled at m->dpi (the SettingsMetrics form_* fields). */

static int row_lines(SettingsRowKind kind, int lines)
{
    int hi = 1;
    switch (kind) {
        case SROW_HINT: hi = 2; break;
        case SROW_NOTE: hi = 4; break;
        case SROW_FIELD:
        case SROW_WIDE: hi = SROW_LINES_MAX; break;
        default: return 1;
    }
    if (lines < 1) return 1;
    return lines > hi ? hi : lines;
}

int settings_kind_height(const SettingsMetrics *m, SettingsRowKind kind, int lines)
{
    if (!m) return 0;
    int n = row_lines(kind, lines);
    switch (kind) {
        case SROW_TITLE:
            return ns_scale(SZ_CTRL_H, m->dpi) + ns_scale(SZ_TAG_H, m->dpi);
        case SROW_SECTION:
            return ns_scale(SP_XL, m->dpi) + ns_scale(SP_XL, m->dpi) + ns_scale(SP_SM, m->dpi);
        case SROW_FIELD:
        case SROW_WIDE:
            return m->form_field_h + (n - 1) * m->form_ctrl_h;
        case SROW_CHECK:
            return m->form_check_h;
        case SROW_HINT:
        case SROW_NOTE:
            /* Starts at its slot's top, which is SP_XS under the owner's
             * control (every control row ends SP_XS below its control). */
            return n * ns_scale(SP_LG, m->dpi) + ns_scale(SP_XS, m->dpi);
        default:
            return 0;
    }
}

int settings_page_row_top(const SettingsMetrics *m, const SettingsPageRow *rows,
                          int n, int index)
{
    if (!m) return 0;
    int y = m->pad;
    if (!rows || n <= 0) return y;
    if (index > n) index = n;
    for (int i = 0; i < index; i++)
        y += settings_kind_height(m, rows[i].kind, rows[i].lines);
    return y;
}

int settings_page_rows_height(const SettingsMetrics *m, const SettingsPageRow *rows, int n)
{
    if (!m) return 0;
    return settings_page_row_top(m, rows, n, n) + m->pad;
}

int settings_page_stretch_lines(const SettingsMetrics *m, const SettingsPageRow *rows,
                                int n, int avail_h, int stretch_index)
{
    if (!m || !rows || stretch_index < 0 || stretch_index >= n) return 0;
    SettingsRowKind k = rows[stretch_index].kind;
    if (k != SROW_FIELD && k != SROW_WIDE) return 0;
    int own = row_lines(k, rows[stretch_index].lines);
    int left = avail_h - settings_page_rows_height(m, rows, n);
    if (left <= 0 || m->form_ctrl_h <= 0) return own;
    int lines = own + left / m->form_ctrl_h;
    return lines > SROW_LINES_MAX ? SROW_LINES_MAX : lines;
}

int settings_section_rule_x(const SettingsMetrics *m, const SettingsRowGeom *g, int text_w)
{
    if (!m || !g) return 0;
    int x = g->label.x + (text_w > 0 ? text_w : 0) + ns_scale(SP_SM, m->dpi);
    int end = g->rule.x + g->rule.w;
    return x > end ? end : x;
}

int settings_label_col_w(const SettingsMetrics *m, int usable_w)
{
    if (!m) return 0;
    int lw = m->label_w;
    int avail = usable_w - 2 * m->pad - m->gap;
    if (avail - lw < m->ctrl_min_w) lw = avail - m->ctrl_min_w;
    if (lw < m->label_min_w) lw = m->label_min_w;
    if (lw > m->label_w) lw = m->label_w;
    return lw;
}

static void zero_rect(SettingsRect *r)
{
    r->x = r->y = r->w = r->h = 0;
}

void settings_page_row_geom(const SettingsMetrics *m, const SettingsPageRow *rows,
                            int n, int index, int usable_w, int y_offset,
                            SettingsRowGeom *g)
{
    if (!m || !rows || !g || index < 0 || index >= n) return;
    const SettingsPageRow *r = &rows[index];
    int lines = row_lines(r->kind, r->lines);
    int top = settings_page_row_top(m, rows, n, index) - y_offset;
    int full_w = usable_w - 2 * m->pad;
    if (full_w < 0) full_w = 0;

    zero_rect(&g->label);
    zero_rect(&g->ctrl);
    zero_rect(&g->extra);
    zero_rect(&g->extra2);
    zero_rect(&g->rule);

    SettingsMetrics mm = *m;
    mm.label_w = settings_label_col_w(m, usable_w);
    mm.ctrl_h  = m->form_ctrl_h;     /* the old row path, on the new grid */
    mm.row_h   = m->form_field_h;
    int ctrl_x = m->pad + mm.label_w + m->gap;
    int ctrl_w = usable_w - ctrl_x - m->pad;
    if (ctrl_w < 0) ctrl_w = 0;

    switch (r->kind) {
        case SROW_TITLE:
            g->label.x = m->pad;
            g->label.y = top;
            g->label.w = full_w;
            g->label.h = ns_scale(SZ_CTRL_H, m->dpi);
            g->ctrl.x = m->pad;
            g->ctrl.y = top + g->label.h;
            g->ctrl.w = full_w;
            g->ctrl.h = ns_scale(SZ_TAG_H, m->dpi);
            break;
        case SROW_SECTION: {
            int xl = ns_scale(SP_XL, m->dpi);
            g->label.x = m->pad;
            g->label.y = top + xl;
            g->label.w = full_w;
            g->label.h = xl;
            g->rule.x = m->pad;
            g->rule.y = g->label.y + (xl - STROKE_HAIRLINE) / 2;
            g->rule.w = full_w;
            g->rule.h = STROKE_HAIRLINE;
            break;
        }
        case SROW_FIELD:
        case SROW_CHECK:
        case SROW_WIDE: {
            SettingsRowSpec spec = r->spec;
            if (r->kind == SROW_WIDE) spec.full_w = 1;
            /* settings_row_layout puts row 0 at pad - y_offset. */
            settings_row_layout(&mm, 0, usable_w, m->pad - top, &spec, g);
            if (lines > 1) g->ctrl.h = lines * m->form_ctrl_h;
            if (r->kind == SROW_CHECK) {
                g->ctrl.y = top;
                g->ctrl.h = ns_scale(SZ_CHECK, m->dpi);
            }
            if (r->kind != SROW_FIELD) zero_rect(&g->label);
            if (r->kind == SROW_CHECK) { zero_rect(&g->extra); zero_rect(&g->extra2); }
            break;
        }
        case SROW_HINT:
        case SROW_NOTE: {
            /* Its owner is the nearest row above that is not itself a hint or
             * note; under a WIDE row there is no label column to align to. */
            int owner = index - 1;
            while (owner >= 0 && (rows[owner].kind == SROW_HINT || rows[owner].kind == SROW_NOTE))
                owner--;
            int under_wide = owner >= 0 && rows[owner].kind == SROW_WIDE;
            g->ctrl.x = under_wide ? m->pad : ctrl_x;
            g->ctrl.w = under_wide ? full_w : ctrl_w;
            g->ctrl.y = top;
            g->ctrl.h = lines * ns_scale(SP_LG, m->dpi);
            break;
        }
        default:
            break;
    }
    /* A rect with no width is unused, not a point somewhere: zero it whole. */
    SettingsRect *all[5] = { &g->label, &g->ctrl, &g->extra, &g->extra2, &g->rule };
    for (int i = 0; i < 5; i++)
        if (all[i]->w <= 0 || all[i]->h <= 0) zero_rect(all[i]);
}

/* One axis of the placement: centre a window of `size` in [origin, origin +
 * extent), pull its far edge inside, then its near edge (near edge wins). */
static int place_axis(int origin, int extent, int size)
{
    int pos = origin + (extent - size) / 2;
    if (pos + size > origin + extent) pos = origin + extent - size;
    if (pos < origin) pos = origin;
    return pos;
}

void settings_initial_placement(const SettingsMetrics *m, int target_rows,
                                int work_x, int work_y, int work_w, int work_h,
                                int nc_w, int nc_h,
                                int *client_w, int *client_h,
                                int *win_x, int *win_y)
{
    if (!m) return;

    int margin  = ns_scale(SP_XL, m->dpi);
    int target_h = settings_page_height(target_rows, m) + m->btnbar_h;
    int avail_h = work_h - nc_h - 2 * margin;
    int ch = target_h < avail_h ? target_h : avail_h;
    if (ch < m->min_h) ch = m->min_h;
    /* The floor never outgrows the work area: capped, the nav list scrolls. */
    if (work_h > 0 && ch > work_h - nc_h) ch = work_h - nc_h;
    if (ch < m->btnbar_h) ch = m->btnbar_h;

    int avail_w = work_w - nc_w - 2 * margin;
    int cw = ns_scale(760, m->dpi);
    if (avail_w < cw) cw = avail_w;
    if (cw < m->min_w) cw = m->min_w;
    if (work_w > 0 && cw > work_w - nc_w) cw = work_w - nc_w;
    if (cw < m->nav_w + 1) cw = m->nav_w + 1;

    if (client_w) *client_w = cw;
    if (client_h) *client_h = ch;
    if (win_x) *win_x = place_axis(work_x, work_w, cw + nc_w);
    if (win_y) *win_y = place_axis(work_y, work_h, ch + nc_h);
}

void settings_min_window_size(const SettingsMetrics *m, int nc_w, int nc_h,
                              int *w, int *h)
{
    if (!m) return;
    if (w) *w = m->min_w + nc_w;
    if (h) *h = m->min_h + nc_h;
}

void settings_min_window_size_capped(const SettingsMetrics *m, int nc_w, int nc_h,
                                     int work_w, int work_h, int *w, int *h)
{
    if (!m) return;
    int mw = m->min_w + nc_w;
    int mh = m->min_h + nc_h;
    if (work_w > 0 && mw > work_w) mw = work_w;
    if (work_h > 0 && mh > work_h) mh = work_h;
    if (w) *w = mw;
    if (h) *h = mh;
}

int settings_scroll_rescale(int pos, int old_dpi, int new_dpi)
{
    if (pos <= 0) return 0;
    if (old_dpi <= 0 || new_dpi <= 0) return pos;
    long long v = (long long)pos * new_dpi + old_dpi / 2;
    return (int)(v / old_dpi);
}

/* ---- Scrolling -------------------------------------------------------------- */

int settings_scroll_max(int view_h, int content_h)
{
    int max = content_h - view_h;
    return max > 0 ? max : 0;
}

int settings_scroll_clamp(int pos, int max)
{
    if (max < 0) max = 0;
    if (pos < 0) return 0;
    if (pos > max) return max;
    return pos;
}

int settings_scroll_to_show(int scroll, int y, int h, int view_h, int content_h)
{
    int max = settings_scroll_max(view_h, content_h);
    int pos = scroll;
    if (h >= view_h || y < pos)
        pos = y;
    else if (y + h > pos + view_h)
        pos = y + h - view_h;
    return settings_scroll_clamp(pos, max);
}

/* ---- The Debugging page ----------------------------------------------------- */

static const struct { int rows; int when_on; int when_off; } DBG_SLOTS[SDBG_COUNT] = {
    /* SDBG_ENABLE        */ { 1, 1, 1 },
    /* SDBG_HINT_ON       */ { 1, 1, 0 },
    /* SDBG_HINT_OFF      */ { 1, 0, 1 },
    /* SDBG_LEVEL_RENDER  */ { 1, 1, 0 },
    /* SDBG_LEVEL_TERM    */ { 1, 1, 0 },
    /* SDBG_LEVEL_AI      */ { 1, 1, 0 },
    /* SDBG_LEVEL_SSH     */ { 1, 1, 0 },
    /* SDBG_LEVEL_SHELL   */ { 1, 1, 0 },
    /* SDBG_LEVEL_GENERAL */ { 1, 1, 0 },
    /* SDBG_RECORDER      */ { 1, 1, 0 },
    /* SDBG_SCREENSHOT    */ { 1, 1, 0 },
    /* SDBG_CONTENT       */ { 1, 1, 0 },
    /* SDBG_CONTENT_WARN  */ { 2, 1, 0 },
    /* SDBG_FOLDER        */ { 1, 1, 0 },
    /* SDBG_MAX_FILE      */ { 1, 1, 0 },
    /* SDBG_MAX_TOTAL     */ { 1, 1, 0 },
    /* SDBG_CURRENT       */ { 1, 1, 1 },
    /* SDBG_NOTE          */ { 3, 1, 0 },
};

/* Widths at 96 dpi: ctrl_w, extra_w, extra2_w, full_w, extra_off. */
static const SettingsRowSpec DBG_SPECS[SDBG_COUNT] = {
    /* SDBG_ENABLE        */ {   0,   0,  0, 1, 0 },
    /* SDBG_HINT_ON       */ {   0,   0,  0, 1, 0 },
    /* SDBG_HINT_OFF      */ {   0,   0,  0, 1, 0 },
    /* SDBG_LEVEL_RENDER  */ { 120,   0,  0, 0, 0 },
    /* SDBG_LEVEL_TERM    */ { 120,   0,  0, 0, 0 },
    /* SDBG_LEVEL_AI      */ { 120,   0,  0, 0, 0 },
    /* SDBG_LEVEL_SSH     */ { 120,   0,  0, 0, 0 },
    /* SDBG_LEVEL_SHELL   */ { 120,   0,  0, 0, 0 },
    /* SDBG_LEVEL_GENERAL */ { 120,   0,  0, 0, 0 },
    /* SDBG_RECORDER      */ { 400,  90,  0, 1, 0 },  /* tickbox + level combo */
    /* SDBG_SCREENSHOT    */ {   0,   0,  0, 1, 0 },
    /* SDBG_CONTENT       */ {   0,   0,  0, 1, 0 },
    /* SDBG_CONTENT_WARN  */ {   0,   0,  0, 1, 0 },
    /* SDBG_FOLDER        */ {   0,  84, 56, 0, 0 },  /* edit + Browse + Open  */
    /* SDBG_MAX_FILE      */ {  70,   0,  0, 0, 0 },
    /* SDBG_MAX_TOTAL     */ { 340, 260,  0, 0, 0 },  /* edit 70 + "using N MB in K files" */
    /* SDBG_CURRENT       */ {   0,   0,  0, 0, 0 },
    /* SDBG_NOTE          */ {   0,   0,  0, 1, 0 },
};

int settings_debug_slot_spec(int slot, SettingsRowSpec *spec)
{
    if (slot < 0 || slot >= SDBG_COUNT || !spec) return 0;
    *spec = DBG_SPECS[slot];
    return 1;
}

int settings_debug_slot_rows(int slot)
{
    if (slot < 0 || slot >= SDBG_COUNT) return 0;
    return DBG_SLOTS[slot].rows;
}

int settings_debug_layout(int enabled, SettingsDebugPos pos[SDBG_COUNT])
{
    int row = 1;   /* row 0 is the page title */
    for (int i = 0; i < SDBG_COUNT; i++) {
        int vis = enabled ? DBG_SLOTS[i].when_on : DBG_SLOTS[i].when_off;
        if (pos) {
            pos[i].visible = vis;
            pos[i].row     = vis ? row : -1;
            pos[i].rows    = vis ? DBG_SLOTS[i].rows : 0;
        }
        if (vis) row += DBG_SLOTS[i].rows;
    }
    return row;
}
