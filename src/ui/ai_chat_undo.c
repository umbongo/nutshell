/* The Undo of a settings change (spec 2026-12-05 6.6, "Undo"): the button on a
 * "Settings changed" row. Every rule is in src/core/ai_settings_text.c (the
 * gate, the plan, the words); this file asks the user where a rule says to,
 * applies through the main window's host and writes the row. */
#ifdef _WIN32
#include <winsock2.h>   /* Must come before windows.h */
#endif

#include "ai_chat_internal.h"
#include "dlog.h"

#ifdef _WIN32
#include <stdio.h>
#include <string.h>

/* The panel behind `hwnd`, or NULL when it went while a box was up. */
static AiChatData *undo_reload(HWND hwnd)
{
    if (!hwnd || !IsWindow(hwnd)) return NULL;
    return (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
}

/* A status row under the Undo row (a refusal or an outcome); nothing else
 * about the list changes. */
static void undo_status_row(AiChatData *d, AiSettingsUndoStatus st)
{
    const char *text = ai_settings_undo_status_text(st);
    if (!d || !text[0]) return;
    chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS, text);
    if (d->hChatList) {
        chat_listview_invalidate(d->hChatList);
        chat_listview_scroll_to_bottom(d->hChatList);
    }
}

static void undo_log(const char *key, int status, int restored, int saved)
{
    DLOG(DLOG_AI, DLOG_INFO, 0, "ai.settings_undo", "call=%s status=%d restored=%d saved=%d",
         key, status, restored, saved);
}

/* The widening confirmation's text (the plan's own words), or "" when none. */
static void undo_ask_text(const AiSettingsUndoPlan *u, char *out, size_t cap)
{
    out[0] = '\0';
    (void)ai_settings_undo_widen_text(u, out, cap);
}

