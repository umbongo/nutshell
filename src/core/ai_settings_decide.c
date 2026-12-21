/* src/core/ai_settings_decide.c -- parse a change_settings call, decide each
 * change's tier and build the plan. See ai_settings_decide.h.
 *
 * The model's input is untrusted. Every count, type and length is checked
 * before use; nothing here can be made to read or write out of bounds, and
 * where a rule is unclear the stricter outcome (ask, or refuse) is chosen. */
#include "ai_settings_decide.h"
#include "../config/json_parser.h"
#include "tool_decision.h"
#include <limits.h>
#include <stdio.h>
#include <string.h>

#define MSG_SWITCH_OFF "Changing settings is turned off (Settings > AI assistant > Behaviour)."
#define MSG_SETTINGS_OPEN \
    "The Settings window is open: make the change there, or close it and ask again."
#define MSG_STALE "the setting changed while the card was up"

static void put(char *dst, size_t cap, const char *src)
{
    if (dst && cap) (void)snprintf(dst, cap, "%s", src ? src : "");
}

/* ---- Parse ---------------------------------------------------------------- */

/* The length of the well-formed UTF-8 sequence at p, 0 when there is none (a stray
 * continuation byte, a truncated or overlong sequence, a surrogate, a value above
 * U+10FFFF). */
static size_t utf8_seq_len(const unsigned char *p)
{
    size_t len;
    if (*p < 0x80) return 1;
    if (*p < 0xC2) return 0;                     /* continuation byte, or C0/C1: overlong */
    if (*p < 0xE0) len = 2;
    else if (*p < 0xF0) len = 3;
    else if (*p < 0xF5) len = 4;
    else return 0;
    for (size_t k = 1; k < len; k++)
        if ((p[k] & 0xC0) != 0x80) return 0;     /* truncated */
    if (*p == 0xE0 && p[1] < 0xA0) return 0;     /* overlong, three bytes */
    if (*p == 0xED && p[1] >= 0xA0) return 0;    /* a surrogate half */
    if (*p == 0xF0 && p[1] < 0x90) return 0;     /* overlong, four bytes */
    if (*p == 0xF4 && p[1] >= 0x90) return 0;    /* above U+10FFFF */
    return len;
}

/* 1 for a character that separates words: tab, newline, return, space, the
 * no-break and ideographic spaces and the U+2000 block's (not the zero-width
 * ones, which are dropped). */
static int note_is_space(const unsigned char *p, size_t len)
{
    if (len == 1) return *p == ' ' || *p == '\t' || *p == '\n' || *p == '\r';
    if (len == 2) return p[0] == 0xC2 && p[1] == 0xA0;                          /* U+00A0 */
    if (len == 3) {
        if (p[0] == 0xE1 && p[1] == 0x9A && p[2] == 0x80) return 1;              /* U+1680 */
        if (p[0] == 0xE2 && p[1] == 0x80)                                        /* U+2000-200A, 202F */
            return p[2] <= 0x8A || p[2] == 0xAF;
        if (p[0] == 0xE2 && p[1] == 0x81 && p[2] == 0x9F) return 1;              /* U+205F */
        if (p[0] == 0xE3 && p[1] == 0x80 && p[2] == 0x80) return 1;              /* U+3000 */
    }
    return 0;
}

/* Removes controls, bidi marks (U+061C included) and zero-width characters and
 * every malformed or overlong UTF-8 sequence, collapses each run of whitespace
 * to one space, trims both ends, and cuts at AIS_NOTE_MAX bytes on a UTF-8
 * boundary. */
