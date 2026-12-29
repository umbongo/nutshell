/* The SSH and telnet connection thread: its job, the prompts it asks the UI
 * thread to show, host key check and authentication. */
#ifdef _WIN32

#include "window_internal.h"
#include "dlog.h"
#include <string.h>
#include <stdlib.h>
#include "ssh_timeout.h"
#include "ssh_auth_plan.h"
#include "ssh_pty.h"
#include "knownhosts.h"
#include "secure_zero.h"
#include "profile_kind.h"

/* Connection jobs allocated and not yet freed, process-wide. Exit waits a
 * bounded time for orphaned ones to finish (see WM_DESTROY and ui_run). */
static volatile LONG g_live_conn_jobs = 0;

static void conn_job_free(ConnJob *j)
{
    if (!j) return;
    if (j->channel) {
        /* A channel still here was never handed to a Session (a failed or
         * abandoned attempt). ssh_channel_free() waits for the server's close
         * on a blocking session; on a hung server that would stall this
         * thread (often the UI thread) for the whole 15 s setup limit, so
         * shorten it. libssh2 checks in whole seconds and the free makes two
         * calls: expect about 2-4 s at worst. Never 0, which waits without end.
         * A handed-off job has channel == NULL and is not touched. */
        ssh_session_set_timeout(j->ssh, 1);
        ssh_channel_free(j->channel);
    }
    if (j->ssh) ssh_session_free(j->ssh);
    if (j->tn_sock != INVALID_SOCKET) closesocket(j->tn_sock);
    secure_zero(&j->profile, sizeof(j->profile));
    secure_zero(j->save_password, sizeof(j->save_password));
    free(j);
    InterlockedDecrement(&g_live_conn_jobs);
}

/* Drop one side's reference; the last one frees the job. */
void conn_job_release(ConnJob *j)
{
    if (j && worker_life_release(&j->life))
        conn_job_free(j);
}

/* Take ownership of job `j`'s currently pending request, if any, resolve it
 * as rejected and wake whichever thread is waiting on it. Idempotent and
 * safe to call from either thread, any number of times (a second call
 * after the request has already been claimed -- by this same cancel, or by
 * the UI thread resolving it with a real answer -- is a no-op, per
 * conn_prompt_slot_cancel_and_claim()), which is also what performs the
 * "cancel the slot, then claim" ordering this depends on -- see its doc
 * in src/core/conn_prompt.h for why that has to be one function. */
void conn_ui_request_cancel(ConnJob *j)
{
    if (!j) return;
    ConnUiRequest *owned =
        (ConnUiRequest *)conn_prompt_slot_cancel_and_claim(&j->pending_req);
    if (!owned) return;
    if (conn_ui_kind_has_secret(owned->kind))
        secure_zero(owned->passphrase, sizeof(owned->passphrase));
    owned->answer = 0;
    SetEvent(owned->done_event);
}

/* Worker-thread side: publish the filled request, post WM_CONN_PROMPT and
 * block until the UI thread answers it or the job is cancelled. Returns the
 * dialog's answer (e.g. IDYES/IDNO for the host-key box, 1/0 for "text
 * entered") or 0 (reject) if the request was cancelled instead of answered,
 * including a PostMessage failure -- treated the same as a cancel, fail
 * closed. For a kind that carries a typed secret, `secret_out` (a
 * caller-owned buffer of `cap` bytes, at most 256 are used) receives the
 * entered text iff the return value is nonzero, and the tick goes to
 * *save_out; the request's own copy is always wiped with secure_zero()
 * before returning, whether or not it was used. `req` is the caller's stack
 * object. */
static int conn_ui_run(ConnJob *j, ConnUiRequest *req, char *secret_out, size_t cap,
                       int *save_out)
{
    req->answer = 0;

    req->done_event = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!req->done_event) return 0; /* fail closed: can't wait, so reject */

    /* Publish before checking whether we've been cancelled -- see
     * conn_prompt_slot_publish()'s doc for why that order is required.
     * Checked two ways, belt and suspenders: the slot's own sticky flag
     * (self-contained -- correct regardless of call-site ordering, since
     * conn_ui_request_cancel() always cancels its slot before claiming)
     * and WorkerLife's (which free_session()/start_connection() set
     * *before* calling conn_ui_request_cancel(), specifically so this
     * check sees it too). */
    unsigned seq = conn_prompt_slot_publish(&j->pending_req, req);

    if (worker_life_cancelled(&j->life) ||
        conn_prompt_slot_cancelled(&j->pending_req) ||
        !PostMessage(j->hwnd, WM_CONN_PROMPT,
                      CONN_PROMPT_WPARAM(j->id, seq), (LPARAM)req)) {
        /* Either already cancelled, or the post failed (window gone) --
         * reclaim it ourselves; a no-op if a concurrent UI-thread cancel
         * already claimed it first (conn_prompt_slot_claim() is safe to
         * call either way). */
        if (conn_prompt_slot_claim(&j->pending_req, req, seq)) {
            req->answer = 0;
            SetEvent(req->done_event);
        }
    }

    WaitForSingleObject(req->done_event, INFINITE);
    CloseHandle(req->done_event);

    int answer = req->answer;
    if (conn_ui_kind_has_secret(req->kind) && secret_out && cap > 0 && answer) {
        size_t n = cap < sizeof(req->passphrase) ? cap : sizeof(req->passphrase);
        strncpy(secret_out, req->passphrase, n - 1u);
        secret_out[n - 1u] = '\0';
        if (save_out) *save_out = req->save;
    }
    secure_zero(req->passphrase, sizeof(req->passphrase));
    return answer;
}

