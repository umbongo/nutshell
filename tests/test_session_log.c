/* tests/test_session_log.c -- the session log: escape sequences cut between two
 * reads, and writes that fail (src/core/session_log.c). */
#include "test_framework.h"
#include "telnet_session.h"
#include "session_log.h"
#include "term.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Every shape the stripper handles, with no telnet IAC (0xFF) byte: CSI, OSC
 * ended by BEL and by ST, two-byte escapes, DCS (kept as today), NUL, C1,
 * UTF-8, CR LF, and a lone ESC at the end. */
static const char k_sample[] =
    "a\x1b[31mred\x1b[0m ok\x1b]0;title\x07 end\r\n"
    "\x1b]2;other\x1b\\x\x1b" "My\x1b(Bz\x1bPdcs\x1b\\w"
    "n\0n c\x9b" "1m u\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80\x1b[?1049h!\x1b";
#define SAMPLE_LEN (sizeof(k_sample) - 1u)

static TnSession *mk_session(void)
{
    TnSessionOpts o;
    memset(&o, 0, sizeof(o));
    o.username = "";
    o.password = "";
    o.cols = 80;
    o.rows = 24;
    return tn_session_new(&o);
}

static size_t read_all(const char *path, char *out, size_t cap)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(out, 1u, cap, f);
    fclose(f);
    return n;
}

/* Feed the sample through tn_session_rx() into a fresh log file, cut after
 * each of the given chunk lengths (the last chunk takes what is left), and
 * return what the file holds. */
static size_t log_of_chunks(const char *path, const size_t *cuts, size_t ncuts,
                            char *out, size_t cap)
{
    TnSession *s = mk_session();
    Terminal *t = term_init(24, 80, 100);
    remove(path);
    FILE *log = test_fopen_private(path);
    size_t n = 0;
    if (s && t && log) {
        size_t at = 0;
        for (size_t i = 0; i <= ncuts && at < SAMPLE_LEN; i++) {
            size_t len = (i < ncuts) ? cuts[i] : SAMPLE_LEN - at;
            if (len > SAMPLE_LEN - at) len = SAMPLE_LEN - at;
            tn_session_rx(s, t, log, (const unsigned char *)k_sample + at, len, 0);
            at += len;
        }
    }
    if (log) {
        fclose(log);
        n = read_all(path, out, cap);
    }
    if (t) term_free(t);
    tn_session_free(s);
    remove(path);
    return n;
}

int test_session_log_split_at_every_byte(void)
{
    TEST_BEGIN();
    char path[512];
    snprintf(path, sizeof(path), "%s", TEST_TMP("session_log_split.txt"));
    char whole[512], cut[512];
    size_t wn = log_of_chunks(path, NULL, 0, whole, sizeof(whole));
    ASSERT_TRUE(wn > 0u);
    size_t bad = 0;
    for (size_t at = 1; at < SAMPLE_LEN; at++) {
        size_t n = log_of_chunks(path, &at, 1, cut, sizeof(cut));
        if (n != wn || memcmp(cut, whole, wn) != 0) {
            if (bad == 0)
                printf("  first wrong split after byte %zu: \"%.*s\"\n", at, (int)n, cut);
            bad++;
        }
    }
    ASSERT_EQ(bad, 0u);
    TEST_END();
}

int test_session_log_random_chunks(void)
{
    TEST_BEGIN();
    char path[512];
    snprintf(path, sizeof(path), "%s", TEST_TMP("session_log_random.txt"));
    char whole[512], cut[512];
    size_t wn = log_of_chunks(path, NULL, 0, whole, sizeof(whole));
    unsigned seed = 20261229u;      /* fixed: the sweep is the same every run */
    size_t bad = 0;
    for (int run = 0; run < 200; run++) {
        size_t cuts[SAMPLE_LEN];
        for (size_t i = 0; i < SAMPLE_LEN; i++) {
            seed = seed * 1103515245u + 12345u;
            cuts[i] = 1u + (seed >> 16) % 5u;
        }
        size_t n = log_of_chunks(path, cuts, SAMPLE_LEN, cut, sizeof(cut));
        if (n != wn || memcmp(cut, whole, wn) != 0) bad++;
    }
    ASSERT_EQ(bad, 0u);
    TEST_END();
}

/* Stopped and started again: the sequence the first log was in the middle of
 * must not eat the start of the second. */
