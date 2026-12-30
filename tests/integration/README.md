# Integration tests

End-to-end tests that drive the real `build\win\nutshell.exe` against a live SSH
host. They complement the unit tests in `tests/*.c`, which never touch Win32 or a
network. Everything here is Windows-only.

No case needs a desktop session: typing and driving dialogs go through
`PostMessage`/`SendMessage` straight to the app's own window queue, not simulated
input, so the suite works with the desktop locked, the RDP session disconnected,
or another app in the foreground (a self-hosted CI runner's normal state). Even
the modifier chords the app reads via `GetKeyState` (Ctrl+C/V, Ctrl+Shift+C/V,
Ctrl+Shift+W/T, Shift+Insert, Ctrl+= zoom, Alt+letter) are posted — `Send-NutshellChord`
borrows the app's own keyboard state with `AttachThreadInput` instead of synthesising
real input. See "Posted input" below.

## How it works

`NutshellIT.psm1` creates a scratch directory with a copy of the exe and a generated
`nutshell.config` containing one key-auth profile. Each case launches
`nutshell.exe -sn it`, turns on session logging through the File menu command, and
asserts on the ANSI-stripped session log. No OCR and no screen scraping: the log is
the oracle. Screenshots are still saved to `artifacts\` as evidence for anything
that is only visible on screen (scrolling, dialogs, theme colours).

### Layout

`Run-Integration.ps1` is the driver only: params, `Invoke-Case`/`Invoke-AiCase`,
`Assert-True`, `Invoke-KnownBugBlock`, the capture helpers more than one case
file needs (`Test-NutshellCaptureNonBlank`, `ConvertTo-NutshellFileToken` — both
defined in the driver), the results table and the exit code. A helper only one
case file uses lives in that file (e.g. `Get-TerminalAreaHash` in
`cases\10-terminal.ps1`). Case bodies live in `tests\integration\cases\*.ps1`, dot-sourced by the
driver in name order (so they share its scope — `Invoke-Case`, `$Artifacts`,
`$results`, etc. are all visible with nothing passed explicitly):

| File | Cases |
|---|---|
| `cases\10-terminal.ps1` | connect, Ctrl+C, log filename, paste x4 (Enter and Tab in Confirm Paste), PTY resize, Page Up, holds position, inactive-tab resize, terminal selection x13, `ssh_anchor_follows_profile` and `ssh_anchor_follows_profile_on` (Auto logs `ssh.anchor anchor=bottom` against the Linux host; a copy of the profile with `top_anchor = "on"` logs `anchor=top` and `term.resize anchor=top`) |
| `cases\20-ai.ps1` | the five key-gated `ai_*` cases + `ai_panel_opens_without_key` + `ai_auto_approve_critical_asks_first` (both run with `ai_enabled` true) + `launch_ai_off_no_ai_items` |
| `cases\30-ui-demo.ps1` | `ui_gallery`, `approval_card_run_selected_settles`, `helpers_theme_pixel_matches_token`, `helpers_ansi_contrast_floor`, `helpers_theme_switch_repaints` |
| `cases\40-helpers.ps1` | the other `helpers_*` cases |
| `cases\50-window.ps1` | launch/window/shutdown/menu (`LAUNCH-*`, `RESIZE-1`, `WINDOW-*`, `CLOSE-1`, `MENU-1`) and the keyboard shortcuts sheet (`HELP-1`: the three `help_shortcuts_sheet_*` cases below) and the notice dialog gallery |
| `cases\50-window.ps1` | `help_shortcuts_sheet_opens_and_closes`: Help > Keyboard Shortcuts opens the modal sheet (captured by its own handle, main window disabled under it), a second open is ignored, Esc closes it and re-enables the main window |
| `cases\50-window.ps1` | `help_shortcuts_sheet_fits_the_screen`: the sheet lies inside the work area at the current DPI; at 96 DPI on a 1920x1040 or larger work area it must be one page, with no scrollbar |
| `cases\50-window.ps1` | `help_shortcuts_sheet_gallery`: `--ui-demo=shortcuts` on all four themes, the sheet captured by handle into `artifacts\gallery\<Theme>-shortcuts.png` |
| `cases\50-window.ps1` | `notice_dialog_gallery`: `--ui-demo=notice-info` and `--ui-demo=notice-warning` on all four themes, the notice dialog captured by handle into `artifacts\gallery\<Theme>-notice-info.png` and `-notice-warning.png` |
| `cases\50-window.ps1` | `settings_voice_gallery`, `settings_voice_speed_slider` and `voice_off_right_shift_reaches_input` (voice input; see the case list below) |
| `cases\50-window.ps1` | `settings_help_tool_count`: after Edit > Settings, every button, edit, combo, list and slider on the Settings pages has a tool in the dialog's hidden `tooltips_class32` windows (read with `TTM_ENUMTOOLSW`), and there is one such window for the pages and one of 1 tool per API key eye; a second Edit > Settings leaves one Settings window, the same one |
| `cases\60-tabs-logging.ps1` | tabs (`TABS-*`) and logging (`LOG-*`) |
| `cases\70-cli.ps1` | CLI flags (`CLI-1`'s several small cases), `self_report_ai_off_clean` and `self_report_voice_off_clean` |
| `cases\80-local-shell.ps1` | `local_shell` (`--local`: echo, exit, silent reconnect, and the old screen kept: `RECONNECT_MARKER` once after the reconnect), `local_resize_keeps_history` (a local `cmd` tab: 120 numbered lines and `KEEP_MARKER`, five quick shrinks and five grows log `term.resize anchor=top why=size` once per `resize.send`, no more than one per 100 ms of the burst and one after it, and Select All + Copy holds every line once) and `local_shell_powershell` (a saved local profile running `powershell.exe -NoLogo`: prompt, two-line paste, Ctrl+C on `Start-Sleep`, exit); `local_shell_ctrl_c_inherited` (Ctrl+C in a Nutshell started by a program that ignores it); `local_reconnect_after_full_screen_program` (the shell ends on the alternate screen with a scroll region set; after the reconnect the scrollback holds every line from before and after) |
| `cases\81-local-admin.ps1` | `local_shell_admin`, `local_shell_admin_refused` and `local_shell_admin_ctrl_c_inherited`: the administrator local shell on the harness-only exe, whose `NUTSHELL_ADMIN_SEAM` stands in for Windows's permission prompt; skipped without that exe |
| `cases\85-telnet.ps1` | telnet against a scripted loopback responder (`Start-TelnetResponder`/`Stop-TelnetResponder`, a `TcpListener` in its own runspace; no real device): `telnet_autologin_never_logs_password`, `telnet_port_refused_reports_in_tab`, `telnet_port_check_is_passive_and_echoes_locally`, `telnet_password_box_asks_and_sends`, `telnet_reconnect_after_full_screen_program` (the responder's `Drop` step hangs up mid-"vim"; the program's screen stays up, and after the reconnect the tab scrolls and sends ordinary cursor keys), plus `ssh_password_box_cancel_reports_in_tab` (needs the SSH host). Status lines are written to the terminal only, so they are read back with Edit > Select All and the clipboard, not from the session log |
| `cases\86-close-in-flight.ps1` | closing the app or a tab while something is running (the `close_*` cases below); uses the responder of `85-telnet.ps1`, no SSH host, no AI key and no clipboard |
| `cases\90-keys.ps1` | special keys: F-keys, Alt+letter, Shift+Tab/Ctrl+arrows, Ctrl+Space, PgUp/PgDn by screen, the Send Key menu (including "Send Next Key with Alt"), Backspace over SSH, Ctrl+W/T vs. Ctrl+Shift+W/T |
| `cases\91-mouse.ps1` | mouse reporting: SGR and default-encoding click reports, Shift+click kept for Nutshell, the wheel in `less` on the alternate screen |
| `cases\95-ai-select.ps1` | character selection in the AI panel under `--ui-demo=chat`: exact copy, across items, auto-scroll, Edit > Copy and focus |
| `cases\97-voice.ps1` | `voice_live_dictation_fixture` and `voice_conversation_card_fixture`: voice fed from a synthesised WAV through the harness-only exe `build\win\nutshell-it.exe` (written, unrun; tier `ai`) |

Add a batch of cases by adding a new `cases\NN-name.ps1` file (any file matching
`cases\*.ps1` is picked up automatically) rather than growing one giant script.

### Posted input

- **Plain keys and text:** `Send-NutshellText`, `Send-NutshellKey` (named keys:
  Enter, Tab, Escape, Backspace, PgUp, PgDn, Home, End, Up, Down, Left, Right,
  Insert, Delete, F1–F12, plus the letters the chords need), `Send-NutshellLine`,
  `Wait-NutshellShell`, `Send-NutshellCommand`, and every dialog helper below.
  These post `WM_CHAR`/`WM_KEYDOWN`+`WM_KEYUP`/`WM_COMMAND`/`BM_CLICK`/etc.
  straight to the target window's message queue, exactly mirroring what
  `src/ui/window.c`'s `WM_CHAR`/`WM_KEYDOWN` handlers (and each dialog's own
  `WM_COMMAND` handler) already do for real input. `Send-NutshellKey -Hwnd`
  aims the pair at another window of the app — used for the paste preview's
  Escape, which `paste_dlg.c`'s own modal loop watches for. F10 is the one
  exception: `Send-NutshellKey` posts it as `WM_SYSKEYDOWN`/`WM_SYSKEYUP`
  rather than `WM_KEYDOWN`/`WM_KEYUP`, because that is how real Windows
  delivers F10 even with no Alt held (historically because F10 alone used to
  activate the menu bar) — `src/ui/window.c` and the special-keys design spec
  both rely on that.
- **Modifier chords:** `Send-NutshellChord -Key <name> [-Ctrl] [-Shift] [-Alt]`.
  `window_keys.c` decides Ctrl+C/V, Ctrl+Shift+C/V, Ctrl+Shift+W/T, Shift+Insert and
  Ctrl+=/Ctrl+- with `GetKeyState(VK_CONTROL/VK_SHIFT)` rather than from the
  message, so a bare posted `WM_KEYDOWN` takes the wrong branch. `GetKeyState`
  reads the keyboard-state table of the calling thread's input queue, and
  `AttachThreadInput` makes two threads share one input queue — so the helper
  attaches to Nutshell's UI thread, `SetKeyboardState`s the modifier down,
  posts the key, waits for a `WM_NULL` round trip, then restores and detaches.
  The app's message loop reads the same table in `TranslateMessage`, so Ctrl+C
  with no selection — which `window_keys.c` deliberately falls through on — still
  produces the `WM_CHAR` `0x03` that reaches the shell as SIGINT. No real
  input, no input desktop, nothing to lock.
  `-Alt` posts `WM_SYSKEYDOWN`/`WM_SYSKEYUP` (or, with `-Ctrl` also given,
  plain `WM_KEYDOWN`/`WM_KEYUP` — that is how real Windows delivers Ctrl+Alt)
  with lParam bit 29 (the "context code") set on both the down and the up,
  exactly as a real Alt-held key arrives; it never posts a `WM_SYSCHAR`
  itself, so it is the app's own `TranslateMessage` that synthesises the
  Alt+letter escape sequence, same as for real input. F10 always goes out as
  `WM_SYSKEYDOWN`/`WM_SYSKEYUP` through this helper too, `-Ctrl`/`-Alt` or not.
  `-Hwnd <window>` posts the key to that window of the app instead of the main
  one — the AI panel's message list (`Get-NutshellChatList`) for Ctrl+C on a
  selection there. The target matters: a Ctrl+C posted to the main window
  reaches the terminal and, with no terminal selection, becomes the `WM_CHAR`
  `0x03` (SIGINT), whereas the same chord posted to the list copies the panel's
  selection. All windows of the app share one UI thread, so the attached
  keyboard state holds for any of them.

That is the whole of it: `Send-NutshellKeys` (real `SendKeys`, and the
`SetForegroundWindow`/`keybd_event` dance it needed) is gone, and no case is
foreground-dependent. It had to go rather than be tolerated — the dev box's
logon session is normally RDP-disconnected, and on such a desktop
`GetForegroundWindow()` returns 0 for *every* process, so no amount of retrying
can make a window come forward. `Set-NutshellTerminalFocus` still calls
`SetForegroundWindow` as a best effort after its click, but does not depend on
it succeeding.

## Prerequisites

- `build\win\nutshell.exe` built from the tree under test (`mingw32-make clean && mingw32-make release`).
- A host reachable by SSH with a **passphrase-free** key authorised for the user.
  The dev box uses the Raspberry Pi `tompi` with `~/.ssh/thomas`.
- No desktop requirement: every case runs with the workstation locked, the RDP
  session disconnected and other apps in the foreground.

## Running

```powershell
.\tests\integration\Run-Integration.ps1 -HostName tompi -User thomas -KeyPath $HOME\.ssh\thomas
```

Start it from a PowerShell window. `cli_version_prints`, `cli_list_profiles`, `cli_help`
and `cli_unknown_flag_errors` read the console's screen and fail without a normal one,
such as in a tool that captures output. Cases that read text through the
clipboard replace what is on it and do not put it back.

Run one window at a time where you can. Several at once is quicker (v1.3.54's 100
gate cases took about 5 minutes in four), but the harness's click on a notice's OK
button (`BM_CLICK`) does nothing while another window is in front, so
`launch_without_config_writes_defaults` and `launch_upgrade_adds_fields` can fail.
Run `50-window` with no other window running, and leave the PC alone meanwhile.
(Measured on 2026-12-28: 20 clicks of 20 worked with the notice in front, 0 of 9 with
another Nutshell in front.) The cases that use the clipboard
(`10-terminal`, `80-local-shell`, `85-telnet`, `91-mouse`, `95-ai-select`) stay in one
window, and each window needs its own copy of this folder, for `artifacts\`.
`81-local-admin` uses helpers from `80-local-shell`, and `91-mouse` from `90-keys`.

A loopback MSYS2 `sshd` needs two settings, or cases fail that have nothing wrong:
`SetEnv "MSYS2_PS1=\u@\h:\w\$ "`, because the selection cases expect a prompt of one
line and MSYS2's own has three, and `PasswordAuthentication yes` for
`ssh_password_box_cancel_reports_in_tab`.

Run a subset with `-Only connect_shows_prompt,pty_resizes_with_window`. A name that did
not run is listed at the end, and a run of no case at all fails. Exit code is
non-zero when any case fails. Per-case logs and screenshots are written to
`tests\integration\artifacts\` (git-ignored); each case's scratch copy of the exe
and config lives under `artifacts\scratch\` for the duration of the case and is
deleted afterwards, so anything left there is from an interrupted run and can be
removed.

`-Exe` is validated up front: its `FileVersion` (from the binary's embedded
`VERSIONINFO` resource — `nutshell.rc`'s `FILEVERSION`, populated from
`resource.h`'s `APP_VERSION_BINARY`) is read and printed before any case runs, so a
stale `build\win\nutshell.exe` left over from an earlier checkout doesn't silently
run against the wrong code. This deliberately does **not** run `nutshell.exe -v`
and capture its console output — see `Get-NutshellExeVersion`'s doc comment in
`NutshellIT.psm1` for why: that approach works interactively, but
`Start-Process -NoNewWindow` was observed to hang indefinitely (never returning,
even past its own `WaitForExit` timeout guard) when invoked from inside this
harness's actual automation shell, which has no ordinary interactive console —
exactly the kind of environment a self-hosted CI runner has, so it had to be
avoided rather than merely guarded against.

### Tiers

`-Tier gate|ai|nightly|all` (default `all`, i.e. today's behaviour) filters which
cases run:

- **`gate`** — every case that needs no AI key, i.e. every case in `cases\*.ps1`
  except the five key-gated `ai_*` ones (the ones run through `Invoke-AiCase`)
  and the two in `97-voice.ps1`.
  The name is only the tier's label; no pull request check runs it. About 20 minutes with the section
  1/4/5/8 additions below (was 3–4 minutes for the original set). This was the
  tier the decommissioned desktop-runner workflow ran per pull request; run it
  yourself before opening the gate on a change that touches what it covers, and
  the whole tier on a version before it is released (maintainer, 2026-12-28).
- **`ai`** — the five key-gated `ai_*` cases (see "AI Assist cases" below) and
  the two voice cases in `97-voice.ps1`, which also need an OpenAI key.
- **`nightly`** — reserved, currently empty; no case in this suite is slow/flaky
  enough yet to warrant it (idle-timeout and host-unreachable scenarios from
  `docs/superpowers/specs/2026-09-09-integration-coverage.md`'s proposed tiers are not
  implemented).

`-Only` and `-Tier` combine (a case must be in both the requested tier(s) and, if
given, `-Only`'s list).

#### CI does not run this suite

Until 2026-09-15 `.github/workflows/integration.yml` ran the `gate` tier once
per pull request on a self-hosted runner on the dev box. That was
decommissioned: the runner died whenever its console was closed from the
in-use desktop, and the screenshot-comparison cases flaked whenever someone
was using that desktop. The merge gate requires two hosted checks (a merge waits for all seven), `Version
bump` (version bumped, README current, committed exe built from that version)
and `Native tests` (the committed sources compile and the native suite passes
on Ubuntu) — see CLAUDE.md. This suite is a manual tool: run the tier a change
touches before marking its pull request ready.

## Cases

| Case | Checks |
|---|---|
| `connect_shows_prompt` | key-auth connect via `-sn`, shell output reaches the session log |
| `ctrl_c_without_selection_interrupts` | Ctrl+C with no selection still delivers SIGINT |
| `log_filename_follows_log_format` | File-menu logging names the file `<Log Name Format>_<name>.log` |
| `paste_without_confirmation` | `paste_confirm=false` pastes straight through |
| `paste_with_confirmation_shows_dialog` | `paste_confirm=true` shows the preview window |
| `paste_with_confirmation_enter_pastes` | Enter in Confirm Paste pastes (Paste has the focus when it opens) |
| `paste_with_confirmation_tab_enter_cancels` | Tab moves to Cancel, and Enter then cancels |
| `pty_resizes_with_window` | shrinking the window shrinks `tput lines`/`tput cols` |
| `ssh_anchor_follows_profile` | the generated (Auto) profile logs `ssh.anchor mode=auto` with `anchor=bottom` against the Linux host (`ssh_anchor_follows_profile_on`: a copy with `top_anchor = "on"` logs `anchor=top`, and a resize on it `term.resize anchor=top`) |
| `local_resize_keeps_history` | see `cases\80-local-shell.ps1` above: top-anchored local resize loses no history |
| `page_up_scrolls_history` | evidence screenshots before/after Shift+Page Up (plain PgUp no longer reaches the shell on the primary screen — see `pgup_pages_on_alt_screen_and_scrolls_on_primary` below — so scrolling is driven with the always-scrolls Shift+PgUp chord) |
| `terminal_holds_position_while_output_arrives` | a view scrolled back with Shift+Page Up stays on the same lines while background output arrives; Enter returns to the live view (smart scrolling) |
| `resize_applies_to_inactive_tab` | a tab resized while in the background comes back with the same grid as the tab that was in front, and a bigger one than it had before the resize |
| `select_drag_past_bottom_copies_history` | scrolled back 100 lines, a held drag past the bottom auto-scrolls to the end; the copy holds every line from the press to `300` and the prompt, CRLF separated |
| `select_drag_above_top_selects_first_row` | a drag to above the terminal area selects from the top row (signed coordinates, no wrap to the last row) |
| `select_while_scrolled_back_copies_highlight` | a drag while scrolled back copies the rows the view shows, not the live ones |
| `click_does_not_touch_clipboard` | a press and release under the drag threshold keeps the clipboard and clears the selection |
| `ctrl_shift_c_copies_after_drag` | the selection survives the copy on release; Ctrl+Shift+C and Edit > Copy copy it again |
| `ctrl_c_with_selection_interrupts` | Ctrl+C with a selection on screen still interrupts `sleep 30`; the clipboard is kept |
| `double_click_selects_word` | the class has `CS_DBLCLKS`; a double-click copies `/usr/local/bin` |
| `triple_click_selects_line` | a triple-click copies the whole line |
| `shift_click_extends_selection` | after a drag over `/usr`, a Shift+click (MK_SHIFT in the message) at the end of the word copies `/usr/local/bin`; logs `sel.extend` |
| `middle_click_extends_selection` | the same with a middle-click (`WM_MBUTTONDOWN`/`UP`) |
| `fourth_click_starts_over` | four rapid clicks, the fourth dragged from col 4 to col 8, copy exactly `/loca` (the click cycle is back at a single cell), not the line |
| `double_click_selects_accented_word` | a double-click on the `e` of `cafe` + U+0301 (`printf` of the NFD bytes) copies the whole word with its mark, compared as UTF-8 bytes |
| `output_into_selection_clears_it` | output written into a selected row logs `sel.clear reason=stale`; Ctrl+Shift+C then copies nothing |
| `ai_panel_docks_with_key` | View › AI Assist docks the panel without a dialog |
| `ai_runs_read_command_unattended` | a prompted `echo` runs in the terminal via `[EXEC]` once Auto-approve is on at Read |
| `ai_commands_run_one_at_a_time` | two `[EXEC]` blocks (`sleep 6 && echo FIRST_DONE`, then `echo SECOND_DONE`) run in order: the second command's echoed text only reaches the log after `FIRST_DONE`'s output, proving commands are gated on the shell prompt rather than burst-sent |
| `ai_write_command_held_then_runs_after_allow` | a prompted `touch` is held back while the level is Read (Auto-approve on), then runs via "Run N selected" once the level is raised to Write with Auto-approve off |
| `ai_prompt_while_approval_pending` | a second prompt gets a normal reply while the first prompt's command batch sits pending (default policy, Auto-approve off); "Run N selected" with `lParam` 0 (the integration-harness "oldest pending batch" convention) then still runs the first batch's command — see docs/superpowers/specs/2026-09-09-pending-command-batches.md |
| `ui_gallery` | contact sheet of every `--ui-demo` state x theme (25 states x 4 themes = 100 captures, the three voice states included); no SSH host or AI key needed |
| `approval_card_run_selected_settles` | "Run N selected" on a live approval card (`--ui-demo=approval`) settles without crashing; no SSH host or AI key needed |
| `ai_panel_opens_without_key` | the panel opens straight into the no-key empty state with `ai_api_key` empty, no dialog; no AI key needed despite the `ai_` prefix |
| `launch_ai_off_no_ai_items` | `ai_enabled` false: no AI Assist or Undock AI Assist in View, no Save AI Chat... in File; a posted 2020 and Ctrl+Shift+Space open no panel; no SSH host or AI key needed |
| `ai_auto_approve_critical_asks_first` | with no key: Auto-approve at Critical raises a Yes/No box; a second toggle during the box is ignored; No leaves Critical/off; Yes turns it on; retired id 4040 does nothing (spec 2026-10-18 section 2) |
| `help_shortcuts_sheet_opens_and_closes` | Help > Keyboard Shortcuts opens the modal sheet (captured by its own handle, main window disabled under it), a second open is ignored, Esc closes it and re-enables the main window |
| `help_shortcuts_sheet_fits_the_screen` | the sheet lies inside the work area at the current DPI; at 96 DPI on a 1920x1040 or larger work area it is one page, with no scrollbar |
| `help_shortcuts_sheet_gallery` | `--ui-demo=shortcuts` on all four themes, the sheet captured by handle into `artifacts\gallery\<Theme>-shortcuts.png`; no SSH host or AI key needed |
| `notice_dialog_gallery` | `--ui-demo=notice-info` (the upgrade sample) and `--ui-demo=notice-warning` (the invalid-config sample) on all four themes, the `Nutshell_Notice` dialog captured by handle into `artifacts\gallery\<Theme>-notice-info.png` and `-notice-warning.png`; no SSH host or AI key needed |
| `settings_voice_gallery` | `--ui-demo=settings-voice` (Settings on the Voice page, voice and the assistant ticked in memory only, no microphone list) on all four themes, the Settings window captured by handle into `artifacts\gallery\<Theme>-settings-voice.png`; no SSH host or AI key needed |
| `settings_voice_speed_slider` | Settings > Voice on a scratch config: posted arrow keys move the Speed slider, its value follows, Save is on only while it differs from the saved one, and Save writes `voice_speed`; no sound and no request |
| `voice_off_right_shift_reaches_input` | voice off, assistant on, panel open: a posted Right Shift (VK_SHIFT, scan 0x36) down/up and a posted Right Ctrl down/up to the AI input and then a posted `a` leave exactly `a` in the input (a posted key-down does not change the keyboard state, so no capital), and the panel has no mic button before and after |
| `settings_help_tool_count` | after Edit > Settings, every page control (button, edit, combo, list, slider) has a help tip, the tooltip windows are one for the pages plus one of 1 tool per API key eye, and a second Edit > Settings leaves one Settings window, the same one |
| `local_shell` | `--local`: echo, exit, silent reconnect |
| `local_shell_admin` | (needs `build\win\nutshell-it.exe`) the Run as switch: saved, kept by a copy, a rename, a reconnect and a restart; the shell runs in one helper process, which ends with the shell and with Nutshell |
| `local_shell_admin_refused` | (needs `build\win\nutshell-it.exe`) No on the permission prompt: the tab says so, is disconnected and can be tried again |
| `local_shell_admin_ctrl_c_inherited` | (needs `build\win\nutshell-it.exe`) `local_shell_ctrl_c_inherited` in an administrator shell, not raised |
| `local_shell_ctrl_c_inherited` | Nutshell started by a program that ignores Ctrl+C, as from Git Bash: Ctrl+C still interrupts `Start-Sleep` in its shell |
| `local_shell_powershell` | a saved local profile running `powershell.exe -NoLogo`: prompt, two-line paste, Ctrl+C on `Start-Sleep`, exit |
| `telnet_autologin_never_logs_password` | against the scripted loopback responder in `cases\85-telnet.ps1`: option negotiation, auto-login at `Username:`/`Password:`, and the password stays out of every log |
| `telnet_port_refused_reports_in_tab` | a refused connection is reported in the tab; status lines are read back with Edit > Select All and the clipboard |
| `telnet_port_check_is_passive_and_echoes_locally` | a plain port check sends no option negotiation and the typing is echoed locally |
| `telnet_password_box_asks_and_sends` | the Password box opens at the device's prompt and its text reaches the device; the password is in neither the session log nor `nutshell.config` |
| `ssh_password_box_cancel_reports_in_tab` | Cancel in the SSH password box is reported in the tab (needs the SSH host) |
| `helpers_posted_text_reaches_shell` | posted `Send-NutshellLine`/`Wait-NutshellShell` reach the shell with no foreground/focus dependency (proves the posted-input helpers work end to end) |
| `helpers_session_manager_opens_and_lists_profile` | `Open-NutshellSessionManager` + `Wait-NutshellDialog` find the dialog, `Get-NutshellListItems` lists the generated profile, `Close-NutshellDialog -Button Cancel` closes it |
| `helpers_settings_opens_every_page` | `Open-NutshellSettings`/`Select-NutshellSettingsPage` select and capture all ten Settings pages, `Close-NutshellDialog -Button Cancel` closes it |
| `helpers_theme_pixel_matches_token` | `--ui-demo=chat --theme "Onyx Light"`; a sampled background pixel matches `Get-NutshellThemeColor`'s `bg_primary` within tolerance; no SSH host or AI key needed |
| `helpers_ansi_contrast_floor` | `--ui-demo=ansi`, window at the work area's full height, debugging on with `render` at Trace: the cell size, grid and origin come from the last `render.draw` event (`char_w`, `char_h`, `rows`, `cols`, `x`, `y`); FAIL with the grid in the detail if it is under 17 x 24 or lines 0/1 are not `24292F`/`CF222E` (Onyx Light's designed black and red) or `000000`/`CC3333` (Onyx Synapse). On Onyx Light the designed palette shows: lines 0-7 read at >= 4.4:1 against `terminal_bg`, lines 8-15 at >= 3.0:1, line 11 (SGR 93) is `9A6700`, lines 7, 8 and 15 (`57606A`, `6E7781`, `7F8892`) are in rising lightness, and line 16 (dim 97) is at least 10 L* lighter than line 15; on Onyx Synapse line 11 is the raw `FFFF55` and line 16 `FFFFFF` (specs `2026-10-19-light-theme-ansi-contrast-design.md` section 6 and `2026-12-05-light-theme-palette-design.md`); no SSH host or AI key needed |
| `helpers_theme_switch_repaints` | `--ui-demo=ansi --theme "Onyx Synapse"`, then Settings > Appearance > Onyx Light > Save: lines 11 and 15, far from the cursor, are `9A6700`/`7F8892`, not the old theme's `FFFF55`/`FFFFFF` (the forced repaint after a theme change); no SSH host or AI key needed |
| `launch_main_window_no_dialog` | (`LAUNCH-1`) `-nc` launch: `Nutshell_Window` appears, no dialog within 3s, `IDM_FILE_EXIT` → exit code 0 within 5s |
| `launch_without_config_writes_defaults` | (`LAUNCH-2`) no `nutshell.config` (a first run): the file is saved at once with the "Local shell" profile and `ai_enabled` false, and the themed first-run notice (`Nutshell_Notice`, caption `Welcome to Nutshell <ver>`) appears over the visible main window with its `AI assistant` item reading `off until you choose to turn it on`; OK closes it, then Settings › Save writes the default keys |
| `launch_with_corrupt_config_survives` | (`LAUNCH-3`) a truncated-JSON config: the warning notice titled `Your configuration couldn't be loaded` appears, names the `nutshell.config.bad-*` backup that exists beside the exe, is dismissed with OK, and the app keeps running with defaults, no crash |
| `launch_upgrade_adds_fields` | (`LAUNCH-4`) a complete config minus `ai_enabled`: the file is saved at once with `"ai_enabled": false`, and the upgrade notice (`Welcome to Nutshell <ver>`, "introduces new settings") lists exactly one item, `AI assistant`: `off until you choose to turn it on`; OK closes it and the main window is enabled again |
| `resize_range_paints_cleanly` | (`RESIZE-1`) 640×400 → 1024×768 → 1920×1080 → 1024×768 → 640×400: every capture non-blank, `tput cols` tracks the direction of each resize |
| `minimise_restore_repaints` | (`WINDOW-1`) SW_MINIMIZE then SW_RESTORE: iconic/restored state and the "repaints identically" comparison all asserted normally. Regression guard for the `WM_SIZE` `SIZE_MINIMIZED` bug this case found, fixed in v1.1.12 (see the case comment) |
| `fullscreen_toggle_changes_pty` | (`WINDOW-2`) `IDM_VIEW_FULLSCREEN` twice: `tput cols` grows then returns to its original value |
| `close_with_live_session_exits_cleanly` | (`CLOSE-1`) `WM_CLOSE` with a connected tab: process exits within 5s, exit code 0, no dialog (none exists today) |
| `close_app_while_signing_in` | (this one and the next four in `86-close-in-flight.ps1`; no SSH host) `WM_CLOSE` while the SSH handshake waits for a loopback server that never answers: the process ends by itself within 5s, exit code 0. It takes the 3s the app gives a connection thread to notice |
| `close_app_while_output_is_logged` | `WM_CLOSE` while a scripted telnet device pours out numbered rows with logging on: exit code 0, and the rows in the log run without a gap or a torn line |
| `close_tab_while_output_is_logged` | the same with Ctrl+Shift+W on the only tab: the app stays, the log is let go of and grows no more, then the app closes with exit code 0 |
| `close_app_with_settings_open` | `WM_CLOSE` under the open Settings window with output arriving: exit code 0, `nutshell.config` is not written and no `.tmp` is beside it |
| `close_app_during_an_ai_reply` | `WM_CLOSE` while a loopback stand-in for the AI provider has sent the first words of a reply and then nothing: exit code 0 within 5s |
| `menus_open_and_list_items` | (`MENU-1`) run twice: with the assistant off (default config) File has no 2007 or its separator and View is Fullscreen (2021) alone; the twin `menus_open_and_list_items_ai_on` (`ai_enabled` true) keeps the full lists. Message-free: `GetMenu`/`GetSubMenu`/`GetMenuItemCount`/`GetMenuItemID` against the 4 top-level menus and every item's real `WM_COMMAND` id (0 = separator, -1 = a popup item), hand-derived from `create_app_menu()` in `src/ui/window_menu.c`, including a walk of the Edit menu's new "Send Key" popup submenu (F1-F12, PgUp/PgDn, Ctrl+V/Shift+Insert/Ctrl+=/Ctrl+-, Send Next Key Raw/with Alt) — captions are **not** checked: the menu is entirely owner-drawn (`MF_OWNERDRAW`, no `MENU` resource in `resource.rc`) so `GetMenuString` returns empty for every item |
| `tabs_open_switch_close` | (`TABS-1`) open a second tab (fully posted — no click needed), the tab strip capture changes, Ctrl+Shift+W closes the active one (moved off plain Ctrl+W, which now reaches the shell instead — see `cases\90-keys.ps1`'s `ctrl_w_reaches_shell_and_shift_closes_tab`); the post-close checks (strip hashes back to the one-tab strip, a marker still reaches the surviving tab's log) are asserted normally. Regression guard for the tab-close bug this case found, fixed in v1.1.13 (see the case comment) |
| `tab_status_dot_colours` | (`TABS-2`) three phases (unroutable host / tompi / `kill -9 $$`), each at a fixed 1200×800 so the tab-strip scan band is meaningful: the status dot samples to the theme's `warning`/`success`/`danger` token colour respectively |
| `logging_stop_then_restart_new_file` | (`LOG-1`) `IDM_FILE_LOG_STOP` then a marker is absent from the old file; `IDM_FILE_LOG_START` opens a new file and a second marker lands in it |
| `telnet_failed_reconnect_clears_log_key`, `telnet_reconnect_relights_log_key` | (in `85-telnet.ps1`; no SSH host) the tab's [L] key is unlit after a reconnect that fails, and lit again after one that succeeds with `logging_enabled` |
| `log_write_failure_notice` | (in `80-local-shell.ps1`; no SSH host) a local `cmd` tab's log is byte-range locked by another handle: the **Session Log** notice appears once, not again for more output, and again for a newly started log; the notice is saved to `artifacts\log-write-failure-notice.png` |
| `debug_terminal_log_written` | (`LOG-2`) debugging on, `term` at Trace, "Include terminal content": a `nutshell-<stamp>-p<pid>.log` appears in `debug_log_dir` beside the exe (not in `log_dir`) holding a `term.rx` line with the sent sequence as `\e[1m` followed by `BOLD` (the old `debug_terminal` raw file is gone; a config with `debug_terminal: true` migrates to these settings) |
| `cli_version_prints` | (`CLI-1`) `nutshell.exe -v`: version string captured via the app's shared console (`AttachConsole`/`ReadConsoleTail`, output scoped to this run with a sentinel) on a host that has one, or read out of `cli_output()`'s MessageBox on a console-less host such as the runner job — see `Test-NutshellHostConsole` |
| `cli_list_profiles` | (`CLI-1`) `-l` lists the generated profile's name and host |
| `cli_help` | (`CLI-1`) `-?` prints usage text |
| `cli_unknown_flag_errors` | (`CLI-1`) an unrecognised flag: non-zero exit code, "Unknown option" text |
| `cli_version_redirect_file` | (`CLI-1`, v1.2.32) `nutshell.exe -v` with stdout and stderr redirected to files (`Invoke-NutshellCliRedirectCase`): the stdout file holds exactly two CRLF lines, the version then the dependency-versions line (`OpenSSL <v>, libssh2 <v>, zlib <v>`, `build_info_deps()`), stderr is empty — the redirect route of `cli_output()` (`src/core/cli_sink.c`), which needs no console on the host |
| `cli_help_redirect_file` | (`CLI-1`, v1.2.32) `-?` redirected: usage text in the stdout file, CRLF throughout, stderr empty |
| `cli_unknown_flag_redirect_stderr` | (`CLI-1`, v1.2.32) an unrecognised flag redirected: "Unknown option" lands in the stderr file, the stdout file stays empty, non-zero exit code |
| `cli_no_connect_opens_idle` | (`CLI-1`) `-nc`: main window, no dialog, and no repaint over 5s (nothing animates a connecting-state tab, since nothing tried to connect) |
| `cli_host_flag_connects` | (`CLI-1`) `-h tompi` resolves the generated profile by host (`config_find_profile_by_host`) and connects, same as `-sn` |
| `self_report_ai_off_clean` | (spec section 6) `nutshell.exe -nc --self-report=self_report.txt` with the AI assistant off: exits 0 after writing the DLL record and module list; winhttp.dll, riched20.dll and msftedit.dll were never requested. Standalone case (the window lives about a second). `make selftest-wine` asserts the same under Wine |
| `self_report_voice_off_clean` | the same `--self-report` with the assistant on and voice off: no `requested: mmdevapi.dll`, no `module: mmdevapi.dll` or `audioses.dll`. `make selftest-wine` asserts the same under Wine (`voiceoff`) |
| `voice_live_dictation_fixture` | (written, unrun, tier `ai`; needs `NUTSHELL_IT_STT_KEY`, an OpenAI key, and `build\win\nutshell-it.exe`) dictation mode fed "check the disk space on this machine" from a WAV the case synthesises with System.Speech: after the mic click the words reach the AI input while the capture is still open, the Send button stays idle and the box keeps its text after the second mic click, and Send empties the box |
| `voice_conversation_card_fixture` | (written, unrun, tier `ai`; same keys and exe) conversation mode fed "list the files in my home directory": the controller's headers run Hearing, Sending, Waiting for your approval, the capture is closed while the run_command card waits, Auto-approve stays off, and Run selected then approves it |
| `f_keys_reach_shell` | F1-F4 -> SS3 P-S, F5-F10 -> CSI 15/17/18/19/20/21~ (F10 posted as `WM_SYSKEYDOWN`, matching real Windows), Shift+F11 -> CSI 23;2~ (plain F11 stays the fullscreen toggle), F12 -> CSI 24~, read back from `cat -v` |
| `alt_letter_reaches_shell` | Alt+F (posted as `WM_SYSKEYDOWN`/`WM_SYSKEYUP` with no `WM_SYSCHAR` of its own) produces exactly one `^[f` in `cat -v`, proving the app's own `TranslateMessage` synthesises it once, not twice |
| `shift_tab_and_ctrl_arrows` | Shift+Tab -> CSI Z; Ctrl+Up/Down/Right/Left -> CSI 1;5 A/B/C/D, read back from `cat -v` |
| `ctrl_space_sends_nul_only` | Ctrl+Space sends NUL (`^@`) and nothing else — no stray space or extra byte before the next character |
| `pgup_pages_on_alt_screen_and_scrolls_on_primary` | plain PgUp reaches `cat -v` as nothing (only a following marker arrives) on the primary screen; plain PgDn/PgUp page `less` (alternate screen) — PgDn's paging is a hard assertion (line numbers well past the first screen), PgUp's return-to-top is asserted only when cleanly detectable and otherwise just documented |
| `send_key_menu_posts_f1` | Edit > Send Key > F1 (`WM_COMMAND` 2040) writes `ESC O P` to the active session with no dialog up |
| `ctrl_w_reaches_shell_and_shift_closes_tab` | plain Ctrl+W/Ctrl+T now reach the shell as `^W`/`^T` (moved off tab close/new-session); Ctrl+Shift+W closes the active tab (tab strip back to the one-tab hash) without leaking a `^W` into the surviving tab's `cat -v` |
| `send_key_alt_next_prefixes_escape` | Edit > Send Key > Send Next Key with Alt (`WM_COMMAND` 2059) arms the one-shot; a plain `f` key-down with no Alt held arrives as exactly one `^[f`, proving the one-shot -- not a real Alt chord -- supplied the ESC prefix |
| `backspace_sends_del_over_ssh` | Backspace sends DEL (`^?`, 0x7F) over SSH, read back from `cat -v` |
| `ctrl_backspace_sends_bs_over_ssh` | Ctrl+Backspace sends BS (`^H`, 0x08) over SSH and its `WM_CHAR` (DEL) does not leak: exactly one `^H`, no `^?` |
| `mouse_click_reports_sgr` | with `?1000;1006h` set, a posted left click at row 3, col 4 reaches `cat -v` as exactly one `^[[<0;5;4M` press and one `^[[<0;5;4m` release |
| `mouse_click_reports_default_encoding` | with only `?1000h`, the click arrives as `ESC [ M` plus three bytes (press ` %$`, release `#%$`) and no SGR report |
| `mouse_shift_click_not_reported` | with `?1000;1006h`, a click posted with `MK_SHIFT` in its wParam sends nothing to the program |
| `mouse_wheel_scrolls_less` | with `alt_screen_wheel` "arrows", in `less` on a 200-line file (alternate screen, no mouse mode) one posted wheel notch down moves the view: a line number past the first screen is drawn |
| `mouse_wheel_does_nothing_in_less_by_default` | the same with the default setting draws nothing; a posted Down arrow key afterwards still moves `less` |
| `ai_panel_select_copy` | `--ui-demo=chat`: drag over "mounts first:" in the reply (rects from `Get-NutshellChatWordRect`, no hardcoded coordinates), nothing copied on release, Ctrl+C posted to the list copies exactly `mounts first:`; no SSH host or AI key needed |
| `ai_panel_select_across_items` | `--ui-demo=chat`: drag from "disk" in the user bubble to "found" in the reply, across the open Thinking body and an `[EXEC]` command; the clipboard equals the golden of `tests/test_ui_demo.c` exactly |
| `ai_panel_select_scrolls` | `--ui-demo=chat` in a short window: the reply's last line starts below the list; a drag held past the bottom edge auto-scrolls and the copy runs from "disk" to the reply's last line |
| `ai_panel_edit_copy_follows_focus` | `--ui-demo=chat`: Edit > Copy copies the panel selection while the list has focus, and leaves the clipboard alone once focus is on the terminal |

**How the `ai_panel_select_*` and `ai_panel_edit_copy_follows_focus` cases are sized.**
The geometry that decides what the list paints is in physical pixels, so the
cases do not assume 96 DPI. `Invoke-AiSelectCase` reads the window's DPI
(`Get-NutshellWindowDpi`, 96 when `GetDpiForWindow` is missing) and asks for
`1400 x height` times DPI / 96 (900 for most cases, 480 for the scrolling one),
clamped to the work area by `Set-NutshellWindowSize`. The PASS/FAIL detail ends
with what was achieved: `(dpi 192, window client WxH, list WxH)`. Before any
drag, every point the copy and across-items cases aim at, and the scroll
case's start point, must lie inside the list; if one does not, the case
fails with `inconclusive at this DPI/work area: list N px tall, 'word'
at y=Y` rather than dragging, because a drag target below the list's bottom
edge auto-scrolls on every move and the copy would be a different text for
reasons that say nothing about selection. That message means the work area is
too small for this DPI, not that selection is broken. `ai_panel_select_scrolls`
aims its end point below the list on purpose and needs the opposite: the
reply's last line must be out of sight. An unpainted last line (the query
answers only for items a paint touched) is accepted; a painted one above the
bottom edge fails with `the window is too tall for this
case`. `Send-NutshellChatDrag` also parks the real cursor in the virtual
screen's bottom-right corner first: when capture changes Windows synthesises a
`WM_MOUSEMOVE` from the real cursor, and the list must not meet one over the
window mid-drag (the list also ignores a move without the left button).

