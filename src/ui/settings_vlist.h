#ifndef NUTSHELL_SETTINGS_VLIST_H
#define NUTSHELL_SETTINGS_VLIST_H

/* The Voice page's Check: the provider's model and voice lists, fetched by one
 * worker per block (0 the reading rows, 1 the Provider's). */

#include "settings_internal.h"

int  voice_list_status_shown(const SettingsDlgData *d, int block);
void voice_list_sync(SettingsDlgData *d);
void voice_list_buttons(SettingsDlgData *d);
int  voice_list_reader_can(const SettingsDlgData *d);
void voice_list_start(SettingsDlgData *d, int block);
void voice_list_done(SettingsDlgData *d, unsigned id, int block);
void voice_list_pick(SettingsDlgData *d);
/* Settings is closing: fire both fetches, join their threads, release the window's references. */
void voice_list_close(SettingsDlgData *d);

#endif
