#ifndef NUTSHELL_SETTINGS_LAYOUT_H
#define NUTSHELL_SETTINGS_LAYOUT_H

/*
 * settings_layout — portable (Win32-free) layout math for the Settings
 * window redesign. Pure C, no windows.h, no HWND, no MulDiv: this module
 * compiles into both the MinGW cross-build and the native Linux test
 * build (see tests/test_settings_layout.c).
 *
 * It owns:
 *   - the two-level category nav model (headers + pages),
 *   - DPI-scaled metrics,
 *   - splitting the client area into nav / content / button-bar panes,
 *   - placing one label/control row inside the content pane,
 *   - scroll-offset maths for an overflowing page.
 *
 * The Win32 shell (src/ui/settings.c) is written against this API and
 * supplies only the HWNDs and drawing.
 */

/* Page identifiers. SETTINGS_PAGE_NONE means "no page" / header row. */
enum {
    SETTINGS_PAGE_NONE = -1,
    SETTINGS_PAGE_APPEARANCE = 0,
    SETTINGS_PAGE_TERMINAL,
    SETTINGS_PAGE_LOGGING,
    SETTINGS_PAGE_SSH,
    SETTINGS_PAGE_STARTUP,
    SETTINGS_PAGE_AI_PROVIDER,
    SETTINGS_PAGE_AI_BEHAVIOUR,
    SETTINGS_PAGE_VOICE,
    SETTINGS_PAGE_AI_WEB,
    SETTINGS_PAGE_DEBUG,
    SETTINGS_PAGE_ABOUT,
    SETTINGS_PAGE_COUNT
};

typedef struct {
    int         page_id;   /* SETTINGS_PAGE_* , or SETTINGS_PAGE_NONE for a header */
    int         depth;     /* 0 = header, 1 = a page under its header */
    int         is_header; /* 1 = non-selectable group label */
    const char *label;     /* display text */
} SettingsNavEntry;

typedef struct { int x, y, w, h; } SettingsRect;

typedef struct {
    int dpi;
    int nav_w;      /* width of the left category pane */
    int pad;        /* outer padding inside panes */
    int label_w;    /* width of the right-aligned label column */
    int gap;        /* horizontal gap between label and control */
    int row_h;      /* vertical pitch between rows */
    int ctrl_h;     /* height of a single-line edit/combo */
    int nav_item_h; /* height of one nav list row */
    int btnbar_h;   /* height of the bottom Save/Cancel bar */
    int btn_w;      /* button width */
    int btn_h;      /* button height */
    int min_w;      /* minimum window client width */
    int min_h;      /* minimum window client height */
    int label_min_w; /* floor of the label column on a narrow page (96 at 96 dpi) */
    int ctrl_min_w;  /* the control column's floor before the label gives (160) */
    /* The row-kind grid (settings_kind_height; the old row_h / ctrl_h above
     * stay for settings_row_layout until the pages move over): */
    int form_ctrl_h;  /* an edit / combo / button: SZ_CTRL_H */
    int form_field_h; /* a FIELD row's pitch: SZ_CTRL_H + 2 * SP_XS */
    int form_check_h; /* a CHECK row's pitch: SZ_CHECK + SP_XS */
} SettingsMetrics;

/* Fill m with DPI-scaled constants. dpi <= 0 is treated as 96. */
void settings_metrics_init(SettingsMetrics *m, int dpi);

/* Flattened navigation list (headers + pages), in display order. */
int  settings_nav_count(void);
const SettingsNavEntry *settings_nav_at(int index);   /* NULL if out of range */

/* Display title for a page, e.g. "General > Appearance". NULL if out of range. */
const char *settings_page_title(int page_id);

/* Height of nav row `index` (0 if out of range): nav_item_h, plus SP_SM above
 * every header but the first. settings_nav_list_h is the sum over all rows. */