Run the suite from a fresh PowerShell window after any change to
`NutshellIT.psm1`'s `Add-Type` sources: a type already loaded in a console
cannot be redefined, so `Import-Module -Force` keeps the old one. Any change to
either source (a new member, or a changed body or signature) stops the module
at load with a message to open a new window, instead of failing a case with
"does not contain a method named" or silently running the old code; an
unchanged source re-imports without complaint.

## AI Assist cases

The five `ai_*` cases above the `ui_gallery`/`approval_card_run_selected_settles`
block make real API calls and are **skipped** unless a key is present in the
environment variable `NUTSHELL_IT_AI_KEY` or in the git-ignored file
`tests\integration\.ai_key` (create it yourself; never commit it), or in
`tests\integration\.ai_config\nutshell.config` (saved from a Nutshell instance run
in that folder; the key stays encrypted for this machine, and the provider and
model saved there are used too) —
`ai_panel_opens_without_key` and `ai_auto_approve_critical_asks_first` are not among them; they need no key, only `ai_enabled` true (the AI assistant is off in a default config, and `$AiSettings` for the key-gated cases carries it too). `launch_ai_off_no_ai_items` checks the opposite: with `ai_enabled` false the View menu has no AI Assist (2020) or Undock AI Assist (2022), File no Save AI Chat... (2007), a posted 2020 and Ctrl+Shift+Space open no `Nutshell_AIChat`. The `--ui-demo` cases need nothing: the demo overrides the gate. Provider and
model default to Moonshot / `kimi-k3`, are taken from `.ai_config` when it is the
key's source, and can be changed with `-AiProvider` and `-AiModel` (which win). 30 lines of terminal context. A full run of the five
key-gated cases makes about nine model calls: `ai_panel_docks_with_key` sends
none; the other four each send one or two prompts, plus one dispatcher
follow-up call for every command batch that actually finishes running
(`ai_runs_read_command_unattended` 2, `ai_commands_run_one_at_a_time` 2,
`ai_write_command_held_then_runs_after_allow` 2, `ai_prompt_while_approval_pending` 3).

