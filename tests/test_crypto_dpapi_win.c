/* tests/test_crypto_dpapi_win.c -- the real Windows password encryption
 * (crypto_dpapi.c through crypto.c), which `make test` replaces with a
 * stand-in (tests/fake_dpapi.c). wintest only. */
#include "test_framework.h"
#include "crypto.h"
#include "crypto_dpapi.h"
#include <stdlib.h>
#include <string.h>

#define LONGEST   65536u             /* what crypto_encrypt_dpapi() accepts */
#define BLOB_ROOM (LONGEST * 2u)

static int round_trips(const char *plain)
{
    size_t len = strlen(plain);
    char *enc = (char *)malloc(BLOB_ROOM);
    char *dec = (char *)malloc(len + 1u);
    int ok = enc && dec
          && crypto_encrypt_dpapi(plain, enc, BLOB_ROOM) == CRYPTO_OK
          && crypto_is_dpapi(enc)
          && crypto_decrypt_dpapi(enc, dec, len + 1u) == CRYPTO_OK
          && strcmp(dec, plain) == 0;
    free(enc);
    free(dec);
    return ok;
}

static int all_bytes(const unsigned char *p, size_t n, unsigned char want)
{
    for (size_t i = 0; i < n; i++)
        if (p[i] != want) return 0;
    return 1;
}

int test_dpapi_win_round_trips(void)
{
    TEST_BEGIN();
    crypto_dpapi_set_backend(NULL);
    ASSERT_TRUE(round_trips("x"));
    ASSERT_TRUE(round_trips("correct horse battery staple"));
    ASSERT_TRUE(round_trips("p\xc3\xa4ssw\xc3\xb6rd \xe2\x82\xac \xe5\xaf\x86\xe7\xa0\x81 \xf0\x9f\x94\x91"));

    /* The same secret twice gives two different blobs, neither holding it. */
    char a[1024], b[1024];
    ASSERT_EQ(crypto_encrypt_dpapi("hunter2hunter2", a, sizeof(a)), CRYPTO_OK);
    ASSERT_EQ(crypto_encrypt_dpapi("hunter2hunter2", b, sizeof(b)), CRYPTO_OK);
    ASSERT_TRUE(strcmp(a, b) != 0);
    ASSERT_TRUE(strstr(a, "hunter2") == NULL);

    char *big = (char *)malloc(LONGEST + 2u);
    ASSERT_NOT_NULL(big);
    if (big) {
        memset(big, 'k', LONGEST + 1u);
        big[LONGEST] = '\0';
        ASSERT_TRUE(round_trips(big));
        big[LONGEST] = 'k';
        big[LONGEST + 1u] = '\0';
        char out[64];
        ASSERT_EQ(crypto_encrypt_dpapi(big, out, sizeof(out)), CRYPTO_ERR_ARGS);
        free(big);
    }
    TEST_END();
}

/* Real DPAPI is not asked to protect nothing: an empty secret is refused (the
 * config never encrypts one, it writes the empty string). */
int test_dpapi_win_empty_is_refused(void)
{
    TEST_BEGIN();
    crypto_dpapi_set_backend(NULL);
    char out[64];
    memset(out, 0x5A, sizeof(out));
    ASSERT_EQ(crypto_encrypt_dpapi("", out, sizeof(out)), CRYPTO_ERR_ARGS);
    ASSERT_TRUE(all_bytes((const unsigned char *)out, sizeof(out), 0x5A));
    TEST_END();
}

