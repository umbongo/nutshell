/* tests/test_cmd_policy.c -- the status line's one policy control, as a model.
 * See docs/superpowers/specs/2026-09-11-status-policy-control-design.md. */
#include "test_framework.h"
#include "cmd_policy.h"
#include <string.h>

/* ---- defaults and clamping -------------------------------------------- */

int test_policy_default_is_read_only_nothing_unattended(void) {
    TEST_BEGIN();
    CmdPolicy p = cmd_policy_default();
    ASSERT_EQ(p.allowed, (int)CMD_READ);
    ASSERT_EQ(p.unattended, POLICY_NONE);
    TEST_END();
}

int test_policy_clamp_normalises_garbage(void) {
    TEST_BEGIN();
    CmdPolicy p;

    /* Ceiling below the scale and above it. */
    p.allowed = -7; p.unattended = POLICY_NONE;
    cmd_policy_clamp(&p);
    ASSERT_EQ(p.allowed, (int)CMD_READ);

    p.allowed = 99; p.unattended = POLICY_NONE;
    cmd_policy_clamp(&p);
    ASSERT_EQ(p.allowed, (int)CMD_CRITICAL);

    /* Unattended below POLICY_NONE. */
    p.allowed = CMD_WRITE; p.unattended = -42;
    cmd_policy_clamp(&p);
    ASSERT_EQ(p.unattended, POLICY_NONE);

    /* The invariant: an inverted pair clamps the unattended marker down,
     * never the ceiling up. */
    p.allowed = CMD_READ; p.unattended = CMD_CRITICAL;
    cmd_policy_clamp(&p);
    ASSERT_EQ(p.allowed, (int)CMD_READ);
    ASSERT_EQ(p.unattended, (int)CMD_READ);

    cmd_policy_clamp(NULL);   /* must not crash */
    TEST_END();
}

/* ---- the setters and the invariant ------------------------------------ */

int test_policy_set_allowed_clamps_and_drags_unattended_down(void) {
    TEST_BEGIN();
    CmdPolicy p = cmd_policy_default();

    cmd_policy_set_allowed(&p, CMD_CRITICAL);
    cmd_policy_set_unattended(&p, CMD_CRITICAL);
    ASSERT_EQ(p.unattended, (int)CMD_CRITICAL);

    /* Lowering the ceiling must take the unattended marker with it. */
    cmd_policy_set_allowed(&p, CMD_SENSITIVE);
    ASSERT_EQ(p.allowed, (int)CMD_SENSITIVE);
    ASSERT_EQ(p.unattended, (int)CMD_SENSITIVE);

    cmd_policy_set_allowed(&p, CMD_READ);
    ASSERT_EQ(p.unattended, (int)CMD_READ);

    /* Out-of-range stops clamp into the scale. */
    cmd_policy_set_allowed(&p, -3);
    ASSERT_EQ(p.allowed, (int)CMD_READ);
    cmd_policy_set_allowed(&p, 17);
    ASSERT_EQ(p.allowed, (int)CMD_CRITICAL);

    cmd_policy_set_allowed(NULL, CMD_WRITE);   /* must not crash */
    TEST_END();
}

int test_policy_set_unattended_never_raises_the_ceiling(void) {
    TEST_BEGIN();
    CmdPolicy p = cmd_policy_default();   /* read / none */

    cmd_policy_set_unattended(&p, CMD_CRITICAL);
    ASSERT_EQ(p.allowed, (int)CMD_READ);      /* ceiling untouched */
    ASSERT_EQ(p.unattended, (int)CMD_READ);   /* request clamped to it */

    cmd_policy_set_allowed(&p, CMD_WRITE);
    cmd_policy_set_unattended(&p, CMD_SENSITIVE);
    ASSERT_EQ(p.unattended, (int)CMD_SENSITIVE);

    cmd_policy_set_unattended(&p, POLICY_NONE);
    ASSERT_EQ(p.unattended, POLICY_NONE);
    ASSERT_EQ(p.allowed, (int)CMD_WRITE);

    cmd_policy_set_unattended(&p, -9);
    ASSERT_EQ(p.unattended, POLICY_NONE);

    cmd_policy_set_unattended(NULL, CMD_READ);  /* must not crash */
    TEST_END();
}

int test_policy_invariant_holds_after_any_sequence(void) {
    TEST_BEGIN();
    /* Every (band, stop) gesture from every reachable policy leaves the
     * invariant intact -- the property the whole control rests on. */
    static const int stops[6] = { -9, POLICY_NONE, 0, 1, 2, 3 };
    for (int a0 = 0; a0 < POLICY_STOP_COUNT; a0++) {
        for (int u0 = POLICY_NONE; u0 <= a0; u0++) {
            for (int i = 0; i < 6; i++) {
                CmdPolicy p; p.allowed = a0; p.unattended = u0;
                cmd_policy_set_allowed(&p, stops[i]);
                if (p.allowed < CMD_READ || p.allowed > CMD_CRITICAL ||
                    p.unattended < POLICY_NONE || p.unattended > p.allowed) {
                    printf("  set_allowed(%d) from {%d,%d} -> {%d,%d}\n",
                           stops[i], a0, u0, p.allowed, p.unattended);
                    _tf_local_fail = 1;
                }
                CmdPolicy q; q.allowed = a0; q.unattended = u0;
                cmd_policy_set_unattended(&q, stops[i]);
                if (q.allowed != a0 || q.unattended < POLICY_NONE ||
                    q.unattended > q.allowed) {
                    printf("  set_unattended(%d) from {%d,%d} -> {%d,%d}\n",
                           stops[i], a0, u0, q.allowed, q.unattended);
                    _tf_local_fail = 1;
                }
            }
        }
    }
    TEST_END();
}