/* Worker-thread side: ask the UI thread to show the host-key, passphrase or
 * password dialog and block until it is answered or the job is cancelled
 * (conn_ui_run() has the contract). On CONN_UI_PASSPHRASE / _PASSWORD,
 * `passphrase_out` (a caller-owned buffer of at least 256 bytes) receives
 * the entered text iff the return value is nonzero. */
static int conn_ui_ask(ConnJob *j, ConnUiKind kind, const char *title,
                        const char *message, UINT mb_flags,
                        char *passphrase_out, int *save_out)
{
    ConnUiRequest req;
    memset(&req, 0, sizeof(req));
    req.kind     = kind;
    req.title    = title;
    req.message  = message;
    req.mb_flags = mb_flags;
    return conn_ui_run(j, &req, passphrase_out, 256, save_out);
}

/* What conn_kbd_ask() needs besides the job: the "profile -- user@host"
 * detail line, built once per connection (the password box shows the same
 * line). It lives in conn_authenticate()'s frame, which outlives every
 * prompt that function asks. */
typedef struct {
    ConnJob *j;
    char     detail[512];
} ConnKbdUi;

/* SshKbdCtx.ask: shows one keyboard-interactive prompt. `ui_user` is the
 * ConnKbdUi. Returns 1 for OK (answer and *save filled), 0 for Cancel or a
 * cancelled request. The kb_* pointers go straight into the request, which
 * is safe because the round's SshKbdAsk, like this frame, outlives the
 * request until done_event is signalled. */
static int conn_kbd_ask(void *ui_user, const SshKbdAsk *q, char *answer, size_t cap, int *save)
{
    ConnKbdUi *ui = (ConnKbdUi *)ui_user;
    ConnUiRequest req;
    int tick = 0;
    memset(&req, 0, sizeof(req));
    req.kind          = CONN_UI_KBDINT;
    req.message       = ui->detail;
    req.kb_name       = q->name;
    req.kb_text       = q->text;
    req.kb_prompt     = q->label;
    req.kb_echo       = q->echo;
    req.kb_offer_save = q->offer_save;
    if (save) *save = 0;
    int ok = conn_ui_run(ui->j, &req, answer, cap, &tick);
    if (ok && save) *save = tick;
    return ok;
}

/* Build the known_hosts file path: %APPDATA%\sshclient\known_hosts.
 * Returns -1 if APPDATA is unset/empty or the resulting path would be
 * truncated -- callers must not fall back to a relative "known_hosts": that
 * would read/write whatever happens to be in the process's current
 * directory, silently trusting or losing host keys. Returns 0 on success. */
static int get_knownhosts_path(char *buf, size_t n)
{
    char appdata[MAX_PATH];
    DWORD len = GetEnvironmentVariableA("APPDATA", appdata, sizeof(appdata));
    if (len == 0 || len >= sizeof(appdata)) {
        return -1;
    }
    int written = snprintf(buf, n, "%s\\sshclient\\known_hosts", appdata);
    if (written <= 0 || (size_t)written >= n) {
        return -1;
    }
    /* Create the directory if it doesn't exist -- its failure surfaces
     * later as a write error from knownhosts_add(). */
    char dir[MAX_PATH];
    snprintf(dir, sizeof(dir), "%s\\sshclient", appdata);
    CreateDirectoryA(dir, NULL); /* OK if already exists */
    return 0;
}

/* ---- Background connection thread --------------------------------------- */

static DWORD WINAPI connection_thread(LPVOID param);
static void telnet_connect_job(ConnJob *j);

/* Start the connection thread for `s` on a ConnJob of its own. Returns 1 if
 * it is running (s->conn_job holds the UI's reference), 0 if it could not
 * be started. */
