#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <string.h>
#include "session_manager.h"
#include "../core/app_font.h"
#include "ns_font.h"
#include "ns_tokens.h"
#include "../core/ns_scale.h"
#include "../core/ui_theme.h"
#include "../core/edit_scroll.h"
#include "notice_dlg.h"
#include "../core/conpty_anchor.h"
#include "themed_button.h"
#include "custom_scrollbar.h"
#include "icons.h"
#include "../config/profile.h"
#include "../config/config.h"
#include "../core/profile_kind.h"
#include "../core/vector.h"
#include "../core/cmd_classify.h"
#include "local_shell.h"
#include "local_shell_probe.h"
#include "resource.h"
#include "dpi_util.h"
#include "secure_zero.h"
#include "pw_reveal.h"
#include "ns_tip.h"
#include "ns_check.h"
#include "ns_draw.h"
#include "../core/profile_help.h"

#define IDT_AINOTES_SCROLL 50  /* timer ID for AI notes scroll sync */
#define IDT_LIST_SCROLL    51  /* timer ID for session list scroll sync */
#define IDT_HELP_POP       52  /* F1 help showing: hide it when the focus moves */

/* The help tip's controls: every field the user can edit, and the browse
 * button, with the id of its text in profile_help.c. A native test checks that
 * every editable control in the dialog's resource is named here. */
static const struct { int ctl; ProfileHelpId help; } k_help_map[] = {
    { IDC_COMBO_KIND, PH_KIND },
    { IDC_EDIT_NAME, PH_NAME },
    { IDC_EDIT_HOST, PH_HOST },
    { IDC_EDIT_PORT, PH_PORT },
    { IDC_EDIT_USER, PH_USER },
    { IDC_COMBO_AUTH, PH_AUTH },
    { IDC_COMBO_PLATFORM, PH_PLATFORM },
    { IDC_EDIT_PASS, PH_PASSWORD },
    { IDC_EDIT_KEYPATH, PH_KEY },
    { IDC_BTN_BROWSE_KEY, PH_BROWSE },
    { IDC_RUN_NORMAL, PH_RUN_AS },
    { IDC_RUN_ADMIN, PH_RUN_AS },
    { IDC_EDIT_SHELL, PH_SHELL },
    { IDC_COMBO_ANCHOR, PH_RESIZE },
    { IDC_EDIT_AI_NOTES, PH_AI_NOTES },
};
#define N_HELP_MAP ((int)(sizeof(k_help_map) / sizeof(k_help_map[0])))

/* Posted by WM_DPICHANGED: re-fit the text and the keys once the default
 * processing (which rescales the dialog's children) has run. */
#define SM_REFIT (WM_APP + 1)

/* The buttons drawn as tactile keys. */
static const int k_key_ids[] = {
    IDC_BTN_NEW, IDC_BTN_EDIT, IDC_BTN_DELETE,
    IDC_BTN_SAVE, IDC_BTN_BROWSE_KEY, IDOK, IDCANCEL,
    IDC_RUN_NORMAL, IDC_RUN_ADMIN   /* the switch: radio buttons, ns_check paints them */
};
#define N_KEY_IDS ((int)(sizeof(k_key_ids) / sizeof(k_key_ids[0])))

/* ---- Internal state passed through GWLP_USERDATA ---- */

typedef struct {
    Config     *cfg;
    const char *config_path;
    Profile    *out_profile;
    int         edit_idx;   /* -1 = new entry; >= 0 = index in cfg->profiles */
    HFONT       hDlgFont;
    const ThemeColors *theme;
    HBRUSH      hBrBgPrimary;
    HBRUSH      hBrBgSecondary;
    HWND        hAiScrollbar; /* custom scrollbar for AI notes edit */
    int         ai_line_h;    /* cached line height in px for AI notes */
    HWND        hListScrollbar; /* custom scrollbar for session listbox */
    HWND        hTip;         /* the help tip (ns_tip), hover and F1 */
    HWND        tip_focus;    /* the control whose F1 help is showing, or NULL */
    ProfileKind last_kind;    /* ProfileKind the Type combo showed before the current change */
    int         key_face96[N_KEY_IDS]; /* each key's face height at 96 DPI (see sm_fit_keys) */

    /* Shell combo (IDC_EDIT_SHELL): row 0 is always "Automatic (...)",
     * stored command "" (index 0 of shell_cmd is unused/empty); rows 1..n
     * mirror local_shell_list_available(), stored command shell_cmd[i] is
     * that row's full quoted command line and shell_label[i] its display
     * text (row 0's own label too, at index 0).
     *
     * CBS_DROPDOWN's own default processing copies the selected row's
     * LIST TEXT (the label) into the edit control right after CBN_SELCHANGE
     * returns -- unconditionally, so any attempt here to instead show the
     * resolved command line in the edit box is silently overwritten by it.
     * Rather than fight that (a former version of this dialog tried to, and
     * ended up saving the label text itself as the profile's shell command
     * -- see the review finding), form_read() below maps whatever text is
     * showing back to a command by comparing it against shell_label[]: a
     * match uses that row's shell_cmd[] (empty, i.e. automatic, for row 0);
     * anything else is the user's own typed command, stored verbatim. This
     * works regardless of exactly when the label gets copied in, because
     * shell_combo_selchange() below sets the very same label text itself. */
    char        shell_cmd[LOCAL_SHELL_CHOICE_MAX + 1][LOCAL_SHELL_CMD_MAX];
    char        shell_label[LOCAL_SHELL_CHOICE_MAX + 1][96];
    int         shell_choice_count;
} SessMgrState;

/* ---- Helpers ---- */

/* Shown in the list while no session is saved. */
#define SESSMGR_EMPTY_TEXT "No sessions yet. Click New to add one."

/* The "Admin" label at the right end of a session row, `row` minus `pad`: a
 * shield and the word on a small raised pill. It only says what the session is;
 * it is not a key. Returns its left edge, where the name has to stop. */
static int paint_admin_label(HDC hdc, const RECT *row, int pad, int dpi)
{
    const ThemeTokens *tk = ns_tokens();
    static const char text[] = "Admin";
    HGDIOBJ old_font = SelectObject(hdc, ns_font(FONT_CAPTION, dpi));
    SIZE sz = { 0, 0 };
    GetTextExtentPoint32A(hdc, text, (int)sizeof(text) - 1, &sz);
    const int in = ns_scale(5, dpi);
    const int inset = ns_scale(2, dpi);
    RECT pill = { 0, row->top + inset, row->right - pad, row->bottom - inset };
    const int h = pill.bottom - pill.top;
    int side = ns_scale(12, dpi);
    if (side > h) side = h;
    pill.left = pill.right - (in + side + in / 2 + (int)sz.cx + in + inset);
    ns_draw_round_fill(hdc, &pill, ns_scale(R_CTRL, dpi), theme_cr(tk->raised.base), 255);

    RECT ic = { pill.left + in, pill.top + (h - side) / 2, 0, 0 };
    ic.right = ic.left + side;
    ic.bottom = ic.top + side;
    ns_icon_draw(hdc, NS_ICON_SHIELD, &ic, theme_cr(tk->text_main), (UINT)dpi);
    RECT tr = { ic.right + in / 2, pill.top, pill.right, pill.bottom };
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, theme_cr(tk->text_main));
    DrawTextA(hdc, text, -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
    SelectObject(hdc, old_font);
    return pill.left;
}

/* Paint a single owner-drawn session row: theme bg, server icon, name, and the
 * Admin label when the saved session is an administrator shell. */
static void paint_session_row(LPDRAWITEMSTRUCT dis, const ThemeColors *theme,
                              const Config *cfg)
{
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    int selected = (dis->itemState & ODS_SELECTED) != 0;
    int focus    = (dis->itemState & ODS_FOCUS) != 0;

    COLORREF bg = selected ? theme_cr(theme->accent)
                           : theme_cr(theme->bg_secondary);
    COLORREF fg = selected ? theme_cr(theme->bg_primary)
                           : theme_cr(theme->text_main);

    HBRUSH br = CreateSolidBrush(bg);
    FillRect(hdc, &rc, br);
    DeleteObject(br);

    UINT dpi = (UINT)get_window_dpi(GetParent(dis->hwndItem));
    if (dpi == 0) dpi = 96;

    /* A negative item id is the listbox asking for its focus rectangle when
     * it has no items: there is no row to draw, so no icon and no name. The
     * empty-list text is painted by list_empty_proc, not here. */
    if ((INT)dis->itemID < 0) return;

    int row_h = rc.bottom - rc.top;
    int pad   = 4;
    int icon_sz = row_h - pad * 2;
    if (icon_sz < 12) icon_sz = 12;

    RECT icon_rc = {
        rc.left + pad,
        rc.top + (row_h - icon_sz) / 2,
        rc.left + pad + icon_sz,
        rc.top + (row_h - icon_sz) / 2 + icon_sz
    };
    ns_icon_draw(hdc, NS_ICON_SERVER, &icon_rc, fg, dpi);

    int text_right = rc.right - pad;
    if ((size_t)dis->itemID < vec_size(&cfg->profiles) &&
        config_profile_as_admin((const Profile *)vec_get(&cfg->profiles, (size_t)dis->itemID)))
        text_right = paint_admin_label(hdc, &rc, pad, (int)dpi) - pad;

    {
        char text[256];
        text[0] = '\0';
        SendMessageA(dis->hwndItem, LB_GETTEXT, dis->itemID, (LPARAM)text);

        RECT text_rc = {
            icon_rc.right + pad,
            rc.top,
            text_right,
            rc.bottom
        };
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, fg);
        DrawTextA(hdc, text, -1, &text_rc,
                  DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    }

    if (focus) DrawFocusRect(hdc, &rc);
}

