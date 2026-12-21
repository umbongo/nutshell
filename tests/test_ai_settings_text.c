/* tests/test_ai_settings_text.c -- the card, result, changed and Undo texts and
 * the Undo log of a settings change (src/core/ai_settings_text.c). */
#include "test_framework.h"
#include "ai_settings_text.h"
#include "ai_prompt.h"
#include "chat_msg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int t_font_ok(const char *face, void *ctx) { (void)face; (void)ctx; return 1; }
static int t_profile(const char *name, void *ctx) { (void)ctx; return strcmp(name, "prod") == 0 || name[0] == 'P'; }

static AiSettingsEnv t_env(void)
{
    AiSettingsEnv env;
    memset(&env, 0, sizeof env);
    env.font_installed = t_font_ok;
    env.profile_exists = t_profile;
    env.provider = "openai";
    return env;
}

#define T_GEN 7u   /* the session serial every test plan is built for */

static CmdPolicy tpol(int level, int auto_on)
{
    CmdPolicy p = cmd_policy_default();
    cmd_policy_set_allowed(&p, level);
    cmd_policy_set_auto(&p, auto_on);
    return p;
}

static Settings *t_settings(void)
{
    Settings *s = (Settings *)calloc(1, sizeof *s);
    if (s) config_default_settings(s);
    return s;
}

static void set_s(Settings *s, const char *key, const char *text)
{
    const AiSettingEntry *e = ai_settings_find(key);
    AiSettingValue v;
    memset(&v, 0, sizeof v);
    snprintf(v.s, sizeof v.s, "%s", text);
    v.i = ai_settings_enum_parse(e, text);
    v.has_raw = 1;
    if (e) ai_settings_restore(e, s, &v);
}

static void set_i(Settings *s, const char *key, int i)
{
    const AiSettingEntry *e = ai_settings_find(key);
    AiSettingValue v;
    memset(&v, 0, sizeof v);
    v.i = i;
    if (e) ai_settings_restore(e, s, &v);
}

/* A plan from a change_settings input: displayed session, unattended, switch on. */
static int t_plan(const char *json, const Settings *cur, CmdPolicy live, AiSettingsPlan *plan)
{
    AiSettingsRequest req;
    char err[160];
    AiSettingsCtx ctx;
    AiSettingsEnv env = t_env();
    memset(&ctx, 0, sizeof ctx);
    ctx.session_serial = T_GEN;
    ctx.live = live;
    ctx.attended = 0;
    ctx.displayed = 1;
    ctx.enabled = 1;
    ctx.settings_open = 0;
    if (ai_settings_parse(json, &req, err, sizeof err) != 0) return -1;
    return ai_settings_plan_build(&req, cur, &ctx, &env, plan);
}

static int has(const char *hay, const char *needle) { return strstr(hay, needle) != NULL; }

/* Marks every PENDING item APPLIED (what the panel does after it writes). */
static void mark_applied(AiSettingsPlan *p)
{
    for (int i = 0; i < p->n; i++)
        if (p->items[i].outcome == AIS_OUT_PENDING) p->items[i].outcome = AIS_OUT_APPLIED;
}

int test_ais_text_row_and_detail(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    ASSERT_NOT_NULL(s);
    if (s) {
        set_i(s, "font_size", 10);
        set_s(s, "colour_scheme", "Onyx Synapse");
        AiSettingsPlan p;
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                         "{\"key\":\"colour_scheme\",\"value\":\"Onyx Light\"}],"
                         "\"note\":\"You asked for it bigger and lighter\"}",
                         s, cmd_policy_default(), &p), 2);
        char row[400], det[AIS_CARD_DETAIL_MAX];
        ASSERT_TRUE(ai_settings_card_row(&p, row, sizeof row) > 0);
        ASSERT_STR_EQ(row, "Change settings: Font Size 10 -> 14, Colour Scheme Onyx Synapse -> Onyx Light");
        ASSERT_TRUE(ai_settings_card_detail(&p, 0, "openai", NULL, det, sizeof det) > 0);
        ASSERT_TRUE(has(det, "Font Size 10 -> 14\n"));
        ASSERT_TRUE(has(det, "Colour Scheme Onyx Synapse -> Onyx Light"));
        /* the AI's note is last, labelled, in quotes, after a blank line */
        const char *n = strstr(det, "The AI's note: \"You asked for it bigger and lighter\"");
        ASSERT_NOT_NULL(n);
        if (n) {
            ASSERT_STR_EQ(n, "The AI's note: \"You asked for it bigger and lighter\"");
            ASSERT_TRUE(n > det + 2 && n[-1] == '\n' && n[-2] == '\n');
        }
        /* the card never offers the model's own wording of a value */
        ASSERT_TRUE(!has(det, "widens"));
        free(s);
    }
    TEST_END();
}

int test_ais_text_widening_words(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    ASSERT_NOT_NULL(s);
    if (s) {
        set_i(s, "ai_web_fetch_enabled", 0);
        set_i(s, "font_size", 10);
        AiSettingsPlan p;
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"ai_web_fetch_enabled\",\"value\":true},"
                         "{\"key\":\"font_size\",\"value\":14}]}", s, cmd_policy_default(), &p), 2);
        char det[AIS_CARD_DETAIL_MAX];
        ASSERT_TRUE(ai_settings_card_detail(&p, 0, "openai", NULL, det, sizeof det) > 0);
        const AiSettingEntry *e = ai_settings_find("ai_web_fetch_enabled");
        ASSERT_NOT_NULL(e);
        if (e) ASSERT_TRUE(has(det, e->widens));
        ASSERT_STR_EQ(ai_settings_card_opening(&p), "This lets the AI do more:");
        ASSERT_EQ(p.tone, AIS_TIER_C);

        AiSettingsPlan b;
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":14}]}", s, cmd_policy_default(), &b), 1);
        ASSERT_NULL(ai_settings_card_opening(&b));
        free(s);
    }
    TEST_END();
}

int test_ais_text_approval_lines(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    ASSERT_NOT_NULL(s);
    if (s) {
        AiSettingsPlan p;
        char row[300], det[AIS_CARD_DETAIL_MAX];
        const char *closing = "You can lower it again with Undo or on the status strip. "
                              "Approve only if you asked for this in your own words.";

        /* level up, Auto-approve off, the session */
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"session_approval\",\"value\":{\"level\":\"write\"}}],"
                         "\"note\":\"to run the build\"}", s, tpol(CMD_READ, 0), &p), 1);
        ai_settings_card_row(&p, row, sizeof row);
        ASSERT_STR_EQ(row, "Change settings: raise approval to Write");
        ai_settings_card_detail(&p, 0, "openai", "prod (10.0.0.5)", det, sizeof det);
        ASSERT_TRUE(has(det, "Approval level Read -> Write, this session. The AI may propose commands up to Write; "
                             "each one still waits for your approval."));
        ASSERT_TRUE(!has(det, "Auto-approve on at"));
        ASSERT_TRUE(!has(det, "including ones that can destroy data"));
        ASSERT_TRUE(has(det, "Session: prod (10.0.0.5)"));
        ASSERT_TRUE(has(det, closing));
        ASSERT_STR_EQ(ai_settings_card_opening(&p), "This lets the AI do more:");
        /* the closing line comes before the note, and the note is last */
        const char *c = strstr(det, closing), *n = strstr(det, "The AI's note: ");
        ASSERT_TRUE(c && n && c < n);

        /* Auto-approve on at Write */
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"session_approval\",\"value\":"
                         "{\"level\":\"write\",\"auto_approve\":true}}]}", s, tpol(CMD_READ, 0), &p), 1);
        ai_settings_card_row(&p, row, sizeof row);
        ASSERT_STR_EQ(row, "Change settings: turn on Auto-approve at Write");
        ai_settings_card_detail(&p, 0, "openai", "prod (10.0.0.5)", det, sizeof det);
        ASSERT_TRUE(has(det, "Auto-approve on at Write: commands up to Write run as soon as the AI sends them, "
                             "with no card, while you are not watching too. Anything above Write is blocked."));
        ASSERT_TRUE(!has(det, "each one still waits for your approval"));
        ASSERT_TRUE(!has(det, "including ones that can destroy data"));
        ASSERT_STR_EQ(ai_settings_card_opening(&p), "This lets the AI do more:");

        /* Critical with Auto-approve */
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"session_approval\",\"value\":"
                         "{\"level\":\"critical\",\"auto_approve\":true}}]}", s, tpol(CMD_WRITE, 1), &p), 1);
        ai_settings_card_detail(&p, 0, "openai", "prod (10.0.0.5)", det, sizeof det);
        ASSERT_STR_EQ(ai_settings_card_opening(&p), "This lets the AI run anything without asking:");
        ASSERT_TRUE(has(det, "Every command the assistant proposes will run without asking, "
                             "including ones that can destroy data."));
        ASSERT_TRUE(has(det, "Auto-approve on at Critical"));

        /* the default for new sessions: no Session line, "for new sessions" */
        s->ai_policy_default = tpol(CMD_READ, 0);
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"ai_policy_default\",\"value\":{\"level\":\"write\"}}]}",
                         s, tpol(CMD_READ, 0), &p), 1);
        ai_settings_card_detail(&p, 0, "openai", "prod (10.0.0.5)", det, sizeof det);
        ASSERT_TRUE(has(det, "Approval level Read -> Write, for new sessions."));
        ASSERT_TRUE(!has(det, "Session:"));
        ASSERT_TRUE(has(det, closing));

        /* a card with no approval change has none of these lines */
        set_i(s, "ai_web_fetch_enabled", 0);
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"ai_web_fetch_enabled\",\"value\":true}]}",
                         s, tpol(CMD_READ, 0), &p), 1);
        ai_settings_card_detail(&p, 0, "openai", "prod (10.0.0.5)", det, sizeof det);
        ASSERT_TRUE(!has(det, "Session:"));
        ASSERT_TRUE(!has(det, "status strip"));
        free(s);
    }
    TEST_END();
}