static void clean_note(const char *in, char *out)
{
    size_t o = 0;
    int pending_space = 0;
    const unsigned char *p = (const unsigned char *)in;
    out[0] = '\0';
    while (*p) {
        size_t len = utf8_seq_len(p);
        if (len == 0) { p++; continue; }              /* malformed: drop the byte */
        if (note_is_space(p, len)) { pending_space = 1; p += len; continue; }
        int drop = 0;
        if (len == 1) drop = *p < 0x20 || *p == 0x7F;
        else if (len == 2) {
            drop = (p[0] == 0xC2 && p[1] >= 0x80 && p[1] <= 0x9F) ||   /* C1 controls */
                   (p[0] == 0xD8 && p[1] == 0x9C);                       /* U+061C */
        } else if (len == 3) {
            if (p[0] == 0xE2 && p[1] == 0x80)             /* U+200B-200F, U+2028-202E */
                drop = (p[2] >= 0x8B && p[2] <= 0x8F) || (p[2] >= 0xA8 && p[2] <= 0xAE);
            else if (p[0] == 0xE2 && p[1] == 0x81)        /* U+2060-2069 */
                drop = p[2] >= 0xA0 && p[2] <= 0xA9;
            else if (p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) drop = 1;   /* U+FEFF */
        }
        if (!drop) {
            size_t need = len + ((pending_space && o > 0) ? 1 : 0);
            if (o + need > AIS_NOTE_MAX) break;
            if (pending_space && o > 0) out[o++] = ' ';
            pending_space = 0;
            memcpy(out + o, p, len);
            o += len;
        }
        p += len;
    }
    out[o] = '\0';
}

/* The key as echoed in a refusal: plain printable ASCII, at most AIS_ECHO_MAX. */
static void clean_key(char *dst, size_t cap, const char *src)
{
    ai_settings_echo(src, dst, cap);
}

/* The message for a value of the wrong JSON type: the entry's own refusal text
 * for a value that can never be valid, which names the valid values. */
static void wrong_type(const AiSettingEntry *e, char *err, size_t cap)
{
    AiSettingValue v;
    char why[160];
    memset(&v, 0, sizeof v);
    switch (e->type) {
    case AIS_T_BOOL: v.i = 2; break;
    case AIS_T_INT: v.i = INT_MIN; break;
    case AIS_T_ENUM: v.i = -1; break;
    default: break;   /* strings, policy and levels: empty */
    }
    why[0] = '\0';
    (void)ai_settings_check(e, &v, NULL, why, sizeof why);
    /* The result is checked: a line that does not fit falls back to the short form. */
    int w = snprintf(err, cap, "Wrong kind of value for %s, not applied. %s", e->key, why);
    if (w < 0 || (size_t)w >= cap) (void)snprintf(err, cap, "Wrong kind of value for %s, not applied.", e->key);
}

static int str_ok(const JsonNode *n)
{
    return n->type == JSON_STRING && n->as.str_val && n->str_len == strlen(n->as.str_val) &&
           n->str_len < AIS_VALUE_STR_MAX;
}

static int parse_policy(const JsonNode *n, AiSettingValue *v)
{
    if (n->type != JSON_OBJECT) return 0;
    size_t cnt = vec_size(&n->as.obj.keys);
    if (cnt == 0 || cnt > 2) return 0;
    for (size_t i = 0; i < cnt; i++) {
        const char *k = (const char *)vec_get(&n->as.obj.keys, i);
        if (strcmp(k, "level") != 0 && strcmp(k, "auto_approve") != 0) return 0;
    }
    const JsonNode *lv = json_obj_get(n, "level");
    const JsonNode *au = json_obj_get(n, "auto_approve");
    CmdPolicy p = cmd_policy_default();
    if (lv) {
        int stop = POLICY_NONE;
        if (!str_ok(lv) || !cmd_policy_stop_from_name(lv->as.str_val, &stop) || stop < CMD_READ ||
            stop > CMD_CRITICAL)
            return 0;
        p.allowed = stop;
        v->has_level = 1;
    }
    if (au) {
        if (au->type != JSON_BOOL) return 0;
        v->has_auto = 1;
    }
    if (v->has_auto) cmd_policy_set_auto(&p, au->as.bool_val ? 1 : 0);
    v->p = p;
    return 1;
}

