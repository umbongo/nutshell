/* src/core/ai_settings_text.c -- the words of a settings change and the Undo
 * log. See ai_settings_text.h. */
#include "ai_settings_text.h"
#include "ai_settings_tool.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define VAL_CARD_MAX   100   /* a value shown on the card, bytes */
#define VAL_RESULT_MAX 60    /* a value in the result for the model, bytes */
#define NOTE_SHOWN_MAX AIS_NOTE_MAX

#define TAIL_FMT "...and %d more: call get_settings to see the current values."

/* ---- A bounded writer -------------------------------------------------------- */

typedef struct { char *p; size_t cap, len; } Out;

static void out_init(Out *o, char *p, size_t cap)
{
    o->p = p;
    o->cap = cap;
    o->len = 0;
    if (p && cap) p[0] = '\0';
}

static void out_add(Out *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void out_add(Out *o, const char *fmt, ...)
{
    if (!o->p || o->cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(o->p + o->len, o->cap - o->len, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n >= o->cap - o->len) o->len = o->cap - 1;
    else o->len += (size_t)n;
}

/* How many items of a plan, a record or an Undo plan to read: the stored count, held
 * to 0..AIS_CHANGES_MAX whatever a hand-built or damaged struct says. */
static int clamp_n(int n)
{
    return n < 0 ? 0 : (n > AIS_CHANGES_MAX ? AIS_CHANGES_MAX : n);
}

/* ---- Cleaning ---------------------------------------------------------------- */

/* A value as Nutshell reads it: control characters become spaces, the text is
 * cut at `max` bytes (never inside a UTF-8 character) with "...". */
static void shown(const char *in, char *out, size_t cap, size_t max)
{
    size_t o = 0;
    if (cap == 0) return;
    for (size_t i = 0; in && in[i] && o + 1 < cap; i++) {
        unsigned char c = (unsigned char)in[i];
        out[o++] = (c < 0x20 || c == 0x7f) ? ' ' : (char)c;
    }
    out[o] = '\0';
    if (o > max) {
        size_t cut = max;
        while (cut > 0 && ((unsigned char)out[cut] & 0xC0) == 0x80) cut--;
        if (cut + 4 < cap) {
            memcpy(out + cut, "...", 4);
        } else {
            out[cut] = '\0';
        }
    }
}

/* Model-supplied text: printable ASCII only, '"' and '\\' become '\'' and '?'. */
static void plain(const char *in, char *out, size_t cap, size_t max)
{
    size_t o = 0;
    if (cap == 0) return;
    for (size_t i = 0; in && in[i] && o < max && o + 1 < cap; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == '"') out[o++] = '\'';
        else if (c < 0x20 || c >= 0x7f || c == '\\') out[o++] = '?';
        else out[o++] = (char)c;
    }
    out[o] = '\0';
}

static void vtext(const AiSettingEntry *e, const AiSettingValue *v, char *out, size_t cap, size_t max)
{
    char raw[AIS_VALUE_STR_MAX + 64];
    raw[0] = '\0';
    (void)ai_settings_value_text(e, v, raw, sizeof raw);
    shown(raw[0] ? raw : "(empty)", out, cap, max);
}

/* ---- Policy words ------------------------------------------------------------- */

static int is_policy(const AiSettingEntry *e) { return e && e->type == AIS_T_POLICY; }

static CmdPolicy clamped(CmdPolicy p)
{
    cmd_policy_clamp(&p);
    return p;
}

/* "Approval (this session)" / "Approval (new sessions)". */
static const char *policy_label(const AiSettingEntry *e)
{
    return e->live ? "Approval (this session)" : "Approval (new sessions)";
}

static const char *item_label(const AiSettingEntry *e)
{
    return is_policy(e) ? policy_label(e) : ai_settings_label(e);
}

static void undo_label_of(const char *key, char *out, size_t cap)
{
    const AiSettingEntry *e = ai_settings_find(key);
    if (e) (void)snprintf(out, cap, "%s", item_label(e));
    else ai_settings_echo(key, out, cap);
}

/* The row's short phrase for a policy change. */
static void policy_phrase(const AiSettingsPlanItem *it, Out *o)
{
    CmdPolicy a = clamped(it->old_v.p), b = clamped(it->new_v.p);
    int oa = cmd_policy_auto_on(a), na = cmd_policy_auto_on(b);
    const char *L = cmd_policy_stop_label(b.allowed);
    if (na && (!oa || b.allowed > a.allowed)) {
        if (!oa) out_add(o, "turn on Auto-approve at %s", L);
        else out_add(o, "raise approval to %s, Auto-approve on", L);
    } else if (b.allowed > a.allowed) {
        out_add(o, "raise approval to %s", L);
    } else if (b.allowed < a.allowed) {
        out_add(o, "lower approval to %s", L);
    } else if (oa && !na) {
        out_add(o, "turn off Auto-approve");
    } else {
        out_add(o, "set approval to %s", L);
    }
    if (!it->e->live) out_add(o, " (new sessions)");
}

static void item_change(const AiSettingsPlanItem *it, Out *o, size_t max)
{
    char a[AIS_VALUE_STR_MAX + 8], b[AIS_VALUE_STR_MAX + 8];
    vtext(it->e, &it->old_v, a, sizeof a, max);
    vtext(it->e, &it->new_v, b, sizeof b, max);
    out_add(o, "%s %s -> %s", item_label(it->e), a, b);
}

/* ---- The card ------------------------------------------------------------------ */

/* Copies `in` into out[cap], cut on a character boundary, with "..." when cut. */
static int cut_copy(char *out, size_t cap, const char *in)
{
    size_t n = strlen(in);
    if (n >= cap) {
        n = cap > 4 ? cap - 4 : cap - 1;
        while (n > 0 && ((unsigned char)in[n] & 0xC0) == 0x80) n--;
        memcpy(out, in, n);
        if (cap > 4) { memcpy(out + n, "...", 4); return (int)(n + 3); }
        out[n] = '\0';
        return (int)n;
    }
    memcpy(out, in, n + 1);
    return (int)n;
}


/* The order the card lists its items, one approval row each: what widens what
 * the AI may do must never fall behind a cut or a scroll, so a policy item that
 * widens (tier C) comes first, then any other tier C item, then the other
 * policy items, then the rest; each group in the model's order. Fills idx[]
 * with the plan's PENDING items; returns how many. */
int ai_settings_card_items(const AiSettingsPlan *p, int idx[AIS_CHANGES_MAX])
{
    int n = 0;
    if (!p) return 0;
    for (int pass = 0; pass < 4; pass++)
        for (int i = 0, pn = clamp_n(p->n); i < pn; i++) {
            const AiSettingsPlanItem *it = &p->items[i];
            if (it->outcome != AIS_OUT_PENDING || !it->e) continue;
            const int c = it->tier == AIS_TIER_C, pol = is_policy(it->e);
            const int rank = (pol && c) ? 0 : c ? 1 : pol ? 2 : 3;
            if (rank == pass) idx[n++] = i;
        }
    return n;
}

/* The words of one item on its row. */
static void item_row_text(const AiSettingsPlanItem *it, Out *o)
{
    if (is_policy(it->e)) policy_phrase(it, o);
    else item_change(it, o, VAL_CARD_MAX);
}

int ai_settings_card_item_row(const AiSettingsPlan *p, int k, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    int ord[AIS_CHANGES_MAX];
    int nord = ai_settings_card_items(p, ord);
    if (k < 0 || k >= nord) return 0;
    char buf[512];
    Out o;
    out_init(&o, buf, sizeof buf);
    item_row_text(&p->items[ord[k]], &o);
    return cut_copy(out, cap, buf);
}

int ai_settings_card_row(const AiSettingsPlan *p, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!p) return 0;
    char buf[1024];
    Out o;
    out_init(&o, buf, sizeof buf);
    out_add(&o, "Change settings: ");
    int first = 1;
    int ord[AIS_CHANGES_MAX];
    int nord = ai_settings_card_items(p, ord);
    for (int k = 0; k < nord; k++) {
        const AiSettingsPlanItem *it = &p->items[ord[k]];
        if (!first) out_add(&o, ", ");
        first = 0;
        item_row_text(it, &o);
    }
    size_t n = strlen(buf);
    if (n >= cap) {
        n = cap - 1;
        if (cap > 4) {
            n = cap - 4;
            while (n > 0 && ((unsigned char)buf[n] & 0xC0) == 0x80) n--;   /* not inside a character */
            memcpy(out, buf, n);
            memcpy(out + n, "...", 4);
            return (int)(n + 3);
        }
    }
    memcpy(out, buf, n);
    out[n] = '\0';
    return (int)n;
}

