#ifndef NUTSHELL_TABS_H
#define NUTSHELL_TABS_H

#include "tab_manager.h"   /* TabStatus, TabEntry, TabManager, TABS_MAX */
#include "ui_theme.h"

#ifdef _WIN32
#include <windows.h>

typedef void (*TabSelectCallback)(int index, void *user_data);
typedef void (*TabNewCallback)(void);
typedef void (*TabCloseCallback)(int index, void *user_data);
typedef void (*TabSettingsCallback)(void);
typedef void (*TabLogToggleCallback)(int index, void *user_data);
typedef void (*TabAiCallback)(void);
typedef void (*TabStatusClickCallback)(int index, void *user_data, TabStatus status);

void      tabs_init       (HINSTANCE hInstance);
HWND      tabs_create     (HWND parent, int x, int y, int width, int height);
int       tabs_add        (HWND hwnd, const char *title, void *user_data);
void      tabs_remove     (HWND hwnd, int index);
void      tabs_set_callbacks(HWND hwnd,
                             TabSelectCallback   on_select,
                             TabNewCallback      on_new,
                             TabCloseCallback    on_close,
                             TabSettingsCallback  on_settings,
                             TabLogToggleCallback on_log_toggle);
void      tabs_clear      (HWND hwnd);
void      tabs_set_active (HWND hwnd, int index);
int       tabs_get_active (HWND hwnd);
int       tabs_count      (HWND hwnd);   /* 0 when there is no strip */
void     *tabs_get_user_data(HWND hwnd, int index);
void      tabs_set_status (HWND hwnd, int index, TabStatus status);
TabStatus tabs_get_status (HWND hwnd, int index);
/* Stall warning for a connected tab: queued > 0 shows the warning dot and the
 * tooltip line, 0 clears it. Repaints only when it turns on or off. */
void      tabs_set_stalled(HWND hwnd, int index, size_t queued);
/* The unanswered-input warning: silent_ms > 0 shows it, 0 clears it. */
void      tabs_set_unanswered(HWND hwnd, int index, unsigned long silent_ms);
/* Returns the index of the tab whose user_data equals the given pointer, or -1. */
int       tabs_find       (HWND hwnd, void *user_data);
/* Store username / host / connect_ms in a tab for use by tooltips. */
void      tabs_set_connect_info(HWND hwnd, int index,
                                const char *username, const char *host,
                                unsigned long long connect_ms);
void      tabs_set_logging(HWND hwnd, int index, int logging);
int       tabs_get_logging(HWND hwnd, int index);
/* The shield before the title: a local shell run as administrator. */
void      tabs_set_admin(HWND hwnd, int index, int admin);
void      tabs_set_ai_callback(HWND hwnd, TabAiCallback on_ai);
void      tabs_set_status_click_callback(HWND hwnd, TabStatusClickCallback on_status_click);
/* Show (default) or hide the AI button; hidden, it is not painted, hit,
 * hovered or given a tooltip, and the arrows take its slot. */
void      tabs_set_ai_visible(HWND hwnd, int visible);
/* Update tab strip font to match the given family (at UI_SIZE). */
void      tabs_set_font(HWND hwnd, const char *font_name, int dpi);
/* Set the colour theme for the tab strip. */
void      tabs_set_theme(HWND hwnd, const ThemeColors *theme);

#endif
#endif
