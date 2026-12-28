# NutshellIT.psm1 — integration-test helpers for driving the real nutshell.exe
# against a live SSH host. Windows PowerShell 5.1 compatible.
#
# Mechanics:
#   * A scratch directory gets a copy of nutshell.exe and a generated
#     nutshell.config holding one key-auth profile for the target host.
#   * The app is launched with `-sn <profile>` so it connects on startup.
#   * Session logging is switched on through the File menu command, and every
#     assertion reads the ANSI-stripped session log — no OCR, no screen reads.
#   * Text and named keys (Send-NutshellText/-Key/-Line, Wait-NutshellShell) go
#     through PostMessage(WM_CHAR / WM_KEYDOWN+WM_KEYUP) straight to the main
#     window's queue — no foreground window, no focus, and no unlocked desktop
#     required. The modifier chords the app reads via GetKeyState (Ctrl+C/V,
#     Ctrl+Shift+C/V, Shift+Insert, Ctrl+= zoom, Ctrl+Shift+W/T) go through
#     Send-NutshellChord, which attaches this thread's input state to the
#     app's UI thread (AttachThreadInput) so a posted key sees the modifier
#     down. Send-NutshellChord also takes -Alt: it sets VK_MENU/VK_LMENU in
#     the shared keyboard-state table and posts WM_SYSKEYDOWN/WM_SYSKEYUP
#     (WM_KEYDOWN/WM_KEYUP when Ctrl is also down) with lParam bit 29 (the
#     context code) set, exactly as real Windows delivers an Alt-held key --
#     the app's own TranslateMessage then synthesises the WM_SYSCHAR for
#     Alt+letter, so this module never posts one itself. F10 (real Windows
#     always delivers it as WM_SYSKEYDOWN/WM_SYSKEYUP, Alt or not) gets the
#     same treatment in both Send-NutshellKey and Send-NutshellChord. Nothing
#     in this module needs a foreground window or an unlocked desktop.
#   * Dialogs (Session Manager, Settings, paste preview, passphrase prompt,
#     host-key/error MessageBoxes, About) are driven the same posted way:
#     GetDlgItem/EnumChildWindows to find a control by its resource id, then
#     WM_SETTEXT / BM_CLICK / CB_*/LB_* messages — see the "Dialog helpers"
#     section below.
#   * Screenshots use PrintWindow for evidence; Get-NutshellPixel/
#     Test-NutshellPixelNear/Get-NutshellThemeColor turn a capture into an
#     oracle by comparing sampled pixels against src/core/ui_theme.c's tokens.

Set-StrictMode -Version 2

Add-Type -AssemblyName System.Drawing
# UIA is loaded per the brief's dialog-helper design (EnumChildWindows/GetDlgCtrlID
# as the documented fallback for controls UIA does not expose). In practice every
# Nutshell dialog turned out to be a plain resource dialog (Session Manager) or a
# hand-built child-window dialog (Settings, paste preview, passphrase prompt,
# About) with real Win32 control IDs on every control -- confirmed by reading
# resource.rc / settings.c / paste_dlg.c / window.c -- so the concrete helpers
# below use GetDlgItem + the recursive EnumChildWindows fallback throughout and
# never needed to walk the UIA tree. The assemblies stay loaded (best-effort) so
# a future helper that needs them (e.g. a dialog with no real control ID) has
# them available without another Add-Type call.
try {
    Add-Type -AssemblyName UIAutomationClient -ErrorAction Stop
    Add-Type -AssemblyName UIAutomationTypes -ErrorAction Stop
} catch {
    Write-Warning "UIAutomationClient/Types not available ($($_.Exception.Message)); dialog helpers still work via Win32 control IDs."
}
$nutshellNativeSource = @"
using System;
using System.Text;
using System.Runtime.InteropServices;
using System.Collections.Generic;
public class NutshellNative {
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("kernel32.dll")] public static extern bool SetConsoleCtrlHandler(IntPtr h, bool add);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr l);
    [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h, EnumProc f, IntPtr l);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", EntryPoint="PostMessageW")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll", EntryPoint="SystemParametersInfoW")] public static extern bool SystemParametersInfo(uint action, uint p, ref RECT r, uint w);

    /* Primary monitor's work area (the screen minus the taskbar), physical px.
     * SPI_GETWORKAREA = 0x0030. Set-NutshellWindowSize clamps to this so no
     * case depends on how big the runner's logon session happens to be. */
    public static RECT WorkArea() {
        RECT r; r.L = 0; r.T = 0; r.R = 0; r.B = 0;
        if (!SystemParametersInfo(0x0030, 0, ref r, 0)) { r.L = 0; r.T = 0; r.R = 1024; r.B = 768; }
        return r;
    }

    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h, int id);
    [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetParent(IntPtr h);
    [DllImport("user32.dll", EntryPoint="SendMessageW")] public static extern IntPtr SendMsg(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll", EntryPoint="SendMessageW", CharSet=CharSet.Unicode)] public static extern IntPtr SendMsgSb(IntPtr h, uint m, IntPtr w, StringBuilder sb);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint uCode, uint uMapType);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int nCmdShow);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindowEnabled(IntPtr h);
    /* Menu structure (WINDOW-1/MENU-1): the app menu is built entirely in
     * code (src/ui/window.c's create_app_menu(), MF_OWNERDRAW throughout --
     * there is no MENU resource in resource.rc) and every item's text is
     * owner-drawn from the app's own MenuItemData struct, not an MF_STRING,
     * so GetMenuString returns an empty string for every item (confirmed by
     * probing the live app) -- only structure (item/submenu counts and each
     * item's WM_COMMAND id, in order; a separator's id is 0) is recoverable
     * without reading the target process's memory. */
    [DllImport("user32.dll")] public static extern IntPtr GetMenu(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetSubMenu(IntPtr hMenu, int nPos);
    [DllImport("user32.dll")] public static extern int GetMenuItemCount(IntPtr hMenu);
    [DllImport("user32.dll")] public static extern int GetMenuItemID(IntPtr hMenu, int nPos);
    /* title is IntPtr so callers can pass Zero: PowerShell would turn a $null string into "" (match empty titles only). */
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string cls, IntPtr title);
    [DllImport("user32.dll", EntryPoint="SendMessageW", CharSet=CharSet.Unicode)] public static extern IntPtr SendMsgStr(IntPtr h, uint m, IntPtr w, string l);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
    /* Attached-input plumbing for Send-NutshellChord. Two threads whose input
     * is attached share one input queue and, with it, one keyboard-state
     * table: SetKeyboardState from this thread is then what the app's
     * GetKeyState (and its message loop's TranslateMessage) reads. That is how
     * a posted WM_KEYDOWN can carry a modifier without any real input, a
     * foreground window or an unlocked desktop. */
    [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint idAttach, uint idAttachTo, bool fAttach);
    [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")] public static extern bool GetKeyboardState(byte[] state);
    [DllImport("user32.dll")] public static extern bool SetKeyboardState(byte[] state);
    [DllImport("user32.dll", EntryPoint="SendMessageTimeoutW")]
    public static extern IntPtr SendMessageTimeout(IntPtr h, uint m, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
    [DllImport("kernel32.dll")] public static extern IntPtr GetStdHandle(int nStdHandle);
    [DllImport("kernel32.dll", SetLastError=true, CharSet=CharSet.Unicode)]
    public static extern IntPtr CreateFileW(string name, uint access, uint share, IntPtr sec, uint creation, uint flags, IntPtr template);
    [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
    [StructLayout(LayoutKind.Sequential)] public struct COORD { public short X, Y; }
    [StructLayout(LayoutKind.Sequential)] public struct SMALL_RECT { public short Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)]
    public struct CONSOLE_SCREEN_BUFFER_INFO {
        public COORD dwSize; public COORD dwCursorPosition; public ushort wAttributes;
        public SMALL_RECT srWindow; public COORD dwMaximumWindowSize;
    }
    [DllImport("kernel32.dll")] public static extern bool GetConsoleScreenBufferInfo(IntPtr h, out CONSOLE_SCREEN_BUFFER_INFO info);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode)]
    public static extern bool ReadConsoleOutputCharacterW(IntPtr h, StringBuilder buf, uint n, COORD coord, out uint read);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode)]
    public static extern bool WriteConsoleW(IntPtr h, string buf, uint n, out uint written, IntPtr reserved);

    /* Write one line straight to the console's active screen buffer, on the
     * same "CONOUT$" channel ReadConsoleTail reads and nutshell.exe's
     * cli_output() writes. Write-Host is NOT equivalent: a PowerShell host
     * whose output has been redirected to a pipe (this harness's usual
     * situation, and a CI runner's) sends Write-Host down that pipe, so it
     * never appears in the screen buffer at all. Used by cases\70-cli.ps1 to
     * fence one case's console output off from the previous case's. Returns
     * false when there is no console to write to. */
    public static bool WriteConsoleLine(string text) {
        IntPtr h = CreateFileW("CONOUT$", 0xC0000000 /* GENERIC_READ|WRITE */,
            3 /* FILE_SHARE_READ|WRITE */, IntPtr.Zero, 3 /* OPEN_EXISTING */, 0, IntPtr.Zero);
        if (h == IntPtr.Zero || h == new IntPtr(-1)) return false;
        try {
            string s = text + "\r\n";
            uint written;
            return WriteConsoleW(h, s, (uint)s.Length, out written, IntPtr.Zero);
        } finally {
            CloseHandle(h);
        }
    }

    /* Read the trailing N screen rows of the active console this process is
     * attached to. Used to recover the text nutshell.exe -v prints: it calls
     * AttachConsole(ATTACH_PARENT_PROCESS) then freopen("CONOUT$", ...)
     * (src/main.c's cli_output), which opens the console's *active screen
     * buffer* directly -- distinct from GetStdHandle(STD_OUTPUT_HANDLE),
     * which this harness process may have had redirected to a pipe by
     * whatever launched it, even though it (and its child nutshell.exe,
     * which inherits the attachment) are still attached to a real console
     * underneath. Opening "CONOUT$" the same way cli_output does -- instead
     * of GetStdHandle -- reads that same active screen buffer regardless of
     * what our own STD_OUTPUT_HANDLE points to. */
    public static string ReadConsoleTail(int lines) {
        IntPtr h = CreateFileW("CONOUT$", 0xC0000000 /* GENERIC_READ|WRITE */,
            3 /* FILE_SHARE_READ|WRITE */, IntPtr.Zero, 3 /* OPEN_EXISTING */, 0, IntPtr.Zero);
        if (h == IntPtr.Zero || h == new IntPtr(-1)) return "";
        try {
            CONSOLE_SCREEN_BUFFER_INFO info;
            if (!GetConsoleScreenBufferInfo(h, out info)) return "";
            int width = info.dwSize.X;
            int curY = info.dwCursorPosition.Y;
            int startY = Math.Max(0, curY - lines + 1);
            var sb = new StringBuilder();
            for (int y = startY; y <= curY; y++) {
                var line = new StringBuilder(width);
                COORD coord; coord.X = 0; coord.Y = (short)y;
                uint read;
                ReadConsoleOutputCharacterW(h, line, (uint)width, coord, out read);
                sb.Append(line.ToString());
                sb.Append('\n');
            }
            return sb.ToString();
        } finally {
            CloseHandle(h);
        }
    }

    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }

    /* Descendant windows of root (recursive -- EnumChildWindows walks the
     * whole subtree, not just direct children), as hwnd\tctrlId\tclass\ttext. */
    public static List<string> ListChildren(IntPtr root) {
        var o = new List<string>();
        EnumChildWindows(root, (h, l) => {
            var c = new StringBuilder(256); GetClassName(h, c, 256);
            var t = new StringBuilder(256); GetWindowText(h, t, 256);
            int id = GetDlgCtrlID(h);
            o.Add(string.Format("{0}\t{1}\t{2}\t{3}", (long)h, id, c, t));
            return true; }, IntPtr.Zero);
        return o;
    }

    /* First descendant (any depth) with the given control id, or Zero. */
    public static IntPtr FindChildById(IntPtr root, int id) {
        IntPtr found = IntPtr.Zero;
        EnumChildWindows(root, (h, l) => {
            if (GetDlgCtrlID(h) == id) { found = h; return false; }
            return true; }, IntPtr.Zero);
        return found;
    }

    /* Left-click at an offset from the window's top-left corner (physical px). */
    public static void ClickAt(IntPtr h, int ox, int oy) {
        RECT r; GetWindowRect(h, out r);
        SetCursorPos(r.L + ox, r.T + oy); System.Threading.Thread.Sleep(100);
        mouse_event(0x0002, 0, 0, 0, IntPtr.Zero); System.Threading.Thread.Sleep(60);
        mouse_event(0x0004, 0, 0, 0, IntPtr.Zero);
    }

    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }

    /* Client size of a window (physical px). */
    public static RECT ClientSize(IntPtr h) { RECT r; GetClientRect(h, out r); return r; }

    /* Left-click at client coordinates — independent of title bar / menu bar
     * height, which differ between DPIs and Windows versions. */
    public static void ClickClient(IntPtr h, int cx, int cy) {
        POINT p; p.X = cx; p.Y = cy; ClientToScreen(h, ref p);
        SetCursorPos(p.X, p.Y); System.Threading.Thread.Sleep(100);
        mouse_event(0x0002, 0, 0, 0, IntPtr.Zero); System.Threading.Thread.Sleep(60);
        mouse_event(0x0004, 0, 0, 0, IntPtr.Zero);
    }

    public static List<string> ListWindows(uint pid) {
        var o = new List<string>();
        EnumWindows((h, l) => {
            uint p; GetWindowThreadProcessId(h, out p);
            if (p == pid && IsWindowVisible(h)) {
                var c = new StringBuilder(256); GetClassName(h, c, 256);
                var t = new StringBuilder(256); GetWindowText(h, t, 256);
                o.Add(string.Format("{0}\t{1}\t{2}", (long)h, c, t));
            }
            return true; }, IntPtr.Zero);
        return o;
    }
}
"@
# Stale-console guard (applies to both Add-Type calls). A type this PowerShell
# session already loaded cannot be redefined: Import-Module -Force re-runs this
# file, but the old NutshellNative / NutshellSelNative stay, and the first call
# to a member added since fails mid-case with "[NutshellSelNative] does not
# contain a method named 'GetSystemMetrics'". Add-Type caches by source text,
# so an UNCHANGED source re-imports as a no-op and the error fires only when
# the source really changed (a new member, or a changed body or signature).
# Each Add-Type is therefore wrapped to say what to do; there is no way to
# unload a type from a session.
try { Add-Type -TypeDefinition $nutshellNativeSource -ErrorAction Stop }
catch {
    throw ("The type [NutshellNative] is already loaded in this console with different source: the harness " +
           "module changed since this console loaded it, and a loaded type cannot be redefined. " +
           "Open a new PowerShell window and run again. Original error: " + $_.Exception.Message)
}

