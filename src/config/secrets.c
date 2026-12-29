/* Secret fields: the encrypted-blob load/save contract, the speech keys'
 * provider binding, and wiping. */
#include "config_internal.h"
#include "secure_zero.h"
#include "crypto.h"
#include "voice_config.h"
#include "voice_stt.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* ---- Encrypted-secret load/save helpers ------------------------------------
 *
 * Every secret (profile password, AI API key) shares one contract:
 *
 *   Load:
 *     - A DPAPI blob ("$dpapi$v1$...") that decrypts -> plaintext used.
 *     - A legacy blob ("$aes256gcm$v1$...", MachineGuid-derived key) that
 *       decrypts -> plaintext used, and *out_migrated is set so the caller
 *       re-saves once (writing it back as DPAPI; the legacy code stays for
 *       this migration read only, new writes never produce it again).
 *     - Any blob that fails to decrypt (wrong user/machine, or corrupt) ->
 *       plaintext left empty, but the raw blob string is preserved
 *       verbatim so a save before the user supplies a new value writes it
 *       back unchanged (moving the config back to its original PC/user
 *       still works).
 *     - A bare (unencrypted) value -- a very old config, or a hand-edited
 *       one -- is used as plaintext directly.
 *
 *   Save:
 *     - Plaintext present -> encrypt fresh with DPAPI; any previously
 *       preserved foreign/corrupt blob is dropped (the user supplied a new
 *       value, so there is nothing left to preserve it for).
 *     - Plaintext empty, a preserved blob present -> write the preserved
 *       blob back verbatim, unre-encrypted.
 *     - Plaintext empty, nothing preserved -> write "" (this is also what
 *       happens when the user explicitly clears a password that had
 *       decrypted successfully: no blob was ever preserved for it, so
 *       clearing the field naturally clears the blob on save too).
 */

/* Preserve `raw` verbatim into preserved_out, UNLESS it doesn't fit --
 * field_copy()'s snprintf would silently truncate it, and a truncated
 * blob is corrupt: it will never decrypt again, yet save_secret() would
 * happily write the truncated garbage straight back to disk. Drop it
 * instead (leave preserved_out empty, same as "no blob") and log why, so
 * the secret is simply lost -- same outcome as if it had never been set --
 * rather than silently corrupted. A well-formed blob from this program
 * never gets close to CFG_BLOB_MAX; this only fires for a hand-edited or
 * otherwise corrupt config file. */
static void preserve_blob_or_drop(const char *raw, char *preserved_out,
                                   size_t preserved_cap)
{
    size_t len = strlen(raw);
    if (len >= preserved_cap) {
        fprintf(stderr,
                "nutshell: a stored secret blob is %zu bytes, longer than "
                "the %zu-byte limit -- dropping it rather than saving it "
                "back truncated (which would corrupt it). The affected "
                "password or API key will need to be re-entered.\n",
                len, preserved_cap - 1u);
        preserved_out[0] = '\0';
        return;
    }
    field_copy(preserved_out, preserved_cap, raw);
}

/* L (2026-09-24 review): non-zero when `s` has the shape of an
 * encrypted-blob prefix this build doesn't recognise -- "$<name>$v<digits>$..."
 * -- as opposed to a plain password or API key a user or a hand edit would
 * type, which essentially never starts with '$'. crypto_is_dpapi() and
 * crypto_is_encrypted() must already have said no by the time load_secret()
 * calls this. Treating a string shaped like this as plaintext (the old
 * behaviour) meant re-encrypting whatever followed the second '$' as if it
 * were the real secret -- silently and permanently discarding a blob format
 * this build doesn't understand (a future Nutshell version's, or another
 * program's) the next time the config saves. Preserving it verbatim
 * instead, exactly like a recognised-but-undecryptable blob, keeps it
 * intact for whatever does understand it. */
static int looks_like_unknown_blob(const char *s)
{
    if (s[0] != '$') return 0;
    const char *p = strchr(s + 1, '$');
    if (!p || p == s + 1) return 0; /* "$$..." or no closing '$': not this shape */
    const char *q = p + 1;
    if (*q != 'v' || !isdigit((unsigned char)q[1])) return 0;
    q++;
    while (isdigit((unsigned char)*q)) q++;
    return *q == '$';
}

/* Load one secret field from its raw JSON string value. `plain_out` and
 * `preserved_out` are cleared first, so exactly one of "decrypted
 * plaintext" or "blob preserved verbatim" holds afterward (both empty for
 * a missing/empty raw value). Sets *out_migrated to 1 (never clears it)
 * when a legacy blob, or a bare (unencrypted) value, was found -- either
 * way the caller should re-save once so the secret ends up DPAPI-encrypted
 * on disk (M-3: a bare value is no better than the legacy format -- it
 * isn't encrypted at all -- so it needs the same migration re-save). */
