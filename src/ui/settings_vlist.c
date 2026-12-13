#include <winsock2.h>   /* before windows.h (winhttp_open.h, voice_lists_win.h) */
#include "settings_vlist.h"
#include "settings_internal.h"
#include "ns_scale.h"
#include "ai_netcancel.h"
#include "worker_life.h"
#include "secure_zero.h"
#include "dlog.h"
#include "voice_combo_utf8.h"
#include "voice_config.h"
#include "voice_gate.h"
#include "voice_aispeech.h"
#include "voice_lists.h"
#include "voice_lists_win.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32

/* ---- Refresh the speech and speech-to-text lists ---------------------------- *
 * One worker per block (0 the AI speech rows, 1 the speech-to-text rows), started by a click on
 * a refresh button, on the FetchModelsCtx pattern: a WorkerLife, an AiNetCancel, the window's
 * thread-join list. The worker never reads the dialog. The result comes back as
 * WM_VOICE_LIST_DONE with the fetch's id, resolved against what the window still holds, so a
 * result for a fetch that was cancelled is dropped unread. */

typedef struct VoiceListCtx {
    WorkerLife  life;
    unsigned    id;
    AiNetCancel nc;                    /* fired by a change to the block, and when Settings closes */
    HWND        hwnd;
    int         block;
    VoiceListAsk asks[2];
    size_t      n_asks;
    char        key[CFG_STR_MAX];      /* wiped by the worker as soon as the fetch is over */
    long long   now;
    VoiceList   out[VL_ROW_COUNT];
    VoiceListResult res[VL_ROW_COUNT];
    char        status[384];
} VoiceListCtx;

static void vlist_ctx_release(VoiceListCtx *ctx)
{
    if (!ctx || !worker_life_release(&ctx->life)) return;
    secure_zero(ctx->key, sizeof(ctx->key));
    for (int i = 0; i < VL_ROW_COUNT; i++) voice_list_free(&ctx->out[i]);
    secure_zero(ctx, sizeof(*ctx));
    free(ctx);
}

static DWORD WINAPI voice_list_thread(LPVOID param)
{
    VoiceListCtx *ctx = (VoiceListCtx *)param;
    dlog_set_thread_tag("set");
    (void)voice_lists_fetch(ctx->asks, ctx->n_asks, ctx->key, ctx->now, ctx->out, ctx->res, &ctx->nc);
    secure_zero(ctx->key, sizeof(ctx->key));
    voice_list_status(&ctx->asks[0], ctx->res, ctx->status, sizeof(ctx->status));
    if (!ai_nc_cancelled(&ctx->nc))
        (void)PostMessage(ctx->hwnd, WM_VOICE_LIST_DONE, (WPARAM)ctx->id, (LPARAM)ctx->block);
    vlist_ctx_release(ctx);
    return 0;
}

static unsigned long long vlist_fnv(unsigned long long h, const char *s)
{
    for (; s && *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211ULL; }
    h ^= 0xFF;                                    /* a field boundary */
    h *= 1099511628211ULL;
    return h;
}

/* What a block's fetch depends on, as a hash: the two ticks, whether voice is saved on, and the
 * block's provider, Base URL, key and Use current AI assistant. A different hash is a change
 * that cancels the fetch and clears the line (refresh spec 6). c is the page copy. */