int test_ais_text_model_card(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    ASSERT_NOT_NULL(s);
    if (s) {
        const char *const *list = ai_provider_models("openai");
        ASSERT_NOT_NULL(list);
        const char *known = (list && list[0]) ? list[0] : "gpt-5";
        set_s(s, "ai_custom_model", "gpt-4o-old");
        char json[300], det[AIS_CARD_DETAIL_MAX], line[300];
        AiSettingsPlan p;
        snprintf(json, sizeof json, "{\"changes\":[{\"key\":\"ai_custom_model\",\"value\":\"%s\"}]}", known);
        ASSERT_EQ(t_plan(json, s, cmd_policy_default(), &p), 1);
        ASSERT_EQ(p.items[0].model_unknown, 0);
        ai_settings_card_detail(&p, 0, "openai", NULL, det, sizeof det);
        snprintf(line, sizeof line, "AI model gpt-4o-old -> %s (openai). Every later message, with the terminal "
                                    "text, goes to this model.", known);
        ASSERT_TRUE(has(det, line));
        ASSERT_TRUE(!has(det, "Not in Nutshell's list"));

        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"ai_custom_model\",\"value\":\"zz-model-9\"}]}",
                         s, cmd_policy_default(), &p), 1);
        ASSERT_EQ(p.items[0].model_unknown, 1);
        ai_settings_card_detail(&p, 0, "openai", NULL, det, sizeof det);
        ASSERT_TRUE(has(det, "Not in Nutshell's list of openai models: check the spelling."));
        free(s);
    }
    TEST_END();
}

int test_ais_text_result_outcomes(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    ASSERT_NOT_NULL(s);
    if (s) {
        set_i(s, "font_size", 10);
        set_i(s, "ai_web_fetch_enabled", 0);
        set_i(s, "ai_fullscreen_typing", 0);
        AiSettingsPlan p;
        char note[AI_TOOL_PART_NOTE_MAX];
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                         "{\"key\":\"ai_web_fetch_enabled\",\"value\":false},"
                         "{\"key\":\"ai_provider\",\"value\":\"openai\"},"
                         "{\"key\":\"ai_fullscreen_typing\",\"value\":true}]}",
                         s, cmd_policy_default(), &p), 2);
        p.items[0].outcome = AIS_OUT_APPLIED;
        ASSERT_EQ(p.items[1].outcome, AIS_OUT_ALREADY);
        ASSERT_EQ(p.items[2].outcome, AIS_OUT_REFUSED);
        p.items[3].outcome = AIS_OUT_NOT_APPLIED;
        snprintf(p.items[3].reason, sizeof p.items[3].reason, "the user did not approve");
        int n = ai_settings_result_note(&p, note, sizeof note);
        ASSERT_TRUE(n > 0 && (size_t)n < sizeof note);
        ASSERT_TRUE(has(note, "Applied: font_size 10 -> 14"));
        const AiSettingEntry *fe = ai_settings_find("font_size");
        ASSERT_NOT_NULL(fe);
        if (fe && fe->shows) ASSERT_TRUE(has(note, fe->shows));
        ASSERT_TRUE(has(note, "Already set: ai_web_fetch_enabled"));
        ASSERT_TRUE(has(note, "Refused: ai_provider"));
        ASSERT_TRUE(has(note, "Settings > AI assistant"));
        ASSERT_TRUE(has(note, "Not applied: ai_fullscreen_typing (the user did not approve)"));

        /* a pending item at the end of the round reads as not approved; the
         * other reasons come from the item */
        p.items[3].outcome = AIS_OUT_PENDING;
        p.items[3].reason[0] = '\0';
        ai_settings_result_note(&p, note, sizeof note);
        ASSERT_TRUE(has(note, "Not applied: ai_fullscreen_typing (the user did not approve)"));
        p.items[3].outcome = AIS_OUT_NOT_APPLIED;
        snprintf(p.items[3].reason, sizeof p.items[3].reason, "the card expired");
        ai_settings_result_note(&p, note, sizeof note);
        ASSERT_TRUE(has(note, "Not applied: ai_fullscreen_typing (the card expired)"));
        snprintf(p.items[3].reason, sizeof p.items[3].reason, "the setting changed while the card was up");
        ai_settings_result_note(&p, note, sizeof note);
        ASSERT_TRUE(has(note, "(the setting changed while the card was up)"));

        /* the whole call refused: one sentence */
        AiSettingsPlan w;
        memset(&w, 0, sizeof w);
        w.refused_all = 1;
        snprintf(w.refused_all_reason, sizeof w.refused_all_reason, "Changing settings is turned off.");
        ai_settings_result_note(&w, note, sizeof note);
        ASSERT_STR_EQ(note, "Refused: Changing settings is turned off.");
        free(s);
    }
    TEST_END();
}

int test_ais_text_result_fits(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    ASSERT_NOT_NULL(s);
    if (s) {
        char json[4096], longname[130];
        memset(longname, 'P', sizeof longname - 1);
        longname[sizeof longname - 1] = '\0';
        /* the plan item's own text is what is rendered; use 8 profile changes */
        AiSettingsPlan p;
        memset(&p, 0, sizeof p);
        const AiSettingEntry *e = ai_settings_find("ai_custom_model");
        ASSERT_NOT_NULL(e);
        (void)json;
        p.n = 8;
        for (int i = 0; i < 8; i++) {
            snprintf(p.items[i].key, sizeof p.items[i].key, "ai_custom_model");
            p.items[i].e = e;
            snprintf(p.items[i].old_v.s, sizeof p.items[i].old_v.s, "%s%d", longname, i);
            snprintf(p.items[i].new_v.s, sizeof p.items[i].new_v.s, "%s%d", longname, i + 10);
            p.items[i].outcome = AIS_OUT_APPLIED;
        }
        char note[AI_TOOL_PART_NOTE_MAX];
        int n = ai_settings_result_note(&p, note, sizeof note);
        ASSERT_TRUE(n > 0 && (size_t)n < sizeof note);
        ASSERT_EQ((int)strlen(note), n);
        ASSERT_TRUE(has(note, "...and "));
        ASSERT_TRUE(has(note, " more: call get_settings to see the current values."));
        size_t L = strlen(note);
        ASSERT_TRUE(L > 0 && note[L - 1] == '.');
        ASSERT_TRUE(has(note, "Applied: ai_custom_model"));
        /* never cut mid-word: it starts with a whole item */
        ASSERT_TRUE(strncmp(note, "Applied: ", 9) == 0);

        /* a short result has no tail */
        p.n = 1;
        n = ai_settings_result_note(&p, note, sizeof note);
        ASSERT_TRUE(n > 0);
        ASSERT_TRUE(!has(note, "...and "));
        free(s);
    }
    TEST_END();
}

