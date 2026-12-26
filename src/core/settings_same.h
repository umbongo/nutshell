/* settings_same.h -- whether two Settings hold the same choices, for the
 * Settings window: Save is greyed out while what the pages hold is what was
 * last saved. Portable, no Win32. */
#ifndef NUTSHELL_SETTINGS_SAME_H
#define NUTSHELL_SETTINGS_SAME_H

#include <stddef.h>
#include "../config/config.h"

/* How a field takes part. SAME_SKIP fields are never the user's choice on
 * their own: a stored blob, a legacy flag, or a name that goes with an id
 * compared beside it. */
typedef enum { SAME_STR = 0, SAME_INT, SAME_BYTES, SAME_SKIP } SettingsSameKind;

typedef struct {
    const char *name;
    size_t off, size;
    SettingsSameKind kind;
} SettingsSameField;

/* Every field of Settings, once (a test finds one that was left out). */
const SettingsSameField *settings_same_fields(size_t *count);

/* 1 when every compared field is equal, else 0 (also for a NULL). The bytes
 * after a string's end do not count. The provider the speech key was entered
 * for counts only while there is a key. */
int settings_same(const Settings *a, const Settings *b);

/* settings_same over the voice fields only (voice_*, stt_*, tts_*). */
int settings_same_voice(const Settings *a, const Settings *b);

#endif