int test_policy_cycles_wrap_through_every_stop(void) {
    TEST_BEGIN();
    CmdPolicy p = cmd_policy_default();

    /* Ceiling: read -> sensitive -> write -> critical -> read. */
    cmd_policy_cycle_allowed(&p); ASSERT_EQ(p.allowed, (int)CMD_SENSITIVE);
    cmd_policy_cycle_allowed(&p); ASSERT_EQ(p.allowed, (int)CMD_WRITE);
    cmd_policy_cycle_allowed(&p); ASSERT_EQ(p.allowed, (int)CMD_CRITICAL);
    cmd_policy_cycle_allowed(&p); ASSERT_EQ(p.allowed, (int)CMD_READ);

    /* Unattended: none -> read -> ... -> allowed -> none. The cycle stops
     * at the ceiling, so at ceiling read it is a two-state toggle. */
    ASSERT_EQ(p.unattended, POLICY_NONE);
    cmd_policy_cycle_unattended(&p); ASSERT_EQ(p.unattended, (int)CMD_READ);
    cmd_policy_cycle_unattended(&p); ASSERT_EQ(p.unattended, POLICY_NONE);

    cmd_policy_set_allowed(&p, CMD_WRITE);
    cmd_policy_cycle_unattended(&p); ASSERT_EQ(p.unattended, (int)CMD_READ);
    cmd_policy_cycle_unattended(&p); ASSERT_EQ(p.unattended, (int)CMD_SENSITIVE);
    cmd_policy_cycle_unattended(&p); ASSERT_EQ(p.unattended, (int)CMD_WRITE);
    cmd_policy_cycle_unattended(&p); ASSERT_EQ(p.unattended, POLICY_NONE);

    cmd_policy_cycle_allowed(NULL);      /* must not crash */
    cmd_policy_cycle_unattended(NULL);
    TEST_END();
}

/* ---- the two decisions ------------------------------------------------- */

int test_policy_blocks_above_the_ceiling(void) {
    TEST_BEGIN();
    /* expected[allowed][worst] -- 1 = blocked */
    static const int expected[4][4] = {
        /* worst:     READ UNK WRITE CRIT */
        /* read     */ { 0, 1, 1, 1 },
        /* sensitive */ { 0, 0, 1, 1 },
        /* write    */ { 0, 0, 0, 1 },
        /* critical */ { 0, 0, 0, 0 }
    };
    for (int a = 0; a < POLICY_STOP_COUNT; a++) {
        for (int w = 0; w < POLICY_STOP_COUNT; w++) {
            CmdPolicy p; p.allowed = a; p.unattended = POLICY_NONE;
            int got = cmd_policy_blocks(p, (CmdSafetyLevel)w);
            if (got != expected[a][w]) {
                printf("  allowed=%d worst=%d: expected %d got %d\n",
                       a, w, expected[a][w], got);
                _tf_local_fail = 1;
            }
        }
    }
    TEST_END();
}

int test_policy_unattended_mask_is_always_a_prefix_set(void) {
    TEST_BEGIN();
    CmdPolicy p;
    p.allowed = CMD_CRITICAL;

    p.unattended = POLICY_NONE;
    ASSERT_EQ((int)cmd_policy_unattended_mask(p), 0);
    p.unattended = CMD_READ;
    ASSERT_EQ((int)cmd_policy_unattended_mask(p), (int)CMD_MASK_OF(CMD_READ));
    p.unattended = CMD_SENSITIVE;
    ASSERT_EQ((int)cmd_policy_unattended_mask(p),
              (int)(CMD_MASK_OF(CMD_READ) | CMD_MASK_OF(CMD_SENSITIVE)));
    p.unattended = CMD_WRITE;
    ASSERT_EQ((int)cmd_policy_unattended_mask(p),
              (int)(CMD_MASK_OF(CMD_READ) | CMD_MASK_OF(CMD_SENSITIVE) |
                    CMD_MASK_OF(CMD_WRITE)));
    p.unattended = CMD_CRITICAL;
    ASSERT_EQ((int)cmd_policy_unattended_mask(p),
              (int)(CMD_MASK_OF(CMD_READ) | CMD_MASK_OF(CMD_SENSITIVE) |
                    CMD_MASK_OF(CMD_WRITE) | CMD_MASK_OF(CMD_CRITICAL)));

    /* An out-of-range marker is clamped, never extrapolated. */
    p.unattended = 99;
    ASSERT_EQ((int)cmd_policy_unattended_mask(p),
              (int)(CMD_MASK_OF(CMD_READ) | CMD_MASK_OF(CMD_SENSITIVE) |
                    CMD_MASK_OF(CMD_WRITE) | CMD_MASK_OF(CMD_CRITICAL)));
    TEST_END();
}

/* The spec's section 3 corollary: because every reachable unattended set is
 * downward-closed, testing the whole segment mask and testing only the worst
 * segment agree -- for all 16 masks and all 5 marker positions. The gate is
 * still written as a set test; this pins the equivalence rather than letting
 * the code assume it. */
int test_policy_mask_gate_equals_worst_segment_gate(void) {
    TEST_BEGIN();
    for (unsigned mask = 0u; mask < 16u; mask++) {
        int worst = -1;
        for (int c = 0; c < POLICY_STOP_COUNT; c++)
            if (mask & CMD_MASK_OF(c)) worst = c;

        for (int u = POLICY_NONE; u < POLICY_STOP_COUNT; u++) {
            CmdPolicy p; p.allowed = CMD_CRITICAL; p.unattended = u;
            int by_mask = cmd_policy_runs_unattended(p, mask);
            int by_worst = (worst >= 0 && worst <= u) ? 1 : 0;
            if (by_mask != by_worst) {
                printf("  mask=0x%X unattended=%d: set test %d, worst test %d\n",
                       mask, u, by_mask, by_worst);
                _tf_local_fail = 1;
            }
        }
    }
    TEST_END();
}

int test_policy_empty_mask_never_runs_unattended(void) {
    TEST_BEGIN();
    CmdPolicy p; p.allowed = CMD_CRITICAL; p.unattended = CMD_CRITICAL;
    ASSERT_EQ(cmd_policy_runs_unattended(p, 0u), 0);
    TEST_END();
}

