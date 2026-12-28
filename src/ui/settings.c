#include <winsock2.h>   /* before windows.h (winhttp_open.h, voice_lists_win.h) */
#include "settings_dlg.h"
#include "settings_internal.h"
#include "settings_vlist.h"
#include "resource.h"
#include "rclick_paste.h"
#include "dpi_util.h"
#include "app_font.h"
#include "ns_font.h"
#include "ns_scale.h"
#include "ui_theme.h"
#include "notice_dlg.h"
#include "themed_button.h"
#include "custom_scrollbar.h"
#include "edit_scroll.h"
#include "settings_layout.h"
#include "settings_tab.h"
#include "settings_same.h"
#include "icons.h"
#include "theme.h"
#include "ai_prompt.h"
#include "thinking_mode.h"
#include "ai_http.h"
#include "ai_netcancel.h"
#include "worker_life.h"
#include "secure_zero.h"
#include "thread_join.h"
#include "ai_gate.h"
#include "cmd_policy.h"
#include "tool_decision.h"
#include "json_parser.h"
#include "dlog.h"
#include "open_dir.h"
#include "settings_debug.h"
#include "pw_reveal.h"
#include "net_guard.h"
#include "ns_tokens.h"
#include "ns_draw.h"
#include "ns_check.h"
#include "ns_label.h"
#include "ns_slider.h"
#include "ns_tip.h"
#include "voice_lang.h"
#include "settings_help.h"
#include "search_providers.h"
#include "settings_entry.h"
#include "opt_feature.h"
#include "voice_audio_win.h"
#include "voice_config.h"
#include "voice_page.h"
#include "voice_combo_utf8.h"
#include "voice_gate.h"
#include "voice_level.h"
#include "voice_speed.h"
#include "voice_test.h"
#include "voice_stt.h"
#include "voice_live.h"
#include "voice_win.h"
#include "voice_read_win.h"
#include "voice_conv_win.h"
#include "voice_tts_win.h"
#include "voice_voices_win.h"
#include "voice_aispeech.h"
#include "voice_aispeech_win.h"
#include "voice_lists.h"
#include "voice_lists_win.h"
#include "winhttp_open.h"
#include "ns_show.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>

/* ---- Control IDs -------------------------------------------------------- */

#define IDC_FONT_COMBO      1001
#define IDC_FONTSIZE_COMBO  1002
#define IDC_SCROLLBACK_EDIT 1003
#define IDC_PASTEDELAY_EDIT 1004
#define IDC_LOG_DIR_EDIT    1010
#define IDC_LOG_FMT_EDIT    1011
#define IDC_AI_CUSTOM_MODEL 1017
#define IDC_AI_REFRESH      1019
#define IDC_SCHEME_COMBO    1020
#define IDC_AI_SYSTEM_NOTES 1021
#define IDC_AI_FONT_COMBO   1022
#define IDC_SSH_IDLE_EDIT   1030
#define IDC_SETTINGS_SAVED  1099 /* the "Saved" note beside Save */
#define WM_AI_MODELS_DONE   (WM_USER + 200)
#define WM_SETTINGS_CHECK   (WM_USER + 203)  /* something on a page changed: is Save on? */
#define IDT_SYSNOTES_SCROLL 51  /* timer for AI instructions scroll sync */
#define IDT_HELP_POP        52  /* F1 help showing: hide it when the focus moves */
#define IDT_SAVED           53  /* "Saved" showing: hide it when this fires */
#define SAVED_NOTE_MS       2500
#define SETTINGS_SAVED_W    72  /* room for its tick and word, 96 dpi */

static const char *SETTINGS_CLASS = "Nutshell_Settings";
static const char *PAGE_CLASS     = "Nutshell_SettingsPage";

/* ---- Font list: app_font_faces() (src/core/app_font.c) ---------------------- */

/* ---- Discrete font sizes ------------------------------------------------ */

/* Use canonical table from app_font.h (no local copy). */
#define NUM_FONT_SIZES APP_FONT_NUM_SIZES

/* ---- AI provider list --------------------------------------------------- */

const char * const k_ai_providers[] = {
    "anthropic",
    "openai",
    "gemini",
    "moonshot",
    "deepseek",
    "custom",
};
_Static_assert(sizeof(k_ai_providers) / sizeof(k_ai_providers[0]) == NUM_AI_PROVIDERS,
               "NUM_AI_PROVIDERS in settings_internal.h");

/* ---- Font availability check -------------------------------------------- */

/* EnumFontFamiliesExA callback: sets *(int*)lParam = 1 if the font exists. */
static int CALLBACK font_exists_cb(const LOGFONTA *lf, const TEXTMETRICA *tm,
                                    DWORD type, LPARAM lParam)
{
    (void)lf; (void)tm; (void)type;
    *(int *)lParam = 1;
    return 0; /* stop enumeration after first match */
}

/* Return non-zero if a font family is installed on this system. */
static int font_is_installed(const char *face_name)
{
    int found = 0;
    HDC hdc = GetDC(NULL);
    LOGFONTA lf;
    memset(&lf, 0, sizeof(lf));
    strncpy(lf.lfFaceName, face_name, LF_FACESIZE - 1);
    lf.lfCharSet = DEFAULT_CHARSET;
    EnumFontFamiliesExA(hdc, &lf, (FONTENUMPROCA)font_exists_cb,
                        (LPARAM)&found, 0);
    ReleaseDC(NULL, hdc);
    return found;
}

/* ---- Page control table --------------------------------------------------
 * Every control on every page is created once as a child of the page host
 * and positioned by relayout() (see below) from this table. See
 * docs/superpowers/specs/2026-08-29-settings-window-redesign-design.md. */


static void relayout(HWND hwnd, SettingsDlgData *d);
static void help_pop_hide(SettingsDlgData *d);
static void ai_url_warn_sync(SettingsDlgData *d);
static void autoconnect_warn_update(SettingsDlgData *d);
static void ai_url_warn_update(SettingsDlgData *d);
static int is_combo_class(HWND h);
static void sys_notes_sync_scroll(SettingsDlgData *d);
static void ai_enable_sync(SettingsDlgData *d);
static int settings_check(SettingsDlgData *d);
static void voice_test_apply(SettingsDlgData *d, VoiceTestEvent ev);
static void voice_test_note(SettingsDlgData *d, const char *text);
static void voice_play_note(SettingsDlgData *d, const char *text);
static void voice_page_read(SettingsDlgData *d, Settings *s);
static void page_put_text(SettingsDlgData *d, int id, const char *text);
static int voice_lang_is_other(const SettingsDlgData *d);
static int voice_key_is_other(const SettingsDlgData *d);
static int voice_gain_now(const SettingsDlgData *d);
static int voice_speed_now(const SettingsDlgData *d);

/* The open Settings dialog that listens for WM_VOICE_AUDIO (UI thread only). */
static SettingsDlgData *g_voice_dlg;

/* ---- Layout helpers ----------------------------------------------------- */
/* Controls are created with placeholder geometry; relayout() positions them
 * for real once every control on every page exists. */

/* The wheel over a closed drop-down scrolls the page, as it does everywhere
 * else on it; the drop-down's own answer is to change the setting. Once open,
 * the wheel is its list's. */
static LRESULT CALLBACK combo_wheel_proc(HWND hwnd, UINT msg, WPARAM wParam,
                                         LPARAM lParam, UINT_PTR id, DWORD_PTR dwRef)
{
    (void)dwRef;
    if (msg == WM_MOUSEWHEEL && !SendMessage(hwnd, CB_GETDROPPEDSTATE, 0, 0))
        return SendMessage(GetParent(hwnd), msg, wParam, lParam);
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, combo_wheel_proc, id);
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

/* Record a control for the help tip: the attach loop in WM_CREATE adds one
 * tool per record. SH_NONE (a hint, a title) records nothing. */
static void page_track(SettingsDlgData *d, HWND h, SettingsHelpId help)
{
    if (is_combo_class(h)) SetWindowSubclass(h, combo_wheel_proc, 1, 0);
    if (!h || help == SH_NONE) return;
    if (d->n_tips >= (int)(sizeof(d->tips) / sizeof(d->tips[0]))) {
        if (d->tips_dropped++ == 0)
            DLOG(DLOG_GENERAL, DLOG_ERROR, 0u, "settings.tips",
                 "help table full (SETTINGS_TIPS_MAX=%d): a control has no tip",
                 SETTINGS_TIPS_MAX);
        return;
    }
    d->tips[d->n_tips].hwnd = h;
    d->tips[d->n_tips].help = help;
    d->n_tips++;
}

/* The one way to create a control on a page: a child of the page host, with
 * its help id (SH_NONE for the few with none). A static gets SS_NOTIFY so it
 * answers the mouse and its tip can show. A combo is created tall: that rect
 * also defines the drop-down. relayout() positions everything for real. */
static HWND page_ctrl(SettingsDlgData *d, const char *cls, const char *text,
                      DWORD style, int ctrl_id, SettingsHelpId help)
{
    DWORD st = WS_CHILD | WS_VISIBLE | style;
    /* A static answers the mouse so its tip can show, and never reads an '&'
     * as a mnemonic (a note may say "Time & language"). */
    if (_stricmp(cls, "STATIC") == 0) st |= SS_NOTIFY | SS_NOPREFIX;
    int h = (_stricmp(cls, "COMBOBOX") == 0) ? 200 : 10;
    HWND w = CreateWindow(cls, text, st, 0, 0, 10, h, d->hPage,
                          (HMENU)(UINT_PTR)ctrl_id, NULL, NULL);
    if (_stricmp(cls, "STATIC") == 0) ns_label_attach(w);
    page_track(d, w, help);
    return w;
}

/* The same with a wide class and text, for the refresh glyph. */
static HWND page_ctrl_w(SettingsDlgData *d, const WCHAR *cls, const WCHAR *text,
                        DWORD style, int ctrl_id, SettingsHelpId help)
{
    HWND w = CreateWindowW(cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10,
                           d->hPage, (HMENU)(UINT_PTR)ctrl_id, NULL, NULL);
    if (_wcsicmp(cls, L"STATIC") == 0) ns_label_attach(w);
    page_track(d, w, help);
    return w;
}

/* A static with no help id: the page title, the dim hints and notes, the
 * warning line and the About text. */
static HWND make_hint(SettingsDlgData *d, const char *text)
{
    return page_ctrl(d, "STATIC", text, SS_LEFT, 0, SH_NONE);
}

/* A label takes its text from the help table, so the tip's heading and the
 * label on screen are one string. */
static HWND make_label2(SettingsDlgData *d, SettingsHelpId help)
{
    return page_ctrl(d, "STATIC", settings_help_get((int)help)->label,
                     SS_RIGHT | SS_CENTERIMAGE, 0, help);
}

static HWND make_edit2(SettingsDlgData *d, const char *text, int id,
                       DWORD extra_style, SettingsHelpId help)
{
    HWND h = page_ctrl(d, "EDIT", text,
                       WS_BORDER | ES_AUTOHSCROLL | extra_style, id, help);
    SendMessage(h, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                MAKELPARAM(3, 3));
    return h;
}

static HWND make_combo2(SettingsDlgData *d, int id, DWORD type_style,
                        SettingsHelpId help)
{
    return page_ctrl(d, "COMBOBOX", "", CBS_HASSTRINGS | WS_VSCROLL | type_style,
                     id, help);
}

/* An editable drop-down that is a wide window: a list that came from a provider holds names
 * outside the ANSI code page. */
static HWND make_combo2_w(SettingsDlgData *d, int id, DWORD type_style, SettingsHelpId help)
{
    HWND w = CreateWindowW(L"COMBOBOX", L"",
                           WS_CHILD | WS_VISIBLE | CBS_HASSTRINGS | WS_VSCROLL | type_style,
                           0, 0, 10, 200, d->hPage, (HMENU)(UINT_PTR)id, NULL, NULL);
    page_track(d, w, help);
    return w;
}

/* A drop-down list that is a wide window, so the wide CB_ADDSTRING keeps a
 * name outside the ANSI code page (a microphone's) intact. */
static HWND make_combo2_wide(SettingsDlgData *d, int id, SettingsHelpId help)
{
    HWND w = CreateWindowW(L"COMBOBOX", L"",
                           WS_CHILD | WS_VISIBLE | CBS_HASSTRINGS | WS_VSCROLL | CBS_DROPDOWNLIST,
                           0, 0, 10, 200, d->hPage, (HMENU)(UINT_PTR)id, NULL, NULL);
    page_track(d, w, help);
    return w;
}

static HWND make_check2(SettingsDlgData *d, int id, SettingsHelpId help)
{
    HWND chk = page_ctrl(d, "BUTTON", settings_help_get((int)help)->label,
                         BS_AUTOCHECKBOX, id, help);
    /* The themed painter draws the box and the label from the tokens, so the
     * control needs no classic-rendering opt-out. */
    ns_check_attach(chk);
    return chk;
}

/* One entry in the control table for row `def` of `page`. */
static SettingsCtrl *ctrl_push(SettingsDlgData *d, int page, const SettingsRowDef *def,
                               HWND lbl, HWND ctrl, HWND extra, int visible)
{
    if (d->n_ctrls >= MAX_SETTINGS_CTRLS) {
        DLOG(DLOG_GENERAL, DLOG_ERROR, 0u, "settings.ctrls",
             "control table full (MAX_SETTINGS_CTRLS=%d): a row was dropped",
             MAX_SETTINGS_CTRLS);
        return NULL;
    }
    SettingsCtrl *c = &d->ctrls[d->n_ctrls++];
    memset(c, 0, sizeof(*c));
    c->hLabel  = lbl;
    c->hCtrl   = ctrl;
    c->hExtra  = extra;
    c->page    = page;
    c->def     = def;
    c->visible = visible;
    return c;
}

/* The entry of row `id` on `page` (NULL if there is none). */
static SettingsCtrl *row_find(SettingsDlgData *d, int page, int id)
{
    for (int i = 0; i < d->n_ctrls; i++) {
        SettingsCtrl *c = &d->ctrls[i];
        if (c->page == page && c->def && c->def->id == id) return c;
    }
    return NULL;
}

/* Register the windows of row `id` of `page` (settings_pages.c). A setting
 * that has a short help gets its hint row made here too: a dim caption under
 * it, from settings_help_short. `visible` is the row's own state; a hint
 * follows its owner. NULL if the page has no such row. */
static SettingsCtrl *add_row(SettingsDlgData *d, int page, int id,
                             HWND lbl, HWND ctrl, HWND extra, int visible)
{
    int n = 0;
    const SettingsRowDef *defs = settings_page_defs(page, &n);
    const SettingsRowDef *def = settings_page_find(page, id);
    if (!def) {
        DLOG(DLOG_GENERAL, DLOG_ERROR, 0u, "settings.row",
             "page %d has no row %d", page, id);
        return NULL;
    }
    SettingsCtrl *c = ctrl_push(d, page, def, lbl, ctrl, extra, visible);
    int at = (int)(def - defs);
    if (c && at + 1 < n && defs[at + 1].kind == SROW_HINT && defs[at + 1].help == def->help) {
        HWND hint = page_ctrl(d, "STATIC", settings_help_short(def->help), SS_LEFT, 0, SH_NONE);
        (void)ctrl_push(d, page, &defs[at + 1], NULL, hint, NULL, 1);
    }
    return c;
}

/* A Voice page note: its row's static. */
static HWND voice_note(SettingsDlgData *d, int row, const char *text)
{
    HWND h = make_hint(d, text);
    (void)add_row(d, SETTINGS_PAGE_VOICE, row, NULL, h, NULL, 0);
    return h;
}

/* A status line: wide, for a provider's own words. */
static HWND voice_status(SettingsDlgData *d, int row)
{
    HWND h = page_ctrl_w(d, L"STATIC", L"", SS_LEFT | SS_NOTIFY | SS_NOPREFIX, 0, SH_NONE);
    (void)add_row(d, SETTINGS_PAGE_VOICE, row, NULL, h, NULL, 0);
    return h;
}

static HWND voice_button(SettingsDlgData *d, const char *text, int id, SettingsHelpId help)
{
    return page_ctrl(d, "BUTTON", text, BS_OWNERDRAW, id, help);
}

/* The heading of every section of every page (a static; relayout_page sizes
 * it to its text and paints the rule after it). */
static void sections_create(SettingsDlgData *d)
{
    for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
        int n = 0;
        const SettingsRowDef *defs = settings_page_defs(p, &n);
        for (int i = 0; i < n; i++) {
            if (defs[i].kind != SROW_SECTION) continue;
            HWND h = page_ctrl(d, "STATIC", defs[i].text, SS_LEFT, 0, SH_NONE);
            (void)ctrl_push(d, p, &defs[i], NULL, h, NULL, 1);
        }
    }
}

/* Combo boxes must keep a tall window rect at all times — that rect also
 * defines the drop-down list's extent, not just the closed box — so
 * relayout() never shrinks one down to a single row's height. */
static int is_combo_class(HWND h)
{
    char cls[32];
    if (!h) return 0;
    GetClassNameA(h, cls, (int)sizeof(cls));
    return _stricmp(cls, "ComboBox") == 0;
}

/* An owner-drawn button is a tactile key: its window includes the lip and
 * shadow, so it is ns_key_depth() taller than the control it sits beside
 * and its face lines up with that control. */
static int is_key_button(HWND h)
{
    char cls[32];
    if (!h) return 0;
    GetClassNameA(h, cls, (int)sizeof(cls));
    return _stricmp(cls, "Button") == 0 &&
           (GetWindowLongA(h, GWL_STYLE) & BS_TYPEMASK) == BS_OWNERDRAW;
}

/* EnumChildWindows callback: send WM_SETFONT to every child control. */
static BOOL CALLBACK SetFontProc(HWND hChild, LPARAM lParam)
{
    SendMessage(hChild, WM_SETFONT, (WPARAM)(HFONT)lParam, (LPARAM)TRUE);
    return TRUE;
}

/* A combo is created tall (its rect also holds the drop-down), and its closed
 * height is whatever its font gives, and any resize puts it back to that: make
 * it form_ctrl_h, as an edit's is, so the label beside it centres on it. The
 * closed box is the selection field plus the combo's frame (measured, not
 * assumed): set the field to the target less the frame. This runs after every
 * SetWindowPos of a combo (relayout_page), because a resize resets it. */
static void combo_fit_height(HWND cb, const SettingsMetrics *m)
{
    RECT wr;
    GetWindowRect(cb, &wr);
    int closed = (int)(wr.bottom - wr.top);
    int sel = (int)SendMessage(cb, CB_GETITEMHEIGHT, (WPARAM)-1, 0);
    int frame = closed - sel;
    int h = m->form_ctrl_h - frame;
    if (sel > 0 && frame >= 0 && h > 0 && h != sel)
        SendMessage(cb, CB_SETITEMHEIGHT, (WPARAM)-1, (LPARAM)h);
}

/* ---- Fetch models thread ------------------------------------------------ */

/* Shared by the settings window and the thread (a WorkerLife: two
 * references). The window cancels the request when it closes; whoever drops
 * the last reference wipes the key and frees it. */
typedef struct FetchModelsCtx {
    WorkerLife  life;
    AiNetCancel nc;        /* fired when Settings closes: the blocked GET returns */
    HWND  hwnd;        /* settings window to post result to */
    char  url[512];    /* models endpoint URL */
    char  headers[3][300]; /* raw HTTP headers, the API key among them (NULL-terminated array) */
    char *result;      /* heap-allocated newline-separated model IDs, or error */
} FetchModelsCtx;

static void models_ctx_release(FetchModelsCtx *ctx)
{
    if (!ctx || !worker_life_release(&ctx->life)) return;
    secure_zero(ctx->headers, sizeof(ctx->headers));   /* the API key */
    free(ctx->result);
    free(ctx);
}

/* The thread's last act: hand the result to the window, unless Settings has
 * closed meanwhile (its HWND may be reused), then drop the thread's own
 * reference. The window's reference is dropped by the window: in
 * WM_AI_MODELS_DONE when it takes the result, or in WM_DESTROY. */
static void models_post_and_release(FetchModelsCtx *ctx)
{
    if (!ai_nc_cancelled(&ctx->nc))
        (void)PostMessage(ctx->hwnd, WM_AI_MODELS_DONE, 0, (LPARAM)ctx);
    models_ctx_release(ctx);
}

static DWORD WINAPI fetch_models_thread(LPVOID param)
{
    FetchModelsCtx *ctx = (FetchModelsCtx *)param;
    dlog_set_thread_tag("set");

    /* Build NULL-terminated header pointer array */
    const char *hdrs[4] = {NULL, NULL, NULL, NULL};
    for (int i = 0; i < 3 && ctx->headers[i][0]; i++)
        hdrs[i] = ctx->headers[i];

    /* The one GET that never follows a redirect (refresh spec 8): a 3xx is "Error: Redirect
     * refused (HTTP n)", and the key is not re-sent. Opens through the AI gate. */
    AiHttpResponse resp;
    int rc;
    HINTERNET sess = ns_winhttp_open(NULL);
    if (!sess) {
        memset(&resp, 0, sizeof(resp));
        ns_winhttp_failure_text(GetLastError(), resp.error, sizeof(resp.error));
        rc = -1;
    } else {
        rc = ai_http_get_ex(sess, ctx->url, hdrs[0] ? hdrs : NULL, VL_MAX_REPLY, 120000, &resp, &ctx->nc);
        WinHttpCloseHandle(sess);
    }
    DLOG(DLOG_GENERAL, DLOG_INFO, 0u, "settings.models", "rc=%d status=%d", rc,
         resp.status_code);

    if (rc != 0 || resp.status_code < 200 || resp.status_code >= 300) {
        char err[512];
        if (resp.error[0])
            snprintf(err, sizeof(err), "Error: %s", resp.error);
        else
            snprintf(err, sizeof(err), "Error: HTTP %d", resp.status_code);
        ctx->result = _strdup(err);
        ai_http_response_free(&resp);
        models_post_and_release(ctx);
        return 0;
    }

    /* Parse JSON: {"data": [{"id": "model-name"}, ...]} */
    JsonNode *root = json_parse(resp.body);
    ai_http_response_free(&resp);

    if (!root) {
        ctx->result = _strdup("Error: invalid JSON response");
        models_post_and_release(ctx);
        return 0;
    }

    JsonNode *data = json_obj_get(root, "data");
    if (!data || data->type != JSON_ARRAY) {
        json_free(root);
        ctx->result = _strdup("Error: no 'data' array in response");
        models_post_and_release(ctx);
        return 0;
    }

    /* Build newline-separated list of model IDs */
    size_t cap = 4096;
    char *buf = malloc(cap);
    if (!buf) {
        json_free(root);
        ctx->result = _strdup("Error: out of memory");
        models_post_and_release(ctx);
        return 0;
    }
    size_t pos = 0;
    size_t count = vec_size(&data->as.arr);
    for (size_t i = 0; i < count; i++) {
        JsonNode *item = (JsonNode *)vec_get(&data->as.arr, i);
        if (!item || item->type != JSON_OBJECT) continue;
        const char *id = json_obj_str(item, "id");
        if (!id || !id[0]) continue;
        size_t len = strlen(id);
        if (pos + len + 2 > cap) {
            cap = (pos + len + 2) * 2;
            char *nb = realloc(buf, cap);
            if (!nb) break;
            buf = nb;
        }
        memcpy(buf + pos, id, len);
        pos += len;
        buf[pos++] = '\n';
    }
    buf[pos] = '\0';
    json_free(root);

    ctx->result = buf;
    models_post_and_release(ctx);
    return 0;
}

/* Sync AI instructions edit scroll state to custom scrollbar.
 * csb_sync_edit re-shows the scrollbar whenever the text overflows, so this
 * must do nothing unless the notes edit is the page on screen — the 50 ms
 * timer would otherwise float the notes scrollbar over an unrelated page. */
static void sys_notes_sync_scroll(SettingsDlgData *d)
{
    if (!d || !d->hSysNotesScroll) return;
    if (d->cur_page != SETTINGS_PAGE_AI_BEHAVIOUR) {
        ShowWindow(d->hSysNotesScroll, SW_HIDE);
        return;
    }
    HWND hEdit = GetDlgItem(d->hPage, IDC_AI_SYSTEM_NOTES);
    csb_sync_edit(hEdit, d->hSysNotesScroll, d->sys_notes_line_h);
}

/* ---- Nav owner-draw ------------------------------------------------------
 * The category list is grouped, not collapsible: a caption-style header per
 * group (never selectable) and its pages SP_LG further in. The selected page
 * is a raised fill with a STROKE_BAR accent bar at its left edge; hover is
 * bg_secondary.hover. Row heights and indents come from settings_layout. */

