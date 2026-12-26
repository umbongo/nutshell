/* src/core/voice_page.h -- everything the Voice settings page decides: what it
 * shows for the saved fields, which rows come and go, its captions, and what a
 * save writes back. Pure, no Win32. Design:
 * docs/superpowers/specs/2026-12-26-simpler-voice-design.md
 *
 * Every `s` passed here carries the assistant's provider, key and custom URL
 * that the page should judge by: the caller overlays the unsaved values of the
 * assistant's page first. */
#ifndef NUTSHELL_VOICE_PAGE_H
#define NUTSHELL_VOICE_PAGE_H

#include <stddef.h>
#include "../config/config.h"

#define VOICE_READER_WINDOWS "windows"

typedef struct {
    char provider[32];      /* the Provider list's selection */
    char url[512];          /* Custom's server address, else "" */
    int  follows;           /* the page follows the assistant (spec cases 1 and 2) */
    int  own_key;           /* the key box shows the saved stt_api_key */
    int  different;         /* the tickbox */
    char reader[32];        /* "windows" or a speech provider id: the read-aloud selection */
    int  keep_windows;      /* a saved Windows voice: the tick follows it until touched */
    int  never_set_up;
    int  pristine;          /* every saved voice field but Enable voice is at its default */
} VoicePageView;

void voice_page_open(const Settings *s, VoicePageView *v);

/* The saved key the box shows for `provider` (the key bound to it), else "". */
const char *voice_page_saved_key(const Settings *s, const char *provider);

int voice_page_same_can_read(const char *stt_provider);            /* mistral, gemini, custom */
const char *voice_page_same_reader(const char *stt_provider);      /* that id, or "windows" */

/* Empty key, the assistant's provider (Custom: the same normalised base), and the
 * assistant can transcribe and has a key or is Custom. */
int voice_page_uses_assistant(const Settings *s, const char *provider, const char *url,
                              const char *key);

/* The provider and address the page shows while it follows the assistant, for
 * an assistant changed on its own page. */
void voice_page_follow(const Settings *s, char *provider, size_t pcap, char *url, size_t ucap);

/* 1 when the key box shows the saved key of `provider`. Following an assistant
 * that can transcribe, its key is used and the box is empty. */
int voice_page_own_key(const Settings *s, const char *provider, int follows);

/* The model (live: the live text model) the box shows for `provider`: the saved
 * one for the saved provider, else "" (that provider's default). */
const char *voice_page_model_shown(const Settings *s, const char *saved_provider,
                                   const char *provider, int live);

typedef struct {
    int home;               /* it is the provider the page opens with */
    int follows, own_key;
    int set_url;            /* url is for the server address box */
    char url[512];
} VoicePagePick;

/* A provider chosen by hand. s is the saved settings with the assistant's
 * present fields: choosing what the page opens with for them restores it. */
void voice_page_choose(const Settings *s, const char *provider, VoicePagePick *out);

/* After the user edited the address or the key box (s as for choose): 1 when
 * they show what following the assistant shows. */
int voice_page_still_follows(const Settings *s, const char *provider, const char *url,
                             const char *key);
/* A box that showed no key and is empty again was not edited, unless a key kept
 * unreadable from another PC is held: emptying the box by hand then counts. */
int voice_page_key_touched(const char *key, int showed_key, int held);

/* 1 when the page as opened would store other voice settings than the file
 * holds while voice is on in it: Save is then on from the start. `page` is the
 * file with the pages' values read over it. */
int voice_page_unsaved_on_open(const Settings *file, const Settings *page);

/* "Show advanced settings" after a choice in either list. chose_custom: Custom
 * was just chosen, which ticks it. A tick the page made itself (*by_page) goes
 * when neither list is Custom (any_custom). */
int voice_page_advanced(int ticked, int *by_page, int chose_custom, int any_custom);

/* What an unsaved reading key was typed for: Custom (its address may still be
 * corrected), else the provider and base. */
void voice_page_typed_owner(const Settings *s, char *out, size_t cap);
/* 1 when s still reads with that and needs a key of its own for it. */
int voice_page_typed_applies(const Settings *s, const char *owner);

/* The tick after a provider change, while the user has not touched it. */
int voice_page_tick_after_provider(const VoicePageView *v, const char *new_provider);

/* 1 when the reader is the hearing provider on the same server, so one key does
 * both. reader_url is Custom's reading address, reader_base a built-in's edited
 * base ("" for its default). */
int voice_page_reader_shares(const char *provider, const char *url, const char *reader,
                             const char *reader_url, const char *reader_base);

