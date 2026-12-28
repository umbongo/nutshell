/* tests/win_own_window.h -- find a top-level window that this thread made.
 * FindWindow searches the whole desktop, so a test that used it could find,
 * type into and close a dialog of a Nutshell the user has open. */

#ifndef WIN_OWN_WINDOW_H
#define WIN_OWN_WINDOW_H

#include <windows.h>
#include <string.h>

typedef struct {
    const char *cls;
    HWND        owner;
    HWND        found;
} OwnWindowSearch;

static inline BOOL CALLBACK own_window_match(HWND h, LPARAM lp)
{
    OwnWindowSearch *s = (OwnWindowSearch *)lp;
    char cls[256];   /* the longest class name Windows allows */
    if (!GetClassNameA(h, cls, (int)sizeof cls) || strcmp(cls, s->cls) != 0) return TRUE;
    if (s->owner && GetWindow(h, GW_OWNER) != s->owner) return TRUE;
    s->found = h;
    return FALSE;
}

/* The calling thread's top-level window of class cls (exact case), hidden ones
 * included, or NULL. With an owner, only a window that it owns; a NULL owner
 * means any, so with several up it returns whichever comes first. */
static inline HWND own_window(const char *cls, HWND owner)
{
    OwnWindowSearch s = { cls, owner, NULL };
    EnumThreadWindows(GetCurrentThreadId(), own_window_match, (LPARAM)&s);
    return s.found;
}

#endif
