/* src/core/voice_page.c -- see voice_page.h. No logging: keys are user content. */
#include "voice_page.h"
#include "settings_same.h"
#include "voice_aispeech.h"
#include "voice_config.h"
#include "voice_stt.h"
#include "secure_zero.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int is(const char *a, const char *b)
{
    return a && b && strcmp(a, b) == 0;
}

static void copy_str(char *out, size_t cap, const char *in)
{
    size_t n = in ? strlen(in) : 0;
    if (cap == 0) return;
    if (n >= cap) n = cap - 1u;
    if (n) memmove(out, in, n);
    out[n] = '\0';
}

static int same_base(const char *a, const char *b)
{
    char x[512], y[512];
    return voice_base_url_normalise(a, x, sizeof x) &&
           voice_base_url_normalise(b, y, sizeof y) && strcmp(x, y) == 0;
}

static int assistant_can(const Settings *s)
{
    return voice_stt_use_ai_reason(s->ai_provider, s->ai_custom_url) == NULL;
}

/* The page's provider (and server) is the assistant's, whether or not it has a key. */
static int same_as_assistant(const Settings *s, const char *provider, const char *url)
{
    char base[512];
    if (!assistant_can(s) || !is(provider, s->ai_provider)) return 0;
    if (!is(provider, "custom")) return 1;
    return voice_stt_chat_base(s->ai_custom_url, base, sizeof base) && same_base(url, base);
}

const char *voice_page_saved_key(const Settings *s, const char *provider)
{
    SttTarget t;
    if (!s || !provider) return "";
    memset(&t, 0, sizeof t);
    copy_str(t.provider, sizeof t.provider, provider);
    return voice_stt_key(s, &t);
}

/* Every voice field but Enable voice at its default: compared with a copy whose
 * voice fields are reset, so a field voice_settings_default() sets is covered. */
static int fields_at_default(const Settings *s)
{
    Settings *d = (Settings *)malloc(sizeof(*d));
    if (!d) return 0;
    memcpy(d, s, sizeof(*d));
    voice_settings_default(d);
    d->voice_enabled = s->voice_enabled;
    d->voice_stt_use_ai = s->voice_stt_use_ai;   /* v1.3.52 wrote it off by itself */
    const int same = memcmp(d, s, sizeof(*d)) == 0;
    secure_zero(d, sizeof(*d));
    free(d);
    return same;
}

/* A blob kept from another PC, for `provider`. */
static int blob_of(const Settings *s, const char *provider)
{
    return s->stt_api_key_enc_preserved[0] &&
           is(s->stt_api_key_for[0] ? s->stt_api_key_for : s->voice_stt_provider, provider);
}

int voice_page_same_can_read(const char *stt_provider)
{
    return is(stt_provider, "mistral") || is(stt_provider, "gemini") || is(stt_provider, "custom");
}

const char *voice_page_same_reader(const char *stt_provider)
{
    if (!voice_page_same_can_read(stt_provider)) return VOICE_READER_WINDOWS;
    return voice_ais_provider_find(stt_provider)->id;
}

int voice_page_uses_assistant(const Settings *s, const char *provider, const char *url,
                              const char *key)
{
    if (!s || (key && key[0]) || !same_as_assistant(s, provider, url)) return 0;
    if (!s->voice_stt_use_ai && blob_of(s, provider)) return 0;   /* not switched to */
    return s->ai_api_key[0] != '\0' || is(provider, "custom");
}

void voice_page_follow(const Settings *s, char *provider, size_t pcap, char *url, size_t ucap)
{
    if (!s || !provider || !url || !pcap || !ucap) return;
    url[0] = '\0';
    if (assistant_can(s)) {
        copy_str(provider, pcap, s->ai_provider);
        if (is(s->ai_provider, "custom")) {
            char base[512];
            if (voice_stt_chat_base(s->ai_custom_url, base, sizeof base))
                copy_str(url, ucap, base);
        }
    } else if (voice_stt_source(s) == VSTT_UNSET) {
        copy_str(provider, pcap, VOICE_STT_PAGE_DEFAULT);
    } else {
        copy_str(provider, pcap, s->voice_stt_provider);
        if (is(s->voice_stt_provider, "custom")) copy_str(url, ucap, s->voice_stt_url);
    }
}