/* The documented loss (spec section 3): the old "safe + write" mode -- run
 * writes unattended while holding unrecognised commands back -- skips a stop,
 * so no position of the scale reproduces it. If a future change makes it
 * reachable, that is a design change and this test should be the thing that
 * says so. */
int test_policy_cannot_express_read_plus_write_unattended(void) {
    TEST_BEGIN();
    unsigned lost = CMD_MASK_OF(CMD_READ) | CMD_MASK_OF(CMD_WRITE);
    for (int a = 0; a < POLICY_STOP_COUNT; a++) {
        for (int u = POLICY_NONE; u <= a; u++) {
            CmdPolicy p; p.allowed = a; p.unattended = u;
            if (cmd_policy_unattended_mask(p) == lost) {
                printf("  {allowed=%d, unattended=%d} reproduces {READ,WRITE}\n", a, u);
                _tf_local_fail = 1;
            }
            /* And the consequence that matters: a {SENSITIVE, WRITE} pipeline
             * never runs unattended unless SENSITIVE is itself unattended. */
            unsigned mixed = CMD_MASK_OF(CMD_SENSITIVE) | CMD_MASK_OF(CMD_WRITE);
            if (cmd_policy_runs_unattended(p, mixed) && u < CMD_WRITE) {
                printf("  {allowed=%d, unattended=%d} auto-ran a mixed pipeline\n", a, u);
                _tf_local_fail = 1;
            }
        }
    }
    TEST_END();
}

/* ---- tokens ------------------------------------------------------------ */

/* The level was called Unknown before v1.3.57: a config or a chat from then
 * says "unknown", which reads as Sensitive and is never written. */
int test_policy_stop_old_name_unknown_is_read_never_written(void) {
    TEST_BEGIN();
    int stop = 42;
    ASSERT_EQ(cmd_policy_stop_from_name("sensitive", &stop), 1);
    ASSERT_EQ(stop, (int)CMD_SENSITIVE);
    stop = 42;
    ASSERT_EQ(cmd_policy_stop_from_name("unknown", &stop), 1);
    ASSERT_EQ(stop, (int)CMD_SENSITIVE);
    ASSERT_EQ(cmd_policy_stop_from_name("unknown", NULL), 1);
    ASSERT_EQ(cmd_policy_stop_from_name("unknowns", &stop), 0);
    ASSERT_EQ(cmd_policy_stop_from_name("Unknown", &stop), 0);

    static const char *const in[]  = { "unknown/unknown", "unknown/none", "sensitive/unknown",
                                       "unknown/sensitive", "sensitive/sensitive", "critical/unknown" };
    static const char *const out[] = { "sensitive/sensitive", "sensitive/none", "sensitive/sensitive",
                                       "sensitive/sensitive", "sensitive/sensitive", "critical/none" };
    for (size_t i = 0; i < sizeof(in) / sizeof(in[0]); i++) {
        CmdPolicy p;
        char tok[32];
        ASSERT_EQ(cmd_policy_from_token(in[i], &p), 1);
        cmd_policy_to_token(p, tok, sizeof(tok));
        ASSERT_STR_EQ(tok, out[i]);
    }
    for (int k = POLICY_NONE; k < POLICY_STOP_COUNT; k++)
        ASSERT_TRUE(strcmp(cmd_policy_stop_name(k), "unknown") != 0);
    TEST_END();
}

int test_policy_stop_names_and_labels(void) {
    TEST_BEGIN();
    ASSERT_STR_EQ(cmd_policy_stop_name(POLICY_NONE), "none");
    ASSERT_STR_EQ(cmd_policy_stop_name(CMD_READ), "read");
    ASSERT_STR_EQ(cmd_policy_stop_name(CMD_SENSITIVE), "sensitive");
    ASSERT_STR_EQ(cmd_policy_stop_name(CMD_WRITE), "write");
    ASSERT_STR_EQ(cmd_policy_stop_name(CMD_CRITICAL), "critical");
    ASSERT_STR_EQ(cmd_policy_stop_name(-5), "none");
    ASSERT_STR_EQ(cmd_policy_stop_name(4), "none");

    ASSERT_STR_EQ(cmd_policy_stop_label(POLICY_NONE), "Nothing");
    ASSERT_STR_EQ(cmd_policy_stop_label(CMD_READ), "Read");
    ASSERT_STR_EQ(cmd_policy_stop_label(CMD_SENSITIVE), "Sensitive");
    ASSERT_STR_EQ(cmd_policy_stop_label(CMD_WRITE), "Write");
    ASSERT_STR_EQ(cmd_policy_stop_label(CMD_CRITICAL), "Critical");
    ASSERT_STR_EQ(cmd_policy_stop_label(99), "Nothing");

    int stop = 42;
    ASSERT_EQ(cmd_policy_stop_from_name("critical", &stop), 1);
    ASSERT_EQ(stop, (int)CMD_CRITICAL);
    ASSERT_EQ(cmd_policy_stop_from_name("none", &stop), 1);
    ASSERT_EQ(stop, POLICY_NONE);
    ASSERT_EQ(cmd_policy_stop_from_name("safe", &stop), 0);   /* the old token */
    ASSERT_EQ(stop, POLICY_NONE);                             /* left untouched */
    ASSERT_EQ(cmd_policy_stop_from_name("", &stop), 0);
    ASSERT_EQ(cmd_policy_stop_from_name(NULL, &stop), 0);
    ASSERT_EQ(cmd_policy_stop_from_name("read", NULL), 1);
    TEST_END();
}