static int parse_levels(const JsonNode *n, AiSettingValue *v)
{
    if (n->type != JSON_OBJECT) return 0;
    size_t cnt = vec_size(&n->as.obj.keys);
    if (cnt == 0 || cnt > (size_t)DLOG_CAT_COUNT) return 0;
    for (size_t i = 0; i < cnt; i++) {
        const char *k = (const char *)vec_get(&n->as.obj.keys, i);
        const JsonNode *val = (const JsonNode *)vec_get(&n->as.obj.vals, i);
        int cat = dlog_cat_from_name(k);
        if (cat < 0 || cat >= (int)DLOG_CAT_COUNT || !val || !str_ok(val)) return 0;
        int lvl = dlog_level_from_name(val->as.str_val);
        if (lvl < 0 || lvl >= (int)DLOG_LVL_COUNT) return 0;
        v->levels[cat] = (unsigned char)lvl;
        v->levels_mask |= 1u << cat;
    }
    return 1;
}

/* 1 when the JSON value has the type the entry takes and fits; 0 otherwise. */
static int parse_value(const AiSettingEntry *e, const JsonNode *n, AiSettingValue *v)
{
    switch (e->type) {
    case AIS_T_BOOL:
        if (n->type != JSON_BOOL) return 0;
        v->i = n->as.bool_val ? 1 : 0;
        return 1;
    case AIS_T_INT: {
        if (n->type != JSON_NUMBER) return 0;
        double d = n->as.num_val;
        if (!(d >= -1e9 && d <= 1e9)) return 0;   /* also refuses NaN, before any cast */
        int iv = (int)d;
        if ((double)iv != d) return 0;
        v->i = iv;
        return 1;
    }
    case AIS_T_ENUM:
        if (!str_ok(n)) return 0;
        put(v->s, sizeof v->s, n->as.str_val);
        v->i = ai_settings_enum_parse(e, v->s);
        return 1;
    case AIS_T_FONT: case AIS_T_THEME: case AIS_T_PROFILE: case AIS_T_MODEL: case AIS_T_LOGFMT:
        if (!str_ok(n)) return 0;
        put(v->s, sizeof v->s, n->as.str_val);
        return 1;
    case AIS_T_POLICY:
        return parse_policy(n, v);
    case AIS_T_LEVELS:
        return parse_levels(n, v);
    }
    return 0;
}