[NutshellNative]::SetProcessDPIAware() | Out-Null

# Character selection in the AI panel (spec docs/superpowers/specs/
# 2026-10-18-ai-panel-text-selection-design.md section 7): global atoms name
# the word CLV_MSG_QUERY_WORD looks for, and SetFocus moves keyboard focus
# once this thread's input is attached to the app's UI thread.
$nutshellSelNativeSource = @"
using System;
using System.Runtime.InteropServices;
public static class NutshellSelNative {
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode)] public static extern ushort GlobalAddAtom(string name);
    [DllImport("kernel32.dll")] public static extern ushort GlobalDeleteAtom(ushort atom);
    [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr h);
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int index);
    [DllImport("user32.dll", EntryPoint="GetClassLongPtrW")] public static extern IntPtr GetClassLongPtr(IntPtr h, int index);
}
"@
try { Add-Type -TypeDefinition $nutshellSelNativeSource -ErrorAction Stop }
catch {
    throw ("The type [NutshellSelNative] is already loaded in this console with different source: the harness " +
           "module changed since this console loaded it, and a loaded type cannot be redefined. " +
           "Open a new PowerShell window and run again. Original error: " + $_.Exception.Message)
}

$script:CLV_MSG_QUERY_WORD = 0x8051   # WM_APP + 0x51, src/ui/chat_listview.h
$script:WM_MOUSEMOVE       = 0x0200

function Get-NutshellWindowDpi {
    <# The DPI the app's main window runs at (96 = 100%). Cases whose geometry
       is in physical pixels scale a 96-DPI number by this / 96. Falls back to
       96 when GetDpiForWindow is missing (Windows older than 10 1607) or
       returns 0 (a window that is gone). #>
    param([Parameter(Mandatory)] $Session)
    try {
        $d = [int][NutshellNative]::GetDpiForWindow($Session.Main)
        if ($d -gt 0) { return $d }
    } catch { }
    return 96
}

function Get-NutshellChatList {
    <# HWND of the AI panel's message list (class NutshellChatList), or Zero. #>
    param([Parameter(Mandatory)] $Session)
    $p = Get-NutshellAiPanel -Session $Session
    if ($p -eq [IntPtr]::Zero) { return [IntPtr]::Zero }
    return [NutshellNative]::FindWindowEx($p, [IntPtr]::Zero, "NutshellChatList", [IntPtr]::Zero)
}

function Get-NutshellChatWordRect {
    <# Where the chat list painted a word -- --ui-demo only. Asks the list with
       CLV_MSG_QUERY_WORD for the first painted run of item -Item (0 = the
       first item in the list; -Thinking for its Thinking body) that begins
       with -Word (ASCII). Returns @{X;Y;W;H} in the list's client pixels, W
       ending at the word's last character (its trailing blank excluded), or
       $null when no painted run begins with it. A word below the visible
       area still answers, with Y at or past the list's client height: a
       paint records the whole of every item it touches. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [string] $Word,
          [Parameter(Mandatory)] [int] $Item, [switch] $Thinking)
    $list = Get-NutshellChatList -Session $Session
    if ($list -eq [IntPtr]::Zero) { throw "AI panel message list not found" }
    $atom = [NutshellSelNative]::GlobalAddAtom($Word)
    if ($atom -eq 0) { throw "GlobalAddAtom failed for '$Word'" }
    try {
        $hi = if ($Thinking) { 1 } else { 0 }
        $wp = ($hi -shl 16) -bor ($Item -band 0xFFFF)
        $r = [NutshellNative]::SendMsg($list, $script:CLV_MSG_QUERY_WORD, [IntPtr]$wp, [IntPtr][int]$atom)
    } finally {
        [NutshellSelNative]::GlobalDeleteAtom($atom) | Out-Null
    }
    $v = $r.ToInt64()
    if ($v -eq 0) { return $null }
    return @{
        X = [int]($v -band 0xFFFF)
        Y = [int](($v -shr 16) -band 0xFFFF)
        W = [int](($v -shr 32) -band 0xFFFF)
        H = [int](($v -shr 48) -band 0xFFFF)
    }
}

function ConvertTo-NutshellPointLParam {
    <# MAKELPARAM(x, y) for a mouse message: two 16-bit halves, so a point
       above or left of the window (negative) survives GET_X/Y_LPARAM. #>
    param([int] $X, [int] $Y)
    return [IntPtr]((($Y -band 0xFFFF) -shl 16) -bor ($X -band 0xFFFF))
}

function Set-NutshellCursorParked {
    <# Park the real cursor one pixel inside the bottom-right corner of the
       virtual screen. Windows synthesises a WM_MOUSEMOVE from the real cursor
       (position and button state, wParam 0) when mouse capture changes, and a
       sent button-down takes capture; parked off the window, that move lands
       outside every case's geometry. SetCursorPos fails harmlessly on a locked
       desktop, so a false return is ignored. Not exported. #>
    $vx = [NutshellSelNative]::GetSystemMetrics(76)   # SM_XVIRTUALSCREEN
    $vy = [NutshellSelNative]::GetSystemMetrics(77)   # SM_YVIRTUALSCREEN
    $vw = [NutshellSelNative]::GetSystemMetrics(78)   # SM_CXVIRTUALSCREEN
    $vh = [NutshellSelNative]::GetSystemMetrics(79)   # SM_CYVIRTUALSCREEN
    if ($vw -gt 0 -and $vh -gt 0) {
        [NutshellNative]::SetCursorPos($vx + $vw - 1, $vy + $vh - 1) | Out-Null
    }
}

function Send-NutshellChatDrag {
    <# Drag in the chat list with sent mouse messages: no foreground window,
       but the real cursor is parked in a screen corner (see below). A
       button-down at (FromX, FromY), -Steps moves with the button held to
       (ToX, ToY), -HoldMoves more moves at (ToX, ToY) (each past an edge
       auto-scrolls the list once), then the button-up there.
       Client pixels of the list (Get-NutshellChatWordRect gives them). Sent,
       not posted, so every message is handled -- repaint and hit-test
       included -- before the next one goes. The real cursor is parked in the
       screen's far corner first (see the comment in the body); the list also
       ignores a move without the button, so a stray physical move is not a
       drag point. Run it on a locked or idle desktop, like every
       posted-input case. #>
    param([Parameter(Mandatory)] $Session, [int] $FromX, [int] $FromY,
          [int] $ToX, [int] $ToY, [int] $Steps = 4, [int] $HoldMoves = 0)
    $list = Get-NutshellChatList -Session $Session
    if ($list -eq [IntPtr]::Zero) { throw "AI panel message list not found" }
    Set-NutshellCursorParked
    $mk = [IntPtr]$script:MK_LBUTTON
    [NutshellNative]::SendMsg($list, $script:WM_LBUTTONDOWN, $mk,
        (ConvertTo-NutshellPointLParam -X $FromX -Y $FromY)) | Out-Null
    for ($i = 1; $i -le $Steps; $i++) {
        $x = $FromX + [int](($ToX - $FromX) * $i / $Steps)
        $y = $FromY + [int](($ToY - $FromY) * $i / $Steps)
        [NutshellNative]::SendMsg($list, $script:WM_MOUSEMOVE, $mk,
            (ConvertTo-NutshellPointLParam -X $x -Y $y)) | Out-Null
    }
    for ($i = 0; $i -lt $HoldMoves; $i++) {
        [NutshellNative]::SendMsg($list, $script:WM_MOUSEMOVE, $mk,
            (ConvertTo-NutshellPointLParam -X $ToX -Y $ToY)) | Out-Null
    }
    [NutshellNative]::SendMsg($list, $script:WM_LBUTTONUP, [IntPtr]::Zero,
        (ConvertTo-NutshellPointLParam -X $ToX -Y $ToY)) | Out-Null
    Start-Sleep -Milliseconds 200
}

# ---- Terminal selection (spec docs/superpowers/specs/2026-10-20-putty-selection-design.md 3.2) ----

function Get-NutshellDebugLogText {
    <# The newest debug log of this case (settings: debug_enabled, debug_log_dir
       = "debuglogs"), read with sharing while the app writes it; "" if none. #>
    param([Parameter(Mandatory)] $Session)
    $dir = Join-Path $Session.Env.Root "debuglogs"
    $log = Get-ChildItem -Path (Join-Path $dir "nutshell-*-p*.log") -ErrorAction SilentlyContinue |
           Where-Object { $_.Name -notmatch "\.issue\d+\.log$" } |
           Sort-Object LastWriteTime | Select-Object -Last 1
    if (-not $log) { return "" }
    $fs = [IO.File]::Open($log.FullName, 'Open', 'Read', 'ReadWrite')
    try { $sr = New-Object IO.StreamReader($fs); return $sr.ReadToEnd() } finally { $fs.Dispose() }
}

function Wait-NutshellDebugLog {
    <# Wait until the debug log matches -Pattern (regex). Returns $true/$false. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [string] $Pattern, [int] $TimeoutSec = 10)
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        if ((Get-NutshellDebugLogText -Session $Session) -match $Pattern) { return $true }
        Start-Sleep -Milliseconds 200
    }
    return $false
}

function Get-NutshellTermGeometry {
    <# The terminal grid from the last render.draw event (needs
       debug_level_render = "trace"): Rows, Cols, CharW, CharH, and X, Y, the
       top-left of cell (0,0) in main-window client pixels -- renderer_draw()
       is called with the left margin and the tab height, and mouse messages
       sent to the main window are in the same client coordinates. #>
    param([Parameter(Mandatory)] $Session, [int] $TimeoutSec = 8)
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        $draws = @((Get-NutshellDebugLogText -Session $Session) -split "`n" | Where-Object { $_ -match ' render\.draw ' })
        if ($draws.Count -gt 0) {
            $m = [regex]::Match($draws[$draws.Count - 1],
                '\brows=(\d+) .*\bchar_h=(\d+) char_w=(\d+) cols=(\d+) x=(-?\d+) y=(-?\d+)')
            if ($m.Success) {
                return [pscustomobject]@{
                    Rows  = [int]$m.Groups[1].Value
                    CharH = [int]$m.Groups[2].Value
                    CharW = [int]$m.Groups[3].Value
                    Cols  = [int]$m.Groups[4].Value
                    X     = [int]$m.Groups[5].Value
                    Y     = [int]$m.Groups[6].Value
                }
            }
        }
        Start-Sleep -Milliseconds 300
    }
    throw "no render.draw event with char_w/cols/x/y in the debug log (debug_level_render must be trace)"
}

function Get-NutshellCellPoint {
    <# Client pixel at the centre of cell (Row, Col) of a Get-NutshellTermGeometry
       grid. Fractional and out-of-grid rows are allowed: -Row -2.5 is two cell
       heights above the terminal area, -Row ($g.Rows + 1.5) two below it. #>
    param([Parameter(Mandatory)] $Geo, [double] $Row, [double] $Col)
    return @([int]($Geo.X + ($Col + 0.5) * $Geo.CharW), [int]($Geo.Y + ($Row + 0.5) * $Geo.CharH))
}

