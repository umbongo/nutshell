/* The keyboard: what each key sends and the main window's own chords. */
#ifdef _WIN32

#include "window_internal.h"
#include "dlog.h"
#include "utf16_input.h"
#include "resource.h"
#include "edit_scroll.h"
#include "ai_gate.h"

/* g_char_in is the one decoder for the window: a UTF-16 unit from WM_CHAR or
 * WM_SYSCHAR, a surrogate pair arriving as two of them. WM_IME_CHAR reaches
 * DefWindowProcW, which turns it into WM_CHARs for this window, so IME text
 * takes the same path. */
static Utf16Input g_char_in;

/* Set in WM_KEYDOWN when Ctrl+Shift+C copies, so the WM_CHAR that
 * TranslateMessage still queues for 0x03 is swallowed instead of being sent
 * to the shell as SIGINT. Plain Ctrl+C never sets it: it always interrupts
 * (spec section 6.1). Same pattern as Ctrl+V's 0x16. */
static bool g_ctrlc_swallow_char = false;

/* ---- Keyboard: what each key sends (special-keys spec, 2026-09-23) -------
 *
 * The bytes come from key_encode() (src/core/key_encode.c, xterm's
 * encoding); this block only maps Win32 onto it and decides which message
 * handles which key:
 *
 *   - keys that never produce a character (arrows, Home, End, Insert,
 *     Delete, PgUp, PgDn, F1-F12) are encoded from WM_KEYDOWN /
 *     WM_SYSKEYDOWN;
 *   - keys that do are encoded from WM_CHAR / WM_SYSCHAR, where Windows has
 *     already applied the layout, AltGr, dead keys and the IME;
 *   - a key-down that is handled here and must not be followed by its
 *     character (Backspace, Shift+Tab, Ctrl+Shift+W/T/Space) removes that
 *     character from the queue: ui_run() calls TranslateMessage before
 *     DispatchMessage, so by the time WndProc sees the key-down the WM_CHAR
 *     is already queued and returning 0 does not stop it. A dead-key layout
 *     can queue two characters off one key-down (the accent, then the
 *     key's own character), both sharing that key-down's scan code, so
 *     drop_queued_char() loops rather than dropping just the first;
 *   - an Alt chord that key_on_syskeydown sends to the shell still lets its
 *     WM_SYSKEYDOWN reach DefWindowProc afterward (key_on_syskeydown
 *     returns SYSKEYDOWN_SENT_AND_PASS, not SYSKEYDOWN_HANDLED), so
 *     Windows' own "Alt pressed alone" tracking clears the same way it
 *     would for a key it handled itself; there is no g_alt_consumed flag to
 *     swallow the matching WM_SYSKEYUP any more. WM_SYSCHAR for the
 *     character itself stays fully consumed, since passing that on to
 *     DefWindowProc is what would open menu mode;
 *   - g_key_oneshot / g_key_oneshot_char are cleared together, via
 *     key_oneshot_clear(), whenever the active session changes or focus
 *     leaves the terminal, so an armed one-shot never lands on a key meant
 *     for a different tab or window.
 */

/* Edit > Send Key's two one-shot items. g_key_oneshot is armed by the menu
 * and consumed by the next non-modifier key-down; when that key produces a
 * character, the key-down hands the state on to g_key_oneshot_char for the
 * WM_CHAR that follows. A key-down Windows keeps for itself (Alt+F4,
 * Alt+Space, Alt+Esc, Alt+Enter, Alt+Tab, Alt+numpad) leaves the one-shot
 * armed rather than consuming it: the raw one-shot bypasses Nutshell's own
 * shortcuts, not the chords Windows keeps. */
typedef enum { KEY_ONESHOT_NONE = 0, KEY_ONESHOT_RAW, KEY_ONESHOT_ALT } KeyOneShot;
static KeyOneShot g_key_oneshot      = KEY_ONESHOT_NONE;
static KeyOneShot g_key_oneshot_char = KEY_ONESHOT_NONE;

/* Clears both one-shots when the active session changes or focus leaves the
 * terminal (on_tab_select, on_tab_close, free_session, WM_KILLFOCUS), so a
 * stale arm from a previous tab or window never reaches an unrelated key. */
void key_oneshot_clear(void)
{
    g_key_oneshot      = KEY_ONESHOT_NONE;
    g_key_oneshot_char = KEY_ONESHOT_NONE;
    utf16_input_reset(&g_char_in);   /* a held high surrogate dies with it */
}