int ai_settings_parse(const char *input_json, AiSettingsRequest *out, char *err, size_t cap)
{
#define WHOLE(msg) do { put(err, cap, msg); json_free(root); return -1; } while (0)
    JsonNode *root = NULL;
    if (err && cap) err[0] = '\0';
    if (!out) { put(err, cap, "No request."); return -1; }
    memset(out, 0, sizeof *out);
    if (!input_json) WHOLE("change_settings needs a JSON object.");
    root = json_parse_exact(input_json);
    if (!root || root->type != JSON_OBJECT) WHOLE("change_settings needs a JSON object with a \"changes\" array.");
    const JsonNode *ch = json_obj_get(root, "changes");
    if (!ch || ch->type != JSON_ARRAY) WHOLE("\"changes\" must be an array of {\"key\", \"value\"} objects.");
    size_t cnt = vec_size(&ch->as.arr);
    if (cnt == 0) WHOLE("\"changes\" is empty: name at least one setting.");
    if (cnt > AIS_CHANGES_MAX) WHOLE("Too many changes in one call: at most 8.");

    const char *raw_keys[AIS_CHANGES_MAX];
    for (size_t i = 0; i < cnt; i++) {
        const JsonNode *it = (const JsonNode *)vec_get(&ch->as.arr, i);
        if (!it || it->type != JSON_OBJECT) WHOLE("Each change must be an object with a \"key\" and a \"value\".");
        const JsonNode *k = json_obj_get(it, "key");
        if (!k || k->type != JSON_STRING || !k->as.str_val || k->str_len != strlen(k->as.str_val))
            WHOLE("Each change needs a \"key\" that is a string.");
        for (size_t j = 0; j < i; j++)
            if (strcmp(raw_keys[j], k->as.str_val) == 0) WHOLE("A setting may appear only once in a call.");
        raw_keys[i] = k->as.str_val;
    }

    for (size_t i = 0; i < cnt; i++) {
        const JsonNode *it = (const JsonNode *)vec_get(&ch->as.arr, i);
        AiSettingsReqItem *ri = &out->items[i];
        const char *key = raw_keys[i];
        memset(ri, 0, sizeof *ri);
        clean_key(ri->key, sizeof ri->key, key);
        if (strlen(key) >= sizeof ri->key) {
            ri->invalid = 1;
            put(ri->err, sizeof ri->err, "That is not the name of a setting (too long).");
            continue;
        }
        const AiSettingEntry *e = ai_settings_find(key);
        ri->entry = e;
        if (!e) continue;   /* unknown or never: the plan refuses it as N */
        const JsonNode *val = json_obj_get(it, "value");
        if (!val) {
            ri->invalid = 1;
            (void)snprintf(ri->err, sizeof ri->err, "%s needs a \"value\".", e->key);
        } else if (!parse_value(e, val, &ri->value)) {
            ri->invalid = 1;
            wrong_type(e, ri->err, sizeof ri->err);
        }
    }
    out->n = (int)cnt;
    const JsonNode *note = json_obj_get(root, "note");
    if (note && note->type == JSON_STRING && note->as.str_val) clean_note(note->as.str_val, out->note);
    json_free(root);
    return 0;
#undef WHOLE
}

/* ---- Tier and decision ---------------------------------------------------- */

static AiSettingTier tier_max(AiSettingTier a, AiSettingTier b) { return a > b ? a : b; }

static int policy_rises(const AiSettingValue *o, const AiSettingValue *n)
{
    CmdPolicy po = o->p, pn = n->p;
    cmd_policy_clamp(&po);
    cmd_policy_clamp(&pn);
    /* A part the new value does not carry keeps the old one: it cannot rise. */
    if (n->has_level && pn.allowed > po.allowed) return 1;
    if (n->has_auto && cmd_policy_auto_on(pn) && !(o->has_auto && cmd_policy_auto_on(po))) return 1;
    return 0;
}

static int levels_rise(const AiSettingValue *o, const AiSettingValue *n)
{
    unsigned common = o->levels_mask & n->levels_mask;
    for (int c = 0; c < (int)DLOG_CAT_COUNT; c++)
        if (((common >> c) & 1u) && n->levels[c] > o->levels[c]) return 1;
    /* a category the old value does not carry cannot be compared: stricter */
    return (n->levels_mask & ~o->levels_mask) != 0;
}

AiSettingTier ai_settings_tier_for(const AiSettingEntry *e, const AiSettingValue *old_v,
                                   const AiSettingValue *new_v)
{
    if (!e) return AIS_TIER_N;
    AiSettingTier worst = tier_max(e->tier_up, e->tier_down);
    if (e->never_is_c) worst = tier_max(worst, AIS_TIER_C);
    /* An enum's per-token tiers count: the strictest tier of the entry is the
     * one for a value outside the list, or for no value at all. */
    if (e->type == AIS_T_ENUM && e->tier_to)
        for (int i = 0; i < e->n_tokens; i++) worst = tier_max(worst, e->tier_to[i]);
    if (!old_v || !new_v) return worst;
    switch (e->type) {
    case AIS_T_BOOL:
        return new_v->i ? e->tier_up : e->tier_down;
    case AIS_T_INT:
        if (e->never_is_c && new_v->i == 0) return AIS_TIER_C;
        return new_v->i > old_v->i ? e->tier_up : e->tier_down;
    case AIS_T_ENUM:
        if (e->tier_to) {
            if (new_v->i < 0 || new_v->i >= e->n_tokens) return worst;
            /* Between the two built-in search providers is B (spec 6.4): the
             * table alone cannot say it, it needs the old value. */
            if (strcmp(e->key, "ai_search_provider") == 0 && old_v->i >= 1 && new_v->i >= 1 &&
                old_v->i != new_v->i)
                return AIS_TIER_B;
            return e->tier_to[new_v->i];
        }
        return e->tier_up;
    case AIS_T_POLICY:
        return policy_rises(old_v, new_v) ? e->tier_up : e->tier_down;
    case AIS_T_LEVELS:
        return levels_rise(old_v, new_v) ? e->tier_up : e->tier_down;
    case AIS_T_FONT: case AIS_T_THEME: case AIS_T_PROFILE: case AIS_T_MODEL: case AIS_T_LOGFMT:
        return worst;   /* no direction: the stricter tier */
    }
    return worst;
}