/* Subclass of the session list: while it holds no item, WM_PAINT shows
 * SESSMGR_EMPTY_TEXT in the dim text colour on the list's own background.
 * The list owner-draws only its rows, so without this the text would vanish
 * at the next repaint. ref is the dialog's const ThemeColors *. */
#define SESSMGR_LIST_SUBCLASS_ID 1

static LRESULT CALLBACK list_empty_proc(HWND hList, UINT m, WPARAM wp, LPARAM lp,
                                        UINT_PTR id, DWORD_PTR ref)
{
    if (m == WM_PAINT && SendMessage(hList, LB_GETCOUNT, 0, 0) == 0) {
        const ThemeColors *theme = (const ThemeColors *)ref;
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hList, &ps);
        RECT rc;
        GetClientRect(hList, &rc);
        HBRUSH br = CreateSolidBrush(theme_cr(theme->bg_secondary));
        FillRect(hdc, &rc, br);
        DeleteObject(br);

        int dpi = get_window_dpi(GetParent(hList));
        if (dpi <= 0) dpi = 96;
        int row_h = (int)SendMessage(hList, LB_GETITEMHEIGHT, 0, 0);
        if (row_h <= 0) row_h = ns_scale(24, dpi);
        RECT msg_rc = rc;
        msg_rc.left  += ns_scale(8, dpi);
        msg_rc.right -= ns_scale(8, dpi);
        HFONT old_font = (HFONT)SelectObject(hdc, ns_font(FONT_BODY, dpi));
        /* The first line sits where a row's text would; more wrap below it. */
        TEXTMETRICA tm;
        if (GetTextMetricsA(hdc, &tm) && row_h > tm.tmHeight)
            msg_rc.top += (row_h - tm.tmHeight) / 2;
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, theme_cr(ns_tokens()->text_dim));
        DrawTextA(hdc, SESSMGR_EMPTY_TEXT, -1, &msg_rc,
                  DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(hdc, old_font);
        EndPaint(hList, &ps);
        return 0;
    }
    if (m == WM_NCDESTROY)
        RemoveWindowSubclass(hList, list_empty_proc, id);
    return DefSubclassProc(hList, m, wp, lp);
}

/* Rebuild the listbox from cfg->profiles.  Falls back to host if name is empty. */
static void list_rebuild(HWND hList, const Config *cfg)
{
    SendMessage(hList, LB_RESETCONTENT, 0, 0);
    size_t n = vec_size(&cfg->profiles);
    for (size_t i = 0; i < n; i++) {
        const Profile *pr = (const Profile *)vec_get(&cfg->profiles, i);
        const char *label = (pr->name[0] != '\0') ? pr->name : pr->host;
        SendMessageA(hList, LB_ADDSTRING, 0, (LPARAM)label);
    }
    /* The empty-list text paints only while the count is zero. */
    InvalidateRect(hList, NULL, TRUE);
}

/* ANSI (the display names and command lines local_shell.c builds are all
 * plain ASCII) -> wide, for CB_SETCUEBANNER -- the combobox-edit-control
 * form of the message, not EM_SETCUEBANNER, which a combo box's own HWND
 * does not respond to (only the plain edit control comctl32 creates as its
 * child does, and that child is never what GetDlgItem/SendDlgItemMessage on
 * the combo's own ID reaches). CB_SETCUEBANNER additionally needs comctl32
 * v6, i.e. the app manifest's isolationAwareness/common-controls dependency
 * -- nutshell.manifest does not currently declare one, so this is a no-op
 * on this build; that is acceptable (the field is still usable, it just
 * shows no placeholder text), and sending EM_SETCUEBANNER at a combo box
 * HWND instead would silently do nothing either way, just for the wrong
 * reason. */
static void set_cue_banner(HWND ctrl, const char *text)
{
    if (!ctrl || !text) return;
    wchar_t wbuf[LOCAL_SHELL_CMD_MAX];
    int n = MultiByteToWideChar(CP_UTF8, 0, text, -1, wbuf, (int)(sizeof(wbuf) / sizeof(wbuf[0])));
    if (n <= 0) return;
    SendMessage(ctrl, CB_SETCUEBANNER, 0, (LPARAM)wbuf);
}

/* Populate the Shell combo: row 0 "Automatic (<whatever it resolves to
 * right now>)" (stored command ""), then one row per
 * local_shell_list_available() result (stored command: that row's full
 * command line). Also limits the edit portion to sizeof(Profile.shell)-1
 * chars, so a long custom command line is refused at the keystroke rather
 * than silently truncated at save. Called once, from WM_INITDIALOG. */
static void shell_combo_populate(HWND hwnd, SessMgrState *st)
{
    HWND hShell = GetDlgItem(hwnd, IDC_EDIT_SHELL);
    if (!hShell) return;

    SendMessage(hShell, CB_LIMITTEXT, (WPARAM)(sizeof(((Profile *)0)->shell) - 1), 0);

    LocalShellProbe probe;
    local_shell_fill_probe(&probe);

    LocalShellChoice choices[LOCAL_SHELL_CHOICE_MAX];
    int n = local_shell_list_available(&probe, choices, LOCAL_SHELL_CHOICE_MAX);
    if (n < 0) n = 0;
    if (n > LOCAL_SHELL_CHOICE_MAX) n = LOCAL_SHELL_CHOICE_MAX;

    if (n > 0) {
        snprintf(st->shell_label[0], sizeof(st->shell_label[0]),
                "Automatic (%s)", choices[0].display);
    } else {
        snprintf(st->shell_label[0], sizeof(st->shell_label[0]),
                "Automatic (no shell found)");
    }
    SendMessageA(hShell, CB_ADDSTRING, 0, (LPARAM)st->shell_label[0]);
    st->shell_cmd[0][0] = '\0';

    for (int i = 0; i < n; i++) {
        snprintf(st->shell_label[i + 1], sizeof(st->shell_label[i + 1]),
                "%s", choices[i].display);
        SendMessageA(hShell, CB_ADDSTRING, 0, (LPARAM)st->shell_label[i + 1]);
        snprintf(st->shell_cmd[i + 1], sizeof(st->shell_cmd[i + 1]),
                "%s", choices[i].command);
    }
    st->shell_choice_count = n;

    SendMessage(hShell, CB_SETCURSEL, 0, 0);
    SetDlgItemTextA(hwnd, IDC_EDIT_SHELL, "");
    set_cue_banner(hShell, st->shell_label[0]);
}

/* CBN_SELCHANGE on the Shell combo: sets the edit text to the selected
 * row's label (row 0, Automatic, clears it instead so the cue banner shows
 * through). This is also exactly what CBS_DROPDOWN's own default
 * processing does right after CBN_SELCHANGE returns, so setting it here
 * too is belt and braces, not a race with it -- see the SessMgrState
 * comment on shell_label[]. Out-of-range indexes (CB_ERR, or a stale
 * selection from before a repopulate) are left alone. */
static void shell_combo_selchange(HWND hwnd, SessMgrState *st)
{
    HWND hShell = GetDlgItem(hwnd, IDC_EDIT_SHELL);
    int idx = (int)SendMessage(hShell, CB_GETCURSEL, 0, 0);
    if (idx < 0 || idx > st->shell_choice_count) return;
    SetDlgItemTextA(hwnd, IDC_EDIT_SHELL, idx == 0 ? "" : st->shell_label[idx]);
}

/* Maps the Shell combo's current edit text back to what should be saved in
 * Profile.shell: the text matches one of the populated rows' labels
 * exactly -> that row's command (empty, i.e. automatic, for row 0);
 * anything else -> the typed text itself, verbatim, as a custom command.
 * See the SessMgrState comment on shell_label[] for why matching against
 * the label (not the command) is what makes this robust regardless of
 * combo box internals. */
