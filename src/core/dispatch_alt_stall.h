#ifndef NUTSHELL_DISPATCH_ALT_STALL_H
#define NUTSHELL_DISPATCH_ALT_STALL_H

/* The panel's status row for a queued AI command that is ready to send but
 * blocked because a full-screen program (tmux, vim...) is on the alternate
 * screen. Pure, so the timing and the once-per-wait rule are tested natively;
 * the dispatcher (src/ui/ai_chat_dispatch.c) calls it every tick. */

#define DISPATCH_ALT_STALL_MS 3000u

#define DISPATCH_ALT_STALL_OFF_TEXT \
    "A full-screen program (tmux, vim...) is open, so the AI won't type into " \
    "it. Leave the program, press Stop, or turn on \"Let the AI type at a " \
    "prompt inside full-screen programs\" in Settings > AI Assistant > Behaviour."
#define DISPATCH_ALT_STALL_ON_TEXT \
    "Waiting for a shell prompt inside the full-screen program. Leave the " \
    "program or press Stop."

typedef struct {
    unsigned long long since_ms;   /* when the current wait began */
    int waiting;                   /* 1 once a blocked call has been seen */
    int shown;                     /* 1 once this wait's message was returned */
} DispatchAltStall;

/* Clears the tracker (no wait in progress). */
void dispatch_alt_stall_reset(DispatchAltStall *s);

/* One tick. blocked_on_alt 0 resets and returns NULL. On the first blocked
 * call the time is recorded; once DISPATCH_ALT_STALL_MS has passed and the
 * message has not been shown, it is shown (returned) once: the OFF text when
 * fullscreen_typing is 0, else the ON text. NULL otherwise.
 * output_seen (terminal output arrived since the last tick) matters only with
 * fullscreen_typing on: the 3 s then count silence, so the clock restarts at
 * every output (a command that is still printing is not a stall). With the
 * switch off it is ignored. */
const char *dispatch_alt_stall_step(DispatchAltStall *s, int blocked_on_alt,
                                    int fullscreen_typing,
                                    int output_seen,
                                    unsigned long long now_ms);

#endif