int test_policy_token_round_trips_every_legal_pair(void) {
    TEST_BEGIN();
    /* Since 2026-10-18 the legal pairs are (a, none) and (a, a): eight of
     * them round-trip exactly. A split pair (none < u < a) still writes and
     * parses, and comes back with the button off. */
    int pairs = 0, kept = 0;
    for (int a = 0; a < POLICY_STOP_COUNT; a++) {
        for (int u = POLICY_NONE; u <= a; u++) {
            CmdPolicy p; p.allowed = a; p.unattended = u;
            char tok[32];
            int n = cmd_policy_to_token(p, tok, sizeof(tok));
            if (n <= 0) { printf("  empty token for {%d,%d}\n", a, u); _tf_local_fail = 1; continue; }

            int want_u = (u == POLICY_NONE || u == a) ? u : POLICY_NONE;
            CmdPolicy back;
            if (!cmd_policy_from_token(tok, &back) ||
                back.allowed != a || back.unattended != want_u) {
                printf("  \"%s\" -> {%d,%d}, expected {%d,%d}\n",
                       tok, back.allowed, back.unattended, a, want_u);
                _tf_local_fail = 1;
            }
            if (back.allowed == a && back.unattended == u) kept++;
            pairs++;
        }
    }
    ASSERT_EQ(pairs, 14);
    ASSERT_EQ(kept, 8);
    TEST_END();
}

int test_policy_token_rejects_and_clamps_bad_input(void) {
    TEST_BEGIN();
    CmdPolicy p;

    /* Inverted pair parses, but clamps down to the ceiling. */
    ASSERT_EQ(cmd_policy_from_token("write/critical", &p), 1);
    ASSERT_EQ(p.allowed, (int)CMD_WRITE);
    ASSERT_EQ(p.unattended, (int)CMD_WRITE);

    /* Garbage of every shape falls back to the default, never to something
     * more permissive. */
    static const char *const bad[] = {
        "", "read", "/read", "read/", "nonsense/read", "read/nonsense",
        "none/none",                       /* the ceiling has no "none" stop */
        "read/read/read", "safe+write", "critical",
        "averyverylongtokenindeed/read"
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        p.allowed = CMD_CRITICAL; p.unattended = CMD_CRITICAL;
        int ok = cmd_policy_from_token(bad[i], &p);
        if (ok != 0 || p.allowed != CMD_READ || p.unattended != POLICY_NONE) {
            printf("  \"%s\" -> ok=%d {%d,%d}\n", bad[i], ok, p.allowed, p.unattended);
            _tf_local_fail = 1;
        }
    }

    ASSERT_EQ(cmd_policy_from_token(NULL, &p), 0);
    ASSERT_EQ(p.allowed, (int)CMD_READ);
    ASSERT_EQ(cmd_policy_from_token("write/read", NULL), 1);   /* must not crash */

    /* A buffer too small truncates rather than overflowing. */
    char tiny[4];
    CmdPolicy q; q.allowed = CMD_CRITICAL; q.unattended = CMD_CRITICAL;
    int n = cmd_policy_to_token(q, tiny, sizeof(tiny));
    ASSERT_TRUE(n < (int)sizeof(tiny));
    ASSERT_EQ(cmd_policy_to_token(q, NULL, 8), 0);
    ASSERT_EQ(cmd_policy_to_token(q, tiny, 0), 0);
    TEST_END();
}

/* ---- wording ----------------------------------------------------------- */

int test_policy_caption_reads_as_a_sentence(void) {
    TEST_BEGIN();
    char buf[96];
    CmdPolicy p = cmd_policy_default();
    cmd_policy_caption(p, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "allowed to Read, nothing runs unattended");

    cmd_policy_set_allowed(&p, CMD_WRITE);
    cmd_policy_set_unattended(&p, CMD_READ);
    cmd_policy_caption(p, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "allowed to Write, Read runs unattended");

    cmd_policy_set_allowed(&p, CMD_CRITICAL);
    cmd_policy_set_unattended(&p, CMD_CRITICAL);
    cmd_policy_caption(p, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "allowed to Critical, Critical runs unattended");

    ASSERT_EQ(cmd_policy_caption(p, NULL, 16), 0);
    ASSERT_EQ(cmd_policy_caption(p, buf, 0), 0);
    TEST_END();
}

/* ---- 2026-10-18: one level plus an Auto-approve switch ----------------- */
/* docs/superpowers/specs/2026-10-18-ai-auto-approve-button-design.md s2:
 * `unattended` is POLICY_NONE or equal to `allowed`. */

int test_policy_clamp_rounds_a_split_down(void) {
    TEST_BEGIN();
    for (int a = 0; a < POLICY_STOP_COUNT; a++) {
        for (int u = POLICY_NONE; u <= a; u++) {
            CmdPolicy p; p.allowed = a; p.unattended = u;
            cmd_policy_clamp(&p);
            int want = (u == POLICY_NONE || u == a) ? u : POLICY_NONE;
            if (p.allowed != a || p.unattended != want) {
                printf("  clamp {%d,%d} -> {%d,%d}, expected {%d,%d}\n",
                       a, u, p.allowed, p.unattended, a, want);
                _tf_local_fail = 1;
            }
        }
    }
    /* from_token goes through clamp, so a split token loads with the
     * button off -- and still parses. */
    CmdPolicy t;
    ASSERT_EQ(cmd_policy_from_token("write/read", &t), 1);
    ASSERT_EQ(t.allowed, (int)CMD_WRITE);
    ASSERT_EQ(t.unattended, POLICY_NONE);
    TEST_END();
}

int test_policy_set_allowed_moves_both_markers_with_auto_on(void) {
    TEST_BEGIN();
    CmdPolicy p = cmd_policy_default();
    cmd_policy_set_auto(&p, 1);                 /* {read, read} */
    cmd_policy_set_allowed(&p, CMD_WRITE);
    ASSERT_EQ(p.allowed, (int)CMD_WRITE);
    ASSERT_EQ(p.unattended, (int)CMD_WRITE);
    cmd_policy_set_allowed(&p, CMD_SENSITIVE);
    ASSERT_EQ(p.allowed, (int)CMD_SENSITIVE);
    ASSERT_EQ(p.unattended, (int)CMD_SENSITIVE);
    cmd_policy_set_allowed(&p, 17);             /* clamps, button follows */
    ASSERT_EQ(p.allowed, (int)CMD_CRITICAL);
    ASSERT_EQ(p.unattended, (int)CMD_CRITICAL);
    cmd_policy_set_allowed(&p, -3);
    ASSERT_EQ(p.allowed, (int)CMD_READ);
    ASSERT_EQ(p.unattended, (int)CMD_READ);
    TEST_END();
}