int settings_nav_row_h(const SettingsMetrics *m, int index);
int settings_nav_list_h(const SettingsMetrics *m);

/* Left edge of nav row `index`'s text, in px at `dpi`: a header sits SP_SM in,
 * a page SP_LG further. 0 if out of range. */
int settings_nav_indent(int index, int dpi);

/* The next selectable (page) row after `index` in direction dir (>0 down,
 * <0 up), skipping headers; -1 at the end of the list or for a bad index. */
int settings_nav_step(int index, int dir);

/* Land a selection on a page: `index` itself if it is one, else the nearest
 * page in direction dir, else the nearest the other way. */
int settings_nav_resolve(int index, int dir);

/* Index into the nav list for a page id, or -1. */
int settings_nav_index_of_page(int page_id);

/* First selectable (non-header) nav index, or -1 if none. */
int settings_nav_first_page(void);

/* Split the client area into the three panes. Any out pointer may be NULL.
 * Content and button bar tile the client area; the nav pane sits to the left
 * of the content, m->pad below the top (clamped to the pane), above the
 * button bar. */
void settings_layout_regions(int client_w, int client_h,
                             const SettingsMetrics *m,
                             SettingsRect *nav,
                             SettingsRect *content,
                             SettingsRect *buttons);

/* Place one label/control pair for row `row` inside a content pane of width
 * content_w. ctrl_w <= 0 means "stretch to the remaining width".
 * y_offset lets the caller apply a scroll offset (pass 0 when unscrolled). */
void settings_row_rects(int row, int content_w, int ctrl_w, int y_offset,
                        const SettingsMetrics *m,
                        SettingsRect *label, SettingsRect *ctrl);

/* How one row is built from its controls (96-dpi widths, scaled by the row
 * layout). ctrl_w > 0 is the row's explicit total width (the control and any
 * companions beside it), 0 stretches to the pane; full_w drops the label
 * column; extra_w / extra2_w are the companion controls to the right of the
 * main one (extra2 the rightmost); extra_off keeps extra on the row at no
 * width. */
typedef struct {
    int ctrl_w;
    int extra_w;
    int extra2_w;
    int full_w;
    int extra_off;
} SettingsRowSpec;

typedef struct {
    SettingsRect label;   /* the label column's box (meaningful unless full_w) */
    SettingsRect ctrl;
    SettingsRect extra;   /* w == 0 when the row has no extra */
    SettingsRect extra2;  /* w == 0 when the row has no extra2 */
    SettingsRect rule;    /* a section's hairline; w == 0 for every other row */
} SettingsRowGeom;

/* Place every control of row `row` in a page `usable_w` wide (the scrollbar
 * already taken off). Whatever the width, nothing extends past
 * usable_w - m->pad: an explicit total (ctrl_w) is cut to the room left, and
 * the companion `extra` gives way first, the main control keeping the width
 * it was asked for (ctrl_w minus its companions) for as long as there is room.
 * A stretched row's control takes what the companions leave, as always. */
void settings_row_layout(const SettingsMetrics *m, int row, int usable_w,
                         int y_offset, const SettingsRowSpec *spec,
                         SettingsRowGeom *g);

/* Total pixel height a page of `rows` rows occupies (including top/bottom pad). */
int settings_page_height(int rows, const SettingsMetrics *m);