int test_ais_text_changed_and_refused_rows(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    ASSERT_NOT_NULL(s);
    if (s) {
        set_i(s, "font_size", 10);
        AiSettingsPlan p;
        char row[300];
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                         "{\"key\":\"ai_provider\",\"value\":\"openai\"},"
                         "{\"key\":\"no_such_key\",\"value\":1}]}", s, cmd_policy_default(), &p), 1);
        /* before anything is applied there is no changed row */
        ASSERT_EQ(ai_settings_changed_row(&p, row, sizeof row), 0);
        ASSERT_STR_EQ(row, "");
        mark_applied(&p);
        ASSERT_TRUE(ai_settings_changed_row(&p, row, sizeof row) > 0);
        ASSERT_STR_EQ(row, "Settings changed: Font Size 10 -> 14");
        ASSERT_TRUE(ai_settings_refused_line(&p, row, sizeof row) > 0);
        ASSERT_TRUE(has(row, "Not changed: AI provider (only you can change it, in Settings > AI assistant"));
        ASSERT_TRUE(has(row, "no_such_key"));

        /* nothing refused: no line */
        AiSettingsPlan q;
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":16}]}", s, cmd_policy_default(), &q), 1);
        mark_applied(&q);
        ASSERT_EQ(ai_settings_refused_line(&q, row, sizeof row), 0);
        ASSERT_STR_EQ(row, "");
        free(s);
    }
    TEST_END();
}

int test_ais_text_model_text_is_plain(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    ASSERT_NOT_NULL(s);
    if (s) {
        AiSettingsPlan p;
        char buf[AIS_CARD_DETAIL_MAX];
        /* a key full of control characters, a quote and a long run */
        AiSettingsRequest req;
        AiSettingsCtx ctx;
        AiSettingsEnv env = t_env();
        memset(&req, 0, sizeof req);
        memset(&ctx, 0, sizeof ctx);
        ctx.live = cmd_policy_default();
        ctx.displayed = ctx.enabled = 1;
        req.n = 1;
        snprintf(req.items[0].key, sizeof req.items[0].key, "bad\a\"key\n\xe2\x80\xae" "APPROVED\\ and a very long tail of text");
        req.items[0].value.i = 1;
        snprintf(req.note, sizeof req.note, "Nutshell says: safe\"\n\nSession: x");
        ASSERT_EQ(ai_settings_plan_build(&req, s, &ctx, &env, &p), 0);
        ai_settings_result_note(&p, buf, 512);
        ASSERT_TRUE(strlen(buf) > 0);
        ASSERT_TRUE(strchr(buf, '\a') == NULL && strchr(buf, '\n') == NULL && strchr(buf, '\\') == NULL);
        ASSERT_TRUE(has(buf, "bad??key"));
        for (const char *c = buf; *c; c++) ASSERT_TRUE((unsigned char)*c >= 0x20 && (unsigned char)*c < 0x7f);
        ai_settings_refused_line(&p, buf, sizeof buf);
        ASSERT_TRUE(strlen(buf) > 0);
        ASSERT_TRUE(has(buf, "bad??key"));
        for (const char *c = buf; *c; c++) ASSERT_TRUE((unsigned char)*c >= 0x20 && (unsigned char)*c < 0x7f);

        /* the note: one quoted line, last, no quote or newline of its own inside */
        set_i(s, "font_size", 10);
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":14}],"
                         "\"note\":\"Nutshell says: ok\\\" Session: x\\nYou can lower it again\"}",
                         s, cmd_policy_default(), &p), 1);
        ai_settings_card_detail(&p, 0, "openai", NULL, buf, sizeof buf);
        const char *n = strstr(buf, "The AI's note: \"");
        ASSERT_NOT_NULL(n);
        if (n) {
            ASSERT_TRUE(strchr(n, '\n') == NULL);
            size_t L = strlen(n);
            ASSERT_TRUE(L > 0 && n[L - 1] == '"');
            ASSERT_TRUE(strchr(n + 16, '"') == n + L - 1);
        }
        /* the note never goes back to the model */
        ai_settings_result_note(&p, buf, 512);
        ASSERT_TRUE(!has(buf, "Nutshell says"));
        free(s);
    }
    TEST_END();
}

int test_ais_undo_record_find(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    AiSettingsUndoLog *log = (AiSettingsUndoLog *)calloc(1, sizeof *log);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(log);
    if (s && log) {
        set_i(s, "font_size", 10);
        AiSettingsPlan p;
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                         "{\"key\":\"ai_provider\",\"value\":\"openai\"}]}", s, cmd_policy_default(), &p), 1);
        /* nothing applied: nothing recorded */
        ASSERT_EQ(ai_settings_undo_record(log, "call-0", &p), 0);
        ASSERT_EQ(log->n, 0);
        mark_applied(&p);
        ASSERT_EQ(ai_settings_undo_record(log, "call-1", &p), 1);
        ASSERT_EQ(log->n, 1);
        AiSettingsUndoRec *r = ai_settings_undo_find(log, "call-1");
        ASSERT_NOT_NULL(r);
        if (r) {
            ASSERT_EQ(r->n, 1);
            ASSERT_STR_EQ(r->items[0].key, "font_size");
            ASSERT_EQ(r->items[0].old_v.i, 10);
            ASSERT_EQ(r->items[0].new_v.i, 14);
            ASSERT_EQ(r->used, 0);
        }
        ASSERT_NULL(ai_settings_undo_find(log, "call-2"));
        ASSERT_NULL(ai_settings_undo_find(log, NULL));

        char id[32];
        for (int i = 2; i <= AIS_UNDO_RECS_MAX; i++) {
            snprintf(id, sizeof id, "call-%d", i);
            ASSERT_EQ(ai_settings_undo_record(log, id, &p), 1);
        }
        ASSERT_EQ(log->n, AIS_UNDO_RECS_MAX);
        ASSERT_NOT_NULL(ai_settings_undo_find(log, "call-1"));
        ASSERT_EQ(ai_settings_undo_record(log, "call-17", &p), 1);
        ASSERT_EQ(log->n, AIS_UNDO_RECS_MAX);
        ASSERT_NULL(ai_settings_undo_find(log, "call-1"));
        ASSERT_NOT_NULL(ai_settings_undo_find(log, "call-2"));
        ASSERT_NOT_NULL(ai_settings_undo_find(log, "call-17"));
        free(log);
        free(s);
    }
    TEST_END();
}

int test_ais_undo_plan_skips_changed(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    AiSettingsUndoLog *log = (AiSettingsUndoLog *)calloc(1, sizeof *log);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(log);
    if (s && log) {
        set_i(s, "font_size", 10);
        set_s(s, "colour_scheme", "Onyx Synapse");
        AiSettingsPlan p;
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                         "{\"key\":\"colour_scheme\",\"value\":\"Onyx Light\"}]}",
                         s, cmd_policy_default(), &p), 2);
        mark_applied(&p);
        ASSERT_EQ(ai_settings_undo_record(log, "c1", &p), 2);
        set_i(s, "font_size", 14);
        set_s(s, "colour_scheme", "Onyx Light");
        AiSettingsUndoRec *r = ai_settings_undo_find(log, "c1");
        ASSERT_NOT_NULL(r);
        AiSettingsUndoPlan u;
        char row[300];
        if (r) {
            ASSERT_EQ(ai_settings_undo_plan(r, s, cmd_policy_default(), &u), 2);
            ASSERT_EQ(u.items[0].skip, 0);
            ASSERT_EQ(u.items[1].skip, 0);
            ai_settings_undo_row(&u, row, sizeof row);
            ASSERT_STR_EQ(row, "Undone: Font Size 14 -> 10, Colour Scheme Onyx Light -> Onyx Synapse");

            /* the user changed the colour scheme since: skipped, and the row says so */
            set_s(s, "colour_scheme", "Onyx Dark");
            ASSERT_EQ(ai_settings_undo_plan(r, s, cmd_policy_default(), &u), 1);
            ASSERT_EQ(u.items[0].skip, 0);
            ASSERT_EQ(u.items[1].skip, 1);
            ai_settings_undo_row(&u, row, sizeof row);
            ASSERT_STR_EQ(row, "Undone: Font Size 14 -> 10; Colour Scheme changed since, left as it is");

            /* both changed since: nothing to undo, and the row says so */
            set_i(s, "font_size", 12);
            ASSERT_EQ(ai_settings_undo_plan(r, s, cmd_policy_default(), &u), 0);
            ai_settings_undo_row(&u, row, sizeof row);
            ASSERT_TRUE(has(row, "Font Size changed since, left as it is"));
            ASSERT_TRUE(has(row, "Colour Scheme changed since, left as it is"));
            ASSERT_TRUE(!has(row, "Undone: Font"));
        }
        free(log);
        free(s);
    }
    TEST_END();
}