static void voice_list_sigs_of(SettingsDlgData *d, const Settings *c, unsigned long long sig[2])
{
    unsigned long long h = 1469598103934665603ULL;
    char flags[8];
    snprintf(flags, sizeof(flags), "%d%d%d%d", voice_ai_ticked(d), voice_ticked(d), voice_gate_on(),
             c->voice_stt_use_ai);
    h = vlist_fnv(h, flags);
    unsigned long long a = vlist_fnv(h, c->voice_tts_provider);
    a = vlist_fnv(a, c->voice_tts_url);
    a = vlist_fnv(a, c->voice_tts_base);
    a = vlist_fnv(a, c->tts_api_key);
    a = vlist_fnv(a, c->stt_api_key);                    /* a shared key follows the speech-to-text one */
    a = vlist_fnv(a, c->voice_stt_provider);
    a = vlist_fnv(a, c->voice_stt_url);
    unsigned long long b = vlist_fnv(h, c->voice_stt_provider);
    b = vlist_fnv(b, c->voice_stt_url);
    b = vlist_fnv(b, c->stt_api_key);
    if (c->voice_stt_use_ai) {                           /* its key and host are the assistant's */
        char buf[CFG_STR_MAX];
        buf[0] = '\0';
        GetDlgItemText(d->hPage, IDC_AI_KEY_EDIT, buf, (int)sizeof(buf));
        b = vlist_fnv(b, buf);
        buf[0] = '\0';
        GetDlgItemText(d->hPage, IDC_AI_CUSTOM_URL, buf, (int)sizeof(buf));
        b = vlist_fnv(b, buf);
        snprintf(buf, sizeof(buf), "%d", (int)SendDlgItemMessage(d->hPage, IDC_AI_PROVIDER_COMBO, CB_GETCURSEL, 0, 0));
        b = vlist_fnv(b, buf);
        secure_zero(buf, sizeof(buf));
    }
    sig[0] = a;
    sig[1] = b;
}

static int voice_list_sigs(SettingsDlgData *d, unsigned long long sig[2])
{
    Settings *c = voice_page_copy(d);
    if (!c) return 0;
    voice_list_sigs_of(d, c, sig);
    voice_page_free(c);
    return 1;
}

int voice_list_status_shown(const SettingsDlgData *d, int block)
{
    return d->hVoiceListStatus[block] && GetWindowTextLength(d->hVoiceListStatus[block]) > 0;
}

/* Sets a block's line; the row shows while it has text (voice_speech_apply and voice_rows_apply
 * read it). The caller syncs the rows. */
static void voice_list_status_put(SettingsDlgData *d, int block, const char *text, unsigned long long sig)
{
    if (!d->hVoiceListStatus[block]) return;
    wchar_t w[512], now[512];
    if (MultiByteToWideChar(CP_UTF8, 0, text, -1, w, (int)(sizeof(w) / sizeof(w[0]))) <= 0) w[0] = L'\0';
    now[0] = L'\0';
    GetWindowTextW(d->hVoiceListStatus[block], now, (int)(sizeof(now) / sizeof(now[0])));
    if (wcscmp(w, now) != 0) SetWindowTextW(d->hVoiceListStatus[block], w);
    d->vlist_status_sig[block] = sig;
}

static void voice_list_cancel(SettingsDlgData *d, int block)
{
    VoiceListCtx *ctx = d->vlist[block];
    if (!ctx) return;
    d->vlist[block] = NULL;
    ai_nc_fire(&ctx->nc);                    /* the blocked request returns now */
    worker_life_cancel(&ctx->life);
    vlist_ctx_release(ctx);                  /* the window's reference; the worker frees the rest */
    thread_join_reap(&d->vlist_thread);
}

/* The two blocks' state for the page as it is now: cancel a fetch whose block changed, clear a line
 * that was for another state, and write the line voice needs saving first. Called by every sync. */