static bool key_is_down(int vk)
{
    return (GetKeyState(vk) & 0x8000) != 0;
}

static unsigned int key_mods(bool shift, bool ctrl, bool alt)
{
    return (shift ? NSK_MOD_SHIFT : 0u) | (alt ? NSK_MOD_ALT : 0u) |
           (ctrl ? NSK_MOD_CTRL : 0u);
}

/* Keys that only change the state of others: their key-downs never consume
 * a one-shot and never reach the encoder. */
static bool key_is_modifier(WPARAM vk)
{
    switch (vk) {
        case VK_SHIFT: case VK_CONTROL: case VK_MENU:
        case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL: case VK_RCONTROL:
        case VK_LMENU: case VK_RMENU: case VK_LWIN: case VK_RWIN:
        case VK_CAPITAL: case VK_NUMLOCK: case VK_SCROLL: case VK_PROCESSKEY:
            return true;
        default:
            return false;
    }
}

/* The keys that never produce a character, or NSK_NONE. */
static NsKey key_special_from_vk(WPARAM vk)
{
    switch (vk) {
        case VK_UP:     return NSK_UP;
        case VK_DOWN:   return NSK_DOWN;
        case VK_RIGHT:  return NSK_RIGHT;
        case VK_LEFT:   return NSK_LEFT;
        case VK_HOME:   return NSK_HOME;
        case VK_END:    return NSK_END;
        case VK_INSERT: return NSK_INSERT;
        case VK_DELETE: return NSK_DELETE;
        case VK_PRIOR:  return NSK_PGUP;
        case VK_NEXT:   return NSK_PGDN;
        default: break;
    }
    if (vk >= VK_F1 && vk <= VK_F12)
        return (NsKey)((int)NSK_F1 + (int)(vk - VK_F1));
    return NSK_NONE;
}

/* Encode one key for the active session and send it. */
void session_send_key(HWND hwnd, NsKey key, unsigned char ch,
                             unsigned int mods)
{
    Session *s = g_active_session;
    if (!s || !s->term) return;
    unsigned int flags = 0;
    if (s->term->app_cursor_keys)   flags |= NSK_FLAG_APP_CURSOR;
    if (s->io.kind == SESSION_LOCAL) flags |= NSK_FLAG_LOCAL;
    char buf[KEY_ENCODE_MAX];
    size_t n = key_encode(key, ch, mods, flags, buf, sizeof(buf));
    /* Debug log: a special key by name, never a character (spec section 6). */
    if (key != NSK_CHAR && n > 0)
        DLOG(DLOG_TERM, DLOG_TRACE, s->log_id, "term.key", "name=%s mods=%s",
             key_name(key), key_mods_name(mods));
    if (n > 0) session_send_bytes(hwnd, buf, n);
}

/* Remove the character(s) TranslateMessage queued for a key-down this
 * window has handled itself. Matched on the scan code (and extended bit)
 * that the WM_CHAR copies from the key-down's lParam, so a character
 * belonging to some other key is never eaten. A dead-key layout can queue
 * two messages off a single key-down -- the dead accent, then the key's own
 * character -- both stamped with that key-down's scan code, so each range
 * is drained in a loop rather than dropping only the first match. */
static void drop_queued_char(HWND hwnd, LPARAM keydown_lparam)
{
    const ULONG_PTR scan = ((ULONG_PTR)keydown_lparam >> 16) & 0x1FFu;
    static const UINT ranges[2][2] = {
        { WM_CHAR,    WM_DEADCHAR },
        { WM_SYSCHAR, WM_SYSDEADCHAR },
    };
    for (int i = 0; i < 2; i++) {
        MSG m;
        while (PeekMessageW(&m, hwnd, ranges[i][0], ranges[i][1], PM_NOREMOVE) &&
               (((ULONG_PTR)m.lParam >> 16) & 0x1FFu) == scan) {
            (void)PeekMessageW(&m, hwnd, ranges[i][0], ranges[i][1], PM_REMOVE);
        }
    }
}

/* Ctrl+Alt+key: is it AltGr on this layout (a character, which the WM_CHAR
 * that follows sends), or a Ctrl+Alt chord for the shell? Asks the layout
 * with ToUnicodeEx's "do not change keyboard state" flag (0x4, honoured
 * from Windows 10 1607 -- older than anything ConPTY runs on), so a pending
 * dead key survives the question. If the keyboard state cannot be read,
 * answer "a character": that leaves the key to WM_CHAR, today's behaviour. */
