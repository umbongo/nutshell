/* tests/test_session_log.c -- the session log: escape sequences cut between two
 * reads, and writes that fail (src/core/session_log.c). */
#include "test_framework.h"
#include "telnet_session.h"
#include "session_log.h"
#include "term.h"
#include "fake_dlog.h"
#include "dlog.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Every shape the stripper handles, with no telnet IAC (0xFF) byte: CSI, OSC
 * ended by BEL and by ST, two-byte escapes, escapes with intermediate bytes,
 * DCS, APC, PM and SOS (with a BEL inside, ended by ST, CAN and SUB, and a
 * tmux passthrough), NUL, C1, UTF-8, CR LF, and a lone ESC at the end. */
static const char k_sample[] =
    "a\x1b[31mred\x1b[0m ok\x1b]0;title\x07 end\r\n"
    "\x1b]2;other\x1b\\x\x1b" "My\x1b(Bz\x1bPdcs\x1b\\w"
    "\x1b)0\x1b#8\x1b%G\x1b_apc\x07more\x1b\\\x1b^pm\x18q\x1bXsos\x1a" "r"
    "\x1bPtmux;\x1b\x1b]0;t\x07\x1b\\s"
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
    session_log_write(&sl, a, 0u, "one\x1b]0;tit", 10);
    fclose(a);

    /* Another file, possibly at the first one's address. */
    remove(pb);
    FILE *b = test_fopen_private(pb);
    ASSERT_NOT_NULL(b);
    session_log_write(&sl, b, 0u, "two", 3);
    fclose(b);
    size_t n = read_all(pb, got, sizeof(got));
    ASSERT_EQ(n, 3u);
    ASSERT_TRUE(memcmp(got, "two", 3) == 0);

    /* Output seen while logging is off forgets the state. */
    remove(pb);
    b = test_fopen_private(pb);
    ASSERT_NOT_NULL(b);
    session_log_write(&sl, b, 0u, "a\x1b[", 3);
    session_log_write(&sl, NULL, 0u, "zz", 2);
    session_log_write(&sl, b, 0u, "bc", 2);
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
    session_log_write(&sl, f, 0u, "a\x1b[3", 4);
    session_log_write_aside(&sl, f, 0u, "typed", 5);
    session_log_write(&sl, f, 0u, "1mb", 3);
    fclose(f);
    size_t n = read_all(path, got, sizeof(got));
    ASSERT_EQ(n, 7u);
    ASSERT_TRUE(memcmp(got, "atypedb", 7) == 0);
    remove(path);
    TEST_END();
}

/* The notice (spec: one per log). A stream opened for reading stands in for
 * the disk. */
int test_session_log_notice_due_once_per_log(void)
{
    TEST_BEGIN();
    char path[512];
    snprintf(path, sizeof(path), "%s", TEST_TMP("session_log_notice.txt"));
    remove(path);
    FILE *f = test_fopen_private(path);
    ASSERT_NOT_NULL(f);
    fclose(f);
    f = fopen(path, "rb");
    ASSERT_NOT_NULL(f);
    SessionLog sl;
    memset(&sl, 0, sizeof(sl));
    ASSERT_FALSE(session_log_notice_due(&sl));
    session_log_write(&sl, f, 0u, "one", 3);
    ASSERT_TRUE(session_log_notice_due(&sl));
    ASSERT_TRUE(session_log_errno(&sl) != 0);
    /* Due stays due until the notice has been shown. */
    session_log_write(&sl, f, 0u, "two", 3);
    ASSERT_TRUE(session_log_notice_due(&sl));
    session_log_notice_told(&sl);
    ASSERT_FALSE(session_log_notice_due(&sl));
    session_log_write(&sl, f, 0u, "three", 5);
    session_log_write_aside(&sl, f, 0u, "echo", 4);
    ASSERT_FALSE(session_log_notice_due(&sl));
    ASSERT_TRUE(session_log_failed(&sl));
    /* A newly started log, which may get the old one's FILE and position. */
    session_log_reset(&sl);
    ASSERT_FALSE(session_log_failed(&sl));
    ASSERT_FALSE(session_log_notice_due(&sl));
    session_log_write(&sl, f, 0u, "four", 4);
    ASSERT_TRUE(session_log_notice_due(&sl));
    fclose(f);
    remove(path);
    session_log_reset(NULL);
    session_log_notice_told(NULL);
    ASSERT_FALSE(session_log_notice_due(NULL));
    ASSERT_EQ(session_log_errno(NULL), 0);
    TEST_END();
}

