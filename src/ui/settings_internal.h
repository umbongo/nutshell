#ifndef NUTSHELL_SETTINGS_INTERNAL_H
#define NUTSHELL_SETTINGS_INTERNAL_H

/* State and helpers shared by settings.c and the files split out of it
 * (settings_vlist.c). Not a public interface: only those files include it. */

#include <winsock2.h>
#include <windows.h>
#include "../config/config.h"
#include "resource.h"
#include "settings_layout.h"
#include "settings_help.h"
#include "settings_pages.h"
#include "ns_hover.h"
#include "thread_join.h"
#include "ui_theme.h"
#include "voice_level.h"
#include "voice_test.h"
#include "voice_stt.h"
#include "voice_live.h"
#include "voice_win.h"
#include "voice_voices.h"
#include "voice_aispeech.h"

#define IDC_AI_PROVIDER_COMBO 1013
#define IDC_AI_KEY_EDIT     1014
#define IDC_AI_CUSTOM_URL   1016
#define WM_VOICE_LIST_DONE  (WM_USER + 201)  /* wParam = the fetch's id, lParam = its block (0 speech, 1 speech to text) */
#define WM_VOICE_LIST_PICK  (WM_USER + 202)  /* the AI voice combo's pick: keep only the voice id */

extern const char * const k_ai_providers[];
#define NUM_AI_PROVIDERS 6

/* The most boxes whose raw text counts towards "changed" (settings.c, k_text_ids). */
#define SETTINGS_TEXT_MAX 16

/* One entry per row of a page (settings_pages.c): the windows that make the
 * row up. The row's kind, lines and widths are in `def`; the dialog only
 * keeps whether it is shown right now. */
typedef struct {
    HWND hLabel;    /* right-aligned label, or NULL (checkboxes / statics) */
    HWND hCtrl;     /* the control itself (the text of a section, hint, note or wide row) */
    HWND hExtra;    /* optional second control on the same row (refresh button), or NULL */
    HWND hExtra2;   /* optional third control, right of hExtra (the Debugging folder row's Open), or NULL */
    int  page;      /* SETTINGS_PAGE_* */
    const SettingsRowDef *def; /* this entry's row in the page's table */
    int  reserve_w; /* px kept free at the right of the control (the notes box's scrollbar) */
    int  visible;   /* conditional visibility (custom URL fields); a HINT follows its owner instead */
    int  extra_off; /* 1 = hExtra stays hidden although the row shows (the Other language box) */
} SettingsCtrl;

/* ---- Dialog state ------------------------------------------------------- */

/* A control and the help id whose tip it shows (recorded by page_track()). */
typedef struct {
    HWND           hwnd;
    SettingsHelpId help;
} SettingsTip;