static void shell_combo_read(HWND hwnd, const SessMgrState *st, char *out, size_t out_size)
{
    char text[LOCAL_SHELL_CMD_MAX];
    GetDlgItemTextA(hwnd, IDC_EDIT_SHELL, text, sizeof(text));

    for (int i = 0; i <= st->shell_choice_count; i++) {
        if (strcmp(text, st->shell_label[i]) == 0) {
            snprintf(out, out_size, "%s", st->shell_cmd[i]);
            return;
        }
    }
    snprintf(out, out_size, "%s", text);
}

/* The reverse of shell_combo_read(): given a profile's saved shell command,
 * selects the combo row whose stored command matches it exactly (row 0,
 * empty, for automatic) and shows that row's label, exactly as if the user
 * had just picked it from the dropdown; a command that matches no row (a
 * custom one) deselects the combo and shows the raw command text instead,
 * ready to edit further. */
static void shell_combo_show(HWND hwnd, const SessMgrState *st, const char *shell)
{
    HWND hShell = GetDlgItem(hwnd, IDC_EDIT_SHELL);
    for (int i = 0; i <= st->shell_choice_count; i++) {
        if (strcmp(shell, st->shell_cmd[i]) == 0) {
            SendMessage(hShell, CB_SETCURSEL, (WPARAM)i, 0);
            SetDlgItemTextA(hwnd, IDC_EDIT_SHELL, i == 0 ? "" : st->shell_label[i]);
            return;
        }
    }
    /* A profile saved by the earlier buggy build (see the SessMgrState
     * comment on shell_label[]) may hold the LABEL text itself as shell --
     * e.g. "PowerShell 7" -- rather than the command line it names, because
     * that build saved whatever the edit box was showing without mapping
     * it back first. Recognise that shape too and show (and, the moment
     * this dialog is saved again, persist) that row's real command rather
     * than silently treating the label text as a bogus custom command that
     * resolves to no real executable. Row 0's "Automatic (...)" label is
     * deliberately not matched here -- it embeds this machine's current
     * detection result, not a fixed name, so a stale copy of it is not a
     * reliable signal either way. */
    for (int i = 1; i <= st->shell_choice_count; i++) {
        if (strcmp(shell, st->shell_label[i]) == 0) {
            SendMessage(hShell, CB_SETCURSEL, (WPARAM)i, 0);
            SetDlgItemTextA(hwnd, IDC_EDIT_SHELL, st->shell_label[i]);
            return;
        }
    }
    SendMessage(hShell, CB_SETCURSEL, (WPARAM)-1, 0);
    SetDlgItemTextA(hwnd, IDC_EDIT_SHELL, shell);
}

/* Type combo rows: SSH (0), Local shell (1), Telnet (2). */
static ProfileKind kind_from_combo(int idx)
{
    switch (idx) {
    case 1:  return PROFILE_KIND_LOCAL;
    case 2:  return PROFILE_KIND_TELNET;
    default: return PROFILE_KIND_SSH;
    }
}

static int combo_from_kind(ProfileKind k)
{
    switch (k) {
    case PROFILE_KIND_LOCAL:  return 1;
    case PROFILE_KIND_TELNET: return 2;
    default:                  return 0;
    }
}

/* The Run as switch: 1 = Administrator. */
static void run_as_show(HWND hwnd, int admin)
{
    CheckRadioButton(hwnd, IDC_RUN_NORMAL, IDC_RUN_ADMIN,
                     admin ? IDC_RUN_ADMIN : IDC_RUN_NORMAL);
}

/* Clear all form fields and reset auth combo to Password. */
static void form_clear(HWND hwnd, SessMgrState *st)
{
    SetDlgItemTextA(hwnd, IDC_EDIT_NAME,    "");
    SetDlgItemTextA(hwnd, IDC_EDIT_HOST,    "");
    SetDlgItemInt  (hwnd, IDC_EDIT_PORT,    22, FALSE);
    SetDlgItemTextA(hwnd, IDC_EDIT_USER,    "");
    SetDlgItemTextA(hwnd, IDC_EDIT_PASS,    "");
    SetDlgItemTextA(hwnd, IDC_EDIT_KEYPATH, "");
    shell_combo_show(hwnd, st, "");
    run_as_show(hwnd, 0);
    SetDlgItemTextA(hwnd, IDC_EDIT_AI_NOTES, "");
    SendMessage(GetDlgItem(hwnd, IDC_COMBO_AUTH), CB_SETCURSEL, 0, 0);
    SendMessage(GetDlgItem(hwnd, IDC_COMBO_PLATFORM), CB_SETCURSEL, 0, 0);
    SendMessage(GetDlgItem(hwnd, IDC_COMBO_ANCHOR), CB_SETCURSEL, 0, 0);
    SendMessage(GetDlgItem(hwnd, IDC_COMBO_KIND), CB_SETCURSEL,
                (WPARAM)combo_from_kind(PROFILE_KIND_SSH), 0);
    st->last_kind = PROFILE_KIND_SSH;
}

/* Populate form fields from an existing profile. */
static void form_load(HWND hwnd, SessMgrState *st, const Profile *pr)
{
    SetDlgItemTextA(hwnd, IDC_EDIT_NAME,    pr->name);
    SetDlgItemTextA(hwnd, IDC_EDIT_HOST,    pr->host);
    SetDlgItemInt  (hwnd, IDC_EDIT_PORT,    (UINT)pr->port, FALSE);
    SetDlgItemTextA(hwnd, IDC_EDIT_USER,    pr->username);
    SetDlgItemTextA(hwnd, IDC_EDIT_PASS,    pr->password);
    SetDlgItemTextA(hwnd, IDC_EDIT_KEYPATH, pr->key_path);
    /* Select the row whose stored command matches pr->shell exactly (row 0,
     * automatic, when pr->shell is empty) and show its label, same as if
     * the user had just picked it; a custom command that matches none of
     * the detected shells shows as typed text instead. */
    shell_combo_show(hwnd, st, pr->shell);
    run_as_show(hwnd, config_profile_as_admin(pr));
    SetDlgItemTextA(hwnd, IDC_EDIT_AI_NOTES, pr->ai_notes);
    SendMessage(GetDlgItem(hwnd, IDC_COMBO_AUTH), CB_SETCURSEL,
                pr->auth_type == AUTH_KEY ? 1 : 0, 0);
    ProfileKind loaded_kind = profile_kind_of(pr->kind);
    SendMessage(GetDlgItem(hwnd, IDC_COMBO_KIND), CB_SETCURSEL,
                (WPARAM)combo_from_kind(loaded_kind), 0);
    st->last_kind = loaded_kind;

    /* Select the dropdown row whose config token matches the profile's
     * platform string; fall back to row 0 (Auto-detect) for "auto", an
     * empty field (pre-existing profile struct with no platform saved
     * yet), or a token the current build doesn't recognise. */
    int plat_idx = 0;
    int plat_count = cmd_platform_choice_count();
    for (int i = 0; i < plat_count; i++) {
        const char *tok = cmd_platform_choice_name(i);
        if (tok && strcmp(tok, pr->platform) == 0) {
            plat_idx = i;
            break;
        }
    }
    SendMessage(GetDlgItem(hwnd, IDC_COMBO_PLATFORM), CB_SETCURSEL,
                (WPARAM)plat_idx, 0);
    SendMessage(GetDlgItem(hwnd, IDC_COMBO_ANCHOR), CB_SETCURSEL,
                (WPARAM)top_anchor_mode_from_name(pr->top_anchor), 0);
}

/* Show/hide Key path row and update Pass cue banner based on auth type. */
static void toggle_auth_fields(HWND hwnd)
{
    int  idx    = (int)SendMessage(GetDlgItem(hwnd, IDC_COMBO_AUTH),
                                   CB_GETCURSEL, 0, 0);
    BOOL is_key = (idx == 1);

    ShowWindow(GetDlgItem(hwnd, IDC_STATIC_KEY),      is_key ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(hwnd, IDC_EDIT_KEYPATH),    is_key ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(hwnd, IDC_BTN_BROWSE_KEY),  is_key ? SW_SHOW : SW_HIDE);
    SendMessage(GetDlgItem(hwnd, IDC_EDIT_PASS), EM_SETCUEBANNER, 0,
                (LPARAM)(is_key ? L"Key passphrase (leave blank if none)"
                                : L"Password"));
}

/* Show/hide the SSH connection rows vs. the Local shell command row based
 * on the Type combo's selection. Never leave focus in a control being
 * hidden. */