int test_session_log_notice_waits_its_turn(void)
{
    TEST_BEGIN();
    const unsigned long q = SESSION_LOG_NOTICE_QUIET_MS;
    ASSERT_TRUE(session_log_notice_may_show(0, 0, q));
    ASSERT_TRUE(session_log_notice_may_show(0, 0, q * 100u));
    ASSERT_FALSE(session_log_notice_may_show(1, 0, q));      /* app closing */
    ASSERT_FALSE(session_log_notice_may_show(0, 1, q));      /* a dialog is up */
    ASSERT_FALSE(session_log_notice_may_show(0, 0, q - 1u)); /* mid-typing */
    ASSERT_FALSE(session_log_notice_may_show(0, 0, 0u));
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

/* A write that fails (a full disk) is said once per log in the debug log,
 * with nothing of the session and no path, and the caller can read it. A
 * stream opened for reading stands in for the disk. */
int test_session_log_write_failure_is_reported_once(void)
{
    TEST_BEGIN();
    char path[512];
    snprintf(path, sizeof(path), "%s", TEST_TMP("session_log_full.txt"));
    remove(path);
    FILE *f = test_fopen_private(path);
    ASSERT_NOT_NULL(f);
    fclose(f);
    f = fopen(path, "rb");
    ASSERT_NOT_NULL(f);

    fk_reset();
    ASSERT_TRUE(fk_start(0, 0));
    TnSessionOpts o;
    memset(&o, 0, sizeof(o));
    o.cols = 80;
    o.rows = 24;
    o.log_id = 7;
    TnSession *s = tn_session_new(&o);
    Terminal *t = term_init(24, 80, 100);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(t);
    t->log_id = 7;
    ASSERT_FALSE(session_log_failed(&t->log));
    tn_session_rx(s, t, f, (const unsigned char *)"topsecret1", 10, 0);
    tn_session_rx(s, t, f, (const unsigned char *)"topsecret2", 10, 0);
    ASSERT_TRUE(session_log_failed(&t->log));
    (void)dlog_pump();
    const char *text = fk_text(FK_LOG_FILE);
    ASSERT_NOT_NULL(text);
    if (text) {
        ASSERT_EQ(fk_count_lines_containing(text, "log.write.fail"), 1);
        ASSERT_EQ(fk_count_lines_containing(text, "s7 "), 1);
        ASSERT_TRUE(strstr(text, "topsecret") == NULL);
        ASSERT_TRUE(strstr(text, "session_log_full") == NULL);
    }

    /* Another log starts clean. */
    char path2[512];
    snprintf(path2, sizeof(path2), "%s", TEST_TMP("session_log_ok.txt"));
    remove(path2);
    FILE *ok = test_fopen_private(path2);
    ASSERT_NOT_NULL(ok);
    tn_session_rx(s, t, ok, (const unsigned char *)"fine", 4, 0);
    ASSERT_FALSE(session_log_failed(&t->log));
    fclose(ok);

    fclose(f);
    term_free(t);
    tn_session_free(s);
    dlog_shutdown();
    fk_free();
    remove(path);
    remove(path2);
    TEST_END();
}

static int strips_to(const char *in, const char *want)
{
    char out[128];
    size_t n = ansi_strip(out, sizeof(out), in, strlen(in));
    if (n == strlen(want) && memcmp(out, want, n) == 0) return 1;
    printf("  got \"%s\", want \"%s\"\n", out, want);
    return 0;
}

/* ESC, intermediate bytes 0x20-0x2F, a final byte: `tput sgr0` sends ESC ( B. */
int test_ansi_strip_intermediate_escapes(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(strips_to("a\x1b(Bb", "ab"));
    ASSERT_TRUE(strips_to("a\x1b)0b", "ab"));
    ASSERT_TRUE(strips_to("a\x1b#8b", "ab"));
    ASSERT_TRUE(strips_to("a\x1b%Gb", "ab"));
    ASSERT_TRUE(strips_to("a\x1b$(Cb", "ab"));          /* two intermediates */
    ASSERT_TRUE(strips_to("a\x1b(\x18" "b", "ab"));     /* CAN, SUB abort */
    ASSERT_TRUE(strips_to("a\x1b(\x1a" "b", "ab"));
    ASSERT_TRUE(strips_to("a\x1b(\x1b[1mb", "ab"));     /* ESC starts again */
    ASSERT_TRUE(strips_to("a\x1b(\nBb", "a\nb"));       /* a C0 still acts */
    TEST_END();
}

/* As the terminal parser (TERM_STATE_STRING): swallowed up to ESC, CAN or SUB;
 * BEL does not end them. */
int test_ansi_strip_string_sequences(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(strips_to("a\x1bPq#0;1\x1b\\b", "ab"));             /* DCS */
    ASSERT_TRUE(strips_to("a\x1b_Gf=1;xx\x1b\\b", "ab"));           /* APC */
    ASSERT_TRUE(strips_to("a\x1b^private\x1b\\b", "ab"));           /* PM */
    ASSERT_TRUE(strips_to("a\x1bXstring\x1b\\b", "ab"));            /* SOS */
    ASSERT_TRUE(strips_to("a\x1bPone\x07two\r\n\x1b\\b", "ab"));    /* BEL inside */
    ASSERT_TRUE(strips_to("a\x1bPone\x18" "b", "ab"));
    ASSERT_TRUE(strips_to("a\x1b_one\x1a" "b", "ab"));
    ASSERT_TRUE(strips_to("a\x1bPone\x1b[31mb", "ab"));             /* ended by a CSI */
    ASSERT_TRUE(strips_to("a\x1bPtmux;\x1b\x1b]0;t\x07\x1b\\b", "ab"));

    /* One that never ends is given up like a CSI or an OSC. */
    static char in[ANSI_SEQ_MAX + 8u];
    static char out[ANSI_SEQ_MAX + 8u];
    in[0] = '\x1b';
    in[1] = 'P';
    memset(in + 2, 'd', ANSI_SEQ_MAX - 1u);      /* ANSI_SEQ_MAX bytes after ESC */
    memcpy(in + ANSI_SEQ_MAX + 1u, "back", 4);
    size_t n = ansi_strip(out, sizeof(out), in, ANSI_SEQ_MAX + 5u);
    ASSERT_EQ(n, 4u);
    ASSERT_STR_EQ(out, "back");
    TEST_END();
}
