#ifndef NUTSHELL_SETTINGS_PAGES_H
#define NUTSHELL_SETTINGS_PAGES_H

/*
 * settings_pages -- what every Settings page is made of, as a portable
 * (Win32-free) table: the page title, its sections, and for every setting its
 * row (a FIELD, CHECK or WIDE row), the hint under it, and the notes that
 * come and go with the dialog's state. src/ui/settings.c builds its controls
 * from these rows and lays the current page out from them, and
 * tests/test_settings_pages.c checks every page at every DPI, so no page is
 * described twice.
 *
 * Row ids: a setting's row is its help id (SH_*); the hint under it is
 * SRID_HINT_BASE + that id; a page's title row is SRID_TITLE_BASE + the page;
 * sections, notes and the few other rows have a name in SettingsRowId.
 *
 * A row is shown when all the conditions in `need` hold and none in `hide`
 * does (SPC_*). The dialog keeps its own flags and answers for itself
 * (settings_page_build_with); the tests ask for each combination through a
 * mask (settings_page_build). A HINT row is shown exactly when the row above
 * it is.
 */

#include "settings_layout.h"
#include "settings_help.h"
#include "voice_page.h"

/* Raise this when the pages outgrow it; settings.c's add_row refuses to
 * overflow, and the pages test checks the table fits. */
#define MAX_SETTINGS_CTRLS 256

/* Help-tracked windows the dialog can record (SettingsDlgData.tips): a row has
 * at most a label, a control and two companions, and a row's hint is not
 * tracked, so twice the control table is ample; the pages test checks it. */
#define SETTINGS_TIPS_MAX (2 * MAX_SETTINGS_CTRLS)

/* The most rows any one page can show (title and sections included). */
#define SETTINGS_PAGE_ROWS_MAX 160

#define SRID_HINT_BASE  1000   /* + a SettingsHelpId: the hint under that setting */
#define SRID_TITLE_BASE 2000   /* + a SETTINGS_PAGE_*: the page's title row */

typedef enum {
    SRID_FIRST = 3000,
    /* sections */
    SRID_SECT_COLOURS = SRID_FIRST, SRID_SECT_FONTS,
    SRID_SECT_SCROLLBACK, SRID_SECT_PASTE, SRID_SECT_MOUSE,
    SRID_SECT_LOGS,
    SRID_SECT_IDLE,
    SRID_SECT_SESSIONS, SRID_SECT_AUTOCONNECT,
    SRID_SECT_ASSISTANT, SRID_SECT_PROVIDER, SRID_SECT_COMMANDS,
    SRID_SECT_CONTEXT, SRID_SECT_DISPLAY, SRID_SECT_PERMISSIONS, SRID_SECT_LIMITS,
    SRID_SECT_SERVICE, SRID_SECT_TALKING, SRID_SECT_ADVANCED,
    SRID_SECT_FETCH, SRID_SECT_SEARCH,
    SRID_SECT_DEBUG, SRID_SECT_LEVELS, SRID_SECT_MARKS, SRID_SECT_FILES,
    SRID_SECT_ABOUT,
    /* notes (state-driven captions) */
    SRID_N_AUTOCONNECT_WARN,   /* Startup: shown while Auto-connect is ticked */
    SRID_N_AI_URL_WARN,        /* Provider: a clear-text custom URL */
    SRID_N_VOICE_BLOCK,        /* Voice: needs the AI assistant */
    SRID_N_VOICE_HEARS,        /* Voice: what the provider does */
    SRID_N_VOICE_URL_WARN,
    SRID_N_VOICE_GOES,         /* Voice: where recordings go */
    SRID_N_VOICE_KEY_MISSING,  /* Voice: the provider has no key */
    SRID_N_VOICE_STT_STATUS,   /* Voice: what the first Check found */
    SRID_N_VOICE_SHARED_STATUS,/* Voice: and its reading half, when one key does both */
    SRID_N_VOICE_TTS_WARN,
    SRID_N_VOICE_AIS_STATUS,   /* Voice: what the reading Check found */
    SRID_N_VOICE_READS_GO,     /* Voice: where replies read aloud go */
    SRID_N_VOICE_WINDOWS_READS,
    SRID_N_VOICE_WIN_MISSING,  /* Voice: the saved Windows voice is gone */
    SRID_N_VOICE_NO_UK,        /* Voice: no UK woman's voice installed */
    SRID_N_VOICE_TALK,         /* Voice: how the talk key works */
    SRID_N_VOICE_KEY_OTHER,    /* Voice: a verdict on the typed key */
    SRID_N_VOICE_TEST,         /* Voice: the microphone test's result */
    SRID_N_VOICE_AEC,
    SRID_N_VOICE_LANG_OTHER,   /* Voice: a verdict on the typed language */
    SRID_N_VOICE_BASE_WARN,
    SRID_N_VOICE_DUCK,
    SRID_N_VOICE_GOES_WARN,    /* Voice: the moved reading address is clear text */
    SRID_N_VOICE_PLAY,         /* Voice: why Play could not speak */
    SRID_N_DBG_CONTENT,        /* Debugging: what Include terminal content also logs (a warning) */
    SRID_N_DBG_FOLDER,         /* Debugging: who to give the folder to */
    /* other rows */
    SRID_VOICE_METER,
    SRID_ABOUT_VERSION, SRID_ABOUT_COPYRIGHT, SRID_ABOUT_BLURB,
    SRID_END
} SettingsRowId;