static void toggle_kind_fields(HWND hwnd)
{
    int  idx      = (int)SendMessage(GetDlgItem(hwnd, IDC_COMBO_KIND),
                                     CB_GETCURSEL, 0, 0);
    ProfileKind kind = kind_from_combo(idx);
    BOOL is_local  = (kind == PROFILE_KIND_LOCAL);
    BOOL is_telnet = (kind == PROFILE_KIND_TELNET);

    static const int telnet_hide_ids[] = {
        IDC_STATIC_AUTH, IDC_COMBO_AUTH, IDC_STATIC_KEY, IDC_EDIT_KEYPATH,
        IDC_BTN_BROWSE_KEY, IDC_STATIC_SHELL, IDC_EDIT_SHELL,
        IDC_STATIC_RUN_AS, IDC_RUN_NORMAL, IDC_RUN_ADMIN,
        IDC_STATIC_ANCHOR, IDC_COMBO_ANCHOR
    };
    static const int ssh_ids[] = {
        IDC_STATIC_HOST, IDC_EDIT_HOST, IDC_STATIC_PORT, IDC_EDIT_PORT,
        IDC_STATIC_USER, IDC_EDIT_USER, IDC_STATIC_AUTH, IDC_COMBO_AUTH,
        IDC_STATIC_PASS, IDC_EDIT_PASS, IDC_STATIC_KEY, IDC_EDIT_KEYPATH,
        IDC_BTN_BROWSE_KEY, IDC_STATIC_ANCHOR, IDC_COMBO_ANCHOR
    };
    static const int shell_ids[] = {
        IDC_STATIC_RUN_AS, IDC_RUN_NORMAL, IDC_RUN_ADMIN, IDC_STATIC_SHELL, IDC_EDIT_SHELL
    };

    const int *hide_ids = is_local  ? ssh_ids
                        : is_telnet ? telnet_hide_ids : shell_ids;
    int        hide_n   = is_local  ? (int)(sizeof(ssh_ids)/sizeof(ssh_ids[0]))
                        : is_telnet ? (int)(sizeof(telnet_hide_ids)/sizeof(telnet_hide_ids[0]))
                                    : (int)(sizeof(shell_ids)/sizeof(shell_ids[0]));

    HWND hFocus = GetFocus();
    for (int i = 0; i < hide_n; i++) {
        HWND hCtl = GetDlgItem(hwnd, hide_ids[i]);
        if (hCtl && hFocus == hCtl) {
            SetFocus(GetDlgItem(hwnd, IDC_EDIT_NAME));
            hFocus = NULL;
        }
    }

    if (is_local) {
        for (int i = 0; i < hide_n; i++)
            ShowWindow(GetDlgItem(hwnd, ssh_ids[i]), SW_HIDE);
        for (size_t i = 0; i < sizeof(shell_ids) / sizeof(shell_ids[0]); i++)
            ShowWindow(GetDlgItem(hwnd, shell_ids[i]), SW_SHOW);
    } else {
        for (int i = 0; i < hide_n; i++)
            ShowWindow(GetDlgItem(hwnd, hide_ids[i]), SW_HIDE);
        ShowWindow(GetDlgItem(hwnd, IDC_STATIC_HOST),  SW_SHOW);
        ShowWindow(GetDlgItem(hwnd, IDC_EDIT_HOST),    SW_SHOW);
        ShowWindow(GetDlgItem(hwnd, IDC_STATIC_PORT),  SW_SHOW);
        ShowWindow(GetDlgItem(hwnd, IDC_EDIT_PORT),    SW_SHOW);
        ShowWindow(GetDlgItem(hwnd, IDC_STATIC_USER),  SW_SHOW);
        ShowWindow(GetDlgItem(hwnd, IDC_EDIT_USER),    SW_SHOW);
        ShowWindow(GetDlgItem(hwnd, IDC_STATIC_PASS),  SW_SHOW);
        ShowWindow(GetDlgItem(hwnd, IDC_EDIT_PASS),    SW_SHOW);
        if (is_telnet) {
            SendMessage(GetDlgItem(hwnd, IDC_EDIT_PASS), EM_SETCUEBANNER, 0,
                        (LPARAM)L"Password (blank: asked at the prompt)");
        } else {
            ShowWindow(GetDlgItem(hwnd, IDC_STATIC_AUTH), SW_SHOW);
            ShowWindow(GetDlgItem(hwnd, IDC_COMBO_AUTH),  SW_SHOW);
            ShowWindow(GetDlgItem(hwnd, IDC_STATIC_ANCHOR), SW_SHOW);
            ShowWindow(GetDlgItem(hwnd, IDC_COMBO_ANCHOR),  SW_SHOW);
            /* Key row's own visibility rule (key auth only) wins; also
             * restores the SSH password cue banner. */
            toggle_auth_fields(hwnd);
        }
    }
}

/* Sync the AI notes edit control's scroll state to the custom scrollbar. */
static void ai_notes_sync_scroll(HWND hwnd, SessMgrState *st)
{
    HWND hEdit = GetDlgItem(hwnd, IDC_EDIT_AI_NOTES);
    csb_sync_edit(hEdit, st->hAiScrollbar, st->ai_line_h);
}

/* Sync the session listbox scroll state to its custom scrollbar. */
static void list_sync_scroll(HWND hwnd, SessMgrState *st)
{
    if (!st->hListScrollbar) return;
    HWND hList = GetDlgItem(hwnd, IDC_LIST_SESSIONS);
    if (!hList) return;

    int total = (int)SendMessage(hList, LB_GETCOUNT, 0, 0);
    int top   = (int)SendMessage(hList, LB_GETTOPINDEX, 0, 0);
    RECT rc;
    GetClientRect(hList, &rc);
    int item_h  = (int)SendMessage(hList, LB_GETITEMHEIGHT, 0, 0);
    int visible = (item_h > 0) ? ((rc.bottom - rc.top) / item_h) : total;

    if (total <= visible) {
        csb_set_range(st->hListScrollbar, 0, 0, 1);
        csb_set_pos(st->hListScrollbar, 0);
        if (IsWindowVisible(st->hListScrollbar))
            ShowWindow(st->hListScrollbar, SW_HIDE);
    } else {
        csb_set_range(st->hListScrollbar, 0, total - 1, visible);
        csb_set_pos(st->hListScrollbar, top);
        if (!IsWindowVisible(st->hListScrollbar))
            ShowWindow(st->hListScrollbar, SW_SHOWNOACTIVATE);
    }
}

/*
 * Read form fields into *pr.
 * Returns 1 on success, 0 if host is empty (caller shows error).
 */
static int form_read(HWND hwnd, const SessMgrState *st, Profile *pr)
{
    int kind_idx  = (int)SendMessage(GetDlgItem(hwnd, IDC_COMBO_KIND),
                                     CB_GETCURSEL, 0, 0);
    ProfileKind kind = kind_from_combo(kind_idx);
    BOOL is_local = (kind == PROFILE_KIND_LOCAL);

    GetDlgItemTextA(hwnd, IDC_EDIT_NAME, pr->name, sizeof(pr->name));

    if (is_local) {
        snprintf(pr->kind, sizeof(pr->kind), "%s", "local");
        shell_combo_read(hwnd, st, pr->shell, sizeof(pr->shell));
        pr->run_as_admin = IsDlgButtonChecked(hwnd, IDC_RUN_ADMIN) == BST_CHECKED;
        GetDlgItemTextA(hwnd, IDC_EDIT_AI_NOTES, pr->ai_notes, sizeof(pr->ai_notes));

        int plat_idx = (int)SendMessage(GetDlgItem(hwnd, IDC_COMBO_PLATFORM),
                                        CB_GETCURSEL, 0, 0);
        const char *plat_tok = cmd_platform_choice_name(plat_idx);
        snprintf(pr->platform, sizeof(pr->platform), "%s", plat_tok ? plat_tok : "auto");

        pr->port      = 22;
        pr->auth_type = AUTH_PASSWORD;
        return 1;
    }

    snprintf(pr->kind, sizeof(pr->kind), "%s", profile_kind_name(kind));
    pr->shell[0] = '\0';

    GetDlgItemTextA(hwnd, IDC_EDIT_HOST, pr->host, sizeof(pr->host));
    if (pr->host[0] == '\0') {
        return 0;
    }
    GetDlgItemTextA(hwnd, IDC_EDIT_USER,    pr->username, sizeof(pr->username));
    GetDlgItemTextA(hwnd, IDC_EDIT_PASS,    pr->password, sizeof(pr->password));
    GetDlgItemTextA(hwnd, IDC_EDIT_KEYPATH, pr->key_path, sizeof(pr->key_path));
    GetDlgItemTextA(hwnd, IDC_EDIT_AI_NOTES, pr->ai_notes, sizeof(pr->ai_notes));

    if (kind == PROFILE_KIND_TELNET) {
        pr->auth_type   = AUTH_PASSWORD;
        pr->key_path[0] = '\0';
    } else {
        int auth_idx  = (int)SendMessage(GetDlgItem(hwnd, IDC_COMBO_AUTH),
                                         CB_GETCURSEL, 0, 0);
        pr->auth_type = (auth_idx == 1) ? AUTH_KEY : AUTH_PASSWORD;
    }

    int plat_idx = (int)SendMessage(GetDlgItem(hwnd, IDC_COMBO_PLATFORM),
                                    CB_GETCURSEL, 0, 0);
    const char *plat_tok = cmd_platform_choice_name(plat_idx);
    snprintf(pr->platform, sizeof(pr->platform), "%s", plat_tok ? plat_tok : "auto");

    /* Resize is SSH's; local and telnet leave it empty and the Save handler
     * carries the stored token (top_anchor_carry). */
    if (kind == PROFILE_KIND_SSH) {
        int anchor_idx = (int)SendMessage(GetDlgItem(hwnd, IDC_COMBO_ANCHOR),
                                          CB_GETCURSEL, 0, 0);
        snprintf(pr->top_anchor, sizeof(pr->top_anchor), "%s",
                 top_anchor_mode_name((TopAnchorMode)(anchor_idx < 0 ? 0 : anchor_idx)));
    }

    BOOL ok;
    UINT port = GetDlgItemInt(hwnd, IDC_EDIT_PORT, &ok, FALSE);
    pr->port  = (ok && port >= 1u && port <= 65535u)
                    ? (int)port : profile_kind_default_port(kind);

    return 1;
}