static int pending_critical(const AiSettingsPlan *p)
{
    for (int i = 0, pn = clamp_n(p->n); i < pn; i++) {
        const AiSettingsPlanItem *it = &p->items[i];
        if (it->outcome != AIS_OUT_PENDING || !is_policy(it->e)) continue;
        if (cmd_policy_needs_confirm(clamped(it->old_v.p), clamped(it->new_v.p))) return 1;
    }
    return 0;
}

const char *ai_settings_card_opening(const AiSettingsPlan *p)
{
    if (!p) return NULL;
    if (pending_critical(p)) return "This lets the AI run anything without asking:";
    for (int i = 0, pn = clamp_n(p->n); i < pn; i++)
        if (p->items[i].outcome == AIS_OUT_PENDING && p->items[i].tier == AIS_TIER_C)
            return "This lets the AI do more:";
    return NULL;
}

static void policy_lines(const AiSettingsPlanItem *it, Out *o)
{
    CmdPolicy a = clamped(it->old_v.p), b = clamped(it->new_v.p);
    int oa = cmd_policy_auto_on(a), na = cmd_policy_auto_on(b);
    const char *scope = it->e->live ? "this session" : "for new sessions";
    const char *L = cmd_policy_stop_label(b.allowed);
    int up = b.allowed > a.allowed, said = 0;
    if (!na && up) {
        out_add(o, "Approval level %s -> %s, %s. The AI may propose commands up to %s; "
                   "each one still waits for your approval.\n",
                cmd_policy_stop_label(a.allowed), L, scope, L);
        said = 1;
    }
    if (na && (!oa || up)) {
        out_add(o, "Auto-approve on at %s: commands up to %s run as soon as the AI sends them, "
                   "with no card, while you are not watching too%s. Anything above %s is blocked. "
                   "Applies %s.\n", L, L,
                b.allowed >= CMD_SENSITIVE ? ", including ones that read passwords and keys" : "",
                L, it->e->live ? "to this session" : "to new sessions");
        said = 1;
    }
    if (cmd_policy_needs_confirm(a, b)) {
        out_add(o, "Every command the assistant proposes will run without asking, "
                   "including ones that can destroy data.\n");
        said = 1;
    }
    if (!said) {
        char x[96], y[96];
        vtext(it->e, &it->old_v, x, sizeof x, VAL_CARD_MAX);
        vtext(it->e, &it->new_v, y, sizeof y, VAL_CARD_MAX);
        out_add(o, "Approval %s -> %s, %s.\n", x, y, scope);
    }
}