function Send-NutshellDrag {
    <# A drag in the terminal with sent mouse messages (no foreground; the real
       cursor is parked first), from -From to -To, client pixels of the main
       window (Get-NutshellCellPoint). -Clicks n is the click cycle as Windows
       delivers it: 2 sends down, up, WM_LBUTTONDBLCLK; 3 then up and a further
       down at once (the triple-click); 4 up and another WM_LBUTTONDBLCLK; 5 up
       and another down. Then -Steps moves with the button held to -To and the
       button-up there -- unless -Hold leaves the button down, so a case can
       wait on sel.scroll and end it with Send-NutshellDragEnd. -Shift ORs
       MK_SHIFT into the wParam of the down and the moves (a Shift+click, read
       from the message, never GetKeyState). -Button Middle sends
       WM_MBUTTONDOWN/UP with MK_MBUTTON instead (one click only). Sent, not
       posted, so each message is handled before the next goes. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [int[]] $From,
          [Parameter(Mandatory)] [int[]] $To, [ValidateRange(1, 5)] [int] $Clicks = 1,
          [int] $Steps = 4, [switch] $Hold, [switch] $Shift,
          [ValidateSet('Left', 'Middle')] [string] $Button = 'Left')
    if ($Button -eq 'Middle' -and $Clicks -gt 1) { throw "-Button Middle sends one click" }
    Set-NutshellCursorParked
    $h = $Session.Main
    $mkBase = if ($Button -eq 'Middle') { $script:MK_MBUTTON } else { $script:MK_LBUTTON }
    if ($Shift) { $mkBase = $mkBase -bor $script:MK_SHIFT }
    $mk = [IntPtr]$mkBase
    $downMsg = if ($Button -eq 'Middle') { $script:WM_MBUTTONDOWN } else { $script:WM_LBUTTONDOWN }
    $upMsg = if ($Button -eq 'Middle') { $script:WM_MBUTTONUP } else { $script:WM_LBUTTONUP }
    $p0 = ConvertTo-NutshellPointLParam -X $From[0] -Y $From[1]
    [NutshellNative]::SendMsg($h, $downMsg, $mk, $p0) | Out-Null
    for ($n = 2; $n -le $Clicks; $n++) {
        [NutshellNative]::SendMsg($h, $script:WM_LBUTTONUP, [IntPtr]::Zero, $p0) | Out-Null
        $next = if ($n % 2 -eq 0) { $script:WM_LBUTTONDBLCLK } else { $script:WM_LBUTTONDOWN }
        [NutshellNative]::SendMsg($h, $next, $mk, $p0) | Out-Null
    }
    for ($i = 1; $i -le $Steps; $i++) {
        $x = $From[0] + [int](($To[0] - $From[0]) * $i / $Steps)
        $y = $From[1] + [int](($To[1] - $From[1]) * $i / $Steps)
        [NutshellNative]::SendMsg($h, $script:WM_MOUSEMOVE, $mk,
            (ConvertTo-NutshellPointLParam -X $x -Y $y)) | Out-Null
    }
    if (-not $Hold) {
        [NutshellNative]::SendMsg($h, $upMsg, [IntPtr]::Zero,
            (ConvertTo-NutshellPointLParam -X $To[0] -Y $To[1])) | Out-Null
    }
    Start-Sleep -Milliseconds 200
}

function Send-NutshellDragEnd {
    <# Release a Send-NutshellDrag -Hold at -At (client pixels); -Button Middle
       for a middle-button drag. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [int[]] $At,
          [ValidateSet('Left', 'Middle')] [string] $Button = 'Left')
    $upMsg = if ($Button -eq 'Middle') { $script:WM_MBUTTONUP } else { $script:WM_LBUTTONUP }
    [NutshellNative]::SendMsg($Session.Main, $upMsg, [IntPtr]::Zero,
        (ConvertTo-NutshellPointLParam -X $At[0] -Y $At[1])) | Out-Null
    Start-Sleep -Milliseconds 200
}

function Send-NutshellWheel {
    <# Scroll the terminal -Lines lines (positive: back into history) with one
       sent WM_MOUSEWHEEL. window.c scrolls 3 lines per WHEEL_DELTA (120), so
       the delta is Lines * 40; |Lines| <= 800 keeps it in the signed 16 bits. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [int] $Lines)
    $delta = $Lines * 40
    $w = [IntPtr]([int64](($delta -band 0xFFFF) -shl 16))
    [NutshellNative]::SendMsg($Session.Main, $script:WM_MOUSEWHEEL, $w, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 200
}

function Set-NutshellFocus {
    <# Give keyboard focus to one of the app's windows with no click and no
       foreground: attach this thread's input to the app's UI thread (as
       Send-NutshellChord does), so SetFocus may name a window of that
       thread, then detach. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [IntPtr] $Hwnd)
    $ownerPid = [uint32]0
    $uiThread = [NutshellNative]::GetWindowThreadProcessId($Session.Main, [ref]$ownerPid)
    if ($uiThread -eq 0) { throw "could not find the UI thread of window $($Session.Main)" }
    $mine = [NutshellNative]::GetCurrentThreadId()
    if (-not [NutshellNative]::AttachThreadInput($mine, $uiThread, $true)) {
        throw "AttachThreadInput to Nutshell's UI thread ($uiThread) failed"
    }
    try {
        [NutshellSelNative]::SetFocus($Hwnd) | Out-Null
    } finally {
        [NutshellNative]::AttachThreadInput($mine, $uiThread, $false) | Out-Null
    }
    Start-Sleep -Milliseconds 200
}

# WM_COMMAND ids from src/ui/resource.h
$script:WM_COMMAND        = 0x0111
$script:WM_AI_GET_POLICY  = 0x0400 + 104   # WM_USER + 104, src/ui/ai_chat.c: cmd_policy_status_word()
$script:WM_CLOSE          = 0x0010
$script:IDM_FILE_LOG_START = 2004
$script:IDM_FILE_LOG_STOP  = 2005
$script:IDM_FILE_CONNECT   = 2002
$script:IDM_FILE_NEW_SESSION = 2001
$script:IDM_EDIT_SETTINGS    = 2013
$script:IDC_SETTINGS_NAV     = 3069
$script:IDC_LIST_SESSIONS    = 1000

# Posted-message constants (window.c's WM_CHAR/WM_KEYDOWN handlers; see
# Send-NutshellText/-Key below for which VKs are handled directly vs. rely on
# TranslateMessage to synthesize the WM_CHAR, mirroring what real typing does).
$script:WM_NULL            = 0x0000
$script:WM_CHAR            = 0x0102
$script:WM_KEYDOWN         = 0x0100
$script:WM_KEYUP           = 0x0101
$script:WM_SYSKEYDOWN      = 0x0104
$script:WM_SYSKEYUP        = 0x0105
$script:WM_LBUTTONDOWN     = 0x0201
$script:WM_LBUTTONUP       = 0x0202
$script:MK_LBUTTON         = 0x0001
$script:WM_LBUTTONDBLCLK   = 0x0203
$script:WM_MBUTTONDOWN     = 0x0207
$script:WM_MBUTTONUP       = 0x0208
$script:MK_MBUTTON         = 0x0010
$script:MK_SHIFT           = 0x0004
$script:WM_MOUSEWHEEL      = 0x020A
$script:WM_SETTEXT         = 0x000C
$script:WM_GETTEXTLENGTH   = 0x000E
$script:BM_CLICK           = 0x00F5
$script:BM_SETCHECK        = 0x00F1
$script:BM_GETCHECK        = 0x00F0
$script:BST_CHECKED        = 1
$script:CB_GETCURSEL       = 0x0147
$script:CB_SETCURSEL       = 0x014E
$script:CB_FINDSTRINGEXACT = 0x0158
$script:LB_GETCURSEL       = 0x0188
$script:LB_SETCURSEL       = 0x0186
$script:LB_GETCOUNT        = 0x018B
$script:LB_GETTEXT         = 0x0189
$script:LB_GETTEXTLEN      = 0x018A
$script:EN_CHANGE          = 0x0300
$script:CBN_SELCHANGE      = 1
$script:LBN_SELCHANGE      = 1

# Named keys for Send-NutshellKey: VK code and whether it's an "extended" key
# (sets bit 24 of the posted lParam, as a real keyboard would for the grey
# nav-cluster keys). Enter/Tab/Escape/Backspace are not handled specially in
# window.c's WM_KEYDOWN switch (see the "Let DefWindowProc generate WM_CHAR
# for unhandled keys" comment there) -- posting WM_KEYDOWN+WM_KEYUP for them
# relies on ui_run()'s TranslateMessage(&msg) (window.c, no accelerator table
# or IsDialogMessage filtering) to synthesize the matching WM_CHAR, exactly as
# real typing does. PgUp/PgDn/Home/End/arrows/Insert/F-keys ARE handled
# directly in that switch and never produce a WM_CHAR either way.
#
# Letter/other keys are here for Send-NutshellChord's sake: window.c's
# WM_KEYDOWN switch (and, for Alt+letter, its WM_SYSCHAR path) compares
# wParam against character literals like 'C'/'V'/'T'/'W'/'F', which are
# exactly the VK codes below (VK_SPACE and VK_DELETE are their own constants,
# not character literals). Add more as chords need them: W (Ctrl+Shift+W tab
# close), F (Alt+F reaches the shell), B (spare), Space (Ctrl+Space -> NUL),
# Delete (special-keys encoding).
$script:VK_MAP = @{
    Enter = 0x0D; Tab = 0x09; Escape = 0x1B; Backspace = 0x08
    PgUp = 0x21; PgDn = 0x22; Home = 0x24; End = 0x23
    Up = 0x26; Down = 0x28; Left = 0x25; Right = 0x27; Insert = 0x2D; Delete = 0x2E
    F1 = 0x70; F2 = 0x71; F3 = 0x72; F4 = 0x73; F5 = 0x74; F6 = 0x75
    F7 = 0x76; F8 = 0x77; F9 = 0x78; F10 = 0x79; F11 = 0x7A; F12 = 0x7B
    C = 0x43; T = 0x54; V = 0x56; W = 0x57; F = 0x46; B = 0x42; Space = 0x20
    Plus = 0xBB; Minus = 0xBD
    RightCtrl = 0x11   # VK_CONTROL with the extended-key bit: how Windows reports Right Ctrl
    RightShift = 0x10  # VK_SHIFT with scan code 0x36 (VK_SCAN below), extended bit clear: how Windows reports Right Shift
}
# Keys whose scan code is not what MapVirtualKey gives for the VK: MapVirtualKey
# answers the left key (0x2A) for VK_SHIFT, and the app tells Right Shift from
# Left Shift by scan code 0x36.
$script:VK_SCAN = @{ RightShift = 0x36 }
$script:VK_EXTENDED = @(0x11, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x2D, 0x2E)

# Window classes Nutshell's own dialogs use (see src/ui/*.c for each
# RegisterClass call). Session Manager and the host-key and yes/no MessageBoxes are
# real dialogs (class #32770); the OK-only notices (Close Tab, Tab Limit,
# Connection Error, Save Error and the rest) are Nutshell_Notice; Settings, the paste preview, the passphrase
# prompt, About, the keyboard shortcuts sheet and the notice dialog are hand-built popup windows
# with their own classes.
$script:DIALOG_CLASSES = @("#32770", "NutshellPassDlg", "Nutshell_Settings", "Nutshell_PastePreview", "Nutshell_About", "Nutshell_Shortcuts", "Nutshell_Notice")