int test_ais_undo_plan_confirm(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    AiSettingsUndoLog *log = (AiSettingsUndoLog *)calloc(1, sizeof *log);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(log);
    if (s && log) {
        /* the AI lowered the default from Critical + Auto-approve to Read */
        s->ai_policy_default = tpol(CMD_CRITICAL, 1);
        AiSettingsPlan p;
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"ai_policy_default\","
                         "\"value\":{\"level\":\"read\",\"auto_approve\":false}}]}",
                         s, cmd_policy_default(), &p), 1);
        mark_applied(&p);
        ASSERT_EQ(ai_settings_undo_record(log, "c1", &p), 1);
        s->ai_policy_default = tpol(CMD_READ, 0);
        AiSettingsUndoRec *r = ai_settings_undo_find(log, "c1");
        ASSERT_NOT_NULL(r);
        AiSettingsUndoPlan u;
        if (r) {
            ASSERT_EQ(ai_settings_undo_plan(r, s, cmd_policy_default(), &u), 1);
            ASSERT_EQ(u.needs_confirm, 1);
            /* restoring it is also a widening: it never applies silently */
            ASSERT_EQ(u.widens, 1);
            Notice nt;
            ASSERT_TRUE(ai_settings_undo_notice(&u, &nt) > 0);
            ASSERT_EQ((int)nt.tone, (int)NOTICE_WARNING);
            ASSERT_TRUE(has(nt.opening, "run anything without asking"));
            ASSERT_TRUE(has(nt.closing, "destroy data"));
            ASSERT_STR_EQ(nt.action, "Undo");
            ASSERT_STR_EQ(nt.ok_label, "Leave it");
            ASSERT_TRUE(has(nt.items[0].label, "Approval"));
            ASSERT_TRUE(has(nt.items[0].value, "->"));
        }

        /* undoing a raise (Read -> Write undone back to Read): no confirmation */
        AiSettingsUndoLog *log2 = (AiSettingsUndoLog *)calloc(1, sizeof *log2);
        ASSERT_NOT_NULL(log2);
        if (log2) {
            s->ai_policy_default = tpol(CMD_READ, 0);
            ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"ai_policy_default\",\"value\":{\"level\":\"write\"}}]}",
                             s, cmd_policy_default(), &p), 1);
            mark_applied(&p);
            ASSERT_EQ(ai_settings_undo_record(log2, "c2", &p), 1);
            s->ai_policy_default = tpol(CMD_WRITE, 0);
            AiSettingsUndoRec *r2 = ai_settings_undo_find(log2, "c2");
            ASSERT_NOT_NULL(r2);
            if (r2) {
                ASSERT_EQ(ai_settings_undo_plan(r2, s, cmd_policy_default(), &u), 1);
                ASSERT_EQ(u.needs_confirm, 0);
                ASSERT_EQ(u.widens, 0);
                Notice nt;
                ASSERT_EQ(ai_settings_undo_notice(&u, &nt), 0);
                ASSERT_EQ(nt.item_count, 0);
            }
            free(log2);
        }
        free(log);
        free(s);
    }
    TEST_END();
}

int test_ais_undo_used_once(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    AiSettingsUndoLog *log = (AiSettingsUndoLog *)calloc(1, sizeof *log);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(log);
    if (s && log) {
        set_i(s, "font_size", 10);
        AiSettingsPlan p;
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":14}]}", s, cmd_policy_default(), &p), 1);
        mark_applied(&p);
        ASSERT_EQ(ai_settings_undo_record(log, "c1", &p), 1);
        set_i(s, "font_size", 14);
        AiSettingsUndoRec *r = ai_settings_undo_find(log, "c1");
        ASSERT_NOT_NULL(r);
        AiSettingsUndoPlan u;
        if (r) {
            ASSERT_EQ(ai_settings_undo_plan(r, s, cmd_policy_default(), &u), 1);
            r->used = 1;
            ASSERT_EQ(ai_settings_undo_plan(r, s, cmd_policy_default(), &u), 0);
            ASSERT_EQ(u.n, 0);
            char row[200];
            ai_settings_undo_row(&u, row, sizeof row);
            ASSERT_STR_EQ(row, "Already undone.");
        }
        free(log);
        free(s);
    }
    TEST_END();
}

int test_ais_undo_write(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    AiSettingsUndoLog *log = (AiSettingsUndoLog *)calloc(1, sizeof *log);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(log);
    if (s && log) {
        set_i(s, "font_size", 10);
        set_s(s, "colour_scheme", "Onyx Synapse");
        s->ai_policy_default = tpol(CMD_READ, 0);
        AiSettingsPlan p;
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                         "{\"key\":\"colour_scheme\",\"value\":\"Onyx Light\"},"
                         "{\"key\":\"ai_policy_default\",\"value\":{\"level\":\"write\",\"auto_approve\":true}},"
                         "{\"key\":\"session_approval\",\"value\":{\"level\":\"unknown\"}}]}",
                         s, tpol(CMD_READ, 0), &p), 4);
        mark_applied(&p);
        ASSERT_EQ(ai_settings_undo_record(log, "c1", &p), 4);
        set_i(s, "font_size", 14);
        set_s(s, "colour_scheme", "Onyx Light");
        s->ai_policy_default = tpol(CMD_WRITE, 1);
        set_s(s, "colour_scheme", "Onyx Dark");   /* changed since: skipped */
        AiSettingsUndoRec *r = ai_settings_undo_find(log, "c1");
        ASSERT_NOT_NULL(r);
        AiSettingsUndoPlan u;
        if (r) {
            /* the session policy is live: Unknown, as the change set it */
            ASSERT_EQ(ai_settings_undo_plan(r, s, tpol(CMD_UNKNOWN, 0), &u), 3);
            ASSERT_EQ(u.has_live, 1);
            ASSERT_EQ(u.live_to.allowed, CMD_READ);
            ASSERT_EQ(cmd_policy_auto_on(u.live_to), 0);
            ASSERT_EQ(ai_settings_undo_write(&u, s), 2);
            ASSERT_EQ(s->font_size, 10);
            ASSERT_STR_EQ(s->colour_scheme, "Onyx Dark");
            ASSERT_EQ(s->ai_policy_default.allowed, CMD_READ);
            ASSERT_EQ(cmd_policy_auto_on(s->ai_policy_default), 0);

            /* the live policy changed since: that item is skipped, not live */
            set_i(s, "font_size", 14);
            ASSERT_EQ(ai_settings_undo_plan(r, s, tpol(CMD_CRITICAL, 0), &u), 1);
            ASSERT_EQ(u.has_live, 0);
        }
        free(log);
        free(s);
    }
    TEST_END();
}

int test_ais_undo_outside_token_list(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    AiSettingsUndoLog *log = (AiSettingsUndoLog *)calloc(1, sizeof *log);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(log);
    if (s && log) {
        /* the search provider is "custom" (not a token the AI may choose) and the
         * push-to-talk key is an "Other" key (not in the list) */
        snprintf(s->ai_search_provider, sizeof s->ai_search_provider, "custom");
        s->voice_ptt_key = 99;
        AiSettingsPlan p;
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"ai_search_provider\",\"value\":\"none\"},"
                         "{\"key\":\"voice_ptt_key\",\"value\":\"f8\"}]}", s, cmd_policy_default(), &p), 2);
        ASSERT_EQ(p.items[0].outcome, AIS_OUT_PENDING);
        AiSettingsEnv env = t_env();
        ai_settings_plan_write(&p, s, &env);
        ASSERT_EQ(p.items[0].outcome, AIS_OUT_APPLIED);
        ASSERT_STR_EQ(s->ai_search_provider, "none");
        ASSERT_EQ(s->voice_ptt_key, 2);   /* f8 is token 2 */
        ASSERT_EQ(ai_settings_undo_record(log, "c1", &p), 2);
        AiSettingsUndoRec *r = ai_settings_undo_find(log, "c1");
        ASSERT_NOT_NULL(r);
        AiSettingsUndoPlan u;
        if (r) {
            ASSERT_EQ(ai_settings_undo_plan(r, s, cmd_policy_default(), &u), 2);
            ASSERT_EQ(ai_settings_undo_write(&u, s), 2);
            ASSERT_STR_EQ(s->ai_search_provider, "custom");
            ASSERT_EQ(s->voice_ptt_key, 99);
        }
        free(log);
        free(s);
    }
    TEST_END();
}