int start_connection(Session *s, HWND hwnd)
{
    if (!s) return 0;
    if (s->conn_job) {                    /* never two attempts at once */
        /* worker_life_cancel() before conn_ui_request_cancel() -- see the
         * matching comment in free_session(). */
        worker_life_cancel(&s->conn_job->life);
        conn_ui_request_cancel(s->conn_job);
        conn_job_release(s->conn_job);
        s->conn_job = NULL;
    }
    ConnJob *j = (ConnJob *)calloc(1, sizeof(*j));
    if (!j) return 0;
    InterlockedIncrement(&g_live_conn_jobs);
    worker_life_init(&j->life);
    conn_prompt_slot_init(&j->pending_req);
    j->id      = worker_life_next_id();
    j->hwnd    = hwnd;
    j->log_id  = s->log_id;
    j->profile = s->conn_profile;
    j->is_telnet = (profile_kind_of(s->conn_profile.kind) == PROFILE_KIND_TELNET);
    j->tn_sock   = INVALID_SOCKET;   /* calloc's 0 is a valid socket */
    /* Snapshot on the UI thread -- the worker thread never reads g_config. */
    j->hostkey_strict = (g_config &&
        _stricmp(g_config->settings.host_key_verification, "strict") == 0) ? 1 : 0;
    j->cols = (s->term && s->term->cols > 0) ? s->term->cols : 80;
    j->rows = (s->term && s->term->rows > 0) ? s->term->rows : 24;

    HANDLE h = CreateThread(NULL, 0, connection_thread, j, 0, NULL);
    if (!h) {
        conn_job_free(j);                 /* never shared */
        return 0;
    }
    CloseHandle(h);
    s->conn_job = j;
    return 1;
}

/* A telnet job: resolve and connect only. No libssh2, no known hosts, no
 * prompts. The socket goes to the Session in WM_CONN_DONE. */
static void telnet_connect_job(ConnJob *j)
{
    const ULONGLONG t_start = GetTickCount64();
    dlog_set_thread_tag("telnet");
    DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "telnet.connect.start", "profile=%s",
         j->profile.name[0] ? j->profile.name : "-");
    if (dlog_content_enabled())
        DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "telnet.connect.target",
             "host=%s port=%d", j->profile.host, j->profile.port);
    j->tn_outcome = telnet_io_connect(j->profile.host, j->profile.port, 4000,
                                      &j->tn_sock);
    j->result = (j->tn_outcome == TN_CONN_OK) ? 0 : 1;
    if (j->result == 0) {
        DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "telnet.connect.done", "ms=%llu",
             (unsigned long long)(GetTickCount64() - t_start));
    } else {
        const char *oc = j->tn_outcome == TN_CONN_REFUSED ? "refused"
                       : j->tn_outcome == TN_CONN_TIMEOUT ? "timeout"
                       : j->tn_outcome == TN_CONN_RESOLVE ? "resolve" : "other";
        DLOG(DLOG_SSH, DLOG_WARN, j->log_id, "telnet.connect.fail",
             "outcome=%s ms=%llu", oc,
             (unsigned long long)(GetTickCount64() - t_start));
    }
    if (!worker_life_cancelled(&j->life))
        PostMessage(j->hwnd, WM_CONN_DONE, (WPARAM)j->id, 0);
    conn_job_release(j);
}

/* After a failed setup step: when libssh2 gave up on the limit in force
 * (`limit_ms`: the 15 s setup limit, or the 60 s a keyboard-interactive
 * answer earns, spec section 6), puts "Timed out after N s waiting for
 * host:port <stage>." into j->error and returns 1. Returns 0 (j->error
 * untouched) when the failure was something else, or the text did not fit,
 * so the caller's own message stands. */
static int conn_setup_timeout_error(ConnJob *j, SshSetupStage stage, long limit_ms)
{
    if (!ssh_session_timed_out(j->ssh)) return 0;
    return ssh_setup_timeout_text(stage, j->profile.host, j->profile.port,
                                  limit_ms, j->error,
                                  sizeof(j->error)) != 0;
}

/* ---- Authentication (spec sections 1-3, 6) ---------------------------- */

/* A short name for the log: which plan step an attempt ran. */
static const char *conn_auth_step_name(SshAuthStep step)
{
    switch (step) {
    case SSH_STEP_PUBLICKEY:      return "publickey";
    case SSH_STEP_KBDINT:         return "keyboard-interactive";
    case SSH_STEP_PASSWORD_SAVED: return "password-saved";
    case SSH_STEP_KBDINT_RETRY:   return "keyboard-interactive-retry";
    case SSH_STEP_PASSWORD_ASK:   return "password-typed";
    default:                      return "none";
    }
}

/* The parsed method set as bit names ("publickey,password"), for the log:
 * the raw server reply is never logged. */
static void conn_auth_method_names(unsigned offered, char *buf, size_t cap)
{
    static const struct { unsigned bit; const char *name; } k_names[] = {
        { SSH_AM_PUBLICKEY, "publickey" },
        { SSH_AM_PASSWORD,  "password" },
        { SSH_AM_KBDINT,    "keyboard-interactive" },
        { SSH_AM_OTHER,     "other" },
    };
    size_t n = 0;
    if (!buf || cap == 0) return;
    buf[0] = '\0';
    for (size_t i = 0; i < sizeof(k_names) / sizeof(k_names[0]); i++) {
        if (!(offered & k_names[i].bit)) continue;
        int w = snprintf(buf + n, cap - n, "%s%s", n ? "," : "", k_names[i].name);
        if (w < 0 || (size_t)w >= cap - n) { buf[n] = '\0'; return; }
        n += (size_t)w;
    }
    if (n == 0) snprintf(buf, cap, "none");
}