AiSettingsDecision ai_settings_decide(const AiSettingEntry *e, const AiSettingValue *old_v,
                                      const AiSettingValue *new_v, CmdPolicy policy, int attended,
                                      int displayed, int enabled, int settings_open,
                                      const char **reason)
{
    const char *dummy = NULL;
    if (!reason) reason = &dummy;
    *reason = NULL;
    if (!enabled) { *reason = MSG_SWITCH_OFF; return AIS_REFUSE; }
    if (settings_open) { *reason = MSG_SETTINGS_OPEN; return AIS_REFUSE; }
    if (!e || !old_v || !new_v) { *reason = "That is not a setting the AI can change."; return AIS_REFUSE; }
    AiSettingTier t = ai_settings_tier_for(e, old_v, new_v);
    if (t == AIS_TIER_N) { *reason = "That is not a setting the AI can change."; return AIS_REFUSE; }
    if (ai_settings_value_equal(e, old_v, new_v)) { *reason = "already set"; return AIS_ALREADY; }
    if (e->live && !displayed) { *reason = "Switch to that tab and ask again."; return AIS_REFUSE; }
    if (t == AIS_TIER_C) {
        *reason = e->widens;
        return AIS_ASK_WIDENS;
    }
    if (!displayed) return AIS_ASK;
    if (t == AIS_TIER_B)
        return tool_gate_decide(TOOL_UNKNOWN, policy, attended) == TOOL_GATE_RUN ? AIS_APPLY : AIS_ASK;
    return AIS_APPLY;
}

/* ---- Plan ----------------------------------------------------------------- */

static void read_old(const AiSettingEntry *e, const Settings *cur, CmdPolicy live, AiSettingValue *out)
{
    memset(out, 0, sizeof *out);
    if (e->live) {
        out->p = live;
        cmd_policy_clamp(&out->p);
        out->has_level = out->has_auto = 1;
    } else {
        ai_settings_get(e, cur, out);
    }
}

/* A policy value with a missing part keeps the old one. */
static void merge_policy(const AiSettingValue *old_v, AiSettingValue *nv)
{
    CmdPolicy m = old_v->p;
    cmd_policy_clamp(&m);
    CmdPolicy n = nv->p;
    cmd_policy_clamp(&n);
    if (nv->has_level) cmd_policy_set_allowed(&m, n.allowed);
    if (nv->has_auto) cmd_policy_set_auto(&m, cmd_policy_auto_on(n));
    nv->p = m;
}

static void refuse_item(AiSettingsPlanItem *it, const char *why)
{
    it->outcome = AIS_OUT_REFUSED;
    put(it->reason, sizeof it->reason, why);
}

