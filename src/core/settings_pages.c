#include "settings_pages.h"
#include <stddef.h>
#include <string.h>

/* ---- The row tables -------------------------------------------------------
 * One per page, in the order the rows are drawn. Widths are 96-dpi pixels.
 * A setting that has a short help (settings_help_short) has a HINT row right
 * under it; one that has none does not (tests/test_settings_pages.c checks
 * both ways). A HINT is shown with its owner, so it carries no condition.
 *
 * A control's total width (ctrl_w) covers the main control and the companions
 * beside it (extra_w, extra2_w). 0 stretches to the control column. */

#define NOSPEC            { 0, 0, 0, 0, 0 }
#define W_COMBO           220    /* a drop-down list of short choices (the mockup's width) */
#define W_NUM             100    /* a number box */
#define W_WITH_BTN        300    /* a box with its button beside it */
#define W_BTN             70     /* Check, Play, Test */

#define TITLE(p)          { SRID_TITLE_BASE + (p), SROW_TITLE, 1, NOSPEC, 0, SH_NONE, 0, 0, NULL }
#define SECT(id, txt)     { (id), SROW_SECTION, 1, NOSPEC, 0, SH_NONE, 0, 0, (txt) }
#define SECT_IF(id, txt, need) \
                          { (id), SROW_SECTION, 1, NOSPEC, 0, SH_NONE, (need), 0, (txt) }
/* FIELD(help, ctrl_w, extra_w, extra2_w, lines, flags, need, hide) */
#define FIELD(h, cw, ew, e2, ln, fl, nd, hd) \
                          { (h), SROW_FIELD, (ln), { (cw), (ew), (e2), 0, 0 }, (fl), (h), (nd), (hd), NULL }
/* A FIELD with no setting behind it (the level meter): id, no help id. */
#define FIELD_NH(id, ln)  { (id), SROW_FIELD, (ln), NOSPEC, 0, SH_NONE, 0, 0, NULL }
#define CHECK(h, cw, ew, nd, hd) \
                          { (h), SROW_CHECK, 1, { (cw), (ew), 0, 0, 0 }, 0, (h), (nd), (hd), NULL }
#define HINT(h)           { SRID_HINT_BASE + (h), SROW_HINT, 0, NOSPEC, 0, (h), 0, 0, NULL }
#define NOTE(id, ln, fl, nd, hd) \
                          { (id), SROW_NOTE, (ln), NOSPEC, (fl), SH_NONE, (nd), (hd), NULL }
#define WIDE(id, ln)      { (id), SROW_WIDE, (ln), NOSPEC, 0, SH_NONE, 0, 0, NULL }
#define WIDE_DIM(id, ln)  { (id), SROW_WIDE, (ln), NOSPEC, SROW_F_DIM, SH_NONE, 0, 0, NULL }

static const SettingsRowDef k_appearance[] = {
    TITLE(SETTINGS_PAGE_APPEARANCE),
    SECT(SRID_SECT_COLOURS, "Colours"),
    FIELD(SH_COLOUR_SCHEME, W_COMBO, 0, 0, 1, 0, 0, 0), HINT(SH_COLOUR_SCHEME),
    SECT(SRID_SECT_FONTS, "Fonts"),
    FIELD(SH_TERMINAL_FONT, W_COMBO, 0, 0, 1, 0, 0, 0), HINT(SH_TERMINAL_FONT),
    FIELD(SH_FONT_SIZE, 80, 0, 0, 1, 0, 0, 0),          HINT(SH_FONT_SIZE),
    FIELD(SH_AI_FONT, W_COMBO, 0, 0, 1, 0, 0, 0),       HINT(SH_AI_FONT),
};