int voice_page_reader_shares(const char *provider, const char *url, const char *reader,
                             const char *reader_url, const char *reader_base)
{
    if (!is(provider, reader) || !voice_ais_provider_find(reader)) return 0;
    if (is(reader, "custom")) return same_base(url, reader_url);
    if (!reader_base || !reader_base[strspn(reader_base, " \t\r\n")]) return 1;
    const SttProvider *p = voice_stt_provider_find(provider);
    return p && voice_ais_same_origin(reader_base, p->base);
}

void voice_page_open(const Settings *s, VoicePageView *v)
{
    if (!v) return;
    memset(v, 0, sizeof *v);
    if (!s) return;
    v->pristine = fields_at_default(s);
    /* With voice on the file is in use (the Windows voice reads), even where
     * nothing can transcribe: no provider takes that over by itself. */
    v->never_set_up = v->pristine && !s->voice_enabled;
    /* A fresh file follows an assistant that can transcribe, whatever use_ai says. */
    v->follows = voice_stt_source(s) != VSTT_OWN || (v->never_set_up && assistant_can(s));
    if (v->follows) {
        voice_page_follow(s, v->provider, sizeof v->provider, v->url, sizeof v->url);
    } else {
        copy_str(v->provider, sizeof v->provider, s->voice_stt_provider);
        if (is(v->provider, "custom")) copy_str(v->url, sizeof v->url, s->voice_stt_url);
    }
    /* Case 1 shows an empty box; case 2 may hold a key parked for Mistral. */
    v->own_key = voice_page_own_key(s, v->provider, v->follows);

    const int ai = s->voice_speech_engine == VOICE_SPEECH_AI;
    const char *saved = ai ? s->voice_tts_provider : VOICE_READER_WINDOWS;
    const char *same = voice_page_same_reader(v->provider);
    v->keep_windows = !v->never_set_up && !ai;
    if (v->never_set_up) {
        v->different = is(v->provider, "custom");   /* a Custom server may not have speech */
        copy_str(v->reader, sizeof v->reader, v->different ? VOICE_READER_WINDOWS : same);
        return;
    }
    copy_str(v->reader, sizeof v->reader, saved);
    v->different = !is(saved, same) ||
                   (ai && !voice_page_reader_shares(v->provider, v->url, saved,
                                                    s->voice_tts_url, s->voice_tts_base));
}

int voice_page_own_key(const Settings *s, const char *provider, int follows)
{
    if (!s || (follows && assistant_can(s))) return 0;
    return voice_page_saved_key(s, provider)[0] != '\0';
}

const char *voice_page_model_shown(const Settings *s, const char *saved_provider,
                                   const char *provider, int live)
{
    if (!s || !is(provider, saved_provider)) return "";
    if (!s->voice_stt_use_ai && voice_stt_source(s) == VSTT_UNSET && !is(provider, s->voice_stt_provider))
        return "";                      /* it was chosen for the stored provider */
    return live ? s->voice_stt_live_model : s->voice_stt_model;
}

void voice_page_choose(const Settings *s, const char *provider, VoicePagePick *out)
{
    if (!out) return;
    memset(out, 0, sizeof *out);
    if (!s || !provider) return;
    VoicePageView v;
    voice_page_open(s, &v);
    out->home = is(provider, v.provider);
    out->set_url = is(provider, "custom");
    if (out->home) {
        out->follows = v.follows;
        out->own_key = v.own_key;
        copy_str(out->url, sizeof out->url, v.url);
        return;
    }
    out->own_key = voice_page_saved_key(s, provider)[0] != '\0';
    if (!out->set_url) return;
    copy_str(out->url, sizeof out->url, s->voice_stt_url);
    char base[512];
    if (!out->url[0] && is(s->ai_provider, "custom") &&
        voice_stt_chat_base(s->ai_custom_url, base, sizeof base))
        copy_str(out->url, sizeof out->url, base);
}

int voice_page_still_follows(const Settings *s, const char *provider, const char *url,
                             const char *key)
{
    if (!s || !provider || !url || !key) return 0;
    VoicePageView v;
    voice_page_open(s, &v);
    if (!v.follows || !is(provider, v.provider)) return 0;
    if (is(provider, "custom") && !is(url, v.url) && !same_base(url, v.url)) return 0;
    return is(key, v.own_key ? voice_page_saved_key(s, provider) : "");
}