## Dialog helpers

All find a control by its real Win32 control id (`src/ui/resource.h`, or the
`#define` block at the top of the `.c` file that owns the dialog) and drive it
with the message a real interaction sends — no foreground, focus, or unlocked
desktop needed. One line each (see `NutshellIT.psm1` for full doc comments):

| Helper | Does |
|---|---|
| `Wait-NutshellDialog -Session [-Title] [-TimeoutSec]` | HWND of a top-level window in one of Nutshell's own dialog classes (`#32770`, `NutshellPassDlg`, `Nutshell_Settings`, `Nutshell_PastePreview`, `Nutshell_About`, `Nutshell_Shortcuts`, `Nutshell_Notice`), optionally title-filtered; Zero if none appears |
| `Get-NutshellControl -Dialog -Id` | child HWND by control id — `GetDlgItem`, then a recursive `EnumChildWindows`/`GetDlgCtrlID` fallback for a control nested in a sub-page (e.g. a Settings page) |
| `Set-NutshellControlText -Control -Text` / `Get-NutshellControlText -Control` | `WM_SETTEXT` (+ an `EN_CHANGE` notification, though no dialog in this codebase actually reads it — see the function's doc comment) / `WM_GETTEXT` |
| `Invoke-NutshellButton -Control` | `BM_CLICK` — works on every button in this codebase, including owner-drawn ones |
| `Select-NutshellCombo -Control -Item` / `Get-NutshellComboSelection -Control` | index or exact text via `CB_FINDSTRINGEXACT` + `CB_SETCURSEL` + `CBN_SELCHANGE` / `CB_GETCURSEL` |
| `Set-NutshellCheckbox -Control -Checked` / `Get-NutshellCheckbox -Control` | `BM_SETCHECK` + `BN_CLICKED` / `BM_GETCHECK` |
| `Select-NutshellListItem -Control -Index` / `Get-NutshellListItems -Control` | `LB_SETCURSEL` + `LBN_SELCHANGE` / `LB_GETCOUNT`+`LB_GETTEXT` |
| `Close-NutshellDialog -Dialog [-Button OK\|Cancel\|Yes\|No]` | clicks the standard-id button (`IDOK`=1/`IDCANCEL`=2/`IDYES`=6/`IDNO`=7 — every Nutshell dialog and MessageBox uses these), falling back to a caption-matched `Button` child if the id isn't present |
| `Open-NutshellSessionManager -Session` | File › New Session, waits for the dialog |
| `Open-NutshellSettings -Session [-Page]` / `Select-NutshellSettingsPage -Dialog -Page` | Edit › Settings, optionally selecting a nav page by name (`Appearance`, `Terminal`, `Logging`, `SSH`, `Startup`, `Provider`, `Behaviour`, `Voice`, `Debugging`, `About`) |
| `Get-NutshellWindowText -Hwnd` / `Get-NutshellChildWindows -Hwnd` | debugging: a window's text / every descendant as `hwnd`⇥`ctrlId`⇥`class`⇥`text` |
| `Get-NutshellPixel -Path -X -Y` / `Test-NutshellPixelNear -Path -X -Y -Rgb -Tolerance` | read/compare a pixel in a saved capture |
| `Get-NutshellThemeColor -Name -Token` | parses `src/core/ui_theme.c`'s per-theme initialisers for one of `bg_primary`, `bg_secondary`, `accent`, `text_main`, `text_dim`, `border`, `terminal_fg`, `terminal_bg`, `success`, `warning`, `danger`, `info`, `link` |
| `Get-NutshellRegionHash -Path -Region` | MD5 of a proportional region `@{X;Y;W;H}` (each 0..1) of a saved capture — the general form of `cases\10-terminal.ps1`'s terminal-specific `Get-TerminalAreaHash`; used by `minimise_restore_repaints`, `tabs_open_switch_close` and `cli_no_connect_opens_idle` to compare a specific band (or the whole window) across two captures |
| `Get-NutshellChatList -Session` / `Get-NutshellChatWordRect -Session -Word -Item [-Thinking]` | the AI panel's message list / where it painted a word (`CLV_MSG_QUERY_WORD`, `--ui-demo` only): `@{X;Y;W;H}` in the list's client pixels, W ending at the word's last character |
| `Get-NutshellWindowDpi -Session` | the main window's DPI (96 = 100%); 96 when `GetDpiForWindow` is unavailable or returns 0 |
| `Send-NutshellChatDrag -Session -FromX -FromY -ToX -ToY [-Steps] [-HoldMoves]` | a drag in the message list with sent `WM_LBUTTONDOWN`/`WM_MOUSEMOVE`/`WM_LBUTTONUP` (no foreground; the real cursor is parked in the screen's far corner first); `-HoldMoves` repeats the last point, each past an edge auto-scrolling once |
| `Send-NutshellDrag -Session -From @(x,y) -To @(x,y) [-Clicks 1-5] [-Steps n] [-Hold] [-Shift] [-Button Left\|Middle]` | a terminal drag with sent mouse messages (no foreground; the cursor is parked first); `-Clicks 2` sends `WM_LBUTTONDBLCLK`, `-Clicks 3` a further press, `-Clicks 4` another `WM_LBUTTONDBLCLK`, `-Clicks 5` another press; `-Hold` leaves the button down; `-Shift` ORs `MK_SHIFT` into the down and moves; `-Button Middle` sends `WM_MBUTTONDOWN`/`UP` with `MK_MBUTTON` (one click); the constants and parameters are plain PowerShell, no `Add-Type` change, so no fresh window is needed |
| `Send-NutshellDragEnd -Session -At @(x,y) [-Button Left\|Middle]` | the button-up that ends a `-Hold` drag |
| `Send-NutshellWheel -Session -Lines n` | one sent `WM_MOUSEWHEEL` scrolling n lines (positive: back into history) |
| `Get-NutshellTermGeometry -Session` | rows, cols, cell size and grid origin in client pixels, from the last `render.draw` (render at trace) |
| `Get-NutshellCellPoint -Geo -Row -Col` | the client pixel at a cell's centre; fractional and out-of-grid rows allowed |
| `Get-NutshellDebugLogText -Session` / `Wait-NutshellDebugLog -Session -Pattern [-TimeoutSec]` | the case's debug log (`debug_log_dir = "debuglogs"`), and waiting on a regex in it |
| `Set-NutshellFocus -Session -Hwnd` | keyboard focus to one of the app's windows via `AttachThreadInput` + `SetFocus`; `Send-NutshellChord -Hwnd` posts a chord to a window other than the main one |
| `Start-NutshellLogging -Session [-TimeoutSec]` | File › Start Logging; returns the log file path once it exists |
| `Get-NutshellLogText -Session` / `Wait-NutshellLog -Session -Pattern [-TimeoutSec]` | the session log's text (read with sharing while the app holds it), and waiting on a regex in it |
| `Save-NutshellScreenshot -Session -Path [-Hwnd]` | PNG of the main window, or of the window `-Hwnd` |
| `Open-NutshellSecondTab -Session [-ConnectWaitSec]` | File › Session Manager...: picks the first saved profile in the Session Manager for a second tab |
| `Open-NutshellAiPanel -Session` / `Get-NutshellAiPanel -Session` | View › AI Assist, returning the docked panel's HWND (throws if it did not appear) / the panel's HWND, Zero when it is not docked |
| `Send-NutshellAiPrompt -Session -Text` / `Wait-NutshellAiSendIdle -Session [-TimeoutSec]` | put text in the AI input box and press Send / wait for the Send button to go idle again |
| `Set-NutshellAiPolicy -Session -Allowed Read\|Sensitive\|Write\|Critical [-Auto]` / `Get-NutshellAiPolicy -Session` | set the level and Auto-approve (no `-Auto` means off; `-Allowed Critical -Auto` returns with the confirmation box up, for `Close-NutshellDialog`) / read both back as `@{ Allowed; Auto }` |

**Window geometry is never assumed.** `Set-NutshellWindowSize` treats its
`-Width`/`-Height` as a *request*: it clamps them to the primary work area
(`Get-NutshellWorkArea`), keeps the window on-screen, and returns what was
actually achieved — `Width`/`Height`/`X`/`Y`, the real `ClientWidth`/
`ClientHeight` from `GetClientRect`, and `Clamped`. Cases must reason from that
return value (or from a relative comparison between two achieved sizes), never
from the numbers they asked for: the runner's logon session is not a fixed
size, and a window bigger than the desktop is not a size anything can reason
about. The same goes for pixel bands — anything scanning or hashing the tab
strip takes its rectangle from `Get-NutshellTabStripRegion`, which reads the
real `Nutshell_Tabs` child window, because the chrome above the strip also
scales with the monitor's DPI (this dev box's session runs at 288 DPI). A case
that hardcodes a size, a row count or a proportional band is a desktop
dependency in disguise and will fail the moment the runner's session changes.

One thing the harness cannot do, documented rather than faked:

- **`Get-NutshellTabCount`** throws — `tabs.c`'s tab strip is a single
  owner-drawn window with no per-tab child HWNDs, no exposed count message, and
  no UI Automation provider, so there's no way to ask it how many tabs exist
  without clicking around and diffing captures.

**Tab switching** (`Select-NutshellTab`, and `Close-NutshellTab`, which selects
before sending Ctrl+Shift+W) *is* posted: `tabs.c`'s `WM_LBUTTONDOWN` handler
hit-tests the message's own `lParam` and never reads the cursor, so the helper
posts `WM_LBUTTONDOWN`+`WM_LBUTTONUP` to the `Nutshell_Tabs` child window at the
tab's computed rect — no foreground, no mouse, works desktop-locked. (It used to
click for real with `SetCursorPos`/`mouse_event`, which silently landed in
whatever window was in front when Nutshell was not, and that is exactly how
`resize_applies_to_inactive_tab` failed once.) The x it clicks assumes
minimum-width tabs, which every harness tab is — the generated profile is named
`it`; a long profile name would widen its tab and shift the ones after it.