static const SettingsRowDef k_terminal[] = {
    TITLE(SETTINGS_PAGE_TERMINAL),
    SECT(SRID_SECT_SCROLLBACK, "Scrollback"),
    FIELD(SH_SCROLLBACK, W_NUM, 0, 0, 1, 0, 0, 0),      HINT(SH_SCROLLBACK),
    CHECK(SH_CLEAR_SCROLLBACK, 0, 0, 0, 0),             HINT(SH_CLEAR_SCROLLBACK),
    SECT(SRID_SECT_PASTE, "Paste"),
    FIELD(SH_PASTE_DELAY, W_NUM, 0, 0, 1, 0, 0, 0),     HINT(SH_PASTE_DELAY),
    CHECK(SH_PASTE_CONFIRM, 0, 0, 0, 0),                HINT(SH_PASTE_CONFIRM),
    SECT(SRID_SECT_MOUSE, "Mouse"),
    FIELD(SH_ALT_WHEEL, W_COMBO, 0, 0, 1, 0, 0, 0),
    FIELD(SH_RCLICK_PASTE, W_COMBO, 0, 0, 1, 0, 0, 0),  HINT(SH_RCLICK_PASTE),
};

static const SettingsRowDef k_logging[] = {
    TITLE(SETTINGS_PAGE_LOGGING),
    SECT(SRID_SECT_LOGS, "Session logs"),
    FIELD(SH_LOG_DIR, 0, 0, 0, 1, 0, 0, 0),             HINT(SH_LOG_DIR),
    FIELD(SH_LOG_FORMAT, 0, 0, 0, 1, 0, 0, 0),          HINT(SH_LOG_FORMAT),
};

static const SettingsRowDef k_ssh[] = {
    TITLE(SETTINGS_PAGE_SSH),
    SECT(SRID_SECT_IDLE, "Idle timeout"),
    FIELD(SH_SSH_IDLE, W_NUM, 0, 0, 1, 0, 0, 0),        HINT(SH_SSH_IDLE),
};

static const SettingsRowDef k_startup[] = {
    TITLE(SETTINGS_PAGE_STARTUP),
    SECT(SRID_SECT_SESSIONS, "Session manager"),
    CHECK(SH_SESSION_MGR_STARTUP, 0, 0, 0, 0),          HINT(SH_SESSION_MGR_STARTUP),
    SECT(SRID_SECT_AUTOCONNECT, "Auto-connect"),
    CHECK(SH_AUTOCONNECT, 0, 0, 0, 0),
    NOTE(SRID_N_AUTOCONNECT_WARN, 3, SROW_F_WARN, SPC_AUTO_TICKED, 0),
    FIELD(SH_AUTOCONNECT_SESSION, 0, 0, 0, 1, 0, 0, 0),
};

static const SettingsRowDef k_provider[] = {
    TITLE(SETTINGS_PAGE_AI_PROVIDER),
    SECT(SRID_SECT_ASSISTANT, "Assistant"),
    CHECK(SH_AI_ENABLE, 0, 0, 0, 0),                    HINT(SH_AI_ENABLE),
    SECT(SRID_SECT_PROVIDER, "Service"),
    FIELD(SH_AI_PROVIDER, W_COMBO, 0, 0, 1, 0, 0, 0),   HINT(SH_AI_PROVIDER),
    FIELD(SH_AI_KEY, 0, 0, 0, 1, 0, 0, 0),              HINT(SH_AI_KEY),
    FIELD(SH_AI_MODEL, 0, 26, 0, 1, 0, 0, 0),           HINT(SH_AI_MODEL),
    FIELD(SH_AI_BASE_URL, 0, 0, 0, 1, 0, SPC_AI_CUSTOM, 0), HINT(SH_AI_BASE_URL),
    NOTE(SRID_N_AI_URL_WARN, 3, SROW_F_WARN, SPC_AI_CLEAR, 0),
    SECT(SRID_SECT_COMMANDS, "Commands"),
    FIELD(SH_AI_RUNCMD_MODE, W_COMBO, 0, 0, 1, 0, 0, 0),
};