static bool key_layout_has_char(WPARAM vk, LPARAM lParam)
{
    BYTE ks[256];
    if (!GetKeyboardState(ks)) return true;
    WCHAR buf[8];
    UINT scan = (UINT)(((ULONG_PTR)lParam >> 16) & 0xFFu);
    int rc = ToUnicodeEx((UINT)vk, scan, ks, buf, 8, 0x4u, GetKeyboardLayout(0));
    if (rc < 0) return true;              /* a dead key: the layout is composing */
    return rc > 0 && buf[0] >= 0x20;      /* a control character is not AltGr */
}

/* Perform main-window chord `mc`. The one place a chord's action lives: the
 * keyboard (key_on_keydown) and the AI panel's forwarded chords
 * (WM_APP_MAIN_CHORD) both call it, so a forwarded chord never touches the
 * key encoder, the Send Next Key one-shot or the terminal-input mark. The
 * toggles and the new/close actions fire once per press (`is_repeat` is the
 * key's auto-repeat bit); switching tabs and zoom reset repeat while held. */
void main_chord_run(HWND hwnd, MainChord mc, bool is_repeat)
{
    switch (mc) {
    case MCHORD_FULLSCREEN:
        if (!is_repeat) SendMessage(hwnd, WM_COMMAND, IDM_VIEW_FULLSCREEN, 0);
        break;
    case MCHORD_NEW_TAB:
        if (!is_repeat) on_tab_new();
        break;
    case MCHORD_CLOSE_TAB:
        if (!is_repeat) close_active_tab();
        break;
    case MCHORD_AI_PANEL:
        if (!is_repeat) on_ai_clicked();
        break;
    case MCHORD_MARK_ISSUE:
        if (!is_repeat) mark_issue(hwnd, "key");
        break;
    case MCHORD_TAB_NEXT:
    case MCHORD_TAB_PREV: {
        int to = tab_chord_target(tabs_count(g_hwndTabs), tabs_get_active(g_hwndTabs),
                                  mc == MCHORD_TAB_NEXT ? 1 : -1);
        if (to >= 0) tabs_set_active(g_hwndTabs, to);
        break;
    }
    case MCHORD_ZOOM_RESET:
        apply_zoom_size(hwnd, zoom_reset_size(0));
        break;
    case MCHORD_NONE:
        break;
    }
}