## Adding a case

Copy an `Invoke-Case` block in the matching `cases\NN-*.ps1` file (see "Layout"
above) — or start a new `cases\NN-name.ps1` file for a new batch, it's picked up
automatically. The second argument is a hashtable of settings overrides for that
case's generated config; the script block receives the session object and should
throw (via `Assert-True`) on failure and return a short string on success.
`Invoke-Case` also takes `-ExtraArgs` (launch with these args instead of
`-sn <profile>`, e.g. `@("-h", "tompi")` or `@("-nc")`) and `-NoConfig` (skip
writing `nutshell.config` — see `New-NutshellTestEnv`'s `-NoConfig` switch, used
by the `LAUNCH-2`/`LAUNCH-3` first-run/corrupt-config cases; the generated config is otherwise complete, every key `config_save()` writes, so a launch shows no `Welcome` notice), and `-ExtraProfiles`
(an array of hashtables, each one more saved profile appended after the
generated SSH one, e.g. `@(@{ name = "ps"; kind = "local"; shell = "powershell.exe -NoLogo" })`
with `-ExtraArgs @("-sn", "ps")`). A case that needs to
observe a dialog that blocks the main window from becoming visible in the first
place (config-missing/corrupt — `WM_CREATE` shows a modal `MessageBoxA` before
`CreateWindowEx` even returns) can't use `Invoke-Case`'s `Start-Nutshell` at all;
see `Start-NutshellUntilDialogOrWindow` in `cases\50-window.ps1` for that pattern.