static const SettingsRowDef k_behaviour[] = {
    TITLE(SETTINGS_PAGE_AI_BEHAVIOUR),
    SECT(SRID_SECT_CONTEXT, "Context"),
    FIELD(SH_AI_CONTEXT_LINES, W_NUM, 0, 0, 1, 0, 0, 0), HINT(SH_AI_CONTEXT_LINES),
    FIELD(SH_AI_SYSTEM_NOTES, 0, 0, 0, 3, SROW_F_STRETCH, 0, 0), HINT(SH_AI_SYSTEM_NOTES),
    SECT(SRID_SECT_DISPLAY, "Display"),
    FIELD(SH_AI_THINKING_MODE, W_COMBO, 0, 0, 1, 0, 0, 0),
    FIELD(SH_AI_SAVE_REASONING, W_COMBO, 0, 0, 1, 0, 0, 0),
    CHECK(SH_AI_MARKDOWN, 0, 0, 0, 0),                  HINT(SH_AI_MARKDOWN),
    SECT(SRID_SECT_PERMISSIONS, "Permissions"),
    FIELD(SH_AI_POLICY_ALLOWED, W_COMBO, 0, 0, 1, 0, 0, 0), HINT(SH_AI_POLICY_ALLOWED),
    CHECK(SH_AI_POLICY_AUTO, 0, 0, 0, 0),               HINT(SH_AI_POLICY_AUTO),
    CHECK(SH_AI_FULLSCREEN_TYPING, 0, 0, 0, 0),         HINT(SH_AI_FULLSCREEN_TYPING),
    CHECK(SH_AI_SETTINGS_TOOL, 0, 0, 0, 0),             HINT(SH_AI_SETTINGS_TOOL),
    SECT(SRID_SECT_LIMITS, "Limits"),
    FIELD(SH_AI_TOOL_TIMEOUT, W_NUM, 0, 0, 1, 0, 0, 0), HINT(SH_AI_TOOL_TIMEOUT),
    FIELD(SH_AI_TOOL_ROUNDS, W_NUM, 0, 0, 1, 0, 0, 0),  HINT(SH_AI_TOOL_ROUNDS),
};