int test_session_log_restart_starts_clean(void)
{
    TEST_BEGIN();
    char pa[512], pb[512], got[64];
    snprintf(pa, sizeof(pa), "%s", TEST_TMP("session_log_a.txt"));
    snprintf(pb, sizeof(pb), "%s", TEST_TMP("session_log_b.txt"));
    SessionLog sl;
    memset(&sl, 0, sizeof(sl));

    remove(pa);
    FILE *a = test_fopen_private(pa);
    ASSERT_NOT_NULL(a);
    session_log_write(&sl, a, "one\x1b]0;tit", 10);
    fclose(a);

    /* Another file, possibly at the first one's address. */
    remove(pb);
    FILE *b = test_fopen_private(pb);
    ASSERT_NOT_NULL(b);
    session_log_write(&sl, b, "two", 3);
    fclose(b);
    size_t n = read_all(pb, got, sizeof(got));
    ASSERT_EQ(n, 3u);
    ASSERT_TRUE(memcmp(got, "two", 3) == 0);

    /* Output seen while logging is off forgets the state. */
    remove(pb);
    b = test_fopen_private(pb);
    ASSERT_NOT_NULL(b);
    session_log_write(&sl, b, "a\x1b[", 3);
    session_log_write(&sl, NULL, "zz", 2);
    session_log_write(&sl, b, "bc", 2);
    fclose(b);
    n = read_all(pb, got, sizeof(got));
    ASSERT_EQ(n, 3u);
    ASSERT_TRUE(memcmp(got, "abc", 3) == 0);
    remove(pa);
    remove(pb);
    TEST_END();
}

int test_session_log_aside_leaves_the_stream_alone(void)
{
    TEST_BEGIN();
    char path[512], got[64];
    snprintf(path, sizeof(path), "%s", TEST_TMP("session_log_aside.txt"));
    SessionLog sl;
    memset(&sl, 0, sizeof(sl));
    remove(path);
    FILE *f = test_fopen_private(path);
    ASSERT_NOT_NULL(f);
    session_log_write(&sl, f, "a\x1b[3", 4);
    session_log_write_aside(&sl, f, "typed", 5);
    session_log_write(&sl, f, "1mb", 3);
    fclose(f);
    size_t n = read_all(path, got, sizeof(got));
    ASSERT_EQ(n, 7u);
    ASSERT_TRUE(memcmp(got, "atypedb", 7) == 0);
    remove(path);
    TEST_END();
}

/* A CSI or OSC that never ends is given up after ANSI_SEQ_MAX bytes. */
int test_ansi_strip_feed_unterminated_sequence_is_bounded(void)
{
    TEST_BEGIN();
    static const char *const openers[] = { "\x1b]0;", "\x1b[" };
    for (size_t k = 0; k < 2u; k++) {
        AnsiStripper st;
        memset(&st, 0, sizeof(st));
        char out[64];
        size_t n = ansi_strip_feed(&st, out, sizeof(out), openers[k], strlen(openers[k]));
        ASSERT_EQ(n, 0u);
        size_t used = strlen(openers[k]) - 1u;      /* bytes after the ESC */
        for (; used < ANSI_SEQ_MAX; used++) {
            n = ansi_strip_feed(&st, out, sizeof(out), ";", 1u);
            if (n != 0u) break;
        }
        ASSERT_EQ(used, (size_t)ANSI_SEQ_MAX);
        n = ansi_strip_feed(&st, out, sizeof(out), "back", 4u);
        ASSERT_EQ(n, 4u);
        ASSERT_STR_EQ(out, "back");
    }
    TEST_END();
}

/* One that does end within the bound is removed whole, the bound's last byte
 * included. */
int test_ansi_strip_feed_long_sequence_within_bound(void)
{
    TEST_BEGIN();
    static char in[ANSI_SEQ_MAX + 8u];
    static char out[ANSI_SEQ_MAX + 8u];
    in[0] = '\x1b';
    in[1] = ']';
    memset(in + 2, 't', ANSI_SEQ_MAX - 2u);
    in[ANSI_SEQ_MAX] = '\x07';                  /* byte ANSI_SEQ_MAX after ESC */
    memcpy(in + ANSI_SEQ_MAX + 1u, "ok", 2);
    size_t n = ansi_strip(out, sizeof(out), in, ANSI_SEQ_MAX + 3u);
    ASSERT_EQ(n, 2u);
    ASSERT_STR_EQ(out, "ok");
    TEST_END();
}
