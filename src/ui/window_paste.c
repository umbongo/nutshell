/* Pasting the clipboard into a session, at once or line by line on a timer. */
#ifdef _WIN32

#include "window_internal.h"
#include "dlog.h"
#include <string.h>
#include <stdlib.h>
#include "paste_dlg.h"
#include "clipboard.h"
#include "paste_filter.h"
#include "paste_write.h"

/* Send one clipboard line to a transport, mapping line ends the way that
 * transport expects. SSH gets what it always got -- \r dropped, \n sent. A
 * local session gets \r for the line end instead, because the console child
 * on the other side of the pseudo-console reads Enter, not LF (spec section
 * 3, "Writing"). */
static PasteWriteResult paste_chunk_write(void *ctx,
                              int (*write_fn)(void *, const char *, size_t),
                              const char *p, size_t chunk, bool local,
                              WriteAgg *agg)
{
    /* One write per chunk of the line instead of one per byte; the line-end
     * mapping above is done by paste_write_chunked_ex(). */
    return paste_write_chunked_ex(p, chunk, local ? 1 : 0, write_fn, ctx,
                                  PASTE_WRITE_CHUNK, agg);
}

PasteState g_paste = {0};

/* ---- Paste helper -------------------------------------------------------- */

/* Send clipboard text to the active session. Shows a preview dialog first
 * when settings.paste_confirm is on. Multi-line content is sent one line
 * at a time, separated by paste_delay_ms milliseconds via a non-blocking
 * WM_TIMER, so the UI stays responsive. */

/* Send one line from g_paste.pos, advance pos past the '\n'.
 * Returns 1 if there is more data to send, 0 when the paste is done, and -1
 * when a write stopped: the rest of the line was dropped, so sending the next
 * line would glue it onto a cut-off one. The caller ends the paste. */
static int paste_send_next_line(void)
{
    if (!g_paste.buf || !g_paste.pos || !*g_paste.pos) return 0;
    if (!g_paste.io_ctx || !g_paste.io_write) return 0;

    const char *p = g_paste.pos;
    const char *nl = strchr(p, '\n');
    size_t chunk = nl ? (size_t)(nl - p) + 1u : strlen(p);

    WriteAgg wagg;
    write_agg_init(&wagg);
    PasteWriteResult pr = paste_chunk_write(g_paste.io_ctx, g_paste.io_write,
                                            p, chunk, g_paste.local, &wagg);
    session_note_write_agg(g_paste.session, &wagg, "paste");

    g_paste.pos += chunk;
    g_paste.sent += pr.accepted;
    if (pr.stopped) return -1;
    return *g_paste.pos != '\0' ? 1 : 0;
}

/* Cancel any in-progress paste and free state (no bracket-close sent) */
void paste_cancel(void)
{
    if (g_paste.buf) {
        KillTimer(g_paste.hwnd, PASTE_TIMER_ID);
        free(g_paste.buf);
        g_paste.buf      = NULL;
        g_paste.pos      = NULL;
        g_paste.io_ctx   = NULL;
        g_paste.io_write = NULL;
        g_paste.session  = NULL;
        g_paste.bracketed = false;
        g_paste.local     = false;
        g_paste.sent      = 0;
        g_paste.total     = 0;
    }
}

/* Raise a fixed notice once the current message is done with. */
void notice_later(HWND hwnd, NoticeMsgId id, const char *text)
{
    char *copy = _strdup(text);
    if (copy && !PostMessage(hwnd, WM_NOTICE_LATER, (WPARAM)id, (LPARAM)copy)) free(copy);
}

/* The transport of a session is gone. A paste still being sent to it ends
 * here and the user is told how much went: the caller is the poll tick, so
 * the notice waits. A tab the user closes calls paste_cancel() instead. */
void paste_connection_lost(const Session *s)
{
    if (!g_paste.buf || g_paste.io_ctx != s->io.ctx) return;
    char why[256];
    (void)paste_stopped_text(g_paste.sent, g_paste.total, why, sizeof(why));
    HWND owner = g_paste.hwnd;
    paste_cancel();
    notice_later(owner, NOTICE_MSG_PASTE_STOPPED, why);
}

/* Called when paste completes naturally — sends bracket-close if needed, then cleans up */
static void paste_finish(void)
{
    static const char BRACKET_CLOSE[] = "\033[201~";
    if (g_paste.bracketed && g_paste.io_ctx)
    {
        int rc = g_paste.io_write(g_paste.io_ctx, BRACKET_CLOSE, sizeof(BRACKET_CLOSE) - 1);
        session_note_write(g_paste.session, rc, sizeof(BRACKET_CLOSE) - 1, "paste");
    }
    paste_cancel();
}

/* One notice for a paste that stopped before all of it was sent, with how
 * much went. Never for a cancelled or a complete paste. */