static void draw_nav_item(SettingsDlgData *d, LPDRAWITEMSTRUCT dis)
{
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    const ThemeTokens *tok = &d->tok;   /* the dialog's own theme, not the main window's */
    const int dpi = d->dpi;

    HBRUSH hBg = CreateSolidBrush(theme_cr(tok->bg_secondary.base));
    FillRect(hdc, &rc, hBg);
    DeleteObject(hBg);

    if ((int)dis->itemID < 0) return;
    const int idx = (int)dis->itemID;
    const SettingsNavEntry *e = settings_nav_at(idx);
    if (!e) return;

    SettingsMetrics m;
    settings_metrics_init(&m, dpi);
    const int indent = settings_nav_indent(idx, dpi);

    /* The row's own band: a header after the first has its group gap above. */
    RECT band = rc;
    band.top = rc.bottom - m.nav_item_h;

    SetBkMode(hdc, TRANSPARENT);
    HFONT useFont;
    if (e->is_header) {
        SetTextColor(hdc, theme_cr(tok->text_dim));
        useFont = ns_font_bold(FONT_CAPTION, dpi);
        RECT trc = band;
        trc.left = indent;
        HGDIOBJ old = useFont ? SelectObject(hdc, useFont) : NULL;
        DrawTextA(hdc, e->label, -1, &trc,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (old) SelectObject(hdc, old);
        return;
    }

    const int selected = (dis->itemState & ODS_SELECTED) != 0;
    const int hot = !selected && ns_hover_state_for(&d->nav_hover, idx) != 0;

    /* The fill starts SP_SM left of the text so the bar sits clear of it. */
    RECT fill = band;
    fill.left = indent - ns_scale(SP_SM, dpi);
    fill.right = rc.right - ns_scale(SP_SM, dpi);
    fill.top += ns_scale(1, dpi);
    fill.bottom -= ns_scale(1, dpi);
    if (selected) {
        ns_draw_round_fill(hdc, &fill, ns_scale(R_CTRL, dpi),
                           theme_cr(tok->raised.base), 255);
        RECT bar = fill;
        bar.top += ns_scale(SP_XS, dpi);
        bar.bottom -= ns_scale(SP_XS, dpi);
        bar.right = bar.left + ns_scale(STROKE_BAR, dpi);
        HBRUSH hAcc = CreateSolidBrush(theme_cr(tok->accent.base));
        FillRect(hdc, &bar, hAcc);
        DeleteObject(hAcc);
    } else if (hot) {
        ns_draw_round_fill(hdc, &fill, ns_scale(R_CTRL, dpi),
                           theme_cr(tok->bg_secondary.hover), 255);
    }

    SetTextColor(hdc, theme_cr(selected ? tok->raised.label : tok->text_main));

    /* The keyboard focus is on the list: ring its row, unless the cues are
     * hidden (ODS_NOFOCUSRECT). Not ODS_FOCUS: while it has the focus the
     * list draws this row twice around every paint, first without that flag,
     * so the ring would blink as the pointer moves over the other rows. */
    if (selected && GetFocus() == dis->hwndItem && !(dis->itemState & ODS_NOFOCUSRECT))
        ns_draw_focus_ring(hdc, &fill, theme_cr(tok->focus), dpi);

    useFont = ns_font(FONT_BODY, dpi);
    HGDIOBJ old = useFont ? SelectObject(hdc, useFont) : NULL;
    RECT trc = band;
    trc.left = indent;
    DrawTextA(hdc, e->label, -1, &trc,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (old) SelectObject(hdc, old);
}

/* The nav's tokens: d->theme resolved. At create, and again whenever the
 * theme or the DPI is refreshed. */
static void nav_resolve_tokens(SettingsDlgData *d)
{
    if (d && d->theme) ui_theme_resolve(d->theme, &d->tok);
    /* The nav keeps a native vertical scrollbar; dress it for the theme. */
    if (d && d->hNav && d->theme) ns_control_native_scrollbar_theme(d->hNav, d->tok.is_dark);
}

/* Give every nav row its height (a header after the first is taller). */
static void nav_apply_heights(SettingsDlgData *d)
{
    SettingsMetrics m;
    settings_metrics_init(&m, d->dpi);
    int n = settings_nav_count();
    for (int i = 0; i < n; i++)
        SendMessage(d->hNav, LB_SETITEMHEIGHT, (WPARAM)i,
                    (LPARAM)MAKELONG(settings_nav_row_h(&m, i), 0));
}

static void nav_invalidate_item(HWND hNav, int idx)
{
    RECT r = { 0 };
    if (idx >= 0 && SendMessage(hNav, LB_GETITEMRECT, (WPARAM)idx, (LPARAM)&r) != LB_ERR)
        InvalidateRect(hNav, &r, FALSE);
}

/* The nav list's subclass: hover tracking, and the keys and clicks that must
 * never rest on a group header. dwRef is the SettingsDlgData. */
static LRESULT CALLBACK nav_list_proc(HWND hwnd, UINT msg, WPARAM wParam,
                                      LPARAM lParam, UINT_PTR id, DWORD_PTR dwRef)
{
    SettingsDlgData *d = (SettingsDlgData *)dwRef;
    (void)id;
    switch (msg) {
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        LRESULT r = SendMessage(hwnd, LB_ITEMFROMPOINT, 0, lParam);
        int idx = (HIWORD(r) == 0) ? (int)LOWORD(r) : -1;
        const SettingsNavEntry *e = settings_nav_at(idx);
        int is_header = (e != NULL && e->is_header);
        if (msg != WM_MOUSEMOVE) {
            if (is_header) { SetFocus(hwnd); return 0; }   /* a header is not a page */
            break;
        }
        if (!d->nav_hover_tracking) {
            TRACKMOUSEEVENT te = { sizeof(te), TME_LEAVE, hwnd, 0 };
            if (TrackMouseEvent(&te)) d->nav_hover_tracking = 1;
        }
        NsHoverChange ch = ns_hover_move(&d->nav_hover, (e && !is_header) ? idx : -1);
        if (ch.changed) {
            nav_invalidate_item(hwnd, ch.old_id);
            nav_invalidate_item(hwnd, ch.new_id);
        }
        break;
    }
    case WM_MOUSEWHEEL:
        /* The menu scrolls only where it is taller than the window. */
        if (!(GetWindowLong(hwnd, GWL_STYLE) & WS_VSCROLL))
            return SendMessage(GetParent(hwnd), msg, wParam, lParam);
        break;
    case WM_MOUSELEAVE: {
        d->nav_hover_tracking = 0;
        NsHoverChange ch = ns_hover_leave(&d->nav_hover);
        if (ch.changed) nav_invalidate_item(hwnd, ch.old_id);
        break;
    }
    case WM_KEYDOWN:
        if (wParam == VK_UP || wParam == VK_DOWN || wParam == VK_LEFT || wParam == VK_RIGHT ||
            wParam == VK_HOME || wParam == VK_END) {
            int cur = (int)SendMessage(hwnd, LB_GETCURSEL, 0, 0);
            int next;
            if (wParam == VK_HOME)      next = settings_nav_first_page();
            else if (wParam == VK_END)  next = settings_nav_resolve(settings_nav_count() - 1, -1);
            else                        next = settings_nav_step(cur, (wParam == VK_DOWN || wParam == VK_RIGHT) ? 1 : -1);
            if (next >= 0 && next != cur) {
                SendMessage(hwnd, LB_SETCURSEL, (WPARAM)next, 0);
                SendMessage(GetParent(hwnd), WM_COMMAND,
                            MAKEWPARAM(IDC_SETTINGS_NAV, LBN_SELCHANGE), (LPARAM)hwnd);
            }
            return 0;   /* a header is never a stop, and the ends do not wrap */
        }
        break;
    case WM_CHAR: {
        /* Type-ahead: the list's own search selects the match, which may be a
         * group header. A header goes to its first page, not to whichever page
         * the direction of travel would pick. The list's own notification is
         * held back (nav_in_char) and replaced by one for the final row. */
        int before = (int)SendMessage(hwnd, LB_GETCURSEL, 0, 0);
        d->nav_in_char = 1;
        LRESULT r = DefSubclassProc(hwnd, msg, wParam, lParam);
        d->nav_in_char = 0;
        int cur = (int)SendMessage(hwnd, LB_GETCURSEL, 0, 0);
        const SettingsNavEntry *e = settings_nav_at(cur);
        if (e && e->is_header) {
            int first = settings_nav_step(cur, 1);   /* a header's first child page */
            if (first >= 0) {
                cur = first;
                SendMessage(hwnd, LB_SETCURSEL, (WPARAM)cur, 0);
            }
        }
        if (cur >= 0 && cur != before)
            SendMessage(GetParent(hwnd), WM_COMMAND,
                        MAKEWPARAM(IDC_SETTINGS_NAV, LBN_SELCHANGE), (LPARAM)hwnd);
        return r;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, nav_list_proc, 1);
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

/* ---- Relayout ------------------------------------------------------------
 * Single code path for resize, page switch, and scrolling. Positions every
 * control on the current page inside the page host, then repositions the
 * nav pane, page host, and button bar within the main window. */

/* The page host's heading: the page's name, with its group under it. */
static void page_title_set(SettingsDlgData *d)
{
    const char *t = settings_page_title(d->cur_page);
    const char *s = settings_page_subtitle(d->cur_page);
    if (d->hPageTitle) SetWindowText(d->hPageTitle, t ? t : "");
    if (d->hPageSub) SetWindowText(d->hPageSub, s ? s : "");
}

/* Is the row shown now? The dialog's own flag decides (a hint follows its
 * owner, in settings_page_build_with). */
static int row_shown_cb(const SettingsRowDef *def, void *ctx)
{
    SettingsDlgData *d = (SettingsDlgData *)ctx;
    if (def->kind == SROW_TITLE) return 1;
    const SettingsCtrl *c = row_find(d, d->cur_page, def->id);
    return c && c->visible;
}

/* How many caption lines `text` takes in a box `w` px wide. */
static int caption_lines_of(SettingsDlgData *d, const WCHAR *text, int w, int max_lines)
{
    if (w <= 0 || text[0] == L'\0') return 1;
    HDC dc = GetDC(d->hPage);
    HGDIOBJ old = SelectObject(dc, (HGDIOBJ)ns_font(FONT_CAPTION, d->dpi));
    RECT one = { 0, 0, w, 0 }, all = { 0, 0, w, 0 };
    DrawTextW(dc, L"Ag", -1, &one, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextW(dc, text, -1, &all, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(d->hPage, dc);
    int lh = (int)(one.bottom - one.top);
    if (lh < 1) lh = 1;
    int lines = (int)((all.bottom - all.top + lh - 1) / lh);
    if (lines < 1) lines = 1;
    return lines > max_lines ? max_lines : lines;
}

/* ... and the text of static `h` in particular. */
static int caption_lines(SettingsDlgData *d, HWND h, int w, int max_lines)
{
    WCHAR text[512];
    text[0] = L'\0';
    GetWindowTextW(h, text, (int)(sizeof(text) / sizeof(text[0])));
    return caption_lines_of(d, text, w, max_lines);
}

/* Place `h` (or hide it when it is NULL, nothing). */
static void place(HWND h, const SettingsRect *r)
{
    if (!h) return;
    SetWindowPos(h, NULL, r->x, r->y, r->w, r->h, SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(h, SW_SHOW);
}

static void hide_ctrl(const SettingsCtrl *c)
{
    if (c->hLabel)  ShowWindow(c->hLabel, SW_HIDE);
    if (c->hCtrl)   ShowWindow(c->hCtrl, SW_HIDE);
    if (c->hExtra)  ShowWindow(c->hExtra, SW_HIDE);
    if (c->hExtra2) ShowWindow(c->hExtra2, SW_HIDE);
}

/* Move the two rect tools (the controls that can be disabled) to their
 * rows; an empty rect while the row is hidden. */
static void move_rect_tips(SettingsDlgData *d)
{
    if (d->hTip) {
        static const int k_rect_tools[] = { IDC_AUTOCONNECT_COMBO,
                                            IDC_DBG_RECORDER_LEVEL };
        for (size_t i = 0; i < sizeof(k_rect_tools) / sizeof(k_rect_tools[0]); i++) {
            HWND hc = GetDlgItem(d->hPage, k_rect_tools[i]);
            if (hc && (GetWindowLongA(hc, GWL_STYLE) & WS_VISIBLE) != 0) {
                RECT rc;
                GetWindowRect(hc, &rc);
                MapWindowPoints(NULL, d->hPage, (POINT *)&rc, 2);
                ns_tip_move_rect(d->hTip, d->hPage, (UINT_PTR)k_rect_tools[i], &rc);
            } else {
                ns_tip_move_rect(d->hTip, d->hPage, (UINT_PTR)k_rect_tools[i], NULL);
            }
        }
    }
}

/* The current page: builds its rows from its table (settings_pages.c), sizes the captions
 * to their text, lets the System instructions box take the leftover height,
 * and positions every control by its row's geometry. */
static void relayout_page(SettingsDlgData *d, const SettingsMetrics *m,
                          int content_w, int content_h)
{
    SettingsPageRow rows[SETTINGS_PAGE_ROWS_MAX];
    const SettingsRowDef *defs[SETTINGS_PAGE_ROWS_MAX];
    SettingsCtrl *cs[SETTINGS_PAGE_ROWS_MAX];
    int n = settings_page_build_with(d->cur_page, row_shown_cb, d, rows, defs,
                                     SETTINGS_PAGE_ROWS_MAX);
    const int gap_px = m->gap;
    for (int i = 0; i < n; i++) {
        cs[i] = (defs[i]->kind == SROW_TITLE) ? NULL : row_find(d, d->cur_page, defs[i]->id);
        if (!cs[i]) continue;
        /* the row's companions are the ones the dialog made */
        SettingsRowSpec *sp = &rows[i].spec;
        if (!cs[i]->hExtra) sp->extra_w = 0;
        if (!cs[i]->hExtra2) sp->extra2_w = 0;
        if (cs[i]->extra_off && sp->extra_w > 0) {
            /* the Other box is not there: the drop-down keeps its own width */
            int own = sp->ctrl_w - sp->extra_w - (gap_px * 96 + m->dpi / 2) / m->dpi;
            sp->ctrl_w = own > 0 ? own : 0;
        }
        sp->extra_off = cs[i]->extra_off;
    }

    /* The captions wrap in the width the scrollbar leaves, and the scrollbar
     * is there when the page is taller than the viewport: settle it in two
     * passes (a caption can only get shorter with more room). */
    int usable_w = content_w;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < n; i++) {
            if (rows[i].kind != SROW_HINT && rows[i].kind != SROW_NOTE) continue;
            if (!cs[i]) continue;
            SettingsRowGeom g;
            settings_page_row_geom(m, rows, n, i, usable_w, 0, &g);
            rows[i].lines = caption_lines(d, cs[i]->hCtrl, g.ctrl.w,
                                          rows[i].kind == SROW_HINT ? 2 : 4);
        }
        if (pass == 0 && settings_page_rows_height(m, rows, n) > content_h &&
            content_w > CSB_WIDTH) {
            usable_w = content_w - CSB_WIDTH;
            continue;
        }
        break;
    }
    int si = settings_page_stretch_index(rows, n);
    if (si >= 0)
        rows[si].lines = settings_page_stretch_lines(m, rows, n, content_h, si);

    int page_h = settings_page_rows_height(m, rows, n);
    int scroll_max = settings_scroll_max(content_h, page_h);
    d->scroll = settings_scroll_clamp(d->scroll, scroll_max);
    d->page_h = page_h;
    d->view_h = content_h;
    /* The F1 help is anchored to a screen spot: scrolling the page leaves it
     * behind, so it goes. */
    if (d->tip_focus && d->scroll != d->tip_scroll) help_pop_hide(d);

    int show_scroll = scroll_max > 0;
    usable_w = content_w - (show_scroll ? CSB_WIDTH : 0);
    if (usable_w < 0) usable_w = 0;

    if (show_scroll) {
        int sx = content_w - CSB_WIDTH;
        SetWindowPos(d->hPageScroll, NULL, sx, 0, CSB_WIDTH, content_h,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        ShowWindow(d->hPageScroll, SW_SHOWNOACTIVATE);
        int pmax = page_h > 0 ? page_h - 1 : 0;
        csb_set_range(d->hPageScroll, 0, pmax, content_h);
        csb_set_pos(d->hPageScroll, d->scroll);
    } else if (d->hPageScroll) {
        ShowWindow(d->hPageScroll, SW_HIDE);
    }

    /* Whatever the page does not show now. */
    char placed[MAX_SETTINGS_CTRLS];
    memset(placed, 0, sizeof(placed));
    for (int i = 0; i < n; i++)
        if (cs[i]) placed[cs[i] - d->ctrls] = 1;
    for (int i = 0; i < d->n_ctrls; i++)
        if (!placed[i]) hide_ctrl(&d->ctrls[i]);

    SettingsRect rules[4];
    int n_rules = 0;
    const int keydepth = ns_key_depth(m->dpi);
    for (int i = 0; i < n; i++) {
        SettingsRowGeom g;
        settings_page_row_geom(m, rows, n, i, usable_w, d->scroll, &g);
        SettingsCtrl *c = cs[i];
        switch (rows[i].kind) {
        case SROW_TITLE:
            place(d->hPageTitle, &g.label);
            place(d->hPageSub, &g.ctrl);
            break;
        case SROW_SECTION: {
            if (!c) break;
            /* the heading is as wide as its text; the rule runs on from it */
            char txt[96];
            txt[0] = '\0';
            GetWindowTextA(c->hCtrl, txt, (int)sizeof(txt));
            HDC dc = GetDC(d->hPage);
            HGDIOBJ old = SelectObject(dc, (HGDIOBJ)ns_font(FONT_TITLE, d->dpi));
            SIZE ext = { 0, 0 };
            GetTextExtentPoint32A(dc, txt, (int)strlen(txt), &ext);
            SelectObject(dc, old);
            ReleaseDC(d->hPage, dc);
            SettingsRect lab = g.label;
            if (ext.cx + 2 < lab.w) lab.w = (int)ext.cx + 2;
            place(c->hCtrl, &lab);
            if (n_rules < 4 && g.rule.w > 0) {
                int rx = settings_section_rule_x(m, &g, (int)ext.cx);
                rules[n_rules].x = rx;
                rules[n_rules].y = g.rule.y;
                rules[n_rules].w = g.rule.x + g.rule.w - rx;
                rules[n_rules].h = g.rule.h;
                n_rules++;
            }
            break;
        }
        case SROW_FIELD: {
            if (!c) break;
            SettingsRect crc = g.ctrl;
            if (c->hExtra2) {
                SettingsRect r2 = g.extra2;
                if (is_key_button(c->hExtra2)) r2.h += keydepth;
                place(c->hExtra2, &r2);
                if (is_combo_class(c->hExtra2)) combo_fit_height(c->hExtra2, m);
            }
            if (c->hExtra) {
                SettingsRect erc = g.extra;
                if (is_combo_class(c->hExtra))
                    erc.h = m->form_ctrl_h + ns_scale(200, m->dpi);
                else if (is_key_button(c->hExtra))
                    erc.h += keydepth;
                SetWindowPos(c->hExtra, NULL, erc.x, erc.y, erc.w, erc.h,
                             SWP_NOZORDER | SWP_NOACTIVATE);
                if (is_combo_class(c->hExtra)) combo_fit_height(c->hExtra, m);
                ShowWindow(c->hExtra, c->extra_off ? SW_HIDE : SW_SHOW);
            }
            crc.w -= c->reserve_w;
            if (crc.w < 0) crc.w = 0;
            if (is_combo_class(c->hCtrl))
                crc.h = m->form_ctrl_h + ns_scale(200, m->dpi);
            else if (is_key_button(c->hCtrl))
                crc.h += keydepth;
            if (c->hLabel) place(c->hLabel, &g.label);
            place(c->hCtrl, &crc);
            if (is_combo_class(c->hCtrl)) combo_fit_height(c->hCtrl, m);
            /* Sizing an editable combo selects its text: not one the user is in. */
            if (c->page == SETTINGS_PAGE_VOICE && is_combo_class(c->hCtrl) && !IsChild(c->hCtrl, GetFocus()))
                SendMessage(c->hCtrl, CB_SETEDITSEL, 0, MAKELPARAM(-1, 0));
            break;
        }
        case SROW_CHECK:
            /* The Voice page's long tickbox texts may run into the right pad rather than be cut. */
            if (c && c->page == SETTINGS_PAGE_VOICE) g.ctrl.w += m->pad;
            /* fall through */
        case SROW_HINT:
        case SROW_NOTE:
        case SROW_WIDE:
            if (c) place(c->hCtrl, &g.ctrl);
            break;
        default:
            break;
        }
    }
    int moved = (n_rules != d->n_rules);
    for (int k = 0; !moved && k < n_rules; k++)
        moved = memcmp(&rules[k], &d->rules[k], sizeof(rules[k])) != 0;
    if (moved) {
        memcpy(d->rules, rules, sizeof(rules[0]) * (size_t)n_rules);
        d->n_rules = n_rules;
        InvalidateRect(d->hPage, NULL, TRUE);   /* the rules are painted on the background */
    }

    move_rect_tips(d);

    /* Reposition the AI notes scrollbar flush against the notes edit. */
    {
        HWND hNotes = GetDlgItem(d->hPage, IDC_AI_SYSTEM_NOTES);
        if (hNotes && d->hSysNotesScroll &&
            d->cur_page == SETTINGS_PAGE_AI_BEHAVIOUR) {
            RECT erc;
            GetWindowRect(hNotes, &erc);
            POINT pt = { erc.right, erc.top };
            ScreenToClient(d->hPage, &pt);
            int eh = erc.bottom - erc.top;
            SetWindowPos(d->hSysNotesScroll, NULL, pt.x, pt.y, CSB_WIDTH, eh,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            sys_notes_sync_scroll(d);
        } else if (d->hSysNotesScroll) {
            ShowWindow(d->hSysNotesScroll, SW_HIDE);
        }
    }
}

static void relayout(HWND hwnd, SettingsDlgData *d)
{
    if (!d) return;

    RECT rc;
    GetClientRect(hwnd, &rc);

    SettingsMetrics m;
    settings_metrics_init(&m, d->dpi);

    SettingsRect nav, content, buttons;
    settings_layout_regions(rc.right, rc.bottom, &m, &nav, &content, &buttons);

    SetWindowPos(d->hNav, NULL, nav.x, nav.y, nav.w, nav.h,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    /* The layout module tiles the panes edge to edge, so inset the page host
     * by one column to leave the divider between nav and content visible —
     * the main window paints it in WM_ERASEBKGND. */
    int page_w = content.w - 1;
    if (page_w < 0) page_w = 0;
    SetWindowPos(d->hPage, NULL, content.x + 1, content.y, page_w, content.h,
                 SWP_NOZORDER | SWP_NOACTIVATE);

    int by = buttons.y + (buttons.h - m.btn_h) / 2;
    int cancel_x = buttons.x + buttons.w - m.pad - m.btn_w;
    SetWindowPos(d->hBtnCancel, NULL, cancel_x, by, m.btn_w, m.btn_h + ns_key_depth(d->dpi),
                 SWP_NOZORDER | SWP_NOACTIVATE);
    int ok_x = cancel_x - m.gap - m.btn_w;
    SetWindowPos(d->hBtnOK, NULL, ok_x, by, m.btn_w, m.btn_h + ns_key_depth(d->dpi),
                 SWP_NOZORDER | SWP_NOACTIVATE);

    int fh = ns_scale(16, m.dpi);
    int fy = buttons.y + (buttons.h - fh) / 2;
    int sw = ns_scale(SETTINGS_SAVED_W, m.dpi);   /* "Saved", left of Save */
    int saved_x = ok_x - m.gap - sw;
    SetWindowPos(d->hSaved, NULL, saved_x, by, sw, m.btn_h,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    int fw = saved_x - m.gap - (buttons.x + m.pad);
    if (fw < 0) fw = 0;
    SetWindowPos(d->hFooter, NULL, buttons.x + m.pad, fy, fw, fh,
                 SWP_NOZORDER | SWP_NOACTIVATE);

    relayout_page(d, &m, page_w, content.h);
}

/* The page was scrolled from `old` to d->scroll. Scrolling only moves what
 * relayout() placed: no measuring and no resizing (which would reset the combo
 * boxes), so a step is cheap. The page is painted before returning, because a
 * thumb drag sends moves faster than WM_PAINT would otherwise get a turn. */
static void page_scrolled(SettingsDlgData *d, int old)
{
    d->scroll = settings_scroll_clamp(d->scroll,
                                      settings_scroll_max(d->view_h, d->page_h));
    csb_set_pos(d->hPageScroll, d->scroll);
    const int dy = old - d->scroll;
    if (dy == 0) return;
    if (d->tip_focus && d->scroll != d->tip_scroll) help_pop_hide(d);

    /* Only what is shown: the other pages' controls (hidden) are placed by the
     * relayout() that shows them. One deferred batch: moving them one at a time
     * costs far more. */
    HDWP batch = BeginDeferWindowPos(MAX_SETTINGS_CTRLS);
    for (HWND h = GetWindow(d->hPage, GW_CHILD); h && batch;
         h = GetWindow(h, GW_HWNDNEXT)) {
        if (h == d->hPageScroll || !(GetWindowLongA(h, GWL_STYLE) & WS_VISIBLE))
            continue;
        RECT rc;
        GetWindowRect(h, &rc);
        MapWindowPoints(NULL, d->hPage, (POINT *)&rc, 2);
        batch = DeferWindowPos(batch, h, NULL, rc.left, rc.top + dy, 0, 0,
                               SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                               SWP_NOREDRAW | SWP_NOCOPYBITS);
    }
    if (batch) EndDeferWindowPos(batch);
    for (int i = 0; i < d->n_rules; i++) d->rules[i].y += dy;
    move_rect_tips(d);
    RedrawWindow(d->hPage, NULL, NULL,
                 RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN |
                 RDW_UPDATENOW);
}

void caption_set_textw(SettingsDlgData *d, HWND h, const WCHAR *text)
{
    if (!d || !h || !text) return;
    WCHAR now[512];
    now[0] = L'\0';
    GetWindowTextW(h, now, (int)(sizeof(now) / sizeof(now[0])));
    if (wcscmp(now, text) == 0) return;
    /* Measured in the box the row has now, before and after: only a change in
     * the line count moves the rows below. A row that is not on screen is laid
     * out whenever it next shows. */
    int relay = 0;
    if (d->hPage && d->hDlg && IsWindowVisible(h)) {
        int max_lines = 4;
        for (int i = 0; i < d->n_ctrls; i++)
            if (d->ctrls[i].hCtrl == h && d->ctrls[i].def) {
                max_lines = d->ctrls[i].def->kind == SROW_HINT ? 2 : 4;
                break;
            }
        RECT rc;
        GetClientRect(h, &rc);
        relay = caption_lines_of(d, now, (int)rc.right, max_lines) !=
                caption_lines_of(d, text, (int)rc.right, max_lines);
    }
    SetWindowTextW(h, text);
    InvalidateRect(h, NULL, TRUE);
    if (relay) {
        relayout(d->hDlg, d);
        InvalidateRect(d->hPage, NULL, TRUE);
    }
}

void caption_set_text(SettingsDlgData *d, HWND h, const char *text)
{
    WCHAR w[512];
    if (!text || MultiByteToWideChar(CP_ACP, 0, text, -1, w, (int)(sizeof(w) / sizeof(w[0]))) <= 0)
        w[0] = L'\0';
    caption_set_textw(d, h, w);
}

/* The clear-text warning under Base URL: shown while the provider is
 * "custom" and the typed URL is plain http to a host that is not loopback.
 * sync() only sets the flag (returns 1 if it changed); update() also relays
 * the page out. The URL is read as typed; nothing here changes what is saved. */
static int ai_url_warn_apply(SettingsDlgData *d)
{
    if (!d || !d->ctrl_ai_url_warn) return 0;
    int sel = (int)SendDlgItemMessage(d->hPage, IDC_AI_PROVIDER_COMBO,
                                      CB_GETCURSEL, 0, 0);
    int show = 0;
    if (sel >= 0 && sel < NUM_AI_PROVIDERS &&
        _stricmp(k_ai_providers[sel], "custom") == 0) {
        char url[512];
        url[0] = '\0';
        GetDlgItemText(d->hPage, IDC_AI_CUSTOM_URL, url, (int)sizeof(url));
        show = net_url_cleartext_remote(url);
    }
    int changed = (d->ctrl_ai_url_warn->visible != show);
    d->ctrl_ai_url_warn->visible = show;
    return changed;
}

/* The Enable AI assistant box decides whether the rest of the three AI pages
 * can be used: every control on them, the box itself excepted, is enabled
 * only while it is ticked. Refresh also needs the gate open, because a key
 * typed here is not used (ns_winhttp_open refuses) until the setting is saved
 * on. Called when the box is clicked and when a model fetch ends. */
static void ai_enable_sync(SettingsDlgData *d)
{
    if (!d || !d->hPage) return;
    int on = (IsDlgButtonChecked(d->hPage, IDC_AI_ENABLE) == BST_CHECKED);
    HWND box = GetDlgItem(d->hPage, IDC_AI_ENABLE);
    for (int i = 0; i < d->n_ctrls; i++) {
        const SettingsCtrl *c = &d->ctrls[i];
        if (c->page != SETTINGS_PAGE_AI_PROVIDER &&
            c->page != SETTINGS_PAGE_AI_BEHAVIOUR &&
            c->page != SETTINGS_PAGE_AI_WEB)
            continue;
        /* A section's heading and the switch's own hint stay as they are. */
        if (c->def && (c->def->kind == SROW_SECTION ||
                       (c->def->kind == SROW_HINT && c->def->help == SH_AI_ENABLE)))
            continue;
        if (c->hLabel) EnableWindow(c->hLabel, on ? TRUE : FALSE);
        if (c->hCtrl && c->hCtrl != box) EnableWindow(c->hCtrl, on ? TRUE : FALSE);
        if (c->hExtra)  EnableWindow(c->hExtra, on ? TRUE : FALSE);
        if (c->hExtra2) EnableWindow(c->hExtra2, on ? TRUE : FALSE);
    }
    HWND refresh = GetDlgItem(d->hPage, IDC_AI_REFRESH);
    if (refresh)
        EnableWindow(refresh, (on && ai_gate_on() && !d->models) ? TRUE : FALSE);
}

/* ---- Voice page ---------------------------------------------------------- *
 * core/voice_page decides what the page shows and what a save writes. Here the
 * controls are read, handed to it, and its answer shown. */

/* The Provider list's order. The page maps by id, never by table position. */
static const char *const k_voice_providers[] = { "mistral", "gemini", "openai", "groq", "custom" };
#define NUM_VOICE_PROVIDERS ((int)(sizeof(k_voice_providers) / sizeof(k_voice_providers[0])))

/* The Voice page follows the two switches in this dialog, not the saved
 * ones: Enable voice needs the AI tick, every other row needs both. */
int voice_ai_ticked(const SettingsDlgData *d)
{
    return IsDlgButtonChecked(d->hPage, IDC_AI_ENABLE) == BST_CHECKED;
}

int voice_ticked(const SettingsDlgData *d)
{
    return IsDlgButtonChecked(d->hPage, IDC_VOICE_ENABLE) == BST_CHECKED;
}

static int voice_checked(const SettingsDlgData *d, int id)
{
    return IsDlgButtonChecked(d->hPage, id) == BST_CHECKED;
}

/* The Provider list's selection ("" before it exists). */
static const char *voice_ui_provider(const SettingsDlgData *d)
{
    int sel = (int)SendDlgItemMessage(d->hPage, IDC_VOICE_PROVIDER, CB_GETCURSEL, 0, 0);
    return (sel >= 0 && sel < NUM_VOICE_PROVIDERS) ? k_voice_providers[sel] : "";
}

static void voice_ui_provider_select(const SettingsDlgData *d, const char *id)
{
    int sel = -1;
    for (int i = 0; i < NUM_VOICE_PROVIDERS; i++)
        if (strcmp(k_voice_providers[i], id) == 0) sel = i;
    SendDlgItemMessage(d->hPage, IDC_VOICE_PROVIDER, CB_SETCURSEL, (WPARAM)sel, 0);
}

/* The server address box, a pasted endpoint trimmed to its base. Text that is
 * not a URL is kept as typed, so the user sees what they entered. */
static void voice_ui_url(const SettingsDlgData *d, int id, char *out, size_t cap)
{
    char raw[512], norm[512];
    raw[0] = '\0';
    GetDlgItemText(d->hPage, id, raw, (int)sizeof(raw));
    const char *use = raw;
    if (raw[0] && voice_base_url_normalise(raw, norm, sizeof(norm))) use = norm;
    (void)snprintf(out, cap, "%s", use);
}

/* The "Read aloud with" list: item 0 is the Windows voice, then the providers.
 * "" while nothing is chosen. */
static const char *voice_reader_chosen(const SettingsDlgData *d)
{
    size_t n = 0;
    const VoiceAisProvider *tab = voice_ais_providers(&n);
    int sel = (int)SendDlgItemMessage(d->hPage, IDC_VOICE_TTS_PROVIDER, CB_GETCURSEL, 0, 0);
    if (sel == 0) return VOICE_READER_WINDOWS;
    if (sel > 0 && (size_t)(sel - 1) < n) return tab[sel - 1].id;
    return d->voice_view.reader[0] && !voice_ais_provider_find(d->voice_view.reader) &&
           strcmp(d->voice_view.reader, VOICE_READER_WINDOWS) != 0 ? d->voice_view.reader : "";
}

static void voice_reader_select(const SettingsDlgData *d, const char *id)
{
    size_t n = 0;
    const VoiceAisProvider *tab = voice_ais_providers(&n);
    int sel = strcmp(id, VOICE_READER_WINDOWS) == 0 ? 0 : -1;   /* -1: an unknown id shows none */
    for (size_t i = 0; i < n; i++)
        if (strcmp(tab[i].id, id) == 0) sel = (int)i + 1;
    SendDlgItemMessage(d->hPage, IDC_VOICE_TTS_PROVIDER, CB_SETCURSEL, (WPARAM)sel, 0);
}

/* Who reads with the page as it is: the list's choice while the box is ticked. */
static const char *voice_reader_now(const SettingsDlgData *d)
{
    return voice_checked(d, IDC_VOICE_DIFFERENT) ? voice_reader_chosen(d)
                                                 : voice_page_same_reader(voice_ui_provider(d));
}

/* The provider that reads, or NULL (the Windows voice, or an unknown id). */
const VoiceAisProvider *voice_ais_page_provider(const SettingsDlgData *d)
{
    return voice_ais_provider_find(voice_reader_now(d));
}

/* The speech-to-text provider the model lists are seeded from. */
const SttProvider *voice_effective_provider(const SettingsDlgData *d)
{
    return voice_stt_provider_find(voice_ui_provider(d));
}

/* The Speech-to-text model list and text belong to one provider: refilled when
 * another takes over, with the saved model if it is the saved one, else its
 * default. */
static void voice_model_seed(SettingsDlgData *d)
{
    HWND cmb = GetDlgItem(d->hPage, IDC_VOICE_MODEL);
    if (!cmb) return;
    const SttProvider *p = voice_effective_provider(d);
    if (p == d->voice_seeded) return;
    d->voice_seeded = p;
    const char *text = voice_page_model_shown(&d->cfg->settings, d->voice_view.provider,
                                              voice_ui_provider(d), 0);
    SendMessage(cmb, CB_RESETCONTENT, 0, 0);
    if (p && p->models)
        for (size_t i = 0; p->models[i]; i++)
            voice_combo_add_utf8(cmb, p->models[i]);
    if (!text[0] && p && p->models && p->models[0]) text = p->models[0];
    voice_combo_set_utf8(cmb, text);
}

/* The Live text model, the same way. Empty means the provider's default (shown
 * as the cue). */
static void voice_live_seed(SettingsDlgData *d)
{
    HWND cmb = GetDlgItem(d->hPage, IDC_VOICE_LIVE_MODEL);
    if (!cmb) return;
    const char *pid = voice_ui_provider(d);
    if (strcmp(pid, d->voice_live_for) == 0) return;
    (void)snprintf(d->voice_live_for, sizeof(d->voice_live_for), "%s", pid);
    VoiceLiveProvider p = strcmp(pid, "mistral") == 0 ? VLP_MISTRAL
                        : strcmp(pid, "openai") == 0 ? VLP_OPENAI : VLP_NONE;
    SendMessage(cmb, CB_RESETCONTENT, 0, 0);
    const char *const *models = p == VLP_NONE ? NULL : voice_live_models(p);
    for (size_t i = 0; models && models[i]; i++)
        voice_combo_add_utf8(cmb, models[i]);
    voice_combo_set_utf8(cmb, voice_page_model_shown(&d->cfg->settings, d->voice_view.provider,
                                                     pid, 1));
}

/* The voice Play speaks: the combo's choice, with Automatic resolved as
 * voice_choose_auto does ("" = the Windows default voice). */
static const char *voice_win_chosen_id(const SettingsDlgData *d)
{
    int sel = (int)SendDlgItemMessage(d->hPage, IDC_VOICE_WIN_VOICE, CB_GETCURSEL, 0, 0);
    if (sel >= 1 && (size_t)(sel - 1) < d->voice_win_n) return d->voice_win[sel - 1].id;
    if (sel >= 1) return d->cfg->settings.voice_windows_voice;
    int at = voice_choose_auto(d->voice_win, d->voice_win_n);
    return at >= 0 ? d->voice_win[at].id : "";
}

/* ---- Reading boxes ------------------------------------------------------- */

/* Sets the Reading server address edit only when it differs, without its
 * EN_CHANGE reaching the sync. */
static void voice_base_set(SettingsDlgData *d, HWND cb, const char *txt)
{
    char cur[CFG_STR_MAX];
    GetWindowText(cb, cur, (int)sizeof cur);
    if (strcmp(cur, txt) == 0) return;
    d->voice_base_seeding = 1;
    SetWindowText(cb, txt);
    d->voice_base_seeding = 0;
}

/* The text that box shows: the typed base, else a built-in's default and
 * Custom's (or an unknown provider's) empty. */
static const char *voice_ais_base_text(const VoiceAisProvider *p, const char *base_txt)
{
    if (base_txt && base_txt[0]) return base_txt;
    return p && strcmp(p->id, "custom") != 0 ? p->base : "";
}

/* Fills the voice and reading model lists from the provider's seeds, the
 * default first. voice_txt / model_txt / base_txt are the text to show; NULL
 * (or "" for a built-in) means the provider's default. An unknown provider
 * keeps its lists empty and its text. */
static void voice_ais_seed(SettingsDlgData *d, const VoiceAisProvider *p, const char *voice_txt,
                           const char *model_txt, const char *base_txt)
{
    HWND cv = GetDlgItem(d->hPage, IDC_VOICE_AI_VOICE);
    HWND cm = GetDlgItem(d->hPage, IDC_VOICE_AI_MODEL);
    HWND cb = GetDlgItem(d->hPage, IDC_VOICE_TTS_BASE);
    if (!cv || !cm) return;
    SendMessage(cv, CB_RESETCONTENT, 0, 0);
    SendMessage(cm, CB_RESETCONTENT, 0, 0);
    if (!p) {
        if (voice_txt) voice_combo_set_utf8(cv, voice_txt);
        if (model_txt) voice_combo_set_utf8(cm, model_txt);
        if (base_txt && cb) voice_base_set(d, cb, base_txt);
        return;
    }
    for (size_t i = 0; p->voices && p->voices[i]; i++) {
        char shown[CFG_STR_MAX + 80];
        voice_list_seed_shown(p->id, p->voices[i], shown, sizeof(shown));
        voice_combo_add_utf8(cv, shown);
    }
    for (size_t i = 0; p->models && p->models[i]; i++)
        voice_combo_add_utf8(cm, p->models[i]);
    const int deflt = strcmp(p->id, "custom") != 0;      /* Custom has no default */
    const char *dv = deflt && p->voices && p->voices[0] ? p->voices[0] : "";
    const char *dm = deflt && p->models && p->models[0] ? p->models[0] : "";
    char shown[CFG_STR_MAX + 80];
    voice_list_seed_shown(p->id, voice_txt && voice_txt[0] ? voice_txt : dv, shown, sizeof(shown));
    voice_combo_set_utf8(cv, shown);
    voice_combo_set_utf8(cm, model_txt && model_txt[0] ? model_txt : dm);
    if (cb) voice_base_set(d, cb, voice_ais_base_text(p, base_txt));
}

/* The reading boxes (voice, model, address) belong to one provider at a time.
 * They are refilled only when another provider takes over: with its saved
 * values when it is the saved one, else its defaults. */
static void voice_boxes_sync(SettingsDlgData *d)
{
    const char *r = voice_reader_now(d);
    if (!r[0] || strcmp(r, VOICE_READER_WINDOWS) == 0 || strcmp(r, d->voice_boxes_for) == 0)
        return;
    const Settings *sv = &d->cfg->settings;
    const int saved = strcmp(r, sv->voice_tts_provider) == 0;
    voice_ais_seed(d, voice_ais_provider_find(r), saved ? sv->voice_ai_voice : NULL,
                   saved ? sv->voice_ai_tts_model : NULL, saved ? sv->voice_tts_base : NULL);
    (void)snprintf(d->voice_boxes_for, sizeof(d->voice_boxes_for), "%s", r);
}

/* A copy of the saved settings with the AI Provider page's unsaved provider,
 * key and address. It holds keys: free it with voice_page_free. */
static Settings *voice_saved_copy(SettingsDlgData *d)
{
    Settings *c = (Settings *)malloc(sizeof(*c));
    if (!c) return NULL;
    *c = d->cfg->settings;
    int sel = (int)SendDlgItemMessage(d->hPage, IDC_AI_PROVIDER_COMBO, CB_GETCURSEL, 0, 0);
    if (sel >= 0 && sel < NUM_AI_PROVIDERS)
        (void)snprintf(c->ai_provider, sizeof(c->ai_provider), "%s", k_ai_providers[sel]);
    GetDlgItemText(d->hPage, IDC_AI_KEY_EDIT, c->ai_api_key, (int)sizeof(c->ai_api_key));
    GetDlgItemText(d->hPage, IDC_AI_CUSTOM_URL, c->ai_custom_url, (int)sizeof(c->ai_custom_url));
    return c;
}

/* The same with the Voice page's values read into it (nothing saved). */
Settings *voice_page_copy(SettingsDlgData *d)
{
    Settings *c = voice_saved_copy(d);
    if (c) voice_page_read(d, c);
    return c;
}

void voice_page_free(Settings *c)
{
    if (!c) return;
    secure_zero(c, sizeof(*c));
    free(c);
}

/* ---- Keys ---------------------------------------------------------------- */

/* Sets a key edit without counting it as the user's edit. */
static void voice_edit_show(SettingsDlgData *d, int id, int *setting, const char *text)
{
    char cur[CFG_STR_MAX];
    cur[0] = '\0';
    GetDlgItemText(d->hPage, id, cur, (int)sizeof(cur));
    if (strcmp(cur, text) != 0) {
        *setting = 1;
        SetDlgItemText(d->hPage, id, text);
        *setting = 0;
    }
    secure_zero(cur, sizeof(cur));
}

/* The reading key box shows the key typed for this reader, else the saved key
 * where it was entered for this provider and base. */
static void voice_tts_key_follow(SettingsDlgData *d, const Settings *c)
{
    char bind[CFG_STR_MAX];
    voice_page_typed_owner(c, bind, sizeof(bind));
    if (d->voice_tts_key_touched &&
        voice_ais_key_still_bound(d->voice_tts_key_bound, bind)) {
        voice_edit_show(d, IDC_VOICE_TTS_KEY, &d->voice_tts_key_setting, d->voice_tts_key_typed);
        return;
    }
    voice_ais_binding(c, bind, sizeof(bind));
    const Settings *sv = &d->cfg->settings;
    const int match = bind[0] && strcmp(sv->tts_api_key_for, bind) == 0;
    voice_edit_show(d, IDC_VOICE_TTS_KEY, &d->voice_tts_key_setting, match ? sv->tts_api_key : "");
    secure_zero(bind, sizeof(bind));
}

/* The user typed in the reading key box: keep the key and what it is for. */
static void voice_tts_key_typed(SettingsDlgData *d)
{
    Settings *c = voice_page_copy(d);
    if (!c) return;
    char bind[CFG_STR_MAX];
    voice_ais_binding(c, bind, sizeof(bind));
    const Settings *sv = &d->cfg->settings;
    const int showed = bind[0] && strcmp(sv->tts_api_key_for, bind) == 0 && sv->tts_api_key[0];
    secure_zero(d->voice_tts_key_typed, sizeof(d->voice_tts_key_typed));
    GetDlgItemText(d->hPage, IDC_VOICE_TTS_KEY, d->voice_tts_key_typed,
                   (int)sizeof(d->voice_tts_key_typed));
    d->voice_tts_key_touched = voice_page_key_touched(d->voice_tts_key_typed, showed, 0);
    voice_page_typed_owner(c, d->voice_tts_key_bound, sizeof(d->voice_tts_key_bound));
    secure_zero(bind, sizeof(bind));
    voice_page_free(c);
}

/* The key box shows what is saved for the provider now chosen. */
static void voice_key_show_saved(SettingsDlgData *d, int show)
{
    const char *k = show ? voice_page_saved_key(&d->cfg->settings, voice_ui_provider(d)) : "";
    voice_edit_show(d, IDC_VOICE_KEY, &d->voice_key_setting, k);
    d->voice_key_touched = 0;
    d->voice_showed_key = k[0] != '\0';
}

/* Choosing Custom, in either list, needs its address and models: show Advanced,
 * and take that tick back when Custom goes. */
static void voice_advanced_sync(SettingsDlgData *d, int chose_custom)
{
    const int any = strcmp(voice_ui_provider(d), "custom") == 0 ||
                    strcmp(voice_reader_now(d), "custom") == 0;
    const int tick = voice_page_advanced(voice_checked(d, IDC_VOICE_ADVANCED),
                                         &d->voice_adv_by_page, chose_custom, any);
    CheckDlgButton(d->hPage, IDC_VOICE_ADVANCED, tick ? BST_CHECKED : BST_UNCHECKED);
}

/* Sets the server address without it counting as the user's edit. */
static void voice_url_show(SettingsDlgData *d, const char *url)
{
    d->voice_url_setting = 1;
    page_put_text(d, IDC_VOICE_URL, url);
    d->voice_url_setting = 0;
}

/* The tick and the Advanced box after another provider took the list. */
static void voice_provider_moved(SettingsDlgData *d, int chose_custom)
{
    const char *id = voice_ui_provider(d);
    if (!d->voice_tick_touched) {
        const int tick = voice_page_tick_after_provider(&d->voice_view, id);
        CheckDlgButton(d->hPage, IDC_VOICE_DIFFERENT, tick ? BST_CHECKED : BST_UNCHECKED);
        if (tick && (d->voice_view.keep_windows || d->voice_view.never_set_up))
            voice_reader_select(d, VOICE_READER_WINDOWS);
    }
    voice_advanced_sync(d, chose_custom);
}

/* A provider chosen by hand: the one the page opens with comes back as it was. */
static void voice_provider_chosen(SettingsDlgData *d)
{
    Settings *s = voice_saved_copy(d);
    if (!s) return;
    VoicePagePick pick;
    voice_page_choose(s, voice_ui_provider(d), &pick);
    voice_page_free(s);
    d->voice_follows = pick.follows;
    voice_key_show_saved(d, pick.own_key);
    if (pick.set_url) voice_url_show(d, pick.url);
    voice_provider_moved(d, !pick.home && strcmp(voice_ui_provider(d), "custom") == 0);
}

/* The user edited the address or the key: an edit ends following the assistant,
 * and putting it back follows again. */
static void voice_follow_edit(SettingsDlgData *d)
{
    Settings *s = voice_saved_copy(d);
    if (!s) return;
    char url[512], key[CFG_STR_MAX];
    voice_ui_url(d, IDC_VOICE_URL, url, sizeof(url));
    key[0] = '\0';
    GetDlgItemText(d->hPage, IDC_VOICE_KEY, key, (int)sizeof(key));
    d->voice_follows = voice_page_still_follows(s, voice_ui_provider(d), url, key);
    secure_zero(key, sizeof(key));
    voice_page_free(s);
}

/* The assistant changed on its own page: a page that follows it moves too. */
static void voice_assistant_changed(SettingsDlgData *d)
{
    if (!d->voice_follows) return;
    Settings *s = voice_saved_copy(d);
    if (!s) return;
    char provider[32], url[512];
    (void)snprintf(provider, sizeof(provider), "%s", voice_ui_provider(d));
    url[0] = '\0';
    voice_page_follow(s, provider, sizeof(provider), url, sizeof(url));
    const int own_key = voice_page_own_key(s, provider, 1);
    voice_page_free(s);
    char now[512];
    voice_ui_url(d, IDC_VOICE_URL, now, sizeof(now));
    const int custom = strcmp(provider, "custom") == 0;
    const int moved = strcmp(provider, voice_ui_provider(d)) != 0 ||
                      (custom && strcmp(url, now) != 0);
    voice_ui_provider_select(d, provider);
    if (moved && custom) voice_url_show(d, url);
    voice_key_show_saved(d, own_key);    /* the same provider's key may now be used, or not */
    if (moved) voice_provider_moved(d, custom);
}

/* The page as core/voice_page first opens it on the saved settings. */
static void voice_page_show_saved(SettingsDlgData *d)
{
    const Settings *s = &d->cfg->settings;
    voice_page_open(s, &d->voice_view);
    const VoicePageView *v = &d->voice_view;
    voice_ui_provider_select(d, v->provider);
    voice_url_show(d, v->url);
    HWND reading = GetDlgItem(d->hPage, IDC_VOICE_TTS_URL);
    if (reading) voice_base_set(d, reading, s->voice_tts_url);
    voice_key_show_saved(d, v->own_key);
    d->voice_follows = v->follows;
    /* After a save the tickbox stays as the user left it while it says the same. */
    if (!d->voice_tick_touched || strcmp(voice_reader_now(d), v->reader) != 0) {
        CheckDlgButton(d->hPage, IDC_VOICE_DIFFERENT, v->different ? BST_CHECKED : BST_UNCHECKED);
        if (v->different) voice_reader_select(d, v->reader);
    }
    d->voice_tick_touched = 0;
}

/* ---- What shows ---------------------------------------------------------- */

static int voice_cleartext(const char *url)
{
    return url && net_url_cleartext_remote(url);
}

/* The reading key is the hearing key: one Check covers both. */
static int voice_reader_shared(SettingsDlgData *d, const Settings *c)
{
    char url[512];
    voice_ui_url(d, IDC_VOICE_URL, url, sizeof(url));
    return voice_page_reader_shares(voice_ui_provider(d), url, voice_reader_now(d),
                                    c->voice_tts_url, c->voice_tts_base);
}

/* Reads the page, asks core which rows show and what the captions say, and
 * applies it. Returns 1 when a row came or went. */
static int voice_rows_sync(SettingsDlgData *d)
{
    Settings *c = voice_page_copy(d);
    if (!c) return 0;
    voice_tts_key_follow(d, c);

    char provider[32], url[512], key[CFG_STR_MAX], reader[32];
    (void)snprintf(provider, sizeof(provider), "%s", voice_ui_provider(d));
    (void)snprintf(reader, sizeof(reader), "%s", voice_reader_now(d));
    voice_ui_url(d, IDC_VOICE_URL, url, sizeof(url));
    key[0] = '\0';
    GetDlgItemText(d->hPage, IDC_VOICE_KEY, key, (int)sizeof(key));

    VoicePageState in;
    memset(&in, 0, sizeof(in));
    in.voice = voice_ai_ticked(d) && voice_ticked(d);
    in.assistant = voice_ai_ticked(d);
    in.provider = provider;
    in.uses_assistant = voice_page_uses_assistant(c, provider, url, key);
    in.has_key = key[0] != '\0';
    secure_zero(key, sizeof(key));
    in.insecure = voice_cleartext(url);
    in.different = voice_checked(d, IDC_VOICE_DIFFERENT);
    in.reader = reader;
    in.reader_shares = voice_reader_shared(d, c);
    const VoiceAisProvider *rp = voice_ais_provider_find(reader);
    const int custom_reader = strcmp(reader, "custom") == 0;
    /* Unticked, but the address typed in Advanced is another host's. */
    in.base_elsewhere = !in.different && rp && !custom_reader && !in.reader_shares;
    in.reader_insecure = rp && voice_cleartext(custom_reader ? c->voice_tts_url : c->voice_tts_base);
    in.advanced = voice_checked(d, IDC_VOICE_ADVANCED);
    in.finish = (int)SendDlgItemMessage(d->hPage, IDC_VOICE_MODE, CB_GETCURSEL, 0, 0);
    in.key_mode = (int)SendDlgItemMessage(d->hPage, IDC_VOICE_PTT_MODE, CB_GETCURSEL, 0, 0);
    in.check_status = voice_list_status_shown(d, 1);
    in.read_status = voice_list_status_shown(d, 0);
    in.win_voice_missing = d->voice_win_missing && !d->voice_win_touched;
    in.no_uk_voice = !d->voice_uk_installed;
    in.no_echo_cancel = voice_conv_last_aec() == 0;
    VoicePageRows r;
    voice_page_rows(&in, &r);
    if (GetWindowTextLength(d->hVoiceSharedStatus) == 0) r.shared_status = 0;   /* "save first" is said once */

    char line[320];
    voice_page_goes_line(provider, url, in.reader_shares, in.uses_assistant,
                         line, sizeof(line));
    caption_set_text(d, d->hVoiceGoes, line);
    caption_set_text(d, d->hVoiceHears, voice_page_hears_line(in.reader_shares));
    voice_page_key_line(provider, line, sizeof(line));
    caption_set_text(d, d->hVoiceKeyMissing, line);
    voice_page_reads_line(reader, c->voice_tts_url, c->voice_tts_base, line, sizeof(line));
    caption_set_text(d, d->hVoiceReadsGo, line);
    caption_set_text(d, d->hVoiceTalk, voice_page_talk_line(in.finish, in.key_mode));
    {
        Settings tmp;
        memset(&tmp, 0, sizeof(tmp));
        tmp.ai_enabled = in.assistant;
        const char *blocked = opt_feature_blocked_reason(&tmp, OPT_AI);
        caption_set_text(d, d->hVoiceBlock, blocked ? blocked : "");
    }
    HWND keybox = GetDlgItem(d->hPage, IDC_VOICE_KEY);
    SendMessageW(keybox, EM_SETCUEBANNER, TRUE,
                 (LPARAM)(in.uses_assistant ? L"The AI assistant's key" : L""));
    voice_page_free(c);

    unsigned mask = settings_voice_conds(&r, in.advanced, voice_lang_is_other(d),
                                         voice_key_is_other(d),
                                         GetWindowTextLength(d->hVoiceTestNote) > 0);
    if (GetWindowTextLength(d->hVoicePlayNote) > 0) mask |= SPC_V_PLAY_NOTE;
    int changed = 0;
    for (int i = 0; i < d->n_ctrls; i++) {
        SettingsCtrl *sc = &d->ctrls[i];
        if (sc->page != SETTINGS_PAGE_VOICE || !sc->def || sc->def->kind == SROW_HINT) continue;
        const int show = settings_row_shown(sc->def, mask);
        if (sc->visible != show) changed = 1;
        sc->visible = show;
    }
    return changed;
}

/* Play: a conversation's speech is already stopped (the dialog is modal, so the
 * conversation is Paused); it is not ended here. Then speak. The WM_VOICE_TTS
 * messages go to the main window (the Settings window's owner), which reaps the
 * speech thread on VTT_EXITED. sapi.dll loads here, on the click. A provider's
 * voice: the page's unsaved values are resolved and a resolve error shows in
 * the dim note under the Voice row; nothing is sent when it fails. */
static void voice_play_sample(SettingsDlgData *d, int provider_voice)
{
    HWND owner = GetWindow(GetParent(d->hPage), GW_OWNER);
    if (!owner) return;
    if (provider_voice) {
        Settings *c = voice_page_copy(d);
        if (!c) return;
        VoiceAisTarget t;
        char err[160];
        if (!voice_ais_resolve(c, &t, err, sizeof(err))) {
            voice_page_read_msg(c, err, sizeof(err));
            voice_play_note(d, err);
        } else {
            voice_read_win_stop(VRX_SAMPLE);   /* only now that a sample can start */
            voice_play_note(d, voice_ais_sample(owner, &t, voice_ais_key(c, &t), voice_speed_now(d))
                                   ? "" : "Voice is not running.");
        }
        voice_page_free(c);
        return;
    }
    voice_read_win_stop(VRX_SAMPLE);   /* the reading stops cleanly before the sample takes the voice */
    (void)voice_tts_sample(owner, voice_win_chosen_id(d), voice_speed_now(d));
}

/* The window is closing: a paused conversation goes on after it, and its microphone would
 * hear a sample still speaking. Neither call waits to speak of: a stopped Windows sample
 * ends its own thread (VTT_EXITED reaps it); the AI one posts nothing when stopped, so it
 * is quit, its request closed and its thread given 100 ms before it is left to finish. */
static void voice_samples_stop(void)
{
    voice_tts_stop(VOICE_TTS_SAMPLE_TOKEN);
    voice_ais_quit(VOICE_AIS_SAMPLE_TOKEN, 100);
}

/* The Enable voice box is usable only while the AI tick is on; every other
 * Voice row only while both ticks are. The device list and Test only once voice
 * has been saved on. Called wherever ai_enable_sync is, and on every change to
 * the page. */
void voice_enable_sync(SettingsDlgData *d)
{
    if (!d || !d->hPage || !d->hVoiceTalk) return;
    int ai_on = voice_ai_ticked(d);
    int on = ai_on && voice_ticked(d);
    if (!on) voice_test_apply(d, VT_EV_VOICE_OFF);   /* a ticked-off feature ends the Test */
    if (!on) voice_play_note(d, "");
    HWND box = GetDlgItem(d->hPage, IDC_VOICE_ENABLE);
    for (int i = 0; i < d->n_ctrls; i++) {
        const SettingsCtrl *c = &d->ctrls[i];
        if (c->page != SETTINGS_PAGE_VOICE) continue;
        /* The headings and the switch's own hint stay as they are. */
        if (c->def && (c->def->kind == SROW_SECTION ||
                       (c->def->kind == SROW_HINT && c->def->help == SH_VOICE_ENABLE)))
            continue;
        if (c->hLabel) EnableWindow(c->hLabel, on ? TRUE : FALSE);
        if (c->hCtrl && c->hCtrl != box) EnableWindow(c->hCtrl, on ? TRUE : FALSE);
        if (c->hExtra)  EnableWindow(c->hExtra, on ? TRUE : FALSE);
    }
    if (box) EnableWindow(box, ai_on ? TRUE : FALSE);
    voice_model_seed(d);
    voice_live_seed(d);
    voice_boxes_sync(d);
    voice_list_sync(d);                    /* a changed block cancels its fetch; the lines first, the rows read them */
    int changed = voice_rows_sync(d);
    HWND dev = GetDlgItem(d->hPage, IDC_VOICE_DEVICE);
    if (dev) EnableWindow(dev, (on && d->voice_dev_listed) ? TRUE : FALSE);
    HWND gain = GetDlgItem(d->hPage, IDC_VOICE_GAIN);
    if (gain) EnableWindow(gain, (on && (d->voice_dev_listed || d->demo == 2)) ? TRUE : FALSE);   /* the demo shows the slider live */
    /* Test needs the listed microphones (voice saved on); while it runs the
     * button is the Stop control, so it stays enabled. */
    HWND test = GetDlgItem(d->hPage, IDC_VOICE_TEST);
    if (test)
        EnableWindow(test, (on && d->voice_dev_listed) ? TRUE : FALSE);
    voice_list_buttons(d);                 /* last: the loop above enabled every extra with the page */
    if (changed && d->cur_page == SETTINGS_PAGE_VOICE) {
        relayout(GetParent(d->hPage), d);
        InvalidateRect(d->hPage, NULL, TRUE);
    }
}

static void ai_url_warn_sync(SettingsDlgData *d)
{
    (void)ai_url_warn_apply(d);
}

static void ai_url_warn_update(SettingsDlgData *d)
{
    if (!ai_url_warn_apply(d)) return;
    HWND main_wnd = GetParent(d->hPage);
    relayout(main_wnd, d);
    InvalidateRect(d->hPage, NULL, TRUE);
}

static void autoconnect_warn_update(SettingsDlgData *d)
{
    if (!d || !d->ctrl_auto_warn) return;
    int show = settings_autoconnect_warning_visible(
        IsDlgButtonChecked(d->hPage, IDC_AUTOCONNECT_CHECK) == BST_CHECKED);
    if (d->ctrl_auto_warn->visible == show) return;
    d->ctrl_auto_warn->visible = show;
    relayout(GetParent(d->hPage), d);
    InvalidateRect(d->hPage, NULL, TRUE);
}

/* ---- Page host window procedure ------------------------------------------
 * Every page control is a child of this window. It handles theme colours,
 * owner-draw for the refresh button, forwards WM_COMMAND to the main
 * window, and owns scrolling (both the AI notes edit and the whole page). */

/* ---- Voice page: microphones, Test and the meter ------------------------ */

/* The Language drop-down holds the table's labels and "Other..." last. */
static int voice_lang_other_index(void)
{
    size_t n = 0;
    (void)voice_lang_table(&n);
    return (int)n;
}

static int voice_lang_is_other(const SettingsDlgData *d)
{
    return (int)SendDlgItemMessage(d->hPage, IDC_VOICE_LANG, CB_GETCURSEL, 0, 0)
           == voice_lang_other_index();
}

/* Show the Other box and its hint only while "Other..." is picked, and keep the
 * hint's text and tone in step with the box. Relays the page out when a row
 * came or went. */
static void voice_lang_sync(SettingsDlgData *d, int relay)
{
    if (!d || !d->hPage || !d->ctrl_voice_lang || !d->ctrl_voice_lang_hint) return;
    int other = voice_lang_is_other(d);
    int changed = (d->ctrl_voice_lang->extra_off == other) ||
                  (d->ctrl_voice_lang_hint->visible != (other && voice_checked(d, IDC_VOICE_ADVANCED)));
    d->ctrl_voice_lang->extra_off = other ? 0 : 1;
    d->ctrl_voice_lang_hint->visible = other && voice_checked(d, IDC_VOICE_ADVANCED);
    if (other) {
        char txt[64], hint[160];
        txt[0] = '\0';
        GetDlgItemText(d->hPage, IDC_VOICE_LANG_OTHER, txt, (int)sizeof(txt));
        d->voice_lang_tone = voice_lang_other_hint_loaded(txt, d->voice_lang_loaded_other, hint, sizeof(hint));
        caption_set_text(d, d->hVoiceLangHint, hint);
    }
    if (relay && changed && d->cur_page == SETTINGS_PAGE_VOICE) {
        relayout(GetParent(d->hPage), d);
        InvalidateRect(d->hPage, NULL, TRUE);
    }
}

static int voice_key_is_other(const SettingsDlgData *d)
{
    return (int)SendDlgItemMessage(d->hPage, IDC_VOICE_PTT_KEY, CB_GETCURSEL, 0, 0)
           == (int)VOICE_PTT_COUNT;
}

/* The Other key box and its hint show only while "Other..." is picked (as the Language row). */
static void voice_key_sync(SettingsDlgData *d, int relay)
{
    if (!d || !d->hPage || !d->ctrl_voice_ptt || !d->ctrl_voice_ptt_hint) return;
    int other = voice_key_is_other(d);
    int changed = (d->ctrl_voice_ptt->extra_off == other) ||
                  (d->ctrl_voice_ptt_hint->visible != other);
    d->ctrl_voice_ptt->extra_off = other ? 0 : 1;
    d->ctrl_voice_ptt_hint->visible = other;
    if (other) {
        char txt[64], hint[160];
        txt[0] = '\0';
        GetDlgItemText(d->hPage, IDC_VOICE_PTT_KEY_OTHER, txt, (int)sizeof(txt));
        d->voice_key_tone = voice_ptt_other_hint(txt, hint, sizeof(hint));
        caption_set_text(d, d->hVoiceKeyHint, hint);
    }
    if (relay && changed && d->cur_page == SETTINGS_PAGE_VOICE) {
        relayout(GetParent(d->hPage), d);
        InvalidateRect(d->hPage, NULL, TRUE);
    }
}

static void voice_meter_redraw(SettingsDlgData *d)
{
    HWND m = GetDlgItem(d->hPage, IDC_VOICE_METER);
    if (m) InvalidateRect(m, NULL, FALSE);
}

/* The dim line under the meter ("" hides the row). */
/* A note row that shows while it has text. */
static void voice_note_put(SettingsDlgData *d, HWND h, SettingsCtrl *row, const char *text)
{
    if (!h || !row) return;
    caption_set_text(d, h, text);
    int show = text[0] ? 1 : 0;
    if (row->visible != show) {
        row->visible = show;
        if (d->cur_page == SETTINGS_PAGE_VOICE) {
            relayout(d->hDlg, d);
            InvalidateRect(d->hPage, NULL, TRUE);
        }
    }
}

static void voice_test_note(SettingsDlgData *d, const char *text)
{
    voice_note_put(d, d->hVoiceTestNote, d->ctrl_voice_test_note, text);
}

static void voice_play_note(SettingsDlgData *d, const char *text)
{
    voice_note_put(d, d->hVoicePlayNote, d->ctrl_voice_play_note, text);
}

/* The slider's gain in dB (the saved value until the slider exists). */
static int voice_gain_now(const SettingsDlgData *d)
{
    HWND sl = GetDlgItem(d->hPage, IDC_VOICE_GAIN);
    return sl ? voice_gain_clamp(ns_slider_get(sl))
              : voice_gain_clamp(d->cfg->settings.voice_mic_gain_db);
}

/* The slider moved: refresh the "+12 dB" label and, while a Test runs, retune
 * the live capture. */
static void voice_gain_changed(SettingsDlgData *d)
{
    char txt[16];
    voice_gain_label(voice_gain_now(d), txt, sizeof(txt));
    SetDlgItemText(d->hPage, IDC_VOICE_GAIN_VALUE, txt);
    if (d->voice_testing) voice_audio_set_gain(voice_gain_now(d));
}

/* The speed the slider shows (the saved one until the slider exists). */
static int voice_speed_now(const SettingsDlgData *d)
{
    HWND sl = GetDlgItem(d->hPage, IDC_VOICE_SPEED);
    return sl ? voice_speed_percent(ns_slider_get(sl))
              : voice_speed_snap(d->cfg->settings.voice_speed);
}

/* "1.25x" in UTF-16: the sign is not ASCII, so the label is a wide window. */
static void voice_speed_text(int percent, WCHAR *out, int cap)
{
    char txt[16];
    voice_speed_label(percent, txt, sizeof(txt));
    if (!MultiByteToWideChar(CP_UTF8, 0, txt, -1, out, cap)) out[0] = L'\0';
}

/* The endpoint ID the device combo currently stands for ("" = Windows default). */
static const char *voice_dev_selected_id(const SettingsDlgData *d)
{
    int sel = (int)SendDlgItemMessage(d->hPage, IDC_VOICE_DEVICE, CB_GETCURSEL, 0, 0);
    if (sel >= 1 && sel - 1 < d->voice_dev_n) return d->voice_dev[sel - 1].id;
    if (sel >= 1) return d->cfg->settings.voice_input_device;   /* before the list arrives */
    return "";
}

static void voice_test_button_sync(SettingsDlgData *d)
{
    HWND test = GetDlgItem(d->hPage, IDC_VOICE_TEST);
    if (!test) return;
    SetWindowText(test, voice_test_button_label(d->voice_testing));
    InvalidateRect(test, NULL, TRUE);
}

/* Begins a capture on the selected microphone at the slider's gain with a
 * fresh meter. Returns 0 (and leaves nothing running) when voice is off. */
static int voice_test_begin(SettingsDlgData *d)
{
    /* The page was built with voice on; it may have gone off since. */
    if (!voice_gate_on() || !voice_feature_running()) {
        voice_test_note(d, "Voice is not running.");
        return 0;
    }
    voice_test_note(d, "");
    voice_meter_reset(&d->vmeter);
    d->vmeter_tick = GetTickCount64();
    d->voice_gen = voice_audio_capture_begin(voice_dev_selected_id(d), 0, 1, voice_gain_now(d), VOICE_CAP_MS, 0);
    return 1;
}

/* The one place a Test starts, stops or restarts: every trigger names its
 * event and voice_test_next (the tested state machine) decides. */
static void voice_test_apply(SettingsDlgData *d, VoiceTestEvent ev)
{
    if (!d || !d->hPage) return;
    int can_start = voice_ai_ticked(d) && voice_ticked(d) && d->voice_dev_listed;
    VoiceTestAction act = voice_test_next(&d->voice_testing, ev, can_start);
    switch (act) {
    case VT_ACT_START:
        if (!voice_test_begin(d)) d->voice_testing = 0;
        break;
    case VT_ACT_STOP:
        voice_audio_capture_end(0);   /* the test is over, nothing is kept */
        voice_meter_reset(&d->vmeter);
        voice_test_note(d, "");
        break;
    case VT_ACT_RESTART:
        voice_audio_capture_end(0);
        if (!voice_test_begin(d)) d->voice_testing = 0;
        break;
    case VT_ACT_NONE:
    default:
        return;
    }
    voice_test_button_sync(d);
    voice_meter_redraw(d);
}

/* The microphone combo before a list has arrived: the saved one by name, or,
 * while voice is not saved on, one placeholder. */
static void voice_dev_fill(const SettingsDlgData *d, HWND cmb)
{
    const Settings *vs = &d->cfg->settings;
    int sel = 0;
    if (!cmb) return;
    SendMessage(cmb, CB_RESETCONTENT, 0, 0);
    if (d->voice_dev_listed) {
        voice_combo_add_utf8(cmb, "Windows default");
        if (vs->voice_input_device[0])
            sel = voice_combo_add_utf8(cmb, vs->voice_input_device_name[0]
                                                ? vs->voice_input_device_name
                                                : vs->voice_input_device);
    } else {
        SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)"Save to list microphones");
    }
    SendMessage(cmb, CB_SETCURSEL, (WPARAM)sel, 0);
}

/* The device list arrived: refill the combo and keep the selection by ID. */
static void voice_dev_take_list(SettingsDlgData *d, const VoiceDeviceList *l)
{
    char want[256];
    snprintf(want, sizeof(want), "%s", d->voice_dev_touched
                 ? voice_dev_selected_id(d)
                 : d->cfg->settings.voice_input_device);
    d->voice_dev_n = 0;
    for (int i = 0; i < l->n && i < 32; i++) {
        if (WideCharToMultiByte(CP_UTF8, 0, l->dev[i].id, -1, d->voice_dev[d->voice_dev_n].id,
                                (int)sizeof(d->voice_dev[0].id), NULL, NULL) <= 0)
            continue;
        snprintf(d->voice_dev[d->voice_dev_n].name, sizeof(d->voice_dev[0].name),
                 "%s", l->dev[i].name);
        d->voice_dev_n++;
    }
    int sel = 0;
    for (int i = 0; i < d->voice_dev_n; i++)
        if (want[0] && strcmp(want, d->voice_dev[i].id) == 0) sel = i + 1;
    d->voice_dev_missing = (want[0] && sel == 0 && !d->voice_dev_touched) ? 1 : 0;

    char first[300];
    if (d->voice_dev_missing) {
        const Settings *vs = &d->cfg->settings;
        snprintf(first, sizeof(first), "Windows default (saved microphone not found: %s)",
                 vs->voice_input_device_name[0] ? vs->voice_input_device_name
                                                : vs->voice_input_device);
    } else {
        snprintf(first, sizeof(first), "Windows default");
    }
    HWND cmb = GetDlgItem(d->hPage, IDC_VOICE_DEVICE);
    if (!cmb) return;
    SendMessage(cmb, CB_RESETCONTENT, 0, 0);
    voice_combo_add_utf8(cmb, first);
    for (int i = 0; i < d->voice_dev_n; i++)
        voice_combo_add_utf8(cmb, d->voice_dev[i].name);
    SendMessage(cmb, CB_SETCURSEL, (WPARAM)sel, 0);
}

void settings_voice_sample_failed(long hr)
{
    SettingsDlgData *d = g_voice_dlg;   /* cleared in WM_DESTROY before the dialog's data is freed */
    if (!d || !d->hDlg || !IsWindow(d->hDlg) || !d->hPage) return;
    char note[256];
    voice_ais_sample_failure_note_for(voice_ais_page_provider(d) ? voice_ais_page_provider(d)->id : NULL, hr, note, sizeof(note));
    voice_play_note(d, note);
}

int settings_voice_on_audio(WPARAM wp, LPARAM lp)
{
    SettingsDlgData *d = g_voice_dlg;
    if (!d || !d->voice_dev_listed || !d->hPage) return 0;
    switch ((VoiceAudioMsg)wp) {
    case VAM_DEVICES:
        voice_dev_take_list(d, (const VoiceDeviceList *)lp);
        voice_audio_free_devices((VoiceDeviceList *)lp);
        /* A picked microphone that was unplugged is no longer the choice. */
        (void)settings_check(d);
        return 1;
    case VAM_DEVICES_CHANGED:
        voice_audio_enumerate();
        return 1;
    case VAM_LEVEL:
        if (d->voice_testing && voice_cap_gen_accept(VOICE_LEVEL_GEN(lp), d->voice_gen)) {
            {   /* raw window peak 0..32768 into the meter, with the time since the last one */
                int pk = VOICE_LEVEL_PEAK(lp) > 32768 ? 32768 : VOICE_LEVEL_PEAK(lp);
                ULONGLONG now = GetTickCount64();
                ULONGLONG dt = now - d->vmeter_tick;
                d->vmeter_tick = now;
                voice_meter_feed(&d->vmeter, pk, dt > 1000u ? 1000u : (uint32_t)dt);
            }
            voice_meter_redraw(d);
        }
        return 1;
    case VAM_ERROR:
        /* Only a capture error is the Test's result; an enumeration failure
         * (VAE_COM_FAILED) arriving meanwhile is not. */
        if (d->voice_testing && VOICE_ERR_CODE(lp) != VAE_COM_FAILED
            && voice_cap_gen_accept(VOICE_ERR_GEN(lp), d->voice_gen)) {
            voice_test_apply(d, VT_EV_CAPTURE_FAILED);
            switch (VOICE_ERR_CODE(lp)) {
            case VAE_NO_DEVICE:    voice_test_note(d, "No microphone was found."); break;
            case VAE_DEVICE_LOST:  voice_test_note(d, "The microphone stopped responding."); break;
            case VAE_ACCESS_DENIED:
                voice_test_note(d, "Windows may be blocking the microphone: Settings > Privacy & security > Microphone");
                break;
            default:               voice_test_note(d, "The microphone could not be opened."); break;
            }
        }
        return 1;
    case VAM_READY:
        return 1;
    default:
        return 0;
    }
}

/* The meter row: the zoned bar on the left, the verdict on the right. The
 * label's width is reserved from the widest text it can show, measured in
 * the caption font, so the bar does not jump as the verdict changes. */
static void voice_meter_paint(const SettingsDlgData *d, const DRAWITEMSTRUCT *dis)
{
    static const char k_idle[] = "Press Test to check";
    const ThemeTokens *tk = &d->tok;
    HDC hdc = dis->hDC;
    const RECT *rc = &dis->rcItem;
    FillRect(hdc, rc, d->hBrBgPrimary);

    const char *text = k_idle;
    unsigned int text_rgb = tk->text_dim;
    double level = 0.0, hold = 0.0;
    if (d->voice_testing || d->demo == 2) {
        double level_db = d->vmeter.level_db, hold_db = d->vmeter.hold_db;
        VoiceLevelClass c;
        if (d->demo == 2) {
            /* --ui-demo=settings-voice: a fixed GOOD level with a hold tick, no capture. */
            level_db = (VOICE_LEVEL_GOOD_LO_DB + VOICE_LEVEL_GOOD_HI_DB) / 2.0;
            hold_db = level_db + 3.0;
            c = VLEVEL_GOOD;
        } else {
            c = voice_level_classify(voice_meter_window_peak_db(&d->vmeter));
        }
        level = voice_meter_frac(level_db);
        hold = voice_meter_frac(hold_db);
        text = voice_level_label(c);
        switch (c) {
        case VLEVEL_SILENT: text_rgb = tk->text_dim; break;
        case VLEVEL_QUIET:  text_rgb = tk->warning.base; break;
        case VLEVEL_LOUD:   text_rgb = tk->danger.base; break;
        default:            text_rgb = tk->success.base; break;
        }
    }

    HFONT old_font = (HFONT)SelectObject(hdc, ns_font(FONT_CAPTION, d->dpi));
    int label_w = 0;
    {
        const char *all[] = { k_idle, voice_level_label(VLEVEL_SILENT), voice_level_label(VLEVEL_QUIET),
                              voice_level_label(VLEVEL_GOOD), voice_level_label(VLEVEL_HOT),
                              voice_level_label(VLEVEL_LOUD) };
        for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
            wchar_t w[128];
            if (MultiByteToWideChar(CP_UTF8, 0, all[i], -1, w, 128) <= 0) continue;
            SIZE sz;
            if (GetTextExtentPoint32W(hdc, w, (int)wcslen(w), &sz) && sz.cx > label_w)
                label_w = sz.cx;
        }
    }
    int total_w = rc->right - rc->left;
    int gap = ns_scale(SP_MD, d->dpi);
    if (label_w > total_w / 2) label_w = total_w / 2;
    int bar_w = total_w - label_w - gap;

    int row_h = rc->bottom - rc->top;
    int bar_h = ns_scale(SP_MD, d->dpi);
    if (bar_h > row_h) bar_h = row_h;
    if (bar_w > 0) {
        RECT bar = { rc->left, rc->top + (row_h - bar_h) / 2, rc->left + bar_w,
                     rc->top + (row_h - bar_h) / 2 + bar_h };
        const double zf[4] = { voice_meter_frac(VOICE_LEVEL_SILENT_DB),
                               voice_meter_frac(VOICE_LEVEL_GOOD_LO_DB),
                               voice_meter_frac(VOICE_LEVEL_GOOD_HI_DB),
                               voice_meter_frac(VOICE_LEVEL_LOUD_DB) };
        ns_draw_level_meter(hdc, &bar, level, hold, zf, tk);
    }

    wchar_t wt[128];
    if (MultiByteToWideChar(CP_UTF8, 0, text, -1, wt, 128) > 0) {
        RECT tr = { rc->right - label_w, rc->top, rc->right, rc->bottom };
        int old_bk = SetBkMode(hdc, TRANSPARENT);
        COLORREF old_tc = SetTextColor(hdc, theme_cr(text_rgb));
        DrawTextW(hdc, wt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SetTextColor(hdc, old_tc);
        SetBkMode(hdc, old_bk);
    }
    SelectObject(hdc, old_font);
}

static LRESULT CALLBACK SettingsPageProc(HWND hwnd, UINT umsg,
                                         WPARAM wParam, LPARAM lParam)
{
    SettingsDlgData *d = (SettingsDlgData *)(LONG_PTR)
                         GetWindowLongPtr(hwnd, GWLP_USERDATA);

    switch (umsg) {
    case WM_CREATE: {
        LPCREATESTRUCT cs = (LPCREATESTRUCT)lParam;
        SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return 0;
    }

    case WM_ERASEBKGND:
        if (d && d->theme) {
            HDC hdc = (HDC)wParam;
            RECT rc;
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, d->hBrBgPrimary);
            /* The section rules (relayout_page works out where they are). */
            if (d->n_rules > 0) {
                HBRUSH br = CreateSolidBrush(theme_cr(d->theme->border));
                for (int i = 0; i < d->n_rules; i++) {
                    RECT rr = { d->rules[i].x, d->rules[i].y,
                                d->rules[i].x + d->rules[i].w,
                                d->rules[i].y + d->rules[i].h };
                    FillRect(hdc, &rr, br);
                }
                DeleteObject(br);
            }
            return 1;
        }
        break;

    case WM_CTLCOLORSTATIC:
        if (d && d->theme) {
            HWND hCtl = (HWND)lParam;
            const ThemeColors *th = d->theme;
            /* Main text (greyed when disabled) unless the row says otherwise:
             * a hint is dim, a note is dim or (a warning) in the warning
             * colour; so is a verdict on the typed language or key that says
             * it is wrong. */
            COLORREF col = theme_cr(IsWindowEnabled(hCtl) ? d->tok.text_main
                                                          : d->tok.text_disabled);
            if (hCtl == d->hPageSub || hCtl == d->hDbgUsage) {
                col = theme_cr(th->text_dim);
            } else {
                for (int i = 0; i < d->n_ctrls; i++) {
                    const SettingsCtrl *c = &d->ctrls[i];
                    if (c->hCtrl != hCtl || !c->def) continue;
                    if (c->def->kind == SROW_HINT || (c->def->flags & SROW_F_DIM) != 0u) {
                        col = theme_cr(th->text_dim);
                    } else if (c->def->kind == SROW_NOTE) {
                        int warn = (c->def->flags & SROW_F_WARN) != 0u ||
                                   (c->def->id == SRID_N_VOICE_LANG_OTHER && d->voice_lang_tone == 1) ||
                                   (c->def->id == SRID_N_VOICE_KEY_OTHER && d->voice_key_tone == 1);
                        col = warn ? theme_cr(d->tok.warning.base) : theme_cr(th->text_dim);
                    }
                    break;
                }
            }
            SetTextColor((HDC)wParam, col);
            SetBkColor((HDC)wParam, theme_cr(th->bg_primary));
            return (LRESULT)d->hBrBgPrimary;
        }
        break;

    case WM_CTLCOLOREDIT:
        if (d && d->theme) {
            SetTextColor((HDC)wParam, theme_cr(d->theme->text_main));
            SetBkColor((HDC)wParam, theme_cr(d->theme->bg_secondary));
            return (LRESULT)d->hBrBgSecondary;
        }
        break;

    case WM_CTLCOLORLISTBOX:
        if (d && d->theme) {
            SetTextColor((HDC)wParam, theme_cr(d->theme->text_main));
            SetBkColor((HDC)wParam, theme_cr(d->theme->bg_secondary));
            return (LRESULT)d->hBrBgSecondary;
        }
        break;

    case WM_DRAWITEM:
        if (d && d->theme) {
            LPDRAWITEMSTRUCT dis = (LPDRAWITEMSTRUCT)lParam;
            if ((int)dis->CtlID == IDC_AI_REFRESH ||
                (int)dis->CtlID == IDC_DBG_BROWSE ||
                (int)dis->CtlID == IDC_DBG_OPEN ||
                (int)dis->CtlID == IDC_VOICE_TEST ||
                (int)dis->CtlID == IDC_VOICE_STT_CHECK ||
                (int)dis->CtlID == IDC_VOICE_TTS_CHECK ||
                (int)dis->CtlID == IDC_VOICE_PLAY_SAMPLE ||
                (int)dis->CtlID == IDC_VOICE_PLAY_AI_VOICE) {
                draw_themed_button_tok(dis, d->theme, &d->tok, 0);
                return TRUE;
            }
            if ((int)dis->CtlID == IDC_VOICE_METER) {
                voice_meter_paint(d, dis);
                return TRUE;
            }
        }
        break;

    case WM_COMMAND:
        return SendMessage(GetParent(hwnd), WM_COMMAND, wParam, lParam);

    case WM_VSCROLL:
        if (d) {
            HWND hSrc = (HWND)lParam;

            if (hSrc == d->hSysNotesScroll) {
                WORD code = LOWORD(wParam);
                HWND hEdit = GetDlgItem(d->hPage, IDC_AI_SYSTEM_NOTES);
                int first = (int)SendMessage(hEdit, EM_GETFIRSTVISIBLELINE, 0, 0);
                int delta = 0;
                switch (code) {
                case SB_LINEUP:    delta = -1; break;
                case SB_LINEDOWN:  delta =  1; break;
                case SB_PAGEUP:    delta = -3; break;
                case SB_PAGEDOWN:  delta =  3; break;
                case SB_THUMBTRACK:
                case SB_THUMBPOSITION:
                    delta = edit_scroll_line_delta(
                        csb_get_trackpos(d->hSysNotesScroll), first);
                    break;
                case SB_TOP:       delta = -first; break;
                case SB_BOTTOM:    delta = 99999;  break;
                }
                if (delta != 0)
                    SendMessage(hEdit, EM_LINESCROLL, 0, (LPARAM)delta);
                sys_notes_sync_scroll(d);
                return 0;
            }

            if (hSrc == d->hPageScroll) {
                WORD code = LOWORD(wParam);
                RECT rc;
                GetClientRect(hwnd, &rc);
                SettingsMetrics m;
                settings_metrics_init(&m, d->dpi);
                const int before = d->scroll;
                switch (code) {
                case SB_LINEUP:      d->scroll -= m.form_field_h; break;
                case SB_LINEDOWN:    d->scroll += m.form_field_h; break;
                case SB_PAGEUP:      d->scroll -= rc.bottom; break;
                case SB_PAGEDOWN:    d->scroll += rc.bottom; break;
                case SB_THUMBTRACK:
                case SB_THUMBPOSITION:
                    d->scroll = csb_get_trackpos(d->hPageScroll);
                    break;
                case SB_TOP:         d->scroll = 0;          break;
                case SB_BOTTOM:      d->scroll = 0x7FFFFFFF; break;
                }
                page_scrolled(d, before);
                return 0;
            }
        }
        break;

    case WM_MOUSEWHEEL:
        if (d) {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            HWND hHit = WindowFromPoint(pt);
            HWND hNotes = GetDlgItem(d->hPage, IDC_AI_SYSTEM_NOTES);

            if (hNotes && hHit == hNotes && IsWindowVisible(hNotes)) {
                int zdelta = GET_WHEEL_DELTA_WPARAM(wParam);
                int scroll = edit_scroll_wheel_accum(zdelta, WHEEL_DELTA, 3,
                                                     &d->notes_wheel_rem);
                SendMessage(hNotes, EM_LINESCROLL, 0, (LPARAM)scroll);
                sys_notes_sync_scroll(d);
            } else {
                SettingsMetrics m;
                settings_metrics_init(&m, d->dpi);
                const int before = d->scroll;
                d->scroll += settings_wheel_px(GET_WHEEL_DELTA_WPARAM(wParam), WHEEL_DELTA,
                                               3 * m.form_field_h, &d->wheel_rem);
                page_scrolled(d, before);
            }
            return 0;
        }
        break;
    }

    return DefWindowProc(hwnd, umsg, wParam, lParam);
}

/* ---- Debugging page helpers -------------------------------------------------
 * The row table is the Debugging page's in settings_pages.c and the text
 * and number rules are settings_debug.c; this is only the Win32 glue. */

/* The help id of each category's level row, in DlogCat order. */
static const SettingsHelpId k_dbg_level_help[DLOG_CAT_COUNT] = {
    SH_DBG_LEVEL_RENDER, SH_DBG_LEVEL_TERM, SH_DBG_LEVEL_AI,
    SH_DBG_LEVEL_SSH, SH_DBG_LEVEL_SHELL, SH_DBG_LEVEL_GENERAL
};

static void dbg_fill_level_combo(HWND cmb, int level)
{
    for (int l = 0; l < DLOG_LVL_COUNT; l++)
        SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)settings_debug_level_label(l));
    if (level < 0 || level >= DLOG_LVL_COUNT) level = DLOG_DEFAULT_LEVEL;
    SendMessage(cmb, CB_SETCURSEL, (WPARAM)level, 0);
}

/* Show the rows the tickbox calls for: unticked, the tickbox, its hint and the
 * current file; ticked, everything else too (the rows' own conditions). */
static void debug_apply_visibility(SettingsDlgData *d)
{
    unsigned conds = IsDlgButtonChecked(d->hPage, IDC_DBG_ENABLE) == BST_CHECKED
                         ? SPC_DBG_ON : 0u;
    for (int i = 0; i < d->n_ctrls; i++) {
        SettingsCtrl *c = &d->ctrls[i];
        if (c->page == SETTINGS_PAGE_DEBUG && c->def)
            c->visible = settings_row_shown(c->def, conds);
    }
}

/* The directory holding nutshell.exe ("" if it cannot be told). */
static void settings_exe_dir(char *buf, size_t n)
{
    if (!buf || n == 0) return;
    DWORD len = GetModuleFileNameA(NULL, buf, (DWORD)n);
    if (len == 0u || len >= (DWORD)n) { buf[0] = '\0'; return; }
    char *last = strrchr(buf, '\\');
    if (last) *last = '\0';
    else buf[0] = '\0';
}

/* Browse...: pick a folder; one below the exe's folder is shown relative to it. */
static void debug_browse_folder(HWND hwnd, SettingsDlgData *d)
{
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    char disp[MAX_PATH];
    disp[0] = '\0';
    BROWSEINFOA bi;
    memset(&bi, 0, sizeof(bi));
    bi.hwndOwner      = hwnd;
    bi.pszDisplayName = disp;
    bi.lpszTitle      = "Choose the debug log folder";
    bi.ulFlags        = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST pidl = SHBrowseForFolderA(&bi);
    if (pidl) {
        char path[MAX_PATH];
        if (SHGetPathFromIDListA(pidl, path)) {
            char exe_dir[MAX_PATH];
            char rel[DLOG_MAX_PATH];
            settings_exe_dir(exe_dir, sizeof(exe_dir));
            if (dlog_relativize_dir(path, exe_dir, rel, sizeof(rel)))
                SetDlgItemTextA(d->hPage, IDC_DBG_FOLDER, rel);
        }
        CoTaskMemFree(pidl);
    }
    if (SUCCEEDED(hr)) CoUninitialize();
}

/* Open: the folder as typed (resolved the way the logger resolves it), made if
 * it does not exist yet so Explorer has something to show. */
static void debug_open_folder(HWND hwnd, SettingsDlgData *d)
{
    char setting[CFG_STR_MAX];
    char exe_dir[MAX_PATH];
    char dir[DLOG_MAX_PATH];
    GetDlgItemTextA(d->hPage, IDC_DBG_FOLDER, setting, (int)sizeof(setting));
    settings_exe_dir(exe_dir, sizeof(exe_dir));
    if (!dlog_resolve_dir(setting, exe_dir, dir, sizeof(dir))) {
        (void)notice_dlg_msg(hwnd, NOTICE_MSG_LOG_FOLDER_INVALID, NULL, d->theme);
        return;
    }
    const DlogPlatform *pf = dlog_platform_system();
    if (pf && pf->mkdir_p) (void)pf->mkdir_p(dir);
    (void)open_dir_in_explorer(hwnd, dir, "Open Log Folder", d->theme);
}

/* The page's controls: one entry per row of its table (settings_pages.c). */
static void debug_build_page(SettingsDlgData *nd)
{
    const Settings *st = &nd->cfg->settings;
    const int on = st->debug_enabled || nd->demo == 1;
    DlogStatus dst;
    unsigned long long used_bytes = 0;
    unsigned used_files = 0;
    char line[2 * DLOG_MAX_PATH + 320];
    const int P = SETTINGS_PAGE_DEBUG;

    dlog_status(&dst);
    dlog_folder_usage(&used_bytes, &used_files);

    {
        HWND chk = make_check2(nd, IDC_DBG_ENABLE, SH_DBG_ENABLE);
        SendMessage(chk, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
        add_row(nd, P, SH_DBG_ENABLE, NULL, chk, NULL, 1);
    }
    for (int cat = 0; cat < DLOG_CAT_COUNT; cat++) {
        HWND lbl = make_label2(nd, k_dbg_level_help[cat]);
        HWND cmb = make_combo2(nd, IDC_DBG_LEVEL_BASE + cat, CBS_DROPDOWNLIST,
                               k_dbg_level_help[cat]);
        dbg_fill_level_combo(cmb, st->debug_levels[cat]);
        add_row(nd, P, k_dbg_level_help[cat], lbl, cmb, NULL, 1);
    }

    {
        /* A tickbox with its level combo beside it: the row's width covers both. */
        HWND chk = make_check2(nd, IDC_DBG_RECORDER, SH_DBG_RECORDER);
        SendMessage(chk, BM_SETCHECK, st->debug_recorder ? BST_CHECKED : BST_UNCHECKED, 0);
        HWND cmb = make_combo2(nd, IDC_DBG_RECORDER_LEVEL, CBS_DROPDOWNLIST,
                               SH_DBG_RECORDER);
        dbg_fill_level_combo(cmb, st->debug_recorder_level);
        EnableWindow(cmb, st->debug_recorder ? TRUE : FALSE);
        add_row(nd, P, SH_DBG_RECORDER, NULL, chk, cmb, 1);
    }
    {
        HWND chk = make_check2(nd, IDC_DBG_SCREENSHOT, SH_DBG_SCREENSHOT);
        SendMessage(chk, BM_SETCHECK, st->debug_screenshot ? BST_CHECKED : BST_UNCHECKED, 0);
        add_row(nd, P, SH_DBG_SCREENSHOT, NULL, chk, NULL, 1);
    }
    {
        HWND chk = make_check2(nd, IDC_DBG_CONTENT, SH_DBG_CONTENT);
        SendMessage(chk, BM_SETCHECK, st->debug_include_content ? BST_CHECKED : BST_UNCHECKED, 0);
        add_row(nd, P, SH_DBG_CONTENT, NULL, chk, NULL, 1);
        add_row(nd, P, SRID_N_DBG_CONTENT, NULL,
                make_hint(nd, settings_debug_content_note_text()), NULL, 1);
    }

    {
        HWND lbl = make_label2(nd, SH_DBG_FOLDER);
        HWND ed  = make_edit2(nd, st->debug_log_dir, IDC_DBG_FOLDER, 0, SH_DBG_FOLDER);
        SendMessage(ed, EM_SETLIMITTEXT, (WPARAM)(sizeof(st->debug_log_dir) - 1u), 0);
        HWND browse = page_ctrl(nd, "BUTTON", "Browse...", BS_OWNERDRAW,
                                IDC_DBG_BROWSE, SH_DBG_BROWSE);
        HWND open = page_ctrl(nd, "BUTTON", "Open", BS_OWNERDRAW,
                              IDC_DBG_OPEN, SH_DBG_OPEN);
        SettingsCtrl *c = add_row(nd, P, SH_DBG_FOLDER, lbl, ed, browse, 1);
        if (c) c->hExtra2 = open;
    }
    {
        char buf[16];
        (void)snprintf(buf, sizeof(buf), "%d", st->debug_max_file_mb);
        HWND lbl = make_label2(nd, SH_DBG_MAX_FILE);
        HWND ed  = make_edit2(nd, buf, IDC_DBG_MAX_FILE, ES_NUMBER, SH_DBG_MAX_FILE);
        add_row(nd, P, SH_DBG_MAX_FILE, lbl, ed, NULL, 1);
    }
    {
        char buf[16];
        (void)snprintf(buf, sizeof(buf), "%d", st->debug_max_total_mb);
        HWND lbl = make_label2(nd, SH_DBG_MAX_TOTAL);
        HWND ed  = make_edit2(nd, buf, IDC_DBG_MAX_TOTAL, ES_NUMBER, SH_DBG_MAX_TOTAL);
        (void)settings_debug_usage_text(line, sizeof(line), used_bytes, used_files);
        HWND use = page_ctrl(nd, "STATIC", line,
                             SS_LEFT | SS_CENTERIMAGE, 0, SH_DBG_USAGE);
        nd->hDbgUsage = use;
        add_row(nd, P, SH_DBG_MAX_TOTAL, lbl, ed, use, 1);
    }
    {
        HWND lbl = make_label2(nd, SH_DBG_CURRENT);
        (void)settings_debug_current_text(line, sizeof(line), &dst);
        HWND ed = make_edit2(nd, line, IDC_DBG_CURRENT, ES_READONLY, SH_DBG_CURRENT);
        add_row(nd, P, SH_DBG_CURRENT, lbl, ed, NULL, 1);
    }
    add_row(nd, P, SRID_N_DBG_FOLDER, NULL,
            make_hint(nd, "Give this folder to a Claude Code session. AI Assist can "
                          "read it too; what it reads goes to your AI provider. "
                          "Mark issue: Ctrl+Shift+M"),
            NULL, 1);

    debug_apply_visibility(nd);
}

/* Save: read the page back into the settings. Controls that are hidden still
 * hold the stored values, so unticking "Enable debugging" keeps the rest. */
static void debug_read_page(SettingsDlgData *d, Settings *s)
{
    HWND h = d->hPage;
    s->debug_enabled = IsDlgButtonChecked(h, IDC_DBG_ENABLE) == BST_CHECKED ? 1 : 0;
    for (int cat = 0; cat < DLOG_CAT_COUNT; cat++) {
        int sel = (int)SendDlgItemMessage(h, IDC_DBG_LEVEL_BASE + cat, CB_GETCURSEL, 0, 0);
        if (sel >= 0 && sel < DLOG_LVL_COUNT) s->debug_levels[cat] = (unsigned char)sel;
    }
    s->debug_recorder = IsDlgButtonChecked(h, IDC_DBG_RECORDER) == BST_CHECKED ? 1 : 0;
    {
        int sel = (int)SendDlgItemMessage(h, IDC_DBG_RECORDER_LEVEL, CB_GETCURSEL, 0, 0);
        if (sel >= 0 && sel < DLOG_LVL_COUNT) s->debug_recorder_level = (unsigned char)sel;
    }
    s->debug_screenshot = IsDlgButtonChecked(h, IDC_DBG_SCREENSHOT) == BST_CHECKED ? 1 : 0;
    s->debug_include_content = IsDlgButtonChecked(h, IDC_DBG_CONTENT) == BST_CHECKED ? 1 : 0;
    {
        char buf[CFG_STR_MAX];
        GetDlgItemTextA(h, IDC_DBG_FOLDER, buf, (int)sizeof(buf));
        /* Trim spaces; an empty field is the default folder. */
        char *a = buf;
        while (*a == ' ' || *a == '\t') a++;
        size_t n = strlen(a);
        while (n > 0 && (a[n - 1] == ' ' || a[n - 1] == '\t')) a[--n] = '\0';
        (void)snprintf(s->debug_log_dir, sizeof(s->debug_log_dir), "%s", n ? a : "logs");
    }
    {
        char buf[32];
        GetDlgItemTextA(h, IDC_DBG_MAX_FILE, buf, (int)sizeof(buf));
        s->debug_max_file_mb = settings_debug_parse_mb(buf, SETTINGS_DEBUG_FILE_MB_MIN,
                                                       SETTINGS_DEBUG_FILE_MB_MAX,
                                                       s->debug_max_file_mb);
        GetDlgItemTextA(h, IDC_DBG_MAX_TOTAL, buf, (int)sizeof(buf));
        s->debug_max_total_mb = settings_debug_parse_mb(buf, SETTINGS_DEBUG_TOTAL_MB_MIN,
                                                        SETTINGS_DEBUG_TOTAL_MB_MAX,
                                                        s->debug_max_total_mb);
    }
}

/* A number box read at Save: the parsed value when it lies in the entry's
 * range in the help table (0 too, where 0 means "never"), else `current`. */
static int keep_entry(SettingsHelpId id, BOOL parsed_ok, UINT v, int current)
{
    const SettingsHelp *h = settings_help_get((int)id);
    if (!h) return current;
    return settings_entry_or_keep(parsed_ok ? 1 : 0, v, h->min, h->max,
                                  (h->flags & SH_F_ZERO_MEANS_NEVER) != 0, current);
}

/* The Voice page's values, read into *s (Save, the dirty check, and the
 * throw-away copy of Play and Check). Called often: it must give the same
 * answer twice. */
static void voice_page_read(SettingsDlgData *d, Settings *s)
{
    BOOL ok;
    UINT v;
    /* Enable voice is saved as ticked (the assistant's own switch is applied
     * by voice_feature_apply: it needs both). */
    s->voice_enabled = voice_checked(d, IDC_VOICE_ENABLE) ? 1 : 0;
    int leaves_alone;
    const int different = voice_checked(d, IDC_VOICE_DIFFERENT);
    {
        char url[512], key[CFG_STR_MAX], provider[32], reader[32];
        (void)snprintf(provider, sizeof(provider), "%s", voice_ui_provider(d));
        (void)snprintf(reader, sizeof(reader), "%s", voice_reader_chosen(d));
        voice_ui_url(d, IDC_VOICE_URL, url, sizeof(url));
        key[0] = '\0';
        GetDlgItemText(d->hPage, IDC_VOICE_KEY, key, (int)sizeof(key));
        VoicePageChoice c;
        memset(&c, 0, sizeof(c));
        c.provider = provider;
        c.url = url;
        c.key = key;
        c.key_touched = d->voice_key_touched;
        c.showed_key = d->voice_showed_key;
        c.follows = d->voice_follows;
        c.different = different;
        c.reader = reader;
        c.pristine = d->voice_view.pristine;   /* as the saved settings were read */
        leaves_alone = voice_page_leaves_alone(s, &c);
        voice_page_apply(s, &c);
        secure_zero(key, sizeof(key));
    }
    voice_finish_apply((int)SendDlgItemMessage(d->hPage, IDC_VOICE_MODE, CB_GETCURSEL, 0, 0),
                       &s->voice_mode, &s->voice_auto_send);
    voice_combo_text_utf8(GetDlgItem(d->hPage, IDC_VOICE_MODEL),
                          s->voice_stt_model, sizeof(s->voice_stt_model));
    voice_combo_text_utf8(GetDlgItem(d->hPage, IDC_VOICE_LIVE_MODEL),
                          s->voice_stt_live_model, sizeof(s->voice_stt_live_model));
    {
        /* The shown default is stored as "" so a later default follows. */
        const SttProvider *ep = voice_effective_provider(d);
        if (ep && ep->models && ep->models[0] &&
            strcmp(s->voice_stt_model, ep->models[0]) == 0)
            s->voice_stt_model[0] = '\0';
    }
    {
        char other[64];
        other[0] = '\0';
        GetDlgItemText(d->hPage, IDC_VOICE_LANG_OTHER, other, (int)sizeof(other));
        int lsel = (int)SendDlgItemMessage(d->hPage, IDC_VOICE_LANG,
                                           CB_GETCURSEL, 0, 0);
        voice_lang_save_value(lsel, other, d->voice_lang_prev,
                              s->voice_stt_language, sizeof(s->voice_stt_language));
    }
    {
        int sel = (int)SendDlgItemMessage(d->hPage, IDC_VOICE_DEVICE,
                                          CB_GETCURSEL, 0, 0);
        /* "Windows default" clears the choice, unless it stands for a saved
         * microphone that is not plugged in and the user left it alone;
         * a listed microphone sets it; the saved entry shown before the
         * list arrives and the "Save to list microphones" placeholder
         * leave it unchanged. */
        if (d->voice_dev_listed) {
            if (sel == 0) {
                if (!(d->voice_dev_missing && !d->voice_dev_touched)) {
                    s->voice_input_device[0] = '\0';
                    s->voice_input_device_name[0] = '\0';
                }
            } else if (sel - 1 < d->voice_dev_n) {
                (void)snprintf(s->voice_input_device, sizeof(s->voice_input_device),
                               "%s", d->voice_dev[sel - 1].id);
                (void)snprintf(s->voice_input_device_name,
                               sizeof(s->voice_input_device_name),
                               "%s", d->voice_dev[sel - 1].name);
            }
        }
    }
    {
        int sel = (int)SendDlgItemMessage(d->hPage, IDC_VOICE_PTT_KEY,
                                          CB_GETCURSEL, 0, 0);
        char other[64];
        other[0] = '\0';
        GetDlgItemText(d->hPage, IDC_VOICE_PTT_KEY_OTHER, other, (int)sizeof(other));
        s->voice_ptt_key = voice_ptt_save_value(sel, other, d->voice_key_prev);
        sel = (int)SendDlgItemMessage(d->hPage, IDC_VOICE_PTT_MODE,
                                      CB_GETCURSEL, 0, 0);
        if (sel >= 0 && sel < VOICE_MODE_COUNT) s->voice_ptt_mode = sel;
    }
    {
        char pt[32];
        pt[0] = '\0';
        GetDlgItemText(d->hPage, IDC_VOICE_PAUSE, pt, (int)sizeof(pt));
        s->voice_pause_ms = voice_pause_parse(pt, s->voice_pause_ms);
    }
    {
        int vsel = (int)SendDlgItemMessage(d->hPage, IDC_VOICE_WIN_VOICE,
                                           CB_GETCURSEL, 0, 0);
        /* Automatic stores nothing, unless it stands for a saved voice that
         * is not installed and the user left it alone (like the microphone). */
        if (vsel == 0) {
            if (!(d->voice_win_missing && !d->voice_win_touched)) {
                s->voice_windows_voice[0] = '\0';
                s->voice_windows_voice_name[0] = '\0';
            }
        } else if (vsel >= 1 && (size_t)(vsel - 1) < d->voice_win_n) {
            const VoiceInfo *vi = &d->voice_win[vsel - 1];
            (void)snprintf(s->voice_windows_voice, sizeof(s->voice_windows_voice),
                           "%s", vi->id);
            voice_display_name(vi, s->voice_windows_voice_name,
                               sizeof(s->voice_windows_voice_name));
        }
    }
    v = GetDlgItemInt(d->hPage, IDC_VOICE_MIC_DELAY, &ok, FALSE);
    s->voice_mic_delay_ms =
        keep_entry(SH_VOICE_MIC_DELAY, ok, v, s->voice_mic_delay_ms);
    s->voice_mic_gain_db = voice_gain_now(d);
    s->voice_speed = voice_speed_now(d);   /* with any provider, like the voice it reads */
    s->voice_conv_mute_speaking = voice_checked(d, IDC_VOICE_MUTE_SPEAKING) ? 1 : 0;
    /* The reading boxes, only when they belong to the provider now stored. */
    if (!leaves_alone && s->voice_speech_engine == VOICE_SPEECH_AI &&
        strcmp(s->voice_tts_provider, d->voice_boxes_for) == 0) {
        if (different && strcmp(s->voice_tts_provider, "custom") == 0)
            voice_ui_url(d, IDC_VOICE_TTS_URL, s->voice_tts_url, sizeof(s->voice_tts_url));
        s->voice_tts_base[0] = '\0';
        GetDlgItemText(d->hPage, IDC_VOICE_TTS_BASE, s->voice_tts_base, (int)sizeof(s->voice_tts_base));
        {
            /* An ElevenLabs entry shows as "Name . id"; only the id is the voice. */
            char shown[CFG_STR_MAX];
            voice_combo_text_utf8(GetDlgItem(d->hPage, IDC_VOICE_AI_VOICE), shown, sizeof(shown));
            if (!voice_list_value(shown, s->voice_ai_voice, sizeof(s->voice_ai_voice)))
                snprintf(s->voice_ai_voice, sizeof(s->voice_ai_voice), "%s", shown);
        }
        voice_combo_text_utf8(GetDlgItem(d->hPage, IDC_VOICE_AI_MODEL), s->voice_ai_tts_model,
                              sizeof(s->voice_ai_tts_model));
        voice_ais_save_normalise(s);     /* after the voice, model and base; before the binding */
        {
            char raw[2200];
            size_t o = 0;
            raw[0] = '\0';
            GetDlgItemText(d->hPage, IDC_VOICE_AI_STYLE, raw, (int)sizeof(raw));
            for (const char *q = raw; *q && o + 1 < sizeof(s->voice_ai_style); q++)
                if (*q != '\r') s->voice_ai_style[o++] = *q;
            s->voice_ai_style[o] = '\0';
        }
    }
    /* The reading key is rebound only when the user typed it this session, for
     * the reader the page still has; a stale preserved blob goes with a new key.
     * The dialog's state is left alone: the page is read again and again. */
    if (d->voice_tts_key_touched && voice_page_typed_applies(s, d->voice_tts_key_bound)) {
        (void)snprintf(s->tts_api_key, sizeof(s->tts_api_key), "%s", d->voice_tts_key_typed);
        voice_ais_binding(s, s->tts_api_key_for, sizeof(s->tts_api_key_for));
        config_secret_drop_stale_preserved(s->tts_api_key,
            s->tts_api_key_enc_preserved, sizeof(s->tts_api_key_enc_preserved));
    }
}

/* ---- Main window procedure ------------------------------------------------ */

/* AdjustWindowRectExForDpi is Windows 10 1607+; resolved at run time, with
 * the system-DPI call as the fallback. */
static void settings_adjust_rect(RECT *rc, DWORD style, int dpi)
{
    typedef BOOL (WINAPI *AdjustForDpi_fn)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static AdjustForDpi_fn pfn = NULL;
    static int resolved = 0;
    if (!resolved) {
        HMODULE h = GetModuleHandleA("user32.dll");
        if (h) pfn = (AdjustForDpi_fn)(void (*)(void))GetProcAddress(h, "AdjustWindowRectExForDpi");
        resolved = 1;
    }
    if (pfn && pfn(rc, style, FALSE, 0, (UINT)dpi)) return;
    AdjustWindowRect(rc, style, FALSE);
}

/* The fonts that are not the body's: the page heading, each section's heading
 * (FONT_TITLE) and the captions (hints and notes, FONT_CAPTION). Called after
 * the body font has gone onto every child. */
static void apply_row_fonts(SettingsDlgData *d)
{
    HFONT head = ns_font(FONT_HEADING, d->dpi);
    HFONT title = ns_font(FONT_TITLE, d->dpi);
    HFONT cap = ns_font(FONT_CAPTION, d->dpi);
    if (d->hPageTitle && head)
        SendMessage(d->hPageTitle, WM_SETFONT, (WPARAM)head, TRUE);
    for (int i = 0; i < d->n_ctrls; i++) {
        const SettingsCtrl *c = &d->ctrls[i];
        if (!c->def || !c->hCtrl) continue;
        if (c->def->kind == SROW_SECTION && title)
            SendMessage(c->hCtrl, WM_SETFONT, (WPARAM)title, TRUE);
        else if ((c->def->kind == SROW_HINT || c->def->kind == SROW_NOTE) && cap)
            SendMessage(c->hCtrl, WM_SETFONT, (WPARAM)cap, TRUE);
    }
}

/* After d->dpi changed: re-fetch every font from the cache at the new DPI
 * and redo what was sized from the DPI when the controls were created. */
static void dpi_refresh_fonts(SettingsDlgData *d)
{
    d->hDlgFont = ns_font(FONT_BODY, d->dpi);
    if (d->hDlgFont)
        EnumChildWindows(d->hDlg, SetFontProc, (LPARAM)d->hDlgFont);
    apply_row_fonts(d);
    ns_tip_set_dpi(d->hTip, d->dpi, d->hDlgFont);

    nav_resolve_tokens(d);
    nav_apply_heights(d);
    HWND hLang = GetDlgItem(d->hPage, IDC_VOICE_LANG);
    if (hLang)
        SendMessage(hLang, CB_SETDROPPEDWIDTH, (WPARAM)ns_scale(170, d->dpi), 0);

    HWND hEdit = GetDlgItem(d->hPage, IDC_AI_SYSTEM_NOTES);
    if (hEdit && d->hDlgFont) {
        HDC hdc = GetDC(hEdit);
        HGDIOBJ old = SelectObject(hdc, (HGDIOBJ)d->hDlgFont);
        TEXTMETRIC tm;
        GetTextMetrics(hdc, &tm);
        d->sys_notes_line_h = tm.tmHeight + tm.tmExternalLeading;
        if (d->sys_notes_line_h < 1) d->sys_notes_line_h = 16;
        SelectObject(hdc, old);
        ReleaseDC(hEdit, hdc);
    }
}

/* ---- Keyboard path: Tab order and F1 help --------------------------------
 * The dialog is a plain window, not a dialog box, so it does its own key
 * navigation. The order and the stepping are in settings_tab (portable,
 * tested); this is the wiring. */

/* The control a focus window stands for: the edit inside an editable combo
 * is the combo. */
static HWND focus_owner(HWND h)
{
    HWND p = h ? GetParent(h) : NULL;
    if (p && is_combo_class(p)) return p;
    return h;
}

/* Can this control take focus by Tab? Labels, hints and the meter are statics. */
static int tab_focusable(HWND h)
{
    char cls[32];
    if (!h) return 0;
    GetClassNameA(h, cls, (int)sizeof(cls));
    return _stricmp(cls, "Static") != 0;
}

static void tab_item_add(SettingsTabItem *it, HWND *hw, int *n, HWND h,
                         int group, HWND coord_parent)
{
    if (!h || *n >= 2 * MAX_SETTINGS_CTRLS + 8) return;
    RECT rc;
    GetWindowRect(h, &rc);
    /* One common space: the dialog's client coordinates. */
    POINT pt = { rc.left, rc.top };
    ScreenToClient(coord_parent, &pt);
    it[*n].group = group;
    it[*n].x = pt.x;
    it[*n].y = pt.y;
    it[*n].enabled = IsWindowEnabled(h) ? 1 : 0;
    it[*n].visible = IsWindowVisible(h) ? 1 : 0;
    hw[*n] = h;
    (*n)++;
}

/* Tab / Shift+Tab: move the focus to the next control in visual order. */
static void tab_move(SettingsDlgData *d, int dir)
{
    SettingsTabItem it[2 * MAX_SETTINGS_CTRLS + 8];
    HWND hw[2 * MAX_SETTINGS_CTRLS + 8];
    int n = 0;
    tab_item_add(it, hw, &n, d->hNav, STAB_GROUP_NAV, d->hDlg);
    for (int i = 0; i < d->n_ctrls; i++) {
        const SettingsCtrl *c = &d->ctrls[i];
        if (c->page != d->cur_page || !c->visible) continue;
        HWND hs[3] = { c->hCtrl, c->hExtra, c->hExtra2 };
        for (int k = 0; k < 3; k++)
            if (tab_focusable(hs[k]))
                tab_item_add(it, hw, &n, hs[k], STAB_GROUP_PAGE, d->hDlg);
    }
    tab_item_add(it, hw, &n, d->hBtnOK, STAB_GROUP_BUTTONS, d->hDlg);
    tab_item_add(it, hw, &n, d->hBtnCancel, STAB_GROUP_BUTTONS, d->hDlg);

    int order[2 * MAX_SETTINGS_CTRLS + 8];
    int count = settings_tab_order(it, n, order);
    HWND cur = focus_owner(GetFocus());
    int cur_idx = -1;
    for (int i = 0; i < n; i++)
        if (hw[i] == cur) { cur_idx = i; break; }
    int next = settings_tab_step(order, count, cur_idx, dir);
    if (next >= 0) {
        SetFocus(hw[next]);
        /* As a dialog does: Tab into a single-line edit selects its text. */
        char cls[16];
        GetClassNameA(hw[next], cls, (int)sizeof(cls));
        if (_stricmp(cls, "Edit") == 0 &&
            !(GetWindowLongPtr(hw[next], GWL_STYLE) & ES_MULTILINE))
            SendMessage(hw[next], EM_SETSEL, 0, -1);
        /* A control scrolled out of the page is still "visible" (clipped):
         * bring the new focus into view. */
        if (d->cur_page >= 0 && IsChild(d->hPage, hw[next])) {
            RECT rc;
            GetWindowRect(hw[next], &rc);
            POINT pt = { rc.left, rc.top };
            ScreenToClient(d->hPage, &pt);
            int want = settings_scroll_to_show(d->scroll, pt.y + d->scroll,
                                               rc.bottom - rc.top, d->view_h,
                                               d->page_h);
            if (want != d->scroll) {
                d->scroll = want;
                relayout(d->hDlg, d);
            }
        }
    }
}

static void help_pop_hide(SettingsDlgData *d)
{
    if (!d->tip_focus) return;
    d->tip_focus = NULL;
    KillTimer(d->hDlg, IDT_HELP_POP);
    ns_tip_unpop(d->hTip, d->hPage);
}

/* F1: show the help of the focused control, if it has any. */
static void help_pop_show(SettingsDlgData *d)
{
    HWND f = focus_owner(GetFocus());
    help_pop_hide(d);
    if (!f || !d->hTip) return;
    for (int i = 0; i < d->n_tips; i++) {
        if (d->tips[i].hwnd != f) continue;
        const SettingsHelp *e = settings_help_get((int)d->tips[i].help);
        RECT rc;
        GetWindowRect(f, &rc);
        /* A combo's window is tall (its drop-down): anchor to the closed box. */
        if (is_combo_class(f)) {
            SettingsMetrics m;
            settings_metrics_init(&m, d->dpi);
            rc.bottom = rc.top + m.form_ctrl_h;
        }
        if (e && ns_tip_pop(d->hTip, d->hPage, e->text, &rc)) {
            d->tip_focus = f;
            d->tip_scroll = d->scroll;
            SetTimer(d->hDlg, IDT_HELP_POP, 100, NULL);
        }
        return;
    }
}

/* Called for every message before it is translated. Returns non-zero when
 * the key was handled here. */
static int settings_key_pretranslate(HWND hwnd, const MSG *msg)
{
    if (msg->message != WM_KEYDOWN) return 0;
    if (msg->hwnd != hwnd && !IsChild(hwnd, msg->hwnd)) return 0;
    SettingsDlgData *d = (SettingsDlgData *)(LONG_PTR)
                         GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d || d->saving) return 0;
    int ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    int alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    if (ctrl || alt) return 0;

    /* Nothing here calls IsDialogMessage, so the controls are never told to
     * show focus cues: the first Tab or F1 switches them on. */
    if (!d->cues_shown && (msg->wParam == VK_TAB || msg->wParam == VK_F1)) {
        d->cues_shown = 1;
        SendMessage(hwnd, WM_CHANGEUISTATE,
                    MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS), 0);
    }

    switch (msg->wParam) {
    case VK_TAB: {
        /* An open drop-down list uses the key itself. */
        HWND f = focus_owner(GetFocus());
        if (f && is_combo_class(f) && SendMessage(f, CB_GETDROPPEDSTATE, 0, 0))
            return 0;
        help_pop_hide(d);
        tab_move(d, (GetKeyState(VK_SHIFT) & 0x8000) ? -1 : +1);
        return 1;
    }
    case VK_F1:
        help_pop_show(d);
        return 1;
    case VK_ESCAPE:
    case VK_RETURN: {
        if (msg->wParam == VK_ESCAPE && d->tip_focus) {
            help_pop_hide(d);
            return 1;
        }
        HWND f = focus_owner(GetFocus());
        SettingsKeyFocus kind = SKEY_FOCUS_OTHER;
        if (f) {
            char cls[16] = "";
            LONG_PTR st = GetWindowLongPtr(f, GWL_STYLE);
            GetClassNameA(f, cls, (int)sizeof cls);
            if (is_combo_class(f)) {
                if (SendMessage(f, CB_GETDROPPEDSTATE, 0, 0))
                    kind = SKEY_FOCUS_DROPPED_COMBO;
            } else if (lstrcmpiA(cls, "Edit") == 0) {
                if (st & ES_MULTILINE) kind = SKEY_FOCUS_MULTILINE;
            } else if (lstrcmpiA(cls, "Button") == 0) {
                LONG_PTR bt = st & BS_TYPEMASK;
                if (bt == BS_PUSHBUTTON || bt == BS_DEFPUSHBUTTON ||
                    bt == BS_OWNERDRAW)
                    kind = SKEY_FOCUS_PUSH_BUTTON;
            }
        }
        SettingsKeyAction act = settings_key_action((unsigned)msg->wParam, kind);
        if (act == SKEY_NONE) return 0;
        /* One press, one action: a held Enter must not save and then press
         * Close, nor a held Escape answer the question it raised. */
        if (msg->lParam & (1 << 30)) return 1;
        if (act == SKEY_CLICK_FOCUSED) {
            /* Enter on a push button presses that button, not OK. */
            SendMessage(f, BM_CLICK, 0, 0);
            return 1;
        }
        SendMessage(hwnd, WM_COMMAND,
                    MAKEWPARAM(act == SKEY_OK ? IDOK : IDCANCEL, BN_CLICKED),
                    0);
        return 1;
    }
    default:
        return 0;
    }
}

/* The policy controls' own values, over `cur`. */
static CmdPolicy page_policy(const SettingsDlgData *d, CmdPolicy cur)
{
    int a = (int)SendDlgItemMessage(d->hPage, IDC_AI_POLICY_ALLOWED, CB_GETCURSEL, 0, 0);
    int on = (IsDlgButtonChecked(d->hPage, IDC_AI_POLICY_AUTO) == BST_CHECKED) ? 1 : 0;
    if (a >= 0) {
        cmd_policy_set_allowed(&cur, a);
        cmd_policy_set_auto(&cur, on);
    }
    return cur;
}

/* Every page's controls read into *s, asking nothing. A field no control
 * holds, or whose entry is refused, keeps the value *s came with. */
static void settings_page_read(SettingsDlgData *d, Settings *s)
{
    /* Enable AI assistant */
    s->ai_enabled = (IsDlgButtonChecked(d->hPage, IDC_AI_ENABLE)
                     == BST_CHECKED) ? 1 : 0;

    /* Terminal font from combo */
    {
        char buf[CFG_STR_MAX];
        GetDlgItemText(d->hPage, IDC_FONT_COMBO, buf, (int)sizeof(buf));
        if (buf[0])
            snprintf(s->font, sizeof(s->font), "%s", buf);
    }

    /* AI Assist font from combo */
    {
        char buf[CFG_STR_MAX];
        GetDlgItemText(d->hPage, IDC_AI_FONT_COMBO, buf, (int)sizeof(buf));
        if (buf[0])
            snprintf(s->ai_font, sizeof(s->ai_font), "%s", buf);
    }

    /* Font size from discrete combo */
    {
        int sel = (int)SendDlgItemMessage(d->hPage, IDC_FONTSIZE_COMBO,
                                          CB_GETCURSEL, 0, 0);
        if (sel >= 0 && sel < NUM_FONT_SIZES)
            s->font_size = k_app_font_sizes[sel];
    }

    /* Numeric fields; keep existing value on parse failure */
    BOOL ok;
    UINT v;

    v = GetDlgItemInt(d->hPage, IDC_SCROLLBACK_EDIT, &ok, FALSE);
    if (ok) s->scrollback_lines = (int)v;

    v = GetDlgItemInt(d->hPage, IDC_PASTEDELAY_EDIT, &ok, FALSE);
    if (ok) s->paste_delay_ms = (int)v;

    /* Confirm before pasting */
    s->paste_confirm = (IsDlgButtonChecked(d->hPage, IDC_PASTE_CONFIRM)
                         == BST_CHECKED) ? 1 : 0;
    s->clear_erases_scrollback = (IsDlgButtonChecked(d->hPage, IDC_CLEAR_SCROLLBACK)
                                  == BST_CHECKED) ? 1 : 0;
    s->alt_screen_wheel = (SendDlgItemMessage(d->hPage, IDC_ALT_WHEEL,
                                              CB_GETCURSEL, 0, 0) == ALT_WHEEL_ARROWS)
                          ? ALT_WHEEL_ARROWS : ALT_WHEEL_NOTHING;
    {
        LRESULT rsel = SendDlgItemMessage(d->hPage, IDC_RCLICK_PASTE,
                                          CB_GETCURSEL, 0, 0);
        s->rclick_paste = (rsel >= 0 && rsel < RCLICK_PASTE_COUNT)
                          ? (int)rsel : RCLICK_PASTE_HOLD_250;
    }

    /* Log directory & format */
    GetDlgItemText(d->hPage, IDC_LOG_DIR_EDIT,
                   s->log_dir, (int)sizeof(s->log_dir));
    GetDlgItemText(d->hPage, IDC_LOG_FMT_EDIT,
                   s->log_format, (int)sizeof(s->log_format));

    /* AI provider from combo */
    {
        int sel = (int)SendDlgItemMessage(d->hPage, IDC_AI_PROVIDER_COMBO,
                                          CB_GETCURSEL, 0, 0);
        if (sel >= 0 && sel < NUM_AI_PROVIDERS) {
            strncpy(s->ai_provider, k_ai_providers[sel],
                    sizeof(s->ai_provider) - 1);
            s->ai_provider[sizeof(s->ai_provider) - 1] = '\0';
        }
    }

    /* AI API key */
    GetDlgItemText(d->hPage, IDC_AI_KEY_EDIT,
                   s->ai_api_key, (int)sizeof(s->ai_api_key));
    /* M-4: a new, non-empty key just typed in drops any stale
     * foreign/corrupt blob sitting in memory from before -- see
     * config_secret_drop_stale_preserved()'s doc comment. Without
     * this, clearing the field again later in the same run (no
     * config reload in between) would resurrect that old blob on
     * save instead of writing "". */
    config_secret_drop_stale_preserved(s->ai_api_key,
        s->ai_api_key_enc_preserved, sizeof(s->ai_api_key_enc_preserved));

    /* AI custom URL */
    GetDlgItemText(d->hPage, IDC_AI_CUSTOM_URL,
                   s->ai_custom_url, (int)sizeof(s->ai_custom_url));

    /* Commands as tool calls: the item index is the mode */
    {
        int sel = (int)SendDlgItemMessage(d->hPage, IDC_AI_RUNCMD_MODE,
                                          CB_GETCURSEL, 0, 0);
        if (sel == AI_RUNCMD_AUTO || sel == AI_RUNCMD_ON || sel == AI_RUNCMD_OFF)
            s->ai_runcmd_mode = sel;
    }

    /* Thinking display: the item index is the ThinkPref */
    {
        int sel = (int)SendDlgItemMessage(d->hPage, IDC_AI_THINKING_MODE,
                                          CB_GETCURSEL, 0, 0);
        if (sel >= THINK_PREF_AUTO && sel <= THINK_PREF_MAX &&
            sel != d->think_initial)
            s->ai_thinking_mode = sel;
    }

    /* Let the AI type at a prompt in full-screen programs */
    s->ai_fullscreen_typing = (IsDlgButtonChecked(d->hPage, IDC_AI_FULLSCREEN_TYPING)
                                == BST_CHECKED) ? 1 : 0;

    /* Let the AI change settings */
    s->ai_settings_tool_enabled = (IsDlgButtonChecked(d->hPage, IDC_AI_SETTINGS_TOOL)
                                   == BST_CHECKED) ? 1 : 0;

    /* Thinking in saved chats: the item index is the value */
    {
        int sel = (int)SendDlgItemMessage(d->hPage, IDC_AI_SAVE_REASONING,
                                          CB_GETCURSEL, 0, 0);
        if (sel == AI_SAVE_REASONING_ASK || sel == AI_SAVE_REASONING_YES ||
            sel == AI_SAVE_REASONING_NO)
            s->ai_save_reasoning = sel;
    }

    /* AI model — read combo text (works for both selection and free-text) */
    GetDlgItemText(d->hPage, IDC_AI_CUSTOM_MODEL,
                   s->ai_custom_model, (int)sizeof(s->ai_custom_model));

    /* Colour scheme from combo */
    {
        int sel = (int)SendDlgItemMessage(d->hPage, IDC_SCHEME_COMBO,
                                          CB_GETCURSEL, 0, 0);
        if (sel >= 0 && sel < NUM_UI_THEMES) {
            strncpy(s->colour_scheme, ui_theme_name(sel),
                    sizeof(s->colour_scheme) - 1);
            s->colour_scheme[sizeof(s->colour_scheme) - 1] = '\0';
        }
    }

    /* AI system-wide instructions */
    GetDlgItemText(d->hPage, IDC_AI_SYSTEM_NOTES,
                   s->ai_system_notes, (int)sizeof(s->ai_system_notes));

    /* AI max context lines */
    v = GetDlgItemInt(d->hPage, IDC_AI_CONTEXT_LINES, &ok, FALSE);
    if (ok) s->ai_max_context_lines = ai_context_clamp_lines((int)v);
    /* on parse failure: retain previous value */

    /* AI search provider from combo */
    {
        int sel = (int)SendDlgItemMessage(d->hPage, IDC_AI_SEARCH_COMBO,
                                          CB_GETCURSEL, 0, 0);
        if (sel >= 0 && sel < search_provider_count()) {
            strncpy(s->ai_search_provider,
                    search_provider_value(sel),
                    sizeof(s->ai_search_provider) - 1);
            s->ai_search_provider[sizeof(s->ai_search_provider) - 1] = '\0';
        }
    }

    /* Custom search URL */
    GetDlgItemText(d->hPage, IDC_AI_SEARCH_URL,
                   s->ai_search_url, (int)sizeof(s->ai_search_url));

    /* Max search results */
    v = GetDlgItemInt(d->hPage, IDC_AI_MAX_RESULTS, &ok, FALSE);
    s->ai_max_search_results =
        keep_entry(SH_AI_MAX_RESULTS, ok, v, s->ai_max_search_results);

    /* Approval timeout: 0 (never) or 15..3600 s; keep the stored
     * value on a parse failure or any other entry, as the idle
     * timeout does */
    v = GetDlgItemInt(d->hPage, IDC_AI_TOOL_TIMEOUT, &ok, FALSE);
    s->ai_tool_timeout_sec =
        keep_entry(SH_AI_TOOL_TIMEOUT, ok, v, s->ai_tool_timeout_sec);

    /* Automatic tool rounds: 1..20; keep the stored value on a parse
     * failure or any other entry (0 is not allowed) */
    v = GetDlgItemInt(d->hPage, IDC_AI_TOOL_ROUNDS, &ok, FALSE);
    s->ai_tool_auto_rounds =
        keep_entry(SH_AI_TOOL_ROUNDS, ok, v, s->ai_tool_auto_rounds);

    voice_page_read(d, s);

    /* Permit web fetch */
    s->ai_web_fetch_enabled = (IsDlgButtonChecked(d->hPage, IDC_AI_WEB_FETCH)
                                == BST_CHECKED) ? 1 : 0;

    /* Render AI markdown */
    s->markdown_render_enabled = (IsDlgButtonChecked(d->hPage, IDC_AI_MD_RENDER)
                                   == BST_CHECKED) ? 1 : 0;

    /* Command policy for new sessions: the level and Auto-approve */
    s->ai_policy_default = page_policy(d, s->ai_policy_default);

    /* SSH user idle timeout */
    v = GetDlgItemInt(d->hPage, IDC_SSH_IDLE_EDIT, &ok, FALSE);
    s->ssh_user_idle_timeout_mins =
        keep_entry(SH_SSH_IDLE, ok, v, s->ssh_user_idle_timeout_mins);
    /* on parse failure or out-of-range: retain previous value */

    /* Open Session Manager at startup */
    s->open_session_manager_at_start =
        (IsDlgButtonChecked(d->hPage, IDC_SESSION_MGR_STARTUP)
             == BST_CHECKED) ? 1 : 0;

    /* Auto-connect at startup */
    s->auto_connect = (IsDlgButtonChecked(d->hPage, IDC_AUTOCONNECT_CHECK)
                        == BST_CHECKED) ? 1 : 0;
    GetDlgItemText(d->hPage, IDC_AUTOCONNECT_COMBO,
                   s->auto_connect_session,
                   (int)sizeof(s->auto_connect_session));

    /* Debugging page (ui_settings_apply gives it to the live logger). */
    debug_read_page(d, s);
}

/* ---- Unsaved changes, Save and Close -------------------------------------
 * Save applies and writes the settings and the window stays open; it is
 * greyed out while the pages hold what was last saved. Close asks when they do
 * not (docs/superpowers/specs/2026-12-24-settings-save-stays-open-design.md). */

/* The boxes that may hold an entry Save refuses (a number out of range, an
 * unknown language or key). Their text counts as a change by itself: the value
 * it leads to can be the old one. */
static const int k_text_ids[] = {
    IDC_SCROLLBACK_EDIT, IDC_PASTEDELAY_EDIT, IDC_SSH_IDLE_EDIT,
    IDC_AI_CONTEXT_LINES, IDC_AI_TOOL_TIMEOUT, IDC_AI_TOOL_ROUNDS,
    IDC_AI_MAX_RESULTS, IDC_VOICE_MIC_DELAY, IDC_VOICE_PAUSE,
    IDC_DBG_MAX_FILE, IDC_DBG_MAX_TOTAL,
    IDC_VOICE_LANG_OTHER, IDC_VOICE_PTT_KEY_OTHER,
};
#define N_TEXT_IDS (sizeof(k_text_ids) / sizeof(k_text_ids[0]))
_Static_assert(N_TEXT_IDS <= SETTINGS_TEXT_MAX, "SETTINGS_TEXT_MAX in settings_internal.h");

/* Box i's text; "" for an Other box that is not in use. */
static void page_text(const SettingsDlgData *d, size_t i, char *out, int cap)
{
    out[0] = '\0';
    if (k_text_ids[i] == IDC_VOICE_LANG_OTHER && !voice_lang_is_other(d)) return;
    if (k_text_ids[i] == IDC_VOICE_PTT_KEY_OTHER && !voice_key_is_other(d)) return;
    GetDlgItemText(d->hPage, k_text_ids[i], out, cap);
}

/* What the pages hold, over `from`: a heap copy (voice_page_free wipes it). */
static Settings *page_copy_over(SettingsDlgData *d, const Settings *from)
{
    Settings *c = (Settings *)malloc(sizeof(*c));
    if (!c) return NULL;
    *c = *from;
    settings_page_read(d, c);
    settings_validate(c);
    return c;
}

/* From here on, what the pages hold now is "nothing changed". */
static void settings_rebase(SettingsDlgData *d)
{
    voice_page_free(d->base);
    d->base = page_copy_over(d, &d->cfg->settings);
    for (size_t i = 0; i < N_TEXT_IDS; i++)
        page_text(d, i, d->base_text[i], (int)sizeof(d->base_text[i]));
}

static int settings_changed(SettingsDlgData *d)
{
    if (!d->base || d->write_failed) return 1;
    if (voice_page_unsaved_on_open(&d->cfg->settings, d->base)) return 1;
    for (size_t i = 0; i < N_TEXT_IDS; i++) {
        char now[sizeof(d->base_text[0])];
        page_text(d, i, now, (int)sizeof(now));
        if (strcmp(now, d->base_text[i]) != 0) return 1;
    }
    Settings *c = page_copy_over(d, d->base);
    if (!c) return 1;
    int same = settings_same(c, d->base);
    voice_page_free(c);
    return !same;
}

static void saved_note_hide(SettingsDlgData *d)
{
    KillTimer(d->hDlg, IDT_SAVED);
    ShowWindow(d->hSaved, SW_HIDE);
}

static void saved_note_show(SettingsDlgData *d)
{
    ShowWindow(d->hSaved, SW_SHOWNA);
    SetTimer(d->hDlg, IDT_SAVED, SAVED_NOTE_MS, NULL);
    NotifyWinEvent(EVENT_SYSTEM_ALERT, d->hSaved, OBJID_CLIENT, CHILDID_SELF);
}

/* Save is on while something has changed. Returns that. */
static int settings_check(SettingsDlgData *d)
{
    int changed = settings_changed(d);
    if (changed) saved_note_hide(d);
    if ((IsWindowEnabled(d->hBtnOK) ? 1 : 0) != changed) {
        /* A disabled window that keeps the focus swallows every key. */
        if (!changed && GetFocus() == d->hBtnOK) SetFocus(d->hBtnCancel);
        EnableWindow(d->hBtnOK, changed ? TRUE : FALSE);
        InvalidateRect(d->hBtnOK, NULL, TRUE);
    }
    return changed;
}

/* The tick and the word, in the theme's success colour. */
static void saved_note_draw(const SettingsDlgData *d, const DRAWITEMSTRUCT *dis)
{
    RECT rc = dis->rcItem;
    char txt[32];
    COLORREF col = theme_cr(theme_role_color(d->tok.success.base, d->theme->bg_primary,
                                             d->theme->text_main));
    FillRect(dis->hDC, &rc, d->hBrBgPrimary);
    HGDIOBJ old = SelectObject(dis->hDC, (HGDIOBJ)d->hDlgFont);
    int oldmode = SetBkMode(dis->hDC, TRANSPARENT);
    COLORREF oldcol = SetTextColor(dis->hDC, col);
    SIZE sz = { 0, 0 };
    GetWindowTextA(dis->hwndItem, txt, (int)sizeof(txt));
    GetTextExtentPoint32A(dis->hDC, txt, (int)strlen(txt), &sz);
    DrawTextA(dis->hDC, txt, -1, &rc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    int ic = ns_scale(SP_LG, d->dpi);
    RECT ir;
    ir.right = rc.right - sz.cx - ns_scale(SP_XS, d->dpi);
    ir.left = ir.right - ic;
    ir.top = rc.top + (rc.bottom - rc.top - ic) / 2;
    ir.bottom = ir.top + ic;
    ns_icon_draw(dis->hDC, NS_ICON_CHECK, &ir, col, (UINT)d->dpi);
    SetTextColor(dis->hDC, oldcol);
    SetBkMode(dis->hDC, oldmode);
    SelectObject(dis->hDC, old);
}

static void page_put_text(SettingsDlgData *d, int id, const char *text)
{
    char cur[CFG_STR_MAX];
    cur[0] = '\0';
    GetDlgItemText(d->hPage, id, cur, (int)sizeof(cur));
    if (strcmp(cur, text) != 0) SetDlgItemText(d->hPage, id, text);
}

static void page_put_int(SettingsDlgData *d, int id, int v)
{
    char buf[16];
    (void)snprintf(buf, sizeof(buf), "%d", v);
    page_put_text(d, id, buf);
}

/* The dialog in the saved theme: at Save, when the Colour Scheme changed. */
static void settings_retheme(SettingsDlgData *d)
{
    const ThemeColors *th = ui_theme_get(ui_theme_find(d->cfg->settings.colour_scheme));
    if (th == d->theme) return;
    d->theme = th;
    if (d->hBrBgPrimary)   DeleteObject(d->hBrBgPrimary);
    if (d->hBrBgSecondary) DeleteObject(d->hBrBgSecondary);
    d->hBrBgPrimary   = CreateSolidBrush(theme_cr(th->bg_primary));
    d->hBrBgSecondary = CreateSolidBrush(theme_cr(th->bg_secondary));
    nav_resolve_tokens(d);
    themed_apply_title_bar(d->hDlg, th);
    themed_apply_borders(d->hDlg, th);   /* the same subclass, its theme replaced */
    if (d->hPageScroll)     csb_set_theme(d->hPageScroll, th);
    if (d->hSysNotesScroll) csb_set_theme(d->hSysNotesScroll, th);
    ns_tip_set_colours(d->hTip, &d->tok);
}

/* The dialog as it would open on the settings just saved: what a page keeps
 * from when it was built is brought up to date. */
static void settings_after_save(SettingsDlgData *d)
{
    const Settings *s = &d->cfg->settings;

    /* A refused entry shows what was kept in its place. */
    page_put_int(d, IDC_SCROLLBACK_EDIT, s->scrollback_lines);
    page_put_int(d, IDC_PASTEDELAY_EDIT, s->paste_delay_ms);
    page_put_int(d, IDC_SSH_IDLE_EDIT, s->ssh_user_idle_timeout_mins);
    page_put_int(d, IDC_AI_CONTEXT_LINES, s->ai_max_context_lines);
    page_put_int(d, IDC_AI_TOOL_TIMEOUT, s->ai_tool_timeout_sec);
    page_put_int(d, IDC_AI_TOOL_ROUNDS, s->ai_tool_auto_rounds);
    page_put_int(d, IDC_AI_MAX_RESULTS, s->ai_max_search_results);
    page_put_int(d, IDC_VOICE_MIC_DELAY, s->voice_mic_delay_ms);
    page_put_int(d, IDC_DBG_MAX_FILE, s->debug_max_file_mb);
    page_put_int(d, IDC_DBG_MAX_TOTAL, s->debug_max_total_mb);
    page_put_text(d, IDC_DBG_FOLDER, s->debug_log_dir);
    {
        char pause[16];
        voice_pause_format(s->voice_pause_ms, pause, sizeof(pause));
        page_put_text(d, IDC_VOICE_PAUSE, pause);
    }

    d->think_initial = (int)SendDlgItemMessage(d->hPage, IDC_AI_THINKING_MODE,
                                               CB_GETCURSEL, 0, 0);

    /* The language and key rows show what was saved, as they would on opening:
     * an unusable Other entry left the old one in place. It is also what the
     * next unusable entry falls back to. */
    HWND focus = GetFocus();
    SendDlgItemMessage(d->hPage, IDC_VOICE_LANG, CB_SETCURSEL,
                       (WPARAM)voice_lang_combo_index(s->voice_stt_language), 0);
    int other = voice_lang_is_other(d);
    page_put_text(d, IDC_VOICE_LANG_OTHER, other ? s->voice_stt_language : "");
    (void)snprintf(d->voice_lang_prev, sizeof(d->voice_lang_prev), "%s", s->voice_stt_language);
    (void)snprintf(d->voice_lang_loaded_other, sizeof(d->voice_lang_loaded_other), "%s",
                   other ? s->voice_stt_language : "");
    if (!other && focus && focus == GetDlgItem(d->hPage, IDC_VOICE_LANG_OTHER))
        SetFocus(GetDlgItem(d->hPage, IDC_VOICE_LANG));   /* its box goes away */
    d->voice_key_prev = voice_ptt_key_valid(s->voice_ptt_key) ? s->voice_ptt_key
                                                              : (int)VOICE_PTT_RIGHT_SHIFT;
    SendDlgItemMessage(d->hPage, IDC_VOICE_PTT_KEY, CB_SETCURSEL,
                       (WPARAM)voice_ptt_combo_index(d->voice_key_prev), 0);
    page_put_text(d, IDC_VOICE_PTT_KEY_OTHER, voice_ptt_other_text(d->voice_key_prev));
    if (!voice_key_is_other(d) && focus && focus == GetDlgItem(d->hPage, IDC_VOICE_PTT_KEY_OTHER))
        SetFocus(GetDlgItem(d->hPage, IDC_VOICE_PTT_KEY));

    /* Both keys are saved: each box follows its provider again. */
    d->voice_tts_key_touched = 0;
    secure_zero(d->voice_tts_key_bound, sizeof(d->voice_tts_key_bound));
    secure_zero(d->voice_tts_key_typed, sizeof(d->voice_tts_key_typed));
    voice_page_show_saved(d);

    /* A picked voice or microphone is the saved one now. */
    if (d->voice_win_touched) { d->voice_win_touched = 0; d->voice_win_missing = 0; }
    if (d->voice_dev_touched) { d->voice_dev_touched = 0; d->voice_dev_missing = 0; }
    int listed = voice_gate_on() ? 1 : 0;
    if (listed != d->voice_dev_listed) {
        /* Voice went on or off: list the microphones, or stop. The audio
         * thread is already gone when it went off. */
        d->voice_dev_listed = listed;
        d->voice_dev_n = 0;
        d->voice_dev_missing = 0;
        voice_dev_fill(d, GetDlgItem(d->hPage, IDC_VOICE_DEVICE));
        if (listed) voice_audio_watch_devices(1);
    }
    if (listed) voice_audio_enumerate();

    {
        DlogStatus dst;
        char line[2 * DLOG_MAX_PATH + 320];
        dlog_status(&dst);
        (void)settings_debug_current_text(line, sizeof(line), &dst);
        page_put_text(d, IDC_DBG_CURRENT, line);
        unsigned long long used_bytes = 0;
        unsigned used_files = 0;
        dlog_folder_usage(&used_bytes, &used_files);
        (void)settings_debug_usage_text(line, sizeof(line), used_bytes, used_files);
        if (d->hDbgUsage) SetWindowTextA(d->hDbgUsage, line);
    }

    /* The shared font cache is emptied when the terminal font or its size
     * changes, so every font here is fetched again. */
    dpi_refresh_fonts(d);
    settings_retheme(d);
    ai_url_warn_sync(d);
    ai_enable_sync(d);
    voice_enable_sync(d);
    voice_lang_sync(d, 0);
    voice_key_sync(d, 0);
    relayout(d->hDlg, d);
    RedrawWindow(d->hDlg, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

static SettingsDlgData *dlg_data(HWND hwnd)
{
    return IsWindow(hwnd) ? (SettingsDlgData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA)
                          : NULL;
}

/* A question before the save. It is modal: d->saving makes a second Save or
 * Close a no-op meanwhile. The caller fetches d again after it (the window may
 * be gone). */
static int settings_ask(HWND hwnd, SettingsDlgData *d, const char *text,
                        const char *title, UINT more)
{
    d->saving = 1;
    int ans = MessageBoxA(hwnd, text, title, MB_YESNO | MB_ICONWARNING | more);
    d = dlg_data(hwnd);
    if (d) d->saving = 0;
    return ans == IDYES;
}

/* Save: applies the pages, writes the file and leaves the window open. Returns
 * 1 when nothing is left unsaved; 0 when a question was answered No, the file
 * could not be written, or the window is gone. */
static int settings_save(HWND hwnd)
{
    SettingsDlgData *d = dlg_data(hwnd);
    if (!d || d->saving) return 0;
    if (!settings_check(d)) return 1;
    help_pop_hide(d);
    /* --ui-demo=settings-debug: looks saved, changes nothing. */
    if (d->demo) {
        settings_rebase(d);
        (void)settings_check(d);
        saved_note_show(d);
        return 1;
    }

    /* Turning the assistant off while it works stops the reply and closes the
     * conversations: ask first. A yes/no decision, not a notice. No ticks the
     * box again and saves nothing. */
    if (d->cfg->settings.ai_enabled && ui_ai_is_working() &&
        IsDlgButtonChecked(d->hPage, IDC_AI_ENABLE) != BST_CHECKED) {
        int yes = settings_ask(hwnd, d,
            "Turn off the AI assistant? The running reply will be "
            "stopped and open conversations closed.", "AI assistant", 0);
        d = dlg_data(hwnd);
        if (!d) return 0;
        if (!yes) {
            CheckDlgButton(d->hPage, IDC_AI_ENABLE, BST_CHECKED);
            ai_enable_sync(d);
            voice_enable_sync(d);
            (void)settings_check(d);
            return 0;
        }
    }

    /* Critical with Auto-approve on asks first, but only when Save would enter
     * that state from the stored policy -- the same rule as the panel's
     * ai_chat_request_policy_change() (spec 2026-10-18 section 2). No puts the
     * stored policy back on the page, and the rest still saves. */
    if (cmd_policy_needs_confirm(d->cfg->settings.ai_policy_default,
                                 page_policy(d, d->cfg->settings.ai_policy_default))) {
        int yes = settings_ask(hwnd, d, CMD_POLICY_CONFIRM_TEXT,
                               "Auto-approve by default", MB_DEFBUTTON2);
        d = dlg_data(hwnd);
        if (!d) return 0;
        if (!yes) {
            CmdPolicy pol = d->cfg->settings.ai_policy_default;
            cmd_policy_clamp(&pol);
            SendDlgItemMessage(d->hPage, IDC_AI_POLICY_ALLOWED, CB_SETCURSEL,
                               (WPARAM)pol.allowed, 0);
            CheckDlgButton(d->hPage, IDC_AI_POLICY_AUTO,
                           cmd_policy_auto_on(pol) ? BST_CHECKED : BST_UNCHECKED);
        }
    }

    Settings *s = &d->cfg->settings;
    int ai_was_enabled = s->ai_enabled;
    settings_page_read(d, s);
    /* Clamp out-of-range values before persisting */
    settings_validate(s);
    int written = config_save(d->cfg, d->config_path) == 0;

    /* Into effect behind this window, which keeps the focus. */
    HWND focus = GetFocus();
    d->saving = 1;
    ui_settings_apply(ai_was_enabled);
    d = dlg_data(hwnd);
    if (!d) return 0;
    if (focus && IsWindow(focus) && IsChild(hwnd, focus) && GetFocus() != focus) SetFocus(focus);
    settings_after_save(d);
    d->write_failed = !written;
    settings_rebase(d);

    if (!written) {
        /* M5: report a save failure instead of silently discarding the
         * changes just applied above -- the file may be read-only, locked by
         * another program, or saving may have been disabled for this session
         * because nutshell.config could not be read at startup (see
         * window.c's WM_CREATE / M3). Save stays on, to try again. */
        Notice sf;
        notice_save_failed(&sf,
            "Could not save nutshell.config. Your settings changes "
            "have not been written to disk.");
        (void)notice_dlg_show(hwnd, &sf, d->theme);
        d = dlg_data(hwnd);
        if (!d) return 0;
    }
    d->saving = 0;
    (void)settings_check(d);
    if (written) saved_note_show(d);
    return written;
}

/* Close, the close box and Escape. Unsaved changes are never dropped without
 * asking. */
static void settings_close_request(HWND hwnd)
{
    SettingsDlgData *d = dlg_data(hwnd);
    if (d && d->saving) return;
    if (d && settings_check(d)) {
        Notice n;
        help_pop_hide(d);
        notice_settings_unsaved_ask(&n);
        d->saving = 1;
        int ans = notice_dlg_ask(hwnd, &n, d->theme);
        d = dlg_data(hwnd);
        if (!d) return;
        d->saving = 0;
        if (ans < 0) return;                          /* Keep editing */
        if (ans == 0 && !settings_save(hwnd)) return; /* Save, and it could not */
    }
    if (IsWindow(hwnd)) DestroyWindow(hwnd);
}

static LRESULT CALLBACK SettingsWndProc(HWND hwnd, UINT umsg,
                                        WPARAM wParam, LPARAM lParam)
{
    SettingsDlgData *d = (SettingsDlgData *)(LONG_PTR)
                         GetWindowLongPtr(hwnd, GWLP_USERDATA);

    switch (umsg) {
    case WM_CREATE: {
        LPCREATESTRUCT cs = (LPCREATESTRUCT)lParam;
        SettingsDlgData *nd = (SettingsDlgData *)cs->lpCreateParams;
        SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)nd);

        nd->hDlg = hwnd;
        nd->dpi = get_window_dpi(hwnd);
        SettingsMetrics m;
        settings_metrics_init(&m, nd->dpi);

        /* ---- Nav listbox ---- */
        nd->hNav = CreateWindow("LISTBOX", "",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
            LBS_OWNERDRAWVARIABLE | LBS_HASSTRINGS | LBS_NOTIFY,
            0, 0, 10, 10, hwnd, (HMENU)IDC_SETTINGS_NAV, NULL, NULL);
        {
            int n = settings_nav_count();
            for (int i = 0; i < n; i++) {
                const SettingsNavEntry *e = settings_nav_at(i);
                SendMessage(nd->hNav, LB_ADDSTRING, 0, (LPARAM)e->label);
            }
            nav_apply_heights(nd);
            ns_hover_init(&nd->nav_hover);
            SetWindowSubclass(nd->hNav, nav_list_proc, 1, (DWORD_PTR)nd);
        }

        /* ---- Page host ---- */
        nd->hPage = CreateWindowEx(0, PAGE_CLASS, "",
            WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
            0, 0, 10, 10, hwnd, NULL, GetModuleHandle(NULL), nd);

        nd->hPageTitle = make_hint(nd, "");
        nd->hPageSub = make_hint(nd, "");

        nd->n_ctrls = 0;
        sections_create(nd);
        /* ==== APPEARANCE ==== */
        {
            HWND lbl = make_label2(nd, SH_COLOUR_SCHEME);
            HWND cmb = make_combo2(nd, IDC_SCHEME_COMBO, CBS_DROPDOWNLIST,
                                   SH_COLOUR_SCHEME);
            int sel = 0;
            for (int i = 0; i < NUM_UI_THEMES; i++) {
                SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)ui_theme_name(i));
                if (_stricmp(nd->cfg->settings.colour_scheme, ui_theme_name(i)) == 0)
                    sel = i;
            }
            SendMessage(cmb, CB_SETCURSEL, (WPARAM)sel, 0);
            add_row(nd, SETTINGS_PAGE_APPEARANCE, SH_COLOUR_SCHEME, lbl, cmb, NULL, 1);
        }
        {
            HWND lbl = make_label2(nd, SH_TERMINAL_FONT);
            HWND cmb = make_combo2(nd, IDC_FONT_COMBO, CBS_DROPDOWNLIST,
                                   SH_TERMINAL_FONT);
            int sel = 0, idx = 0, n_faces = 0;
            const char *const *faces = app_font_faces(&n_faces);
            for (int i = 0; i < n_faces; i++) {
                if (!font_is_installed(faces[i])) continue;
                SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)faces[i]);
                if (_stricmp(nd->cfg->settings.font, faces[i]) == 0) sel = idx;
                idx++;
            }
            SendMessage(cmb, CB_SETCURSEL, (WPARAM)sel, 0);
            add_row(nd, SETTINGS_PAGE_APPEARANCE, SH_TERMINAL_FONT, lbl, cmb, NULL, 1);
        }
        {
            HWND lbl = make_label2(nd, SH_FONT_SIZE);
            HWND cmb = make_combo2(nd, IDC_FONTSIZE_COMBO, CBS_DROPDOWNLIST,
                                   SH_FONT_SIZE);
            int sel = 0;
            for (int i = 0; i < NUM_FONT_SIZES; i++) {
                char buf[8];
                (void)snprintf(buf, sizeof(buf), "%d", k_app_font_sizes[i]);
                SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)buf);
                if (k_app_font_sizes[i] == nd->cfg->settings.font_size) sel = i;
            }
            SendMessage(cmb, CB_SETCURSEL, (WPARAM)sel, 0);
            add_row(nd, SETTINGS_PAGE_APPEARANCE, SH_FONT_SIZE, lbl, cmb, NULL, 1);
        }
        {
            HWND lbl = make_label2(nd, SH_AI_FONT);
            HWND cmb = make_combo2(nd, IDC_AI_FONT_COMBO, CBS_DROPDOWNLIST,
                                   SH_AI_FONT);
            int sel = 0, idx = 0, n_faces = 0;
            const char *const *faces = app_font_faces(&n_faces);
            for (int i = 0; i < n_faces; i++) {
                if (!font_is_installed(faces[i])) continue;
                SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)faces[i]);
                if (_stricmp(nd->cfg->settings.ai_font, faces[i]) == 0) sel = idx;
                idx++;
            }
            SendMessage(cmb, CB_SETCURSEL, (WPARAM)sel, 0);
            add_row(nd, SETTINGS_PAGE_APPEARANCE, SH_AI_FONT, lbl, cmb, NULL, 1);
        }

        /* ==== TERMINAL ==== */
        {
            char buf[16];
            (void)snprintf(buf, sizeof(buf), "%d", nd->cfg->settings.scrollback_lines);
            HWND lbl = make_label2(nd, SH_SCROLLBACK);
            HWND ed = make_edit2(nd, buf, IDC_SCROLLBACK_EDIT, 0, SH_SCROLLBACK);
            add_row(nd, SETTINGS_PAGE_TERMINAL, SH_SCROLLBACK, lbl, ed, NULL, 1);
        }
        {
            char buf[16];
            (void)snprintf(buf, sizeof(buf), "%d", nd->cfg->settings.paste_delay_ms);
            HWND lbl = make_label2(nd, SH_PASTE_DELAY);
            HWND ed = make_edit2(nd, buf, IDC_PASTEDELAY_EDIT, 0, SH_PASTE_DELAY);
            add_row(nd, SETTINGS_PAGE_TERMINAL, SH_PASTE_DELAY, lbl, ed, NULL, 1);
        }
        {
            HWND chk = make_check2(nd, IDC_PASTE_CONFIRM, SH_PASTE_CONFIRM);
            SendMessage(chk, BM_SETCHECK,
                        nd->cfg->settings.paste_confirm ? BST_CHECKED : BST_UNCHECKED, 0);
            add_row(nd, SETTINGS_PAGE_TERMINAL, SH_PASTE_CONFIRM, NULL, chk, NULL, 1);
        }
        {
            HWND chk = make_check2(nd, IDC_CLEAR_SCROLLBACK, SH_CLEAR_SCROLLBACK);
            SendMessage(chk, BM_SETCHECK,
                        nd->cfg->settings.clear_erases_scrollback ? BST_CHECKED : BST_UNCHECKED, 0);
            add_row(nd, SETTINGS_PAGE_TERMINAL, SH_CLEAR_SCROLLBACK, NULL, chk, NULL, 1);
        }
        {
            /* "Wheel in full-screen apps": the item index is the
             * ALT_WHEEL_* value (Do nothing 0, Send arrow keys 1). */
            HWND lbl = make_label2(nd, SH_ALT_WHEEL);
            HWND cmb = make_combo2(nd, IDC_ALT_WHEEL, CBS_DROPDOWNLIST, SH_ALT_WHEEL);
            SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)"Do nothing");
            SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)"Send arrow keys");
            SendMessage(cmb, CB_SETCURSEL,
                        (WPARAM)(nd->cfg->settings.alt_screen_wheel == ALT_WHEEL_ARROWS
                                 ? ALT_WHEEL_ARROWS : ALT_WHEEL_NOTHING), 0);
            add_row(nd, SETTINGS_PAGE_TERMINAL, SH_ALT_WHEEL, lbl, cmb, NULL, 1);
        }
        {
            /* "Right-click paste": the item index is the RCLICK_PASTE_* value. */
            HWND lbl = make_label2(nd, SH_RCLICK_PASTE);
            HWND cmb = make_combo2(nd, IDC_RCLICK_PASTE, CBS_DROPDOWNLIST, SH_RCLICK_PASTE);
            SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)"Off");
            SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)"Immediately");
            SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)"Hold 250 ms");
            SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)"Hold 500 ms");
            SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)"Hold 1 second");
            {
                int rm = nd->cfg->settings.rclick_paste;
                SendMessage(cmb, CB_SETCURSEL,
                            (WPARAM)((rm >= 0 && rm < RCLICK_PASTE_COUNT)
                                     ? rm : RCLICK_PASTE_HOLD_250), 0);
            }
            add_row(nd, SETTINGS_PAGE_TERMINAL, SH_RCLICK_PASTE, lbl, cmb, NULL, 1);
        }

        /* ==== LOGGING ==== */
        {
            HWND lbl = make_label2(nd, SH_LOG_DIR);
            HWND ed = make_edit2(nd, nd->cfg->settings.log_dir,
                                 IDC_LOG_DIR_EDIT, 0, SH_LOG_DIR);
            add_row(nd, SETTINGS_PAGE_LOGGING, SH_LOG_DIR, lbl, ed, NULL, 1);
        }
        {
            HWND lbl = make_label2(nd, SH_LOG_FORMAT);
            HWND ed = make_edit2(nd, nd->cfg->settings.log_format,
                                 IDC_LOG_FMT_EDIT, 0, SH_LOG_FORMAT);
            add_row(nd, SETTINGS_PAGE_LOGGING, SH_LOG_FORMAT, lbl, ed, NULL, 1);
        }

        /* ==== SSH ==== */
        {
            char buf[32];
            (void)snprintf(buf, sizeof(buf), "%d",
                           nd->cfg->settings.ssh_user_idle_timeout_mins);
            HWND lbl = make_label2(nd, SH_SSH_IDLE);
            HWND ed = make_edit2(nd, buf, IDC_SSH_IDLE_EDIT, 0, SH_SSH_IDLE);
            add_row(nd, SETTINGS_PAGE_SSH, SH_SSH_IDLE, lbl, ed, NULL, 1);
        }

        /* ==== STARTUP ==== */
        {
            HWND chk = make_check2(nd, IDC_SESSION_MGR_STARTUP, SH_SESSION_MGR_STARTUP);
            SendMessage(chk, BM_SETCHECK,
                        nd->cfg->settings.open_session_manager_at_start
                            ? BST_CHECKED : BST_UNCHECKED, 0);
            add_row(nd, SETTINGS_PAGE_STARTUP, SH_SESSION_MGR_STARTUP, NULL, chk, NULL, 1);
        }
        {
            HWND chk = make_check2(nd, IDC_AUTOCONNECT_CHECK, SH_AUTOCONNECT);
            SendMessage(chk, BM_SETCHECK,
                        nd->cfg->settings.auto_connect ? BST_CHECKED : BST_UNCHECKED, 0);
            add_row(nd, SETTINGS_PAGE_STARTUP, SH_AUTOCONNECT, NULL, chk, NULL, 1);
        }
        {
            /* Shown only while Auto-connect is ticked
             * (settings_autoconnect_warning_visible); two rows so it wraps. */
            nd->hAutoWarn = make_hint(nd, settings_autoconnect_warning_text());
            nd->ctrl_auto_warn = add_row(nd, SETTINGS_PAGE_STARTUP, SRID_N_AUTOCONNECT_WARN, NULL, nd->hAutoWarn, NULL, settings_autoconnect_warning_visible( nd->cfg->settings.auto_connect));
        }
        {
            HWND lbl = make_label2(nd, SH_AUTOCONNECT_SESSION);
            HWND cmb = make_combo2(nd, IDC_AUTOCONNECT_COMBO, CBS_DROPDOWNLIST,
                                   SH_AUTOCONNECT_SESSION);
            const char *cur = nd->cfg->settings.auto_connect_session;
            int sel = -1;
            size_t np = vec_size(&nd->cfg->profiles);
            for (size_t pi = 0; pi < np; pi++) {
                const Profile *pr = (const Profile *)vec_get(&nd->cfg->profiles, pi);
                const char *label = (pr->name[0] != '\0') ? pr->name : pr->host;
                int idx = (int)SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)label);
                if (sel < 0 && cur[0] != '\0' && _stricmp(cur, label) == 0)
                    sel = idx;
            }
            /* Stored value no longer matches any session: keep it visible
             * (and selectable) so saving without touching it doesn't lose it. */
            if (sel < 0 && cur[0] != '\0')
                sel = (int)SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)cur);
            if (sel >= 0)
                SendMessage(cmb, CB_SETCURSEL, (WPARAM)sel, 0);
            EnableWindow(cmb, nd->cfg->settings.auto_connect ? TRUE : FALSE);
            add_row(nd, SETTINGS_PAGE_STARTUP, SH_AUTOCONNECT_SESSION, lbl, cmb, NULL, 1);
        }

        /* ==== AI_PROVIDER ==== */
        {
        int is_custom = (_stricmp(nd->cfg->settings.ai_provider, "custom") == 0);
        {
            /* The master switch: while it is unticked every other AI control
             * on the three AI pages stays created (the help tips stay
             * counted) but disabled (ai_enable_sync). The stored value, never
             * the --ui-demo override, decides the initial state -- except
             * --ui-demo=settings-voice (demo == 2), which ticks it in memory. */
            HWND chk = make_check2(nd, IDC_AI_ENABLE, SH_AI_ENABLE);
            SendMessage(chk, BM_SETCHECK,
                        (nd->cfg->settings.ai_enabled || nd->demo == 2) ? BST_CHECKED : BST_UNCHECKED, 0);
            add_row(nd, SETTINGS_PAGE_AI_PROVIDER, SH_AI_ENABLE, NULL, chk, NULL, 1);
        }
        {
            HWND lbl = make_label2(nd, SH_AI_PROVIDER);
            HWND cmb = make_combo2(nd, IDC_AI_PROVIDER_COMBO, CBS_DROPDOWNLIST,
                                   SH_AI_PROVIDER);
            int sel = 0;
            for (int i = 0; i < NUM_AI_PROVIDERS; i++) {
                SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)k_ai_providers[i]);
                if (_stricmp(nd->cfg->settings.ai_provider, k_ai_providers[i]) == 0)
                    sel = i;
            }
            SendMessage(cmb, CB_SETCURSEL, (WPARAM)sel, 0);
            add_row(nd, SETTINGS_PAGE_AI_PROVIDER, SH_AI_PROVIDER, lbl, cmb, NULL, 1);
        }
        {
            HWND lbl = make_label2(nd, SH_AI_KEY);
            HWND ed = make_edit2(nd, nd->cfg->settings.ai_api_key,
                                 IDC_AI_KEY_EDIT, ES_PASSWORD, SH_AI_KEY);
            /* Match the edit box's limit to Settings.ai_api_key's buffer
             * size -- the IDOK handler's GetDlgItemText() already
             * truncates safely at that size, but without this the box
             * lets the user type (and believe they saved) more than will
             * ever actually be kept. */
            SendMessage(ed, EM_SETLIMITTEXT,
                        (WPARAM)(sizeof(nd->cfg->settings.ai_api_key) - 1u), 0);
            pw_reveal_attach(ed);
            add_row(nd, SETTINGS_PAGE_AI_PROVIDER, SH_AI_KEY, lbl, ed, NULL, 1);
        }
        {
            HWND lbl = make_label2(nd, SH_AI_MODEL);
            HWND cmb = make_combo2(nd, IDC_AI_CUSTOM_MODEL, CBS_DROPDOWN, SH_AI_MODEL);
            const char *cur_model = nd->cfg->settings.ai_custom_model;
            if (cur_model && cur_model[0]) SetWindowText(cmb, cur_model);
            HWND refresh = page_ctrl_w(nd, L"BUTTON", L"\x21BB", BS_OWNERDRAW,
                                       IDC_AI_REFRESH, SH_AI_REFRESH);
            add_row(nd, SETTINGS_PAGE_AI_PROVIDER, SH_AI_MODEL, lbl, cmb, refresh, 1);
        }
        {
            HWND lbl = make_label2(nd, SH_AI_BASE_URL);
            HWND ed = make_edit2(nd, nd->cfg->settings.ai_custom_url,
                                 IDC_AI_CUSTOM_URL, 0, SH_AI_BASE_URL);
            nd->ctrl_ai_base_url = add_row(nd, SETTINGS_PAGE_AI_PROVIDER, SH_AI_BASE_URL, lbl, ed, NULL, is_custom);
        }
        {
            /* Shown only for a custom provider with a clear-text, non-loopback
             * URL (ai_url_warn_sync); a hidden row takes no space. Two rows
             * so the sentence wraps rather than clips on a narrow pane. */
            nd->hUrlWarn = make_hint(nd,
                "Not encrypted: your API key and terminal text cross the "
                "network in plain text.");
            nd->ctrl_ai_url_warn = add_row(nd, SETTINGS_PAGE_AI_PROVIDER, SRID_N_AI_URL_WARN, NULL, nd->hUrlWarn, NULL, 0);
        }
        {
            /* "Commands as tool calls": a row of its own, shown for every
             * provider (Base URL's row above is custom-only). The item index
             * is the AI_RUNCMD_* value (Automatic 0, On 1, Off 2). */
            HWND lbl = make_label2(nd, SH_AI_RUNCMD_MODE);
            HWND cmb = make_combo2(nd, IDC_AI_RUNCMD_MODE, CBS_DROPDOWNLIST,
                                   SH_AI_RUNCMD_MODE);
            static const char *const k_runcmd_modes[] = { "Automatic", "On", "Off" };
            for (int i = 0; i < 3; i++)
                SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)k_runcmd_modes[i]);
            int rsel = nd->cfg->settings.ai_runcmd_mode;
            if (rsel != AI_RUNCMD_ON && rsel != AI_RUNCMD_OFF) rsel = AI_RUNCMD_AUTO;
            SendMessage(cmb, CB_SETCURSEL, (WPARAM)rsel, 0);
            add_row(nd, SETTINGS_PAGE_AI_PROVIDER, SH_AI_RUNCMD_MODE, lbl, cmb, NULL, 1);
        }
        }

        /* ==== AI_BEHAVIOUR ==== */
        {
            char buf[16];
            int lines = nd->cfg->settings.ai_max_context_lines;
            if (lines < 1) lines = AI_CONTEXT_LINES_DEFAULT;
            (void)snprintf(buf, sizeof(buf), "%d", lines);
            HWND lbl = make_label2(nd, SH_AI_CONTEXT_LINES);
            HWND ed = make_edit2(nd, buf, IDC_AI_CONTEXT_LINES, ES_NUMBER,
                                 SH_AI_CONTEXT_LINES);
            add_row(nd, SETTINGS_PAGE_AI_BEHAVIOUR, SH_AI_CONTEXT_LINES, lbl, ed, NULL, 1);
        }
        {
            HWND lbl = make_label2(nd, SH_AI_SYSTEM_NOTES);
            HWND ed = page_ctrl(nd, "EDIT", nd->cfg->settings.ai_system_notes,
                WS_BORDER | ES_MULTILINE | ES_AUTOVSCROLL,
                IDC_AI_SYSTEM_NOTES, SH_AI_SYSTEM_NOTES);
            SendMessage(ed, EM_SETLIMITTEXT, (WPARAM)2559, 0);
            SendMessage(ed, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                        MAKELPARAM(3, 3));
            SendMessageW(ed, EM_SETCUEBANNER, 0,
                         (LPARAM)L"System-wide AI instructions (max 400 words)");
            SettingsCtrl *sn = add_row(nd, SETTINGS_PAGE_AI_BEHAVIOUR, SH_AI_SYSTEM_NOTES,
                                       lbl, ed, NULL, 1);
            if (sn) sn->reserve_w = CSB_WIDTH;   /* the box's own scrollbar sits beside it */
        }
        {
            HWND chk = make_check2(nd, IDC_AI_MD_RENDER, SH_AI_MARKDOWN);
            SendMessage(chk, BM_SETCHECK,
                        nd->cfg->settings.markdown_render_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
            add_row(nd, SETTINGS_PAGE_AI_BEHAVIOUR, SH_AI_MARKDOWN, NULL, chk, NULL, 1);
        }
        {
            /* "Thinking display": the item index is the ThinkPref value
             * (Automatic 0, Always collapsed 1, Always compact 2, Always open 3,
             * Always extended 4). */
            HWND lbl = make_label2(nd, SH_AI_THINKING_MODE);
            HWND cmb = make_combo2(nd, IDC_AI_THINKING_MODE, CBS_DROPDOWNLIST,
                                   SH_AI_THINKING_MODE);
            static const char *const k_think_modes[] = {
                "Automatic", "Always collapsed", "Always compact", "Always open",
                "Always extended" };
            _Static_assert(sizeof k_think_modes / sizeof k_think_modes[0] ==
                               THINK_PREF_MAX + 1,
                           "one combo label per ThinkPref value");
            for (int i = 0; i <= THINK_PREF_MAX; i++)
                SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)k_think_modes[i]);
            int tsel = nd->cfg->settings.ai_thinking_mode;
            if (tsel < THINK_PREF_AUTO || tsel > THINK_PREF_MAX) tsel = THINK_PREF_AUTO;
            SendMessage(cmb, CB_SETCURSEL, (WPARAM)tsel, 0);
            nd->think_initial = tsel;
            add_row(nd, SETTINGS_PAGE_AI_BEHAVIOUR, SH_AI_THINKING_MODE, lbl, cmb, NULL, 1);
        }
        {
            HWND chk = make_check2(nd, IDC_AI_FULLSCREEN_TYPING, SH_AI_FULLSCREEN_TYPING);
            SendMessage(chk, BM_SETCHECK,
                        nd->cfg->settings.ai_fullscreen_typing ? BST_CHECKED : BST_UNCHECKED, 0);
            add_row(nd, SETTINGS_PAGE_AI_BEHAVIOUR, SH_AI_FULLSCREEN_TYPING, NULL, chk, NULL, 1);
        }
        {
            /* "Thinking in saved chats": the item index is the
             * AI_SAVE_REASONING_* value (Ask each time 0, Yes 1, No 2). */
            HWND lbl = make_label2(nd, SH_AI_SAVE_REASONING);
            HWND cmb = make_combo2(nd, IDC_AI_SAVE_REASONING, CBS_DROPDOWNLIST,
                                   SH_AI_SAVE_REASONING);
            static const char *const k_save_reasoning[] = { "Ask each time", "Yes", "No" };
            for (int i = 0; i < 3; i++)
                SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)k_save_reasoning[i]);
            int ssel = nd->cfg->settings.ai_save_reasoning;
            if (ssel != AI_SAVE_REASONING_YES && ssel != AI_SAVE_REASONING_NO)
                ssel = AI_SAVE_REASONING_ASK;
            SendMessage(cmb, CB_SETCURSEL, (WPARAM)ssel, 0);
            add_row(nd, SETTINGS_PAGE_AI_BEHAVIOUR, SH_AI_SAVE_REASONING, lbl, cmb, NULL, 1);
        }
        {
            /* The one policy setting: the level, and whether a new session
             * starts with Auto-approve on -- the pill and the button on the
             * AI panel's status line (spec 2026-10-18 section 2). */
            CmdPolicy pol = nd->cfg->settings.ai_policy_default;
            cmd_policy_clamp(&pol);
            {
                HWND lbl = make_label2(nd, SH_AI_POLICY_ALLOWED);
                HWND cmb = make_combo2(nd, IDC_AI_POLICY_ALLOWED,
                                       CBS_DROPDOWNLIST, SH_AI_POLICY_ALLOWED);
                for (int i = 0; i < POLICY_STOP_COUNT; i++)
                    SendMessage(cmb, CB_ADDSTRING, 0,
                                (LPARAM)cmd_policy_stop_label(i));
                SendMessage(cmb, CB_SETCURSEL, (WPARAM)pol.allowed, 0);
                add_row(nd, SETTINGS_PAGE_AI_BEHAVIOUR, SH_AI_POLICY_ALLOWED, lbl, cmb, NULL, 1);
            }
            {
                HWND chk = make_check2(nd, IDC_AI_POLICY_AUTO, SH_AI_POLICY_AUTO);
                SendMessage(chk, BM_SETCHECK,
                            cmd_policy_auto_on(pol) ? BST_CHECKED : BST_UNCHECKED, 0);
                add_row(nd, SETTINGS_PAGE_AI_BEHAVIOUR, SH_AI_POLICY_AUTO, NULL, chk, NULL, 1);
            }
        }
        {
            /* An ordinary label-and-number row: the label is kept short enough
             * for the label column (tests/test_settings_label_win.c); what "0"
             * means goes in the hint under the row. */
            char buf[16];
            int sec = nd->cfg->settings.ai_tool_timeout_sec;
            if (sec != AI_TOOL_TIMEOUT_SEC_NEVER &&
                (sec < AI_TOOL_TIMEOUT_SEC_MIN || sec > AI_TOOL_TIMEOUT_SEC_MAX))
                sec = AI_TOOL_TIMEOUT_SEC_DEFAULT;
            (void)snprintf(buf, sizeof(buf), "%d", sec);
            HWND lbl = make_label2(nd, SH_AI_TOOL_TIMEOUT);
            HWND ed = make_edit2(nd, buf, IDC_AI_TOOL_TIMEOUT, ES_NUMBER,
                                 SH_AI_TOOL_TIMEOUT);
            add_row(nd, SETTINGS_PAGE_AI_BEHAVIOUR, SH_AI_TOOL_TIMEOUT, lbl, ed, NULL, 1);
        }
        {
            /* Same as the timeout row above, directly under it. */
            char buf[16];
            int rounds = nd->cfg->settings.ai_tool_auto_rounds;
            if (rounds < AI_TOOL_ROUNDS_MIN || rounds > AI_TOOL_ROUNDS_MAX)
                rounds = AI_TOOL_ROUNDS_DEFAULT;
            (void)snprintf(buf, sizeof(buf), "%d", rounds);
            HWND lbl = make_label2(nd, SH_AI_TOOL_ROUNDS);
            HWND ed = make_edit2(nd, buf, IDC_AI_TOOL_ROUNDS, ES_NUMBER,
                                 SH_AI_TOOL_ROUNDS);
            add_row(nd, SETTINGS_PAGE_AI_BEHAVIOUR, SH_AI_TOOL_ROUNDS, lbl, ed, NULL, 1);
        }
        {
            /* The switch the AI can never reach (spec 6.8): off, it is not
             * offered get_settings or change_settings. */
            HWND chk = make_check2(nd, IDC_AI_SETTINGS_TOOL, SH_AI_SETTINGS_TOOL);
            SendMessage(chk, BM_SETCHECK,
                        nd->cfg->settings.ai_settings_tool_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
            add_row(nd, SETTINGS_PAGE_AI_BEHAVIOUR, SH_AI_SETTINGS_TOOL, NULL, chk, NULL, 1);
        }

        /* ==== VOICE ==== */
        {
            const Settings *vs = &nd->cfg->settings;
            nd->voice_dev_listed = voice_gate_on() && !nd->demo;   /* a demo never lists microphones (no COM) */
            voice_page_open(vs, &nd->voice_view);
            const VoicePageView *vv = &nd->voice_view;
            /* The rows are made in the table's order: it is the tab order. */
            {
                HWND chk = make_check2(nd, IDC_VOICE_ENABLE, SH_VOICE_ENABLE);
                SendMessage(chk, BM_SETCHECK,
                            (vs->voice_enabled || nd->demo == 2) ? BST_CHECKED : BST_UNCHECKED, 0);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_ENABLE, NULL, chk, NULL, 1);
            }
            /* "Needs the AI assistant" while the dialog's AI box is off. */
            nd->hVoiceBlock = voice_note(nd, SRID_N_VOICE_BLOCK, "");
            {
                HWND lbl = make_label2(nd, SH_VOICE_STT_PROVIDER);
                HWND cmb = make_combo2(nd, IDC_VOICE_PROVIDER, CBS_DROPDOWNLIST,
                                       SH_VOICE_STT_PROVIDER);
                for (int i = 0; i < NUM_VOICE_PROVIDERS; i++) {
                    const SttProvider *p = voice_stt_provider_find(k_voice_providers[i]);
                    SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)(p ? p->label : k_voice_providers[i]));
                }
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_STT_PROVIDER, lbl, cmb, NULL, 1);
                voice_ui_provider_select(nd, vv->provider);
            }
            nd->hVoiceHears = voice_note(nd, SRID_N_VOICE_HEARS, "");
            {
                HWND lbl = make_label2(nd, SH_VOICE_STT_URL);
                HWND ed = make_edit2(nd, vv->url, IDC_VOICE_URL, 0, SH_VOICE_STT_URL);
                SendMessage(ed, EM_SETLIMITTEXT,
                            (WPARAM)(sizeof(vs->voice_stt_url) - 1u), 0);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_STT_URL, lbl, ed, NULL, 1);
            }
            (void)voice_note(nd, SRID_N_VOICE_URL_WARN,
                "Not encrypted: your API key and recordings cross the network in plain text.");
            {
                const char *k = vv->own_key ? voice_page_saved_key(vs, vv->provider) : "";
                HWND lbl = make_label2(nd, SH_VOICE_STT_KEY);
                HWND ed = make_edit2(nd, k, IDC_VOICE_KEY, ES_PASSWORD, SH_VOICE_STT_KEY);
                nd->voice_showed_key = vv->own_key;
                nd->voice_follows = vv->follows;
                SendMessage(ed, EM_SETLIMITTEXT,
                            (WPARAM)(sizeof(vs->stt_api_key) - 1u), 0);
                pw_reveal_attach(ed);
                HWND check = voice_button(nd, "Check", IDC_VOICE_STT_CHECK, SH_VOICE_STT_CHECK);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_STT_KEY, lbl, ed, check, 1);
            }
            nd->hVoiceGoes = voice_note(nd, SRID_N_VOICE_GOES, "");
            nd->hVoiceKeyMissing = voice_note(nd, SRID_N_VOICE_KEY_MISSING, "");
            /* What Check found: empty until it runs. */
            nd->hVoiceListStatus[1] = voice_status(nd, SRID_N_VOICE_STT_STATUS);
            nd->hVoiceSharedStatus = voice_status(nd, SRID_N_VOICE_SHARED_STATUS);
            {
                HWND chk = make_check2(nd, IDC_VOICE_DIFFERENT, SH_VOICE_DIFFERENT);
                SendMessage(chk, BM_SETCHECK, vv->different ? BST_CHECKED : BST_UNCHECKED, 0);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_DIFFERENT, NULL, chk, NULL, 1);
            }
            {
                size_t np = 0;
                const VoiceAisProvider *tab = voice_ais_providers(&np);
                HWND lbl = make_label2(nd, SH_VOICE_TTS_PROVIDER);
                HWND cmb = make_combo2(nd, IDC_VOICE_TTS_PROVIDER, CBS_DROPDOWNLIST,
                                       SH_VOICE_TTS_PROVIDER);
                SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)"Windows voice");
                for (size_t i = 0; i < np; i++)
                    SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)tab[i].label);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_TTS_PROVIDER, lbl, cmb, NULL, 1);
                /* Unticked, nothing is chosen yet: ticking it starts at the Windows voice. */
                if (vv->different) voice_reader_select(nd, vv->reader);
            }
            {
                HWND lbl = make_label2(nd, SH_VOICE_TTS_URL);
                HWND ed = make_edit2(nd, vs->voice_tts_url, IDC_VOICE_TTS_URL, 0,
                                     SH_VOICE_TTS_URL);
                SendMessage(ed, EM_SETLIMITTEXT, (WPARAM)(sizeof(vs->voice_tts_url) - 1u), 0);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_TTS_URL, lbl, ed, NULL, 1);
            }
            (void)voice_note(nd, SRID_N_VOICE_TTS_WARN,
                "Not encrypted: your API key and each spoken reply's text cross the network in plain text.");
            {
                HWND lbl = make_label2(nd, SH_VOICE_TTS_KEY);
                HWND ed = make_edit2(nd, "", IDC_VOICE_TTS_KEY, ES_PASSWORD, SH_VOICE_TTS_KEY);
                SendMessage(ed, EM_SETLIMITTEXT, (WPARAM)(sizeof(vs->tts_api_key) - 1u), 0);
                pw_reveal_attach(ed);
                HWND check = voice_button(nd, "Check", IDC_VOICE_TTS_CHECK, SH_VOICE_TTS_CHECK);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_TTS_KEY, lbl, ed, check, 1);
            }
            nd->hVoiceListStatus[0] = voice_status(nd, SRID_N_VOICE_AIS_STATUS);
            nd->hVoiceReadsGo = voice_note(nd, SRID_N_VOICE_READS_GO, "");
            (void)voice_note(nd, SRID_N_VOICE_GOES_WARN,
                "Not encrypted: your API key and each spoken reply's text cross the network in plain text.");
            {
                /* Windows voice: Automatic first, then every installed voice. The list
                 * is read from the registry (never sapi.dll); the saved voice is
                 * selected by token id. */
                nd->voice_win_n = voice_voices_list(nd->voice_win, VOICE_INFO_MAX);
                int auto_idx = voice_choose_auto(nd->voice_win, nd->voice_win_n);
                char auto_label[200];
                if (auto_idx >= 0) {
                    char nm[128];
                    voice_display_name(&nd->voice_win[auto_idx], nm, sizeof(nm));
                    (void)snprintf(auto_label, sizeof(auto_label), "Automatic (%s)", nm);
                } else {
                    (void)snprintf(auto_label, sizeof(auto_label),
                                   "Automatic (the Windows default voice)");
                }
                HWND lbl = make_label2(nd, SH_VOICE_WIN_VOICE);
                HWND cmb = make_combo2_wide(nd, IDC_VOICE_WIN_VOICE, SH_VOICE_WIN_VOICE);
                voice_combo_add_utf8(cmb, auto_label);
                for (size_t i = 0; i < nd->voice_win_n; i++) {
                    char nm[128];
                    voice_display_name(&nd->voice_win[i], nm, sizeof(nm));
                    voice_combo_add_utf8(cmb, nm);
                    if (voice_info_is_en_gb(&nd->voice_win[i]) && nd->voice_win[i].female)
                        nd->voice_uk_installed = 1;
                }
                SendMessage(cmb, CB_SETDROPPEDWIDTH, (WPARAM)ns_scale(360, nd->dpi), 0);
                int sel = 0;
                if (vs->voice_windows_voice[0]) {
                    int at = voice_find_saved(nd->voice_win, nd->voice_win_n,
                                              vs->voice_windows_voice);
                    if (at >= 0) sel = at + 1;
                    else nd->voice_win_missing = 1;
                }
                SendMessage(cmb, CB_SETCURSEL, (WPARAM)sel, 0);
                HWND play = voice_button(nd, "Play", IDC_VOICE_PLAY_SAMPLE, SH_VOICE_PLAY_SAMPLE);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_WIN_VOICE, lbl, cmb, play, 1);
            }
            {
                HWND lbl = make_label2(nd, SH_VOICE_AI_VOICE);
                HWND cmb = make_combo2_w(nd, IDC_VOICE_AI_VOICE, CBS_DROPDOWN, SH_VOICE_AI_VOICE);
                SendMessage(cmb, CB_LIMITTEXT, (WPARAM)(sizeof(vs->voice_ai_voice) - 1u), 0);
                SendMessage(cmb, CB_SETDROPPEDWIDTH, (WPARAM)ns_scale(360, nd->dpi), 0);
                HWND play = voice_button(nd, "Play", IDC_VOICE_PLAY_AI_VOICE, SH_VOICE_PLAY_AI_VOICE);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_AI_VOICE, lbl, cmb, play, 1);
            }
            {
                /* Reading speed: the themed slider over the ten stops, its "1.25x" beside it. */
                HWND lbl = make_label2(nd, SH_VOICE_SPEED);
                HWND sl = ns_slider_create(nd->hPage, IDC_VOICE_SPEED, VOICE_SPEED_STEP_MIN,
                                           VOICE_SPEED_STEP_MAX, voice_speed_step(vs->voice_speed));
                page_track(nd, sl, SH_VOICE_SPEED);
                WCHAR wtxt[16];
                voice_speed_text(vs->voice_speed, wtxt, 16);
                HWND val = page_ctrl_w(nd, L"STATIC", wtxt, SS_LEFT | SS_CENTERIMAGE | SS_NOTIFY | SS_NOPREFIX,
                                       IDC_VOICE_SPEED_VALUE, SH_VOICE_SPEED);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_SPEED, lbl, sl, val, 1);
            }
            /* Why Play could not speak. */
            nd->hVoicePlayNote = make_hint(nd, "");
            nd->ctrl_voice_play_note = add_row(nd, SETTINGS_PAGE_VOICE, SRID_N_VOICE_PLAY, NULL, nd->hVoicePlayNote, NULL, 0);
            (void)voice_note(nd, SRID_N_VOICE_WINDOWS_READS, "The Windows voice on this PC reads replies");
            (void)voice_note(nd, SRID_N_VOICE_WIN_MISSING,
                "The saved voice is not installed on this PC: using Automatic");
            (void)voice_note(nd, SRID_N_VOICE_NO_UK,
                "No British English woman's voice is installed: add English (United "
                "Kingdom) under Windows Settings > Time & language > Speech");

            {
                HWND lbl = make_label2(nd, SH_VOICE_MODE);
                HWND cmb = make_combo2(nd, IDC_VOICE_MODE, CBS_DROPDOWNLIST, SH_VOICE_MODE);
                for (int i = 0; i < VFIN_COUNT; i++)
                    SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)voice_finish_label(i));
                SendMessage(cmb, CB_SETCURSEL,
                            (WPARAM)voice_finish_from(vs->voice_mode, vs->voice_auto_send), 0);
                SendMessage(cmb, CB_SETDROPPEDWIDTH, (WPARAM)ns_scale(300, nd->dpi), 0);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_MODE, lbl, cmb, NULL, 1);
            }
            {
                HWND lbl = make_label2(nd, SH_VOICE_PTT_KEY);
                HWND cmb = make_combo2(nd, IDC_VOICE_PTT_KEY, CBS_DROPDOWNLIST,
                                       SH_VOICE_PTT_KEY);
                for (int i = 0; i < VOICE_PTT_COUNT; i++)
                    SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)voice_ptt_key_label(i));
                voice_combo_add_utf8(cmb, "Other\xE2\x80\xA6");   /* "Other..." with the real ellipsis */
                nd->voice_key_prev = voice_ptt_key_valid(vs->voice_ptt_key) ? vs->voice_ptt_key
                                                                          : (int)VOICE_PTT_RIGHT_SHIFT;
                SendMessage(cmb, CB_SETCURSEL, (WPARAM)voice_ptt_combo_index(nd->voice_key_prev), 0);
                HWND ed = make_edit2(nd, voice_ptt_other_text(nd->voice_key_prev),
                                     IDC_VOICE_PTT_KEY_OTHER, 0, SH_VOICE_PTT_KEY_OTHER);
                SendMessage(ed, EM_SETLIMITTEXT, 31, 0);
                {
                    wchar_t cue[96];
                    if (MultiByteToWideChar(CP_UTF8, 0, VOICE_PTT_OTHER_CUE, -1, cue,
                                            (int)(sizeof(cue) / sizeof(cue[0]))) > 0)
                        SendMessageW(ed, EM_SETCUEBANNER, TRUE, (LPARAM)cue);   /* TRUE: still shown while focused */
                }
                nd->ctrl_voice_ptt = add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_PTT_KEY, lbl, cmb, ed, 1);
            }
            nd->hVoiceTalk = voice_note(nd, SRID_N_VOICE_TALK, "");
            nd->hVoiceKeyHint = make_hint(nd, "");
            nd->ctrl_voice_ptt_hint = add_row(nd, SETTINGS_PAGE_VOICE, SRID_N_VOICE_KEY_OTHER, NULL, nd->hVoiceKeyHint, NULL, 0);   /* control column, under the combo */
            {
                /* The list is filled only once voice has been saved on (the
                 * audio thread enumerates then); until then one placeholder. */
                HWND lbl = make_label2(nd, SH_VOICE_DEVICE);
                HWND cmb = make_combo2_wide(nd, IDC_VOICE_DEVICE, SH_VOICE_DEVICE);
                voice_dev_fill(nd, cmb);
                HWND test = voice_button(nd, settings_help_get((int)SH_VOICE_TEST)->label,
                                         IDC_VOICE_TEST, SH_VOICE_TEST);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_DEVICE, lbl, cmb, test, 1);
            }
            {
                /* The level meter, painted in WM_DRAWITEM; empty until Test. */
                HWND meter = page_ctrl(nd, "STATIC", "", SS_OWNERDRAW,
                                       IDC_VOICE_METER, SH_NONE);
                add_row(nd, SETTINGS_PAGE_VOICE, SRID_VOICE_METER, NULL, meter, NULL, 1);
            }
            /* "No microphone was found." and the like, after a Test. */
            nd->hVoiceTestNote = make_hint(nd, "");
            nd->ctrl_voice_test_note = add_row(nd, SETTINGS_PAGE_VOICE, SRID_N_VOICE_TEST, NULL, nd->hVoiceTestNote, NULL, 0);
            (void)voice_note(nd, SRID_N_VOICE_AEC,
                "Your microphone reports no echo cancellation: a headset works best");
            {
                HWND chk = make_check2(nd, IDC_VOICE_ADVANCED, SH_VOICE_ADVANCED);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_ADVANCED, NULL, chk, NULL, 1);
            }

            {
                HWND lbl = make_label2(nd, SH_VOICE_LANGUAGE);
                HWND cmb = make_combo2_wide(nd, IDC_VOICE_LANG, SH_VOICE_LANGUAGE);
                size_t nl = 0;
                const VoiceLang *lt = voice_lang_table(&nl);
                for (size_t i = 0; i < nl; i++)
                    voice_combo_add_utf8(cmb, lt[i].label);
                /* The closed box shrinks beside the Other box; the list keeps room for the names. */
                SendMessage(cmb, CB_SETDROPPEDWIDTH, (WPARAM)ns_scale(170, nd->dpi), 0);
                voice_combo_add_utf8(cmb, "Other\xE2\x80\xA6");   /* "Other..." with the real ellipsis */
                int lsel = voice_lang_combo_index(vs->voice_stt_language);
                if (nd->demo == 2) lsel = voice_lang_combo_index("en-GB");   /* the demo forces English (UK) */
                SendMessage(cmb, CB_SETCURSEL, (WPARAM)lsel, 0);
                (void)snprintf(nd->voice_lang_prev, sizeof(nd->voice_lang_prev), "%s",
                               vs->voice_stt_language);
                (void)snprintf(nd->voice_lang_loaded_other, sizeof(nd->voice_lang_loaded_other),
                               "%s", lsel == (int)nl ? vs->voice_stt_language : "");
                HWND ed = make_edit2(nd, lsel == (int)nl ? vs->voice_stt_language : "",
                                     IDC_VOICE_LANG_OTHER, 0, SH_VOICE_LANGUAGE_OTHER);
                SendMessage(ed, EM_SETLIMITTEXT, 31, 0);
                {
                    wchar_t cue[96];
                    if (MultiByteToWideChar(CP_UTF8, 0, VOICE_LANG_OTHER_CUE, -1, cue,
                                            (int)(sizeof(cue) / sizeof(cue[0]))) > 0)
                        SendMessageW(ed, EM_SETCUEBANNER, TRUE, (LPARAM)cue);   /* TRUE: still shown while focused */
                }
                nd->ctrl_voice_lang = add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_LANGUAGE, lbl, cmb, ed, 1);
                nd->hVoiceLangHint = make_hint(nd, "");
                nd->ctrl_voice_lang_hint = add_row(nd, SETTINGS_PAGE_VOICE, SRID_N_VOICE_LANG_OTHER, NULL, nd->hVoiceLangHint, NULL, 0);   /* control column, under the combo */
            }
            {
                HWND lbl = make_label2(nd, SH_VOICE_PTT_MODE);
                HWND cmb = make_combo2(nd, IDC_VOICE_PTT_MODE, CBS_DROPDOWNLIST,
                                       SH_VOICE_PTT_MODE);
                for (int i = 0; i < VOICE_MODE_COUNT; i++)
                    SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)voice_ptt_mode_label(i));
                int msel = vs->voice_ptt_mode;
                if (msel < 0 || msel >= VOICE_MODE_COUNT) msel = VOICE_MODE_TOGGLE;
                SendMessage(cmb, CB_SETCURSEL, (WPARAM)msel, 0);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_PTT_MODE, lbl, cmb, NULL, 1);
            }
            {
                char buf[16];
                (void)snprintf(buf, sizeof(buf), "%d", vs->voice_mic_delay_ms);
                HWND lbl = make_label2(nd, SH_VOICE_MIC_DELAY);
                HWND ed = make_edit2(nd, buf, IDC_VOICE_MIC_DELAY, ES_NUMBER,
                                     SH_VOICE_MIC_DELAY);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_MIC_DELAY, lbl, ed, NULL, 1);
            }
            {
                /* Microphone gain: the themed slider, its "+12 dB" value beside it. */
                HWND lbl = make_label2(nd, SH_VOICE_MIC_GAIN);
                int g0 = nd->demo == 2 ? 6 : voice_gain_clamp(vs->voice_mic_gain_db);   /* the demo shows +6 dB */
                HWND sl = ns_slider_create(nd->hPage, IDC_VOICE_GAIN,
                                           VOICE_GAIN_MIN_DB, VOICE_GAIN_MAX_DB, g0);
                page_track(nd, sl, SH_VOICE_MIC_GAIN);
                char gtxt[16];
                voice_gain_label(g0, gtxt, sizeof(gtxt));
                HWND val = page_ctrl(nd, "STATIC", gtxt, SS_LEFT | SS_CENTERIMAGE,
                                     IDC_VOICE_GAIN_VALUE, SH_VOICE_MIC_GAIN);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_MIC_GAIN, lbl, sl, val, 1);
            }
            {
                /* Editable: the list is only a suggestion (voice_model_seed). */
                HWND lbl = make_label2(nd, SH_VOICE_STT_MODEL);
                HWND cmb = make_combo2_w(nd, IDC_VOICE_MODEL, CBS_DROPDOWN,
                                         SH_VOICE_STT_MODEL);
                if (vs->voice_stt_model[0]) voice_combo_set_utf8(cmb, vs->voice_stt_model);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_STT_MODEL, lbl, cmb, NULL, 1);
            }
            {
                HWND lbl = make_label2(nd, SH_VOICE_STT_LIVE_MODEL);
                HWND cmb = make_combo2_w(nd, IDC_VOICE_LIVE_MODEL, CBS_DROPDOWN,
                                         SH_VOICE_STT_LIVE_MODEL);
                if (vs->voice_stt_live_model[0])
                    voice_combo_set_utf8(cmb, vs->voice_stt_live_model);
                SendMessageW(cmb, CB_SETCUEBANNER, 0,
                             (LPARAM)L"the provider's default");   /* empty = the default */
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_STT_LIVE_MODEL, lbl, cmb, NULL, 1);
            }
            {
                HWND lbl = make_label2(nd, SH_VOICE_AI_MODEL);
                HWND cmb = make_combo2_w(nd, IDC_VOICE_AI_MODEL, CBS_DROPDOWN, SH_VOICE_AI_MODEL);
                SendMessage(cmb, CB_LIMITTEXT, (WPARAM)(sizeof(vs->voice_ai_tts_model) - 1u), 0);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_AI_MODEL, lbl, cmb, NULL, 1);
            }
            {
                HWND lbl = make_label2(nd, SH_VOICE_TTS_BASE);
                HWND ed = make_edit2(nd, "", IDC_VOICE_TTS_BASE, 0, SH_VOICE_TTS_BASE);
                SendMessage(ed, EM_SETLIMITTEXT, (WPARAM)(CFG_STR_MAX - 1), 0);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_TTS_BASE, lbl, ed, NULL, 1);
            }
            (void)voice_note(nd, SRID_N_VOICE_BASE_WARN,
                "Not encrypted: your API key and each spoken reply's text cross the network in plain text.");
            /* The saved reading fields; an unknown provider keeps its texts. */
            voice_ais_seed(nd, voice_ais_provider_find(vs->voice_tts_provider),
                           vs->voice_ai_voice, vs->voice_ai_tts_model, vs->voice_tts_base);
            (void)snprintf(nd->voice_boxes_for, sizeof(nd->voice_boxes_for), "%s",
                           vs->voice_tts_provider);
            {
                /* Accent and style: multi-line, 1,023 bytes; newlines are stored as \n. */
                char shown[2200];
                size_t o = 0;
                for (const char *q = vs->voice_ai_style; *q && o + 2 < sizeof(shown); q++) {
                    if (*q == '\n') shown[o++] = '\r';
                    shown[o++] = *q;
                }
                shown[o] = '\0';
                HWND lbl = make_label2(nd, SH_VOICE_AI_STYLE);
                HWND ed = page_ctrl(nd, "EDIT", shown,
                    WS_BORDER | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN,
                    IDC_VOICE_AI_STYLE, SH_VOICE_AI_STYLE);
                SendMessage(ed, EM_SETLIMITTEXT, (WPARAM)(sizeof(vs->voice_ai_style) - 1u), 0);
                SendMessage(ed, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                            MAKELPARAM(3, 3));
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_AI_STYLE, lbl, ed, NULL, 1);
            }
            {
                /* Pause before sending: seconds with one decimal; Save clamps to 0.5..3.0. */
                char pbuf[16];
                voice_pause_format(vs->voice_pause_ms, pbuf, sizeof(pbuf));
                HWND lbl = make_label2(nd, SH_VOICE_PAUSE);
                HWND ed = make_edit2(nd, pbuf, IDC_VOICE_PAUSE, 0, SH_VOICE_PAUSE);
                SendMessage(ed, EM_SETLIMITTEXT, 8, 0);
                HWND secs = make_hint(nd, "seconds");
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_PAUSE, lbl, ed, secs, 1);
            }
            {
                HWND chk = make_check2(nd, IDC_VOICE_MUTE_SPEAKING, SH_VOICE_MUTE_SPEAKING);
                SendMessage(chk, BM_SETCHECK,
                            vs->voice_conv_mute_speaking ? BST_CHECKED : BST_UNCHECKED, 0);
                add_row(nd, SETTINGS_PAGE_VOICE, SH_VOICE_MUTE_SPEAKING, NULL, chk, NULL, 1);
            }
            (void)voice_note(nd, SRID_N_VOICE_DUCK,
                "Windows may lower other sounds during a conversation. To stop that: "
                "Control Panel > Sound > Communications > Do nothing.");
            voice_lang_sync(nd, 0);
            voice_key_sync(nd, 0);
            /* Voice saved on: ask the audio thread for the microphones and
             * to tell us when one comes or goes. */
            g_voice_dlg = nd;
            if (nd->voice_dev_listed) {
                voice_audio_enumerate();
                voice_audio_watch_devices(1);
            }
        }

        /* ==== AI_WEB ==== */
        {
            HWND chk = make_check2(nd, IDC_AI_WEB_FETCH, SH_AI_WEB_FETCH);
            SendMessage(chk, BM_SETCHECK,
                        nd->cfg->settings.ai_web_fetch_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
            add_row(nd, SETTINGS_PAGE_AI_WEB, SH_AI_WEB_FETCH, NULL, chk, NULL, 1);
        }
        {
        int is_custom_search =
            (_stricmp(nd->cfg->settings.ai_search_provider, "custom") == 0);
        {
            HWND lbl = make_label2(nd, SH_AI_SEARCH);
            HWND cmb = make_combo2(nd, IDC_AI_SEARCH_COMBO, CBS_DROPDOWNLIST,
                                   SH_AI_SEARCH);
            int sel = 0;
            for (int i = 0; i < search_provider_count(); i++)
                SendMessage(cmb, CB_ADDSTRING, 0, (LPARAM)search_provider_label(i));
            /* An unknown stored value (-1) shows the first entry. */
            sel = search_provider_index(nd->cfg->settings.ai_search_provider);
            if (sel < 0) sel = 0;
            SendMessage(cmb, CB_SETCURSEL, (WPARAM)sel, 0);
            add_row(nd, SETTINGS_PAGE_AI_WEB, SH_AI_SEARCH, lbl, cmb, NULL, 1);
        }
        {
            HWND lbl = make_label2(nd, SH_AI_SEARCH_URL);
            HWND ed = make_edit2(nd, nd->cfg->settings.ai_search_url,
                                 IDC_AI_SEARCH_URL, 0, SH_AI_SEARCH_URL);
            nd->ctrl_ai_search_url = add_row(nd, SETTINGS_PAGE_AI_WEB, SH_AI_SEARCH_URL, lbl, ed, NULL, is_custom_search);
        }
        }
        {
            char buf[8];
            int max_r = nd->cfg->settings.ai_max_search_results;
            if (max_r <= 0) max_r = 7;
            (void)snprintf(buf, sizeof(buf), "%d", max_r);
            HWND lbl = make_label2(nd, SH_AI_MAX_RESULTS);
            HWND ed = make_edit2(nd, buf, IDC_AI_MAX_RESULTS, ES_NUMBER,
                                 SH_AI_MAX_RESULTS);
            add_row(nd, SETTINGS_PAGE_AI_WEB, SH_AI_MAX_RESULTS, lbl, ed, NULL, 1);
        }

        /* ==== DEBUGGING ==== */
        debug_build_page(nd);

        /* ==== ABOUT ==== */
        add_row(nd, SETTINGS_PAGE_ABOUT, SRID_ABOUT_VERSION, NULL,
                make_hint(nd, "Nutshell v" APP_VERSION), NULL, 1);
        add_row(nd, SETTINGS_PAGE_ABOUT, SRID_ABOUT_COPYRIGHT, NULL,
                make_hint(nd, "Copyright (C) 2027 Thomas Sulkiewicz"), NULL, 1);
        add_row(nd, SETTINGS_PAGE_ABOUT, SRID_ABOUT_BLURB, NULL,
                make_hint(nd, "Windows SSH terminal with built-in AI assistance."), NULL, 1);

        /* ---- Buttons + footer (children of the main window) ---- */
        nd->hBtnCancel = CreateWindow("BUTTON", "Close",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            0, 0, 10, 10, hwnd, (HMENU)IDCANCEL, NULL, NULL);
        nd->hBtnOK = CreateWindow("BUTTON", "Save",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            0, 0, 10, 10, hwnd, (HMENU)IDOK, NULL, NULL);
        nd->hSaved = CreateWindow("STATIC", "Saved",
            WS_CHILD | SS_OWNERDRAW,
            0, 0, 10, 10, hwnd, (HMENU)IDC_SETTINGS_SAVED, NULL, NULL);
        nd->hFooter = CreateWindow("STATIC", "Nutshell v" APP_VERSION,
            WS_CHILD | WS_VISIBLE | SS_LEFT,
            0, 0, 10, 10, hwnd, NULL, NULL, NULL);

        /* ---- Fonts ---- */
        {
            nd->hDlgFont = ns_font(FONT_BODY, nd->dpi);
            if (nd->hDlgFont)
                EnumChildWindows(hwnd, SetFontProc, (LPARAM)nd->hDlgFont);
            apply_row_fonts(nd);
        }

        /* ---- Theme: look up from config, create brushes, apply chrome ---- */
        {
            int idx = ui_theme_find(nd->cfg->settings.colour_scheme);
            nd->theme = ui_theme_get(idx);
            nd->hBrBgPrimary   = CreateSolidBrush(theme_cr(nd->theme->bg_primary));
            nd->hBrBgSecondary = CreateSolidBrush(theme_cr(nd->theme->bg_secondary));
            nav_resolve_tokens(nd);
            themed_apply_title_bar(hwnd, nd->theme);
            themed_apply_borders(hwnd, nd->theme);
        }

        /* ---- Scrollbars: whole-page, and AI instructions ---- */
        csb_register(GetModuleHandle(NULL));
        nd->hPageScroll = csb_create(nd->hPage, 0, 0, CSB_WIDTH, 10,
                                     nd->theme, GetModuleHandle(NULL));
        {
            HWND hEdit = GetDlgItem(nd->hPage, IDC_AI_SYSTEM_NOTES);
            if (hEdit) {
                HDC hdc = GetDC(hEdit);
                HGDIOBJ old = SelectObject(hdc, (HGDIOBJ)nd->hDlgFont);
                TEXTMETRIC tm;
                GetTextMetrics(hdc, &tm);
                nd->sys_notes_line_h = tm.tmHeight + tm.tmExternalLeading;
                if (nd->sys_notes_line_h < 1) nd->sys_notes_line_h = 16;
                SelectObject(hdc, old);
                ReleaseDC(hEdit, hdc);

                nd->hSysNotesScroll = csb_create(nd->hPage, 0, 0, CSB_WIDTH, 10,
                                                 nd->theme, GetModuleHandle(NULL));
                SetTimer(hwnd, IDT_SYSNOTES_SCROLL, 50, NULL);
            }
        }

        /* ---- Help tip: one tool per control, from the help table. Created
         * after the fonts and the theme block: its colours come from the
         * dialog's own theme (nd->theme), not the main window's. ---- */
        {
            ThemeTokens tok;
            ui_theme_resolve(nd->theme, &tok);
            nd->hTip = ns_tip_create(hwnd, nd->dpi, nd->hDlgFont, &tok);
            if (nd->hTip) {
                HWND hModel = GetDlgItem(nd->hPage, IDC_AI_CUSTOM_MODEL);
                HWND hVModel = GetDlgItem(nd->hPage, IDC_VOICE_MODEL);
                HWND hVLive = GetDlgItem(nd->hPage, IDC_VOICE_LIVE_MODEL);
                HWND hAVoice = GetDlgItem(nd->hPage, IDC_VOICE_AI_VOICE);
                HWND hAModel = GetDlgItem(nd->hPage, IDC_VOICE_AI_MODEL);
                for (int i = 0; i < nd->n_tips; i++) {
                    const SettingsHelp *e = settings_help_get((int)nd->tips[i].help);
                    if (!e) continue;
                    (void)ns_tip_add(nd->hTip, nd->tips[i].hwnd, e->text);
                    /* The editable combo's own window covers only its button:
                     * its edit gets a second tool with the same text. */
                    if (nd->tips[i].hwnd == hModel)
                        (void)ns_tip_add_combo(nd->hTip, hModel, e->text);
                    if (nd->tips[i].hwnd == hVModel)
                        (void)ns_tip_add_combo(nd->hTip, hVModel, e->text);
                    if (nd->tips[i].hwnd == hVLive)
                        (void)ns_tip_add_combo(nd->hTip, hVLive, e->text);
                    if (nd->tips[i].hwnd == hAVoice)
                        (void)ns_tip_add_combo(nd->hTip, hAVoice, e->text);
                    if (nd->tips[i].hwnd == hAModel)
                        (void)ns_tip_add_combo(nd->hTip, hAModel, e->text);
                }
                /* Every setting's own control is on the tip list. */
                for (int i = 0; i < nd->n_ctrls; i++) {
                    const SettingsCtrl *c = &nd->ctrls[i];
                    if (!c->def || c->def->help == SH_NONE || !c->hCtrl) continue;
                    if (c->def->kind != SROW_FIELD && c->def->kind != SROW_CHECK) continue;
                    int found = 0;
                    for (int t = 0; t < nd->n_tips && !found; t++)
                        found = nd->tips[t].hwnd == c->hCtrl;
                    if (!found)
                        DLOG(DLOG_GENERAL, DLOG_ERROR, 0u, "settings.tips",
                             "row %d on page %d has no tip (%d of %d recorded, %d dropped)",
                             c->def->id, c->page, nd->n_tips, SETTINGS_TIPS_MAX,
                             nd->tips_dropped);
                }
                /* A disabled child takes no mouse input; the page host sees it
                 * instead, so Session and the recorder level also get a rect
                 * tool, placed by relayout_page(). */
                const SettingsHelp *es = settings_help_get((int)SH_AUTOCONNECT_SESSION);
                const SettingsHelp *er = settings_help_get((int)SH_DBG_RECORDER);
                if (es)
                    (void)ns_tip_add_rect(nd->hTip, nd->hPage, IDC_AUTOCONNECT_COMBO,
                                          NULL, es->text);
                if (er)
                    (void)ns_tip_add_rect(nd->hTip, nd->hPage, IDC_DBG_RECORDER_LEVEL,
                                          NULL, er->text);
            }
        }

        /* ---- Initial nav selection + first layout pass ---- */
        {
            int idx = -1;
            if (nd->initial_page >= 0)
                idx = settings_nav_index_of_page(nd->initial_page);
            if (idx < 0)
                idx = settings_nav_first_page();
            SendMessage(nd->hNav, LB_SETCURSEL, (WPARAM)idx, 0);
            const SettingsNavEntry *e = settings_nav_at(idx);
            nd->cur_page = e ? e->page_id : SETTINGS_PAGE_APPEARANCE;
            page_title_set(nd);
        }
        ai_url_warn_sync(nd);
        ai_enable_sync(nd);
        voice_enable_sync(nd);
        settings_rebase(nd);
        (void)settings_check(nd);
        relayout(hwnd, nd);

        return 0;
    }

    case WM_MOVE:
        /* The F1 help is a screen-anchored pop-up: it does not follow. */
        if (d) help_pop_hide(d);
        break;

    case WM_SIZE:
        if (d && wParam != SIZE_MINIMIZED) {
            relayout(hwnd, d);
            InvalidateRect(hwnd, NULL, TRUE);
        }
        return 0;

    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lParam;
        /* The monitor the dialog is on: before WM_CREATE has stored it, ask
         * the window. The frame is measured at that DPI too, not the system's. */
        int ddpi = d ? d->dpi : get_window_dpi(hwnd);
        SettingsMetrics m;
        settings_metrics_init(&m, ddpi);
        RECT wr = {0, 0, m.min_w, m.min_h};
        settings_adjust_rect(&wr, (DWORD)GetWindowLong(hwnd, GWL_STYLE), ddpi);
        int mw = 0, mh = 0;
        /* Never taller or wider than the monitor's work area: on a short
         * screen the nav list scrolls instead. */
        int work_w = 0, work_h = 0;
        MONITORINFO wmi;
        wmi.cbSize = sizeof(wmi);
        if (GetMonitorInfo(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &wmi)) {
            work_w = (int)(wmi.rcWork.right - wmi.rcWork.left);
            work_h = (int)(wmi.rcWork.bottom - wmi.rcWork.top);
        }
        settings_min_window_size_capped(&m, (int)(wr.right - wr.left) - m.min_w,
                                        (int)(wr.bottom - wr.top) - m.min_h,
                                        work_w, work_h, &mw, &mh);
        mmi->ptMinTrackSize.x = mw;
        mmi->ptMinTrackSize.y = mh;
        return 0;
    }

    case WM_DPICHANGED:
        if (d) {
            /* Moved to a monitor with another scale: fonts at the new DPI
             * come from the shared cache (never ns_font_flush(): the main
             * window, disabled behind this one, still uses its own), every
             * pixel size is recomputed from d->dpi by relayout(), and the
             * window takes the rectangle Windows suggests. */
            int old_dpi = d->dpi;
            help_pop_hide(d);
            d->dpi = (int)HIWORD(wParam);
            d->scroll = settings_scroll_rescale(d->scroll, old_dpi, d->dpi);
            dpi_refresh_fonts(d);
            const RECT *sr = (const RECT *)lParam;
            if (sr)
                SetWindowPos(hwnd, NULL, sr->left, sr->top,
                             sr->right - sr->left, sr->bottom - sr->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            relayout(hwnd, d);   /* WM_SIZE does not fire when the size is unchanged */
            InvalidateRect(hwnd, NULL, TRUE);
            return 0;
        }
        break;

    case WM_AI_MODELS_DONE: {
        FetchModelsCtx *ctx = (FetchModelsCtx *)lParam;
        if (!d) return 0;   /* tearing down: WM_DESTROY dropped the window's reference */
        if (ctx != d->models) return 0;   /* not the request this window is waiting on */
        d->models = NULL;
        thread_join_reap(&d->models_thread);   /* its handle: the thread is on its way out */
        if (ctx && ctx->result) {
            /* Re-enable the refresh button (only while the switch is on) */
            ai_enable_sync(d);
            voice_enable_sync(d);

            if (strncmp(ctx->result, "Error:", 6) == 0) {
                /* ctx stays alive until the release below; d is not read
                 * again after the notice (the window may be gone). */
                (void)notice_dlg_msg(hwnd, NOTICE_MSG_MODELS_ERROR,
                                     ctx->result, d->theme);
            } else {
                /* Parse newline-separated model IDs into the combo */
                HWND hCombo = GetDlgItem(d->hPage, IDC_AI_CUSTOM_MODEL);
                /* Remember current text */
                char cur[256] = {0};
                GetWindowText(hCombo, cur, (int)sizeof(cur));

                SendMessage(hCombo, CB_RESETCONTENT, 0, 0);
                char *line = ctx->result;
                int added = 0;
                while (*line) {
                    char *nl = strchr(line, '\n');
                    if (nl) *nl = '\0';
                    if (line[0]) {
                        SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)line);
                        added++;
                    }
                    if (!nl) break;
                    line = nl + 1;
                }
                /* Put back the text the box had: the item with that text when there is one, else the
                 * text itself; an empty model stays empty (refresh spec 8). Never item 0. */
                int idx = (int)SendMessage(hCombo, CB_FINDSTRINGEXACT,
                                           (WPARAM)-1, (LPARAM)cur);
                if (idx >= 0) SendMessage(hCombo, CB_SETCURSEL, (WPARAM)idx, 0);
                SetWindowText(hCombo, cur);

                if (added == 0)
                    (void)notice_dlg_msg(hwnd, NOTICE_MSG_MODELS_NONE,
                                         NULL, d->theme);
            }
        }
        models_ctx_release(ctx);   /* the window's reference; wipes the key when last */
        return 0;
    }

    case WM_VOICE_LIST_DONE:
        voice_list_done(d, (unsigned)wParam, (int)lParam);
        return 0;

    case WM_VOICE_LIST_PICK:
        if (d) { voice_list_pick(d); (void)settings_check(d); }
        return 0;

    case WM_SETTINGS_CHECK:
        if (d) { d->check_posted = 0; (void)settings_check(d); }
        return 0;

    case WM_TIMER:
        if (wParam == IDT_SYSNOTES_SCROLL && d) {
            sys_notes_sync_scroll(d);
            return 0;
        }
        if (wParam == IDT_HELP_POP && d) {
            /* The F1 help follows the focus: it goes when the focus moves. */
            if (focus_owner(GetFocus()) != d->tip_focus) help_pop_hide(d);
            return 0;
        }
        if (wParam == IDT_SAVED && d) {
            saved_note_hide(d);
            return 0;
        }
        break;

    case WM_ERASEBKGND:
        if (d && d->theme) {
            HDC hdc = (HDC)wParam;
            RECT rc;
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, d->hBrBgPrimary);

            SettingsMetrics m;
            settings_metrics_init(&m, d->dpi);
            SettingsRect nav, content, buttons;
            settings_layout_regions(rc.right, rc.bottom, &m, &nav, &content, &buttons);

            HPEN hPen = CreatePen(PS_SOLID, 1, theme_cr(d->theme->border));
            HGDIOBJ old = SelectObject(hdc, hPen);
            /* The gap above the nav list is part of its pane. */
            RECT gap = { 0, 0, nav.w, nav.y };
            FillRect(hdc, &gap, d->hBrBgSecondary);
            MoveToEx(hdc, nav.w, 0, NULL);
            LineTo(hdc, nav.w, buttons.y);
            MoveToEx(hdc, 0, buttons.y, NULL);
            LineTo(hdc, rc.right, buttons.y);
            SelectObject(hdc, old);
            DeleteObject(hPen);
            return 1;
        }
        break;

    case WM_MOUSEWHEEL:
        /* Over the menu (when it has nothing to scroll) or the buttons. */
        if (d && d->hPage) return SendMessage(d->hPage, umsg, wParam, lParam);
        break;

    case WM_CTLCOLORSTATIC:
        if (d && d->theme) {
            SetTextColor((HDC)wParam, theme_cr(d->theme->text_dim));
            SetBkColor((HDC)wParam, theme_cr(d->theme->bg_primary));
            return (LRESULT)d->hBrBgPrimary;
        }
        break;

    case WM_CTLCOLORLISTBOX:
        if (d && d->theme) {
            SetTextColor((HDC)wParam, theme_cr(d->theme->text_main));
            SetBkColor((HDC)wParam, theme_cr(d->theme->bg_secondary));
            return (LRESULT)d->hBrBgSecondary;
        }
        break;

    case WM_DRAWITEM:
        if (d && d->theme) {
            LPDRAWITEMSTRUCT dis = (LPDRAWITEMSTRUCT)lParam;
            if ((int)dis->CtlID == IDC_SETTINGS_NAV) {
                /* Off-screen: the list redraws the selected row on every hover
                 * change while it has the focus, and must not show it half drawn. */
                DRAWITEMSTRUCT item = *dis;
                NsPaintBuf buf;
                item.hDC = ns_buf_begin(&buf, dis->hDC, &dis->rcItem);
                draw_nav_item(d, &item);
                ns_buf_end(&buf);
                return TRUE;
            }
            if ((int)dis->CtlID == IDC_SETTINGS_SAVED) {
                saved_note_draw(d, dis);
                return TRUE;
            }
            int is_primary = ((int)dis->CtlID == IDOK);
            draw_themed_button_tok(dis, d->theme, &d->tok, is_primary);
            return TRUE;
        }
        break;

    case WM_COMMAND:
        /* From a page's control: see, once this message is done with, whether
         * anything differs from what was saved. (Posted because an editable
         * combo's text only follows its notification.) */
        if (d && lParam && !d->check_posted && IsChild(d->hPage, (HWND)lParam)) {
            d->check_posted = PostMessage(hwnd, WM_SETTINGS_CHECK, 0, 0) ? 1 : 0;
        }
        switch (LOWORD(wParam)) {

        case IDC_SETTINGS_NAV:
            if (HIWORD(wParam) == LBN_SELCHANGE && d) {
                int new_idx = (int)SendMessage(d->hNav, LB_GETCURSEL, 0, 0);
                int old_idx = settings_nav_index_of_page(d->cur_page);
                int dir = (new_idx >= old_idx) ? 1 : -1;
                const SettingsNavEntry *sel = settings_nav_at(new_idx);
                if (d->nav_in_char) break;   /* the type-ahead reports its final row itself */
                if (sel && sel->is_header) {   /* a header opens its first page */
                    int first = settings_nav_step(new_idx, 1);
                    if (first >= 0) new_idx = first;
                }
                new_idx = settings_nav_resolve(new_idx, dir);
                SendMessage(d->hNav, LB_SETCURSEL, (WPARAM)new_idx, 0);
                const SettingsNavEntry *e = settings_nav_at(new_idx);
                if (e && e->page_id == d->cur_page) break;   /* already there: keep scroll and layout */
                if (e) {
                    d->cur_page = e->page_id;
                    d->scroll = 0;
                    if (d->cur_page != SETTINGS_PAGE_VOICE)
                        voice_test_apply(d, VT_EV_PAGE_AWAY);
                    page_title_set(d);
                    relayout(hwnd, d);
                    InvalidateRect(d->hPage, NULL, TRUE);
                }
            }
            break;

        case IDC_AI_SEARCH_COMBO:
            /* Show/hide custom search URL field */
            if (HIWORD(wParam) == CBN_SELCHANGE && d) {
                int sel = (int)SendDlgItemMessage(d->hPage, IDC_AI_SEARCH_COMBO,
                                                  CB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < search_provider_count() && d->ctrl_ai_search_url) {
                    d->ctrl_ai_search_url->visible =
                        (_stricmp(search_provider_value(sel), "custom") == 0);
                    relayout(hwnd, d);
                    InvalidateRect(d->hPage, NULL, TRUE);
                }
            }
            break;

        case IDC_AI_PROVIDER_COMBO:
            /* Show/hide custom URL field; repopulate model combo */
            if (HIWORD(wParam) == CBN_SELCHANGE && d) {
                int sel = (int)SendDlgItemMessage(d->hPage, IDC_AI_PROVIDER_COMBO,
                                                  CB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < NUM_AI_PROVIDERS && d->ctrl_ai_base_url) {
                    d->ctrl_ai_base_url->visible =
                        (_stricmp(k_ai_providers[sel], "custom") == 0);
                    ai_url_warn_sync(d);
                    /* Clear model — user must press refresh to populate */
                    HWND hMdl = GetDlgItem(d->hPage, IDC_AI_CUSTOM_MODEL);
                    SendMessage(hMdl, CB_RESETCONTENT, 0, 0);
                    SetWindowText(hMdl, "");
                    relayout(hwnd, d);
                    InvalidateRect(d->hPage, NULL, TRUE);
                }
                voice_assistant_changed(d);
                voice_enable_sync(d);
            }
            break;

        case IDC_AI_ENABLE:
            if (d && HIWORD(wParam) == BN_CLICKED) {
                ai_enable_sync(d);
                voice_enable_sync(d);
            }
            break;

        case IDC_AI_CUSTOM_URL:
            if (HIWORD(wParam) == EN_CHANGE && d) {
                ai_url_warn_update(d);
                voice_assistant_changed(d);
                voice_enable_sync(d);
            }
            break;

        case IDC_VOICE_ENABLE:
        case IDC_VOICE_ADVANCED:
            if (d && HIWORD(wParam) == BN_CLICKED) {
                if (LOWORD(wParam) == IDC_VOICE_ADVANCED) d->voice_adv_by_page = 0;   /* the user's now */
                voice_enable_sync(d);
            }
            break;

        case IDC_VOICE_DIFFERENT:
            if (d && HIWORD(wParam) == BN_CLICKED) {
                d->voice_tick_touched = 1;
                if (voice_checked(d, IDC_VOICE_DIFFERENT) && !voice_reader_chosen(d)[0])
                    voice_reader_select(d, VOICE_READER_WINDOWS);
                voice_enable_sync(d);
            }
            break;

        case IDC_VOICE_PTT_MODE:
        case IDC_VOICE_MODE:
            if (d && HIWORD(wParam) == CBN_SELCHANGE) voice_enable_sync(d);
            break;

        case IDC_VOICE_WIN_VOICE:
            if (d && HIWORD(wParam) == CBN_SELCHANGE) {
                d->voice_win_touched = 1;   /* a choice replaces "not installed" */
                voice_enable_sync(d);
            }
            break;

        case IDC_VOICE_PLAY_SAMPLE:
        case IDC_VOICE_PLAY_AI_VOICE:
            if (d && HIWORD(wParam) == BN_CLICKED)
                voice_play_sample(d, LOWORD(wParam) == IDC_VOICE_PLAY_AI_VOICE);
            break;

        case IDC_VOICE_STT_CHECK:
            if (d && HIWORD(wParam) == BN_CLICKED) {
                /* One key for both: check the reading half too. */
                Settings *c = voice_page_copy(d);
                const int shared = c && voice_reader_shared(d, c) && voice_list_reader_can(d);
                voice_page_free(c);
                voice_list_start(d, 1);
                if (shared) voice_list_start(d, 0);
            }
            break;

        case IDC_VOICE_TTS_CHECK:
            if (d && HIWORD(wParam) == BN_CLICKED) voice_list_start(d, 0);
            break;

        case IDC_VOICE_AI_VOICE:
            /* The combo writes the picked text into its edit after this notification, so the
             * id-only value is put there from a post. */
            if (d && HIWORD(wParam) == CBN_SELCHANGE) PostMessage(hwnd, WM_VOICE_LIST_PICK, 0, 0);
            break;

        case IDC_AI_KEY_EDIT:
            /* A changed key cancels a check in flight and clears its line. */
            if (d && HIWORD(wParam) == EN_CHANGE) voice_enable_sync(d);
            break;

        case IDC_VOICE_KEY:
            if (d && HIWORD(wParam) == EN_CHANGE && !d->voice_key_setting) {
                char key[CFG_STR_MAX];
                key[0] = '\0';
                GetDlgItemText(d->hPage, IDC_VOICE_KEY, key, (int)sizeof(key));
                d->voice_key_touched = voice_page_key_touched(
                    key, d->voice_showed_key, d->cfg->settings.stt_api_key_enc_preserved[0] != 0);
                secure_zero(key, sizeof(key));
                voice_follow_edit(d);
                voice_enable_sync(d);
            }
            break;

        case IDC_VOICE_DEVICE:
            if (d && HIWORD(wParam) == CBN_SELCHANGE) {
                d->voice_dev_touched = 1;
                voice_test_apply(d, VT_EV_DEVICE_CHANGED);   /* a running Test follows the new microphone */
            }
            break;

        case IDC_VOICE_LANG:
            if (d && HIWORD(wParam) == CBN_SELCHANGE) {
                voice_lang_sync(d, 1);
                if (voice_lang_is_other(d))
                    SetFocus(GetDlgItem(d->hPage, IDC_VOICE_LANG_OTHER));
            }
            break;

        case IDC_VOICE_LANG_OTHER:
            if (d && HIWORD(wParam) == EN_CHANGE) voice_lang_sync(d, 1);
            break;

        case IDC_VOICE_PTT_KEY:
            if (d && HIWORD(wParam) == CBN_SELCHANGE) {
                voice_key_sync(d, 1);
                if (voice_key_is_other(d))
                    SetFocus(GetDlgItem(d->hPage, IDC_VOICE_PTT_KEY_OTHER));
            }
            break;

        case IDC_VOICE_PTT_KEY_OTHER:
            if (d && HIWORD(wParam) == EN_CHANGE) voice_key_sync(d, 1);
            break;

        case IDC_VOICE_TEST:
            if (d && HIWORD(wParam) == BN_CLICKED) voice_test_apply(d, VT_EV_PRESS);
            break;

        case IDC_VOICE_GAIN:
            if (d && HIWORD(wParam) == NSS_CHANGED) voice_gain_changed(d);
            break;

        case IDC_VOICE_SPEED:
            if (d && HIWORD(wParam) == NSS_CHANGED) {
                WCHAR wtxt[16];
                voice_speed_text(voice_speed_now(d), wtxt, 16);
                SetDlgItemTextW(d->hPage, IDC_VOICE_SPEED_VALUE, wtxt);
            }
            break;

        case IDC_VOICE_PROVIDER:
            if (d && HIWORD(wParam) == CBN_SELCHANGE) {
                voice_play_note(d, "");
                voice_provider_chosen(d);
                voice_enable_sync(d);
            }
            break;

        case IDC_VOICE_URL:
            if (d && HIWORD(wParam) == EN_CHANGE && d->hVoiceTalk) {
                if (!d->voice_url_setting) voice_follow_edit(d);
                voice_enable_sync(d);
            }
            break;

        case IDC_VOICE_TTS_PROVIDER:
            if (d && HIWORD(wParam) == CBN_SELCHANGE) {
                d->voice_tick_touched = 1;
                voice_play_note(d, "");
                voice_advanced_sync(d, strcmp(voice_reader_chosen(d), "custom") == 0);
                voice_enable_sync(d);
            }
            break;

        case IDC_VOICE_TTS_URL:
        case IDC_VOICE_TTS_BASE:
            if (d && HIWORD(wParam) == EN_CHANGE && !d->voice_base_seeding)
                voice_enable_sync(d);
            break;

        case IDC_VOICE_TTS_KEY:
            if (d && HIWORD(wParam) == EN_CHANGE && !d->voice_tts_key_setting) {
                /* Only a key the user typed is rebound at Save. */
                voice_tts_key_typed(d);
                voice_enable_sync(d);   /* a changed key cancels a check in flight */
            }
            break;

        case IDC_AI_REFRESH:
            /* Fetch available models from the provider's API */
            if (d) {
                /* Get current provider */
                int psel = (int)SendDlgItemMessage(d->hPage, IDC_AI_PROVIDER_COMBO,
                                                   CB_GETCURSEL, 0, 0);
                const char *prov = (psel >= 0 && psel < NUM_AI_PROVIDERS)
                                   ? k_ai_providers[psel] : "";
                const char *models_url = ai_provider_models_url(prov);

                /* For custom provider, derive models URL from base URL */
                char custom_models_url[512] = {0};
                if (!models_url) {
                    char base[256];
                    GetDlgItemText(d->hPage, IDC_AI_CUSTOM_URL, base, (int)sizeof(base));
                    if (base[0]) {
                        /* Strip /chat/completions or similar, append /models;
                         * a failure leaves custom_models_url empty. */
                        (void)ai_models_url_from_base(base, custom_models_url,
                                                      sizeof(custom_models_url));
                        models_url = custom_models_url;
                    }
                }

                if (!models_url || !models_url[0]) {
                    (void)notice_dlg_msg(hwnd, NOTICE_MSG_MODELS_NO_URL,
                                         NULL, d->theme);
                    break;
                }

                /* Get API key */
                char api_key[256];
                GetDlgItemText(d->hPage, IDC_AI_KEY_EDIT, api_key, (int)sizeof(api_key));
                if (!api_key[0]) {
                    (void)notice_dlg_msg(hwnd, NOTICE_MSG_MODELS_NO_KEY,
                                         NULL, d->theme);
                    break;
                }

                /* Launch background thread */
                FetchModelsCtx *ctx = d->models ? NULL
                                      : calloc(1, sizeof(FetchModelsCtx));
                if (ctx) {
                    worker_life_init(&ctx->life);   /* the window's and the thread's */
                    ai_nc_init(&ctx->nc);
                    ctx->hwnd = hwnd;
                    snprintf(ctx->url, sizeof(ctx->url), "%s", models_url);

                    /* Build provider-appropriate auth headers:
                     * Anthropic uses x-api-key + anthropic-version,
                     * all others use Authorization: Bearer */
                    if (_stricmp(prov, "anthropic") == 0) {
                        snprintf(ctx->headers[0], sizeof(ctx->headers[0]),
                                 "x-api-key: %s", api_key);
                        snprintf(ctx->headers[1], sizeof(ctx->headers[1]),
                                 "anthropic-version: 2023-06-01");
                    } else {
                        snprintf(ctx->headers[0], sizeof(ctx->headers[0]),
                                 "Authorization: Bearer %s", api_key);
                    }

                    HANDLE ht = CreateThread(NULL, 0, fetch_models_thread,
                                             ctx, 0, NULL);
                    if (ht) {
                        /* Kept, not closed: closing Settings fires ctx->nc
                         * and joins it. */
                        d->models = ctx;
                        thread_join_add(&d->models_thread, ht);
                        /* Disable button while fetching */
                        EnableWindow(GetDlgItem(d->hPage, IDC_AI_REFRESH), FALSE);
                    } else {
                        secure_zero(ctx->headers, sizeof(ctx->headers));
                        free(ctx);
                    }
                }
                secure_zero(api_key, sizeof(api_key));
            }
            break;

        case IDC_DBG_ENABLE:
            /* Show or hide every row below the tickbox. */
            if (d && HIWORD(wParam) == BN_CLICKED) {
                debug_apply_visibility(d);
                relayout(hwnd, d);
                InvalidateRect(d->hPage, NULL, TRUE);
            }
            break;

        case IDC_DBG_RECORDER:
            if (d)
                EnableWindow(GetDlgItem(d->hPage, IDC_DBG_RECORDER_LEVEL),
                             IsDlgButtonChecked(d->hPage, IDC_DBG_RECORDER)
                                 == BST_CHECKED ? TRUE : FALSE);
            break;

        case IDC_DBG_BROWSE:
            if (d && HIWORD(wParam) == BN_CLICKED) debug_browse_folder(hwnd, d);
            break;

        case IDC_DBG_OPEN:
            if (d && HIWORD(wParam) == BN_CLICKED) debug_open_folder(hwnd, d);
            break;

        case IDC_AUTOCONNECT_CHECK:
            if (d) {
                EnableWindow(GetDlgItem(d->hPage, IDC_AUTOCONNECT_COMBO),
                             IsDlgButtonChecked(d->hPage, IDC_AUTOCONNECT_CHECK)
                                 == BST_CHECKED ? TRUE : FALSE);
                autoconnect_warn_update(d);
            }
            break;

        case IDOK:
            (void)settings_save(hwnd);
            break;

        case IDCANCEL:   /* the Close button and Escape */
            settings_close_request(hwnd);
            break;
        }
        return 0;

    case WM_DESTROY:
        if (d) {
            /* A Refresh Models request still out: close its handle so the
             * blocked GET returns now, give the thread a moment to finish,
             * then drop the window's reference (the thread frees the rest,
             * wiping the key, if it is still running). Its result message,
             * if already posted, dies with this window. */
            if (d->models) {
                ai_nc_fire(&d->models->nc);
                (void)thread_join_wait(&d->models_thread, 1000);
                models_ctx_release(d->models);
                d->models = NULL;
            }
            thread_join_detach_all(&d->models_thread);   /* whatever is left, finished or not */
            voice_list_close(d);   /* fire both fetches, join, release */
            voice_samples_stop();  /* every way out of the window comes here */
            KillTimer(hwnd, IDT_SYSNOTES_SCROLL);
            if (g_voice_dlg == d) {
                voice_test_apply(d, VT_EV_CLOSE);
                if (d->voice_testing) { voice_audio_capture_end(0); d->voice_testing = 0; }
                if (d->voice_dev_listed) voice_audio_watch_devices(0);
                g_voice_dlg = NULL;
            }
            if (d->hTip) DestroyWindow(d->hTip);
            if (d->hNav) RemoveWindowSubclass(d->hNav, nav_list_proc, 1);   /* its dwRef is d */
            /* d->hDlgFont comes from the ns_font cache. */
            if (d->hBrBgPrimary)   DeleteObject(d->hBrBgPrimary);
            if (d->hBrBgSecondary) DeleteObject(d->hBrBgSecondary);
            KillTimer(hwnd, IDT_SAVED);
            voice_page_free(d->base);
            secure_zero(d->voice_tts_key_typed, sizeof(d->voice_tts_key_typed));
            free(d);
            SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)NULL);
        }
        return 0;

    case WM_ACTIVATE:
        /* Mask a held-open API key when the window loses focus; the edit
         * is a descendant of the page window. Falls through to
         * DefWindowProc below. */
        if (LOWORD(wParam) == WA_INACTIVE)
            pw_reveal_mask_all(hwnd);
        break;

    case WM_CLOSE:
        settings_close_request(hwnd);
        return 0;
    }

    return DefWindowProc(hwnd, umsg, wParam, lParam);
}