static void conn_log_auth_methods(ConnJob *j, unsigned offered)
{
    char names[64];
    conn_auth_method_names(offered, names, sizeof(names));
    DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "connect.auth.methods", "offered=%s", names);
}

/* One INFO line per libssh2 authentication call. `k` is the keyboard-
 * interactive context of that call, NULL for every other method. */
static void conn_log_auth_attempt(ConnJob *j, const char *method, int rc, int timed_out,
                                  const SshKbdCtx *k)
{
    DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "connect.auth.attempt",
         "method=%s result=%s rc=%d rounds=%d prompts=%d auto_answered=%d cancelled=%d aborted=%d",
         method, rc == 0 ? "ok" : (timed_out ? "timeout" : "fail"), rc,
         k ? k->rounds : 0, k ? k->prompts : 0, k ? k->auto_answered : 0,
         k ? k->cancelled : 0, k ? k->aborted : 0);
}

/* 1 when a publickey result means "the key file could not be used, so ask
 * for its passphrase": LIBSSH2_ERROR_FILE (-16) or, harmlessly,
 * LIBSSH2_ERROR_KEYFILE_AUTH_FAILED (-48). -18/-19 are the server refusing
 * a usable key and never open the box (spec section 3). */
static int conn_key_needs_passphrase(int rc)
{
    return rc == LIBSSH2_ERROR_FILE || rc == LIBSSH2_ERROR_KEYFILE_AUTH_FAILED;
}

/* Sets the auth timeout text for `limit_ms`; the fallback keeps j->error
 * non-empty if the host name made the proper text too long. */
static void conn_auth_timeout(ConnJob *j, long limit_ms)
{
    if (!conn_setup_timeout_error(j, SSH_STAGE_AUTH, limit_ms))
        snprintf(j->error, sizeof(j->error), "Timed out during authentication.");
}

/* The last-errno value the plan's transport-dead test should see. libssh2
 * 1.11 overwrites socket errors with -18 / -19 inside the keyboard-interactive
 * and publickey calls, so a dead transport never shows there: ask the socket
 * itself and report -13 (LIBSSH2_ERROR_SOCKET_DISCONNECT) when the peer has
 * closed. */
static int conn_auth_errno(const ConnJob *j)
{
    return ssh_session_peer_closed(j->ssh) ? -13 : ssh_session_last_errno(j->ssh);
}

/* Authenticates the connected, host-key-checked session: asks the server
 * which methods it offers, then runs the plan (src/core/ssh_auth_plan.h)
 * until one succeeds or nothing is left. Returns 0 on success, else a
 * CONN_FAIL code (2 = failed, 4 = the user cancelled) with j->error set.
 * Every exit wipes the typed answers and the save candidate. A password the
 * user asked to save lands in j->save_password only on success. The saved
 * password (j->profile.password) was registered with dlog_secret_add by the
 * caller; typed answers are registered here for the length of the call that
 * uses them (keyboard-interactive answers by the round itself). */