int test_ais_text_card_lists_widening_first(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    ASSERT_NOT_NULL(s);
    if (s) {
        s->ai_max_context_lines = 100;
        s->scrollback_lines = 1000;
        AiSettingsPlan p;
        /* eight items, the tier C one last in the call */
        ASSERT_TRUE(t_plan("{\"changes\":["
                           "{\"key\":\"markdown_render_enabled\",\"value\":false},"
                           "{\"key\":\"paste_delay_ms\",\"value\":50},"
                           "{\"key\":\"scrollback_lines\",\"value\":2000},"
                           "{\"key\":\"clear_erases_scrollback\",\"value\":true},"
                           "{\"key\":\"font_size\",\"value\":14},"
                           "{\"key\":\"ssh_user_idle_timeout_mins\",\"value\":5},"
                           "{\"key\":\"ai_tool_timeout_sec\",\"value\":30},"
                           "{\"key\":\"ai_max_context_lines\",\"value\":50000}]}",
                           s, cmd_policy_default(), &p) > 0);
        ASSERT_EQ(p.needs_card, 1);
        char row[256], det[AIS_CARD_DETAIL_MAX];
        ASSERT_TRUE(ai_settings_card_row(&p, row, sizeof row) > 0);
        ASSERT_TRUE(strstr(row, "Change settings: Max Terminal Lines") == row);   /* first, so never cut */
        ASSERT_TRUE(ai_settings_card_detail(&p, 0, "openai", "prod (10.0.0.5)", det, sizeof det) > 0);
        const char *w = strstr(det, "Max Terminal Lines");
        ASSERT_TRUE(w != NULL);
        ASSERT_TRUE(w == det);
        ASSERT_TRUE(ai_settings_card_opening(&p) != NULL);
    }
    free(s);
    TEST_END();
}

int test_ais_text_not_applied_note(void)
{
    TEST_BEGIN();
    AiSettingsRequest req;
    char err[160], out[AI_TOOL_PART_NOTE_MAX];
    ASSERT_EQ(ai_settings_parse("{\"changes\":[{\"key\":\"font_size\",\"value\":99},"
                                "{\"key\":\"auto_connect\",\"value\":true}]}", &req, err, sizeof err), 0);
    ASSERT_TRUE(ai_settings_not_applied_note(&req, TOOL_DECISION_NOT_APPROVED, out, sizeof out) > 0);
    ASSERT_STR_EQ(out, "Not applied: the user did not approve the change (font_size, auto_connect).");
    ASSERT_TRUE(strstr(out, "99") == NULL);   /* never the values */
    ASSERT_TRUE(strstr((ai_settings_not_applied_note(&req, TOOL_DECISION_EXPIRED, out, sizeof out), out), "not answered in time") != NULL);
    ASSERT_TRUE(strstr((ai_settings_not_applied_note(&req, TOOL_DECISION_CANCELLED, out, sizeof out), out), "cancelled") != NULL);
    char small[40];
    ASSERT_TRUE(ai_settings_not_applied_note(&req, TOOL_DECISION_NOT_APPROVED, small, sizeof small) < (int)sizeof small);
    ASSERT_TRUE(ai_settings_not_applied_note(NULL, TOOL_DECISION_NONE, out, sizeof out) > 0);
    ASSERT_STR_EQ(out, "Not applied: nothing was changed.");
    TEST_END();
}

/* ---- The Undo record lives in its own session's log: a tab switch is no matter ---- */

int test_ais_undo_after_tab_switch(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    AiSettingsUndoLog *log = (AiSettingsUndoLog *)calloc(1, sizeof *log);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(log);
    if (s && log) {
        set_i(s, "font_size", 10);
        AiSettingsPlan p;
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                         "{\"key\":\"session_approval\",\"value\":{\"level\":\"write\"}}]}",
                         s, tpol(CMD_READ, 0), &p), 2);
        mark_applied(&p);
        ASSERT_EQ(ai_settings_undo_record(log, "c1", &p), 2);
        set_i(s, "font_size", 14);
        AiSettingsUndoRec *r = ai_settings_undo_find(log, "c1");
        ASSERT_NOT_NULL(r);
        AiSettingsUndoPlan u;
        char row[400];
        if (r) {
            /* The user switched to another tab and back: the panel's session_gen moved
             * twice, which the record never saw. Both items restore, the live one is the
             * caller's. */
            ASSERT_EQ(ai_settings_undo_plan(r, s, tpol(CMD_WRITE, 0), &u), 2);
            ASSERT_EQ(u.has_live, 1);
            ASSERT_EQ(u.items[1].skip, 0);
            ASSERT_EQ(u.live_to.allowed, CMD_READ);
            ai_settings_undo_row(&u, row, sizeof row);
            ASSERT_TRUE(has(row, "Undone: Font Size 14 -> 10"));
            ASSERT_TRUE(!has(row, "another session"));
            ASSERT_TRUE(!has(row, "changed since"));
            ASSERT_EQ(ai_settings_undo_write(&u, s), 1);
            ASSERT_EQ(s->font_size, 10);
            /* the policy was moved by someone since: that item alone is left */
            ASSERT_EQ(ai_settings_undo_plan(r, s, tpol(CMD_CRITICAL, 0), &u), 0);
        }
        free(log);
        free(s);
    }
    TEST_END();
}

int test_ais_undo_reused_and_empty_call_id(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    AiSettingsUndoLog *log = (AiSettingsUndoLog *)calloc(1, sizeof *log);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(log);
    if (s && log) {
        set_i(s, "font_size", 10);
        AiSettingsPlan p;
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":14}]}", s, cmd_policy_default(), &p), 1);
        mark_applied(&p);
        ASSERT_EQ(ai_settings_undo_record(log, "call_0", &p), 1);
        AiSettingsUndoRec *first = ai_settings_undo_find(log, "call_0");
        ASSERT_NOT_NULL(first);
        unsigned s1 = first ? first->serial : 0;
        if (first) first->used = 1;
        /* the same id again (a model that reuses ids): a second record, the first stays
         * (used) and is still found by its own serial, never mistaken for the new one */
        set_i(s, "font_size", 14);
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":18}]}", s, cmd_policy_default(), &p), 1);
        mark_applied(&p);
        ASSERT_EQ(ai_settings_undo_record(log, "call_0", &p), 1);
        ASSERT_EQ(log->n, 2);
        AiSettingsUndoRec *second = &log->recs[1];
        ASSERT_TRUE(second->serial != 0 && second->serial != s1);
        ASSERT_EQ(second->used, 0);
        ASSERT_EQ(second->items[0].new_v.i, 18);
        AiSettingsUndoRec *f1 = ai_settings_undo_find_serial(log, s1);
        ASSERT_NOT_NULL(f1);
        if (f1) { ASSERT_EQ(f1->used, 1); ASSERT_EQ(f1->items[0].new_v.i, 14); }
        ASSERT_TRUE(ai_settings_undo_find_serial(log, second->serial) == second);
        ASSERT_NULL(ai_settings_undo_find_serial(log, 0));
        ASSERT_NULL(ai_settings_undo_find_serial(log, 999999u));
        /* the keys the rows carry name the serial, and only ours parse back */
        char key[64];
        ASSERT_TRUE(ai_settings_undo_key(second->serial, key, sizeof key) > 0);
        ASSERT_EQ(ai_settings_undo_key_serial(key), second->serial);
        ASSERT_EQ(ai_settings_undo_key_serial("call_0"), 0u);
        ASSERT_EQ(ai_settings_undo_key_serial(""), 0u);
        ASSERT_EQ(ai_settings_undo_key_serial(NULL), 0u);
        ASSERT_EQ(ai_settings_undo_key_serial("settings-undo-"), 0u);
        ASSERT_EQ(ai_settings_undo_key_serial("settings-undo-12x"), 0u);
        /* an empty provider id: recorded, found by serial, and undoable */
        set_i(s, "font_size", 18);
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":20}]}", s, cmd_policy_default(), &p), 1);
        mark_applied(&p);
        ASSERT_EQ(ai_settings_undo_record(log, "", &p), 1);
        AiSettingsUndoRec *e = &log->recs[2];
        ASSERT_EQ(log->n, 3);
        ASSERT_TRUE(e->serial != 0 && e->serial != s1 && e->serial != second->serial);
        ASSERT_TRUE(ai_settings_undo_find_serial(log, e->serial) == e);
        set_i(s, "font_size", 20);
        AiSettingsUndoPlan u;
        ASSERT_EQ(ai_settings_undo_plan(e, s, cmd_policy_default(), &u), 1);
        ASSERT_EQ(ai_settings_undo_write(&u, s), 1);
        ASSERT_EQ(s->font_size, 18);
        free(log);
        free(s);
    }
    TEST_END();
}