int test_dpapi_win_damaged_and_truncated_blobs_fail(void)
{
    TEST_BEGIN();
    crypto_dpapi_set_backend(NULL);
    const CryptoDpapiBackend *be = crypto_dpapi_backend();
    const char *secret = "s3cret-value-for-damage";
    unsigned char blob[2048], out[256];
    size_t blob_len = 0, out_len = 0;
    ASSERT_EQ(be->protect((const unsigned char *)secret, strlen(secret),
                          blob, sizeof(blob), &blob_len), CRYPTO_OK);
    ASSERT_TRUE(blob_len > 32u);

    /* One bit changed in the middle and at the end. */
    const size_t at[] = { blob_len / 2u, blob_len - 1u };
    for (size_t i = 0; i < 2u; i++) {
        blob[at[i]] ^= 0x01u;
        memset(out, 0x5A, sizeof(out));
        ASSERT_EQ(be->unprotect(blob, blob_len, out, sizeof(out), &out_len),
                  CRYPTO_ERR_DECRYPT);
        ASSERT_TRUE(all_bytes(out, sizeof(out), 0x5A));
        blob[at[i]] ^= 0x01u;
    }

    /* Cut short. */
    const size_t cut[] = { 1u, blob_len / 2u, blob_len - 1u };
    for (size_t i = 0; i < 3u; i++)
        ASSERT_EQ(be->unprotect(blob, cut[i], out, sizeof(out), &out_len),
                  CRYPTO_ERR_DECRYPT);

    /* The same through the config's text form. */
    char enc[2048], dec[256];
    ASSERT_EQ(crypto_encrypt_dpapi(secret, enc, sizeof(enc)), CRYPTO_OK);
    size_t mid = strlen(CRYPTO_DPAPI_PREFIX) + (strlen(enc) - strlen(CRYPTO_DPAPI_PREFIX)) / 2u;
    char was = enc[mid];
    enc[mid] = (was == 'A') ? 'B' : 'A';
    memset(dec, 0x5A, sizeof(dec));
    ASSERT_TRUE(crypto_decrypt_dpapi(enc, dec, sizeof(dec)) != CRYPTO_OK);
    ASSERT_TRUE(all_bytes((const unsigned char *)dec, sizeof(dec), 0));
    enc[mid] = was;
    enc[strlen(enc) / 2u] = '\0';
    ASSERT_TRUE(crypto_decrypt_dpapi(enc, dec, sizeof(dec)) != CRYPTO_OK);
    ASSERT_TRUE(crypto_decrypt_dpapi(CRYPTO_DPAPI_PREFIX, dec, sizeof(dec)) != CRYPTO_OK);
    ASSERT_TRUE(crypto_decrypt_dpapi(CRYPTO_DPAPI_PREFIX "!!!not-base64!!!",
                                     dec, sizeof(dec)) != CRYPTO_OK);
    TEST_END();
}

/* A decrypted secret longer than the caller's buffer: refused, nothing written
 * past the end, and no part of it left behind. */
int test_dpapi_win_small_buffer_takes_nothing(void)
{
    TEST_BEGIN();
    crypto_dpapi_set_backend(NULL);
    char secret[201];
    memset(secret, 'S', 200u);
    secret[200] = '\0';
    char enc[2048];
    ASSERT_EQ(crypto_encrypt_dpapi(secret, enc, sizeof(enc)), CRYPTO_OK);

    const size_t room[] = { 1u, 16u, 200u };   /* 200: no room for the NUL */
    for (size_t i = 0; i < 3u; i++) {
        unsigned char area[512];
        memset(area, 0xCC, sizeof(area));
        ASSERT_EQ(crypto_decrypt_dpapi(enc, (char *)area, room[i]), CRYPTO_ERR_BUFSIZE);
        ASSERT_TRUE(all_bytes(area, room[i], 0));
        ASSERT_TRUE(all_bytes(area + room[i], sizeof(area) - room[i], 0xCC));
    }
    char exact[201];
    ASSERT_EQ(crypto_decrypt_dpapi(enc, exact, sizeof(exact)), CRYPTO_OK);
    ASSERT_STR_EQ(exact, secret);

    /* Encrypting into too little room. */
    unsigned char small[64];
    memset(small, 0xCC, sizeof(small));
    ASSERT_EQ(crypto_encrypt_dpapi(secret, (char *)small, 16u), CRYPTO_ERR_BUFSIZE);
    ASSERT_TRUE(all_bytes(small, sizeof(small), 0xCC));
    const CryptoDpapiBackend *be = crypto_dpapi_backend();
    size_t n = 0;
    ASSERT_EQ(be->protect((const unsigned char *)secret, 200u, small, 16u, &n),
              CRYPTO_ERR_BUFSIZE);
    ASSERT_TRUE(all_bytes(small, sizeof(small), 0xCC));
    TEST_END();
}