static int conn_authenticate(ConnJob *j)
{
    const Profile *info = &j->profile;
    const int is_key = (info->auth_type == AUTH_KEY);
    int code = 2;
    int rc = -1;
    SshAuthPlan p;
    SshKbdCtx kctx;
    ConnKbdUi ui;
    ConnSaveCandidate cand;
    char pw[256];
    char pp[256];
    char display[SSH_AUTH_DISPLAY_MAX];
    char extra[256];
    unsigned offered;
    const char *list;

    memset(&p, 0, sizeof(p));
    memset(&kctx, 0, sizeof(kctx));
    memset(&cand, 0, sizeof(cand));
    memset(pw, 0, sizeof(pw));
    memset(pp, 0, sizeof(pp));
    display[0] = '\0';
    extra[0] = '\0';

    /* The "profile -- user@host" line, once per connection: the password box
     * and every keyboard-interactive prompt show it. */
    ui.j = j;
    if (info->name[0])
        snprintf(ui.detail, sizeof(ui.detail), "%s \xE2\x80\x94 %s@%s",
                 info->name, info->username, info->host);
    else
        snprintf(ui.detail, sizeof(ui.detail), "%s@%s", info->username, info->host);

    list = ssh_auth_list(j->ssh, info->username);
    if (!list) {
        if (ssh_session_timed_out(j->ssh)) {
            conn_auth_timeout(j, ssh_setup_timeout_ms());
        } else if (ssh_session_authenticated(j->ssh)) {
            code = 0;                          /* the server accepted "none" */
        } else {
            snprintf(j->error, sizeof(j->error),
                     "Could not get the authentication methods from host.");
        }
        goto out;
    }
    offered = ssh_auth_methods_parse(list, display, sizeof(display));
    conn_log_auth_methods(j, offered);

    ssh_auth_plan_init(&p, is_key, info->password, offered);
    if (is_key && !ssh_auth_key_file_given(info->key_path))
        ssh_auth_plan_no_key_file(&p);   /* no key file: never ask for its passphrase */
    kctx.ask            = conn_kbd_ask;
    kctx.ui_user        = &ui;
    kctx.is_key         = is_key;
    kctx.setup_limit_ms = ssh_setup_timeout_ms();
    kctx.save           = &cand;
    kctx.log_id         = j->log_id;

    for (;;) {
        SshAuthStep step;
        int last_kbd = 0;
        int timed_out;

        /* Ask the server for its methods again once: when nothing is left to
         * try, or right after a refused saved password (the set may have
         * shrunk or moved on to the next method of an AuthenticationMethods
         * chain). */
        if (ssh_auth_should_requery(&p, rc, ssh_session_timed_out(j->ssh),
                                    conn_auth_errno(j))) {
            list = ssh_auth_list(j->ssh, info->username);
            if (!list) {
                if (ssh_session_timed_out(j->ssh)) {
                    conn_auth_timeout(j, ssh_setup_timeout_ms());
                    goto out;
                }
                if (ssh_session_authenticated(j->ssh)) goto success;
                break;                          /* the previous attempt's error stands */
            }
            offered = ssh_auth_methods_parse(list, display, sizeof(display));
            conn_log_auth_methods(j, offered);
            ssh_auth_plan_requeried(&p, offered);
            continue;
        }

        step = ssh_auth_next(&p);
        if (step == SSH_STEP_DONE) break;

        extra[0] = '\0';                        /* only the last attempt's text is kept */

        if (worker_life_cancelled(&j->life)) {
            snprintf(j->error, sizeof(j->error), "Cancelled.");
            goto out;
        }

        switch (step) {
        case SSH_STEP_PUBLICKEY:
            rc = ssh_auth_key(j->ssh, info->username, info->key_path, info->password);
            ssh_auth_plan_record(&p, step, 0);
            conn_log_auth_attempt(j, conn_auth_step_name(step), rc,
                                  ssh_session_timed_out(j->ssh), NULL);
            if (conn_key_needs_passphrase(rc)) {
                /* The key file needs (another) passphrase: ask once. */
                if (!conn_ui_ask(j, CONN_UI_PASSPHRASE, NULL, NULL, 0, pp, NULL)) {
                    snprintf(j->error, sizeof(j->error), "Passphrase entry cancelled.");
                    code = 4;
                    goto out;
                }
                const int pp_registered = dlog_secret_add(pp);
                rc = ssh_auth_key(j->ssh, info->username, info->key_path, pp);
                if (pp_registered) dlog_secret_remove(pp);
                ssh_auth_plan_count_retry(&p);     /* counted, not recorded */
                conn_log_auth_attempt(j, "publickey-passphrase", rc,
                                      ssh_session_timed_out(j->ssh), NULL);
                if (rc == 0) {
                    strncpy(j->ssh->cached_passphrase, pp,
                            sizeof(j->ssh->cached_passphrase) - 1u);
                    j->ssh->cached_passphrase[sizeof(j->ssh->cached_passphrase) - 1u] = '\0';
                } else if (conn_key_needs_passphrase(rc)) {
                    snprintf(j->error, sizeof(j->error), "Wrong passphrase for %s.",
                             info->key_path);
                    goto out;
                }
            }
            break;

        case SSH_STEP_PASSWORD_SAVED: {
            const char *saved = ssh_auth_saved_for(&p, step, info->password);
            rc = saved ? ssh_auth_password(j->ssh, info->username, saved) : -1;
            ssh_auth_plan_record(&p, step, 1);
            conn_log_auth_attempt(j, conn_auth_step_name(step), rc,
                                  ssh_session_timed_out(j->ssh), NULL);
            break;
        }

        case SSH_STEP_PASSWORD_ASK: {
            int want_save = 0;
            if (!conn_ui_ask(j, CONN_UI_PASSWORD, NULL, ui.detail, 0, pw, &want_save)) {
                snprintf(j->error, sizeof(j->error), "Password entry cancelled.");
                code = 4;
                goto out;
            }
            const int pw_registered = dlog_secret_add(pw);
            rc = ssh_auth_password(j->ssh, info->username, pw);
            if (pw_registered) dlog_secret_remove(pw);
            conn_save_note(&cand, pw, want_save);
            secure_zero(pw, sizeof(pw));
            ssh_auth_plan_record(&p, step, 0);
            conn_log_auth_attempt(j, conn_auth_step_name(step), rc,
                                  ssh_session_timed_out(j->ssh), NULL);
            break;
        }

        case SSH_STEP_KBDINT:
        case SSH_STEP_KBDINT_RETRY:
            last_kbd = 1;
            kctx.saved = ssh_auth_saved_for(&p, step, info->password);
            rc = ssh_auth_kbdint(j->ssh, info->username, &kctx);
            ssh_auth_plan_record(&p, step, kctx.saved_sent);
            conn_log_auth_attempt(j, conn_auth_step_name(step), rc,
                                  ssh_session_timed_out(j->ssh), &kctx);
            /* What the server said that the user may need for the final
             * message (already sanitised): too many prompts in one round, or
             * the last zero-prompt round's text. */
            if (kctx.too_many)
                snprintf(extra, sizeof(extra), "Too many authentication prompts.");
            else if (kctx.zero_instruction[0])
                (void)ssh_kbd_sanitize(kctx.zero_instruction, strlen(kctx.zero_instruction),
                                       extra, sizeof(extra), 1);
            if (kctx.cancelled) {
                snprintf(j->error, sizeof(j->error), "Authentication cancelled.");
                code = 4;
                goto out;
            }
            if (kctx.aborted) {
                snprintf(j->error, sizeof(j->error), "Too many authentication prompts.");
                goto out;
            }
            break;

        default:
            goto out;                           /* not reachable: next() never returns it */
        }

        /* After every attempt: a timeout first, then success, then whether
         * the transport and the result let the plan go on. Never a box after
         * a timeout or on a dead transport. */
        timed_out = ssh_session_timed_out(j->ssh);
        if (timed_out) {
            conn_auth_timeout(j, last_kbd ? kctx.limit_in_force_ms : ssh_setup_timeout_ms());
            goto out;
        }
        if (rc == 0) goto success;
        if (!ssh_auth_may_continue(rc, timed_out, conn_auth_errno(j)))
            break;
    }

    /* Nothing left to try, or the transport is gone. */
    ssh_auth_note_no_key_file(is_key, info->key_path, extra, sizeof(extra));
    if (ssh_auth_fail_text(info->username, info->host, is_key, p.offered, display, extra,
                           j->error, sizeof(j->error)) == 0 &&
        ssh_auth_fail_text(info->username, info->host, is_key, p.offered, display, NULL,
                           j->error, sizeof(j->error)) == 0)
        snprintf(j->error, sizeof(j->error), "Authentication failed for %s@%s.",
                 info->username, info->host);
    goto out;

success:
    /* The latest typed password-like answer, if its own tick said save. */
    if (cand.ticked && cand.pw[0]) {
        strncpy(j->save_password, cand.pw, sizeof(j->save_password) - 1u);
        j->save_password[sizeof(j->save_password) - 1u] = '\0';
        j->save_requested = 1;
    }
    code = 0;

out:
    conn_save_clear(&cand);
    secure_zero(&cand, sizeof(cand));
    secure_zero(pw, sizeof(pw));
    secure_zero(pp, sizeof(pp));
    secure_zero(kctx.answer, sizeof(kctx.answer));
    return code;
}