/* The lines of one item (each ends in a newline). */
static void detail_item(const AiSettingsPlanItem *it, const char *provider, Out *o)
{
    if (is_policy(it->e)) {
        policy_lines(it, o);
    } else if (it->e->type == AIS_T_MODEL) {
        char a[AIS_VALUE_STR_MAX + 8], b[AIS_VALUE_STR_MAX + 8];
        char prov[64];
        shown(provider ? provider : "", prov, sizeof prov, 40);
        vtext(it->e, &it->old_v, a, sizeof a, VAL_CARD_MAX);
        vtext(it->e, &it->new_v, b, sizeof b, VAL_CARD_MAX);
        if (prov[0]) out_add(o, "AI model %s -> %s (%s).", a, b, prov);
        else out_add(o, "AI model %s -> %s.", a, b);
        out_add(o, " Every later message, with the terminal text, goes to this model.\n");
        if (it->model_unknown && prov[0])
            out_add(o, "Not in Nutshell's list of %s models: check the spelling.\n", prov);
    } else {
        item_change(it, o, VAL_CARD_MAX);
        if (it->tier == AIS_TIER_C && it->e->widens) out_add(o, ": %s", it->e->widens);
        out_add(o, "\n");
    }
}

/* What the card as a whole adds after its items: the session, the way back
 * for a widening policy, and the AI's note last. */
static void detail_trailer(const AiSettingsPlan *p, const int *ord, int nord,
                           const char *session_label, Out *o)
{
    int any_live = 0, widening_policy = 0;
    for (int k = 0; k < nord; k++) {
        const AiSettingsPlanItem *it = &p->items[ord[k]];
        if (!is_policy(it->e)) continue;
        if (it->e->live) any_live = 1;
        if (it->tier == AIS_TIER_C) widening_policy = 1;
    }
    if (any_live && session_label && session_label[0]) {
        char s[160];
        shown(session_label, s, sizeof s, 120);
        out_add(o, "Session: %s\n", s);
    }
    if (widening_policy)
        out_add(o, "You can lower it again with Undo or on the status strip. "
                   "Approve only if you asked for this in your own words.\n");
    if (p->note[0]) {
        char note[NOTE_SHOWN_MAX + 1];
        plain(p->note, note, sizeof note, NOTE_SHOWN_MAX);
        out_add(o, "\nThe AI's note: \"%s\"", note);
    } else if (o->len > 0 && o->p[o->len - 1] == '\n') {
        o->p[--o->len] = '\0';
    }
}

int ai_settings_card_detail(const AiSettingsPlan *p, int session_approval_for_new,
                            const char *provider, const char *session_label,
                            char *out, size_t cap)
{
    (void)session_approval_for_new;
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!p) return 0;
    Out o;
    out_init(&o, out, cap);
    int ord[AIS_CHANGES_MAX];
    int nord = ai_settings_card_items(p, ord);
    for (int k = 0; k < nord; k++) detail_item(&p->items[ord[k]], provider, &o);
    detail_trailer(p, ord, nord, session_label, &o);
    return (int)o.len;
}