void voice_list_sync(SettingsDlgData *d)
{
    if (!d || !d->hVoiceListStatus[0]) return;
    unsigned long long sig[2] = {0, 0};
    if (!voice_list_sigs(d, sig)) return;
    const int ticked = voice_ai_ticked(d) && voice_ticked(d);
    const int unsaved = ticked && !voice_gate_on();
    for (int b = 0; b < 2; b++) {
        if (d->vlist[b] && (sig[b] != d->vlist_sig[b] || !ticked)) {
            voice_list_cancel(d, b);
            voice_list_status_put(d, b, "", sig[b]);
        }
        if (d->vlist[b]) continue;                       /* busy: its line says so */
        if (unsaved) {
            voice_list_status_put(d, b, VOICE_LIST_SAVE_FIRST, sig[b]);
        } else if (voice_list_status_shown(d, b)) {
            char txt[64];
            voice_combo_text_utf8(d->hVoiceListStatus[b], txt, sizeof(txt));   /* any window's text, as UTF-8 */
            if (!ticked || d->vlist_status_sig[b] != sig[b] || strcmp(txt, VOICE_LIST_SAVE_FIRST) == 0)
                voice_list_status_put(d, b, "", sig[b]);   /* for another state, or voice is saved on now */
        }
    }
}

/* The four refresh buttons, enabled last (refresh spec 6): both ticks, voice saved on, the row
 * shown by the caller's layout, the provider has a list for it, and the block is not fetching. */
void voice_list_buttons(SettingsDlgData *d)
{
    if (!d || !d->hPage) return;
    const int on = voice_ai_ticked(d) && voice_ticked(d) && voice_gate_on();
    const VoiceAisProvider *tp = voice_ais_page_provider(d);
    const SttProvider *sp = voice_effective_provider(d);
    struct { int id; int block; VoiceListRow row; const char *prov; } b[4] = {
        { IDC_VOICE_AI_MODEL_REFRESH, 0, VL_ROW_TTS_MODEL, tp ? tp->id : NULL },
        { IDC_VOICE_AI_VOICE_REFRESH, 0, VL_ROW_TTS_VOICE, tp ? tp->id : NULL },
        { IDC_VOICE_MODEL_REFRESH,    1, VL_ROW_STT_MODEL, sp ? sp->id : NULL },
        { IDC_VOICE_LIVE_REFRESH,     1, VL_ROW_STT_LIVE,  sp ? sp->id : NULL },
    };
    for (int i = 0; i < 4; i++) {
        HWND h = GetDlgItem(d->hPage, b[i].id);
        if (!h) continue;
        const int en = on && !d->vlist[b[i].block] && b[i].prov &&
                       voice_list_can(b[i].row, b[i].prov) != VL_NONE;
        EnableWindow(h, en ? TRUE : FALSE);
    }
}

/* Refills a combo with the merged list and puts back the text it had, listed or not (an empty
 * value stays empty, so the cue banner still shows). */
static void voice_list_fill(SettingsDlgData *d, const VoiceListCtx *ctx, VoiceListRow row)
{
    const VoiceListAsk *a = &ctx->asks[0];
    for (size_t i = 0; i < ctx->n_asks; i++)
        if (ctx->asks[i].row == row) a = &ctx->asks[i];
    int id = 0;
    const char *const *seeds = NULL;
    if (row == VL_ROW_TTS_MODEL || row == VL_ROW_TTS_VOICE) {
        const VoiceAisProvider *p = voice_ais_provider_find(a->provider);
        id = row == VL_ROW_TTS_MODEL ? IDC_VOICE_AI_MODEL : IDC_VOICE_AI_VOICE;
        if (p) seeds = row == VL_ROW_TTS_MODEL ? p->models : p->voices;
    } else if (row == VL_ROW_STT_MODEL) {
        const SttProvider *p = voice_stt_provider_find(a->provider);
        id = IDC_VOICE_MODEL;
        if (p) seeds = p->models;
    } else {
        id = IDC_VOICE_LIVE_MODEL;
        seeds = voice_live_models(strcmp(a->provider, "mistral") == 0 ? VLP_MISTRAL : VLP_OPENAI);
    }
    HWND cmb = GetDlgItem(d->hPage, id);
    if (!cmb) return;
    static const char *const none[] = {NULL};
    const size_t cap = 600u * 1024u;
    char *buf = (char *)malloc(cap);
    if (!buf) return;
    wchar_t cur[CFG_STR_MAX];
    cur[0] = L'\0';
    GetWindowTextW(cmb, cur, (int)(sizeof(cur) / sizeof(cur[0])));
    size_t n = voice_list_merge(a, row, &ctx->out[row], seeds ? seeds : none, buf, cap);
    SendMessage(cmb, CB_RESETCONTENT, 0, 0);
    const char *q = buf;
    for (size_t i = 0; i < n; i++) {
        (void)voice_combo_add_utf8(cmb, q);
        q += strlen(q) + 1;
    }
    SetWindowTextW(cmb, cur);
    if (row == VL_ROW_TTS_VOICE) SendMessage(cmb, CB_SETDROPPEDWIDTH, (WPARAM)ns_scale(360, d->dpi), 0);
    secure_zero(buf, cap);
    free(buf);
}