### The WAV-injection seam (harness only)

The release `nutshell.exe` can neither read a WAV nor parse `--voice-wav`. `make harness-exe`
compiles every source again with `-DNS_VOICE_WAV_SEAM` into `build\win\it-obj\` and links
`build\win\nutshell-it.exe` (git-ignored, not UPX-packed, never committed; it leaves
`build\win\nutshell.exe` alone). That build accepts `--voice-wav=<file>` (16 kHz mono 16-bit PCM,
the only format) and then every capture, dictation and conversation, reads the file in 20 ms
chunks paced in real time, once per process, then silence, in place of WASAPI. It also keeps
`<file>.capture` (`open` or `closed`) and `<file>.header` (each conversation header shown, one per
line) beside the WAV: the release exe's `--self-report` is a one-shot at startup and the
header is painted, not a window text, so the cases read these instead. `make seam-leak-check`
compiles the three files that hold the seam with the release flags and fails if a marker string
(`ns-voice-wav-seam`, `--voice-wav`) is present; `make release` greps the linked exe for the same
markers before UPX packs it. `make seam-leak-check SEAM_CHECK_DEFS=-DNS_VOICE_WAV_SEAM` must fail.
The fixtures are synthesised at run time (`New-VoiceFixtureWav` in `cases\97-voice.ps1`), so no
audio file is committed.

### Known product bugs

A check that fails because of a *product* bug already written down — not a
harness bug, and not a regression — goes inside `Invoke-KnownBugBlock`:

```powershell
$known = Invoke-KnownBugBlock -Bug "what is broken, and where" {
    Assert-True ($hb -eq $ha) "terminal content differs after minimise/restore"
}
"...the rest of the detail; $known"
```

The block still runs, and the outcome — `[XFAIL]` (still failing) or `[XPASS]`
(unexpectedly passing: time to unwrap it) — lands in the case's detail column,
but it does not fail the tier, so a run keeps saying "nothing regressed" rather
than "the same known bugs are still open". Wrap only the
checks the named bug actually breaks; everything else in the case stays a
normal assertion. No case uses it today.