/* The connection thread. It reads and writes only its ConnJob -- the
 * profile copy, the PTY size and the results -- and drops its reference on
 * the way out, after posting WM_CONN_DONE (with the job id) unless the
 * session has already let go of it. */
static DWORD WINAPI connection_thread(LPVOID param)
{
    ConnJob *j = (ConnJob *)param;
    if (j->is_telnet) {
        telnet_connect_job(j);
        return 0;
    }
    const Profile *info = &j->profile;
    HWND hwnd = j->hwnd;

#define CONN_FAIL(code) do { j->result = (code); goto done; } while (0)
#define CONN_CANCELLED() worker_life_cancelled(&j->life)

    /* Debug log: the stage names where a failure happened; the profile name
     * and session id are logged at any setting, host/port/user only with
     * "Include terminal content" on (spec section 6). */
    const char *stage = "tcp";
    const ULONGLONG t_start = GetTickCount64();
    dlog_set_thread_tag("ssh");
    /* The profile's password (or a key's stored passphrase) is a known secret
     * for as long as this thread can log: any content line that happens to
     * carry it is scrubbed. Removed on every exit (done:) -- or earlier, just
     * before the buffer is wiped. info->password stays valid until then: it
     * lives in the ConnJob, which this thread holds a reference to. */
    int secret_registered = (info->password[0] != '\0') && dlog_secret_add(info->password);
    DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "connect.start",
         "profile=%s auth_method=%s strict_hostkey=%d",
         info->name[0] ? info->name : "-",
         info->auth_type == AUTH_KEY ? "key" : "login", j->hostkey_strict);
    if (dlog_content_enabled())
        DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "connect.target", "host=%s port=%d user=%s",
             info->host, info->port, info->username);

    /* TCP connect + SSH handshake */
    j->ssh = ssh_session_new();
    if (!j->ssh) {
        snprintf(j->error, sizeof(j->error), "Out of memory.");
        CONN_FAIL(1);
    }
    if (ssh_connect(j->ssh, info->host, info->port) != 0) {
        snprintf(j->error, sizeof(j->error),
                 "Cannot connect to %s:%d\n\n%s",
                 info->host, info->port, j->ssh->last_error);
        CONN_FAIL(1);
    }

    if (CONN_CANCELLED()) { snprintf(j->error, sizeof(j->error), "Cancelled."); CONN_FAIL(1); }
    stage = "hostkey";

    /* Host key verification. The decision dialog is shown by the UI thread
     * (conn_ui_ask() below posts WM_CONN_PROMPT and blocks) -- never a
     * modal window created directly on this thread, even though its owner
     * (hwnd) belongs to the UI thread.
     * j->hostkey_strict was snapshotted on the UI thread from
     * g_config->settings.host_key_verification before this thread started --
     * "strict" refuses an unknown or changed key outright; anything else
     * (default "tofu") prompts, as before. */
    {
        size_t key_len = 0;
        int    key_type = 0;
        const char *key = libssh2_session_hostkey(j->ssh->session, &key_len, &key_type);
        if (!key || key_len == 0) {
            snprintf(j->error, sizeof(j->error), "Could not retrieve host key.");
            CONN_FAIL(1);
        }

        char kh_path[MAX_PATH];
        if (get_knownhosts_path(kh_path, sizeof(kh_path)) != 0) {
            snprintf(j->error, sizeof(j->error),
                "Cannot locate the known hosts file because the APPDATA environment "
                "variable is not set.\n\nThe server's host key cannot be verified, "
                "so the connection was stopped.");
            CONN_FAIL(1);
        }

        KnownHosts kh;
        if (knownhosts_init(&kh, j->ssh->session, kh_path) != KNOWNHOSTS_OK) {
            snprintf(j->error, sizeof(j->error),
                "Cannot read the known hosts file:\n%s\n\nThe server's host key "
                "cannot be verified, so the connection was stopped. Check that "
                "the file is readable and not damaged.", kh_path);
            knownhosts_free(&kh);
            CONN_FAIL(1);
        }

        KnownHostsResult res;
        int lookup_rc = knownhosts_lookup(&kh, info->host, info->port,
                                          key, key_len, key_type, &res);

        if (lookup_rc == KNOWNHOSTS_ERROR) {
            snprintf(j->error, sizeof(j->error),
                "Cannot read the known hosts file:\n%s\n\nThe server's host key "
                "cannot be verified, so the connection was stopped. Check that "
                "the file is readable and not damaged.", kh_path);
            knownhosts_free(&kh);
            CONN_FAIL(1);
        }

        DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "connect.hostkey",
             "result=%s key_type=%s strict=%d",
             lookup_rc == KNOWNHOSTS_NEW ? "new"
                 : (lookup_rc == KNOWNHOSTS_MISMATCH ? "mismatch" : "known"),
             res.key_type, j->hostkey_strict);

        if (lookup_rc == KNOWNHOSTS_NEW || lookup_rc == KNOWNHOSTS_MISMATCH) {
            if (j->hostkey_strict) {
                if (lookup_rc == KNOWNHOSTS_NEW) {
                    snprintf(j->error, sizeof(j->error),
                        "The host '%s:%d' is not in the known hosts file:\n%s\n\n"
                        "Host key checking is set to strict, so the connection "
                        "was stopped without prompting.\n\nKey type: %s\nFingerprint: %s",
                        info->host, info->port, kh_path, res.key_type, res.fingerprint);
                } else {
                    snprintf(j->error, sizeof(j->error),
                        "The host key for '%s:%d' does not match the known hosts "
                        "file:\n%s\n\nHost key checking is set to strict, so the "
                        "connection was stopped without prompting.\n\n"
                        "Presented key: %s %s\nStored key:    %s %s",
                        info->host, info->port, kh_path,
                        res.key_type, res.fingerprint,
                        res.stored_key_type, res.stored_fingerprint);
                }
                knownhosts_free(&kh);
                CONN_FAIL(1);
            }

            char dlg_msg[2048];
            const char *title;
            UINT flags;
            if (lookup_rc == KNOWNHOSTS_NEW) {
                snprintf(dlg_msg, sizeof(dlg_msg),
                    "The authenticity of host '%s:%d' can't be established.\n\n"
                    "Key type: %s\nFingerprint: %s\n\n"
                    "Do you want to trust this host and continue connecting?",
                    info->host, info->port, res.key_type, res.fingerprint);
                title = "Unknown Host";
                flags = (UINT)MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2;
            } else {
                /* snprintf's return value can exceed the buffer size to report
                 * how much it would have written -- that's fine here, since a
                 * truncated dialog is still legible; we only need it to not
                 * overflow, which snprintf already guarantees. */
                snprintf(dlg_msg, sizeof(dlg_msg),
                    "WARNING: the host key for %s (port %d) has changed.\n\n"
                    "The server presented a different key from the one stored "
                    "for it. The connection may be intercepted, or the server's "
                    "key may have been replaced.\n\n"
                    "Presented key: %s %s\nStored key:    %s %s\n"
                    "Known hosts file: %s\n\n"
                    "The connection will not be made unless you choose Yes. "
                    "Choose Yes only if you have confirmed the new fingerprint "
                    "with the server's administrator; Yes replaces the stored key.",
                    info->host, info->port,
                    res.key_type, res.fingerprint,
                    res.stored_key_type, res.stored_fingerprint,
                    kh_path);
                title = "Host key changed";
                flags = (UINT)MB_YESNO | MB_ICONSTOP | MB_DEFBUTTON2;
            }

            int ans = conn_ui_ask(j, CONN_UI_HOSTKEY, title, dlg_msg, flags, NULL, NULL);
            DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "connect.hostkey.answer", "accepted=%d",
                 ans == IDYES ? 1 : 0);
            if (ans == IDYES) {
                if (knownhosts_add(&kh, info->host, info->port, key, key_len, key_type)
                    != KNOWNHOSTS_OK) {
                    snprintf(j->error, sizeof(j->error),
                        "The host key was accepted but could not be saved to:\n%s\n\n"
                        "The connection was stopped. Check that the folder is writable.",
                        kh_path);
                    knownhosts_free(&kh);
                    CONN_FAIL(1);
                }
            } else {
                snprintf(j->error, sizeof(j->error), "Connection aborted by user.");
                knownhosts_free(&kh);
                CONN_FAIL(1);
            }
        }

        knownhosts_free(&kh);
    }

    if (CONN_CANCELLED()) { snprintf(j->error, sizeof(j->error), "Cancelled."); CONN_FAIL(1); }

    /* Authentication: ask the server which methods it offers and try them in
     * the plan's order (conn_authenticate()). Its result is 0 or a CONN_FAIL
     * code with j->error set; failing here runs the same done: cleanup. */
    stage = "auth";
    {
        const int auth_code = conn_authenticate(j);
        if (auth_code != 0) CONN_FAIL(auth_code);
    }

    if (CONN_CANCELLED()) { snprintf(j->error, sizeof(j->error), "Cancelled."); CONN_FAIL(2); }

    /* Open channel, request PTY, start shell */
    stage = "channel";
    j->channel = ssh_channel_open(j->ssh);
    if (!j->channel) {
        if (!conn_setup_timeout_error(j, SSH_STAGE_SESSION, ssh_setup_timeout_ms()))
            snprintf(j->error, sizeof(j->error),
                     "Could not open SSH channel to %s.", info->host);
        CONN_FAIL(3);
    }
    /* A PTY or shell request that fails for any reason but the setup timeout
     * is ignored, as before; a timeout fails the connection (the shell
     * request is skipped after a PTY timeout). */
    if (ssh_pty_request(j->channel, "xterm", j->cols, j->rows) != 0 &&
        conn_setup_timeout_error(j, SSH_STAGE_SESSION, ssh_setup_timeout_ms()))
        CONN_FAIL(3);
    if (ssh_pty_shell(j->channel) != 0 &&
        conn_setup_timeout_error(j, SSH_STAGE_SESSION, ssh_setup_timeout_ms()))
        CONN_FAIL(3);
    /* Setup is over: the 15 s limit must never reach the interactive
     * session. This is the only path that goes interactive. */
    ssh_session_set_timeout(j->ssh, 0);
    /* SSH keepalive was off during setup so that it could not cut a re-armed
     * authentication wait short (spec section 6); the session is interactive
     * now, so switch it on, 30 s as ssh_connect() used to. */
    ssh_session_set_keepalive(j->ssh, SSH_KEEPALIVE_IDLE_S);
    ssh_session_set_blocking(j->ssh, false); /* non-blocking for I/O loop */

    /* H-3: zero plaintext password from memory once auth is complete (the
     * session's own copy is wiped when WM_CONN_DONE hands the result over) */
    if (secret_registered) {
        dlog_secret_remove(j->profile.password);
        secret_registered = 0;
    }
    SecureZeroMemory(j->profile.password, sizeof(j->profile.password));

    j->result = 0;