/* A refresh button was clicked: resolve the block as Play sample does (or Test, for speech to
 * text), copy the key, start the worker. A resolve failure sends nothing and says why. */
void voice_list_start(SettingsDlgData *d, int block)
{
    if (!d || d->vlist[block]) return;
    if (!voice_gate_on()) return;                        /* voice off: no thread, nothing sent */
    Settings *c = voice_page_copy(d);
    if (!c) return;
    unsigned long long sig[2];
    voice_list_sigs_of(d, c, sig);
    VoiceListCtx *ctx = (VoiceListCtx *)calloc(1, sizeof(*ctx));
    char err[200];
    err[0] = '\0';
    int ok = 0;
    if (ctx) {
        if (block == 0) {
            VoiceAisTarget t;
            if (!voice_ais_resolve(c, &t, err, sizeof(err))) {
                ok = 0;
            } else {
                const char *k = voice_ais_key(c, &t);
                snprintf(ctx->key, sizeof(ctx->key), "%s", k ? k : "");
                const VoiceListRow rows[2] = {VL_ROW_TTS_MODEL, VL_ROW_TTS_VOICE};
                for (int i = 0; i < 2; i++)
                    if (voice_list_can(rows[i], t.provider) != VL_NONE &&
                        voice_list_ask_tts(c, &t, rows[i], &ctx->asks[ctx->n_asks])) ctx->n_asks++;
                ok = ctx->n_asks > 0;
            }
        } else {
            SttTarget t;
            if (c->voice_stt_use_ai) {                    /* the assistant's values on its own page */
                int sel = (int)SendDlgItemMessage(d->hPage, IDC_AI_PROVIDER_COMBO, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < NUM_AI_PROVIDERS)
                    snprintf(c->ai_provider, sizeof(c->ai_provider), "%s", k_ai_providers[sel]);
                GetDlgItemText(d->hPage, IDC_AI_KEY_EDIT, c->ai_api_key, (int)sizeof(c->ai_api_key));
                GetDlgItemText(d->hPage, IDC_AI_CUSTOM_URL, c->ai_custom_url, (int)sizeof(c->ai_custom_url));
            }
            if (!voice_stt_resolve(c, &t, err, sizeof(err))) {
                ok = 0;
            } else {
                snprintf(ctx->key, sizeof(ctx->key), "%s", t.key_from_chat ? c->ai_api_key : c->stt_api_key);
                if (!voice_list_stt_key_ok(&t, ctx->key)) {   /* keyless is for Custom only */
                    snprintf(err, sizeof(err), "%s", voice_list_stt_key_msg(&t));
                    ok = 0;
                } else {
                    ok = voice_list_ask_stt(c, &t, &ctx->asks[0]);
                }
                ctx->n_asks = ok ? 1u : 0u;
            }
        }
    }
    voice_page_free(c);
    if (!ok) {
        if (!err[0]) snprintf(err, sizeof(err), "This provider has no list to fetch.");
        if (ctx) { secure_zero(ctx, sizeof(*ctx)); free(ctx); }
        voice_list_status_put(d, block, err, sig[block]);
        voice_enable_sync(d);
        return;
    }
    worker_life_init(&ctx->life);
    ai_nc_init(&ctx->nc);
    ctx->id = worker_life_next_id();
    ctx->hwnd = GetParent(d->hPage);
    ctx->block = block;
    ctx->now = (long long)time(NULL);
    HANDLE ht = CreateThread(NULL, 0, voice_list_thread, ctx, 0, NULL);
    if (!ht) {
        secure_zero(ctx, sizeof(*ctx));
        free(ctx);
        voice_list_status_put(d, block, "Could not start the check.", sig[block]);
        voice_enable_sync(d);
        return;
    }
    d->vlist[block] = ctx;
    d->vlist_sig[block] = sig[block];
    thread_join_add(&d->vlist_thread, ht);
    voice_list_status_put(d, block, VOICE_LIST_BUSY, sig[block]);
    voice_enable_sync(d);
}

