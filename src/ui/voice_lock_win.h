#ifndef NUTSHELL_VOICE_LOCK_WIN_H
#define NUTSHELL_VOICE_LOCK_WIN_H

#include <windows.h>

/*
 * voice_lock_win -- session-lock notifications for a recording. wtsapi32.dll is
 * delay-loaded, so it is only asked for when a recording starts, a conversation
 * runs, or a reading starts (at the press); never at launch. A lock ends the
 * recording (the window receives WM_WTSSESSION_CHANGE).
 */

/* 0 unless voice_gate_on(); WTSRegisterSessionNotification(NOTIFY_FOR_THIS_SESSION);
 * acquires VRES_SESSION_LOCK on success and returns 1; idempotent (1 when already
 * registered). */
int  voice_lock_register(HWND main);

/* Releases it; idempotent. */
void voice_lock_unregister(HWND main);

int  voice_lock_registered(void);

/* The registration is held while any owner wants it (the OS does not count it). VLK_VOICE is
 * what voice_lock_register/unregister use (a recording or a conversation); VLK_READ is the Read
 * aloud reader. Ending one owner leaves the other's registration in force. */
#define VLK_VOICE 1u
#define VLK_READ  2u
int  voice_lock_register_for(unsigned owner, HWND main);
void voice_lock_unregister_for(unsigned owner, HWND main);

/* WTS_SESSION_LOCK (7). */
int  voice_lock_is_lock_event(WPARAM wp);

#endif /* NUTSHELL_VOICE_LOCK_WIN_H */
