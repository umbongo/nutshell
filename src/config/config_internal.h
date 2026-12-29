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

/* Copy `len` bytes of `in`, cut to fit, NUL-terminated. */
static inline void copy_part(char *out, size_t cap, const char *in, size_t len)
{
    if (len >= cap) len = cap - 1u;
    memcpy(out, in, len);
    out[len] = '\0';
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

char *read_file_status(const char *path, ConfigReadStatus *status);
int config_backup_unparseable_file(const char *path, char *bad_out, size_t bad_cap);

/* ---- secrets.c (the load/save contract is described there) ---------------- */

void load_secret(const char *raw, char *plain_out, size_t plain_cap,
                 char *preserved_out, size_t preserved_cap,
                 int *out_migrated, size_t tmp_cap);
int secret_prepare(const char *plain, const char *preserved,
                   char *out, size_t out_cap);
const char *split_bound_key(const char *plain, int stt, size_t *binding_len,
                            size_t *key_len);
void load_stt_key(const char *raw, Settings *s, int *out_migrated);
int stt_secret_prepare(const Settings *s, char *out, size_t out_cap);
int tts_secret_prepare(const Settings *s, char *out, size_t out_cap);

#endif /* NUTSHELL_CONFIG_INTERNAL_H */