/* The rows come and go by voice_page_rows (settings_voice_conds). */
static const SettingsRowDef k_voice[] = {
    TITLE(SETTINGS_PAGE_VOICE),
    SECT(SRID_SECT_SERVICE, "Service"),
    CHECK(SH_VOICE_ENABLE, 0, 0, 0, 0),                 HINT(SH_VOICE_ENABLE),
    NOTE(SRID_N_VOICE_BLOCK, 2, 0, SPC_V_BLOCK, 0),
    FIELD(SH_VOICE_STT_PROVIDER, W_COMBO, 0, 0, 1, 0, 0, 0),
    NOTE(SRID_N_VOICE_HEARS, 1, 0, 0, 0),
    FIELD(SH_VOICE_STT_URL, 0, 0, 0, 1, 0, SPC_V_URL, 0), HINT(SH_VOICE_STT_URL),
    NOTE(SRID_N_VOICE_URL_WARN, 3, SROW_F_WARN, SPC_V_URL_WARN, 0),
    FIELD(SH_VOICE_STT_KEY, W_WITH_BTN, W_BTN, 0, 1, SROW_F_BUTTON, 0, 0),
    NOTE(SRID_N_VOICE_GOES, 2, 0, 0, 0),
    NOTE(SRID_N_VOICE_KEY_MISSING, 1, SROW_F_WARN, SPC_V_KEY_MISSING, 0),
    NOTE(SRID_N_VOICE_STT_STATUS, 3, 0, SPC_V_CHECK_STATUS, 0),
    NOTE(SRID_N_VOICE_SHARED_STATUS, 3, 0, SPC_V_SHARED_STATUS, 0),
    CHECK(SH_VOICE_DIFFERENT, 0, 0, 0, 0),
    FIELD(SH_VOICE_TTS_PROVIDER, W_COMBO, 0, 0, 1, 0, SPC_V_DIFFERENT, 0),
    FIELD(SH_VOICE_TTS_URL, 0, 0, 0, 1, 0, SPC_V_READER_URL, 0), HINT(SH_VOICE_TTS_URL),
    NOTE(SRID_N_VOICE_TTS_WARN, 3, SROW_F_WARN, SPC_V_READER_URL | SPC_V_READER_WARN, 0),
    FIELD(SH_VOICE_TTS_KEY, W_WITH_BTN, W_BTN, 0, 1, SROW_F_BUTTON, SPC_V_READER_KEY, 0),
    NOTE(SRID_N_VOICE_AIS_STATUS, 3, 0, SPC_V_READ_STATUS, 0),
    NOTE(SRID_N_VOICE_READS_GO, 2, 0, SPC_V_READER_KEY, 0),
    NOTE(SRID_N_VOICE_GOES_WARN, 3, SROW_F_WARN, SPC_V_READER_KEY | SPC_V_READER_WARN,
         SPC_V_READ_BASE | SPC_V_READER_URL),
    FIELD(SH_VOICE_WIN_VOICE, W_WITH_BTN, W_BTN, 0, 1, SROW_F_BUTTON, SPC_V_WINDOWS_VOICE, 0),
    FIELD(SH_VOICE_AI_VOICE, W_WITH_BTN, W_BTN, 0, 1, SROW_F_BUTTON, 0, SPC_V_WINDOWS_VOICE),
    FIELD(SH_VOICE_SPEED, 0, 60, 0, 1, 0, 0, 0),
    NOTE(SRID_N_VOICE_PLAY, 2, 0, SPC_V_PLAY_NOTE, 0),
    NOTE(SRID_N_VOICE_WINDOWS_READS, 2, 0, SPC_V_WINDOWS_READS, 0),
    NOTE(SRID_N_VOICE_WIN_MISSING, 2, 0, SPC_V_WIN_MISSING, 0),
    NOTE(SRID_N_VOICE_NO_UK, 4, SROW_F_WARN, SPC_V_NO_UK, 0),

    SECT(SRID_SECT_TALKING, "Talking"),
    FIELD(SH_VOICE_MODE, W_WITH_BTN, 0, 0, 1, 0, 0, 0),
    FIELD(SH_VOICE_PTT_KEY, 340, 170, 0, 1, 0, 0, 0),
    NOTE(SRID_N_VOICE_TALK, 1, 0, 0, 0),
    NOTE(SRID_N_VOICE_KEY_OTHER, 2, 0, SPC_V_KEY_OTHER, 0),
    FIELD(SH_VOICE_DEVICE, W_WITH_BTN, W_BTN, 0, 1, SROW_F_BUTTON, 0, 0),
    FIELD_NH(SRID_VOICE_METER, 1),
    NOTE(SRID_N_VOICE_TEST, 2, 0, SPC_V_TEST_NOTE, 0),
    NOTE(SRID_N_VOICE_AEC, 2, 0, SPC_V_NO_AEC, 0),
    CHECK(SH_VOICE_ADVANCED, 0, 0, 0, 0),

    SECT_IF(SRID_SECT_ADVANCED, "Advanced", SPC_V_ADVANCED),
    FIELD(SH_VOICE_LANGUAGE, 340, 170, 0, 1, 0, SPC_V_ADVANCED, 0),
    NOTE(SRID_N_VOICE_LANG_OTHER, 2, 0, SPC_V_ADVANCED | SPC_V_LANG_OTHER, 0),
    FIELD(SH_VOICE_PTT_MODE, W_COMBO, 0, 0, 1, 0, SPC_V_KEY_MODE, 0),
    FIELD(SH_VOICE_MIC_DELAY, 70, 0, 0, 1, 0, SPC_V_MIC_DELAY, 0), HINT(SH_VOICE_MIC_DELAY),
    FIELD(SH_VOICE_MIC_GAIN, 0, 60, 0, 1, 0, SPC_V_ADVANCED, 0), HINT(SH_VOICE_MIC_GAIN),
    FIELD(SH_VOICE_STT_MODEL, 0, 0, 0, 1, 0, SPC_V_ADVANCED, 0),
    FIELD(SH_VOICE_STT_LIVE_MODEL, 0, 0, 0, 1, 0, SPC_V_LIVE, 0),
    FIELD(SH_VOICE_AI_MODEL, 0, 0, 0, 1, 0, SPC_V_READ_MODEL, 0),
    FIELD(SH_VOICE_TTS_BASE, 0, 0, 0, 1, 0, SPC_V_READ_BASE, 0), HINT(SH_VOICE_TTS_BASE),
    NOTE(SRID_N_VOICE_BASE_WARN, 3, SROW_F_WARN, SPC_V_READ_BASE | SPC_V_READER_WARN, 0),
    FIELD(SH_VOICE_AI_STYLE, 0, 0, 0, 3, 0, SPC_V_STYLE, 0),
    FIELD(SH_VOICE_PAUSE, 140, 70, 0, 1, 0, SPC_V_CONV, 0),
    CHECK(SH_VOICE_MUTE_SPEAKING, 0, 0, SPC_V_CONV, 0),
    NOTE(SRID_N_VOICE_DUCK, 3, 0, SPC_V_CONV, 0),
};