/* ---- Row kinds (the tidy form; spec 2026-12-21-tactile-ui-design.md s.4) ---
 *
 * A page is a list of SettingsPageRow, each with its own kind and height, so
 * rows are no longer one pitch. Heights come from the SP_* / SZ_* grid and
 * scale with the DPI (settings_kind_height).
 *
 *   TITLE    the page heading (FONT_HEADING) with its group's name under it
 *            (a body-size line). geom.label = heading box,
 *            geom.ctrl = subtitle box, both the full page width.
 *   SECTION  SP_XL above, a heading line (FONT_TITLE), SP_SM below.
 *            geom.label = heading box (full width); geom.rule = the hairline
 *            (STROKE_HAIRLINE tall) on the heading's vertical centre, from
 *            the page's left pad to its right pad: the painter starts it
 *            after the measured text.
 *   FIELD    a right-aligned label in the label column and the control in the
 *            control column (plus the spec's companions). The control is
 *            form_ctrl_h (SZ_CTRL_H, 28) tall in a form_field_h (36) pitch,
 *            SP_XS above and below. lines > 1 makes a multi-line edit: the
 *            control is lines * form_ctrl_h tall, the pitch grows by
 *            form_ctrl_h per extra line, and the label stays level with the
 *            control's first line.
 *   CHECK    a checkbox in the control column, its text to the right of the
 *            box (the box and its text are one control). The pitch is
 *            form_check_h (SZ_CHECK + SP_XS, 24); the box is SZ_CHECK tall at
 *            the top of it. geom.ctrl = the control column; label is unused.
 *   HINT     the short help of the row above (settings_help_short): one or
 *            two caption lines (lines 1..2), SP_XS under that row's control.
 *            geom.ctrl = the text box; label is unused.
 *   NOTE     a longer caption (1..4 lines) that does not fit a hint: the same
 *            place and metrics as a HINT. flags & SROW_F_WARN asks the painter
 *            for the warning colour; the geometry is the same.
 *   WIDE     a control with no label, across the page (label and control
 *            columns together), lines * form_ctrl_h tall in the FIELD pitch.
 *
 * Where a HINT or NOTE sits: it belongs to the nearest row above that is not a
 * HINT or NOTE (its "owner"). It may follow a FIELD, CHECK or WIDE row. Under a
 * FIELD or CHECK it starts at the control column; under a WIDE row, which has
 * no label column, it starts at the page's left pad and runs the full width.
 * After any other owner (a TITLE, a SECTION, or nothing) it behaves as under a
 * FIELD. Several HINTs/NOTEs in a row stack under the same owner; a setting
 * gets one (settings_help_short), so a page needing a longer caption replaces
 * the hint by a NOTE instead of stacking both.
 *
 * Every rect stays inside [pad, usable_w - pad]. When the page is too narrow
 * for the label column and a usable control column, the label column shrinks
 * (never below label_min_w) rather than the control being squeezed to nothing
 * (ctrl_min_w). */
typedef enum {
    SROW_TITLE = 0,
    SROW_SECTION,
    SROW_FIELD,
    SROW_CHECK,
    SROW_HINT,
    SROW_WIDE,
    SROW_NOTE,
    SROW_KIND_COUNT
} SettingsRowKind;

/* SettingsPageRow.flags */
#define SROW_F_WARN 1u   /* NOTE: paint in the warning colour (geometry unchanged) */

typedef struct {
    SettingsRowKind kind;
    int             lines;  /* HINT: 1..2 caption lines; NOTE: 1..4; FIELD/WIDE: control lines
                               (1..SROW_LINES_MAX); 0 means 1; out-of-range values clamp */
    SettingsRowSpec spec;   /* FIELD / CHECK / WIDE: the control widths; zero stretches */
    unsigned        flags;  /* SROW_F_*; the painter's, never read by the geometry */
} SettingsPageRow;

#define SROW_LINES_MAX 20

/* Height of one row of this kind at m->dpi, spacing included. `lines` as in
 * SettingsPageRow (out-of-range values are clamped; an unknown kind is 0). */
int settings_kind_height(const SettingsMetrics *m, SettingsRowKind kind, int lines);

/* Top of row `index` in page coordinates before scrolling (the page's top pad
 * plus every row above). index == n gives the bottom of the last row; an index
 * outside 0..n is clamped. */
int settings_page_row_top(const SettingsMetrics *m, const SettingsPageRow *rows,
                          int n, int index);