/* WM_KEYDOWN. Returns true when the key was handled (WndProc returns 0). */
bool key_on_keydown(HWND hwnd, WPARAM vk, LPARAM lParam)
{
    if (key_is_modifier(vk)) return false;

    const bool shift = key_is_down(VK_SHIFT);
    const bool ctrl  = key_is_down(VK_CONTROL);
    const bool alt   = key_is_down(VK_MENU);
    /* The AltGr guard: during an AltGr character GetKeyState(VK_CONTROL)
     * is down too, so every Ctrl shortcut requires Alt up. */
    const bool ctrl_only = ctrl && !alt;
    /* Auto-repeat (lParam bit 30, "the key was already down"): the toggle
     * shortcuts below must fire once per press, not once per repeated
     * WM_KEYDOWN while the chord is held. */
    const bool is_repeat = (lParam & (1L << 30)) != 0;

    /* The previous key's character has been dispatched by now. */
    g_key_oneshot_char = KEY_ONESHOT_NONE;

    /* Edit > Send Key's one-shots: this key bypasses every shortcut. */
    if (g_key_oneshot != KEY_ONESHOT_NONE) {
        KeyOneShot shot = g_key_oneshot;
        g_key_oneshot = KEY_ONESHOT_NONE;
        unsigned int mods = key_mods(shift, ctrl, alt) |
                            (shot == KEY_ONESHOT_ALT ? NSK_MOD_ALT : 0u);
        NsKey k = key_special_from_vk(vk);
        if (vk == VK_BACK) k = NSK_BACKSPACE;
        if (vk == VK_TAB)  k = NSK_TAB;
        if (k != NSK_NONE) {
            drop_queued_char(hwnd, lParam);
            session_send_key(hwnd, k, 0, mods);
        } else {
            g_key_oneshot_char = shot;   /* WM_CHAR finishes the job */
        }
        return true;
    }

    /* The main window's own chords (F11, Ctrl+Shift+T/W/M/Space, Ctrl+Tab,
     * Ctrl+Shift+Tab, Ctrl+0): one table in main_chords.c decides which key
     * is one, main_chord_run() performs it, taken before the key encoder so
     * none reaches the shell. Each drops the queued character, also on
     * auto-repeat, so it never leaks to the shell. */
    {
        const MainChord mc = main_chord_classify((unsigned)vk, shift, ctrl, alt, ai_gate_on());
        if (mc != MCHORD_NONE) {
            if (mc != MCHORD_FULLSCREEN) drop_queued_char(hwnd, lParam);
            main_chord_run(hwnd, mc, is_repeat);
            return true;
        }
    }
    /* Ctrl+Shift+C copies the selection (nothing if none) and never reaches
     * the shell. Plain Ctrl+C always falls through, so WM_CHAR sends 0x03
     * (SIGINT), selection or not, as in PuTTY (spec section 6.1). */
    if (ctrl_only && shift && vk == (WPARAM)'C') {
        do_copy(hwnd);
        g_ctrlc_swallow_char = true;
        return true;
    }
    /* Ctrl+V / Ctrl+Shift+V -- paste with confirmation (WM_CHAR swallows
     * the 0x16). */
    if (ctrl_only && vk == (WPARAM)'V') {
        do_paste(hwnd);
        return true;
    }
    /* Shift+Insert -- alternative paste shortcut */
    if (shift && !alt && vk == VK_INSERT) {
        do_paste(hwnd);
        return true;
    }
    /* Ctrl+= / Ctrl+- zoom */
    if (ctrl_only) {
        if (vk == VK_OEM_PLUS || vk == (WPARAM)'=') {
            apply_zoom(hwnd, 1);
            return true;
        }
        if (vk == VK_OEM_MINUS || vk == (WPARAM)'-') {
            apply_zoom(hwnd, -1);
            return true;
        }
    }

    if (!g_active_session || !g_active_session->term) return false;
    Terminal *t = g_active_session->term;

    /* PgUp/PgDn: the local scrollback on the primary screen, the program on
     * the alternate screen (less, vim, man, Edit -- it has no scrollback);
     * Shift+PgUp/PgDn always scroll back. */
    if (vk == VK_PRIOR || vk == VK_NEXT) {
        bool scroll = !ctrl && !alt && (shift || !t->alt_screen_active);
        if (scroll) {
            if (vk == VK_PRIOR)
                t->scrollback_offset = scroll_page_up(t->scrollback_offset,
                                                      t->rows,
                                                      term_max_scroll_offset(t));
            else
                t->scrollback_offset = scroll_page_down(t->scrollback_offset,
                                                        t->rows);
            window_update_scrollbar(hwnd);
            invalidate_terminal(hwnd);
            return true;
        }
    }
    /* Backspace: DEL (with Alt, ESC first). Ctrl+Backspace: BS over SSH
     * or telnet, DEL for a local session. The encoder decides; the queued
     * WM_CHAR (0x08, or 0x7F with Ctrl) is dropped. Ctrl with Alt (AltGr)
     * is left to its WM_CHAR as before. */
    if (vk == VK_BACK && (!ctrl || ctrl_only)) {
        drop_queued_char(hwnd, lParam);
        session_send_key(hwnd, NSK_BACKSPACE, 0, key_mods(shift, ctrl, alt));
        return true;
    }
    /* Shift+Tab: back-tab, CSI Z. Plain Tab is its WM_CHAR. */
    if (vk == VK_TAB && shift && !ctrl) {
        drop_queued_char(hwnd, lParam);
        session_send_key(hwnd, NSK_TAB, 0, NSK_MOD_SHIFT);
        return true;
    }
    /* Ctrl+Alt+letter the layout does not turn into a character: ESC then
     * the control byte. When it is AltGr, the WM_CHAR sends the character. */
    if (ctrl && alt && vk >= (WPARAM)'A' && vk <= (WPARAM)'Z' &&
        !key_layout_has_char(vk, lParam)) {
        drop_queued_char(hwnd, lParam);
        session_send_key(hwnd, NSK_CHAR, (unsigned char)('a' + (vk - 'A')),
                         NSK_MOD_CTRL | NSK_MOD_ALT);
        return true;
    }

    NsKey k = key_special_from_vk(vk);
    if (k != NSK_NONE) {
        session_send_key(hwnd, k, 0, key_mods(shift, ctrl, alt));
        return true;
    }
    return false;   /* a character key: its WM_CHAR does the sending */
}