static const SettingsRowDef k_web[] = {
    TITLE(SETTINGS_PAGE_AI_WEB),
    SECT(SRID_SECT_FETCH, "Fetching"),
    CHECK(SH_AI_WEB_FETCH, 0, 0, 0, 0),                 HINT(SH_AI_WEB_FETCH),
    SECT(SRID_SECT_SEARCH, "Searching"),
    FIELD(SH_AI_SEARCH, W_COMBO, 0, 0, 1, 0, 0, 0),     HINT(SH_AI_SEARCH),
    FIELD(SH_AI_SEARCH_URL, 0, 0, 0, 1, 0, SPC_SEARCH_CUSTOM, 0), HINT(SH_AI_SEARCH_URL),
    FIELD(SH_AI_MAX_RESULTS, 70, 0, 0, 1, 0, 0, 0),     HINT(SH_AI_MAX_RESULTS),
};

static const SettingsRowDef k_debug[] = {
    TITLE(SETTINGS_PAGE_DEBUG),
    SECT(SRID_SECT_DEBUG, "Debug log"),
    CHECK(SH_DBG_ENABLE, 0, 0, 0, 0),                   HINT(SH_DBG_ENABLE),
    SECT_IF(SRID_SECT_LEVELS, "Detail levels", SPC_DBG_ON),
    FIELD(SH_DBG_LEVEL_RENDER, 160, 0, 0, 1, 0, SPC_DBG_ON, 0), HINT(SH_DBG_LEVEL_RENDER),
    FIELD(SH_DBG_LEVEL_TERM, 160, 0, 0, 1, 0, SPC_DBG_ON, 0),   HINT(SH_DBG_LEVEL_TERM),
    FIELD(SH_DBG_LEVEL_AI, 160, 0, 0, 1, 0, SPC_DBG_ON, 0),     HINT(SH_DBG_LEVEL_AI),
    FIELD(SH_DBG_LEVEL_SSH, 160, 0, 0, 1, 0, SPC_DBG_ON, 0),    HINT(SH_DBG_LEVEL_SSH),
    FIELD(SH_DBG_LEVEL_SHELL, 160, 0, 0, 1, 0, SPC_DBG_ON, 0),  HINT(SH_DBG_LEVEL_SHELL),
    FIELD(SH_DBG_LEVEL_GENERAL, 160, 0, 0, 1, 0, SPC_DBG_ON, 0), HINT(SH_DBG_LEVEL_GENERAL),
    SECT_IF(SRID_SECT_MARKS, "Issue marks", SPC_DBG_ON),
    FIELD(SH_DBG_RECORDER, 370, 100, 0, 1, 0, SPC_DBG_ON, 0), HINT(SH_DBG_RECORDER),
    CHECK(SH_DBG_SCREENSHOT, 0, 0, SPC_DBG_ON, 0),      HINT(SH_DBG_SCREENSHOT),
    CHECK(SH_DBG_CONTENT, 0, 0, SPC_DBG_ON, 0),
    NOTE(SRID_N_DBG_CONTENT, 2, SROW_F_WARN, SPC_DBG_ON, 0),
    SECT(SRID_SECT_FILES, "Files"),
    FIELD(SH_DBG_FOLDER, 0, 84, 56, 1, 0, SPC_DBG_ON, 0), HINT(SH_DBG_FOLDER),
    FIELD(SH_DBG_MAX_FILE, 70, 0, 0, 1, 0, SPC_DBG_ON, 0), HINT(SH_DBG_MAX_FILE),
    FIELD(SH_DBG_MAX_TOTAL, 340, 260, 0, 1, 0, SPC_DBG_ON, 0), HINT(SH_DBG_MAX_TOTAL),
    FIELD(SH_DBG_CURRENT, 0, 0, 0, 1, 0, 0, 0),
    NOTE(SRID_N_DBG_FOLDER, 3, 0, SPC_DBG_ON, 0),
};