done:
    if (secret_registered) {          /* a failure path: the buffer is still intact */
        dlog_secret_remove(j->profile.password);
        secret_registered = 0;
    }
    if (j->result == 0) {
        DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "connect.done", "ms=%llu",
             (unsigned long long)(GetTickCount64() - t_start));
    } else {
        DLOG(DLOG_SSH, DLOG_WARN, j->log_id, "connect.fail",
             "stage=%s code=%d cancelled=%d ms=%llu", stage, j->result,
             CONN_CANCELLED() ? 1 : 0, (unsigned long long)(GetTickCount64() - t_start));
        DLOG_CONTENT(DLOG_SSH, DLOG_WARN, j->log_id, "connect.fail.detail", "text",
                     j->error, strlen(j->error));
    }
    /* The last message: after it the thread touches nothing but its own
     * reference. If the session let go meanwhile, nobody is listening. */
    if (!CONN_CANCELLED())
        PostMessage(hwnd, WM_CONN_DONE, (WPARAM)j->id, 0);
    conn_job_release(j);
    return 0;

#undef CONN_CANCELLED
#undef CONN_FAIL
}

int conn_jobs_done(void)
{
    return InterlockedCompareExchange(&g_live_conn_jobs, 0, 0) <= 0 &&
           admin_pty_live_count() == 0;
}

#endif /* _WIN32 */