void load_secret(const char *raw, char *plain_out, size_t plain_cap,
                         char *preserved_out, size_t preserved_cap,
                         int *out_migrated, size_t tmp_cap)
{
    plain_out[0] = '\0';
    preserved_out[0] = '\0';

    if (!raw || raw[0] == '\0') {
        return;
    }

    if (crypto_is_dpapi(raw)) {
        char tmp[CFG_STR_MAX * 2 + 2];   /* tmp_cap, at most this, bounds the plaintext */
        if (tmp_cap > sizeof(tmp)) tmp_cap = sizeof(tmp);
        if (crypto_decrypt_dpapi(raw, tmp, tmp_cap) == CRYPTO_OK) {
            field_copy(plain_out, plain_cap, tmp);
        } else {
            preserve_blob_or_drop(raw, preserved_out, preserved_cap);
        }
        secure_zero(tmp, sizeof(tmp));
        return;
    }

    if (crypto_is_encrypted(raw)) {
        char tmp[CFG_STR_MAX * 2 + 2];   /* tmp_cap, at most this, bounds the plaintext */
        if (tmp_cap > sizeof(tmp)) tmp_cap = sizeof(tmp);
        if (crypto_decrypt(raw, tmp, tmp_cap) == CRYPTO_OK) {
            field_copy(plain_out, plain_cap, tmp);
            if (out_migrated) *out_migrated = 1;
        } else {
            preserve_blob_or_drop(raw, preserved_out, preserved_cap);
        }
        secure_zero(tmp, sizeof(tmp));
        return;
    }

    /* L: shaped like an encrypted blob this build just doesn't recognise --
     * not a plain password/API key at all -- preserve it verbatim instead
     * of treating it as plaintext (which would re-encrypt it as the "real"
     * secret and lose the original for good on the next save). */
    if (looks_like_unknown_blob(raw)) {
        preserve_blob_or_drop(raw, preserved_out, preserved_cap);
        return;
    }

    /* Not a recognised encrypted-blob prefix at all: a bare (unencrypted)
     * value -- a very old config, or a hand edit. Used as plaintext
     * directly, but flagged for migration (M-3) so the caller re-saves it
     * encrypted rather than leaving it sitting in the clear on disk
     * indefinitely, exactly as a decrypted legacy blob is above. */
    field_copy(plain_out, plain_cap, raw);
    if (out_migrated) *out_migrated = 1;
}

/* Prepare one secret field's JSON string value into `out` (the raw string
 * content only -- the caller writes the surrounding quotes via
 * fprint_json_str()). See the load/save contract above.
 *
 * M-2: when `plain` is non-empty and DPAPI encryption fails, returns the
 * crypto error and leaves `out` untouched instead of falling back to an
 * empty string. The old behaviour -- write "" on encrypt failure -- meant
 * a save (including the automatic migration re-save inside config_load())
 * could silently wipe a password or API key that a moment earlier had
 * decrypted, or was preserved, just fine. config_save() calls this for
 * every secret BEFORE writing anything, and aborts the whole save (config
 * on disk left untouched) if any of them fails -- see there. */
int secret_prepare(const char *plain, const char *preserved,
                           char *out, size_t out_cap)
{
    if (plain[0] != '\0') {
        char enc[CFG_BLOB_MAX];
        int rc = crypto_encrypt_dpapi(plain, enc, sizeof(enc));
        if (rc != CRYPTO_OK) {
            secure_zero(enc, sizeof(enc));
            return rc;
        }
        field_copy(out, out_cap, enc);
        secure_zero(enc, sizeof(enc));
        return CRYPTO_OK;
    }
    if (preserved[0] != '\0') {
        field_copy(out, out_cap, preserved);
        return CRYPTO_OK;
    }
    out[0] = '\0';
    return CRYPTO_OK;
}

/* The speech key is stored bound to its provider: the DPAPI plaintext is
 * "<binding>\n<key>". The part before the first newline is a binding only when
 * something other than CR/LF follows it (and, for the speech-to-text key, when
 * it is a provider id); otherwise the whole value is the key. Returns the key,
 * its length without trailing CR/LF in *key_len and the binding's length in
 * *binding_len. */
static const char *split_bound_key(const char *plain, int stt, size_t *binding_len,
                                   size_t *key_len)
{
    const char *key = plain;
    *binding_len = 0;
    const char *nl = strchr(plain, '\n');
    if (nl && nl[1u + strspn(nl + 1, "\r\n")] != '\0' &&
        (!stt || voice_stt_binding_ok(plain, (size_t)(nl - plain)))) {
        *binding_len = (size_t)(nl - plain);
        key = nl + 1;
    }
    size_t n = strlen(key);
    while (n > 0 && (key[n - 1] == '\r' || key[n - 1] == '\n')) n--;
    *key_len = n;
    return key;
}

/* Copy `len` bytes of `in`, cut to fit, NUL-terminated. */
static void copy_part(char *out, size_t cap, const char *in, size_t len)
{
    if (len >= cap) len = cap - 1u;
    memcpy(out, in, len);
    out[len] = '\0';
}