int voice_page_key_touched(const char *key, int showed_key, int held)
{
    return (key && key[0]) || showed_key || held;
}

int voice_page_unsaved_on_open(const Settings *file, const Settings *page)
{
    return file && page && file->voice_enabled && !settings_same_voice(file, page);
}

int voice_page_advanced(int ticked, int *by_page, int chose_custom, int any_custom)
{
    if (!by_page) return ticked;
    if (chose_custom && !ticked) {
        *by_page = 1;
        return 1;
    }
    if (!any_custom && *by_page) {
        *by_page = 0;
        return 0;
    }
    return ticked;
}

void voice_page_typed_owner(const Settings *s, char *out, size_t cap)
{
    if (!out || !cap) return;
    out[0] = '\0';
    if (!s) return;
    if (is(s->voice_tts_provider, "custom")) copy_str(out, cap, "custom");
    else voice_ais_binding(s, out, cap);
}

int voice_page_typed_applies(const Settings *s, const char *owner)
{
    if (!s || !owner || s->voice_speech_engine != VOICE_SPEECH_AI ||
        voice_ais_key_shared(s) != VAIS_KEY_OWN) return 0;
    char now[CFG_STR_MAX];
    voice_page_typed_owner(s, now, sizeof now);
    return voice_ais_key_still_bound(owner, now);
}

int voice_page_tick_after_provider(const VoicePageView *v, const char *new_provider)
{
    if (!v) return 0;
    if (v->keep_windows) return !is(voice_page_same_reader(new_provider), VOICE_READER_WINDOWS);
    if (v->never_set_up) return is(new_provider, "custom");
    return v->different;
}

static void apply_key(Settings *s, const VoicePageChoice *c, const char *key)
{
    if (!c->key_touched) return;
    if (key[0]) {
        if (is(key, voice_page_saved_key(s, c->provider))) return;
        copy_str(s->stt_api_key, sizeof s->stt_api_key, key);
        copy_str(s->stt_api_key_for, sizeof s->stt_api_key_for, c->provider);
        config_secret_drop_stale_preserved(s->stt_api_key, s->stt_api_key_enc_preserved,
                                           sizeof s->stt_api_key_enc_preserved);
    } else if (c->showed_key && voice_page_saved_key(s, c->provider)[0]) {
        secure_zero(s->stt_api_key, sizeof s->stt_api_key);
        s->stt_api_key_for[0] = '\0';
    } else if (blob_of(s, c->provider)) {
        secure_zero(s->stt_api_key_enc_preserved, sizeof s->stt_api_key_enc_preserved);
        s->stt_api_key_for[0] = '\0';
    }
}

static void apply_reader(Settings *s, const VoicePageChoice *c)
{
    const char *reader = c->different ? c->reader : voice_page_same_reader(c->provider);
    if (!reader || !reader[0]) return;
    if (is(reader, VOICE_READER_WINDOWS)) {
        s->voice_speech_engine = VOICE_SPEECH_WINDOWS;
        return;
    }
    s->voice_speech_engine = VOICE_SPEECH_AI;
    if (!is(reader, s->voice_tts_provider)) (void)voice_ais_set_provider(s, reader);
    if (c->different) return;
    /* Unticked: the same server as the one that hears. */
    if (is(reader, "custom")) {
        /* An address that is not one is copied as typed, so reading is refused
         * and nothing goes to the old server. */
        char base[512];
        if (!voice_base_url_normalise(c->url, base, sizeof base))
            copy_str(s->voice_tts_url, sizeof s->voice_tts_url, c->url);
        else if (!same_base(s->voice_tts_url, base))
            copy_str(s->voice_tts_url, sizeof s->voice_tts_url, base);
    } else if (!voice_page_reader_shares(c->provider, c->url, reader, "", s->voice_tts_base)) {
        s->voice_tts_base[0] = '\0';
    }
}

int voice_page_leaves_alone(const Settings *s, const VoicePageChoice *c)
{
    if (!s || !c) return 0;
    const int typed = c->key_touched && c->key && c->key[0];
    /* c->pristine, not the fields: the page has written into s by a second read. */
    return !s->voice_enabled && !typed && c->pristine;
}