/* Pixel height of the whole page: top pad, every row, bottom pad. */
int settings_page_rows_height(const SettingsMetrics *m, const SettingsPageRow *rows, int n);

/* The label column's width on a page `usable_w` wide: m->label_w, less
 * whatever the control column needs to stay at its floor, never below the
 * label floor. */
int settings_label_col_w(const SettingsMetrics *m, int usable_w);

/* Place every rect of row `index`, offset by the scroll position y_offset.
 * A rect that the kind does not use is all zero (x, y, w and h), and so is any
 * rect squeezed to no width on a very narrow page. A NULL argument or an
 * out-of-range index writes nothing. */
void settings_page_row_geom(const SettingsMetrics *m, const SettingsPageRow *rows,
                            int n, int index, int usable_w, int y_offset,
                            SettingsRowGeom *g);

/* How many control lines rows[stretch_index] (a FIELD or WIDE row) should
 * have for the page to fill `avail_h` (the viewport's height) exactly: its own
 * `lines` (the minimum) plus as many whole form_ctrl_h units as the page has
 * left over, clamped to SROW_LINES_MAX. Never fewer than the row's own lines,
 * so a page that does not fit just scrolls. 0 for a bad argument or an index
 * that is not a FIELD or WIDE row. The caller sets rows[stretch_index].lines to
 * the result. */
int settings_page_stretch_lines(const SettingsMetrics *m, const SettingsPageRow *rows,
                                int n, int avail_h, int stretch_index);

/* Where a section's hairline starts: the heading text's end (label.x plus the
 * measured text_w, which the painter takes from GetTextExtent) plus SP_SM, but
 * never past the rule's right end, so the rule's width stays >= 0. g is the
 * section row's geometry. Returns 0 for a NULL argument. */
int settings_section_rule_x(const SettingsMetrics *m, const SettingsRowGeom *g, int text_w);

/* Initial client size and window position for the Settings dialog. The window
 * opens just tall enough that the page of target_rows rows (title included;
 * AI Assistant > Behaviour) needs no scrolling, with its button bar:
 *   target_h = settings_page_height(target_rows) + btnbar_h
 *   client_h = max(min_h, min(target_h, work_h - nc_h - 2 * margin))
 *   client_w = max(min_w, min(760 scaled, work_w - nc_w - 2 * margin))
 * where margin is SP_XL scaled to the dpi. work_* is the monitor work area,
 * nc_* the window's non-client size at its own monitor's DPI (measured from
 * the hidden window, not AdjustWindowRect). The window (client plus nc)
 * is centred in the work area, then moved so its far edge is inside it, then
 * so its near edge is inside it: top-left wins when it cannot fit. Writes the
 * client size and the window's top-left, in the work area's coordinates.
 * The result never outgrows the work area (client_h + nc_h <= work_h, same
 * for the width) even when that is below min_h / min_w; the nav list then
 * scrolls, and the button bar is still on screen. */
void settings_initial_placement(const SettingsMetrics *m, int target_rows,
                                int work_x, int work_y, int work_w, int work_h,
                                int nc_w, int nc_h,
                                int *client_w, int *client_h,
                                int *win_x, int *win_y);

/* The smallest outer window size the dialog may be dragged to on the monitor
 * whose metrics are `m`: the minimum client size plus the window frame
 * (nc_w, nc_h) measured at that monitor's DPI. Writes nothing for a NULL
 * `m`; either out pointer may be NULL. (WM_GETMINMAXINFO.) */
void settings_min_window_size(const SettingsMetrics *m, int nc_w, int nc_h,
                              int *w, int *h);

/* As settings_min_window_size, but never larger than the monitor's work area
 * (work_w x work_h; a value <= 0 leaves that axis uncapped): on a short
 * screen the nav list scrolls instead of the window outgrowing the display. */
void settings_min_window_size_capped(const SettingsMetrics *m, int nc_w, int nc_h,
                                     int work_w, int work_h, int *w, int *h);