typedef struct {
    const char *provider, *url, *key;
    int key_touched;        /* the user edited the key box since it was last filled */
    int showed_key;         /* the box was filled with a saved key (not empty) */
    int follows;            /* still following the assistant, nothing chosen by hand */
    int different;
    const char *reader;     /* read only when different */
    int pristine;           /* VoicePageView.pristine, as the saved settings were read */
} VoicePageChoice;

/* The page to the fields: use_ai, provider, url, key and its binding, engine,
 * reading provider and Custom's reading address. s->voice_enabled must already
 * be the tick. The reading key, voice, model and base boxes are the caller's,
 * written afterwards. */
void voice_page_apply(Settings *s, const VoicePageChoice *c);

/* 1 when apply would change nothing: voice off and never set up, with no key
 * typed. The caller then leaves the reading boxes unwritten too. */
int voice_page_leaves_alone(const Settings *s, const VoicePageChoice *c);

/* The reading Check's and Play's message for s (the page's copy): with nothing
 * set up the page shows one default provider, so a missing key is named for it. */
void voice_page_read_msg(const Settings *s, char *err, size_t cap);

/* 1 when there is a key to check: typed, saved or the assistant's. `reader` 0 for
 * the hearing provider's, 1 for the reading provider's. */
int voice_page_has_key(const Settings *s, int reader);

/* "When I finish speaking". */
typedef enum { VFIN_BOX = 0, VFIN_SEND, VFIN_CONVERSE, VFIN_COUNT } VoiceFinish;
const char *voice_finish_label(int f);
int voice_finish_from(int mode, int auto_send);
void voice_finish_apply(int f, int *mode, int *auto_send);   /* CONVERSE keeps auto_send */

typedef struct {
    int voice;              /* Enable voice ticked */
    int assistant;          /* Enable AI assistant ticked */
    const char *provider;
    int uses_assistant;     /* voice_page_uses_assistant() */
    int has_key;            /* the key box holds a key */
    int insecure;           /* the Custom server address is clear text */
    int different;
    const char *reader;     /* the list's selection, read only when different */
    int reader_shares;      /* voice_page_reader_shares() */
    int base_elsewhere;     /* unticked, but the edited reading address is another host's */
    int reader_insecure;    /* the reading address or base is clear text */
    int advanced;           /* Show advanced settings ticked */
    int finish;             /* VoiceFinish */
    int key_mode;           /* VoicePttMode */
    int check_status;       /* Check has something to say */
    int read_status;        /* the reading Check has something to say */
    int win_voice_missing;  /* the saved Windows voice is not installed */
    int no_uk_voice;
    int no_echo_cancel;
} VoicePageState;

typedef struct {
    int ai_note;            /* "needs the AI assistant" */
    int url, url_warning;
    int key_missing;
    int check_status;
    int read_with;          /* "Read aloud with" */
    int reader_url, reader_url_warning;
    int reader_key, reader_status, reader_goes;
    int shared_status;      /* the reading Check's result when it used the one key */
    int windows_voice;      /* the Voice row lists the Windows voices, else the provider's */
    int windows_reads;      /* "The Windows voice on this PC reads replies" */
    int win_voice_missing, no_uk_voice;
    int language, key_mode, mic_delay, gain, stt_model, live_model;
    int read_model, read_base, style;
    int pause, mute, duck_note, echo_note;
} VoicePageRows;

void voice_page_rows(const VoicePageState *in, VoicePageRows *out);

/* "Recordings, and replies you have read aloud, go to <host>" (reads_too) or
 * "Recordings go to <host>", after "Uses the AI assistant's key. " when it
 * does. "" when there is no host yet. */
void voice_page_goes_line(const char *provider, const char *url, int reads_too,
                          int uses_assistant, char *out, size_t cap);
/* "Replies you have read aloud go to <host>"; "" for Windows, an unknown reader
 * or no host yet. */
void voice_page_reads_line(const char *reader, const char *reader_url, const char *reader_base,
                           char *out, size_t cap);

/* Under Provider: "Hears you and reads replies aloud" (reads_too) or "Hears you". */
const char *voice_page_hears_line(int reads_too);
/* Under Talk key: how it works for this "When I finish speaking" and key mode. */
const char *voice_page_talk_line(int finish, int key_mode);
/* "Enter an API key for Mistral"; "" for an unknown provider. */
void voice_page_key_line(const char *provider, char *out, size_t cap);

#endif /* NUTSHELL_VOICE_PAGE_H */