int ai_settings_plan_build(const AiSettingsRequest *req, const Settings *cur,
                           const AiSettingsCtx *ctx, const AiSettingsEnv *env, AiSettingsPlan *out)
{
    if (!out) return 0;
    memset(out, 0, sizeof *out);
    out->tone = AIS_TIER_A;
    if (!req || !cur || !ctx) {
        out->refused_all = 1;
        put(out->refused_all_reason, sizeof out->refused_all_reason, "No change could be read.");
        return 0;
    }
    put(out->note, sizeof out->note, req->note);
    out->session_serial = ctx->session_serial;
    int n = req->n;
    if (n < 0) n = 0;
    if (n > AIS_CHANGES_MAX) n = AIS_CHANGES_MAX;
    out->n = n;

    const char *whole = NULL;
    if (!ctx->enabled) whole = MSG_SWITCH_OFF;
    else if (ctx->settings_open) whole = MSG_SETTINGS_OPEN;
    if (whole) {
        out->refused_all = 1;
        put(out->refused_all_reason, sizeof out->refused_all_reason, whole);
    }

    int left = 0, card = 0;
    for (int i = 0; i < n; i++) {
        const AiSettingsReqItem *ri = &req->items[i];
        AiSettingsPlanItem *it = &out->items[i];
        put(it->key, sizeof it->key, ri->key);
        it->tier = AIS_TIER_N;
        if (whole) { refuse_item(it, whole); continue; }
        if (ri->invalid) { refuse_item(it, ri->err[0] ? ri->err : "That value is not valid."); continue; }
        const AiSettingEntry *e = ri->entry;   /* found at parse by the raw key */
        if (!e) {
            const AiSettingNever *nv = ai_settings_never_find(ri->key);
            char msg[160], ek[AIS_ECHO_MAX + 4];
            clean_key(ek, sizeof ek, ri->key);   /* parse cleans it; a plan built by hand must not trust that */
            if (nv)
                (void)snprintf(msg, sizeof msg, "%s cannot be changed by the AI; only the user can, in %s.",
                               ek, nv->where ? nv->where : "Settings");
            else
                (void)snprintf(msg, sizeof msg, "\"%s\" is not a setting the AI can change. Call get_settings for the list.",
                               ek);
            refuse_item(it, msg);
            continue;
        }
        it->e = e;
        read_old(e, cur, ctx->live, &it->old_v);
        it->new_v = ri->value;
        if (e->type == AIS_T_POLICY) {
            merge_policy(&it->old_v, &it->new_v);
            it->new_v.has_level = it->new_v.has_auto = 1;
        }
        char why[160];
        why[0] = '\0';
        if (!ai_settings_check(e, &ri->value, env, why, sizeof why)) {
            refuse_item(it, why[0] ? why : "That value is not valid.");
            continue;
        }
        it->tier = ai_settings_tier_for(e, &it->old_v, &it->new_v);
        const char *reason = NULL;
        AiSettingsDecision d = ai_settings_decide(e, &it->old_v, &it->new_v, ctx->live, ctx->attended,
                                                  ctx->displayed, ctx->enabled, ctx->settings_open, &reason);
        switch (d) {
        case AIS_REFUSE: refuse_item(it, reason); break;
        case AIS_ALREADY:
            it->outcome = AIS_OUT_ALREADY;
            put(it->reason, sizeof it->reason, "already set");
            break;
        case AIS_ASK: case AIS_ASK_WIDENS: card = 1; /* fall through */
        case AIS_APPLY:
            it->outcome = AIS_OUT_PENDING;
            left++;
            if (e->type == AIS_T_MODEL && env && ai_settings_model_known(env->provider, it->new_v.s) == 0)
                it->model_unknown = 1;
            break;
        }
    }
    out->needs_card = card;
    if (card)
        for (int i = 0; i < n; i++)
            if (out->items[i].outcome == AIS_OUT_PENDING) out->tone = tier_max(out->tone, out->items[i].tier);
    return left;
}