/* A scroll offset in pixels at old_dpi, expressed at new_dpi (the page is
 * laid out again at the new scale after a monitor move, so the same rows stay
 * in view). Never negative; an offset is returned unchanged for a dpi <= 0. */
int settings_scroll_rescale(int pos, int old_dpi, int new_dpi);

/* Maximum scroll offset. 0 when the content fits. Never negative. */
int settings_scroll_max(int view_h, int content_h);

/* Clamp pos into [0, max]. */
int settings_scroll_clamp(int pos, int max);

/* The scroll offset that shows the span y..y+h (page coordinates, before
 * scrolling) in a viewport view_h tall, given the current offset `scroll` and
 * the page's content height. Already in view: unchanged. Above: scrolls up to
 * y. Below: scrolls down just enough. Taller than the viewport: top aligned.
 * The result is clamped to 0..settings_scroll_max(view_h, content_h). */
int settings_scroll_to_show(int scroll, int y, int h, int view_h, int content_h);

/* ---- The Debugging page (spec 2026-10-17-debug-logging-design.md, section 9)
 *
 * Every control on the page below the "Enable debugging" tickbox appears only
 * while the tickbox is ticked. The page is the usual stack of one-row slots;
 * settings_debug_layout() says which slot is on which row for either state,
 * so the Win32 page (src/ui/settings.c) and the tests share one table.
 * Row 0 is the page title; the slots start at row 1. */
typedef enum {
    SDBG_ENABLE = 0,       /* "Enable debugging" tickbox                          */
    SDBG_HINT_ON,          /* "Records what Nutshell does ..."  (enabled only)     */
    SDBG_HINT_OFF,         /* "Errors are still written ..."    (disabled only)    */
    SDBG_LEVEL_RENDER,     /* six level rows, in DlogCat order                      */
    SDBG_LEVEL_TERM,
    SDBG_LEVEL_AI,
    SDBG_LEVEL_SSH,
    SDBG_LEVEL_SHELL,
    SDBG_LEVEL_GENERAL,
    SDBG_RECORDER,         /* "Keep recent detail for issue marks" + level combo   */
    SDBG_SCREENSHOT,       /* "Save a screenshot with each issue mark"             */
    SDBG_CONTENT,          /* "Include terminal content"                           */
    SDBG_CONTENT_WARN,     /* its warning (two rows: it wraps)                      */
    SDBG_FOLDER,           /* Log folder + Browse + Open                           */
    SDBG_MAX_FILE,         /* Max file size (MB)                                   */
    SDBG_MAX_TOTAL,        /* Keep at most (MB) + "using N MB in K files"          */
    SDBG_CURRENT,          /* Current log file (read-only; shown in both states)   */
    SDBG_NOTE,             /* "Give this folder to ... Mark issue: Ctrl+Shift+M"   */
    SDBG_COUNT
} SettingsDebugSlot;

typedef struct {
    int visible;   /* 1 = shown in this state                                      */
    int row;       /* first row of the slot (page title is row 0); -1 if hidden    */
    int rows;      /* rows the slot spans (0 if hidden)                            */
} SettingsDebugPos;

/* Fill pos[SDBG_COUNT] for the ticked (enabled != 0) or unticked page and
 * return the total number of rows the page needs, title row included.
 * Visible slots are packed from row 1 in enum order; hidden ones take none.
 * Unticked, the page is the tickbox, its one-line hint and the current file. */
int settings_debug_layout(int enabled, SettingsDebugPos pos[SDBG_COUNT]);

/* The row recipe of slot `slot` (the widths the Debugging page builds its
 * controls with): 0 and *spec untouched for an unknown slot, else 1. */
int settings_debug_slot_spec(int slot, SettingsRowSpec *spec);

/* How many rows slot `slot` spans when visible (0 for an unknown slot). */
int settings_debug_slot_rows(int slot);

#endif