static void paste_notice_stopped(HWND owner, size_t sent, size_t total)
{
    char why[256];
    (void)paste_stopped_text(sent, total, why, sizeof(why));
    (void)notice_dlg_msg(owner, NOTICE_MSG_PASTE_STOPPED, why, g_theme);
}

/* Called by WM_TIMER when wParam == PASTE_TIMER_ID */
void paste_timer_tick(void)
{
    session_mark_terminal_input();
    int more = paste_send_next_line();
    const bool stopped = (more < 0);
    const size_t sent = g_paste.sent, total = g_paste.total;
    HWND owner = g_paste.hwnd;
    if (g_active_session && g_active_session->term) {
        g_active_session->term->scrollback_offset = 0;
        invalidate_terminal(g_paste.hwnd);
    }
    if (more <= 0) paste_finish();   /* done, or a write stopped: cancel the rest */
    if (stopped) paste_notice_stopped(owner, sent, total);   /* after the timer is gone */
}

/* Read the clipboard as text, preferring CF_UNICODETEXT (converted to
 * UTF-8) so non-ASCII pastes survive intact; CF_TEXT (the system ANSI
 * codepage) is a fallback for a source that never offers Unicode.  Returns
 * a malloc'd, NUL-terminated UTF-8 buffer, or NULL if the clipboard has no
 * usable text. */
static char *read_clipboard_text_utf8(HWND hwnd)
{
    char *local = NULL;

    if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
        /* Busy is not "no Unicode text": the fallback below would garble it. */
        if (!clip_open(hwnd)) return NULL;
        HANDLE hClip = GetClipboardData(CF_UNICODETEXT);
        if (hClip) {
            const wchar_t *wraw = (const wchar_t *)GlobalLock(hClip);
            if (wraw) {
                int need = WideCharToMultiByte(CP_UTF8, 0, wraw, -1,
                                               NULL, 0, NULL, NULL);
                if (need > 0) {
                    local = (char *)malloc((size_t)need);
                    if (local && WideCharToMultiByte(CP_UTF8, 0, wraw, -1,
                                     local, need, NULL, NULL) <= 0) {
                        free(local);
                        local = NULL;
                    }
                }
                GlobalUnlock(hClip);
            }
        }
        CloseClipboard();
    }

    if (local) return local;

    /* Fallback: CF_TEXT only, which Windows hands out in the system ANSI
     * codepage (CP_ACP), not UTF-8. Convert it the same way
     * clip_set_utf8() converts the other direction: ANSI -> UTF-16
     * (MultiByteToWideChar(CP_ACP)) -> UTF-8 (WideCharToMultiByte(CP_UTF8))
     * -- a raw _strdup() here would hand non-ASCII ANSI bytes to code that
     * expects UTF-8 throughout (paste_filter_controls(), the terminal
     * write, the confirm dialog), mangling anything outside plain ASCII. */
    if (!IsClipboardFormatAvailable(CF_TEXT)) return NULL;
    if (!clip_open(hwnd)) return NULL;

    HANDLE hClip = GetClipboardData(CF_TEXT);
    if (!hClip) { CloseClipboard(); return NULL; }

    const char *raw = (const char *)GlobalLock(hClip);
    if (!raw) { CloseClipboard(); return NULL; }

    int wneed = MultiByteToWideChar(CP_ACP, 0, raw, -1, NULL, 0);
    if (wneed > 0) {
        wchar_t *wraw = (wchar_t *)malloc((size_t)wneed * sizeof(wchar_t));
        if (wraw && MultiByteToWideChar(CP_ACP, 0, raw, -1, wraw, wneed) > 0) {
            int need = WideCharToMultiByte(CP_UTF8, 0, wraw, -1,
                                           NULL, 0, NULL, NULL);
            if (need > 0) {
                local = (char *)malloc((size_t)need);
                if (local && WideCharToMultiByte(CP_UTF8, 0, wraw, -1,
                                 local, need, NULL, NULL) <= 0) {
                    free(local);
                    local = NULL;
                }
            }
        }
        free(wraw);
    }

    GlobalUnlock(hClip);
    CloseClipboard();
    return local;
}