function New-NutshellTestEnv {
    <#
    .SYNOPSIS
        Create a scratch directory with nutshell.exe and a generated config.
    .PARAMETER Exe       Path to the built nutshell.exe.
    .PARAMETER HostName  SSH host to connect to.
    .PARAMETER User      SSH user name.
    .PARAMETER KeyPath   Private key file (must be passphrase-free).
    .PARAMETER Settings  Hashtable of top-level settings to override (the base table
                         holds every key config_save() writes), e.g.
                         @{ paste_confirm = $false; log_format = "%Y%m%d-%H%M" }.
    .PARAMETER NoConfig  Skip writing nutshell.config entirely (LAUNCH-2/LAUNCH-3:
                         first-run and corrupt-config scenarios) -- the scratch
                         dir gets nutshell.exe and an empty logs\ folder only.
                         Caller is responsible for writing its own config (or
                         none at all) before launching. HostName/User/KeyPath
                         are still required (unused) to keep one call shape.
    .PARAMETER ExtraProfiles
                         Additional saved profiles appended after the generated
                         SSH one, each a hashtable of the same fields
                         New-NutshellTestEnv itself writes (name/host/port/
                         username/auth_type/password/key_path/ai_notes, plus
                         kind/shell/platform/top_anchor ("auto", "on" or "off";
                         the generated profile leaves it to Auto) -- see src/config/loader.c's
                         profile loader for the full field list). Missing
                         fields are left out of the JSON, so the app's own
                         config_profile_new() defaults apply (kind "ssh",
                         platform "auto", port 22, everything else empty) --
                         e.g. a local PowerShell profile only needs
                         @{ name = "ps"; kind = "local"; shell = "powershell.exe -NoLogo" }.
                         Connect to one by name with -sn/-ExtraArgs, same as the
                         generated profile. Ignored with -NoConfig. Default @()
                         leaves every existing case's config byte-for-byte
                         unaffected.
    #>
    param(
        [Parameter(Mandatory)] [string] $Exe,
        [Parameter(Mandatory)] [string] $HostName,
        [Parameter(Mandatory)] [string] $User,
        [Parameter(Mandatory)] [string] $KeyPath,
        [string] $ProfileName = "it",
        [hashtable] $Settings = @{},
        [switch] $NoConfig,
        [hashtable[]] $ExtraProfiles = @()
    )
    # Scratch lives under the git-ignored artifacts folder, not %TEMP%, so a run
    # whose cleanup was interrupted leaves something visible next to its logs.
    $root = Join-Path $PSScriptRoot ("artifacts\scratch\" + [guid]::NewGuid().ToString("N").Substring(0, 8))
    $logs = Join-Path $root "logs"
    New-Item -ItemType Directory -Force $root | Out-Null
    New-Item -ItemType Directory -Force $logs | Out-Null
    Copy-Item $Exe (Join-Path $root "nutshell.exe") -Force

    # Complete on purpose: exactly the keys config_save() writes (the known-key
    # table, config_setting_keys() in src/config/loader.c), so a launch finds
    # nothing to add and shows no "Welcome" notice (the upgrade notice lists
    # every missing key). A key added to that table needs a line here. Values
    # are config_new_default()'s, except those a case relies on (no paste
    # delay, no web search, log_dir in the scratch folder).
    $s = @{
        font = "Consolas"; ai_font = "Consolas"; font_size = 10
        scrollback_lines = 10000; paste_delay_ms = 0
        logging_enabled = $false
        debug_enabled = $false
        debug_levels = [ordered]@{ render = "info"; term = "info"; ai = "info"; ssh = "info"; shell = "info"; general = "info" }
        debug_include_content = $false; debug_screenshot = $false
        debug_recorder = $true; debug_recorder_level = "trace"
        debug_log_dir = "logs"; debug_max_file_mb = 10; debug_max_total_mb = 50
        log_format = "%Y-%m-%d_%H-%M-%S"; log_dir = $logs
        host_key_verification = "tofu"
        foreground_colour = "#E0E0E0"; background_colour = "#121212"
        colour_scheme = "Onyx Synapse"
        ai_provider = "anthropic"; ai_enabled = $false
        ai_custom_url = ""; ai_custom_model = ""
        ai_api_key = ""; ai_system_notes = ""
        ai_search_provider = "none"; ai_search_url = ""; ai_max_search_results = 7
        ai_web_fetch_enabled = $false
        ai_runcmd_mode = "automatic"; ai_thinking_mode = "auto"; ai_fullscreen_typing = $true; ai_save_reasoning = "ask"
        ssh_user_idle_timeout_mins = 0
        markdown_render_enabled = $true; ai_max_context_lines = 1000
        ai_tool_timeout_sec = 60; ai_tool_auto_rounds = 3
        ai_settings_tool_enabled = $true
        auto_connect = $false; auto_connect_session = ""
        paste_confirm = $true; clear_erases_scrollback = $true; alt_screen_wheel = "nothing"; rclick_paste = "hold_250ms"; open_session_manager_at_start = $false
        ai_policy_default = "read/none"
        voice_enabled = $false; voice_stt_use_ai = $true
        voice_stt_provider = "openai"; voice_stt_url = ""; voice_stt_model = ""
        voice_stt_live_model = ""
        voice_stt_language = ""; stt_api_key = ""
        voice_input_device = ""; voice_input_device_name = ""
        voice_mic_gain_db = 0
        voice_ptt_key = "right_shift"; voice_ptt_mode = "toggle"
        voice_mic_delay_ms = 150; voice_auto_send = $false
        voice_mode = "dictation"; voice_pause_ms = 1200; voice_conv_mute_speaking = $false
        voice_windows_voice = ""; voice_windows_voice_name = ""
        voice_speech_engine = "windows"; voice_tts_provider = "mistral"; voice_tts_url = ""; voice_tts_base = ""
        tts_api_key = ""; voice_ai_voice = ""; voice_speed = 100; voice_ai_tts_model = ""; voice_ai_style = ""
        voice_defaults_rev = 3   # internal marker, last in config_save() (not in the known-key table)
    }
    foreach ($k in $Settings.Keys) { $s[$k] = $Settings[$k] }

    if (-not $NoConfig) {
        $profile = [ordered]@{
            name = $ProfileName; host = $HostName; port = 22; username = $User
            auth_type = "key"; password = ""; key_path = $KeyPath; ai_notes = ""
        }
        $profiles = New-Object System.Collections.ArrayList
        [void]$profiles.Add($profile)
        foreach ($p in $ExtraProfiles) {
            $extra = [ordered]@{}
            foreach ($k in $p.Keys) { $extra[$k] = $p[$k] }
            [void]$profiles.Add($extra)
        }
        $cfg = [ordered]@{ settings = $s; profiles = @($profiles) }
        $json = $cfg | ConvertTo-Json -Depth 5
        [IO.File]::WriteAllText((Join-Path $root "nutshell.config"), $json, (New-Object Text.UTF8Encoding $false))
    }

    return [pscustomobject]@{ Root = $root; Logs = $logs; Exe = (Join-Path $root "nutshell.exe"); ProfileName = $ProfileName }
}

function Start-Nutshell {
    <#
    .SYNOPSIS
        Launch the app; returns a session object once the main window appears.
    .PARAMETER ExtraArgs
        When given, launched with these args verbatim instead of
        "-sn <profile>" -- e.g. @("--ui-demo=chat", "--theme", "Onyx Light")
        for the ui_gallery case, which needs no SSH profile at all.
    #>
    param([Parameter(Mandatory)] $Env, [int] $TimeoutSec = 15, [string[]] $ExtraArgs = @())
    $rawArgs = if ($ExtraArgs.Count -gt 0) { $ExtraArgs } else { @("-sn", $Env.ProfileName) }
    # Start-Process's -ArgumentList does not auto-quote array elements containing
    # spaces (Windows PowerShell 5.1), so an unquoted "Onyx Light" would arrive
    # as two argv entries and fail CLI parsing. Quote any element that needs it.
    $argList = $rawArgs | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }
    $p = Start-Process -FilePath $Env.Exe -WorkingDirectory $Env.Root -ArgumentList $argList -PassThru
    # Touch .Handle now, while the process is (almost certainly) still alive:
    # .NET's Process.ExitCode reads back empty -- not $null, not an error,
    # just "" -- if the underlying handle is first opened (lazily, by .NET)
    # only after the process has already exited; observed directly in this
    # harness (LAUNCH-1/CLOSE-1 read $session.Process.ExitCode after a fast
    # exit). Forcing the handle open here while nutshell.exe is still running
    # avoids that race for every later ExitCode read on this session.
    $null = $p.Handle
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    $main = [IntPtr]::Zero
    while ((Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds 300
        $p.Refresh()
        $w = [NutshellNative]::ListWindows([uint32]$p.Id) | Where-Object { $_ -match "`tNutshell_Window`t" } | Select-Object -First 1
        if ($w) { $main = [IntPtr][long]($w -split "`t")[0]; break }
    }
    if ($main -eq [IntPtr]::Zero) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue; throw "Nutshell main window did not appear" }
    return [pscustomobject]@{ Process = $p; Main = $main; Env = $Env; Log = $null }
}

function Stop-Nutshell {
    param([Parameter(Mandatory)] $Session)
    if ($Session.Process -and -not $Session.Process.HasExited) {
        Stop-Process -Id $Session.Process.Id -Force -ErrorAction SilentlyContinue
        # Wait for the handle on the session log to go away so the scratch dir can be removed.
        try { $Session.Process.WaitForExit(5000) | Out-Null } catch { }
    }
}

function Get-NutshellWindows {
    param([Parameter(Mandatory)] $Session)
    return [NutshellNative]::ListWindows([uint32]$Session.Process.Id)
}

function Send-NutshellCommand {
    <# Post a WM_COMMAND menu id to the main window. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [int] $Id, [int] $SettleMs = 500)
    [NutshellNative]::PostMessage($Session.Main, $script:WM_COMMAND, [IntPtr]$Id, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds $SettleMs
}

function Start-NutshellLogging {
    <# Turn on session logging and return the log file path once it exists. #>
    param([Parameter(Mandatory)] $Session, [int] $TimeoutSec = 10)
    $before = @(Get-ChildItem -Path $Session.Env.Logs -Filter *.log -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName })
    Send-NutshellCommand -Session $Session -Id $script:IDM_FILE_LOG_START
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        $now = @(Get-ChildItem -Path $Session.Env.Logs -Filter *.log -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName })
        $new = $now | Where-Object { $before -notcontains $_ }
        if ($new) { $Session.Log = ($new | Select-Object -First 1); return $Session.Log }
        Start-Sleep -Milliseconds 250
    }
    throw "No session log appeared in $($Session.Env.Logs) within ${TimeoutSec}s (is the session connected?)"
}

function New-NutshellKeyLParam {
    <# Build a plausible WM_KEYDOWN/WM_KEYUP (or WM_SYSKEYDOWN/WM_SYSKEYUP)
       lParam: real scan code (via MapVirtualKey), repeat count 1, the
       extended-key bit for the grey nav-cluster keys, and (for a key-up) the
       transition-state/prev-state bits a real key-up carries. -Context sets
       bit 29 (0x20000000), the "context code" a WM_SYSKEYDOWN/WM_SYSKEYUP
       carries when Alt is down at the time (real Windows sets it on both the
       down and the up); it is meaningless outside a SYS message and callers
       leave it $false there. Not exported -- internal to this module. #>
    param([Parameter(Mandatory)] [byte] $Vk, [bool] $Extended = $false, [bool] $KeyUp = $false, [bool] $Context = $false,
          [int] $Scan = -1)
    # -Scan: an explicit scan code (Right Shift is VK_SHIFT with 0x36); the
    # default asks MapVirtualKey, which answers the left-hand key.
    $scan = if ($Scan -ge 0) { [uint32]$Scan } else { [NutshellNative]::MapVirtualKey([uint32]$Vk, 0) }   # MAPVK_VK_TO_VSC
    $l = [uint32]1 -bor ([uint32]$scan -shl 16)
    if ($Extended) { $l = $l -bor 0x01000000 }
    if ($Context) { $l = $l -bor 0x20000000 }
    if ($KeyUp) { $l = $l -bor 0x40000000 -bor 0x80000000 }
    return [IntPtr][int64]$l
}

function Send-NutshellText {
    <# Post each character of -Text as a WM_CHAR straight to the main window's
       message queue -- no foreground, no focus, no unlocked desktop required
       (see window.c's WM_CHAR handler: it writes wParam's byte to the SSH
       channel unconditionally, regardless of what has Win32 keyboard focus).
       A newline is sent as a posted Enter (Send-NutshellKey), since window.c
       relies on TranslateMessage to turn VK_RETURN into the WM_CHAR 0x0D that
       actually reaches the shell -- see Send-NutshellKey's comment. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [string] $Text, [int] $SettleMs = 50)
    foreach ($ch in $Text.ToCharArray()) {
        if ($ch -eq "`n" -or $ch -eq "`r") {
            Send-NutshellKey -Session $Session -Key Enter -SettleMs 0
        } else {
            [NutshellNative]::PostMessage($Session.Main, $script:WM_CHAR, [IntPtr][int]$ch, [IntPtr]::Zero) | Out-Null
            Start-Sleep -Milliseconds 5
        }
    }
    Start-Sleep -Milliseconds $SettleMs
}

function Send-NutshellKey {
    <# Post a named key (see $script:VK_MAP) as WM_KEYDOWN+WM_KEYUP straight to
       the main window's message queue. Enter/Tab/Escape/Backspace are not
       handled in window.c's WM_KEYDOWN switch, so what actually reaches the
       shell is the WM_CHAR that ui_run()'s TranslateMessage(&msg) synthesizes
       from the posted key pair (there's no accelerator table or
       IsDialogMessage filtering on the main loop, so this works exactly like
       a real keypress). PgUp/PgDn/Home/End/arrows/Insert/F-keys ARE handled
       directly in that switch and act on WM_KEYDOWN alone.

       F10 is the one exception: real Windows always delivers it (and
       Shift+F10) as WM_SYSKEYDOWN/WM_SYSKEYUP, not WM_KEYDOWN/WM_KEYUP, even
       with no Alt held -- historically because F10 alone used to activate the
       menu bar -- so this posts the SYS pair for it (with the context bit,
       lParam bit 29, clear, since Alt is not down). Every other key is
       unaffected.

       -Hwnd sends the pair to another window of the app instead of the main
       one -- used for the paste preview's Escape, which its own modal loop
       (paste_dlg.c's `GetMessage(&msg, NULL, ...)` with an explicit
       `msg.wParam == VK_ESCAPE` check) picks up. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [string] $Key,
          [IntPtr] $Hwnd = ([IntPtr]::Zero), [int] $SettleMs = 150)
    if (-not $script:VK_MAP.ContainsKey($Key)) {
        throw "Unknown key name '$Key' (known: $($script:VK_MAP.Keys -join ', '))"
    }
    $target = if ($Hwnd -ne [IntPtr]::Zero) { $Hwnd } else { $Session.Main }
    $vk = [byte]$script:VK_MAP[$Key]
    $ext = $script:VK_EXTENDED -contains $vk
    $isF10 = ($Key -eq "F10")
    $msgDown = if ($isF10) { $script:WM_SYSKEYDOWN } else { $script:WM_KEYDOWN }
    $msgUp   = if ($isF10) { $script:WM_SYSKEYUP }   else { $script:WM_KEYUP }
    $down = New-NutshellKeyLParam -Vk $vk -Extended $ext -KeyUp $false
    $up   = New-NutshellKeyLParam -Vk $vk -Extended $ext -KeyUp $true
    [NutshellNative]::PostMessage($target, $msgDown, [IntPtr]$vk, $down) | Out-Null
    [NutshellNative]::PostMessage($target, $msgUp,   [IntPtr]$vk, $up)   | Out-Null
    Start-Sleep -Milliseconds $SettleMs
}