int ai_settings_card_item_detail(const AiSettingsPlan *p, int k, const char *provider,
                                 const char *session_label, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    int ord[AIS_CHANGES_MAX];
    int nord = ai_settings_card_items(p, ord);
    if (k < 0 || k >= nord) return 0;
    Out o;
    out_init(&o, out, cap);
    detail_item(&p->items[ord[k]], provider, &o);
    if (k == 0) {
        detail_trailer(p, ord, nord, session_label, &o);
    } else if (o.len > 0 && o.p[o.len - 1] == '\n') {
        o.p[--o.len] = '\0';
    }
    return (int)o.len;
}

/* ---- The result for the model, the changed row and the refused line ------------- */

static void ensure_period(char *s, size_t cap)
{
    size_t n = strlen(s);
    if (n > 0 && s[n - 1] != '.' && n + 1 < cap) {
        s[n] = '.';
        s[n + 1] = '\0';
    }
}

static int starts_with_key(const char *reason, const char *key)
{
    size_t k = strlen(key);
    if (k == 0) return 0;
    if (strncmp(reason, key, k) == 0) return 1;
    return reason[0] == '"' && strncmp(reason + 1, key, k) == 0;
}

static void result_item(const AiSettingsPlanItem *it, char *out, size_t cap)
{
    char ek[AIS_ECHO_MAX + 4];
    char reason[200];
    ai_settings_echo(it->key, ek, sizeof ek);
    shown(it->reason, reason, sizeof reason, 190);
    switch (it->outcome) {
    case AIS_OUT_APPLIED:
        if (it->e) {
            char a[AIS_VALUE_STR_MAX + 8], b[AIS_VALUE_STR_MAX + 8];
            vtext(it->e, &it->old_v, a, sizeof a, VAL_RESULT_MAX);
            vtext(it->e, &it->new_v, b, sizeof b, VAL_RESULT_MAX);
            /* The result is checked: a line that does not fit its buffer falls back to the
             * short form, never a cut one (and the compiler sees the truncation handled). */
            int w = it->e->shows ? snprintf(out, cap, "Applied: %s %s -> %s (%s).", ek, a, b, it->e->shows)
                                 : snprintf(out, cap, "Applied: %s %s -> %s.", ek, a, b);
            if (w < 0 || (size_t)w >= cap) (void)snprintf(out, cap, "Applied: %s.", ek);
        } else {
            (void)snprintf(out, cap, "Applied: %s.", ek);
        }
        break;
    case AIS_OUT_ALREADY:
        if (it->e) {
            char b[AIS_VALUE_STR_MAX + 8];
            vtext(it->e, &it->new_v, b, sizeof b, VAL_RESULT_MAX);
            (void)snprintf(out, cap, "Already set: %s (%s).", ek, b);
        } else {
            (void)snprintf(out, cap, "Already set: %s.", ek);
        }
        break;
    case AIS_OUT_REFUSED:
        if (reason[0] && starts_with_key(reason, ek)) (void)snprintf(out, cap, "Refused: %s", reason);
        else (void)snprintf(out, cap, "Refused: %s (%s)", ek, reason[0] ? reason : "not valid");
        ensure_period(out, cap);
        break;
    case AIS_OUT_PENDING:
    case AIS_OUT_NOT_APPLIED:
    default:
        (void)snprintf(out, cap, "Not applied: %s (%s).", ek, reason[0] ? reason : "the user did not approve");
        break;
    }
}

int ai_settings_result_note(const AiSettingsPlan *p, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!p) return 0;
    if (p->refused_all) {
        char r[200];
        shown(p->refused_all_reason, r, sizeof r, 190);
        char line[256];
        (void)snprintf(line, sizeof line, "Refused: %s", r[0] ? r : "the change was not made");
        ensure_period(line, sizeof line);
        (void)snprintf(out, cap, "%s", line);
        return (int)strlen(out);
    }
    char tail[96];
    (void)snprintf(tail, sizeof tail, TAIL_FMT, 9);
    size_t reserve = strlen(tail) + 1;   /* the tail and the space before it */
    size_t len = 0;
    for (int i = 0, pn = clamp_n(p->n); i < pn; i++) {
        char item[400];
        result_item(&p->items[i], item, sizeof item);
        size_t il = strlen(item), need = il + (len ? 1 : 0);
        size_t room = (i < pn - 1) ? reserve : 0;
        if (len + need + room + 1 <= cap) {
            if (len) out[len++] = ' ';
            memcpy(out + len, item, il + 1);
            len += il;
            continue;
        }
        /* it does not fit: end here, never inside a word */
        int left = clamp_n(p->n) - i;
        (void)snprintf(tail, sizeof tail, TAIL_FMT, left);
        size_t tl = strlen(tail);
        if (len == 0) {
            size_t room_first = cap > tl + 2 ? cap - tl - 2 : 0;
            size_t cut = il < room_first ? il : room_first;
            while (cut > 0 && item[cut] != ' ' && item[cut] != '\0') cut--;
            memcpy(out, item, cut);
            len = cut;
        }
        if (len && len + 1 + tl + 1 <= cap) {
            out[len++] = ' ';
            memcpy(out + len, tail, tl + 1);
            len += tl;
        } else if (len == 0 && tl + 1 <= cap) {
            memcpy(out, tail, tl + 1);
            len = tl;
        }
        out[len] = '\0';
        return (int)len;
    }
    out[len] = '\0';
    return (int)len;
}