/* ---- Dialog procedure ---- */

/* ---- F1 help (the keyboard path to the hover help) ---- */

/* The field a focus window stands for: the edit inside an editable combo is
 * the combo. */
static HWND help_focus_owner(HWND h)
{
    char cls[32];
    HWND p = h ? GetParent(h) : NULL;
    if (p) {
        GetClassNameA(p, cls, (int)sizeof(cls));
        if (_stricmp(cls, "ComboBox") == 0) return p;
    }
    return h;
}

static void help_pop_hide(HWND hwnd, SessMgrState *st)
{
    if (!st->tip_focus) return;
    st->tip_focus = NULL;
    KillTimer(hwnd, IDT_HELP_POP);
    ns_tip_unpop(st->hTip, hwnd);
}

static void help_pop_show(HWND hwnd, SessMgrState *st)
{
    HWND f = help_focus_owner(GetFocus());
    help_pop_hide(hwnd, st);
    if (!f || !st->hTip) return;
    for (int i = 0; i < N_HELP_MAP; i++) {
        if (GetDlgItem(hwnd, k_help_map[i].ctl) != f) continue;
        const ProfileHelp *e = profile_help_get((int)k_help_map[i].help);
        RECT rc;
        GetWindowRect(f, &rc);
        /* A combo's window includes its drop-down: anchor to the closed box. */
        COMBOBOXINFO cbi;
        memset(&cbi, 0, sizeof(cbi));
        cbi.cbSize = sizeof(cbi);
        if (GetComboBoxInfo(f, &cbi) && cbi.rcButton.bottom > 0)
            rc.bottom = rc.top + cbi.rcButton.bottom;
        if (e && ns_tip_pop(st->hTip, hwnd, e->text, &rc)) {
            st->tip_focus = f;
            SetTimer(hwnd, IDT_HELP_POP, 100, NULL);
        }
        return;
    }
}

/* A key's lip and shadow live inside its rect, so its window is the face
 * plus ns_key_depth().  Set each key's height from its recorded 96-DPI face
 * height at the current DPI: absolute, so refitting never compounds. */