typedef struct {
    Config  *cfg;
    const char *config_path; /* M-8/H6: absolute path resolved at startup --
                               * never the bare CONFIG_FILENAME, which would
                               * save into whatever the CWD has become. */
    HWND     hTip;       /* the help tip (ns_tip), themed from `theme` */
    SettingsTip tips[SETTINGS_TIPS_MAX]; /* every control with a help id, in creation order */
    int      n_tips;
    int      tips_dropped; /* page_track calls that found the table full (0 unless SETTINGS_TIPS_MAX is too small) */
    HFONT    hDlgFont;   /* MS Shell Dlg 8pt — applied to all child controls */
    const ThemeColors *theme;
    HBRUSH   hBrBgPrimary;
    HBRUSH   hBrBgSecondary;
    int      dpi;
    HWND     hSysNotesScroll; /* custom scrollbar for AI instructions */
    int      sys_notes_line_h; /* cached line height in px */

    HWND     hNav;        /* category nav listbox (child of main window) */
    NsHover  nav_hover;   /* the page row under the cursor (a nav index) */
    int      nav_hover_tracking; /* a WM_MOUSELEAVE is pending for hNav */
    int      nav_in_char;        /* the nav's type-ahead is running: its own notification is held back */
    ThemeTokens tok;             /* `theme` resolved: the nav paints from it, not ns_tokens() */
    HWND     hPage;       /* page host (child of main window) */
    HWND     hBtnOK;
    HWND     hBtnCancel;
    HWND     hSaved;      /* "Saved" with its tick, left of Save, for a moment after one */
    HWND     hFooter;     /* "Nutshell vX.Y.Z" footer (child of main window) */
    HWND     hPageTitle;  /* the page's heading (child of page host) */
    HWND     hPageSub;    /* the page's group, dim, under the heading */
    SettingsRect rules[4]; /* the current page's section rules, in the page host's client coordinates, scroll offset applied (relayout_page) */
    int      n_rules;
    HWND     hPageScroll; /* whole-page scrollbar (child of page host) */
    HWND     hDbgUsage;   /* dim "using N MB in K files" beside Keep at most */
    int      demo;        /* --ui-demo: 1 = settings-debug (debugging ticked in memory), 2 = settings-voice (AI and voice ticked, no device list); Save never writes */
    HWND     tip_focus;   /* the control whose F1 help is showing, or NULL */
    int      tip_scroll;  /* the page scroll offset when that help was shown */
    int      cues_shown;  /* keyboard focus cues have been switched on (first Tab or F1) */
    int      saving;      /* a save is running or its question is up: Save and Close are no-ops */
    Settings *base;       /* what the pages held at open or at the last save, or NULL (then Save stays on); wiped when freed */
    char     base_text[SETTINGS_TEXT_MAX][64]; /* and the text of the boxes whose entry may be refused (k_text_ids) */
    int      write_failed; /* the last save took effect but did not reach the file: Save stays on */
    int      check_posted; /* a WM_SETTINGS_CHECK is on its way */
    struct FetchModelsCtx *models;   /* the Refresh Models request in flight (UI's reference), or NULL */
    ThreadJoinList models_thread;    /* its thread's handle, kept so closing can join it */
    struct VoiceListCtx *vlist[2];   /* the list fetch in flight for the speech block [0] and the speech-to-text block [1], or NULL */
    ThreadJoinList vlist_thread;     /* their threads' handles, kept so closing can join them */
    unsigned long long vlist_sig[2];        /* the block's state when its fetch started: a change cancels it */
    unsigned long long vlist_status_sig[2]; /* the block's state when its status line was set: a change clears it */
    HWND     hVoiceListStatus[2];    /* the status lines under the AI speech model row and the Live model row */
    SettingsCtrl *ctrl_vlist_status[2];

    SettingsCtrl *ctrl_ai_base_url;   /* toggled by provider combo */
    SettingsCtrl *ctrl_ai_url_warn;   /* shown for a clear-text custom endpoint */
    SettingsCtrl *ctrl_ai_search_url; /* toggled by search-provider combo */

    /* The Voice page: the rows that come and go, and the dim notes. */
    HWND     hVoiceBlock;    /* dim "Needs the AI assistant" under Enable voice */
    HWND     hVoiceAiNote;   /* dim reason "Use current AI assistant" cannot be ticked */
    HWND     hVoiceHead[2];  /* [0] the Conversation section's heading, [1] the Speech one (greyed with their rows) */
    HWND     hAutoWarn;      /* warning-coloured line under Auto-connect, shown while it is ticked */
    SettingsCtrl *ctrl_auto_warn;
    HWND     hUrlWarn;       /* warning-coloured "not encrypted" line under the AI Base URL */
    HWND     hVoiceUrlWarn;  /* warning-coloured "not encrypted" line under the voice Base URL */
    SettingsCtrl *ctrl_voice_block;
    SettingsCtrl *ctrl_voice_ai_note;
    SettingsCtrl *ctrl_voice_provider;
    SettingsCtrl *ctrl_voice_key;
    SettingsCtrl *ctrl_voice_url;
    SettingsCtrl *ctrl_voice_url_warn;
    int      voice_use_ai_wanted; /* the user's choice, kept while the AI provider cannot do speech */
    int      voice_dev_listed;    /* the device combo lists microphones (voice saved on) */
    HWND     hDlg;                /* the dialog window (timers, relayout) */
    HWND     hVoiceTestNote;      /* dim "No microphone was found." under the meter */
    SettingsCtrl *ctrl_voice_test_note;
    HWND     hVoiceKeyHint;       /* the Other push-to-talk key box's hint, under the key row */
    SettingsCtrl *ctrl_voice_ptt;        /* the Push-to-talk key row (its extra is the Other box) */
    SettingsCtrl *ctrl_voice_ptt_hint;
    int      voice_key_tone;      /* 0 neutral, 1 error: its hint's colour */
    int      voice_key_prev;      /* the key saved when the page was built */
    HWND     hVoiceLangHint;      /* the Other language box's hint, under the Language row */
    SettingsCtrl *ctrl_voice_lang;       /* the Language row (its extra is the Other box) */
    SettingsCtrl *ctrl_voice_lang_hint;
    HWND     hVoiceNoteVoice;     /* dim "The saved voice is not installed on this PC: using Automatic" */
    HWND     hVoiceNoteUk;        /* dim "No British English woman's voice is installed: ..." */
    HWND     hVoiceNoteAec;       /* dim "Your microphone reports no echo cancellation: ..." */
    HWND     hVoiceNoteDuck;      /* dim "Windows may lower other sounds during a conversation. ..." */
    SettingsCtrl *ctrl_voice_note_voice;
    SettingsCtrl *ctrl_voice_note_uk;
    SettingsCtrl *ctrl_voice_note_aec;
    SettingsCtrl *ctrl_voice_note_duck;
    size_t   voice_win_n;         /* installed Windows voices read when the page was built */
    VoiceInfo voice_win[VOICE_INFO_MAX];   /* entry i is combo item i + 1 (item 0 is Automatic) */
    int      voice_win_missing;   /* the saved voice is not in the list */
    int      voice_win_touched;   /* the user changed the voice combo */
    /* AI speech rows (Speech = AI speech) */
    HWND     hVoiceTtsWarn;       /* warning "not encrypted" line under the visible Base URL row (Custom's or a built-in's) */
    HWND     hVoicePrivacy;       /* dim "Each spoken reply's text is sent to <host>." */
    SettingsCtrl *ctrl_tts_provider;
    SettingsCtrl *ctrl_tts_url;       /* Custom's Base URL row */
    SettingsCtrl *ctrl_tts_base;      /* a built-in's Base URL row (never shown with the Custom one) */
    SettingsCtrl *ctrl_tts_url_warn;
    SettingsCtrl *ctrl_tts_key;
    SettingsCtrl *ctrl_ais_voice;
    SettingsCtrl *ctrl_ais_model;
    SettingsCtrl *ctrl_ais_style;
    SettingsCtrl *ctrl_ais_privacy;
    int      voice_uk_installed;  /* a British English woman's voice is installed */
    int      voice_tts_key_touched; /* the user edited the speech key this session (R43) */
    int      voice_tts_key_setting; /* the page itself is setting the key edit's text */
    int      voice_base_seeding;    /* voice_ais_seed is setting the Base URL edit's text */
    char     voice_tts_key_bound[CFG_STR_MAX]; /* the page binding when the key was last typed (R43) */
    HWND     hVoiceLiveNote;      /* dim "Live text as you speak needs OpenAI or Mistral" */
    SettingsCtrl *ctrl_voice_live;       /* the Live model row (OpenAI or Mistral) */
    SettingsCtrl *ctrl_voice_live_note;  /* the note in the same slot otherwise */
    VoiceLiveProvider voice_live_seeded; /* the provider the Live model list was last seeded from */
    int      voice_lang_tone;     /* 0 neutral, 1 error: the hint's colour */
    char     voice_lang_prev[32]; /* the language saved when the page was built */
    char     voice_lang_loaded_other[32]; /* what the Other box was filled with at load ("" if not Other) */
    unsigned voice_gen;           /* the running Test capture's generation (0: none); stale levels/errors are dropped */
    int      voice_testing;       /* the Test runs until a stop trigger (voice_test_next owns it) */
    VoiceMeter vmeter;            /* the meter's ballistics, hold tick and 1 s window */
    ULONGLONG vmeter_tick;        /* GetTickCount64 of the last VAM_LEVEL (or the start) */
    int      voice_dev_touched;   /* the user changed the device combo */
    int      voice_dev_missing;   /* the saved microphone is not in the list */
    int      voice_dev_n;         /* microphones listed (entry i is combo item i + 1) */
    struct { char id[256]; char name[256]; } voice_dev[32];   /* UTF-8 */
    const SttProvider *voice_seeded; /* the provider the Model list was last seeded from */

    int      cur_page; /* SETTINGS_PAGE_* currently shown */
    int      scroll;   /* current page scroll offset, px */
    int      wheel_rem;        /* the wheel's part of a pixel, for settings_wheel_px */
    int      notes_wheel_rem;  /* and its part of a notch over the system notes */
    int      page_h;   /* content height of the current page, px */
    int      view_h;   /* height of the page viewport, px */
    int      initial_page; /* SETTINGS_PAGE_* to open on, or -1 for default */

    SettingsCtrl ctrls[MAX_SETTINGS_CTRLS];
    int          n_ctrls;
    int      think_initial; /* the Thinking display combo's selection when the page was built or
                             * last saved: Save writes it back only if the user changed it, so a click on a
                             * Thinking row while the dialog is open is not overwritten */
} SettingsDlgData;

/* Defined in settings.c. */
/* Set the text of a hint, note or status line `h`; when that changes how many
 * lines it takes in its box, the page is laid out again (the row's height
 * follows the text). The _w form takes wide text. */
void caption_set_text(SettingsDlgData *d, HWND h, const char *text);
void caption_set_textw(SettingsDlgData *d, HWND h, const WCHAR *text);
Settings *voice_page_copy(SettingsDlgData *d);
void voice_page_free(Settings *c);
int voice_ai_ticked(const SettingsDlgData *d);
int voice_ticked(const SettingsDlgData *d);
void voice_enable_sync(SettingsDlgData *d);
const SttProvider *voice_effective_provider(const SettingsDlgData *d);
const VoiceAisProvider *voice_ais_page_provider(const SettingsDlgData *d);

#endif