/* WM_SYSKEYDOWN: Alt held without Ctrl, or F10. */
SysKeyDownResult key_on_syskeydown(HWND hwnd, WPARAM vk, LPARAM lParam)
{
    const bool alt_ctx  = (lParam & (1L << 29)) != 0;
    const bool extended = (lParam & (1L << 24)) != 0;

    if (key_is_modifier(vk)) return SYSKEYDOWN_NOT_HANDLED;
    /* No transport (a disconnected tab): Alt behaves as before -- untouched
     * by any of this, straight to DefWindowProc. */
    if (!g_active_session || !g_active_session->term || !g_active_session->io.ctx)
        return SYSKEYDOWN_NOT_HANDLED;

    const bool shift = key_is_down(VK_SHIFT);
    const bool ctrl  = key_is_down(VK_CONTROL);

    if (!alt_ctx) {
        /* F10 and Shift+F10 arrive here without Alt: the shell's, not the
         * menu bar's (and Shift+F10 no longer becomes WM_CONTEXTMENU). */
        if (vk == VK_F10) {
            KeyOneShot shot = g_key_oneshot;
            g_key_oneshot = KEY_ONESHOT_NONE;
            g_key_oneshot_char = KEY_ONESHOT_NONE;
            const unsigned int shot_alt = shot == KEY_ONESHOT_ALT ? NSK_MOD_ALT : 0u;
            session_send_key(hwnd, NSK_F10, 0,
                             key_mods(shift, ctrl, false) | shot_alt);
            return SYSKEYDOWN_HANDLED;
        }
        return SYSKEYDOWN_NOT_HANDLED;
    }

    /* Left to Windows, one-shot armed or not: Alt+F4 (close), Alt+Space
     * (system menu; its WM_SYSCHAR is passed too), Alt+Esc (window
     * cycling), Alt+Enter, Alt+Tab, and Alt with a numpad key or a
     * non-extended navigation key, so Alt+0233 still composes a character.
     * A one-shot armed for one of these key-downs is left armed rather than
     * consumed: the raw one-shot bypasses Nutshell's own shortcuts, not the
     * chords Windows keeps for itself. */
    switch (vk) {
        case VK_F4: case VK_SPACE: case VK_ESCAPE: case VK_RETURN: case VK_TAB:
        case VK_CLEAR:
            return SYSKEYDOWN_NOT_HANDLED;
        case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END:
        case VK_PRIOR: case VK_NEXT:
        case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
            if (!extended) return SYSKEYDOWN_NOT_HANDLED;
            break;
        default:
            if (vk >= VK_NUMPAD0 && vk <= VK_DIVIDE) return SYSKEYDOWN_NOT_HANDLED;
            break;
    }

    /* Past this point the key-down is ours: any armed one-shot has done its
     * job (this key already reaches the shell) and is consumed. */
    g_key_oneshot = KEY_ONESHOT_NONE;
    g_key_oneshot_char = KEY_ONESHOT_NONE;

    NsKey k = key_special_from_vk(vk);
    if (k != NSK_NONE) {
        session_send_key(hwnd, k, 0, key_mods(shift, ctrl, true));
        return SYSKEYDOWN_SENT_AND_PASS;
    }
    if (vk == VK_BACK) {
        drop_queued_char(hwnd, lParam);
        session_send_key(hwnd, NSK_BACKSPACE, 0, NSK_MOD_ALT);
        return SYSKEYDOWN_SENT_AND_PASS;
    }
    /* A character key: its WM_SYSCHAR sends ESC and the character. The
     * key-down itself still reaches DefWindowProc (SYSKEYDOWN_SENT_AND_PASS)
     * so Windows' Alt-alone tracking clears, but WM_SYSCHAR stays fully
     * consumed below so the character itself never opens menu mode. */
    return SYSKEYDOWN_SENT_AND_PASS;
}

/* WM_SYSCHAR: an Alt+character. Returns true when sent to the shell (and
 * therefore consumed, not passed to DefWindowProc). */