function Send-NutshellChord {
    <# Post a modifier chord -- Ctrl+C, Ctrl+V, Ctrl+Shift+C, Shift+Insert,
       Ctrl+= -- with no real input, no foreground window and no unlocked
       desktop.

       The problem: window.c's WM_KEYDOWN switch decides these with
       GetKeyState(VK_CONTROL/VK_SHIFT) rather than from anything carried in
       the message, so a bare posted WM_KEYDOWN arrives with the modifier
       "up" and takes the wrong branch (Ctrl+V, for instance, becomes a plain
       'v'). That is why this used to be real SendKeys, which needs the
       foreground -- and a foreground is exactly what an RDP-disconnected or
       locked session cannot give anyone: GetForegroundWindow() returns 0 for
       every process on that desktop.

       The fix: GetKeyState reads the keyboard-state table of the calling
       thread's input queue, and AttachThreadInput makes two threads share one
       input queue and therefore one such table. So attach this thread's input
       to Nutshell's UI thread, SetKeyboardState with the modifier's high bit
       set, post the key, and the app's GetKeyState answers "down". The same
       table is what its message loop's TranslateMessage(&msg) consults, so
       Ctrl+C without a selection -- which window.c deliberately falls through
       on -- still turns into the WM_CHAR 0x03 that reaches the shell as
       SIGINT, exactly as a real Ctrl+C does. Nothing here touches the input
       desktop, so it behaves identically locked, unlocked or disconnected.

       -Key is a $script:VK_MAP name (C, V, Insert, Plus, ...); -Ctrl/-Shift/
       -Alt pick the modifiers. Both the generic (VK_CONTROL/VK_SHIFT/VK_MENU)
       and the left-hand (VK_LCONTROL/VK_LSHIFT/VK_LMENU) entries are set, as
       a real key press does -- GetKeyState(VK_CONTROL) reports the generic
       one, but leaving the side-specific entry clear would be an inconsistent
       table.

       -Alt: real Windows delivers an Alt-held key as WM_SYSKEYDOWN/
       WM_SYSKEYUP (not WM_KEYDOWN/WM_KEYUP) with lParam bit 29 (the "context
       code") set on both the down and the up -- EXCEPT when Ctrl is also
       down, where Windows still delivers plain WM_KEYDOWN/WM_KEYUP but keeps
       bit 29 set. (The app tells Ctrl+Alt+letter from an AltGr character
       by asking the keyboard layout with ToUnicodeEx, not by this bit.)
       F10 is always posted as WM_SYSKEYDOWN/
       WM_SYSKEYUP regardless of -Ctrl/-Alt (Windows does that for every F10,
       historically because it alone used to activate the menu bar), with the
       context bit only when -Alt is actually given. This function posts only
       the key-down/up pair -- never a WM_SYSCHAR -- so the app's own
       TranslateMessage is what synthesises the WM_SYSCHAR for Alt+letter,
       exactly as it does for a real keystroke; nothing here may post one
       itself, or a real send and a harness-posted one could double up.

       The saved table is restored and the input detached in a finally block,
       so an assertion failure mid-case cannot leave a phantom Ctrl/Alt down. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [string] $Key,
          [switch] $Ctrl, [switch] $Shift, [switch] $Alt, [int] $SettleMs = 500,
          [IntPtr] $Hwnd = ([IntPtr]::Zero))
    # -Hwnd: post the key to that window of the app (the AI panel's message
    # list, say) instead of the main window. Same UI thread, so the attached
    # keyboard state below holds for it too.
    $target = if ($Hwnd -ne [IntPtr]::Zero) { $Hwnd } else { $Session.Main }
    if (-not $script:VK_MAP.ContainsKey($Key)) {
        throw "Unknown key name '$Key' (known: $($script:VK_MAP.Keys -join ', '))"
    }
    $vk  = [byte]$script:VK_MAP[$Key]
    $ext = $script:VK_EXTENDED -contains $vk
    $ownerPid = [uint32]0
    $uiThread = [NutshellNative]::GetWindowThreadProcessId($Session.Main, [ref]$ownerPid)
    if ($uiThread -eq 0) { throw "could not find the UI thread of window $($Session.Main)" }
    $mine = [NutshellNative]::GetCurrentThreadId()
    if (-not [NutshellNative]::AttachThreadInput($mine, $uiThread, $true)) {
        throw "AttachThreadInput to Nutshell's UI thread ($uiThread) failed; cannot send a modifier chord"
    }
    try {
        $saved = New-Object byte[] 256
        [NutshellNative]::GetKeyboardState($saved) | Out-Null
        $state = New-Object byte[] 256
        [Array]::Copy($saved, $state, 256)
        if ($Ctrl)  { $state[0x11] = 0x80; $state[0xA2] = 0x80 }   # VK_CONTROL, VK_LCONTROL
        if ($Shift) { $state[0x10] = 0x80; $state[0xA0] = 0x80 }   # VK_SHIFT,   VK_LSHIFT
        if ($Alt)   { $state[0x12] = 0x80; $state[0xA4] = 0x80 }   # VK_MENU,    VK_LMENU
        [NutshellNative]::SetKeyboardState($state) | Out-Null
        try {
            # F10 is always a SYS message on real Windows, Alt-without-Ctrl is
            # a SYS message too (Ctrl+Alt stays a plain KEYDOWN/KEYUP pair but
            # still carries the context bit) -- see the doc comment above.
            $forceSys = ($Key -eq "F10") -or ($Alt -and -not $Ctrl)
            $msgDown = if ($forceSys) { $script:WM_SYSKEYDOWN } else { $script:WM_KEYDOWN }
            $msgUp   = if ($forceSys) { $script:WM_SYSKEYUP }   else { $script:WM_KEYUP }
            $ctx = [bool]$Alt
            $scan = if ($script:VK_SCAN.ContainsKey($Key)) { [int]$script:VK_SCAN[$Key] } else { -1 }
            $down = New-NutshellKeyLParam -Vk $vk -Extended $ext -KeyUp $false -Context $ctx -Scan $scan
            $up   = New-NutshellKeyLParam -Vk $vk -Extended $ext -KeyUp $true  -Context $ctx -Scan $scan
            [NutshellNative]::PostMessage($target, $msgDown, [IntPtr]$vk, $down) | Out-Null
            # The modifier must still be down in the shared table when the app
            # pulls that WM_KEYDOWN/WM_SYSKEYDOWN off its queue, so wait for
            # the UI thread to come back to us before letting go: a WM_NULL
            # round trip returns only once the thread is pumping messages
            # again (it answers sent messages from inside GetMessage, so this
            # works even while the paste preview's modal loop owns the
            # thread). Sent messages jump the queue ahead of posted ones, so
            # the short sleep after it is what actually covers the dispatch of
            # the key itself; 120 ms is far more than a WndProc branch needs
            # and costs nothing.
            $res = [IntPtr]::Zero
            [NutshellNative]::SendMessageTimeout($Session.Main, $script:WM_NULL,
                [IntPtr]::Zero, [IntPtr]::Zero, 0, 2000, [ref]$res) | Out-Null
            Start-Sleep -Milliseconds 120
            [NutshellNative]::PostMessage($target, $msgUp, [IntPtr]$vk, $up) | Out-Null
        } finally {
            [NutshellNative]::SetKeyboardState($saved) | Out-Null
        }
    } finally {
        [NutshellNative]::AttachThreadInput($mine, $uiThread, $false) | Out-Null
    }
    Start-Sleep -Milliseconds $SettleMs
}

function Send-NutshellLine {
    <# Type a shell command line and press Enter -- fully posted (Send-NutshellText
       + Send-NutshellKey), so no escaping is needed for SendKeys-special
       characters and no foreground window is required. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [string] $Line, [int] $SettleMs = 300)
    Send-NutshellText -Session $Session -Text $Line -SettleMs 30
    Send-NutshellKey -Session $Session -Key Enter -SettleMs $SettleMs
}

function Get-NutshellLogText {
    param([Parameter(Mandatory)] $Session)
    if (-not $Session.Log -or -not (Test-Path $Session.Log)) { return "" }
    # Open with sharing so we can read while the app holds the file open.
    $fs = [IO.File]::Open($Session.Log, 'Open', 'Read', 'ReadWrite')
    try { $sr = New-Object IO.StreamReader($fs); return $sr.ReadToEnd() } finally { $fs.Dispose() }
}

function Wait-NutshellLog {
    <# Wait until the session log matches -Pattern (regex). Returns $true/$false. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [string] $Pattern, [int] $TimeoutSec = 10)
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        if ((Get-NutshellLogText -Session $Session) -match $Pattern) { return $true }
        Start-Sleep -Milliseconds 250
    }
    return $false
}

function Open-NutshellSecondTab {
    <# Open the Session Manager, pick the session's own profile and Connect,
       giving a second tab. By name: the app adds a "Local shell" profile of its
       own, which can be item 0. #>
    param([Parameter(Mandatory)] $Session, [int] $ConnectWaitSec = 8)
    Send-NutshellCommand -Session $Session -Id $script:IDM_FILE_CONNECT -SettleMs 1200
    $sm = (Get-NutshellWindows -Session $Session) | Where-Object { $_ -match "Session Manager" } | Select-Object -First 1
    if (-not $sm) { throw "Session Manager did not open" }
    $hsm = [IntPtr][long]($sm -split "`t")[0]
    $list = [NutshellNative]::GetDlgItem($hsm, 1000)                                  # IDC_LIST_SESSIONS
    $i = [NutshellNative]::SendMsgStr($list, 0x01A2, [IntPtr](-1), $Session.Env.ProfileName).ToInt32()   # LB_FINDSTRINGEXACT
    if ($i -lt 0) { throw "profile '$($Session.Env.ProfileName)' is not in the Session Manager list" }
    [NutshellNative]::SendMsg($list, 0x0186, [IntPtr]$i, [IntPtr]::Zero) | Out-Null     # LB_SETCURSEL
    [NutshellNative]::PostMessage($hsm, $script:WM_COMMAND, [IntPtr]((1 -shl 16) -bor 1000), $list) | Out-Null  # LBN_SELCHANGE
    Start-Sleep -Milliseconds 400
    [NutshellNative]::PostMessage($hsm, $script:WM_COMMAND, [IntPtr]1, [IntPtr]::Zero) | Out-Null   # IDOK = Connect
    Start-Sleep -Seconds $ConnectWaitSec
}

function Select-NutshellTab {
    <# Activate tab N (0-based) by posting WM_LBUTTONDOWN+WM_LBUTTONUP straight
       to the tab strip child window (class "Nutshell_Tabs", a direct child of
       the main window -- window.c's tabs_create(hwnd, ...)). tabs.c's
       WM_LBUTTONDOWN handler hit-tests the message's own lParam and never
       calls GetCursorPos, so a posted click selects the tab with no
       foreground window, no real mouse and no unlocked desktop -- unlike the
       SetCursorPos/mouse_event click this used to do, which needed the
       foreground and, when it did not have it, silently landed in whatever
       window happened to be in front (that is how
       resize_applies_to_inactive_tab failed: the switch back to tab A never
       happened and the size command was typed into tab B).

       Geometry mirrors tabs.c exactly: the first tab starts at
       PAD_BASE + BTN_SIZE_BASE + TAB_START_GAP_BASE (8 + 24 + 12) and each tab
       is TAB_MIN_W_BASE (100) wide plus a TAB_GAP_BASE (8) gap, every value
       ns_scale'd to the window's DPI. That assumes minimum-width tabs, which
       every harness tab is (the generated profile is named "it", far narrower
       than the 100-px minimum); a long profile name would widen its tab and
       shift the ones after it. The click lands mid-tab, clear of the status
       dot, the L (log) toggle and the close glyph, each of which has its own
       hit zone inside the tab rect. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [int] $Index)
    $tabs = [NutshellNative]::FindWindowEx($Session.Main, [IntPtr]::Zero, "Nutshell_Tabs", [IntPtr]::Zero)
    if ($tabs -eq [IntPtr]::Zero) { throw "tab strip (class Nutshell_Tabs) not found under the main window" }
    $dpi = [int][NutshellNative]::GetDpiForWindow($tabs)
    if ($dpi -le 0) { $dpi = 96 }
    $sx = { param($px) [int][math]::Round(($px * $dpi) / 96.0) }
    $startX = (& $sx 8) + (& $sx 24) + (& $sx 12)     # PAD + [+] button + start gap
    $tabW   = & $sx 100                                # TAB_MIN_W_BASE
    $gap    = & $sx 8                                  # TAB_GAP_BASE
    $x = $startX + $Index * ($tabW + $gap) + [int]($tabW / 2)
    $rc = [NutshellNative]::ClientSize($tabs)
    $y = [int]($rc.B / 2)
    $lp = [IntPtr][int64]((($y -band 0xFFFF) -shl 16) -bor ($x -band 0xFFFF))
    [NutshellNative]::PostMessage($tabs, $script:WM_LBUTTONDOWN, [IntPtr]$script:MK_LBUTTON, $lp) | Out-Null
    [NutshellNative]::PostMessage($tabs, $script:WM_LBUTTONUP, [IntPtr]0, $lp) | Out-Null
    Start-Sleep -Milliseconds 700
}

function Get-NutshellAiConfig {
    <#
    .SYNOPSIS
        AI settings for the AI cases, or $null when no key is available.
        Sources, in order: $env:NUTSHELL_IT_AI_KEY; tests/integration/.ai_key;
        tests/integration/.ai_config/nutshell.config (saved from a Nutshell
        instance run in that folder — the key stays encrypted with this
        machine's key material and is passed through as-is, and the provider
        and model saved there are used too). All three are git-ignored.
    #>
    if ($env:NUTSHELL_IT_AI_KEY) { return @{ Key = $env:NUTSHELL_IT_AI_KEY.Trim(); Provider = $null; Model = $null } }
    $f = Join-Path $PSScriptRoot ".ai_key"
    if (Test-Path $f) { $k = (Get-Content $f -Raw).Trim(); if ($k) { return @{ Key = $k; Provider = $null; Model = $null } } }
    $c = Join-Path $PSScriptRoot ".ai_config\nutshell.config"
    if (Test-Path $c) {
        try {
            $j = Get-Content $c -Raw | ConvertFrom-Json
            $k = [string]$j.settings.ai_api_key
            if ($k) { return @{ Key = $k; Provider = [string]$j.settings.ai_provider; Model = [string]$j.settings.ai_custom_model } }
        } catch { }
    }
    return $null
}