static void sm_fit_keys(HWND hwnd, const SessMgrState *st)
{
    int dpi = get_window_dpi(hwnd);
    if (dpi <= 0) dpi = 96;
    for (int i = 0; i < N_KEY_IDS; i++) {
        HWND hBtn = GetDlgItem(hwnd, k_key_ids[i]);
        if (!hBtn || st->key_face96[i] <= 0) continue;
        RECT brc;
        GetWindowRect(hBtn, &brc);
        SetWindowPos(hBtn, NULL, 0, 0, brc.right - brc.left,
                     ns_scale(st->key_face96[i], dpi) + ns_key_depth(dpi),
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(hBtn, NULL, TRUE);
    }
}

/* A row of the session list, px at 96 DPI. */
#define SM_ROW_H 22

/* Gives every child the UI font at the current DPI, and fits what follows from
 * it: the labels (the template's are a little short for this font, which cut
 * the tails of "Type:"), the session rows, the notes' line height and the help
 * tip. At WM_INITDIALOG, and after a move to a monitor with another scaling,
 * where default processing gives the children the template's font. */
static void sm_fit_font(HWND hwnd, SessMgrState *st)
{
    int dpi = get_window_dpi(hwnd);
    if (dpi <= 0) dpi = 96;
    HFONT font = ns_font(FONT_BODY, dpi);
    if (!font) return;
    st->hDlgFont = font;

    TEXTMETRIC tm;
    memset(&tm, 0, sizeof(tm));
    HDC hdc = GetDC(hwnd);
    if (hdc) {
        HGDIOBJ old = SelectObject(hdc, font);
        GetTextMetrics(hdc, &tm);
        SelectObject(hdc, old);
        ReleaseDC(hwnd, hdc);
    }
    st->ai_line_h = tm.tmHeight + tm.tmExternalLeading;
    if (st->ai_line_h < 1) st->ai_line_h = ns_scale(16, dpi);

    HWND child = NULL;
    while ((child = FindWindowEx(hwnd, child, NULL, NULL)) != NULL) {
        SendMessage(child, WM_SETFONT, (WPARAM)font, TRUE);
        char cls[16];
        RECT rc;
        if (GetClassNameA(child, cls, (int)sizeof(cls)) &&
            lstrcmpiA(cls, "Static") == 0 && GetWindowRect(child, &rc) &&
            rc.bottom - rc.top < tm.tmHeight)
            SetWindowPos(child, NULL, 0, 0, rc.right - rc.left, tm.tmHeight,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    SendDlgItemMessage(hwnd, IDC_LIST_SESSIONS, LB_SETITEMHEIGHT, 0,
                       ns_scale(SM_ROW_H, dpi));
    if (st->hTip) ns_tip_set_dpi(st->hTip, dpi, font);
}

static INT_PTR CALLBACK SessMgrDlgProc(HWND hwnd, UINT msg,
                                        WPARAM wParam, LPARAM lParam)
{
    SessMgrState *st = (SessMgrState *)GetWindowLongPtr(hwnd, GWLP_USERDATA);

    switch (msg) {

    case WM_INITDIALOG: {
        SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)lParam);
        st = (SessMgrState *)lParam;

        HWND hCombo = GetDlgItem(hwnd, IDC_COMBO_AUTH);
        SendMessageA(hCombo, CB_ADDSTRING, 0, (LPARAM)"Password");
        SendMessageA(hCombo, CB_ADDSTRING, 0, (LPARAM)"SSH Key");
        SendMessage (hCombo, CB_SETCURSEL, 0, 0);

        /* Session type: SSH (default) or Local shell */
        HWND hKind = GetDlgItem(hwnd, IDC_COMBO_KIND);
        SendMessageA(hKind, CB_ADDSTRING, 0, (LPARAM)"SSH");
        SendMessageA(hKind, CB_ADDSTRING, 0, (LPARAM)"Local shell");
        SendMessageA(hKind, CB_ADDSTRING, 0, (LPARAM)"Telnet");
        SendMessage (hKind, CB_SETCURSEL, 0, 0);

        shell_combo_populate(hwnd, st);

        /* Device platform: populated entirely from cmd_classify's table, so
         * adding a vendor later touches one place there and nothing here. */
        HWND hPlatform = GetDlgItem(hwnd, IDC_COMBO_PLATFORM);
        int plat_count = cmd_platform_choice_count();
        for (int i = 0; i < plat_count; i++) {
            const char *label = cmd_platform_choice_label(i);
            SendMessageA(hPlatform, CB_ADDSTRING, 0, (LPARAM)(label ? label : ""));
        }
        SendMessage(hPlatform, CB_SETCURSEL, 0, 0);

        /* Resize: rows in TopAnchorMode order. */
        HWND hAnchor = GetDlgItem(hwnd, IDC_COMBO_ANCHOR);
        SendMessageA(hAnchor, CB_ADDSTRING, 0,
                     (LPARAM)"Auto-detect: top line on Windows servers");
        SendMessageA(hAnchor, CB_ADDSTRING, 0, (LPARAM)"Off: keep the bottom line");
        SendMessageA(hAnchor, CB_ADDSTRING, 0, (LPARAM)"On: keep the top line");
        SendMessage(hAnchor, CB_SETCURSEL, 0, 0);

        /* Limit AI Notes to ~400 words (2559 chars) */
        SendDlgItemMessage(hwnd, IDC_EDIT_AI_NOTES, EM_SETLIMITTEXT, 2559, 0);
        SendMessage(GetDlgItem(hwnd, IDC_EDIT_AI_NOTES), EM_SETCUEBANNER, 0,
                    (LPARAM)L"Notes for AI about this server (max 400 words)");

        /* Match the password field's edit-box limit to Profile.password's
         * buffer size: form_read()'s GetDlgItemTextA() already truncates
         * safely at that size, but without this the box lets the user type
         * (and believe they saved) more than will ever actually be kept. */
        SendDlgItemMessage(hwnd, IDC_EDIT_PASS, EM_SETLIMITTEXT,
                            (WPARAM)(sizeof(((Profile *)0)->password) - 1u), 0);

        /* Theme: look up from config, create brushes, apply title bar + borders.
         * Must happen BEFORE font application, because WM_SETFONT with
         * fRedraw=TRUE triggers WM_CTLCOLOR* messages that need st->theme. */
        {
            int idx = ui_theme_find(st->cfg->settings.colour_scheme);
            st->theme = ui_theme_get(idx);
            st->hBrBgPrimary   = CreateSolidBrush(theme_cr(st->theme->bg_primary));
            st->hBrBgSecondary = CreateSolidBrush(theme_cr(st->theme->bg_secondary));
            themed_apply_title_bar(hwnd, st->theme);
            themed_apply_borders(hwnd, st->theme);

            /* Convert buttons to owner-drawn */
            int init_dpi = get_window_dpi(hwnd);
            if (init_dpi <= 0) init_dpi = 96;
            for (int i = 0; i < N_KEY_IDS; i++) {
                HWND hBtn = GetDlgItem(hwnd, k_key_ids[i]);
                if (hBtn) {
                    if (k_key_ids[i] == IDC_RUN_NORMAL) {
                        ns_check_attach_key(hBtn, NS_ICON_USER);
                    } else if (k_key_ids[i] == IDC_RUN_ADMIN) {
                        ns_check_attach_key(hBtn, NS_ICON_SHIELD);
                    } else {
                        LONG style = GetWindowLong(hBtn, GWL_STYLE);
                        style = (style & ~(BS_DEFPUSHBUTTON | BS_PUSHBUTTON)) | BS_OWNERDRAW;
                        SetWindowLong(hBtn, GWL_STYLE, style);
                    }
                    RECT brc;
                    GetWindowRect(hBtn, &brc);
                    st->key_face96[i] = (brc.bottom - brc.top) * 96 / init_dpi;
                }
            }
            sm_fit_keys(hwnd, st);
        }

        /* Apply configured font at UI size to all child controls.
         * Done after theme setup so WM_CTLCOLOR* repaints use correct colors. */
        sm_fit_font(hwnd, st);

        /* Hover and F1 help, one tool per field. Created after the font loop
         * so it can borrow the dialog font. */
        {
            ThemeTokens tok;
            ui_theme_resolve(st->theme, &tok);
            st->hTip = ns_tip_create(hwnd, get_window_dpi(hwnd), st->hDlgFont, &tok);
            for (int i = 0; st->hTip && i < N_HELP_MAP; i++) {
                const ProfileHelp *e = profile_help_get((int)k_help_map[i].help);
                HWND hc = GetDlgItem(hwnd, k_help_map[i].ctl);
                if (!e || !hc) continue;
                (void)ns_tip_add(st->hTip, hc, e->text);
                /* An editable combo's own window covers only its button. */
                if (k_help_map[i].ctl == IDC_EDIT_SHELL)
                    (void)ns_tip_add_combo(st->hTip, hc, e->text);
            }
        }

        /* Hold-to-reveal eye on the password field. After the font loop so
         * the edit already has its font when the eye is laid out. */
        pw_reveal_attach(GetDlgItem(hwnd, IDC_EDIT_PASS));

        /* Custom scrollbar for AI notes multiline edit */
        {
            HWND hEdit = GetDlgItem(hwnd, IDC_EDIT_AI_NOTES);
            if (hEdit) {
                /* Position the scrollbar on the right edge of the edit */
                RECT erc;
                GetWindowRect(hEdit, &erc);
                POINT pt = { erc.right, erc.top };
                ScreenToClient(hwnd, &pt);
                int eh = erc.bottom - erc.top;

                csb_register(GetModuleHandle(NULL));
                st->hAiScrollbar = csb_create(hwnd, pt.x, pt.y,
                                              CSB_WIDTH, eh, st->theme,
                                              GetModuleHandle(NULL));

                /* Start a timer to sync scroll state (50ms) */
                SetTimer(hwnd, IDT_AINOTES_SCROLL, 50, NULL);
            }
        }

        /* Custom scrollbar for session listbox */
        {
            HWND hList = GetDlgItem(hwnd, IDC_LIST_SESSIONS);
            if (hList) {
                RECT lrc;
                GetWindowRect(hList, &lrc);
                POINT pt = { lrc.right, lrc.top };
                ScreenToClient(hwnd, &pt);
                int lh = lrc.bottom - lrc.top;

                csb_register(GetModuleHandle(NULL));
                st->hListScrollbar = csb_create(hwnd, pt.x, pt.y,
                                                CSB_WIDTH, lh, st->theme,
                                                GetModuleHandle(NULL));
                SetTimer(hwnd, IDT_LIST_SCROLL, 50, NULL);
            }
        }

        SetWindowSubclass(GetDlgItem(hwnd, IDC_LIST_SESSIONS), list_empty_proc,
                          SESSMGR_LIST_SUBCLASS_ID, (DWORD_PTR)st->theme);
        list_rebuild(GetDlgItem(hwnd, IDC_LIST_SESSIONS), st->cfg);
        form_clear(hwnd, st);
        toggle_kind_fields(hwnd);
        toggle_auth_fields(hwnd);
        return TRUE;
    }

    case WM_ACTIVATE:
        /* Mask a held-open password when the dialog loses focus. Return
         * FALSE so default dialog handling continues. */
        if (LOWORD(wParam) == WA_INACTIVE)
            pw_reveal_mask_all(hwnd);
        break;

    case WM_COMMAND: {
        WORD id  = LOWORD(wParam);
        WORD ntf = HIWORD(wParam);

        /* Auth combo changed */
        if (id == IDC_COMBO_AUTH && ntf == CBN_SELCHANGE) {
            toggle_auth_fields(hwnd);
            return TRUE;
        }

        /* Session type combo changed */
        if (id == IDC_COMBO_KIND && ntf == CBN_SELCHANGE) {
            ProfileKind new_kind = kind_from_combo((int)SendMessage(
                GetDlgItem(hwnd, IDC_COMBO_KIND), CB_GETCURSEL, 0, 0));
            BOOL port_ok;
            UINT cur_port = GetDlgItemInt(hwnd, IDC_EDIT_PORT, &port_ok, FALSE);
            if (port_ok) {
                /* Local profiles are saved with port 22, so for the swap a
                 * Local previous kind counts as SSH. */
                ProfileKind from_kind = (st->last_kind == PROFILE_KIND_LOCAL)
                                            ? PROFILE_KIND_SSH : st->last_kind;
                int swapped = profile_kind_swap_port(
                    (int)cur_port, from_kind, new_kind);
                if (swapped != (int)cur_port)
                    SetDlgItemInt(hwnd, IDC_EDIT_PORT, (UINT)swapped, FALSE);
            }
            st->last_kind = new_kind;
            toggle_kind_fields(hwnd);
            return TRUE;
        }

        /* Shell combo: a row picked from the dropdown -- not the user
         * typing, which is CBN_EDITCHANGE and needs no help from here. */
        if (id == IDC_EDIT_SHELL && ntf == CBN_SELCHANGE) {
            shell_combo_selchange(hwnd, st);
            return TRUE;
        }

        /* --- List box notifications --- */
        if (id == IDC_LIST_SESSIONS) {
            HWND hList = GetDlgItem(hwnd, IDC_LIST_SESSIONS);

            if (ntf == LBN_SELCHANGE) {
                /* Single click: highlight + populate form */
                int sel = (int)SendMessage(hList, LB_GETCURSEL, 0, 0);
                if (sel >= 0 && (size_t)sel < vec_size(&st->cfg->profiles)) {
                    st->edit_idx = sel;
                    form_load(hwnd, st,
                        (const Profile *)vec_get(&st->cfg->profiles,
                                                 (size_t)sel));
                    toggle_kind_fields(hwnd);
                    toggle_auth_fields(hwnd);
                }
                return TRUE;
            }

            if (ntf == LBN_DBLCLK) {
                /* Double click: connect immediately */
                int sel = (int)SendMessage(hList, LB_GETCURSEL, 0, 0);
                if (sel >= 0 && (size_t)sel < vec_size(&st->cfg->profiles)) {
                    *st->out_profile =
                        *(const Profile *)vec_get(&st->cfg->profiles,
                                                  (size_t)sel);
                    EndDialog(hwnd, IDOK);
                }
                return TRUE;
            }
        }

        /* --- New: clear form and deselect list --- */
        if (id == IDC_BTN_NEW) {
            st->edit_idx = -1;
            SendMessage(GetDlgItem(hwnd, IDC_LIST_SESSIONS),
                        LB_SETCURSEL, (WPARAM)-1, 0);
            form_clear(hwnd, st);
            toggle_kind_fields(hwnd);
            toggle_auth_fields(hwnd);
            SetFocus(GetDlgItem(hwnd, IDC_EDIT_NAME));
            return TRUE;
        }

        /* --- Edit: load selected profile into form --- */
        if (id == IDC_BTN_EDIT) {
            HWND hList = GetDlgItem(hwnd, IDC_LIST_SESSIONS);
            int  sel   = (int)SendMessage(hList, LB_GETCURSEL, 0, 0);
            if (sel < 0) {
                (void)notice_dlg_msg(hwnd, NOTICE_MSG_SELECT_TO_EDIT, NULL, st->theme);
            } else {
                st->edit_idx = sel;
                form_load(hwnd, st,
                    (const Profile *)vec_get(&st->cfg->profiles,
                                             (size_t)sel));
                toggle_kind_fields(hwnd);
                toggle_auth_fields(hwnd);
                SetFocus(GetDlgItem(hwnd, IDC_EDIT_NAME));
            }
            return TRUE;
        }

        /* --- Delete: remove selected profile --- */
        if (id == IDC_BTN_DELETE) {
            HWND hList = GetDlgItem(hwnd, IDC_LIST_SESSIONS);
            int  sel   = (int)SendMessage(hList, LB_GETCURSEL, 0, 0);
            if (sel < 0) {
                (void)notice_dlg_msg(hwnd, NOTICE_MSG_SELECT_TO_DELETE, NULL, st->theme);
                return TRUE;
            }
            const Profile *pr = (const Profile *)vec_get(
                &st->cfg->profiles, (size_t)sel);
            char confirm[512];
            snprintf(confirm, sizeof(confirm), "Delete \"%s\"?",
                     pr->name[0] ? pr->name : pr->host);
            if (MessageBoxA(hwnd, confirm, "Delete Session",
                            MB_YESNO | MB_ICONWARNING) != IDYES) {
                return TRUE;
            }
            config_profile_free(
                (Profile *)vec_get(&st->cfg->profiles, (size_t)sel));
            vec_remove(&st->cfg->profiles, (size_t)sel);
            /* M5: the profile is already gone from cfg->profiles in memory
             * either way -- report it when it could not also be removed
             * from disk, rather than leaving the user to discover the
             * deleted session is still there on the next launch. */
            if (config_save(st->cfg, st->config_path) != 0) {
                Notice sf;
                notice_save_failed(&sf,
                    "Could not save nutshell.config. The deletion has not "
                    "been written to disk.");
                (void)notice_dlg_show(hwnd, &sf, st->theme);
            }
            list_rebuild(hList, st->cfg);
            st->edit_idx = -1;
            form_clear(hwnd, st);
            toggle_kind_fields(hwnd);
            toggle_auth_fields(hwnd);
            return TRUE;
        }

        /* --- Save: persist form to cfg->profiles --- */
        if (id == IDC_BTN_SAVE) {
            Profile tmp;
            memset(&tmp, 0, sizeof(tmp));
            if (!form_read(hwnd, st, &tmp)) {
                (void)notice_dlg_msg(hwnd, NOTICE_MSG_HOSTNAME_SAVE, NULL, st->theme);
                return TRUE;
            }
            HWND hList = GetDlgItem(hwnd, IDC_LIST_SESSIONS);
            int do_append = 0;
            if (st->edit_idx >= 0 &&
                (size_t)st->edit_idx < vec_size(&st->cfg->profiles)) {
                Profile *existing = (Profile *)vec_get(
                    &st->cfg->profiles, (size_t)st->edit_idx);
                if (strcmp(existing->name, tmp.name) != 0) {
                    char prompt[768];
                    snprintf(prompt, sizeof(prompt),
                        "The name has changed from \"%s\" to \"%s\".\n\n"
                        "Save as a new profile, or rename the existing one?\n\n"
                        "Yes  = save as a new profile\n"
                        "No   = rename the existing profile\n"
                        "Cancel = don't save",
                        existing->name[0] ? existing->name : "(unnamed)",
                        tmp.name[0]      ? tmp.name      : "(unnamed)");
                    int rc = MessageBoxA(hwnd, prompt, "Save Profile",
                                         MB_YESNOCANCEL | MB_ICONQUESTION);
                    if (rc == IDCANCEL) {
                        /* tmp.password already holds whatever the user
                         * typed in the form (form_read() succeeded above) --
                         * wipe it before abandoning the save, same as every
                         * other exit from this handler. */
                        secure_zero(&tmp, sizeof(tmp));
                        return TRUE;
                    }
                    do_append = (rc == IDYES);
                }
            } else {
                do_append = 1;
            }

            if (!do_append) {
                Profile *pr = (Profile *)vec_get(
                    &st->cfg->profiles, (size_t)st->edit_idx);
                /* form_read() never touches password_enc_preserved -- it
                 * isn't a form field -- so carry the existing profile's
                 * preserved blob (a password that could not be decrypted
                 * on this PC/user) forward. Otherwise every edit of this
                 * profile, even an unrelated field, would silently drop it.
                 * secret_prepare() (secrets.c) ignores it the moment
                 * tmp.password is non-empty, so a real new password still
                 * always wins and replaces it. */
                memcpy(tmp.password_enc_preserved, pr->password_enc_preserved,
                       sizeof(tmp.password_enc_preserved));
                /* Likewise Resize: a local or telnet save leaves tmp's token
                 * empty, so keep the stored one for a switch back to SSH. */
                top_anchor_carry(tmp.top_anchor, sizeof(tmp.top_anchor),
                                 pr->top_anchor);
                /* M-4: ... but if the user just typed a new password into
                 * the form, drop that carried-forward blob rather than
                 * leaving it sitting in tmp (and then pr) unused. Otherwise
                 * it lingers in memory, and a later save this same session
                 * that clears the password field again would resurrect the
                 * old foreign blob instead of writing "" like it should. */
                config_secret_drop_stale_preserved(tmp.password,
                    tmp.password_enc_preserved, sizeof(tmp.password_enc_preserved));
                *pr = tmp;
            } else {
                Profile *pr = config_profile_new();
                *pr = tmp;
                top_anchor_carry(pr->top_anchor, sizeof(pr->top_anchor),
                    (st->edit_idx >= 0 &&
                     (size_t)st->edit_idx < vec_size(&st->cfg->profiles))
                        ? ((const Profile *)vec_get(&st->cfg->profiles,
                                                    (size_t)st->edit_idx))->top_anchor
                        : NULL);
                /* Duplicating a profile ("save as new", the Yes answer
                 * above): carry the source profile's preserved blob to the
                 * duplicate only when the password field was left
                 * untouched (still empty -- the box never shows an
                 * undecryptable blob's plaintext, so "untouched" and
                 * "empty" are the same thing here). If the user typed a
                 * new password for the duplicate, that new password always
                 * wins and there is nothing of the old blob worth keeping. */
                if (tmp.password[0] == '\0' && st->edit_idx >= 0 &&
                    (size_t)st->edit_idx < vec_size(&st->cfg->profiles)) {
                    const Profile *src = (const Profile *)vec_get(
                        &st->cfg->profiles, (size_t)st->edit_idx);
                    memcpy(pr->password_enc_preserved, src->password_enc_preserved,
                           sizeof(pr->password_enc_preserved));
                }
                vec_push(&st->cfg->profiles, pr);
                st->edit_idx = (int)vec_size(&st->cfg->profiles) - 1;
            }
            /* M5: report a save failure -- the edit is already applied to
             * cfg->profiles in memory (and will still show in this list),
             * so a silent failure here means the user believes a password
             * or a changed host was saved when it was not. */
            if (config_save(st->cfg, st->config_path) != 0) {
                Notice sf;
                notice_save_failed(&sf,
                    "Could not save nutshell.config. This session has not "
                    "been written to disk.");
                (void)notice_dlg_show(hwnd, &sf, st->theme);
            }
            list_rebuild(hList, st->cfg);
            SendMessage(hList, LB_SETCURSEL, (WPARAM)st->edit_idx, 0);
            secure_zero(&tmp, sizeof(tmp));
            return TRUE;
        }

        /* --- Browse for key file --- */
        if (id == IDC_BTN_BROWSE_KEY) {
            char path[MAX_PATH];
            GetDlgItemTextA(hwnd, IDC_EDIT_KEYPATH, path, sizeof(path));
            OPENFILENAMEA ofn;
            memset(&ofn, 0, sizeof(ofn));
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner   = hwnd;
            ofn.lpstrFilter = "Key files (*.pem;*.key;*.ppk)\0*.pem;*.key;*.ppk\0"
                              "All files (*.*)\0*.*\0";
            ofn.lpstrFile   = path;
            ofn.nMaxFile    = MAX_PATH;
            ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST
                              | OFN_NOCHANGEDIR;
            if (GetOpenFileNameA(&ofn))
                SetDlgItemTextA(hwnd, IDC_EDIT_KEYPATH, path);
            return TRUE;
        }

        /* --- Connect: use current form values --- */
        if (id == IDOK) {
            Profile tmp;
            memset(&tmp, 0, sizeof(tmp));
            if (!form_read(hwnd, st, &tmp)) {
                (void)notice_dlg_msg(hwnd, NOTICE_MSG_HOSTNAME_CONNECT, NULL, st->theme);
                return TRUE;
            }
            *st->out_profile = tmp;
            secure_zero(&tmp, sizeof(tmp));
            EndDialog(hwnd, IDOK);
            return TRUE;
        }

        if (id == IDCANCEL) {
            /* Escape first closes an F1 help that is showing; the close
             * button and a click on Cancel also arrive as IDCANCEL and
             * still close the dialog. */
            if (st && st->tip_focus) {
                help_pop_hide(hwnd, st);
                if (GetKeyState(VK_ESCAPE) & 0x8000) return TRUE;
            }
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        break;
    }

    case WM_VSCROLL:
        /* Custom scrollbar for session listbox */
        if (st && st->hListScrollbar && (HWND)lParam == st->hListScrollbar) {
            WORD code = LOWORD(wParam);
            HWND hList = GetDlgItem(hwnd, IDC_LIST_SESSIONS);
            int top   = (int)SendMessage(hList, LB_GETTOPINDEX, 0, 0);
            int total = (int)SendMessage(hList, LB_GETCOUNT, 0, 0);
            RECT rc;
            GetClientRect(hList, &rc);
            int item_h  = (int)SendMessage(hList, LB_GETITEMHEIGHT, 0, 0);
            int visible = (item_h > 0) ? ((rc.bottom - rc.top) / item_h) : total;
            int new_top = top;
            switch (code) {
            case SB_LINEUP:    new_top = top - 1; break;
            case SB_LINEDOWN:  new_top = top + 1; break;
            case SB_PAGEUP:    new_top = top - visible; break;
            case SB_PAGEDOWN:  new_top = top + visible; break;
            case SB_THUMBTRACK:
            case SB_THUMBPOSITION:
                new_top = csb_get_trackpos(st->hListScrollbar);
                break;
            case SB_TOP:       new_top = 0; break;
            case SB_BOTTOM:    new_top = total - visible; break;
            }
            if (new_top < 0) new_top = 0;
            if (new_top > total - visible) new_top = total - visible;
            SendMessage(hList, LB_SETTOPINDEX, (WPARAM)new_top, 0);
            list_sync_scroll(hwnd, st);
            return TRUE;
        }
        /* Custom scrollbar for AI notes */
        if (st && st->hAiScrollbar && (HWND)lParam == st->hAiScrollbar) {
            WORD code = LOWORD(wParam);
            HWND hEdit = GetDlgItem(hwnd, IDC_EDIT_AI_NOTES);
            int first = (int)SendMessage(hEdit, EM_GETFIRSTVISIBLELINE, 0, 0);
            int delta = 0;
            switch (code) {
            case SB_LINEUP:    delta = -1; break;
            case SB_LINEDOWN:  delta =  1; break;
            case SB_PAGEUP:    delta = -edit_scroll_visible_lines(1, 1) * 3; break;
            case SB_PAGEDOWN:  delta =  edit_scroll_visible_lines(1, 1) * 3; break;
            case SB_THUMBTRACK:
            case SB_THUMBPOSITION:
                delta = edit_scroll_line_delta(
                    csb_get_trackpos(st->hAiScrollbar), first);
                break;
            case SB_TOP:       delta = -first; break;
            case SB_BOTTOM:    delta = 99999;  break;
            }
            if (delta != 0)
                SendMessage(hEdit, EM_LINESCROLL, 0, (LPARAM)delta);
            ai_notes_sync_scroll(hwnd, st);
            return TRUE;
        }
        break;

    case WM_MOUSEWHEEL:
        if (st) {
            /* Forward wheel to AI notes edit */
            HWND hEdit = GetDlgItem(hwnd, IDC_EDIT_AI_NOTES);
            if (hEdit) {
                int zdelta = GET_WHEEL_DELTA_WPARAM(wParam);
                int scroll = edit_scroll_wheel_delta(zdelta, WHEEL_DELTA, 3);
                SendMessage(hEdit, EM_LINESCROLL, 0, (LPARAM)scroll);
                ai_notes_sync_scroll(hwnd, st);
            }
            return TRUE;
        }
        break;

    case WM_TIMER:
        if (wParam == IDT_AINOTES_SCROLL && st) {
            ai_notes_sync_scroll(hwnd, st);
            return TRUE;
        }
        if (wParam == IDT_LIST_SCROLL && st) {
            list_sync_scroll(hwnd, st);
            return TRUE;
        }
        if (wParam == IDT_HELP_POP && st) {
            /* The F1 help follows the focus: it goes when the focus moves. */
            if (help_focus_owner(GetFocus()) != st->tip_focus) help_pop_hide(hwnd, st);
            return TRUE;
        }
        break;

    case WM_HELP:
        /* F1 on the focused field: the same help the hover shows. */
        if (st) help_pop_show(hwnd, st);
        return TRUE;

    case WM_DRAWITEM:
        if (st && st->theme) {
            LPDRAWITEMSTRUCT dis = (LPDRAWITEMSTRUCT)lParam;
            if ((int)dis->CtlID == IDC_LIST_SESSIONS) {
                paint_session_row(dis, st->theme, st->cfg);
                return TRUE;
            }
            int is_primary = ((int)dis->CtlID == IDOK);
            draw_themed_button(dis, st->theme, is_primary);
            return TRUE;
        }
        break;

    case WM_MEASUREITEM:
        if ((int)wParam == IDC_LIST_SESSIONS) {
            LPMEASUREITEMSTRUCT mis = (LPMEASUREITEMSTRUCT)lParam;
            int dpi = get_window_dpi(hwnd);
            if (dpi <= 0) dpi = 96;
            mis->itemHeight = (UINT)ns_scale(SM_ROW_H, dpi);
            return TRUE;
        }
        break;

    case WM_CTLCOLORDLG:
        if (st && st->theme) return (INT_PTR)st->hBrBgPrimary;
        break;

    case WM_CTLCOLORSTATIC:
        if (st && st->theme) {
            SetTextColor((HDC)wParam, theme_cr(st->theme->text_main));
            SetBkColor((HDC)wParam, theme_cr(st->theme->bg_primary));
            return (INT_PTR)st->hBrBgPrimary;
        }
        break;

    case WM_CTLCOLOREDIT:
        if (st && st->theme) {
            SetTextColor((HDC)wParam, theme_cr(st->theme->text_main));
            SetBkColor((HDC)wParam, theme_cr(st->theme->bg_secondary));
            return (INT_PTR)st->hBrBgSecondary;
        }
        break;

    case WM_CTLCOLORLISTBOX:
        if (st && st->theme) {
            SetTextColor((HDC)wParam, theme_cr(st->theme->text_main));
            SetBkColor((HDC)wParam, theme_cr(st->theme->bg_secondary));
            return (INT_PTR)st->hBrBgSecondary;
        }
        break;

    case WM_DPICHANGED:
        /* Default processing rescales the children; refit the text and
         * the keys after it. */
        PostMessage(hwnd, SM_REFIT, 0, 0);
        break;

    case SM_REFIT:
        if (st) {
            sm_fit_font(hwnd, st);
            sm_fit_keys(hwnd, st);
            InvalidateRect(hwnd, NULL, TRUE);
        }
        return TRUE;

    case WM_MOVE:
        /* The F1 help is a screen-anchored pop-up: it does not follow. */
        if (st) help_pop_hide(hwnd, st);
        break;

    case WM_DESTROY:
        if (st) {
            KillTimer(hwnd, IDT_AINOTES_SCROLL);
            KillTimer(hwnd, IDT_LIST_SCROLL);
            KillTimer(hwnd, IDT_HELP_POP);
            if (st->hTip) DestroyWindow(st->hTip);
            /* st->hDlgFont comes from the ns_font cache — owned there. */
            if (st->hBrBgPrimary)   DeleteObject(st->hBrBgPrimary);
            if (st->hBrBgSecondary) DeleteObject(st->hBrBgSecondary);
        }
        break;
    }
    return FALSE;
}

/* ---- Public API ---- */

int SessionManager_Show(HINSTANCE hInstance, HWND parent,
                        Config *cfg, const char *config_path,
                        Profile *out_profile)
{
    SessMgrState st;
    memset(&st, 0, sizeof(st));
    st.cfg         = cfg;
    st.config_path = config_path;
    st.out_profile = out_profile;
    st.edit_idx    = -1;

    INT_PTR result = DialogBoxParam(hInstance,
                                    MAKEINTRESOURCE(IDD_SESSION_MANAGER),
                                    parent, SessMgrDlgProc, (LPARAM)&st);
    return (result == IDOK) ? 1 : 0;
}