int ai_settings_not_applied_note(const AiSettingsRequest *req, ToolDecision d, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    const char *why;
    switch (d) {
    case TOOL_DECISION_NOT_APPROVED:
    case TOOL_DECISION_TOO_MANY: why = "the user did not approve the change"; break;
    case TOOL_DECISION_EXPIRED:  why = "the card was not answered in time"; break;
    case TOOL_DECISION_CANCELLED: why = "the request was cancelled"; break;
    default:                     why = "nothing was changed"; break;
    }
    Out o;
    out_init(&o, out, cap);
    out_add(&o, "Not applied: %s", why);
    if (req && req->n > 0) {
        out_add(&o, " (");
        for (int i = 0; i < req->n && i < AIS_CHANGES_MAX; i++) {
            char ek[AIS_ECHO_MAX + 4];
            ai_settings_echo(req->items[i].key, ek, sizeof ek);
            if (o.len + strlen(ek) + 8 >= cap) { out_add(&o, "..."); break; }
            out_add(&o, "%s%s", i ? ", " : "", ek);
        }
        out_add(&o, ")");
    }
    out_add(&o, ".");
    return (int)o.len;
}

int ai_settings_changed_row(const AiSettingsPlan *p, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!p) return 0;
    char buf[1024];
    Out o;
    out_init(&o, buf, sizeof buf);
    int first = 1;
    for (int i = 0, pn = clamp_n(p->n); i < pn; i++) {
        const AiSettingsPlanItem *it = &p->items[i];
        if (it->outcome != AIS_OUT_APPLIED || !it->e) continue;
        out_add(&o, first ? "Settings changed: " : ", ");
        first = 0;
        item_change(it, &o, VAL_CARD_MAX);
    }
    if (first) return 0;
    (void)snprintf(out, cap, "%s", buf);
    return (int)strlen(out);
}

int ai_settings_refused_line(const AiSettingsPlan *p, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!p) return 0;
    char buf[AIS_ROW_TEXT_MAX];
    Out o;
    out_init(&o, buf, sizeof buf);
    if (p->refused_all) {
        char r[200];
        shown(p->refused_all_reason, r, sizeof r, 190);
        out_add(&o, "Not changed: %s", r);
    } else {
        int first = 1;
        for (int i = 0, pn = clamp_n(p->n); i < pn; i++) {
            const AiSettingsPlanItem *it = &p->items[i];
            if (it->outcome != AIS_OUT_REFUSED) continue;
            char ek[AIS_ECHO_MAX + 4], reason[200];
            ai_settings_echo(it->key, ek, sizeof ek);
            shown(it->reason, reason, sizeof reason, 190);
            out_add(&o, first ? "Not changed: " : "; ");
            first = 0;
            const AiSettingNever *nv = it->e ? NULL : ai_settings_never_find(it->key);
            if (nv) {
                const char *lab = ai_settings_never_label(it->key);
                out_add(&o, "%s (only you can change it, in %s)", lab ? lab : ek,
                        nv->where ? nv->where : "Settings");
            } else if (reason[0] && starts_with_key(reason, ek)) {
                out_add(&o, "%s", reason);
            } else {
                out_add(&o, "%s (%s)", it->e ? ai_settings_label(it->e) : ek,
                        reason[0] ? reason : "not valid");
            }
        }
        if (first) return 0;
    }
    return cut_copy(out, cap, buf);
}

int ai_settings_not_applied_row(const AiSettingsPlan *p, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!p) return 0;
    char buf[AIS_ROW_TEXT_MAX];
    Out o;
    out_init(&o, buf, sizeof buf);
    int first = 1;
    for (int i = 0, pn = clamp_n(p->n); i < pn; i++) {
        const AiSettingsPlanItem *it = &p->items[i];
        if (it->outcome != AIS_OUT_NOT_APPLIED) continue;
        char ek[AIS_ECHO_MAX + 4], reason[200];
        ai_settings_echo(it->key, ek, sizeof ek);
        shown(it->reason, reason, sizeof reason, 190);
        out_add(&o, first ? "Not applied: " : "; ");
        first = 0;
        out_add(&o, "%s (%s)", it->e ? item_label(it->e) : ek, reason[0] ? reason : "not applied");
    }
    if (first) return 0;
    return cut_copy(out, cap, buf);
}