void do_paste(HWND hwnd)
{
    if (!g_active_session || !g_active_session->io.ctx) return;
    session_mark_terminal_input();

    /* Cancel any in-progress paste */
    paste_cancel();

    /* The session this paste targets. Captured up front and re-checked
     * after the confirm dialog returns (below) -- the dialog runs its own
     * modal message loop, during which a background event (idle/network
     * timeout) can still disconnect this session's transport even though
     * the tab itself cannot be closed (the main window is disabled while
     * the dialog is up). */
    Session *target = g_active_session;

    char *local = read_clipboard_text_utf8(hwnd);
    if (!local) return;

    /* Count newlines (pre-filter — TAB/LF/CR survive filtering unchanged,
     * so this count is the same before and after). */
    int line_count = 0;
    for (size_t i = 0; local[i]; i++) {
        if (local[i] == '\n') line_count++;
    }

    /* Ask for confirmation before pasting, unless disabled in settings.
     * The dialog shows the raw text (control characters rendered visibly)
     * and a warning of how many will be stripped -- see paste_dlg.c. */
    int confirmed = 1;
    if (g_config->settings.paste_confirm) {
        confirmed = paste_preview_show(hwnd, local,
            g_config->settings.foreground_colour,
            g_config->settings.background_colour,
            g_config->settings.font,
            g_config->settings.font_size,
            g_config->settings.colour_scheme);
    }

    if (!confirmed) {
        free(local);
        return;
    }

    /* Re-check the target tab still exists (by identity, via the tab list
     * -- never by dereferencing `target` first: that's the whole point)
     * and is still connected before sending anything or touching its
     * fields. Nothing today can free a session tab while this dialog's
     * modal loop is running (the main window is disabled), but the check
     * costs nothing and stops this from becoming a use-after-free if that
     * ever changes. */
    if (tabs_find(g_hwndTabs, target) < 0 || !target->io.ctx) {
        free(local);
        return;
    }

    /* Hardening: strip ESC, other C0 controls (except TAB/LF/CR), DEL and
     * C1 controls from the paste in place, always -- not just under
     * bracketed paste mode. This is what stops a hostile clipboard from
     * embedding the bracketed-paste close sequence (or any other control
     * sequence) to make part of the paste run as if it were typed; xterm
     * and Windows Terminal filter every paste the same way. */
    size_t filtered_len = paste_filter_controls(local, strlen(local), local, NULL);
    local[filtered_len] = '\0';

    bool bpm = target->term &&
               target->term->bracketed_paste_mode;
    bool local_line_ends = (target->io.kind == SESSION_LOCAL);
    int  delay_ms = g_config ? g_config->settings.paste_delay_ms : 0;

    static const char BRACKET_OPEN[]  = "\033[200~";
    static const char BRACKET_CLOSE[] = "\033[201~";

    /* Debug log: how much was pasted, never what. */
    DLOG(DLOG_TERM, DLOG_DEBUG, target->log_id, "term.paste",
         "bytes=%zu lines=%d bracketed=%d paced=%d", filtered_len, line_count,
         bpm ? 1 : 0, (line_count > 0 && delay_ms > 0 && !bpm) ? 1 : 0);

    /* Bracketed paste mode: send the whole block at once — the remote app
     * receives it as a unit and handles newlines itself, so inter-line delay
     * would only add pointless latency. */
    if (line_count == 0 || delay_ms <= 0 || bpm) {
        if (bpm)
            (void)session_write_noted(target, BRACKET_OPEN,
                                      sizeof(BRACKET_OPEN) - 1, "paste");
        WriteAgg wagg;
        write_agg_init(&wagg);
        /* The whole block in chunks of up to PASTE_WRITE_CHUNK bytes. */
        PasteWriteResult pr = paste_write_chunked_ex(local, filtered_len,
                                  local_line_ends ? 1 : 0, target->io.write,
                                  target->io.ctx, PASTE_WRITE_CHUNK, &wagg);
        session_note_write_agg(target, &wagg, "paste");  /* one WARN per paste */
        if (bpm)
            (void)session_write_noted(target, BRACKET_CLOSE,
                                      sizeof(BRACKET_CLOSE) - 1, "paste");
        target->term->scrollback_offset = 0;
        invalidate_terminal(hwnd);
        free(local);
        if (pr.stopped) paste_notice_stopped(hwnd, pr.accepted, pr.expected);
    } else {
        /* Multi-line with delay: use timer-driven paste (takes ownership of local) */
        g_paste.buf       = local;
        g_paste.pos       = g_paste.buf;
        g_paste.hwnd      = hwnd;
        g_paste.delay_ms  = delay_ms;
        g_paste.io_ctx    = target->io.ctx;
        g_paste.io_write  = target->io.write;
        g_paste.bracketed = bpm;
        g_paste.local     = local_line_ends;
        g_paste.session   = target;
        g_paste.sent      = 0;
        g_paste.total     = paste_translated_len(local, filtered_len,
                                                 local_line_ends ? 1 : 0);

        /* Send the first line immediately */
        int first = paste_send_next_line();
        target->term->scrollback_offset = 0;
        invalidate_terminal(hwnd);

        /* Start timer for remaining lines, or finish if buffer exhausted or
         * the first line's write stopped */
        if (first > 0 && g_paste.pos && *g_paste.pos) {
            SetTimer(hwnd, PASTE_TIMER_ID, (UINT)delay_ms, NULL);
        } else {
            const size_t sent = g_paste.sent, total = g_paste.total;
            paste_finish();
            if (first < 0) paste_notice_stopped(hwnd, sent, total);
        }
    }
}

#endif /* _WIN32 */