static const SettingsRowDef k_about[] = {
    TITLE(SETTINGS_PAGE_ABOUT),
    SECT(SRID_SECT_ABOUT, "Nutshell"),
    WIDE(SRID_ABOUT_VERSION, 1),
    WIDE(SRID_ABOUT_COPYRIGHT, 1),
    WIDE_DIM(SRID_ABOUT_BLURB, 1),
};

#define PAGE(arr) { arr, (int)(sizeof(arr) / sizeof((arr)[0])) }

static const struct { const SettingsRowDef *defs; int n; } k_pages[SETTINGS_PAGE_COUNT] = {
    [SETTINGS_PAGE_APPEARANCE]   = PAGE(k_appearance),
    [SETTINGS_PAGE_TERMINAL]     = PAGE(k_terminal),
    [SETTINGS_PAGE_LOGGING]      = PAGE(k_logging),
    [SETTINGS_PAGE_SSH]          = PAGE(k_ssh),
    [SETTINGS_PAGE_STARTUP]      = PAGE(k_startup),
    [SETTINGS_PAGE_AI_PROVIDER]  = PAGE(k_provider),
    [SETTINGS_PAGE_AI_BEHAVIOUR] = PAGE(k_behaviour),
    [SETTINGS_PAGE_VOICE]        = PAGE(k_voice),
    [SETTINGS_PAGE_AI_WEB]       = PAGE(k_web),
    [SETTINGS_PAGE_DEBUG]        = PAGE(k_debug),
    [SETTINGS_PAGE_ABOUT]        = PAGE(k_about),
};

/* ---- Queries ----------------------------------------------------------------- */

const char *settings_page_subtitle(int page_id)
{
    switch (page_id) {
        case SETTINGS_PAGE_APPEARANCE:
        case SETTINGS_PAGE_TERMINAL:
        case SETTINGS_PAGE_LOGGING:      return "General";
        case SETTINGS_PAGE_SSH:
        case SETTINGS_PAGE_STARTUP:      return "Connection";
        case SETTINGS_PAGE_AI_PROVIDER:
        case SETTINGS_PAGE_AI_BEHAVIOUR:
        case SETTINGS_PAGE_VOICE:
        case SETTINGS_PAGE_AI_WEB:       return "AI assistant";
        case SETTINGS_PAGE_DEBUG:
        case SETTINGS_PAGE_ABOUT:        return "Help";
        default:                         return NULL;
    }
}

const SettingsRowDef *settings_page_defs(int page_id, int *n)
{
    if (n) *n = 0;
    if (page_id < 0 || page_id >= SETTINGS_PAGE_COUNT || !k_pages[page_id].defs)
        return NULL;
    if (n) *n = k_pages[page_id].n;
    return k_pages[page_id].defs;
}

const SettingsRowDef *settings_page_find(int page_id, int id)
{
    int n = 0;
    const SettingsRowDef *defs = settings_page_defs(page_id, &n);
    for (int i = 0; i < n; i++)
        if (defs[i].id == id) return &defs[i];
    return NULL;
}

int settings_row_shown(const SettingsRowDef *def, unsigned conds)
{
    if (!def) return 0;
    return (def->need & ~conds) == 0u && (def->hide & conds) == 0u;
}

int settings_hint_lines(int help_id)
{
    return strlen(settings_help_short(help_id)) <= (size_t)SETTINGS_HINT_LINE_CHARS ? 1 : 2;
}