/* A speech key's stored value: "<key>", or "<binding>\n<key>" (speech-to-text
 * writes the second form only for a key kept for a provider other than the
 * stored one). An encrypted value whose key or binding is too long for its
 * field is kept as the blob it came in, not cut. */
static void load_bound_key(const char *raw, int stt, char *key_out, size_t key_cap,
                           char *for_out, size_t for_cap,
                           char *preserved_out, size_t preserved_cap,
                           int *out_migrated)
{
    char bound[CFG_STR_MAX * 2 + 2];
    int migrated = 0;
    size_t bl = 0, kl = 0;
    load_secret(raw, bound, sizeof(bound), preserved_out, preserved_cap,
                &migrated, sizeof(bound));
    const char *key = split_bound_key(bound, stt, &bl, &kl);
    if ((kl >= key_cap || bl >= for_cap) &&
        (crypto_is_dpapi(raw) || crypto_is_encrypted(raw))) {
        key_out[0] = '\0';
        for_out[0] = '\0';
        preserve_blob_or_drop(raw, preserved_out, preserved_cap);
    } else {
        copy_part(for_out, for_cap, bound, bl);
        copy_part(key_out, key_cap, key, kl);
        if (out_migrated && migrated) *out_migrated = 1;
    }
    secure_zero(bound, sizeof(bound));
}

void load_stt_key(const char *raw, Settings *s, int *out_migrated)
{
    load_bound_key(raw, 1, s->stt_api_key, sizeof(s->stt_api_key),
                   s->stt_api_key_for, sizeof(s->stt_api_key_for),
                   s->stt_api_key_enc_preserved, sizeof(s->stt_api_key_enc_preserved),
                   out_migrated);
}

void load_tts_key(const char *raw, Settings *s, int *out_migrated)
{
    load_bound_key(raw, 0, s->tts_api_key, sizeof(s->tts_api_key),
                   s->tts_api_key_for, sizeof(s->tts_api_key_for),
                   s->tts_api_key_enc_preserved, sizeof(s->tts_api_key_enc_preserved),
                   out_migrated);
}

/* The key is written plain while it belongs to the stored provider, so an older
 * version reads it. */
int stt_secret_prepare(const Settings *s, char *out, size_t out_cap)
{
    if (s->stt_api_key[0] == '\0' || s->stt_api_key_for[0] == '\0' ||
        strcmp(s->stt_api_key_for, s->voice_stt_provider) == 0)
        return secret_prepare(s->stt_api_key, s->stt_api_key_enc_preserved, out, out_cap);
    char bound[CFG_STR_MAX * 2 + 2];
    (void)snprintf(bound, sizeof(bound), "%s\n%s", s->stt_api_key_for, s->stt_api_key);
    int rc = secret_prepare(bound, s->stt_api_key_enc_preserved, out, out_cap);
    secure_zero(bound, sizeof(bound));
    return rc;
}

/* secret_prepare() for the speech key: encrypts "<binding>\n<key>" through a
 * stack buffer that is wiped. An empty key stores nothing new (the preserved
 * blob, if any, is written back).
 *
 * Blob budget: the longest plaintext is 255 + 1 + 255 = 511 bytes (512 after
 * AES-CBC padding). A Win10/11 DPAPI blob with the "Nutshell secret"
 * description is about 756 raw bytes, 1,009 in base64, plus the 10-byte
 * "$dpapi$v1$" prefix: about 1,019 of CFG_BLOB_MAX's 1,024. Widening
 * tts_api_key or tts_api_key_for needs CFG_BLOB_MAX raised. */
int tts_secret_prepare(const Settings *s, char *out, size_t out_cap)
{
    if (s->tts_api_key[0] == '\0')
        return secret_prepare("", s->tts_api_key_enc_preserved, out, out_cap);
    char bound[CFG_STR_MAX * 2 + 2];
    (void)snprintf(bound, sizeof(bound), "%s\n%s", s->tts_api_key_for, s->tts_api_key);
    int rc = secret_prepare(bound, s->tts_api_key_enc_preserved, out, out_cap);
    secure_zero(bound, sizeof(bound));
    return rc;
}

void config_wipe_secrets(Settings *s)
{
    if (!s) return;
    secure_zero(s->ai_api_key, sizeof(s->ai_api_key));
    secure_zero(s->stt_api_key, sizeof(s->stt_api_key));
    secure_zero(s->stt_api_key_for, sizeof(s->stt_api_key_for));
    secure_zero(s->tts_api_key, sizeof(s->tts_api_key));
    secure_zero(s->tts_api_key_for, sizeof(s->tts_api_key_for));
}

/* ---- Secret-field helpers (public; see config.h) --------------------- */

void config_secret_drop_stale_preserved(const char *plain, char *preserved,
                                         size_t preserved_cap)
{
    if (plain && plain[0] != '\0' && preserved && preserved_cap > 0u) {
        preserved[0] = '\0';
    }
}