void ai_chat_on_settings_undo(AiChatData *d, int item_id)
{
    if (!d || !d->active_state || d->undo_busy) return;
    const ChatMsgItem *row0 = chat_msg_find(&d->msg_list, item_id);
    if (!row0 || row0->type != CHAT_ITEM_STATUS || row0->u.status.undo_state != CHAT_UNDO_SHOWN)
        return;
    /* The row names its record by a key Nutshell made (the serial), never by the
     * provider's call id, which may repeat or be empty. */
    char key[AI_TOOL_ID_MAX];
    snprintf(key, sizeof key, "%s", row0->u.status.undo_call_id);
    const unsigned serial = ai_settings_undo_key_serial(key);

    HWND hwnd = d->hwnd;
    AiSessionState *owner = d->active_state;
    const unsigned gen = d->session_gen;   /* only to see the session change under a modal question */
    const AiSettingsHost host = d->settings_host;

    /* 1. The gate: the AI assistant, the switch, the Settings window, the record. */
    AiSettingsUndoRec *rec = owner->settings_undo
        ? ai_settings_undo_find_serial(owner->settings_undo, serial) : NULL;
    if (rec && rec->used) return;   /* a second press of the same click */
    AiSettingsUndoStatus st = ai_settings_undo_gate(
        d->has_settings_host && host.settings_open ? host.settings_open(host.ctx) : 0,
        d->settings_tool_enabled,
        d->has_settings_host && host.ai_enabled ? host.ai_enabled(host.ctx) : 0,
        rec != NULL && d->has_settings_host && host.undo_plan && host.undo_apply);
    if (st != AIS_UNDO_OK) {
        undo_log(key, (int)st, 0, 0);
        undo_status_row(d, st);
        return;
    }

    /* 2. The plan, against the live values and the displayed session. */
    AiSettingsUndoPlan u;
    const int n = host.undo_plan(rec, d->approval_q.policy, &u, host.ctx);
    if (n <= 0) {
        /* Nothing can go back (every item changed since, or another session's): say so
         * once; the record is spent, as a later Undo would find the same. */
        char text[1024];
        (void)ai_settings_undo_row(&u, text, sizeof text);
        rec->used = 1;
        snprintf(rec->done_text, sizeof rec->done_text, "%s", text);
        ChatMsgItem *row = chat_msg_find_undo(&d->msg_list, key);
        if (row) {
            chat_msg_set_text(row, text);
            chat_msg_set_undo(row, NULL, CHAT_UNDO_DONE);
        }
        undo_log(key, (int)AIS_UNDO_OK, 0, 0);
        if (d->hChatList) chat_listview_invalidate(d->hChatList);
        return;
    }

    /* 3. Ask where the plan says to: one box. An Undo that widens what the AI may do
     * asks with the plan's own words (they name the Critical case too); one that only
     * lands on Critical with Auto-approve on asks as the strip does. */
    if (u.widens || u.needs_confirm) {
        d->undo_busy = 1;
        if (d->hTooltip) SendMessage(d->hTooltip, TTM_POP, 0, 0);
        int yes;
        if (u.widens) {
            char ask[1200];
            undo_ask_text(&u, ask, sizeof ask);
            yes = ai_chat_confirm_text(hwnd, ask, "Undo");
        } else {
            yes = ai_chat_confirm_critical_auto(hwnd);
        }
        /* The box pumps messages: the panel may have been closed, the list rebuilt
         * (item pointers and ids gone) and the log shifted. Look everything up again. */
        d = undo_reload(hwnd);
        if (!d) return;
        d->undo_busy = 0;
        if (!yes) {
            undo_log(key, (int)AIS_UNDO_DECLINED, 0, 0);
            undo_status_row(d, AIS_UNDO_DECLINED);
            return;
        }
        if (d->active_state != owner || d->session_gen != gen) {
            undo_log(key, (int)AIS_UNDO_MOVED, 0, 0);
            undo_status_row(d, AIS_UNDO_MOVED);
            return;
        }
        rec = owner->settings_undo ? ai_settings_undo_find_serial(owner->settings_undo, serial) : NULL;
        const int still = rec && !rec->used;
        st = ai_settings_undo_gate(host.settings_open ? host.settings_open(host.ctx) : 0,
                                   d->settings_tool_enabled,
                                   host.ai_enabled ? host.ai_enabled(host.ctx) : 0, still);
        if (st != AIS_UNDO_OK) {
            undo_log(key, (int)st, 0, 0);
            undo_status_row(d, st);
            return;
        }
        /* What was asked must still be what is applied: re-plan, and ask again (by
         * pressing Undo) if the values moved so that it now widens more. */
        AiSettingsUndoPlan u2;
        const int n2 = host.undo_plan(rec, d->approval_q.policy, &u2, host.ctx);
        if (n2 <= 0 || (u2.widens && !u.widens) || (u2.needs_confirm && !u.needs_confirm)) {
            undo_log(key, (int)AIS_UNDO_MOVED, 0, 0);
            undo_status_row(d, AIS_UNDO_MOVED);
            return;
        }
        u = u2;
    }

    /* 4. Apply: the settings through the host (validate, Save's apply, save), the
     * live session policy through the strip's own code (the box above was the
     * confirmation). The record is spent first, so a re-entrant click finds it used. */
    d->undo_busy = 1;
    rec->used = 1;
    int n_nonlive = 0, restored = 0;
    for (int i = 0; i < u.n; i++) {
        if (u.items[i].skip) continue;
        restored++;
        const AiSettingEntry *e = ai_settings_find(u.items[i].key);
        if (e && !e->live) n_nonlive++;
    }
    int saved = 1;
    if (n_nonlive > 0) saved = host.undo_apply(&u, host.ctx);

    d = undo_reload(hwnd);   /* the apply re-entered the panel's setters */
    if (!d) return;
    d->undo_busy = 0;
    /* The record is the owner's own, so only the owner has to be the displayed session
     * (a tab switch away and back does not matter: the policy is the session's). */
    if (u.has_live && d->active_state == owner)
        ai_chat_apply_policy_change(d, u.live_to);

    /* 5. The row: its words become the Undo row's, the button goes. */
    char text[1024];
    (void)ai_settings_undo_row(&u, text, sizeof text);
    rec = owner->settings_undo ? ai_settings_undo_find_serial(owner->settings_undo, serial) : NULL;
    if (rec) {
        rec->used = 1;
        snprintf(rec->done_text, sizeof rec->done_text, "%s", text);
    }
    ChatMsgItem *row = chat_msg_find_undo(&d->msg_list, key);
    if (row) {
        chat_msg_set_text(row, text);
        chat_msg_set_undo(row, NULL, CHAT_UNDO_DONE);
    }
    undo_log(key, (int)AIS_UNDO_OK, restored, saved);
    if (!saved) undo_status_row(d, AIS_UNDO_NOT_SAVED);
    if (d->hChatList) chat_listview_invalidate(d->hChatList);
}

#endif /* _WIN32 */
