#ifndef NUTSHELL_AI_HTTP_H
#define NUTSHELL_AI_HTTP_H

#include <stddef.h>
#include "ai_netcancel.h"

/* The error of a streaming POST that a server answered with a 3xx. No request made here
 * follows a redirect, so a key is never sent to another address. The chat shows it after
 * "HTTP <status>: ". */
#define AI_HTTP_REDIRECT_TEXT \
    "the server redirected the request. Nutshell did not follow it, so your key was not " \
    "sent on: check the server address in Settings > AI assistant"

/* The size of the buffer the chat gives ai_http_post_stream() for a failed reply's body:
 * the providers' JSON error bodies fit, so the message in one can be read out of it. */
#define AI_HTTP_ERR_TEXT_CAP 4096

typedef struct {
    int    status_code;   /* HTTP status (200, 401, etc.) or 0 on transport error */
    char  *body;          /* heap-allocated response body (caller must free) */
    size_t body_len;
    char   error[256];    /* human-readable error message */
} AiHttpResponse;

/*
 * Synchronous HTTP POST — designed to be called from a background thread.
 * url:     full endpoint URL
 * headers: NULL-terminated array of raw header strings
 *          (e.g. {"x-api-key: sk-xxx", "anthropic-version: 2023-06-01", NULL})
 *          May be NULL for no extra headers.
 * body:    JSON request body
 * body_len: length of body
 * resp:    output response struct
 *
 * nc:      the caller's cancel token, or NULL. The request handle is armed on
 *          it while the call blocks, so another thread firing it makes the
 *          call return at once with a "cancelled" error (same for the
 *          streaming POST and the GET below).
 *
 * It never follows a redirect (the key in `headers` would go with it): a 3xx is
 * -1 with status_code set and "Redirect refused (HTTP n)", and a refusal of that
 * policy fails before anything is sent. The same holds for every call here.
 *
 * Returns 0 on success (check resp->status_code), -1 on transport error.
 */
int ai_http_post(const char *url, const char * const *headers,
                 const char *body, size_t body_len,
                 AiHttpResponse *resp, AiNetCancel *nc);

/*
 * The same POST with the caller's Content-Type (an upload, say a multipart
 * body). A content type with CR or LF, or over 200 bytes, fails with
 * "Invalid content type". Its WinHTTP timeouts are the short upload set:
 * resolve 10 s, connect 10 s, send 30 s, receive 60 s (ai_http_post keeps the
 * chat's 60 s connect and 120 s receive).
 */
int ai_http_post_ct(const char *url, const char * const *headers,
                    const char *content_type, const char *body, size_t body_len,
                    AiHttpResponse *resp, AiNetCancel *nc);

/*
 * ai_http_post_ct on a session the caller owns (a WinHTTP HINTERNET passed as
 * void *, so this header stays free of windows.h): the call never opens or
 * closes it, so one session serves a first try and its retry. The timeouts are
 * resolve 10 s, connect 10 s and the given send and receive values (ms), set
 * on the session with WinHttpSetTimeouts (a refusal is an error); do not share the
 * session between concurrent calls. The request never follows a redirect (the
 * bearer key must not move to another host): a 3xx is returned as -1 with
 * status_code set and the error "Redirect refused (HTTP n)", and a refusal of
 * that policy fails the call before anything is sent. A NULL session fails with
 * "No session". Off Windows it
 * behaves as the stub of ai_http_post_ct.
 */
int ai_http_post_ct_ex(void *session, const char *url, const char * const *headers,
                       const char *content_type, const char *body, size_t body_len,
                       int send_ms, int recv_ms, AiHttpResponse *resp, AiNetCancel *nc);

/* ai_http_post_ct_ex with a cap on the reply: a body over max_body bytes (0: no cap) stops the
 * read: -1, status_code kept, body NULL, "Reply too large" (as ai_http_get_ex). */
int ai_http_post_ct_max(void *session, const char *url, const char * const *headers,
                        const char *content_type, const char *body, size_t body_len,
                        int send_ms, int recv_ms, size_t max_body,
                        AiHttpResponse *resp, AiNetCancel *nc);