int test_policy_set_allowed_leaves_auto_off(void) {
    TEST_BEGIN();
    CmdPolicy p = cmd_policy_default();
    cmd_policy_set_allowed(&p, CMD_CRITICAL);
    ASSERT_EQ(p.allowed, (int)CMD_CRITICAL);
    ASSERT_EQ(p.unattended, POLICY_NONE);
    cmd_policy_set_allowed(&p, CMD_SENSITIVE);
    ASSERT_EQ(p.unattended, POLICY_NONE);
    TEST_END();
}

int test_policy_set_allowed_on_a_split_turns_auto_off(void) {
    TEST_BEGIN();
    /* A split that bypassed clamp (only tests can make one) is normalised
     * first, so raising the level never raises the unattended marker. */
    CmdPolicy p; p.allowed = CMD_WRITE; p.unattended = CMD_READ;
    cmd_policy_set_allowed(&p, CMD_CRITICAL);
    ASSERT_EQ(p.allowed, (int)CMD_CRITICAL);
    ASSERT_EQ(p.unattended, POLICY_NONE);
    TEST_END();
}

int test_policy_set_auto_on_and_off(void) {
    TEST_BEGIN();
    CmdPolicy p = cmd_policy_default();
    cmd_policy_set_auto(&p, 1);
    ASSERT_EQ(p.allowed, (int)CMD_READ);
    ASSERT_EQ(p.unattended, (int)CMD_READ);
    ASSERT_EQ(cmd_policy_auto_on(p), 1);
    cmd_policy_set_allowed(&p, CMD_WRITE);
    cmd_policy_set_auto(&p, 0);
    ASSERT_EQ(p.allowed, (int)CMD_WRITE);
    ASSERT_EQ(p.unattended, POLICY_NONE);
    ASSERT_EQ(cmd_policy_auto_on(p), 0);
    /* Garbage is clamped before the switch is applied. */
    p.allowed = 99; p.unattended = -7;
    cmd_policy_set_auto(&p, 1);
    ASSERT_EQ(p.allowed, (int)CMD_CRITICAL);
    ASSERT_EQ(p.unattended, (int)CMD_CRITICAL);
    cmd_policy_set_auto(NULL, 1);               /* must not crash */
    TEST_END();
}

int test_policy_auto_on_reads_a_split_as_off(void) {
    TEST_BEGIN();
    CmdPolicy p;
    p.allowed = CMD_WRITE; p.unattended = CMD_READ;
    ASSERT_EQ(cmd_policy_auto_on(p), 0);
    p.allowed = CMD_WRITE; p.unattended = CMD_WRITE;
    ASSERT_EQ(cmd_policy_auto_on(p), 1);
    p.allowed = CMD_READ; p.unattended = POLICY_NONE;
    ASSERT_EQ(cmd_policy_auto_on(p), 0);
    TEST_END();
}

int test_policy_no_sequence_of_set_allowed_and_set_auto_splits(void) {
    TEST_BEGIN();
    /* Six gestures -- set_allowed(0..3), set_auto(0), set_auto(1) -- in
     * every sequence of four, from each of the eight legal states. */
    int checked = 0;
    for (int a0 = 0; a0 < POLICY_STOP_COUNT; a0++) {
        for (int on0 = 0; on0 < 2; on0++) {
            for (int seq = 0; seq < 6 * 6 * 6 * 6; seq++) {
                CmdPolicy p;
                p.allowed = a0;
                p.unattended = on0 ? a0 : POLICY_NONE;
                int s = seq;
                for (int step = 0; step < 4; step++) {
                    int g = s % 6;
                    s /= 6;
                    if (g < 4) cmd_policy_set_allowed(&p, g);
                    else       cmd_policy_set_auto(&p, g - 4);
                    if (p.unattended != POLICY_NONE && p.unattended != p.allowed) {
                        printf("  start {%d,%d} seq %d step %d -> split {%d,%d}\n",
                               a0, on0, seq, step, p.allowed, p.unattended);
                        _tf_local_fail = 1;
                    }
                }
                checked++;
            }
        }
    }
    ASSERT_EQ(checked, 4 * 2 * 1296);
    TEST_END();
}

int test_policy_needs_confirm_only_when_entering_critical_auto(void) {
    TEST_BEGIN();
    CmdPolicy off_w;  off_w.allowed = CMD_WRITE;    off_w.unattended = POLICY_NONE;
    CmdPolicy on_w;   on_w.allowed  = CMD_WRITE;    on_w.unattended  = CMD_WRITE;
    CmdPolicy off_c;  off_c.allowed = CMD_CRITICAL; off_c.unattended = POLICY_NONE;
    CmdPolicy on_c;   on_c.allowed  = CMD_CRITICAL; on_c.unattended  = CMD_CRITICAL;
    ASSERT_EQ(cmd_policy_needs_confirm(off_c, on_c), 1);  /* button on at Critical */
    ASSERT_EQ(cmd_policy_needs_confirm(on_w, on_c), 1);   /* Critical with button on */
    ASSERT_EQ(cmd_policy_needs_confirm(on_c, on_c), 0);   /* already there */
    ASSERT_EQ(cmd_policy_needs_confirm(off_w, off_c), 0); /* Critical, button off */
    ASSERT_EQ(cmd_policy_needs_confirm(off_w, on_w), 0);  /* button on at Write */
    ASSERT_EQ(cmd_policy_needs_confirm(on_c, off_c), 0);  /* turning it off */
    ASSERT_EQ(cmd_policy_needs_confirm(cmd_policy_default(), on_c), 1);
    TEST_END();
}