/* Visibility conditions (bits of the `need` / `hide` masks). */
#define SPC_AUTO_TICKED   (1u << 0)   /* Startup: Auto-connect ticked */
#define SPC_AI_CUSTOM     (1u << 1)   /* Provider: the custom provider */
#define SPC_AI_CLEAR      (1u << 2)   /* Provider: custom, and its URL is clear text */
#define SPC_SEARCH_CUSTOM (1u << 3)   /* Web: the custom search provider */
#define SPC_V_PLAY_NOTE   (1u << 0)   /* Voice page only: Play has an error (bit 0 is free there) */
#define SPC_DBG_ON        (1u << 4)   /* Debugging: Enable debugging ticked */
#define SPC_V_BLOCK         (1u << 5)   /* Voice: the assistant is off (the "needs" note) */
#define SPC_V_URL           (1u << 6)   /* Voice: Custom (the server address) */
#define SPC_V_URL_WARN      (1u << 7)   /* Voice: that address is clear text */
#define SPC_V_KEY_MISSING   (1u << 8)
#define SPC_V_CHECK_STATUS  (1u << 9)
#define SPC_V_SHARED_STATUS (1u << 10)
#define SPC_V_DIFFERENT     (1u << 11)  /* Voice: a different provider reads */
#define SPC_V_READER_URL    (1u << 12)
#define SPC_V_READER_WARN   (1u << 13)  /* Voice: a reading address is clear text */
#define SPC_V_READER_KEY    (1u << 14)
#define SPC_V_READ_STATUS   (1u << 15)
#define SPC_V_WINDOWS_VOICE (1u << 16)  /* Voice: the Voice row lists the Windows voices */
#define SPC_V_WINDOWS_READS (1u << 17)
#define SPC_V_WIN_MISSING   (1u << 18)
#define SPC_V_NO_UK         (1u << 19)
#define SPC_V_KEY_OTHER     (1u << 20)  /* Voice: Talk key is Other */
#define SPC_V_TEST_NOTE     (1u << 21)
#define SPC_V_NO_AEC        (1u << 22)
#define SPC_V_ADVANCED      (1u << 23)  /* Voice: Show advanced settings */
#define SPC_V_LANG_OTHER    (1u << 24)
#define SPC_V_KEY_MODE      (1u << 25)
#define SPC_V_MIC_DELAY     (1u << 26)
#define SPC_V_LIVE          (1u << 27)
#define SPC_V_READ_MODEL    (1u << 28)
#define SPC_V_READ_BASE     (1u << 29)
#define SPC_V_STYLE         (1u << 30)
#define SPC_V_CONV          (1u << 31)

/* The Voice page's conditions, from voice_page_rows and the page's own state. */
unsigned settings_voice_conds(const VoicePageRows *r, int advanced, int lang_other,
                              int key_other, int test_note);

/* SettingsPageRow.flags, besides SROW_F_WARN: */
#define SROW_F_STRETCH 2u   /* this FIELD / WIDE row fills the page's leftover height */
#define SROW_F_DIM     4u   /* this WIDE row's text is dim, as a hint's is */

typedef struct {
    int             id;       /* see the row ids above */
    SettingsRowKind kind;
    int             lines;    /* as SettingsPageRow.lines; 0 for a HINT: the builder sizes it from the text */
    SettingsRowSpec spec;     /* control widths (96 dpi), as SettingsPageRow.spec */
    unsigned        flags;    /* SROW_F_WARN, SROW_F_STRETCH */
    int             help;     /* FIELD / CHECK / WIDE: the setting's SettingsHelpId (SH_NONE if none);
                                 HINT: the setting it explains; else SH_NONE */
    unsigned        need;     /* SPC_* all of which must hold for the row to show */
    unsigned        hide;     /* SPC_* any of which hides it */
    const char     *text;     /* SECTION: its heading; otherwise NULL */
} SettingsRowDef;

/* A page's title (the page's own name) and its subtitle (its nav group's
 * name): "Behaviour" over "AI assistant". NULL out of range. */
const char *settings_page_subtitle(int page_id);

/* Every row the page can show, in order, title first. *n gets the count.
 * NULL for a page out of range. */
const SettingsRowDef *settings_page_defs(int page_id, int *n);

/* The row `id` of `page_id`, or NULL. */
const SettingsRowDef *settings_page_find(int page_id, int id);

/* Is this row shown under the conditions `conds`? (A HINT is shown with its
 * owner: use settings_page_build for that.) */
int settings_row_shown(const SettingsRowDef *def, unsigned conds);

/* How many caption lines the hint under a setting needs, from its text: 1 if
 * it is at most SETTINGS_HINT_LINE_CHARS long, else 2. */
#define SETTINGS_HINT_LINE_CHARS 36
int settings_hint_lines(int help_id);

typedef int (*SettingsRowShownFn)(const SettingsRowDef *def, void *ctx);

/* Build the page's current rows: every def for which shown() says yes (a HINT
 * follows its owner, shown() is not asked about it), in order, into rows[] and
 * defs[] (either may be NULL), at most cap of them. A HINT's line count comes
 * from settings_hint_lines. Returns the row count. */
int settings_page_build_with(int page_id, SettingsRowShownFn shown, void *ctx,
                             SettingsPageRow *rows, const SettingsRowDef **defs,
                             int cap);

/* The same with the rows chosen by a condition mask. */
int settings_page_build(int page_id, unsigned conds,
                        SettingsPageRow *rows, const SettingsRowDef **defs, int cap);

/* The index of the row that fills the page's leftover height (flagged
 * SROW_F_STRETCH), or -1. */
int settings_page_stretch_index(const SettingsPageRow *rows, int n);

/* Every condition bit the page's rows mention (the states worth testing). */
unsigned settings_page_conds(int page_id);

/* How many rows, over every page, the dialog creates a control entry for
 * (titles excluded): what MAX_SETTINGS_CTRLS must cover. */
int settings_pages_ctrl_total(void);

#endif