/* A worker finished: take its result if it is still this block's. */
void voice_list_done(SettingsDlgData *d, unsigned id, int block)
{
    if (!d || block < 0 || block > 1) return;
    VoiceListCtx *ctx = d->vlist[block];
    if (!ctx || ctx->id != id) return;                    /* a cancelled fetch: nothing to read */
    d->vlist[block] = NULL;
    thread_join_reap(&d->vlist_thread);
    unsigned long long sig[2] = {0, 0};
    if (!voice_list_sigs(d, sig) || sig[block] != d->vlist_sig[block]) {
        vlist_ctx_release(ctx);                           /* the block changed meanwhile */
        voice_enable_sync(d);
        return;
    }
    const VoiceListRow rows[2] = {block == 0 ? VL_ROW_TTS_MODEL : VL_ROW_STT_MODEL,
                                  block == 0 ? VL_ROW_TTS_VOICE : VL_ROW_STT_LIVE};
    for (int i = 0; i < 2; i++)
        if (ctx->res[rows[i]].o == VLR_OK) voice_list_fill(d, ctx, rows[i]);
    voice_list_status_put(d, block, ctx->status, sig[block]);
    vlist_ctx_release(ctx);
    voice_enable_sync(d);
}

/* The AI voice combo's pick: only the id is kept (an ElevenLabs entry shows as "Name . id"). The
 * combo writes the item's text into its edit after the notification, so this runs from a post. */
void voice_list_pick(SettingsDlgData *d)
{
    HWND cmb = GetDlgItem(d->hPage, IDC_VOICE_AI_VOICE);
    if (!cmb) return;
    LRESULT sel = SendMessage(cmb, CB_GETCURSEL, 0, 0);
    if (sel < 0) return;
    wchar_t w[320];
    if (SendMessageW(cmb, CB_GETLBTEXTLEN, (WPARAM)sel, 0) >= (LRESULT)(sizeof(w) / sizeof(w[0]))) return;
    if (SendMessageW(cmb, CB_GETLBTEXT, (WPARAM)sel, (LPARAM)w) < 0) return;
    char shown[CFG_STR_MAX], val[CFG_STR_MAX];
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, shown, (int)sizeof(shown), NULL, NULL) <= 0) return;
    if (!voice_list_value(shown, val, sizeof(val))) return;
    MultiByteToWideChar(CP_UTF8, 0, val, -1, w, (int)(sizeof(w) / sizeof(w[0])));
    SetWindowTextW(cmb, w);
}

void voice_list_close(SettingsDlgData *d)
{
    for (int vb = 0; vb < 2; vb++)
        if (d->vlist[vb]) {
            ai_nc_fire(&d->vlist[vb]->nc);
            worker_life_cancel(&d->vlist[vb]->life);
        }
    (void)thread_join_wait(&d->vlist_thread, 1000);
    for (int vb = 0; vb < 2; vb++) {
        vlist_ctx_release(d->vlist[vb]);
        d->vlist[vb] = NULL;
    }
    thread_join_detach_all(&d->vlist_thread);
}

#endif /* _WIN32 */
