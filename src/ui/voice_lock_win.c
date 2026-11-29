#include "voice_lock_win.h"

#include <wtsapi32.h>
#include "voice_gate.h"
#include "voice_ledger.h"

#ifndef WTS_SESSION_LOCK
#define WTS_SESSION_LOCK 0x7
#endif

static HWND g_lock_hwnd;   /* the window registered, or NULL (UI thread only) */
static unsigned g_lock_owners;   /* bit mask of VLK_* owners holding the registration */

/* The Windows registration is one per window and the OS does not count it, so it is held while
 * any owner wants it: the recording and the conversation (VLK_VOICE, which never overlap each
 * other as they are today) and the Read aloud reader (VLK_READ). */
int voice_lock_register_for(unsigned owner, HWND main)
{
    if (!voice_gate_on() || main == NULL) return 0;
    if (g_lock_hwnd == NULL) {
        if (!WTSRegisterSessionNotification(main, NOTIFY_FOR_THIS_SESSION)) return 0;
        g_lock_hwnd = main;
        voice_ledger_acquire(VRES_SESSION_LOCK);
    }
    g_lock_owners |= owner;
    return 1;
}

void voice_lock_unregister_for(unsigned owner, HWND main)
{
    (void)main;
    g_lock_owners &= ~owner;
    if (g_lock_hwnd == NULL || g_lock_owners != 0) return;
    (void)WTSUnRegisterSessionNotification(g_lock_hwnd);
    g_lock_hwnd = NULL;
    voice_ledger_release(VRES_SESSION_LOCK);
}

int voice_lock_register(HWND main) { return voice_lock_register_for(VLK_VOICE, main); }

void voice_lock_unregister(HWND main) { voice_lock_unregister_for(VLK_VOICE, main); }

int voice_lock_registered(void)
{
    return g_lock_hwnd != NULL;
}

int voice_lock_is_lock_event(WPARAM wp)
{
    /* An RDP or console disconnect leaves the session running with nobody at the microphone:
     * treated as a lock (fail safe). */
    return wp == (WPARAM)WTS_SESSION_LOCK || wp == (WPARAM)WTS_REMOTE_DISCONNECT
        || wp == (WPARAM)WTS_CONSOLE_DISCONNECT;
}