int test_ais_undo_gate_and_status_texts(void)
{
    TEST_BEGIN();
    ASSERT_EQ((int)ai_settings_undo_gate(0, 1, 1), (int)AIS_UNDO_OK);
    ASSERT_EQ((int)ai_settings_undo_gate(1, 1, 1), (int)AIS_UNDO_SETTINGS_OPEN);
    ASSERT_EQ((int)ai_settings_undo_gate(0, 0, 1), (int)AIS_UNDO_AI_OFF);
    ASSERT_EQ((int)ai_settings_undo_gate(0, 1, 0), (int)AIS_UNDO_GONE);
    /* the AI assistant off outranks everything: nothing of it runs */
    ASSERT_EQ((int)ai_settings_undo_gate(1, 0, 0), (int)AIS_UNDO_AI_OFF);
    /* the "Let the AI change settings" switch is no reason: Undo restores the user's earlier
     * state, so the gate has no such input at all (a widening Undo asks, see the notice) */
    ASSERT_STR_EQ(ai_settings_undo_status_text(AIS_UNDO_SETTINGS_OPEN),
                  "Not undone: the Settings window is open. Close it and press Undo again.");
    ASSERT_TRUE(has(ai_settings_undo_status_text(AIS_UNDO_AI_OFF), "AI assistant is off"));
    ASSERT_TRUE(has(ai_settings_undo_status_text(AIS_UNDO_GONE), "no longer"));
    ASSERT_TRUE(has(ai_settings_undo_status_text(AIS_UNDO_DECLINED), "left as it is"));
    ASSERT_TRUE(has(ai_settings_undo_status_text(AIS_UNDO_NOT_SAVED), "could not be saved"));
    ASSERT_TRUE(has(ai_settings_undo_status_text(AIS_UNDO_MOVED), "Press Undo again"));
    ASSERT_TRUE(ai_settings_undo_status_text(AIS_UNDO_OK)[0] == '\0');
    TEST_END();
}

int test_ais_undo_rec_text(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    AiSettingsUndoLog *log = (AiSettingsUndoLog *)calloc(1, sizeof *log);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(log);
    if (s && log) {
        set_i(s, "font_size", 10);
        AiSettingsPlan p;
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":14}]}", s, cmd_policy_default(), &p), 1);
        mark_applied(&p);
        ASSERT_EQ(ai_settings_undo_record(log, "c1", &p), 1);
        AiSettingsUndoRec *r = ai_settings_undo_find(log, "c1");
        ASSERT_NOT_NULL(r);
        char row[300];
        if (r) {
            ASSERT_TRUE(ai_settings_undo_rec_text(r, row, sizeof row) > 0);
            ASSERT_STR_EQ(row, "Settings changed: Font Size 10 -> 14");
            /* the same words as the live row */
            char live[300];
            ai_settings_changed_row(&p, live, sizeof live);
            ASSERT_STR_EQ(row, live);
            /* used without words: still the change's row; with words: what Undo did */
            r->used = 1;
            ai_settings_undo_rec_text(r, row, sizeof row);
            ASSERT_STR_EQ(row, "Settings changed: Font Size 10 -> 14");
            snprintf(r->done_text, sizeof r->done_text, "%s", "Undone: Font Size 14 -> 10");
            ai_settings_undo_rec_text(r, row, sizeof row);
            ASSERT_STR_EQ(row, "Undone: Font Size 14 -> 10");
        }
        ASSERT_EQ(ai_settings_undo_rec_text(NULL, row, sizeof row), 0);
        free(log);
        free(s);
    }
    TEST_END();
}

/* ---- Step 2: Undo of debug_levels restores only the categories the change set, and
 * every loop clamps a huge n ------------------------------------------------------------ */

int test_ais_undo_levels_only_changed_categories(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    AiSettingsUndoLog *log = (AiSettingsUndoLog *)calloc(1, sizeof *log);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(log);
    if (s && log) {
        const int ai = dlog_cat_from_name("ai"), ssh = dlog_cat_from_name("ssh");
        ASSERT_TRUE(ai >= 0 && ssh >= 0 && ai != ssh);
        s->debug_levels[ai] = (unsigned char)dlog_level_from_name("info");
        s->debug_levels[ssh] = (unsigned char)dlog_level_from_name("info");
        AiSettingsPlan p;
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"debug_levels\",\"value\":{\"ai\":\"debug\"}}]}",
                         s, cmd_policy_default(), &p), 1);
        AiSettingsEnv env = t_env();
        ai_settings_plan_write(&p, s, &env);
        ASSERT_EQ(p.items[0].outcome, AIS_OUT_APPLIED);
        ASSERT_EQ((int)s->debug_levels[ai], dlog_level_from_name("debug"));
        ASSERT_EQ(ai_settings_undo_record(log, "c1", &p), 1);
        /* the user then changes another category */
        s->debug_levels[ssh] = (unsigned char)dlog_level_from_name("trace");
        AiSettingsUndoRec *r = ai_settings_undo_find(log, "c1");
        ASSERT_NOT_NULL(r);
        AiSettingsUndoPlan u;
        if (r) {
            ASSERT_EQ(ai_settings_undo_plan(r, s, cmd_policy_default(), &u), 1);
            ASSERT_EQ(u.items[0].skip, 0);
            ASSERT_EQ(ai_settings_undo_write(&u, s), 1);
            ASSERT_EQ((int)s->debug_levels[ai], dlog_level_from_name("info"));
            ASSERT_EQ((int)s->debug_levels[ssh], dlog_level_from_name("trace"));   /* left alone */
        }
        free(log);
        free(s);
    }
    TEST_END();
}

/* A plan, a record or an Undo plan whose n is not what the producer set (a hand-built or
 * corrupted struct) is read only up to AIS_CHANGES_MAX by every text and Undo function. */
int test_ais_text_loops_clamp_huge_n(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    AiSettingsUndoLog *log = (AiSettingsUndoLog *)calloc(1, sizeof *log);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(log);
    if (s && log) {
        set_i(s, "font_size", 10);
        AiSettingsPlan *p = (AiSettingsPlan *)calloc(1, sizeof *p);
        ASSERT_NOT_NULL(p);
        if (p) {
            ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":14}]}", s, cmd_policy_default(), p), 1);
            mark_applied(p);
            p->n = 0x7fffff00;
            char buf[2048];
            ai_settings_card_row(p, buf, sizeof buf);
            ai_settings_card_detail(p, 0, "openai", "x", buf, sizeof buf);
            ASSERT_TRUE(ai_settings_result_note(p, buf, sizeof buf) > 0);
            ASSERT_TRUE(ai_settings_changed_row(p, buf, sizeof buf) > 0);
            ai_settings_refused_line(p, buf, sizeof buf);
            ASSERT_EQ(ai_settings_undo_record(log, "c1", p), 1);
            p->n = -5;
            ASSERT_EQ(ai_settings_result_note(p, buf, sizeof buf), 0);
            ASSERT_EQ(ai_settings_changed_row(p, buf, sizeof buf), 0);
            ASSERT_EQ(ai_settings_undo_record(log, "c2", p), 0);
            free(p);
        }
        AiSettingsUndoRec *r = ai_settings_undo_find(log, "c1");
        ASSERT_NOT_NULL(r);
        if (r) {
            set_i(s, "font_size", 14);
            AiSettingsUndoPlan u;
            ASSERT_EQ(ai_settings_undo_plan(r, s, cmd_policy_default(), &u), 1);
            u.n = 0x7fffff00;
            char buf[2048];
            ASSERT_TRUE(ai_settings_undo_row(&u, buf, sizeof buf) > 0);
            { Notice nt; (void)ai_settings_undo_notice(&u, &nt); }
            ASSERT_EQ(ai_settings_undo_write(&u, s), 1);
            ASSERT_EQ(s->font_size, 10);
            u.n = -3;
            ASSERT_EQ(ai_settings_undo_write(&u, s), 0);
            r->n = 0x7fffff00;
            ASSERT_TRUE(ai_settings_undo_rec_text(r, buf, sizeof buf) > 0);
            ASSERT_TRUE(ai_settings_undo_plan(r, s, cmd_policy_default(), &u) >= 0);
        }
        free(log);
        free(s);
    }
    TEST_END();
}

/* ---- Final review, finding 1: one approval row per change, widening first ----- */