int test_policy_status_word_packs_level_and_button(void) {
    TEST_BEGIN();
    CmdPolicy p;
    p.allowed = CMD_WRITE; p.unattended = POLICY_NONE;
    ASSERT_EQ((int)cmd_policy_status_word(p), 0x002);
    p.allowed = CMD_WRITE; p.unattended = CMD_WRITE;
    ASSERT_EQ((int)cmd_policy_status_word(p), 0x102);
    p.allowed = CMD_CRITICAL; p.unattended = CMD_CRITICAL;
    ASSERT_EQ((int)cmd_policy_status_word(p), 0x103);
    p.allowed = CMD_WRITE; p.unattended = CMD_READ;   /* a split reads as off */
    ASSERT_EQ((int)cmd_policy_status_word(p), 0x002);
    TEST_END();
}

int test_policy_attended_keeps_the_ceiling(void) {
    TEST_BEGIN();
    CmdPolicy p; p.allowed = CMD_READ; p.unattended = CMD_READ;
    CmdPolicy a = cmd_policy_attended(p);
    ASSERT_EQ(a.allowed, (int)CMD_READ);
    ASSERT_EQ(a.unattended, POLICY_NONE);
    p.allowed = 99; p.unattended = 99;
    a = cmd_policy_attended(p);
    ASSERT_EQ(a.allowed, (int)CMD_CRITICAL);
    ASSERT_EQ(a.unattended, POLICY_NONE);
    TEST_END();
}

/* ---- 2026-10-18: labels and tooltips ----------------------------------- */

#define TIP_SENSITIVE_FULL "Sensitive: commands that expose secrets, such as cat .env, and commands Nutshell cannot identify, including wrappers such as sh -c or xargs that hide what they run. Click to allow up to this level; Write and Critical stay blocked."
#define TIP_AUTO_SUFFIX  " With Auto-approve on, commands up to this level run without asking."

int test_policy_stop_short_labels(void) {
    TEST_BEGIN();
    ASSERT_STR_EQ(cmd_policy_stop_short(CMD_READ), "R");
    ASSERT_STR_EQ(cmd_policy_stop_short(CMD_SENSITIVE), "S");
    ASSERT_STR_EQ(cmd_policy_stop_short(CMD_WRITE), "W");
    ASSERT_STR_EQ(cmd_policy_stop_short(CMD_CRITICAL), "C");
    ASSERT_STR_EQ(cmd_policy_stop_short(POLICY_NONE), "");
    ASSERT_STR_EQ(cmd_policy_stop_short(4), "");
    TEST_END();
}

int test_policy_auto_label_full_and_compact(void) {
    TEST_BEGIN();
    ASSERT_STR_EQ(cmd_policy_auto_label(0), "Auto-approve");
    ASSERT_STR_EQ(cmd_policy_auto_label(1), "Auto");
    ASSERT_STR_EQ(CMD_POLICY_CONFIRM_TEXT,
        "Run every command the assistant proposes, including ones that can "
        "destroy data or read your passwords and keys, without asking?");
    TEST_END();
}