void voice_page_apply(Settings *s, const VoicePageChoice *c)
{
    if (!s || !c || !c->provider) return;
    const char *key = c->key ? c->key : "";
    const char *url = c->url ? c->url : "";
    if (voice_page_leaves_alone(s, c)) return;

    /* Spec case 2 with nothing chosen: a later change of assistant still works. */
    const int leave = c->follows && !key[0] && voice_stt_source(s) == VSTT_UNSET;
    apply_key(s, c, key);
    if (!leave) {
        /* A blob from another PC still counts on its own one, until the box is touched. */
        const int hold = !s->voice_stt_use_ai && blob_of(s, c->provider) && !c->key_touched;
        if (!key[0] && !hold && same_as_assistant(s, c->provider, url)) {
            s->voice_stt_use_ai = 1;
        } else {
            /* A key with no binding belongs to the provider being replaced. */
            if ((s->stt_api_key[0] || s->stt_api_key_enc_preserved[0]) && !s->stt_api_key_for[0] &&
                !is(c->provider, s->voice_stt_provider))
                copy_str(s->stt_api_key_for, sizeof s->stt_api_key_for, s->voice_stt_provider);
            s->voice_stt_use_ai = 0;
            copy_str(s->voice_stt_provider, sizeof s->voice_stt_provider, c->provider);
            if (is(c->provider, "custom"))
                copy_str(s->voice_stt_url, sizeof s->voice_stt_url, url);
        }
    }
    if (!leave || c->different) apply_reader(s, c);
    /* OpenAI chosen to read while nothing is set up: with use_ai off the untouched
     * default (OpenAI too) would offer it its missing key. Stored as a fresh file
     * has it, the reader's own key is the one. */
    if (leave && c->different && s->voice_speech_engine == VOICE_SPEECH_AI &&
        is(s->voice_tts_provider, "openai"))
        s->voice_stt_use_ai = 1;
}

/* ---- When I finish speaking ---- */

const char *voice_finish_label(int f)
{
    if (f == VFIN_SEND) return "Send them straight away";
    if (f == VFIN_CONVERSE) return "Hold a conversation";
    return "Put my words in the message box";
}

int voice_finish_from(int mode, int auto_send)
{
    if (mode == VOICE_MODE_CONVERSATION) return VFIN_CONVERSE;
    return auto_send ? VFIN_SEND : VFIN_BOX;
}

void voice_finish_apply(int f, int *mode, int *auto_send)
{
    if (!mode || !auto_send) return;
    if (f == VFIN_CONVERSE) {
        *mode = VOICE_MODE_CONVERSATION;
        return;
    }
    *mode = VOICE_MODE_DICTATION;
    *auto_send = f == VFIN_SEND;
}

/* ---- Rows ---- */

void voice_page_rows(const VoicePageState *in, VoicePageRows *out)
{
    if (!out) return;
    memset(out, 0, sizeof *out);
    if (!in) return;
    const int custom = is(in->provider, "custom");
    const char *reader = in->different ? in->reader : voice_page_same_reader(in->provider);
    const int windows = !reader || is(reader, VOICE_READER_WINDOWS);
    const VoiceAisProvider *p = windows ? NULL : voice_ais_provider_find(reader);
    const int conv = in->finish == VFIN_CONVERSE;

    out->ai_note = !in->assistant;
    out->url = custom;
    out->url_warning = custom && in->insecure;
    out->key_missing = in->voice && !in->has_key && !in->uses_assistant && !custom;
    out->check_status = in->check_status != 0;

    out->read_with = in->different != 0;
    /* A Custom reading address always shows: hiding it once it matched would take
     * the box away while it is being typed in. */
    out->reader_url = in->different && is(reader, "custom");
    /* Unticked, one key does both unless the address was moved to another host. */
    out->reader_key = !windows && !in->reader_shares && (in->different || in->base_elsewhere);
    out->reader_status = out->reader_key && in->read_status;
    out->reader_goes = out->reader_key;
    out->shared_status = !out->reader_key && !windows && in->read_status != 0;
    out->windows_voice = windows;
    out->windows_reads = !in->different && windows;
    out->win_voice_missing = windows && in->win_voice_missing;
    out->no_uk_voice = windows && in->no_uk_voice;

    /* A built-in's moved address is warned about under its "go to" line while
     * Advanced is closed, else beside its box (the row table picks one). */
    out->reader_url_warning = in->reader_insecure &&
                              (out->reader_url || (out->reader_goes && p && !is(p->id, "custom")));
    out->echo_note = conv && in->no_echo_cancel;
    if (!in->advanced) return;
    out->language = 1;
    out->key_mode = !conv;
    out->mic_delay = out->key_mode && in->key_mode == VOICE_MODE_HOLD;
    out->gain = 1;
    out->stt_model = 1;
    out->live_model = is(in->provider, "openai") || is(in->provider, "mistral");
    out->read_model = !windows && (!p || p->has_model);
    out->read_base = p && !is(p->id, "custom");
    out->reader_url_warning = out->reader_url_warning ||
                              (out->read_base && in->reader_insecure);
    out->style = p && p->style;
    out->pause = conv;
    out->mute = conv;
    out->duck_note = conv;
}