/* ---- Public API --------------------------------------------------------- */

/* The one open Settings dialog, or NULL. A second request while it is open
 * brings it to the front instead of creating another. */
static HWND s_open = NULL;

int settings_font_installed(const char *face)
{
    return face && face[0] && font_is_installed(face);
}

int settings_dlg_is_open(void)
{
    return (s_open && IsWindow(s_open)) ? 1 : 0;
}

/* Returns 1 when it ran a dialog (opened and closed), 0 when it ran none:
 * one is already open, cfg is NULL, or the window could not be created. */
static int settings_dlg_run(HWND parent, Config *cfg, const char *config_path,
                            int initial_page, int demo)
{
    if (s_open && IsWindow(s_open)) {
        SetForegroundWindow(s_open);
        return 0;
    }
    if (!cfg) return 0;

    /* Allocate dialog state — freed in WM_DESTROY */
    SettingsDlgData *d = (SettingsDlgData *)calloc(1u, sizeof(SettingsDlgData));
    if (!d) return 0;
    d->cfg = cfg;
    d->config_path = config_path;
    d->initial_page = initial_page;
    d->demo = demo;

    WNDCLASSEX wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize        = sizeof(WNDCLASSEX);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = SettingsWndProc;
    wc.hInstance     = GetModuleHandle(NULL);
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = SETTINGS_CLASS;
    RegisterClassEx(&wc);

    WNDCLASSEX wcPage;
    memset(&wcPage, 0, sizeof(wcPage));
    wcPage.cbSize        = sizeof(WNDCLASSEX);
    wcPage.style         = CS_HREDRAW | CS_VREDRAW;
    wcPage.lpfnWndProc   = SettingsPageProc;
    wcPage.hInstance     = GetModuleHandle(NULL);
    wcPage.hCursor       = LoadCursor(NULL, IDC_ARROW);
    wcPage.hbrBackground = NULL;
    wcPage.lpszClassName = PAGE_CLASS;
    RegisterClassEx(&wcPage);

    /* The window is created hidden at the owner monitor's work-area top-left
     * at a provisional size, so it lands on that monitor and WM_CREATE reads
     * that monitor's DPI. Once the pages are built it is sized and placed by
     * settings_initial_placement() and only then shown. */
    int pdpi = get_window_dpi(parent);
    int client_w = ns_scale(760, pdpi);
    int client_h = ns_scale(560, pdpi);
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME |
                  WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_CLIPCHILDREN;
    RECT wr = {0, 0, client_w, client_h};
    AdjustWindowRect(&wr, style, FALSE);

    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    HMONITOR mon = MonitorFromWindow(parent, MONITOR_DEFAULTTONEAREST);
    if (!mon || !GetMonitorInfo(mon, &mi)) {
        mi.rcWork.left = 0;
        mi.rcWork.top = 0;
        mi.rcWork.right = GetSystemMetrics(SM_CXSCREEN);
        mi.rcWork.bottom = GetSystemMetrics(SM_CYSCREEN);
    }

    HWND hwnd = CreateWindowEx(
        0, SETTINGS_CLASS, "Settings",
        style,
        mi.rcWork.left, mi.rcWork.top,
        wr.right - wr.left, wr.bottom - wr.top,
        parent, NULL, GetModuleHandle(NULL), d);

    if (hwnd) {
        s_open = hwnd;
        EnableWindow(parent, FALSE);

        /* The window opens at the approved mockup's size, capped by the work
         * area (settings_initial_placement). Read everything from d now:
         * WM_DESTROY frees it. */
        SettingsMetrics pm;
        settings_metrics_init(&pm, d->dpi);
        /* AdjustWindowRect gives the frame at the system DPI, but the
         * client is laid out at d->dpi (the owner monitor's). The window
         * exists, hidden, on that monitor: measure its real frame, and keep
         * the AdjustWindowRect size only if a call fails. */
        int ncw = (int)(wr.right - wr.left) - client_w;
        int nch = (int)(wr.bottom - wr.top) - client_h;
        RECT fw, fc;
        if (GetWindowRect(hwnd, &fw) && GetClientRect(hwnd, &fc)) {
            ncw = (int)((fw.right - fw.left) - (fc.right - fc.left));
            nch = (int)((fw.bottom - fw.top) - (fc.bottom - fc.top));
        }
        int cw = 0, ch = 0, wx = 0, wy = 0;
        settings_initial_placement(&pm,
                                   (int)mi.rcWork.left, (int)mi.rcWork.top,
                                   (int)(mi.rcWork.right - mi.rcWork.left),
                                   (int)(mi.rcWork.bottom - mi.rcWork.top),
                                   ncw, nch, &cw, &ch, &wx, &wy);
        SetWindowPos(hwnd, NULL, wx, wy, cw + ncw, ch + nch,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        ns_show_painted(hwnd);

        MSG msg;
        while (IsWindow(hwnd) && GetMessage(&msg, NULL, 0, 0)) {
            if (settings_key_pretranslate(hwnd, &msg)) continue;
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        s_open = NULL;
        EnableWindow(parent, TRUE);
        SetFocus(parent);
        return 1;
    }
    free(d);
    return 0;
}

int settings_dlg_show(HWND parent, Config *cfg, const char *config_path,
                      int initial_page)
{
    return settings_dlg_run(parent, cfg, config_path, initial_page, 0);
}

void settings_dlg_show_demo_debug(HWND parent, Config *cfg)
{
    (void)settings_dlg_run(parent, cfg, "", SETTINGS_PAGE_DEBUG, 1);
}

void settings_dlg_show_demo_page(HWND parent, Config *cfg, int page)
{
    (void)settings_dlg_run(parent, cfg, "", page, 2);
}

#endif