/* ---- The Undo log ---------------------------------------------------------------- */

static unsigned g_undo_serial;   /* UI thread only */

int ai_settings_undo_key(unsigned serial, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    int w = snprintf(out, cap, "settings-undo-%u", serial);
    if (w < 0 || (size_t)w >= cap) { out[0] = '\0'; return 0; }
    return w;
}

unsigned ai_settings_undo_key_serial(const char *key)
{
    static const char pre[] = "settings-undo-";
    if (!key || strncmp(key, pre, sizeof pre - 1) != 0) return 0;
    unsigned long v = 0;
    const char *c = key + sizeof pre - 1;
    if (*c == '\0') return 0;
    for (; *c; c++) {
        if (*c < '0' || *c > '9' || v > 400000000ul) return 0;
        v = v * 10 + (unsigned long)(*c - '0');
    }
    return (unsigned)v;
}

static AiSettingsUndoRec *log_new_rec(AiSettingsUndoLog *log, const char *call_id)
{
    if (log->n >= AIS_UNDO_RECS_MAX) {
        /* The slot to give up: the oldest record with no Undo left to offer (it only keeps
         * its status rows, or its Undo is used), else the oldest of all. */
        int drop = 0;
        for (int i = 0; i < log->n; i++)
            if (log->recs[i].n == 0 || log->recs[i].used) { drop = i; break; }
        memmove(&log->recs[drop], &log->recs[drop + 1],
                sizeof log->recs[0] * (size_t)(AIS_UNDO_RECS_MAX - 1 - drop));
        log->n = AIS_UNDO_RECS_MAX - 1;
    }
    AiSettingsUndoRec *r = &log->recs[log->n++];
    memset(r, 0, sizeof *r);
    if (++g_undo_serial == 0) ++g_undo_serial;
    r->serial = g_undo_serial;
    (void)snprintf(r->call_id, sizeof r->call_id, "%s", call_id ? call_id : "");
    return r;
}

static void rec_fill_items(AiSettingsUndoRec *r, const AiSettingsPlan *p)
{
    for (int i = 0, pn = clamp_n(p->n); i < pn && r->n < AIS_CHANGES_MAX; i++) {
        const AiSettingsPlanItem *it = &p->items[i];
        if (it->outcome != AIS_OUT_APPLIED || !it->e) continue;
        (void)snprintf(r->items[r->n].key, sizeof r->items[r->n].key, "%s", it->e->key);
        r->items[r->n].old_v = it->old_v;
        r->items[r->n].new_v = it->new_v;
        /* debug_levels: Undo puts back only the categories the change set (the old value
         * carries all six), so a category the user changed since is never touched. */
        if (it->e->type == AIS_T_LEVELS)
            r->items[r->n].old_v.levels_mask = it->old_v.levels_mask & it->new_v.levels_mask;
        r->n++;
    }
}

static int count_applied(const AiSettingsPlan *p)
{
    int n = 0;
    for (int i = 0, pn = clamp_n(p->n); i < pn; i++)
        if (p->items[i].outcome == AIS_OUT_APPLIED && p->items[i].e) n++;
    return n;
}

int ai_settings_call_has_rows(const AiSettingsPlan *p, int not_saved)
{
    if (!p) return 0;
    if (not_saved || count_applied(p) > 0) return 1;
    char tmp[8];
    return ai_settings_refused_line(p, tmp, sizeof tmp) > 0 ||
           ai_settings_not_applied_row(p, tmp, sizeof tmp) > 0;
}

AiSettingsUndoRec *ai_settings_call_record(AiSettingsUndoLog *log, const char *call_id,
                                           const AiSettingsPlan *p, int not_saved)
{
    if (!log || !p) return NULL;
    char refused[sizeof(((AiSettingsUndoRec *)0)->refused_text)];
    char napplied[sizeof(((AiSettingsUndoRec *)0)->not_applied_text)];
    (void)ai_settings_refused_line(p, refused, sizeof refused);
    (void)ai_settings_not_applied_row(p, napplied, sizeof napplied);
    const int n = count_applied(p);
    if (n == 0 && !refused[0] && !napplied[0] && !not_saved) return NULL;
    AiSettingsUndoRec *r = log_new_rec(log, call_id);
    rec_fill_items(r, p);
    memcpy(r->refused_text, refused, sizeof refused);
    memcpy(r->not_applied_text, napplied, sizeof napplied);
    r->not_saved = not_saved ? 1 : 0;
    return r;
}

int ai_settings_rec_extra_row(const AiSettingsUndoRec *r, int i, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!r) return 0;
    const char *t = i == 0 ? r->refused_text : i == 1 ? r->not_applied_text
                  : i == 2 && r->not_saved ? AIS_ROW_NOT_SAVED : "";
    if (!t[0]) return 0;
    return cut_copy(out, cap, t);
}