function Get-NutshellAiKey {
    <# Just the key from Get-NutshellAiConfig, or $null. #>
    $c = Get-NutshellAiConfig
    if ($c) { return $c.Key }
    return $null
}

function Get-NutshellAiPanel {
    <# HWND of the docked AI Assist panel (child of the main window), or Zero. #>
    param([Parameter(Mandatory)] $Session)
    return [NutshellNative]::FindWindowEx($Session.Main, [IntPtr]::Zero, "Nutshell_AIChat", [IntPtr]::Zero)
}

function Open-NutshellAiPanel {
    <# View > AI Assist, then return the docked panel HWND (throws if it did not appear). #>
    param([Parameter(Mandatory)] $Session)
    Send-NutshellCommand -Session $Session -Id 2020 -SettleMs 1500      # IDM_VIEW_AI_CHAT
    $p = Get-NutshellAiPanel -Session $Session
    if ($p -eq [IntPtr]::Zero) { throw "AI Assist panel did not open (no API key, or no session?)" }
    return $p
}

function Send-NutshellAiPrompt {
    <# Put text in the AI input box and press Send. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [string] $Text)
    $p = Get-NutshellAiPanel -Session $Session
    if ($p -eq [IntPtr]::Zero) { throw "AI Assist panel is not open" }
    $input = [NutshellNative]::GetDlgItem($p, 4002)                                   # IDC_CHAT_INPUT
    [NutshellNative]::SendMsgStr($input, 0x000C, [IntPtr]::Zero, $Text) | Out-Null   # WM_SETTEXT
    [NutshellNative]::PostMessage($p, $script:WM_COMMAND, [IntPtr]4003, [IntPtr]::Zero) | Out-Null  # IDC_CHAT_SEND
    Start-Sleep -Milliseconds 300
}

function Set-NutshellTerminalFocus {
    <# Click inside the terminal area so keystrokes go to the shell, not the AI input box. #>
    param([Parameter(Mandatory)] $Session)
    # Click low in the terminal's client area (near the prompt, left of any
    # docked AI panel), then bring the window forward so SendKeys targets it.
    $scale = [NutshellNative]::GetDpiForWindow($Session.Main) / 96.0
    $c = [NutshellNative]::ClientSize($Session.Main)
    [NutshellNative]::ClickClient($Session.Main, [int](100 * $scale), [int]($c.B - 60 * $scale))
    [NutshellNative]::SetForegroundWindow($Session.Main) | Out-Null
    Start-Sleep -Milliseconds 300
}

function Get-NutshellAiPolicy {
    <# The displayed session's policy as the AI panel holds it:
       @{ Allowed = "Read"|"Unknown"|"Write"|"Critical"; Auto = $true|$false }.
       Sends WM_AI_GET_POLICY (WM_USER + 104), answered with
       cmd_policy_status_word(): bits 0-7 the level, bit 8 Auto-approve. Sent
       messages are answered inside a modal loop too, so this works while the
       Critical confirmation box is up. #>
    param([Parameter(Mandatory)] $Session)
    $p = Get-NutshellAiPanel -Session $Session
    if ($p -eq [IntPtr]::Zero) { throw "AI Assist panel is not open" }
    $res = [IntPtr]::Zero
    $ok = [NutshellNative]::SendMessageTimeout($p, $script:WM_AI_GET_POLICY,
        [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 2000, [ref]$res)   # SMTO_ABORTIFHUNG
    if ($ok -eq [IntPtr]::Zero) { throw "the AI panel did not answer WM_AI_GET_POLICY within 2 s" }
    $word = $res.ToInt64()
    $names = @("Read", "Unknown", "Write", "Critical")
    return @{ Allowed = $names[[int]($word -band 0xFF)]; Auto = (($word -band 0x100) -ne 0) }
}

function Set-NutshellAiPolicy {
    <# Put the displayed session's policy on a named level, with Auto-approve
       on or off (docs/superpowers/specs/2026-10-18-ai-auto-approve-button-design.md).

       -Allowed  the level: Read | Unknown | Write | Critical. Commands above it
                 are blocked and show as held.
       -Auto     Auto-approve on: commands up to -Allowed run without asking.
                 Absent means off -- the call is absolute.

       Posts IDC_CHAT_POLICY_ALLOW_BASE 4030 + level, and IDC_CHAT_AUTOAPPROVE
       4015 (a toggle) only when the button's state, read first with
       Get-NutshellAiPolicy, differs from the one asked for. The button is
       turned off before the level moves and on after it, so only
       -Allowed Critical -Auto raises the confirmation box. That call returns
       with the box up: answer it with
         $dlg = Wait-NutshellDialog -Session $s -Title "Auto-approve"
         Close-NutshellDialog -Dialog $dlg -Button Yes
       Posted, so no foreground window is needed. The old -Unattended
       parameter and ids 4040-4044 were retired in the same change. #>
    param(
        [Parameter(Mandatory)] $Session,
        [Parameter(Mandatory)] [ValidateSet("Read", "Unknown", "Write", "Critical")] [string] $Allowed,
        [switch] $Auto
    )
    $p = Get-NutshellAiPanel -Session $Session
    if ($p -eq [IntPtr]::Zero) { throw "AI Assist panel is not open" }
    $stop = @{ Read = 0; Unknown = 1; Write = 2; Critical = 3 }

    $now = Get-NutshellAiPolicy -Session $Session
    if ($now.Auto -and -not $Auto) {
        [NutshellNative]::PostMessage($p, $script:WM_COMMAND, [IntPtr]4015, [IntPtr]::Zero) | Out-Null
        Start-Sleep -Milliseconds 300
    }
    [NutshellNative]::PostMessage($p, $script:WM_COMMAND,
        [IntPtr](4030 + $stop[$Allowed]), [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 300
    if ($Auto -and -not $now.Auto) {
        [NutshellNative]::PostMessage($p, $script:WM_COMMAND, [IntPtr]4015, [IntPtr]::Zero) | Out-Null
        Start-Sleep -Milliseconds 300
    }
}

function Wait-NutshellAiSendIdle {
    <# Poll the AI panel's Send button (IDC_CHAT_SEND, 4003) until its text
       is back to ">" -- busy (streaming a reply) or dispatching (running
       approved commands) both show the stop glyph instead. Used to know a
       reply has actually finished before acting on it, per docs/superpowers/
       specs/2026-09-09-pending-command-batches.md's integration case. #>
    param([Parameter(Mandatory)] $Session, [int] $TimeoutSec = 90)
    $p = Get-NutshellAiPanel -Session $Session
    if ($p -eq [IntPtr]::Zero) { throw "AI Assist panel is not open" }
    $btn = [NutshellNative]::GetDlgItem($p, 4003)                                    # IDC_CHAT_SEND
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    $sb = New-Object System.Text.StringBuilder 16
    while ((Get-Date) -lt $deadline) {
        [void]$sb.Clear()
        [NutshellNative]::GetWindowText($btn, $sb, $sb.Capacity) | Out-Null
        if ($sb.ToString() -eq ">") { return }
        Start-Sleep -Milliseconds 500
    }
    throw "Send button never returned to idle (`">`") within ${TimeoutSec}s"
}

function Wait-NutshellShell {
    <# Press Enter (posted -- no foreground needed) until a shell prompt ($ or
       #) shows up in the log. Throws on timeout. 60 s because the login shell
       on a small host can spend 20-30 s in its MOTD scripts (update checks)
       before the first prompt, which showed up as a flake at 25 s. #>
    param([Parameter(Mandatory)] $Session, [int] $TimeoutSec = 60)
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        Send-NutshellKey -Session $Session -Key Enter -SettleMs 700
        if ((Get-NutshellLogText -Session $Session) -match '[$#]\s*$') { return }
    }
    throw "no shell prompt within ${TimeoutSec}s (still connecting, or auth failed)"
}

function Get-NutshellWorkArea {
    <# The primary monitor's work area (screen minus taskbar) in physical
       pixels, as @{X;Y;Width;Height}. Cases that want "as big as this desktop
       allows" or "clearly smaller than the screen" must derive the size from
       this rather than hardcode one: the runner's logon session is not a
       fixed size (it has been seen at 1280x720 and larger), and a case that
       assumes a desktop is exactly the kind of desktop dependency
       CLAUDE.md forbids. #>
    $r = [NutshellNative]::WorkArea()
    return [pscustomobject]@{ X = $r.L; Y = $r.T; Width = ($r.R - $r.L); Height = ($r.B - $r.T) }
}

function Set-NutshellWindowSize {
    <# Move and size the main window, clamped to the primary work area, and
       return what was actually achieved.

       -Width/-Height are a *request*. They are clamped to the work area
       (Get-NutshellWorkArea) and the origin is pulled back so the whole window
       stays on-screen, because a window bigger than the desktop is not a size
       any case can reason about: Windows' default WM_GETMINMAXINFO max-track
       size caps a user-visible resize at roughly the screen, the terminal grid
       follows whatever the window ends up being, and PrintWindow happily
       captures off-screen chrome, so an over-large request silently produces a
       grid nobody asked for. The app's own minimum-size handling can also give
       back *more* than was asked for.

       Hence the return value, which cases must reason from rather than from
       what they requested:

         Requested{Width,Height}  what the caller asked for
         Width/Height             the (clamped) outer size that was requested of Windows
         X/Y                      the (adjusted) top-left it was moved to
         Client{Width,Height}     GetClientRect after the move -- the real,
                                  achieved client area the terminal grid is
                                  computed from
         Clamped                  $true if the request did not fit the work area

       Assertions about rows/columns/pixel positions belong on Client* or on a
       comparison between two achieved sizes, never on the requested numbers. #>
    param([Parameter(Mandatory)] $Session, [int] $X = 40, [int] $Y = 40, [Parameter(Mandatory)] [int] $Width, [Parameter(Mandatory)] [int] $Height, [int] $SettleMs = 600)
    $wa = Get-NutshellWorkArea
    $w = [Math]::Min($Width,  $wa.Width)
    $h = [Math]::Min($Height, $wa.Height)
    $x = $X; $y = $Y
    if ($x -lt $wa.X) { $x = $wa.X }
    if ($y -lt $wa.Y) { $y = $wa.Y }
    if (($x + $w) -gt ($wa.X + $wa.Width))  { $x = $wa.X + $wa.Width  - $w }
    if (($y + $h) -gt ($wa.Y + $wa.Height)) { $y = $wa.Y + $wa.Height - $h }
    [NutshellNative]::SetWindowPos($Session.Main, [IntPtr]::Zero, $x, $y, $w, $h, 0x0004) | Out-Null
    if ($SettleMs -gt 0) { Start-Sleep -Milliseconds $SettleMs }
    $c = [NutshellNative]::ClientSize($Session.Main)
    return [pscustomobject]@{
        RequestedWidth = $Width; RequestedHeight = $Height
        Width = $w; Height = $h; X = $x; Y = $y
        ClientWidth = ($c.R - $c.L); ClientHeight = ($c.B - $c.T)
        Clamped = (($w -ne $Width) -or ($h -ne $Height))
    }
}

function Get-NutshellTabStripRegion {
    <# The tab strip's own rectangle, expressed as the proportional region
       (@{X;Y;W;H}, each 0..1) it occupies inside a Save-NutshellScreenshot
       capture of the main window -- ready to hand to Get-NutshellRegionHash or
       Find-NutshellColorInRegion.

       Derived from the real "Nutshell_Tabs" child window (window.c's
       tabs_create()) via GetWindowRect, not from a guessed proportion of the
       window: the strip sits below a title bar and menu bar whose heights
       scale with the monitor's DPI, so a band like "10%-22% down" is only
       right at one window size *and* one DPI. On this dev box at 288 DPI the
       strip is nowhere near that band, which is why the hardcoded band stopped
       finding the status dot.

       -Pad grows the band by that fraction of the capture in every direction
       (a couple of percent absorbs the drop shadow / rounded-corner blend at
       the strip's edges). #>
    param([Parameter(Mandatory)] $Session, [double] $Pad = 0.0)
    $tabs = [NutshellNative]::FindWindowEx($Session.Main, [IntPtr]::Zero, "Nutshell_Tabs", [IntPtr]::Zero)
    if ($tabs -eq [IntPtr]::Zero) { throw "tab strip (class Nutshell_Tabs) not found under the main window" }
    $wr = New-Object NutshellNative+RECT
    $tr = New-Object NutshellNative+RECT
    [NutshellNative]::GetWindowRect($Session.Main, [ref]$wr) | Out-Null
    [NutshellNative]::GetWindowRect($tabs, [ref]$tr) | Out-Null
    $ww = $wr.R - $wr.L; $wh = $wr.B - $wr.T
    if ($ww -le 0 -or $wh -le 0) { throw "main window has no size" }
    $x = [Math]::Max(0.0, (($tr.L - $wr.L) / [double]$ww) - $Pad)
    $y = [Math]::Max(0.0, (($tr.T - $wr.T) / [double]$wh) - $Pad)
    $w = [Math]::Min(1.0 - $x, (($tr.R - $tr.L) / [double]$ww) + 2 * $Pad)
    $h = [Math]::Min(1.0 - $y, (($tr.B - $tr.T) / [double]$wh) + 2 * $Pad)
    return @{ X = $x; Y = $y; W = $w; H = $h }
}

function Save-NutshellScreenshot {
    <# PrintWindow capture of the main window (or -Hwnd) to a PNG; returns the path. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [string] $Path, [long] $Hwnd = 0)
    $h = $Session.Main
    if ($Hwnd -ne 0) { $h = [IntPtr]$Hwnd }
    $r = New-Object NutshellNative+RECT
    [NutshellNative]::GetWindowRect($h, [ref]$r) | Out-Null
    $w = $r.R - $r.L; $hh = $r.B - $r.T
    if ($w -le 0 -or $hh -le 0) { throw "window has no size" }
    $bmp = New-Object Drawing.Bitmap $w, $hh
    $g = [Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    [NutshellNative]::PrintWindow($h, $hdc, 2) | Out-Null
    $g.ReleaseHdc($hdc)
    $dir = Split-Path $Path -Parent
    if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Force $dir | Out-Null }
    $bmp.Save($Path, [Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose()
    return $Path
}

# ---- Dialog helpers -------------------------------------------------------------
# Every helper below finds a control by its real Win32 control id (from
# src/ui/resource.h or the #define block at the top of the .c file that owns
# it) and drives it with the same message a real click/selection sends, posted
# or sent directly to the control -- no foreground, no focus, no unlocked
# desktop needed. See $script:DIALOG_CLASSES above for which window class each
# of Nutshell's own dialogs uses.

function Wait-NutshellDialog {
    <# HWND of a top-level window owned by the session process whose class is
       one of Nutshell's known dialog classes (see $script:DIALOG_CLASSES) and,
       if -Title is given, whose title matches that regex. Zero if none
       appears within -TimeoutSec (never throws -- callers that need "must
       appear" semantics should Assert-True on the return value, matching the
       existing $dlg patterns in Run-Integration.ps1's AI cases). #>
    param([Parameter(Mandatory)] $Session, [string] $Title = $null, [int] $TimeoutSec = 10)
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        foreach ($w in (Get-NutshellWindows -Session $Session)) {
            $parts = $w -split "`t"
            $cls = $parts[1]; $txt = $parts[2]
            if ($script:DIALOG_CLASSES -contains $cls) {
                if (-not $Title -or $txt -match $Title) { return [IntPtr][long]$parts[0] }
            }
        }
        Start-Sleep -Milliseconds 200
    }
    return [IntPtr]::Zero
}

function Get-NutshellControl {
    <# Child HWND of -Dialog by control id: GetDlgItem first (covers a true
       dialog template and any direct-child custom window), then a recursive
       EnumChildWindows/GetDlgCtrlID fallback for a control nested inside a
       sub-page (e.g. a Settings page, which is itself a child window of the
       Settings window -- GetDlgItem only searches direct children). Zero if
       not found. #>
    param([Parameter(Mandatory)] $Dialog, [Parameter(Mandatory)] [int] $Id)
    $h = [NutshellNative]::GetDlgItem($Dialog, $Id)
    if ($h -ne [IntPtr]::Zero) { return $h }
    return [NutshellNative]::FindChildById($Dialog, $Id)
}