bool key_on_syschar(HWND hwnd, WPARAM ch, LPARAM lParam)
{
    if (ch == (WPARAM)' ') return false;             /* Alt+Space: system menu */
    if (!(lParam & (1L << 29))) return false;         /* not an Alt character */
    /* No transport (a disconnected tab): Alt behaves as before. */
    if (!g_active_session || !g_active_session->term || !g_active_session->io.ctx)
        return false;
    if (ch == (WPARAM)'\r' || ch == (WPARAM)0x1B) return false;  /* Alt+Enter, Alt+Esc */
    /* Alt+numpad composition keys (non-extended scan codes 0x47-0x53). */
    UINT scan = (UINT)(((ULONG_PTR)lParam >> 16) & 0xFFu);
    if (!(lParam & (1L << 24)) && scan >= 0x47u && scan <= 0x53u) return false;

    {
        unsigned char ob[10];
        size_t on = 0;
        Utf16Route rt = utf16_input_route(&g_char_in, (uint16_t)ch, true, ob, &on);
        if (rt == UTF16_ROUTE_HELD) return true;      /* a high surrogate, held */
        g_key_oneshot_char = KEY_ONESHOT_NONE;
        if (rt == UTF16_ROUTE_SEND) {
            session_send_bytes(hwnd, (const char *)ob, on);   /* ESC + UTF-8 */
            return true;
        }
    }
    session_send_key(hwnd, NSK_CHAR, (unsigned char)ch, NSK_MOD_ALT);
    return true;
}

/* WM_CHAR: a character from the layout -- printable, Ctrl+letter's control
 * byte, Enter, Tab, Escape; any character from U+0080 up goes to the host as
 * UTF-8, one write per character. */
void key_on_char(HWND hwnd, WPARAM wParam)
{
    if (!g_active_session || !g_active_session->term) return;
    unsigned char u8[10];
    size_t u8n = 0;
    Utf16Route rt = utf16_input_route(&g_char_in, (uint16_t)wParam,
                                      g_key_oneshot_char == KEY_ONESHOT_ALT,
                                      u8, &u8n);
    if (rt == UTF16_ROUTE_HELD) return;      /* a high surrogate, held */
    KeyOneShot shot = g_key_oneshot_char;
    g_key_oneshot_char = KEY_ONESHOT_NONE;
    if (rt == UTF16_ROUTE_SEND) {
        session_send_bytes(hwnd, (const char *)u8, u8n);
        return;
    }
    unsigned char c = u8[0];

    if (shot == KEY_ONESHOT_NONE) {
        if (c == 0x16) return;  /* Ctrl+V -- handled via do_paste in WM_KEYDOWN */
        if (c == 0x03 && g_ctrlc_swallow_char) {
            /* Ctrl+Shift+C copied in WM_KEYDOWN -- don't send SIGINT */
            g_ctrlc_swallow_char = false;
            return;
        }
    }
    unsigned int mods = 0;
    /* Ctrl+Space arrives as 0x20 with Ctrl down: NUL (Emacs set-mark, a
     * common tmux prefix). The AltGr guard keeps an AltGr space a space. */
    if (c == 0x20 && key_is_down(VK_CONTROL) && !key_is_down(VK_MENU))
        mods |= NSK_MOD_CTRL;
    if (shot == KEY_ONESHOT_ALT) mods |= NSK_MOD_ALT;
    session_send_key(hwnd, NSK_CHAR, c, mods);
}

/* Edit > Send Key. */
void key_on_send_menu(HWND hwnd, UINT id)
{
    if (id >= IDM_SENDKEY_F1 && id <= IDM_SENDKEY_F12) {
        session_send_key(hwnd, (NsKey)((int)NSK_F1 + (int)(id - IDM_SENDKEY_F1)),
                         0, 0);
        return;
    }
    switch (id) {
        case IDM_SENDKEY_PGUP:
            session_send_key(hwnd, NSK_PGUP, 0, 0);
            break;
        case IDM_SENDKEY_PGDN:
            session_send_key(hwnd, NSK_PGDN, 0, 0);
            break;
        case IDM_SENDKEY_CTRL_V:
            session_send_key(hwnd, NSK_CHAR, (unsigned char)'v', NSK_MOD_CTRL);
            break;
        case IDM_SENDKEY_SHIFT_INSERT:
            session_send_key(hwnd, NSK_INSERT, 0, NSK_MOD_SHIFT);
            break;
        case IDM_SENDKEY_CTRL_EQUALS:
            session_send_key(hwnd, NSK_CHAR, (unsigned char)'=', NSK_MOD_CTRL);
            break;
        case IDM_SENDKEY_CTRL_MINUS:
            session_send_key(hwnd, NSK_CHAR, (unsigned char)'-', NSK_MOD_CTRL);
            break;
        case IDM_SENDKEY_RAW_NEXT:
            g_key_oneshot = KEY_ONESHOT_RAW;
            break;
        case IDM_SENDKEY_ALT_NEXT:
            g_key_oneshot = KEY_ONESHOT_ALT;
            break;
        default:
            break;
    }
}

#endif /* _WIN32 */
