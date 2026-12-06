/* src/core/ai_http_stub.c -- the ai_http_* calls off Windows: they fail with "HTTP not available
 * on this platform", so the native test build links and the logic around them is testable.
 * The real calls are src/ui/ai_http_win.c (Windows only). Under _WIN32 this file is empty. */
#include "ai_http.h"
#include <stdio.h>
#include <string.h>

#ifndef _WIN32

/* A content type that cannot be put on a header line safely (as ai_http_win.c). */
static int content_type_ok(const char *ct)
{
    if (!ct || !*ct) return 0;
    size_t n = strlen(ct);
    if (n > 200) return 0;
    return strpbrk(ct, "\r\n") == NULL;
}

int ai_http_post(const char *url, const char * const *headers,
                 const char *body, size_t body_len,
                 AiHttpResponse *resp, AiNetCancel *nc)
{
    (void)url; (void)headers; (void)body; (void)body_len; (void)nc;
    if (!resp) return -1;
    memset(resp, 0, sizeof(*resp));
    snprintf(resp->error, sizeof(resp->error), "HTTP not available on this platform");
    return -1;
}

int ai_http_post_ct(const char *url, const char * const *headers,
                    const char *content_type, const char *body, size_t body_len,
                    AiHttpResponse *resp, AiNetCancel *nc)
{
    (void)url; (void)headers; (void)body; (void)body_len; (void)nc;
    if (!resp) return -1;
    memset(resp, 0, sizeof(*resp));
    if (!content_type_ok(content_type)) {
        snprintf(resp->error, sizeof(resp->error), "Invalid content type");
        return -1;
    }
    snprintf(resp->error, sizeof(resp->error), "HTTP not available on this platform");
    return -1;
}

int ai_http_post_ct_max(void *session, const char *url, const char * const *headers,
                        const char *content_type, const char *body, size_t body_len,
                        int send_ms, int recv_ms, size_t max_body,
                        AiHttpResponse *resp, AiNetCancel *nc)
{
    (void)session; (void)send_ms; (void)recv_ms; (void)max_body;
    return ai_http_post_ct(url, headers, content_type, body, body_len, resp, nc);
}

int ai_http_post_ct_ex(void *session, const char *url, const char * const *headers,
                       const char *content_type, const char *body, size_t body_len,
                       int send_ms, int recv_ms, AiHttpResponse *resp, AiNetCancel *nc)
{
    return ai_http_post_ct_max(session, url, headers, content_type, body, body_len,
                               send_ms, recv_ms, 0, resp, nc);
}

int ai_http_get_ex(void *session, const char *url, const char * const *headers,
                   size_t max_body, int recv_ms, AiHttpResponse *resp, AiNetCancel *nc)
{
    (void)session; (void)url; (void)headers; (void)max_body; (void)recv_ms; (void)nc;
    if (!resp) return -1;
    memset(resp, 0, sizeof(*resp));
    snprintf(resp->error, sizeof(resp->error), "HTTP not available on this platform");
    return -1;
}

int ai_http_post_stream(const char *url, const char * const *headers,
                        const char *body, size_t body_len,
                        AiStreamCallback cb, void *userdata,
                        int *status_out, char *error, size_t error_size,
                        AiNetCancel *nc)
{
    (void)url; (void)headers; (void)body; (void)body_len;
    (void)cb; (void)userdata; (void)status_out; (void)nc;
    if (error && error_size > 0)
        snprintf(error, error_size, "HTTP not available on this platform");
    return -1;
}

void ai_http_test_fail_redirect_policy(int on) { (void)on; }

int ai_http_post_stream_ct_ex(void *session, const char *url, const char * const *headers,
                              const char *content_type, const char *body, size_t body_len,
                              int recv_ms, AiStreamCallback cb, void *userdata,
                              int *status_out, char *error, size_t error_size,
                              AiNetCancel *nc)
{
    (void)recv_ms;
    if (status_out) *status_out = 0;
    if (!session) {
        if (error && error_size > 0) snprintf(error, error_size, "No session");
        return -1;
    }
    if (!content_type_ok(content_type)) {
        if (error && error_size > 0) snprintf(error, error_size, "Invalid content type");
        return -1;
    }
    return ai_http_post_stream(url, headers, body, body_len, cb, userdata,
                               status_out, error, error_size, nc);
}

int ai_http_post_stream_ex(void *session, const char *url, const char * const *headers,
                           const char *body, size_t body_len, int recv_ms,
                           AiStreamCallback cb, void *userdata,
                           int *status_out, char *error, size_t error_size,
                           AiNetCancel *nc)
{
    return ai_http_post_stream_ct_ex(session, url, headers, "application/json", body, body_len,
                                     recv_ms, cb, userdata, status_out, error, error_size, nc);
}

#endif /* _WIN32 */
