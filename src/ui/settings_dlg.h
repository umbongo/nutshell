#ifndef NUTSHELL_SETTINGS_DLG_H
#define NUTSHELL_SETTINGS_DLG_H

#ifdef _WIN32
#include <windows.h>
#include "../config/config.h"

/* Save applies and writes the settings and leaves the window open; Close (and
 * the close box and Escape) asks first when there are unsaved changes.
 * config_path - absolute path passed to config_save() on Save; the caller's
 *   resolved startup path (never the bare CONFIG_FILENAME -- a relative
 *   name saves into whatever the process's current directory has become,
 *   e.g. after a GetOpenFileName browse dialog).
 * initial_page - a SETTINGS_PAGE_* (src/core/settings_layout.h) to open on,
 *   or -1 for the default (first selectable nav entry). An unrecognised
 *   page id falls back to the default too.
 * Returns 1 when it ran a dialog (shown and closed), 0 when it ran none:
 *   one is already open (it is brought to the front), cfg is NULL, or the
 *   window could not be created. Nothing is left for the caller to apply
 *   either way: each Save calls ui_settings_apply(). */
int settings_dlg_show(HWND parent, Config *cfg, const char *config_path,
                      int initial_page);

/* Defined in window_ai.c: 1 while the AI assistant is working (a reply streaming,
 * a dispatch running or a card waiting in any session). Turning the switch off
 * then asks first. */
int ui_ai_is_working(void);

/* Defined in window_settings.c: puts the settings just saved into effect in the main
 * window, its sessions and the AI panel. ai_was_enabled is the Enable AI
 * assistant switch before the save. The shared fonts may be recreated: the
 * caller fetches its own again. */
void ui_settings_apply(int ai_was_enabled);

/* --ui-demo=settings-debug: Settings opened on the Debugging page with
 * "Enable debugging" ticked in memory only. Save only looks saved: nothing is
 * written or applied and cfg is not touched. */
void settings_dlg_show_demo_debug(HWND parent, Config *cfg);

/* --ui-demo=settings-voice: Settings opened on `page` (SETTINGS_PAGE_VOICE)
 * with the AI assistant and Enable voice ticked in memory only, and no
 * microphone list (nothing starts the audio thread or COM). Save only looks
 * saved: nothing is written or applied and cfg is not touched. */
void settings_dlg_show_demo_page(HWND parent, Config *cfg, int page);

/* 1 when a font family of that name is installed (the check the Font setting
 * itself uses, shared with the AI's settings tool). */
int settings_font_installed(const char *face);

/* 1 while the one Settings dialog is open (the AI's settings tool refuses a
 * change then), else 0. */
int settings_dlg_is_open(void);

/* A WM_VOICE_AUDIO message (voice_audio_win.h) for an open Settings dialog:
 * the device list, the Test level and errors. Returns 1 when the dialog took
 * it (it then owns a VAM_DEVICES payload), else 0 (the caller frees it). */
int settings_voice_on_audio(WPARAM wp, LPARAM lp);

/* The AI speech Play sample failed after it started (a VTT_ERROR under VOICE_AIS_SAMPLE_TOKEN,
 * hr as in voice_aispeech.h): shows "Could not play the sample: <reason>" in the Voice page's dim
 * note when the Settings dialog is open on that page; does nothing otherwise. */
void settings_voice_sample_failed(long hr);

#endif
#endif