function Set-NutshellControlText {
    <# WM_SETTEXT, then an EN_CHANGE notification to the parent. No dialog in
       this codebase actually reads EN_CHANGE for validation (settings.c's
       IDOK handler reads every field's live text/state directly via
       GetDlgItemText/IsDlgButtonChecked/CB_GETCURSEL at Save time, and no
       other dialog wires EN_CHANGE either -- confirmed by grepping src/ui for
       EN_CHANGE), so this is a no-op in practice today; sent anyway so a
       future control that does listen for it keeps working without a harness
       change. #>
    param([Parameter(Mandatory)] $Control, [Parameter(Mandatory)] [string] $Text)
    [NutshellNative]::SendMsgStr($Control, $script:WM_SETTEXT, [IntPtr]::Zero, $Text) | Out-Null
    $parent = [NutshellNative]::GetParent($Control)
    $id = [NutshellNative]::GetDlgCtrlID($Control)
    if ($parent -ne [IntPtr]::Zero) {
        [NutshellNative]::PostMessage($parent, $script:WM_COMMAND, [IntPtr]((($script:EN_CHANGE) -shl 16) -bor ($id -band 0xFFFF)), $Control) | Out-Null
    }
    Start-Sleep -Milliseconds 100
}

function Get-NutshellControlText {
    param([Parameter(Mandatory)] $Control)
    # WM_GETTEXT, not GetWindowText: GetWindowText does not read the text of a
    # control in another process (an edit's content comes back empty).
    $sb = New-Object System.Text.StringBuilder 1024
    [NutshellNative]::SendMsgSb($Control, 0x000D, [IntPtr]$sb.Capacity, $sb) | Out-Null
    return $sb.ToString()
}