int ai_settings_undo_record(AiSettingsUndoLog *log, const char *call_id, const AiSettingsPlan *p)
{
    if (!log || !call_id || !p) return 0;
    if (count_applied(p) == 0) return 0;
    AiSettingsUndoRec *r = ai_settings_call_record(log, call_id, p, 0);
    return r ? r->n : 0;
}

AiSettingsUndoRec *ai_settings_undo_find(AiSettingsUndoLog *log, const char *call_id)
{
    if (!log || !call_id) return NULL;
    for (int i = log->n - 1; i >= 0; i--)
        if (strcmp(log->recs[i].call_id, call_id) == 0) return &log->recs[i];
    return NULL;
}

AiSettingsUndoRec *ai_settings_undo_find_serial(AiSettingsUndoLog *log, unsigned serial)
{
    if (!log || serial == 0) return NULL;
    for (int i = 0; i < log->n; i++)
        if (log->recs[i].serial == serial) return &log->recs[i];
    return NULL;
}

int ai_settings_undo_rec_text(const AiSettingsUndoRec *r, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!r || r->n <= 0) return 0;
    if (r->used && r->done_text[0]) {
        (void)snprintf(out, cap, "%s", r->done_text);
        return (int)strlen(out);
    }
    char buf[1024];
    Out o;
    out_init(&o, buf, sizeof buf);
    out_add(&o, "Settings changed: ");
    for (int i = 0; i < r->n && i < AIS_CHANGES_MAX; i++) {
        const AiSettingEntry *e = ai_settings_find(r->items[i].key);
        char lab[80];
        undo_label_of(r->items[i].key, lab, sizeof lab);
        if (i) out_add(&o, ", ");
        if (e) {
            char a[AIS_VALUE_STR_MAX + 8], b[AIS_VALUE_STR_MAX + 8];
            vtext(e, &r->items[i].old_v, a, sizeof a, VAL_CARD_MAX);
            vtext(e, &r->items[i].new_v, b, sizeof b, VAL_CARD_MAX);
            out_add(&o, "%s %s -> %s", lab, a, b);
        } else {
            out_add(&o, "%s", lab);
        }
    }
    (void)snprintf(out, cap, "%s", buf);
    return (int)strlen(out);
}

int ai_settings_undo_plan(const AiSettingsUndoRec *r, const Settings *cur, CmdPolicy live,
                          AiSettingsUndoPlan *out)
{
    if (!out) return 0;
    memset(out, 0, sizeof *out);
    if (!r || !cur || r->used) return 0;
    int restore = 0;
    for (int i = 0; i < r->n && i < AIS_CHANGES_MAX; i++) {
        const AiSettingEntry *e = ai_settings_find(r->items[i].key);
        (void)snprintf(out->items[i].key, sizeof out->items[i].key, "%s", r->items[i].key);
        out->items[i].from = r->items[i].new_v;
        out->items[i].to = r->items[i].old_v;
        out->n = i + 1;
        if (!e) { out->items[i].skip = 1; continue; }
        AiSettingValue now;
        memset(&now, 0, sizeof now);
        if (e->live) {
            now.p = clamped(live);
            now.has_level = now.has_auto = 1;
        } else {
            ai_settings_get(e, cur, &now);
        }
        if (!ai_settings_value_equal(e, &now, &r->items[i].new_v)) { out->items[i].skip = 1; continue; }
        restore++;
        if (is_policy(e) && cmd_policy_needs_confirm(clamped(now.p), clamped(r->items[i].old_v.p)))
            out->needs_confirm = 1;
        if (ai_settings_tier_for(e, &now, &r->items[i].old_v) == AIS_TIER_C) {
            out->items[i].widens = 1;
            out->widens = 1;
        }
        if (e->live) {
            out->has_live = 1;
            out->live_to = clamped(r->items[i].old_v.p);
        }
    }
    return restore;
}

static void undo_label(const char *key, char *out, size_t cap)
{
    undo_label_of(key, out, cap);
}

static void undo_change_text(const AiSettingsUndoPlan *u, int i, Out *o)
{
    const AiSettingEntry *e = ai_settings_find(u->items[i].key);
    char lab[80], a[AIS_VALUE_STR_MAX + 8], b[AIS_VALUE_STR_MAX + 8];
    undo_label(u->items[i].key, lab, sizeof lab);
    if (e) {
        vtext(e, &u->items[i].from, a, sizeof a, VAL_CARD_MAX);
        vtext(e, &u->items[i].to, b, sizeof b, VAL_CARD_MAX);
        out_add(o, "%s %s -> %s", lab, a, b);
    } else {
        out_add(o, "%s", lab);
    }
}