/* A GET on a session the caller owns (a HINTERNET as void *); never opens or closes it.
 * Timeouts resolve 10 s, connect 10 s, send 10 s, receive recv_ms, set on the session (a refusal
 * is an error). It never follows a redirect: a 3xx is -1 with status_code set and "Redirect
 * refused (HTTP n)"; a refusal of that policy fails before anything is sent ("WinHTTP redirect
 * policy refused: n"). A body over max_body bytes (0: no cap) stops the read: -1, status_code
 * kept, body NULL, "Reply too large". A NULL session fails with "No session". Off Windows it
 * fails as ai_http_post_ct_ex's stub does. */
int ai_http_get_ex(void *session, const char *url, const char * const *headers,
                   size_t max_body, int recv_ms, AiHttpResponse *resp, AiNetCancel *nc);

/* Callback for streaming HTTP POST. Called for each chunk of data received.
 * data: raw bytes, len: byte count, userdata: caller context.
 * Return 0 to continue, non-zero to abort the stream. */
typedef int (*AiStreamCallback)(const char *data, size_t len, void *userdata);

/*
 * Streaming HTTP POST — calls cb for each network chunk as it arrives.
 * url:        full endpoint URL
 * headers:    NULL-terminated array of raw header strings, may be NULL
 * body:       JSON request body
 * body_len:   length of body
 * cb:         callback invoked for each chunk
 * userdata:   passed to callback
 * status_out: receives HTTP status code (may be NULL)
 * error:      error message buffer (may be NULL)
 * error_size: size of error buffer
 *
 * nc:        cancel token or NULL (see ai_http_post). A cancelled call
 *            returns -1 with the error "cancelled".
 *
 * It never follows a redirect: a 3xx is -1 with *status_out set and
 * AI_HTTP_REDIRECT_TEXT in `error`; the redirect's body is not read.
 *
 * The body of a reply with a status of 400 or more goes into `error`: as much as fits,
 * NUL-terminated, cut on a UTF-8 boundary.
 *
 * Returns 0 on success, -1 on transport error or an HTTP status of 300 or more. -1 with a 2xx *status_out
 * means the body broke after the headers: `error` then holds "connection
 * lost during reply" (the reply may or may not have arrived whole).
 */
int ai_http_post_stream(const char *url, const char * const *headers,
                        const char *body, size_t body_len,
                        AiStreamCallback cb, void *userdata,
                        int *status_out, char *error, size_t error_size,
                        AiNetCancel *nc);

/*
 * ai_http_post_stream on a session the caller owns (a WinHTTP HINTERNET passed as
 * void *): the call never opens or closes it. Timeouts: resolve 10 s, connect 10 s,
 * send 30 s and receive recv_ms, set on the session. Same callback, status, redirect
 * and error contract as ai_http_post_stream; a NULL
 * session fails with the error "No session". Do not share the session between
 * concurrent calls. Off Windows it behaves as the stub of ai_http_post_stream.
 */
int ai_http_post_stream_ex(void *session, const char *url, const char * const *headers,
                           const char *body, size_t body_len, int recv_ms,
                           AiStreamCallback cb, void *userdata,
                           int *status_out, char *error, size_t error_size,
                           AiNetCancel *nc);

/* ai_http_post_stream_ex with a content type: _ex is this call with "application/json".
 * A content type that is NULL, empty, over 200 bytes or holds a CR or LF is refused before
 * anything is sent, with the error "Invalid content type" (status 0, rc -1). A NULL session
 * still fails with "No session" first. Exactly one Content-Type header is sent. */
int ai_http_post_stream_ct_ex(void *session, const char *url, const char * const *headers,
                              const char *content_type, const char *body, size_t body_len,
                              int recv_ms, AiStreamCallback cb, void *userdata,
                              int *status_out, char *error, size_t error_size,
                              AiNetCancel *nc);

/* TEST-ONLY seam: while on, the redirect-policy option of every request here is reported
 * as refused (a no-op off Windows). */
void ai_http_test_fail_redirect_policy(int on);

/* Free the response body. Safe to call with NULL body. */
void ai_http_response_free(AiHttpResponse *resp);

#endif /* NUTSHELL_AI_HTTP_H */