int test_policy_cell_tip_full_labels_button_off(void) {
    TEST_BEGIN();
    char buf[CMD_POLICY_TIP_MAX];
    cmd_policy_cell_tip(CMD_READ, 0, 0, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Read: commands that only inspect and show no secrets, such as ls or git status. Click to make this the highest level the assistant may run; anything above it is blocked.");
    cmd_policy_cell_tip(CMD_SENSITIVE, 0, 0, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, TIP_SENSITIVE_FULL);
    cmd_policy_cell_tip(CMD_WRITE, 0, 0, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Write: commands that change files or state, such as rm, mv or apt install. Click to allow up to this level; Critical stays blocked.");
    cmd_policy_cell_tip(CMD_CRITICAL, 0, 0, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Critical: commands that can destroy data or the system, such as rm -rf / or mkfs. Click to allow everything. Use with care.");
    TEST_END();
}

int test_policy_cell_tip_compact_and_auto_on(void) {
    TEST_BEGIN();
    static const char *const letters[POLICY_STOP_COUNT] = { "R", "S", "W", "C" };
    /* `want` is twice the tooltip size so the compiler can see that the
     * concatenation of two tip-sized strings never truncates. */
    char full[CMD_POLICY_TIP_MAX], tip[CMD_POLICY_TIP_MAX];
    char want[2 * CMD_POLICY_TIP_MAX + 16];
    for (int k = 0; k < POLICY_STOP_COUNT; k++) {
        cmd_policy_cell_tip(k, 0, 0, full, sizeof(full));

        cmd_policy_cell_tip(k, 1, 0, tip, sizeof(tip));
        snprintf(want, sizeof(want), "%s = %s", letters[k], full);
        ASSERT_STR_EQ(tip, want);

        cmd_policy_cell_tip(k, 0, 1, tip, sizeof(tip));
        snprintf(want, sizeof(want), "%s%s", full, TIP_AUTO_SUFFIX);
        ASSERT_STR_EQ(tip, want);

        cmd_policy_cell_tip(k, 1, 1, tip, sizeof(tip));
        snprintf(want, sizeof(want), "%s = %s%s", letters[k], full, TIP_AUTO_SUFFIX);
        ASSERT_STR_EQ(tip, want);
    }
    cmd_policy_cell_tip(CMD_SENSITIVE, 1, 1, tip, sizeof(tip));
    ASSERT_STR_EQ(tip, "S = " TIP_SENSITIVE_FULL TIP_AUTO_SUFFIX);
    TEST_END();
}

int test_policy_auto_tip_off_and_on(void) {
    TEST_BEGIN();
    char buf[CMD_POLICY_TIP_MAX];
    cmd_policy_auto_tip(0, CMD_WRITE, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Auto-approve: off. Click to run commands up to the Write level, including ones that show secrets, without asking. Anything above Write stays blocked.");
    cmd_policy_auto_tip(1, CMD_WRITE, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Auto-approve: on. Commands up to Write, including ones that show secrets, run without asking; anything above is blocked, and commands proposed with it wait for your approval. Keep this tab shown: commands proposed while it is hidden wait for your approval. Click to turn off.");
    cmd_policy_auto_tip(0, CMD_READ, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Auto-approve: off. Click to run commands up to the Read level without asking. Anything above Read stays blocked.");
    TEST_END();
}

/* Review Focus 4: the longest tip (compact Sensitive with the Auto-approve
 * suffix) must fit ai_chat.c's tooltip buffer whole. */
int test_policy_tips_fit_the_tooltip_buffer(void) {
    TEST_BEGIN();
    char buf[CMD_POLICY_TIP_MAX];
    for (int k = 0; k < POLICY_STOP_COUNT; k++) {
        for (int compact = 0; compact < 2; compact++) {
            for (int on = 0; on < 2; on++) {
                int n = cmd_policy_cell_tip(k, compact, on, buf, sizeof(buf));
                if (n <= 0 || n >= CMD_POLICY_TIP_MAX - 1 || buf[n - 1] != '.') {
                    printf("  cell tip k=%d compact=%d on=%d: n=%d\n", k, compact, on, n);
                    _tf_local_fail = 1;
                }
            }
        }
        for (int on = 0; on < 2; on++) {
            int n = cmd_policy_auto_tip(on, k, buf, sizeof(buf));
            if (n <= 0 || n >= CMD_POLICY_TIP_MAX - 1 || buf[n - 1] != '.') {
                printf("  auto tip on=%d level=%d: n=%d\n", on, k, n);
                _tf_local_fail = 1;
            }
        }
    }
    TEST_END();
}

int test_policy_tips_reject_out_of_range_and_null(void) {
    TEST_BEGIN();
    char buf[CMD_POLICY_TIP_MAX];
    buf[0] = 'x';
    ASSERT_EQ(cmd_policy_cell_tip(POLICY_NONE, 0, 0, buf, sizeof(buf)), 0);
    ASSERT_STR_EQ(buf, "");
    ASSERT_EQ(cmd_policy_cell_tip(4, 0, 0, buf, sizeof(buf)), 0);
    ASSERT_EQ(cmd_policy_cell_tip(CMD_READ, 0, 0, NULL, 16), 0);
    ASSERT_EQ(cmd_policy_cell_tip(CMD_READ, 0, 0, buf, 0), 0);
    ASSERT_EQ(cmd_policy_auto_tip(1, CMD_READ, NULL, 16), 0);
    ASSERT_EQ(cmd_policy_auto_tip(1, CMD_READ, buf, 0), 0);
    /* An out-of-range level is clamped, never printed as "Nothing". */
    cmd_policy_auto_tip(0, 99, buf, sizeof(buf));
    ASSERT_TRUE(strstr(buf, "Critical") != NULL);
    cmd_policy_auto_tip(0, -5, buf, sizeof(buf));
    ASSERT_TRUE(strstr(buf, "Read") != NULL);
    TEST_END();
}

int test_policy_secrets_go_by_the_level(void) {
    TEST_BEGIN();
    for (int stop = POLICY_NONE; stop <= CMD_CRITICAL; stop++) {
        CmdPolicy p = cmd_policy_default();
        p.allowed = CMD_CRITICAL;
        p.unattended = stop;
        for (int lvl = CMD_READ; lvl <= CMD_CRITICAL; lvl++) {
            unsigned plain = CMD_MASK_OF(lvl);
            /* the label changes nothing: the level decides */
            ASSERT_EQ(cmd_policy_runs_unattended(p, plain | CMD_MASK_SECRETS),
                      cmd_policy_runs_unattended(p, plain));
            ASSERT_EQ(cmd_policy_runs_unattended(p, plain | CMD_MASK_SECRETS), lvl <= stop);
            /* a UNC path asks at every policy */
            ASSERT_EQ(cmd_policy_runs_unattended(p, plain | CMD_MASK_ASKS), 0);
            ASSERT_EQ(cmd_policy_runs_unattended(p, plain | CMD_MASK_SECRETS | CMD_MASK_ASKS), 0);
        }
        /* no class at all never runs */
        ASSERT_EQ(cmd_policy_runs_unattended(p, CMD_MASK_SECRETS), 0);
        ASSERT_EQ(cmd_policy_runs_unattended(p, 0u), 0);
    }
    TEST_END();
}

/* ---- the held tick's sentence and pulse ---------------------------------- */

int test_policy_held_tick_text_names_each_level(void) {
    TEST_BEGIN();
    char buf[CMD_POLICY_TIP_MAX];
    ASSERT_EQ(cmd_policy_held_tick_text(CMD_SENSITIVE, NULL, buf, sizeof(buf)), (int)strlen(buf));
    ASSERT_STR_EQ(buf, "Sensitive commands aren't allowed yet: click Sensitive below to allow them.");
    cmd_policy_held_tick_text(CMD_WRITE, NULL, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Write commands aren't allowed yet: click Write below to allow them.");
    cmd_policy_held_tick_text(CMD_CRITICAL, NULL, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Critical commands aren't allowed yet: click Critical below to allow them.");
    TEST_END();
}

int test_policy_held_tick_text_variants(void) {
    TEST_BEGIN();
    char buf[CMD_POLICY_TIP_MAX];
    CmdPolicyHeldView v = { 1, 0, 0 };
    cmd_policy_held_tick_text(CMD_CRITICAL, &v, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Critical commands aren't allowed yet: click C below to allow them.");
    cmd_policy_held_tick_text(CMD_SENSITIVE, &v, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Sensitive commands aren't allowed yet: click S below to allow them.");
    cmd_policy_held_tick_text(CMD_WRITE, &v, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Write commands aren't allowed yet: click W below to allow them.");
    v.compact = 0; v.clipped = 1;
    cmd_policy_held_tick_text(CMD_CRITICAL, &v, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Critical commands aren't allowed yet: widen this panel and click Critical (C) below.");
    /* Clipped is always compact in practice: it still names the full label. */
    v.compact = 1;
    cmd_policy_held_tick_text(CMD_WRITE, &v, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Write commands aren't allowed yet: widen this panel and click Write (W) below.");
    cmd_policy_held_tick_text(CMD_SENSITIVE, &v, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Sensitive commands aren't allowed yet: widen this panel and click Sensitive (S) below.");
    CmdPolicyHeldView a = { 0, 0, 1 };
    cmd_policy_held_tick_text(CMD_WRITE, &a, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Write commands aren't allowed yet: click Write below to allow them; they'll then run unasked while Auto-approve is on.");
    a.compact = 1;
    cmd_policy_held_tick_text(CMD_SENSITIVE, &a, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Sensitive commands aren't allowed yet: click S below to allow them; they'll then run unasked while Auto-approve is on.");
    a.compact = 0; a.clipped = 1;
    cmd_policy_held_tick_text(CMD_CRITICAL, &a, buf, sizeof(buf));
    ASSERT_STR_EQ(buf, "Critical commands aren't allowed yet: widen this panel and click Critical (C) below; they'll then run unasked while Auto-approve is on.");
    TEST_END();
}

int test_policy_held_tick_text_is_one_sentence(void) {
    TEST_BEGIN();
    char buf[CMD_POLICY_TIP_MAX];
    for (int k = CMD_SENSITIVE; k <= CMD_CRITICAL; k++)
    for (int m = 0; m < 8; m++) {
        CmdPolicyHeldView v = { m & 1, (m >> 1) & 1, (m >> 2) & 1 };
        int n = cmd_policy_held_tick_text(k, &v, buf, sizeof(buf));
        ASSERT_TRUE(n > 0 && n < CMD_POLICY_TIP_MAX);
        ASSERT_EQ(n, (int)strlen(buf));
        ASSERT_EQ(buf[n - 1], '.');
        /* One full stop, at the end; no line breaks. */
        ASSERT_TRUE(strchr(buf, '.') == buf + n - 1);
        ASSERT_EQ(strchr(buf, ';') != NULL, v.auto_on);
        ASSERT_TRUE(strchr(buf, '\n') == NULL);
        ASSERT_TRUE(strstr(buf, "click") != NULL);
        /* It names the key the strip shows: the short label when compact
         * and not clipped, else the full label. */
        char key[60];
        if (v.clipped)   /* the widened strip's key: full label, letter in brackets */
            snprintf(key, sizeof(key), "click %s (%s) below",
                     cmd_policy_stop_label(k), cmd_policy_stop_short(k));
        else
            snprintf(key, sizeof(key), "click %s below",
                     v.compact ? cmd_policy_stop_short(k)
                               : cmd_policy_stop_label(k));
        ASSERT_TRUE(strstr(buf, key) != NULL);
        ASSERT_EQ(strstr(buf, "widen this panel") != NULL, v.clipped);
        ASSERT_EQ(strstr(buf, "Auto-approve is on") != NULL, v.auto_on);
    }
    TEST_END();
}

int test_policy_held_tick_text_none_for_read_and_invalid(void) {
    TEST_BEGIN();
    char buf[CMD_POLICY_TIP_MAX];
    CmdPolicyHeldView v = { 1, 1, 1 };
    int bad[] = { CMD_READ, POLICY_NONE, 4, 99, -7 };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        buf[0] = 'x';
        ASSERT_EQ(cmd_policy_held_tick_text(bad[i], NULL, buf, sizeof(buf)), 0);
        ASSERT_STR_EQ(buf, "");
        buf[0] = 'x';
        ASSERT_EQ(cmd_policy_held_tick_text(bad[i], &v, buf, sizeof(buf)), 0);
        ASSERT_STR_EQ(buf, "");
    }
    ASSERT_EQ(cmd_policy_held_tick_text(CMD_CRITICAL, NULL, NULL, 16), 0);
    ASSERT_EQ(cmd_policy_held_tick_text(CMD_CRITICAL, NULL, buf, 0), 0);
    TEST_END();
}

int test_policy_held_tick_text_truncates(void) {
    TEST_BEGIN();
    char small[16];
    int n = cmd_policy_held_tick_text(CMD_CRITICAL, NULL, small, sizeof(small));
    ASSERT_EQ(n, 15);
    ASSERT_EQ((int)strlen(small), 15);
    ASSERT_TRUE(strncmp(small, "Critical comman", 15) == 0);
    char one[1];
    ASSERT_EQ(cmd_policy_held_tick_text(CMD_WRITE, NULL, one, sizeof(one)), 0);
    ASSERT_EQ(one[0], '\0');
    TEST_END();
}

int test_policy_pulse_glow_two_humps(void) {
    TEST_BEGIN();
    ASSERT_TRUE(CMD_POLICY_PULSE_COUNT == 2 && CMD_POLICY_PULSE_MS == 1200);
    ASSERT_TRUE(cmd_policy_pulse_glow(0) == 0.0);
    ASSERT_TRUE(cmd_policy_pulse_glow(300) > 0.999);    /* first peak */
    ASSERT_TRUE(cmd_policy_pulse_glow(600) < 0.001);    /* between the humps */
    ASSERT_TRUE(cmd_policy_pulse_glow(900) > 0.999);    /* second peak */
    ASSERT_TRUE(cmd_policy_pulse_glow(1199) < 0.01);
    ASSERT_TRUE(cmd_policy_pulse_glow(1200) == 0.0);    /* over */
    ASSERT_TRUE(cmd_policy_pulse_glow(100000UL) == 0.0);
    /* Always within 0..1, and rising into each peak. */
    for (unsigned long t = 0; t < 1300; t += 7) {
        double g = cmd_policy_pulse_glow(t);
        ASSERT_TRUE(g >= 0.0 && g <= 1.0);
    }
    ASSERT_TRUE(cmd_policy_pulse_glow(100) < cmd_policy_pulse_glow(200));
    ASSERT_TRUE(cmd_policy_pulse_glow(200) < cmd_policy_pulse_glow(300));
    TEST_END();
}