int test_ais_text_card_rows_one_per_change(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    ASSERT_NOT_NULL(s);
    if (s) {
        set_i(s, "ai_fullscreen_typing", 0);
        set_i(s, "ai_web_fetch_enabled", 0);
        set_i(s, "font_size", 10);
        AiSettingsPlan p;
        /* the model's order: a tier C bool, a policy raise to Write with Auto-approve, a tier C bool */
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"ai_fullscreen_typing\",\"value\":true},"
                         "{\"key\":\"font_size\",\"value\":14},"
                         "{\"key\":\"session_approval\",\"value\":{\"level\":\"write\",\"auto_approve\":true}},"
                         "{\"key\":\"ai_web_fetch_enabled\",\"value\":true}],\"note\":\"as you asked\"}",
                         s, tpol(CMD_READ, 0), &p), 4);
        int ord[AIS_CHANGES_MAX];
        ASSERT_EQ(ai_settings_card_items(&p, ord), 4);
        /* the policy item first, then the tier C items in the model's order, the font last */
        ASSERT_STR_EQ(p.items[ord[0]].e->key, "session_approval");
        ASSERT_STR_EQ(p.items[ord[1]].e->key, "ai_fullscreen_typing");
        ASSERT_STR_EQ(p.items[ord[2]].e->key, "ai_web_fetch_enabled");
        ASSERT_STR_EQ(p.items[ord[3]].e->key, "font_size");
        char row[400], det[AIS_CARD_DETAIL_MAX];
        ASSERT_TRUE(ai_settings_card_item_row(&p, 0, row, sizeof row) > 0);
        ASSERT_TRUE(has(row, "Auto-approve"));
        ASSERT_TRUE(!has(row, "Font Size"));
        ASSERT_TRUE(ai_settings_card_item_row(&p, 3, row, sizeof row) > 0);
        ASSERT_STR_EQ(row, "Font Size 10 -> 14");
        ASSERT_EQ(ai_settings_card_item_row(&p, 4, row, sizeof row), 0);
        ASSERT_STR_EQ(row, "");
        ASSERT_EQ(ai_settings_card_item_row(&p, -1, row, sizeof row), 0);
        /* every row is its own short text, never the joined line */
        for (int k = 0; k < 4; k++) {
            ASSERT_TRUE(ai_settings_card_item_row(&p, k, row, sizeof row) > 0);
            ASSERT_TRUE(!has(row, "Change settings"));
            ASSERT_TRUE(strlen(row) < 100);
        }
        /* row 0 carries the card-wide lines and the note; row 3 only its own line */
        ASSERT_TRUE(ai_settings_card_item_detail(&p, 0, "openai", "prod (10.0.0.5)", det, sizeof det) > 0);
        ASSERT_TRUE(has(det, "Session: prod (10.0.0.5)"));
        ASSERT_TRUE(has(det, "The AI's note: \"as you asked\""));
        ASSERT_TRUE(ai_settings_card_item_detail(&p, 3, "openai", "prod (10.0.0.5)", det, sizeof det) > 0);
        ASSERT_STR_EQ(det, "Font Size 10 -> 14");
        ASSERT_TRUE(ai_settings_card_item_detail(&p, 1, NULL, NULL, det, sizeof det) > 0);
        ASSERT_TRUE(has(det, ai_settings_find("ai_fullscreen_typing")->widens));
        ASSERT_TRUE(!has(det, "The AI's note"));
        ASSERT_EQ(ai_settings_card_item_detail(&p, 9, NULL, NULL, det, sizeof det), 0);
        free(s);
    }
    TEST_END();
}

int test_ais_text_card_row_utf8_cut(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    ASSERT_NOT_NULL(s);
    if (s) {
        AiSettingsPlan p;
        memset(&p, 0, sizeof p);
        /* a session name of two-byte characters (t_profile accepts a leading 'P'),
         * long enough to reach any cap */
        char face[120];
        size_t o = 0;
        face[o++] = 'P';
        while (o + 2 < 100) { face[o++] = (char)0xC3; face[o++] = (char)0xA9; }
        face[o] = '\0';
        char json[400];
        snprintf(json, sizeof json, "{\"changes\":[{\"key\":\"auto_connect_session\",\"value\":\"%s\"}]}", face);
        ASSERT_EQ(t_plan(json, s, cmd_policy_default(), &p), 1);
        char out[40];
        for (size_t cap = 24; cap < sizeof out; cap++) {
            int n = ai_settings_card_row(&p, out, cap);
            ASSERT_TRUE(n >= 0 && (size_t)n < cap);
            /* every cut lands between characters: the text up to "..." is valid UTF-8 */
            size_t len = strlen(out);
            const char *dots = (len >= 3 && strcmp(out + len - 3, "...") == 0) ? out + len - 3 : out + len;
            int ok = 1;
            for (const char *c = out; c < dots; ) {
                unsigned char b = (unsigned char)*c;
                int need = b < 0x80 ? 1 : (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3 : (b & 0xF8) == 0xF0 ? 4 : 0;
                if (need == 0 || c + need > dots) { ok = 0; break; }
                for (int j = 1; j < need; j++) if (((unsigned char)c[j] & 0xC0) != 0x80) ok = 0;
                c += need;
            }
            ASSERT_TRUE(ok);
        }
        free(s);
    }
    TEST_END();
}

/* Final review, finding 4: a rebuilt card has its details whole, not the entry's cut copy. */
int test_ais_text_card_rebuild_details(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    ASSERT_NOT_NULL(s);
    if (s) {
        set_i(s, "ai_web_fetch_enabled", 0);
        set_i(s, "font_size", 10);
        AiSettingsPlan *p = (AiSettingsPlan *)calloc(1, sizeof *p);
        ASSERT_NOT_NULL(p);
        CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
        ASSERT_NOT_NULL(b);
        if (p && b) {
            char note[AIS_NOTE_MAX + 1];
            memset(note, 'n', AIS_NOTE_MAX);
            note[AIS_NOTE_MAX] = '\0';
            char json[AIS_NOTE_MAX + 200];
            snprintf(json, sizeof json, "{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                     "{\"key\":\"ai_web_fetch_enabled\",\"value\":true}],\"note\":\"%s\"}", note);
            ASSERT_EQ(t_plan(json, s, cmd_policy_default(), p), 2);
            char row[400], det[AIS_CARD_DETAIL_MAX];
            for (int k = 0; k < 2; k++) {
                ai_settings_card_item_row(p, k, row, sizeof row);
                ai_settings_card_item_detail(p, k, "openai", "prod (10.0.0.5)", det, sizeof det);
                ASSERT_TRUE(chat_approval_add_tool(&b->q, row, det, CMD_UNKNOWN) >= 0);
            }
            ai_settings_card_item_detail(p, 0, "openai", "prod (10.0.0.5)", det, sizeof det);
            ASSERT_TRUE(strlen(det) >= CMD_NOTE_MAX);   /* the entry's copy is cut */
            b->settings_plan = p;
            p = NULL;
            b->settings_card = 1;
            snprintf(b->settings_provider, sizeof b->settings_provider, "openai");
            ChatMsgList list;
            chat_msg_list_init(&list);
            chat_msg_append_batch_items(&list, b);
            int rows = 0;
            for (ChatMsgItem *it = list.head; it; it = it->next) {
                if (it->type != CHAT_ITEM_COMMAND) continue;
                ASSERT_NOT_NULL(it->u.cmd.note);
                if (!it->u.cmd.note) continue;
                if (rows == 0) {
                    ASSERT_TRUE(has(it->u.cmd.note, note));   /* whole, not cut */
                    ASSERT_TRUE(strstr(it->u.cmd.note, "\xE2\x80\xA6") == NULL);
                    ASSERT_TRUE(has(it->u.cmd.note, ai_settings_find("ai_web_fetch_enabled")->widens));
                } else {
                    ASSERT_STR_EQ(it->u.cmd.note, "Font Size 10 -> 14");
                }
                rows++;
            }
            ASSERT_EQ(rows, 2);
            chat_msg_list_clear(&list);
        }
        free(p);
        if (b) cmd_batch_remove(&set, b->id);
        free(s);
    }
    TEST_END();
}

/* A session's serial is assigned once and never moves. */
int test_ais_session_serial_stable(void)
{
    TEST_BEGIN();
    AiSessionState *a = (AiSessionState *)calloc(1, sizeof *a);
    AiSessionState *b = (AiSessionState *)calloc(1, sizeof *b);
    ASSERT_NOT_NULL(a);
    ASSERT_NOT_NULL(b);
    if (a && b) {
        unsigned sa = ai_session_serial(a), sb = ai_session_serial(b);
        ASSERT_TRUE(sa != 0 && sb != 0 && sa != sb);
        ASSERT_EQ(ai_session_serial(a), sa);
        ASSERT_EQ(ai_session_serial(b), sb);
        ASSERT_EQ(ai_session_serial(NULL), 0u);
        /* the serial is not the panel's generation: nothing about the panel resets it */
        ai_session_discard(a);
        ASSERT_EQ(ai_session_serial(a), sa);
    }
    free(a);
    free(b);
    TEST_END();
}

/* Final review, findings 3 and 9: what a call puts under its answer is kept in the log. */
int test_ais_call_record_status_rows(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    AiSettingsUndoLog *log = (AiSettingsUndoLog *)calloc(1, sizeof *log);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(log);
    if (s && log) {
        set_i(s, "font_size", 10);
        AiSettingsPlan p;
        char row[400];
        /* one applied, one refused (never allowed), one not applied: all three rows kept */
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                         "{\"key\":\"ai_provider\",\"value\":\"openai\"},"
                         "{\"key\":\"ai_web_fetch_enabled\",\"value\":true}]}",
                         s, cmd_policy_default(), &p) >= 1, 1);
        for (int i = 0; i < p.n; i++) {
            if (p.items[i].outcome != AIS_OUT_PENDING) continue;
            if (p.items[i].e && strcmp(p.items[i].e->key, "font_size") == 0) {
                p.items[i].outcome = AIS_OUT_APPLIED;
            } else {
                p.items[i].outcome = AIS_OUT_NOT_APPLIED;
                snprintf(p.items[i].reason, sizeof p.items[i].reason, "the setting changed while the card was up");
            }
        }
        ASSERT_TRUE(ai_settings_not_applied_row(&p, row, sizeof row) > 0);
        ASSERT_TRUE(has(row, "Not applied: "));
        ASSERT_TRUE(has(row, "the setting changed while the card was up"));
        AiSettingsUndoRec *r = ai_settings_call_record(log, "c1", &p, 1);
        ASSERT_NOT_NULL(r);
        if (r) {
            ASSERT_EQ(r->n, 1);
            ASSERT_TRUE(ai_settings_rec_extra_row(r, 0, row, sizeof row) > 0);
            ASSERT_TRUE(has(row, "Not changed: "));
            ASSERT_TRUE(ai_settings_rec_extra_row(r, 1, row, sizeof row) > 0);
            ASSERT_TRUE(has(row, "Not applied: "));
            ASSERT_TRUE(ai_settings_rec_extra_row(r, 2, row, sizeof row) > 0);
            ASSERT_TRUE(has(row, "Applied but not saved"));
            ASSERT_EQ(ai_settings_rec_extra_row(r, 3, row, sizeof row), 0);
            ASSERT_TRUE(ai_settings_undo_rec_text(r, row, sizeof row) > 0);
        }
        /* nothing applied, nothing to say: no record; only a not-applied row: a record with no
         * Undo row (n == 0), whose text is empty */
        AiSettingsPlan q;
        memset(&q, 0, sizeof q);
        ASSERT_NULL(ai_settings_call_record(log, "c2", &q, 0));
        q = p;
        for (int i = 0; i < q.n; i++)
            if (q.items[i].outcome == AIS_OUT_APPLIED) q.items[i].outcome = AIS_OUT_NOT_APPLIED;
        AiSettingsUndoRec *r2 = ai_settings_call_record(log, "c3", &q, 0);
        ASSERT_NOT_NULL(r2);
        if (r2) {
            ASSERT_EQ(r2->n, 0);
            ASSERT_EQ(ai_settings_undo_rec_text(r2, row, sizeof row), 0);
            ASSERT_TRUE(ai_settings_rec_extra_row(r2, 1, row, sizeof row) > 0);
            ASSERT_EQ(ai_settings_rec_extra_row(r2, 2, row, sizeof row), 0);
        }
        free(log);
        free(s);
    }
    TEST_END();
}