int settings_page_build_with(int page_id, SettingsRowShownFn shown, void *ctx,
                             SettingsPageRow *rows, const SettingsRowDef **defs,
                             int cap)
{
    int n = 0;
    const SettingsRowDef *all = settings_page_defs(page_id, &n);
    if (!all || !shown) return 0;
    int out = 0;
    int owner_shown = 1;
    for (int i = 0; i < n && out < cap; i++) {
        const SettingsRowDef *d = &all[i];
        int show;
        if (d->kind == SROW_HINT) {
            show = owner_shown;
        } else {
            show = shown(d, ctx) ? 1 : 0;
            if (d->kind != SROW_NOTE) owner_shown = show;
        }
        if (!show) continue;
        if (rows) {
            rows[out].kind  = d->kind;
            rows[out].lines = d->kind == SROW_HINT ? settings_hint_lines(d->help) : d->lines;
            rows[out].spec  = d->spec;
            rows[out].flags = d->flags;
        }
        if (defs) defs[out] = d;
        out++;
    }
    return out;
}

static int shown_by_mask(const SettingsRowDef *def, void *ctx)
{
    return settings_row_shown(def, *(const unsigned *)ctx);
}

int settings_page_build(int page_id, unsigned conds,
                        SettingsPageRow *rows, const SettingsRowDef **defs, int cap)
{
    return settings_page_build_with(page_id, shown_by_mask, &conds, rows, defs, cap);
}

int settings_page_stretch_index(const SettingsPageRow *rows, int n)
{
    if (!rows) return -1;
    for (int i = 0; i < n; i++)
        if (rows[i].flags & SROW_F_STRETCH) return i;
    return -1;
}

unsigned settings_page_conds(int page_id)
{
    int n = 0;
    const SettingsRowDef *defs = settings_page_defs(page_id, &n);
    unsigned c = 0;
    for (int i = 0; defs && i < n; i++) c |= defs[i].need | defs[i].hide;
    return c;
}

int settings_pages_ctrl_total(void)
{
    int total = 0;
    for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) {
        int n = 0;
        const SettingsRowDef *defs = settings_page_defs(p, &n);
        for (int i = 0; defs && i < n; i++)
            if (defs[i].kind != SROW_TITLE) total++;
    }
    return total;
}

unsigned settings_voice_conds(const VoicePageRows *r, int advanced, int lang_other,
                              int key_other, int test_note)
{
    if (!r) return 0;
    unsigned c = 0;
    if (r->ai_note)           c |= SPC_V_BLOCK;
    if (r->url)               c |= SPC_V_URL;
    if (r->url_warning)       c |= SPC_V_URL_WARN;
    if (r->key_missing)       c |= SPC_V_KEY_MISSING;
    if (r->check_status)      c |= SPC_V_CHECK_STATUS;
    if (r->shared_status)     c |= SPC_V_SHARED_STATUS;
    if (r->read_with)         c |= SPC_V_DIFFERENT;
    if (r->reader_url)        c |= SPC_V_READER_URL;
    if (r->reader_url_warning) c |= SPC_V_READER_WARN;
    if (r->reader_key)        c |= SPC_V_READER_KEY;
    if (r->reader_status)     c |= SPC_V_READ_STATUS;
    if (r->windows_voice)     c |= SPC_V_WINDOWS_VOICE;
    if (r->windows_reads)     c |= SPC_V_WINDOWS_READS;
    if (r->win_voice_missing) c |= SPC_V_WIN_MISSING;
    if (r->no_uk_voice)       c |= SPC_V_NO_UK;
    if (r->echo_note)         c |= SPC_V_NO_AEC;
    if (key_other)            c |= SPC_V_KEY_OTHER;
    if (test_note)            c |= SPC_V_TEST_NOTE;
    if (advanced)             c |= SPC_V_ADVANCED;
    if (r->language && lang_other) c |= SPC_V_LANG_OTHER;
    if (r->key_mode)          c |= SPC_V_KEY_MODE;
    if (r->mic_delay)         c |= SPC_V_MIC_DELAY;
    if (r->live_model)        c |= SPC_V_LIVE;
    if (r->read_model)        c |= SPC_V_READ_MODEL;
    if (r->read_base)         c |= SPC_V_READ_BASE;
    if (r->style)             c |= SPC_V_STYLE;
    if (r->pause)             c |= SPC_V_CONV;
    return c;
}