/* ---- Captions ---- */

/* host[:port] of a URL, without any user@ part. */
static void host_of(const char *url, char *out, size_t cap)
{
    out[0] = '\0';
    if (!url) return;
    while (*url == ' ' || *url == '\t') url++;
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    size_t n = strcspn(p, "/?# \t\r\n");
    for (size_t i = n; i > 0; i--)
        if (p[i - 1] == '@') { p += i; n -= i; break; }
    if (n >= cap) n = cap - 1u;
    memcpy(out, p, n);
    out[n] = '\0';
}

void voice_page_goes_line(const char *provider, const char *url, int reads_too,
                          int uses_assistant, char *out, size_t cap)
{
    if (!out || !cap) return;
    out[0] = '\0';
    const SttProvider *p = voice_stt_provider_find(provider);
    if (!p) return;
    char host[256];
    host_of(is(p->id, "custom") ? url : p->base, host, sizeof host);
    if (!host[0]) return;
    (void)snprintf(out, cap, "%sRecordings%s to %s",
                   uses_assistant ? "Uses the AI assistant's key. " : "",
                   reads_too ? ", and replies you have read aloud, go" : " go", host);
}

void voice_page_reads_line(const char *reader, const char *reader_url, const char *reader_base,
                           char *out, size_t cap)
{
    if (!out || !cap) return;
    out[0] = '\0';
    const VoiceAisProvider *p = voice_ais_provider_find(reader);
    if (!p) return;
    char host[256];
    host_of(is(p->id, "custom") ? reader_url
            : (reader_base && reader_base[0]) ? reader_base : p->base, host, sizeof host);
    if (host[0]) (void)snprintf(out, cap, "Replies you have read aloud go to %s", host);
}

const char *voice_page_hears_line(int reads_too)
{
    return reads_too ? "Hears you and reads replies aloud" : "Hears you";
}

const char *voice_page_talk_line(int finish, int key_mode)
{
    if (finish == VFIN_CONVERSE) return "Press to start talking, again to end";
    if (key_mode == VOICE_MODE_HOLD) return "Hold it while you speak";
    return "Press to start, press again to stop";
}

void voice_page_key_line(const char *provider, char *out, size_t cap)
{
    if (!out || !cap) return;
    out[0] = '\0';
    const SttProvider *p = voice_stt_provider_find(provider);
    if (p) (void)snprintf(out, cap, "Enter an API key for %s", p->label);
}

void voice_page_read_msg(const Settings *s, char *err, size_t cap)
{
    if (!s || !err || !cap) return;
    if (voice_stt_source(s) == VSTT_UNSET && is(s->voice_tts_provider, VOICE_STT_PAGE_DEFAULT) &&
        !voice_page_has_key(s, 1))
        voice_stt_no_key_msg(s, err, cap);
}

int voice_page_has_key(const Settings *s, int reader)
{
    if (!s) return 0;
    if (!reader) {
        SttTarget t;
        return voice_stt_resolve(s, &t, NULL, 0) && voice_stt_key(s, &t)[0];
    }
    VoiceAisTarget t;
    memset(&t, 0, sizeof t);
    t.key_from = (VoiceAisKey)voice_ais_key_shared(s);
    return voice_ais_key(s, &t)[0] != '\0';
}