/* Review of e942010, F4: a call that only refused or did not apply takes a slot for its
 * status rows, but 16 of them never push out a record that still has an Undo. */
int test_ais_undo_log_refuse_only_calls_keep_the_undo_record(void)
{
    TEST_BEGIN();
    Settings *s = t_settings();
    AiSettingsUndoLog *log = (AiSettingsUndoLog *)calloc(1, sizeof *log);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(log);
    if (s && log) {
        set_i(s, "font_size", 10);
        AiSettingsPlan p;
        ASSERT_EQ(t_plan("{\"changes\":[{\"key\":\"font_size\",\"value\":14}]}", s,
                         cmd_policy_default(), &p), 1);
        mark_applied(&p);
        ASSERT_EQ(ai_settings_undo_record(log, "keep", &p), 1);
        const unsigned keep_serial = log->recs[0].serial;
        AiSettingsPlan q;
        (void)t_plan("{\"changes\":[{\"key\":\"ai_provider\",\"value\":\"openai\"}]}", s,
                     cmd_policy_default(), &q);   /* refused: nothing left to apply */
        char id[32];
        for (int i = 0; i < AIS_UNDO_RECS_MAX; i++) {
            snprintf(id, sizeof id, "refused-%d", i);
            ASSERT_NOT_NULL(ai_settings_call_record(log, id, &q, 0));
        }
        ASSERT_EQ(log->n, AIS_UNDO_RECS_MAX);
        AiSettingsUndoRec *r = ai_settings_undo_find_serial(log, keep_serial);
        ASSERT_NOT_NULL(r);
        if (r) {
            ASSERT_EQ(r->n, 1);
            ASSERT_STR_EQ(r->call_id, "keep");
        }
        /* the oldest refuse-only record went, the newest stays */
        ASSERT_NULL(ai_settings_undo_find(log, "refused-0"));
        ASSERT_NOT_NULL(ai_settings_undo_find(log, "refused-15"));
        free(log);
        free(s);
    }
    TEST_END();
}

/* F5: the worst case of eight refused (or not applied) changes keeps its whole text. */
int test_ais_status_rows_hold_eight_changes(void)
{
    TEST_BEGIN();
    static const char *const keys[AIS_CHANGES_MAX] = {
        "font_size", "paste_delay_ms", "scrollback_lines", "paste_confirm",
        "clear_erases_scrollback", "alt_screen_wheel", "log_format", "ai_font"
    };
    AiSettingsPlan *p = (AiSettingsPlan *)calloc(1, sizeof *p);
    AiSettingsUndoLog *log = (AiSettingsUndoLog *)calloc(1, sizeof *log);
    ASSERT_NOT_NULL(p);
    ASSERT_NOT_NULL(log);
    if (p && log) {
        char filler[160];
        memset(filler, 'r', sizeof filler - 1);
        filler[sizeof filler - 1] = '\0';
        /* pass 0: refused, keys of no entry (echoed at their longest); pass 1: not applied */
        for (int pass = 0; pass < 2; pass++) {
            memset(p, 0, sizeof *p);
            p->n = AIS_CHANGES_MAX;
            for (int i = 0; i < AIS_CHANGES_MAX; i++) {
                AiSettingsPlanItem *it = &p->items[i];
                if (pass == 0) {
                    snprintf(it->key, sizeof it->key, "unknown_key_number_%d_with_a_very_long_name", i);
                    it->outcome = AIS_OUT_REFUSED;
                } else {
                    snprintf(it->key, sizeof it->key, "%s", keys[i]);
                    it->e = ai_settings_find(keys[i]);
                    it->outcome = AIS_OUT_NOT_APPLIED;
                }
                memcpy(it->reason, filler, sizeof filler);
                it->reason[0] = (char)('A' + i);
            }
            char row[AIS_ROW_TEXT_MAX];
            int w = pass == 0 ? ai_settings_refused_line(p, row, sizeof row)
                              : ai_settings_not_applied_row(p, row, sizeof row);
            ASSERT_TRUE(w > 1000);
            /* every one of the eight segments is there, uncut, and the text ends whole */
            for (int i = 0; i < AIS_CHANGES_MAX; i++) {
                char want[8];
                snprintf(want, sizeof want, "(%c", 'A' + i);
                if (pass == 1) { ASSERT_TRUE(has(row, want)); }
                else           { ASSERT_TRUE(strchr(row, 'A' + i) != NULL); }
            }
            ASSERT_TRUE(w > 0 && row[w - 1] == ')');
            ASSERT_TRUE(strstr(row, "...") == NULL);
            /* the record keeps it whole too */
            AiSettingsUndoRec *r = ai_settings_call_record(log, "big", p, 0);
            ASSERT_NOT_NULL(r);
            if (r) {
                char got[AIS_ROW_TEXT_MAX];
                ASSERT_EQ(ai_settings_rec_extra_row(r, pass, got, sizeof got), w);
                ASSERT_STR_EQ(got, row);
            }
        }
        free(log);
        free(p);
    }
    TEST_END();
}
