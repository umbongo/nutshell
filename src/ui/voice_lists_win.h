#ifndef NUTSHELL_VOICE_LISTS_WIN_H
#define NUTSHELL_VOICE_LISTS_WIN_H

#include <stddef.h>
#include "voice_lists.h"
#include "ai_netcancel.h"

/*
 * voice_lists_win -- one Settings block's list fetch (refresh spec 2026-12-06 sections 5 to 7),
 * run on the calling worker thread. The session comes from voice_net_open(VNK_LIST), the one
 * opener, so a block with voice or the AI assistant off sends nothing. Every URL comes from
 * voice_list_plan (never from a reply), a redirect is a result, and every header line, request
 * body and reply is wiped.
 *
 * For each ask in order, each pass, each page up to VL_MAX_PAGES: voice_list_plan, then
 * ai_http_get_ex(session, url, hdrs, VL_MAX_REPLY, 30000, ...) or, for a POST,
 * ai_http_post_ct_max(session, ..., "application/json", body, len, 10000, 30000, VL_MAX_REPLY, ...);
 * voice_list_classify; voice_list_parse. The first VLR_KEY or a cancel ends the block. A page after
 * the first that fails (other than a key refusal or a cancel) ends the row with what was read.
 * SiliconFlow's second pass failing fails the row: speech-to-text models must not stay in the
 * speech list. Then voice_list_finish into out[row] (the STT ask fills VL_ROW_STT_MODEL and,
 * when voice_list_can says so, VL_ROW_STT_LIVE) and res[row].count. The auth header is sent only
 * with a non-empty key.
 *
 * res and out are indexed by VoiceListRow; res is cleared first (VLR_NA, code -1), out rows are
 * the caller's (zeroed) lists, replaced for the rows fetched. Returns 0, or -1 when the gate
 * refused: every asked row is then VLR_NET with the gate's text and nothing was sent.
 *
 * Logging: one `voice.list kind=<tts_model|tts_voice|stt> provider=<id> status=<n> count=<n>
 * pages=<n>` line per row, and nothing else.
 */
int voice_lists_fetch(const VoiceListAsk *asks, size_t n, const char *key, long long now,
                      VoiceList out[VL_ROW_COUNT], VoiceListResult res[VL_ROW_COUNT],
                      AiNetCancel *nc);

#endif /* NUTSHELL_VOICE_LISTS_WIN_H */
