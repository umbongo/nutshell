/* Shared by the files that make up config.h's implementation (loader.c,
 * saver.c, secrets.c, config_file.c, config_model.c). Nothing outside
 * src/config/ includes this. */
#ifndef NUTSHELL_CONFIG_INTERNAL_H
#define NUTSHELL_CONFIG_INTERNAL_H

#include "config.h"
#include <stdio.h>
#include <string.h>

/* Settings.rclick_paste as written in the config, indexed by RCLICK_PASTE_*. */
extern const char *const k_rclick_words[RCLICK_PASTE_COUNT];

/* ---- Safe string copy into a fixed-size field ----------------------------- */

/* Copy src into dst[dst_size], always null-terminating.  Uses snprintf so
 * the compiler can verify the format string at compile time. */
static inline void field_copy(char *dst, size_t dst_size, const char *src)
{
    if (!src) {
        dst[0] = '\0';
        return;
    }
    (void)snprintf(dst, dst_size, "%s", src);
}

/* ---- config_file.c -------------------------------------------------------- */

/* M3: distinguishes "no file there yet" (the normal first run -- fine to
 * write defaults) from "a file is there but this process could not read
 * it" (locked by another program or AV, too large, a permissions problem
 * -- NOT fine to silently overwrite with defaults, since whatever is in it
 * is still the user's real config) and from "read fine, but not valid
 * config JSON" (handled separately -- see config_backup_unparseable_file()). */
typedef enum {
    CONFIG_READ_OK        = 0,
    CONFIG_READ_MISSING   = 1,
    CONFIG_READ_UNREADABLE = 2,
} ConfigReadStatus;

/* *len_out is the size of the returned buffer, all of which the caller wipes
 * with config_wipe_free(): it holds the file, secrets included. */
char *read_file_status(const char *path, ConfigReadStatus *status, size_t *len_out);

/* Zeroes `len` bytes of text read from the config file. */
void config_wipe(char *p, size_t len);
/* config_wipe() and free(). NULL is ignored. */
void config_wipe_free(char *p, size_t len);
#ifdef _TEST
/* Called by config_wipe() before (wiped 0) and after (wiped 1) zeroing, while
 * the buffer is still allocated. */
extern void (*g_config_wipe_hook)(const char *p, size_t len, int wiped);
#endif
int config_backup_unparseable_file(const char *path, char *bad_out, size_t bad_cap);

/* ---- secrets.c (the load/save contract is described there) ---------------- */

void load_secret(const char *raw, char *plain_out, size_t plain_cap,
                 char *preserved_out, size_t preserved_cap,
                 int *out_migrated, size_t tmp_cap);
int secret_prepare(const char *plain, const char *preserved,
                   char *out, size_t out_cap);
void load_stt_key(const char *raw, Settings *s, int *out_migrated);
void load_tts_key(const char *raw, Settings *s, int *out_migrated);
int stt_secret_prepare(const Settings *s, char *out, size_t out_cap);
int tts_secret_prepare(const Settings *s, char *out, size_t out_cap);

#endif /* NUTSHELL_CONFIG_INTERNAL_H */