int ai_settings_undo_row(const AiSettingsUndoPlan *u, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!u) return 0;
    char buf[1024];
    Out o;
    out_init(&o, buf, sizeof buf);
    int done = 0;
    for (int i = 0, un = clamp_n(u->n); i < un; i++) {
        if (u->items[i].skip) continue;
        out_add(&o, done ? ", " : "Undone: ");
        done = 1;
        undo_change_text(u, i, &o);
    }
    int sep = done;
    for (int i = 0, un = clamp_n(u->n); i < un; i++) {
        if (!u->items[i].skip) continue;
        char lab[80];
        undo_label(u->items[i].key, lab, sizeof lab);
        if (!sep) out_add(&o, "Nothing undone");
        out_add(&o, "; %s changed since, left as it is", lab);
        sep = 1;
    }
    if (!sep) out_add(&o, "Already undone.");
    (void)snprintf(out, cap, "%s", buf);
    return (int)strlen(out);
}

int ai_settings_undo_notice(const AiSettingsUndoPlan *u, Notice *n)
{
    if (!n) return 0;
    memset(n, 0, sizeof *n);
    if (!u || !u->widens) return 0;
    n->tone = NOTICE_WARNING;
    n->action_page = -1;
    (void)snprintf(n->title, sizeof n->title, "Undo");
    (void)snprintf(n->opening, sizeof n->opening, "%s",
                   u->needs_confirm ? "This lets the AI run anything without asking:"
                                    : "This lets the AI do more:");
    for (int i = 0, un = clamp_n(u->n); i < un && n->item_count < NOTICE_ITEMS_MAX; i++) {
        if (u->items[i].skip || !u->items[i].widens) continue;
        const AiSettingEntry *e = ai_settings_find(u->items[i].key);
        NoticeItem *it = &n->items[n->item_count++];
        char lab[80], a[AIS_VALUE_STR_MAX + 8], c[AIS_VALUE_STR_MAX + 8], val[320];
        undo_label(u->items[i].key, lab, sizeof lab);
        (void)cut_copy(it->label, sizeof it->label, lab);
        a[0] = c[0] = '\0';
        if (e) {
            vtext(e, &u->items[i].from, a, sizeof a, VAL_CARD_MAX);
            vtext(e, &u->items[i].to, c, sizeof c, VAL_CARD_MAX);
        }
        {
            Out o;
            out_init(&o, val, sizeof val);
            out_add(&o, "%s -> %s", a, c);
            if (e && e->widens) out_add(&o, ": %s", e->widens);
        }
        (void)cut_copy(it->value, sizeof it->value, val);
    }
    if (u->needs_confirm)
        (void)snprintf(n->closing, sizeof n->closing, "%s",
                       "Every command the assistant proposes will run without asking, "
                       "including ones that can destroy data.");
    (void)snprintf(n->action, sizeof n->action, "Undo");
    (void)snprintf(n->ok_label, sizeof n->ok_label, "Leave it");
    return n->item_count;
}

int ai_settings_undo_write(const AiSettingsUndoPlan *u, Settings *s)
{
    if (!u || !s) return 0;
    int wrote = 0;
    for (int i = 0, un = clamp_n(u->n); i < un; i++) {
        if (u->items[i].skip) continue;
        const AiSettingEntry *e = ai_settings_find(u->items[i].key);
        if (!e || e->live) continue;
        ai_settings_restore(e, s, &u->items[i].to);
        wrote++;
    }
    return wrote;
}

/* ---- When Undo does nothing, and why --------------------------------------------- */

AiSettingsUndoStatus ai_settings_undo_gate(int settings_open, int ai_enabled, int has_record)
{
    if (!ai_enabled) return AIS_UNDO_AI_OFF;
    if (settings_open) return AIS_UNDO_SETTINGS_OPEN;
    if (!has_record) return AIS_UNDO_GONE;
    return AIS_UNDO_OK;
}

const char *ai_settings_undo_status_text(AiSettingsUndoStatus s)
{
    switch (s) {
    case AIS_UNDO_SETTINGS_OPEN:
        return "Not undone: the Settings window is open. Close it and press Undo again.";
    case AIS_UNDO_AI_OFF:
        return "Not undone: the AI assistant is off.";
    case AIS_UNDO_GONE:
        return "Not undone: this change can no longer be undone here (Undo is kept for the "
               "last 16 changes of this session, and not across a restart).";
    case AIS_UNDO_DECLINED:
        return "Not undone: you said no, everything is left as it is.";
    case AIS_UNDO_NOT_SAVED:
        return "Undone, but it could not be saved to the config file, so the change is "
               "lost when Nutshell closes.";
    case AIS_UNDO_MOVED:
        return "Not undone: the session or the settings changed while the question was open. "
               "Press Undo again.";
    case AIS_UNDO_OK:
    default:
        return "";
    }
}
