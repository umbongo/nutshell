/* voice_lists_win.c -- one block's list fetch. See the header. */
#include <winsock2.h>
#include <windows.h>
#include <winhttp.h>
#include "voice_lists_win.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ai_http.h"
#include "dlog.h"
#include "secure_zero.h"
#include "voice_aispeech.h"
#include "voice_ais_shapes.h"
#include "voice_net_win.h"
#include "winhttp_open.h"

#define LIST_RECV_MS 30000
#define LIST_SEND_MS 10000

static void clear_results(VoiceListResult res[VL_ROW_COUNT])
{
    memset(res, 0, sizeof(VoiceListResult) * VL_ROW_COUNT);
    for (int i = 0; i < VL_ROW_COUNT; i++) res[i].code = -1;
}

static void set_net(VoiceListResult *r, const char *why)
{
    memset(r, 0, sizeof(*r));
    r->o = VLR_NET;
    r->code = -1;
    snprintf(r->detail, sizeof(r->detail), "%s", why);
}

static const char *kind_of(VoiceListRow row)
{
    return row == VL_ROW_TTS_MODEL ? "tts_model" : row == VL_ROW_TTS_VOICE ? "tts_voice" : "stt";
}

/* "<prefix><key>" on the heap, *cap its allocation; NULL for no key, a key that cannot go in a
 * header (a byte below 0x20 or 0x7F), or no memory. */
static char *auth_line(const char *prefix, const char *key, size_t *cap)
{
    if (!prefix || !voice_ais_key_header_safe(key)) return NULL;
    *cap = strlen(prefix) + strlen(key) + 1;
    char *line = (char *)malloc(*cap);
    if (line) snprintf(line, *cap, "%s%s", prefix, key);
    return line;
}

/* One row (all passes, all pages) of `a` into lists[pass]. *r is the row's outcome; *pages the
 * requests sent; 1 when the block goes on, 0 after a key refusal or a cancel. */
static int fetch_row(HINTERNET sess, const VoiceListAsk *a, const char *key, VoiceList lists[2],
                     VoiceListResult *r, int *pages, AiNetCancel *nc)
{
    const int passes = voice_list_passes(a);
    const size_t klen = key ? strlen(key) : 0;
    memset(r, 0, sizeof(*r));
    r->code = -1;
    r->o = VLR_OK;
    for (int pass = 0; pass < passes; pass++) {
        char cursor[600] = "";
        for (int page = 0; page < VL_MAX_PAGES; page++) {
            VoiceListReq req;
            if (!voice_list_plan(a, pass, cursor, &req)) {
                if (page == 0) { memset(r, 0, sizeof(*r)); r->code = -1; r->o = VLR_BAD; return 1; }
                break;                                           /* a cursor that does not fit: stop */
            }
            char *auth = NULL;
            size_t auth_cap = 0;
            if (klen > 0) {
                auth = auth_line(req.auth, key, &auth_cap);
                if (!auth) {
                    memset(r, 0, sizeof(*r));                     /* nothing was sent: not a network failure */
                    r->o = VLR_BADKEY;
                    r->code = -1;
                    return 1;
                }
            }
            const char *hdrs[2] = {auth, NULL};
            AiHttpResponse resp;
            memset(&resp, 0, sizeof(resp));
            int rc;
            if (req.post)
                rc = ai_http_post_ct_max(sess, req.url, hdrs, "application/json", req.body,
                                         strlen(req.body), LIST_SEND_MS, LIST_RECV_MS, VL_MAX_REPLY,
                                         &resp, nc);
            else
                rc = ai_http_get_ex(sess, req.url, hdrs, VL_MAX_REPLY, LIST_RECV_MS, &resp, nc);
            if (auth) { secure_zero(auth, auth_cap); free(auth); }
            secure_zero(req.url, sizeof(req.url));
            (*pages)++;

            VoiceListResult pr;
            voice_list_classify(a->provider, rc, resp.status_code, resp.error, resp.body, resp.body_len,
                                ai_nc_cancelled(nc), &pr);
            cursor[0] = '\0';
            if (pr.o == VLR_OK) {
                if (!voice_list_parse(a, pass, resp.body, resp.body_len, &lists[pass], cursor, sizeof(cursor)))
                    pr.o = VLR_BAD;
            }
            if (resp.body) secure_zero(resp.body, resp.body_len + 1);
            secure_zero(resp.error, sizeof(resp.error));
            ai_http_response_free(&resp);

            if (pr.o == VLR_CANCELLED || pr.o == VLR_KEY) {      /* these end the block */
                *r = pr;
                return 0;
            }
            if (pr.o != VLR_OK) {
                if (pass == 0 && page > 0) break;                /* a later page failed: what was read stays */
                *r = pr;                                         /* the row fails (also the second pass) */
                return 1;
            }
            *r = pr;                                             /* the last good reply's status */
            if (cursor[0] == '\0') break;
        }
    }
    return 1;
}

int voice_lists_fetch(const VoiceListAsk *asks, size_t n, const char *key, long long now,
                      VoiceList out[VL_ROW_COUNT], VoiceListResult res[VL_ROW_COUNT],
                      AiNetCancel *nc)
{
    if (!res) return -1;
    clear_results(res);
    if (!asks || n == 0 || !out) return 0;
    HINTERNET sess = voice_net_open(VNK_LIST);
    if (!sess) {
        char why[128];
        const DWORD le = GetLastError();
        if (le == ERROR_ACCESS_DENIED) snprintf(why, sizeof(why), "Voice is turned off.");
        else ns_winhttp_failure_text((unsigned long)le, why, sizeof(why));
        for (size_t i = 0; i < n; i++) {
            set_net(&res[asks[i].row], why);
            if (asks[i].row == VL_ROW_STT_MODEL && voice_list_can(VL_ROW_STT_LIVE, asks[i].provider) == VL_FETCH)
                set_net(&res[VL_ROW_STT_LIVE], why);
        }
        return -1;
    }
    int go = 1;
    for (size_t i = 0; i < n && go; i++) {
        const VoiceListAsk *a = &asks[i];
        VoiceList lists[2];
        memset(lists, 0, sizeof(lists));
        VoiceListResult r;
        int pages = 0;
        go = fetch_row(sess, a, key, lists, &r, &pages, nc);
        if (r.o == VLR_OK) {
            const int two = voice_list_passes(a) == 2;
            voice_list_finish(a, a->row, &lists[0], two ? &lists[1] : NULL, now, &out[a->row]);
            r.count = out[a->row].n;
            if (a->row == VL_ROW_STT_MODEL && voice_list_can(VL_ROW_STT_LIVE, a->provider) == VL_FETCH) {
                voice_list_finish(a, VL_ROW_STT_LIVE, &lists[0], NULL, now, &out[VL_ROW_STT_LIVE]);
                res[VL_ROW_STT_LIVE] = r;
                res[VL_ROW_STT_LIVE].count = out[VL_ROW_STT_LIVE].n;
            }
        } else if (a->row == VL_ROW_STT_MODEL && voice_list_can(VL_ROW_STT_LIVE, a->provider) == VL_FETCH) {
            res[VL_ROW_STT_LIVE] = r;
        }
        res[a->row] = r;
        DLOG(DLOG_AI, DLOG_INFO, 0, "voice.list", "kind=%s provider=%s status=%d count=%llu pages=%d",
             kind_of(a->row), a->provider, r.status, (unsigned long long)r.count, pages);
        voice_list_free(&lists[0]);
        voice_list_free(&lists[1]);
    }
    WinHttpCloseHandle(sess);
    return 0;
}