function Invoke-NutshellButton {
    <# BM_CLICK via SendMessage: the standard way to simulate a real click on
       any BUTTON-class control (works the same whether it's owner-drawn --
       every push button in this codebase is, via draw_themed_button/
       WM_DRAWITEM -- since owner-draw only changes painting, not the button
       window procedure's own message handling). Tested against Session
       Manager's Save/Connect/Cancel/New/Edit/Delete, Settings' Save/Close,
       the paste preview's Paste/Cancel and the passphrase prompt's OK/Cancel
       -- all plain BUTTON children created with IDOK/IDCANCEL/IDC_* ids, so
       BM_CLICK was sufficient everywhere; WM_COMMAND/BN_CLICKED to the parent
       was never needed as a fallback. #>
    param([Parameter(Mandatory)] $Control)
    [NutshellNative]::SendMsg($Control, $script:BM_CLICK, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 300
}

function Select-NutshellCombo {
    <# -Item is an index (int) or exact display text (string, via
       CB_FINDSTRINGEXACT). Posts CBN_SELCHANGE to the parent afterwards. #>
    param([Parameter(Mandatory)] $Control, [Parameter(Mandatory)] $Item)
    $parent = [NutshellNative]::GetParent($Control)
    $id = [NutshellNative]::GetDlgCtrlID($Control)
    if ($Item -is [int]) {
        [NutshellNative]::SendMsg($Control, $script:CB_SETCURSEL, [IntPtr]$Item, [IntPtr]::Zero) | Out-Null
    } else {
        $idx = [NutshellNative]::SendMsgStr($Control, $script:CB_FINDSTRINGEXACT, [IntPtr](-1), [string]$Item)
        if ($idx.ToInt32() -lt 0) { throw "combo item '$Item' not found" }
        [NutshellNative]::SendMsg($Control, $script:CB_SETCURSEL, $idx, [IntPtr]::Zero) | Out-Null
    }
    if ($parent -ne [IntPtr]::Zero) {
        [NutshellNative]::PostMessage($parent, $script:WM_COMMAND, [IntPtr]((($script:CBN_SELCHANGE) -shl 16) -bor ($id -band 0xFFFF)), $Control) | Out-Null
    }
    Start-Sleep -Milliseconds 200
}

function Get-NutshellComboSelection {
    <# 0-based selected index, or -1 if nothing is selected. Pair with
       Get-NutshellControlText for the selected item's display text (WM_GETTEXT
       on a combo box returns its edit portion, which for CBS_DROPDOWNLIST is
       the selected item's text). #>
    param([Parameter(Mandatory)] $Control)
    return [NutshellNative]::SendMsg($Control, $script:CB_GETCURSEL, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32()
}

function Set-NutshellCheckbox {
    param([Parameter(Mandatory)] $Control, [Parameter(Mandatory)] [bool] $Checked)
    $val = if ($Checked) { 1 } else { 0 }
    [NutshellNative]::SendMsg($Control, $script:BM_SETCHECK, [IntPtr]$val, [IntPtr]::Zero) | Out-Null
    $parent = [NutshellNative]::GetParent($Control)
    $id = [NutshellNative]::GetDlgCtrlID($Control)
    if ($parent -ne [IntPtr]::Zero) {
        [NutshellNative]::PostMessage($parent, $script:WM_COMMAND, [IntPtr](0 -bor ($id -band 0xFFFF)), $Control) | Out-Null  # BN_CLICKED (=0)
    }
    Start-Sleep -Milliseconds 150
}

function Get-NutshellCheckbox {
    param([Parameter(Mandatory)] $Control)
    return ([NutshellNative]::SendMsg($Control, $script:BM_GETCHECK, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32() -eq $script:BST_CHECKED)
}

function Select-NutshellListItem {
    param([Parameter(Mandatory)] $Control, [Parameter(Mandatory)] [int] $Index)
    [NutshellNative]::SendMsg($Control, $script:LB_SETCURSEL, [IntPtr]$Index, [IntPtr]::Zero) | Out-Null
    $parent = [NutshellNative]::GetParent($Control)
    $id = [NutshellNative]::GetDlgCtrlID($Control)
    if ($parent -ne [IntPtr]::Zero) {
        [NutshellNative]::PostMessage($parent, $script:WM_COMMAND, [IntPtr]((($script:LBN_SELCHANGE) -shl 16) -bor ($id -band 0xFFFF)), $Control) | Out-Null
    }
    Start-Sleep -Milliseconds 200
}

function Get-NutshellListItems {
    param([Parameter(Mandatory)] $Control)
    $count = [NutshellNative]::SendMsg($Control, $script:LB_GETCOUNT, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32()
    $items = New-Object System.Collections.ArrayList
    for ($i = 0; $i -lt $count; $i++) {
        $len = [NutshellNative]::SendMsg($Control, $script:LB_GETTEXTLEN, [IntPtr]$i, [IntPtr]::Zero).ToInt32()
        $sb = New-Object System.Text.StringBuilder ($len + 1)
        [NutshellNative]::SendMsgSb($Control, $script:LB_GETTEXT, [IntPtr]$i, $sb) | Out-Null
        [void]$items.Add($sb.ToString())
    }
    return $items
}

function Close-NutshellDialog {
    <# Click OK/Cancel/Yes/No. IDOK=1/IDCANCEL=2 are the real control ids on
       every Nutshell dialog's own OK/Cancel-equivalent button (Session
       Manager's Connect is IDOK, Cancel is IDCANCEL; Settings' Save is IDOK
       and leaves it open, Close is IDCANCEL; the paste preview's Paste is IDOK, Cancel is
       IDCANCEL; the passphrase prompt's OK/Cancel are IDOK/IDCANCEL).
       IDYES=6/IDNO=7 are the standard ids MessageBox(MB_YESNO) assigns its
       buttons (the host-key TOFU/mismatch dialogs), so no title/caption
       lookup is needed there either. Falls back to a Button child matched by
       its caption text (documented in the brief as "FindWindowEx with class
       Button and caption") only if the standard id isn't present -- not
       exercised by any dialog observed in this codebase, since all of them
       use the standard ids above. #>
    param([Parameter(Mandatory)] $Dialog, [ValidateSet("OK", "Cancel", "Yes", "No")] [string] $Button = "OK")
    $idMap = @{ OK = 1; Cancel = 2; Yes = 6; No = 7 }
    $ctrl = Get-NutshellControl -Dialog $Dialog -Id $idMap[$Button]
    if ($ctrl -eq [IntPtr]::Zero) {
        $match = [NutshellNative]::ListChildren($Dialog) | Where-Object {
            $p = $_ -split "`t"; $p[2] -eq "Button" -and $p[3] -eq $Button
        } | Select-Object -First 1
        if (-not $match) { throw "no '$Button' control found on dialog $Dialog" }
        $ctrl = [IntPtr][long]($match -split "`t")[0]
    }
    Invoke-NutshellButton -Control $ctrl
}

function Open-NutshellSessionManager {
    <# File > New Session (IDM_FILE_NEW_SESSION), then wait for the Session
       Manager dialog (class #32770, caption "Session Manager" -- see
       IDD_SESSION_MANAGER in resource.rc). Throws if it doesn't appear. #>
    param([Parameter(Mandatory)] $Session, [int] $TimeoutSec = 5)
    Send-NutshellCommand -Session $Session -Id $script:IDM_FILE_NEW_SESSION -SettleMs 800
    $dlg = Wait-NutshellDialog -Session $Session -Title "Session Manager" -TimeoutSec $TimeoutSec
    if ($dlg -eq [IntPtr]::Zero) { throw "Session Manager did not open" }
    return $dlg
}

function Select-NutshellSettingsPage {
    <# Select a page in the Settings nav listbox (IDC_SETTINGS_NAV) by its
       exact display name -- one of the eleven selectable entries in
       src/core/settings_layout.c's NAV_TABLE: Appearance, Terminal, Logging,
       SSH, Startup, Provider, Behaviour, Voice, "Web access", Debugging, About
       (the other four NAV_TABLE rows are non-selectable group headers: General,
       Connection, AI assistant, Help). #>
    param([Parameter(Mandatory)] $Dialog, [Parameter(Mandatory)] [string] $Page)
    $nav = Get-NutshellControl -Dialog $Dialog -Id $script:IDC_SETTINGS_NAV
    if ($nav -eq [IntPtr]::Zero) { throw "settings nav list control not found" }
    $count = [NutshellNative]::SendMsg($nav, $script:LB_GETCOUNT, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32()
    $found = -1
    for ($i = 0; $i -lt $count; $i++) {
        $len = [NutshellNative]::SendMsg($nav, $script:LB_GETTEXTLEN, [IntPtr]$i, [IntPtr]::Zero).ToInt32()
        $sb = New-Object System.Text.StringBuilder ($len + 1)
        [NutshellNative]::SendMsgSb($nav, $script:LB_GETTEXT, [IntPtr]$i, $sb) | Out-Null
        if ($sb.ToString() -eq $Page) { $found = $i; break }
    }
    if ($found -lt 0) { throw "settings page '$Page' not found in nav list" }
    Select-NutshellListItem -Control $nav -Index $found
}

function Open-NutshellSettings {
    <# Edit > Settings (IDM_EDIT_SETTINGS), then wait for the Settings window
       (class Nutshell_Settings, caption "Settings"). -Page, if given, selects
       that nav entry (see Select-NutshellSettingsPage) before returning. #>
    param([Parameter(Mandatory)] $Session, [string] $Page = $null, [int] $TimeoutSec = 5)
    Send-NutshellCommand -Session $Session -Id $script:IDM_EDIT_SETTINGS -SettleMs 800
    $dlg = Wait-NutshellDialog -Session $Session -Title "Settings" -TimeoutSec $TimeoutSec
    if ($dlg -eq [IntPtr]::Zero) { throw "Settings did not open" }
    if ($Page) { Select-NutshellSettingsPage -Dialog $dlg -Page $Page }
    return $dlg
}

function Get-NutshellTabCount {
    <# Not reliably implementable: tabs.c's tab strip is a single owner-drawn
       Nutshell_Tabs window (WM_PAINT-only, no child HWND per tab, no
       WM_GETOBJECT/UI-Automation provider, no exposed count message) --
       there is no message-based or UIA way to ask it how many tabs exist
       without clicking around and comparing captures. Documented product gap;
       throws rather than returning a guessed/pixel-scraped number. #>
    param([Parameter(Mandatory)] $Session)
    throw "Get-NutshellTabCount: tabs.c exposes no message-based or UIA tab count (single owner-drawn HWND, no per-tab child windows) -- not implementable without clicking/pixel-scraping; see NutshellIT.psm1 for detail"
}

function Close-NutshellTab {
    <# Make tab -Index active (Select-NutshellTab, a posted WM_LBUTTONDOWN to
       the tab strip), then send Ctrl+Shift+W to close the now-active tab --
       window.c's WM_KEYDOWN now special-cases Ctrl+Shift+W (on_tab_close on
       the active tab, decided from GetKeyState with a swallow flag so no
       WM_CHAR follows) independent of actual keyboard focus. Plain Ctrl+W
       (WM_CHAR 0x17) no longer closes a tab -- it now reaches the shell
       (readline kill-word, vim's window prefix), so this goes through
       Send-NutshellChord instead of a bare posted WM_CHAR. That helper
       already needs no foreground and works desktop-locked. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [int] $Index)
    Select-NutshellTab -Session $Session -Index $Index
    Send-NutshellChord -Session $Session -Key W -Ctrl -Shift -SettleMs 400
}

function Get-NutshellWindowText {
    param([Parameter(Mandatory)] $Hwnd)
    $sb = New-Object System.Text.StringBuilder 1024
    [NutshellNative]::GetWindowText([IntPtr]$Hwnd, $sb, $sb.Capacity) | Out-Null
    return $sb.ToString()
}

function Get-NutshellChildWindows {
    <# All descendant windows of -Hwnd (any depth) as "hwnd`tctrlId`tclass`ttext"
       strings, for debugging a case interactively. #>
    param([Parameter(Mandatory)] $Hwnd)
    return [NutshellNative]::ListChildren([IntPtr]$Hwnd)
}

# ---- Screen oracle ----------------------------------------------------------------

function Get-NutshellPixel {
    param([Parameter(Mandatory)] [string] $Path, [Parameter(Mandatory)] [int] $X, [Parameter(Mandatory)] [int] $Y)
    $bmp = New-Object System.Drawing.Bitmap $Path
    try {
        $c = $bmp.GetPixel($X, $Y)
        return [pscustomobject]@{ R = [int]$c.R; G = [int]$c.G; B = [int]$c.B }
    } finally { $bmp.Dispose() }
}

function Test-NutshellPixelNear {
    <# True if the pixel at (X, Y) in the PNG at -Path is within -Tolerance
       (per channel) of -Rgb (an @(r, g, b) array). #>
    param([Parameter(Mandatory)] [string] $Path, [Parameter(Mandatory)] [int] $X, [Parameter(Mandatory)] [int] $Y,
          [Parameter(Mandatory)] [int[]] $Rgb, [int] $Tolerance = 12)
    $p = Get-NutshellPixel -Path $Path -X $X -Y $Y
    $dr = [Math]::Abs($p.R - $Rgb[0]); $dg = [Math]::Abs($p.G - $Rgb[1]); $db = [Math]::Abs($p.B - $Rgb[2])
    return ($dr -le $Tolerance -and $dg -le $Tolerance -and $db -le $Tolerance)
}

function Get-NutshellRegionHash {
    <# MD5 of a proportional region of a saved capture -- the general form of
       cases-terminal.ps1's Get-TerminalAreaHash (which stays there, being
       terminal-specific and used by that file only).
       -Region is @{ X = 0.0; Y = 0.15; W = 0.6; H = 0.8 } (each 0..1, fraction
       of the bitmap's width/height) -- e.g. WINDOW-1 (minimise/restore) hashes
       the same terminal-content band across two captures to prove the repaint
       after restore reproduces the same pixels, and TABS-1 hashes just the
       tab-strip band (top ~40px) to show the strip changed after a tab opened
       or closed without needing Get-NutshellTabCount (not implementable --
       see its doc comment). #>
    param([Parameter(Mandatory)] [string] $Path, [Parameter(Mandatory)] [hashtable] $Region)
    $bmp = New-Object System.Drawing.Bitmap $Path
    try {
        $x = [int]($bmp.Width * $Region.X); $y = [int]($bmp.Height * $Region.Y)
        $w = [int]($bmp.Width * $Region.W); $h = [int]($bmp.Height * $Region.H)
        if ($x -lt 0) { $x = 0 }; if ($y -lt 0) { $y = 0 }
        if ($x + $w -gt $bmp.Width)  { $w = $bmp.Width  - $x }
        if ($y + $h -gt $bmp.Height) { $h = $bmp.Height - $y }
        $rect = New-Object System.Drawing.Rectangle -ArgumentList @($x, $y, $w, $h)
        $crop = $bmp.Clone($rect, $bmp.PixelFormat)
        try {
            $ms = New-Object System.IO.MemoryStream
            $crop.Save($ms, [System.Drawing.Imaging.ImageFormat]::Bmp)
            $md5 = [System.Security.Cryptography.MD5]::Create()
            return [BitConverter]::ToString($md5.ComputeHash($ms.ToArray()))
        } finally { $crop.Dispose() }
    } finally { $bmp.Dispose() }
}

# Flat 0xRRGGBB fields of ThemeTokens (src/core/ui_theme.h) that
# Get-NutshellThemeColor can read out of src/core/ui_theme.c's per-theme C
# initialisers. The "chat block" array (user_bubble, cmd_bg, indicator_*, ...)
# is not a named field -- it's a positional array literal -- so it is not
# supported here; add a token here (and confirm its field name in ui_theme.c)
# before relying on it.
$script:THEME_TOKENS = @("bg_primary", "bg_secondary", "accent", "text_main", "text_dim",
                          "border", "terminal_fg", "terminal_bg", "success", "warning", "danger", "info", "link")

function Get-NutshellThemeColor {
    <# Parse src/core/ui_theme.c's C initialisers for theme -Name (e.g. "Onyx
       Light") and return -Token (see $script:THEME_TOKENS) as an
       @{R;G;B} pscustomobject. Regex-based on the ".field = 0xRRGGBB,"
       literal syntax those structs are written in -- if ui_theme.c's style
       changes (e.g. to a helper macro) this needs updating alongside it. #>
    param([Parameter(Mandatory)] [string] $Name, [Parameter(Mandatory)] [string] $Token)
    if ($script:THEME_TOKENS -notcontains $Token) {
        throw "unsupported theme token '$Token' (supported: $($script:THEME_TOKENS -join ', '))"
    }
    $path = Join-Path $PSScriptRoot "..\..\src\core\ui_theme.c"
    if (-not (Test-Path $path)) { throw "ui_theme.c not found at $path" }
    $text = Get-Content $path -Raw
    $blocks = [regex]::Matches($text, '\.name\s*=\s*"([^"]+)"(.*?)(?=\.name\s*=\s*"|\z)',
        [System.Text.RegularExpressions.RegexOptions]::Singleline)
    foreach ($m in $blocks) {
        if ($m.Groups[1].Value -ne $Name) { continue }
        $tm = [regex]::Match($m.Groups[2].Value, '\.' + [regex]::Escape($Token) + '\s*=\s*0x([0-9A-Fa-f]{6})')
        if (-not $tm.Success) { throw "token '$Token' not found in theme '$Name' in ui_theme.c" }
        $hex = $tm.Groups[1].Value
        return [pscustomobject]@{
            R = [Convert]::ToInt32($hex.Substring(0, 2), 16)
            G = [Convert]::ToInt32($hex.Substring(2, 2), 16)
            B = [Convert]::ToInt32($hex.Substring(4, 2), 16)
        }
    }
    throw "theme '$Name' not found in ui_theme.c"
}

function Get-NutshellExeVersion {
    <# nutshell.exe -v (cli_args.c) calls AttachConsole(ATTACH_PARENT_PROCESS)
       then freopen("CONOUT$", "w", stdout) (src/main.c's cli_output) -- it
       writes straight to the console device, bypassing any redirected stdout
       handle, so a normal `> file`/-RedirectStandardOutput capture reads back
       empty. [NutshellNative]::ReadConsoleTail (above) can recover that text
       by opening "CONOUT$" itself and reading the screen buffer back -- this
       was verified working standalone (run un-redirected with -NoNewWindow so
       the child shares this process's console, then ReadConsoleTail after it
       exits) -- BUT Start-Process -NoNewWindow hung indefinitely (10+ minutes,
       never returned control even past a WaitForExit(5000) timeout guard) when
       invoked from inside this harness's actual nested automation shell
       (itself launched by a PowerShell tool with no ordinary interactive
       console), which matches a known class of Start-Process -NoNewWindow /
       headless-console hang. Since that would block the whole suite -- the
       opposite of what a desktop-lock-safe harness is for -- -Exe validation
       does NOT spawn the exe at all: it reads the FileVersion straight out of
       the binary's embedded VERSIONINFO resource (nutshell.rc's
       FILEVERSION/PRODUCTVERSION, populated from resource.h's
       APP_VERSION_BINARY), which is exactly the same number and always safe
       (no process, no console, cannot hang). #>
    param([Parameter(Mandatory)] [string] $Exe)
    if (-not (Test-Path $Exe)) { return $null }
    try {
        $info = [System.Diagnostics.FileVersionInfo]::GetVersionInfo((Resolve-Path $Exe).Path)
        if ($info.FileVersion) { return $info.FileVersion.Trim() }
    } catch { }
    return $null
}

Export-ModuleMember -Function New-NutshellTestEnv, Start-Nutshell, Stop-Nutshell, Get-NutshellWindows, `
    Send-NutshellCommand, Start-NutshellLogging, Send-NutshellChord, Send-NutshellText, Send-NutshellKey, Send-NutshellLine, `
    Get-NutshellLogText, Wait-NutshellLog, Wait-NutshellShell, Set-NutshellWindowSize, Get-NutshellWorkArea, `
    Get-NutshellTabStripRegion, Save-NutshellScreenshot, `
    Open-NutshellSecondTab, Select-NutshellTab, `
    Get-NutshellAiConfig, Get-NutshellAiKey, Get-NutshellAiPanel, Open-NutshellAiPanel, Send-NutshellAiPrompt, Get-NutshellAiPolicy, Set-NutshellAiPolicy, Set-NutshellTerminalFocus, `
    Wait-NutshellAiSendIdle, `
    Wait-NutshellDialog, Get-NutshellControl, Set-NutshellControlText, Get-NutshellControlText, Invoke-NutshellButton, `
    Select-NutshellCombo, Get-NutshellComboSelection, Set-NutshellCheckbox, Get-NutshellCheckbox, `
    Select-NutshellListItem, Get-NutshellListItems, Close-NutshellDialog, `
    Open-NutshellSessionManager, Open-NutshellSettings, Select-NutshellSettingsPage, `
    Get-NutshellTabCount, Close-NutshellTab, Get-NutshellWindowText, Get-NutshellChildWindows, `
    Get-NutshellPixel, Test-NutshellPixelNear, Get-NutshellThemeColor, Get-NutshellExeVersion, `
    Get-NutshellRegionHash, Get-NutshellWindowDpi, Get-NutshellChatList, Get-NutshellChatWordRect, Send-NutshellChatDrag, `
    Set-NutshellFocus, Send-NutshellDrag, Send-NutshellDragEnd, Send-NutshellWheel, `
    Get-NutshellTermGeometry, Get-NutshellCellPoint, Get-NutshellDebugLogText, Wait-NutshellDebugLog