int ai_settings_plan_recheck(AiSettingsPlan *plan, const Settings *cur, CmdPolicy live)
{
    if (!plan || !cur) return 0;
    int left = 0;
    for (int i = 0; i < plan->n && i < AIS_CHANGES_MAX; i++) {
        AiSettingsPlanItem *it = &plan->items[i];
        if (it->outcome != AIS_OUT_PENDING || !it->e) continue;
        AiSettingValue now;
        read_old(it->e, cur, live, &now);
        if (!ai_settings_value_equal(it->e, &now, &it->old_v)) {
            it->outcome = AIS_OUT_NOT_APPLIED;
            put(it->reason, sizeof it->reason, MSG_STALE);
        } else {
            left++;
        }
    }
    return left;
}

int ai_settings_plan_recheck_ctx(AiSettingsPlan *plan, const Settings *cur, const AiSettingsCtx *now)
{
    if (!plan || !cur || !now) return 0;
    const char *whole = !now->enabled ? MSG_SWITCH_OFF : now->settings_open ? MSG_SETTINGS_OPEN : NULL;
    int left = 0;
    for (int i = 0; i < plan->n && i < AIS_CHANGES_MAX; i++) {
        AiSettingsPlanItem *it = &plan->items[i];
        if (it->outcome != AIS_OUT_PENDING || !it->e) continue;
        if (whole) {
            it->outcome = AIS_OUT_NOT_APPLIED;
            put(it->reason, sizeof it->reason, whole);
            continue;
        }
        if (it->e->live && now->session_serial != plan->session_serial) {
            it->outcome = AIS_OUT_NOT_APPLIED;
            put(it->reason, sizeof it->reason, "the session changed while the card was up");
            continue;
        }
        AiSettingValue cv;
        read_old(it->e, cur, now->live, &cv);
        if (!ai_settings_value_equal(it->e, &cv, &it->old_v) ||
            ai_settings_tier_for(it->e, &cv, &it->new_v) > it->tier) {
            it->outcome = AIS_OUT_NOT_APPLIED;
            put(it->reason, sizeof it->reason, MSG_STALE);
            continue;
        }
        left++;
    }
    return left;
}

void ai_settings_plan_set_live(AiSettingsPlan *plan, int applied, const char *why)
{
    if (!plan) return;
    for (int i = 0; i < plan->n && i < AIS_CHANGES_MAX; i++) {
        AiSettingsPlanItem *it = &plan->items[i];
        if (it->outcome != AIS_OUT_PENDING || !it->e || !it->e->live) continue;
        if (applied) {
            it->outcome = AIS_OUT_APPLIED;
        } else {
            it->outcome = AIS_OUT_NOT_APPLIED;
            put(it->reason, sizeof it->reason, why && why[0] ? why : "it was not applied");
        }
    }
}

void ai_settings_plan_write(AiSettingsPlan *plan, Settings *s, const AiSettingsEnv *env)
{
    if (!plan || !s) return;
    for (int i = 0; i < plan->n && i < AIS_CHANGES_MAX; i++) {
        AiSettingsPlanItem *it = &plan->items[i];
        if (it->outcome != AIS_OUT_PENDING || !it->e || it->e->live) continue;
        char why[160];
        why[0] = '\0';
        /* the setting may have moved since the plan was built (a card stayed up) */
        {
            AiSettingValue cv;
            read_old(it->e, s, cmd_policy_default(), &cv);
            if (!ai_settings_value_equal(it->e, &cv, &it->old_v) ||
                ai_settings_tier_for(it->e, &cv, &it->new_v) > it->tier) {
                it->outcome = AIS_OUT_NOT_APPLIED;
                put(it->reason, sizeof it->reason, MSG_STALE);
                continue;
            }
        }
        /* checked again: a font or a saved session may have gone while the card was up */
        if (ai_settings_apply_checked(it->e, s, &it->new_v, env, why, sizeof why)) {
            it->outcome = AIS_OUT_APPLIED;
        } else {
            it->outcome = AIS_OUT_NOT_APPLIED;
            put(it->reason, sizeof it->reason, why[0] ? why : "That value is not valid.");
        }
    }
}
