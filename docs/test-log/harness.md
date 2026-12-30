# Integration harness cases never run

**Status**: DONE 2026-12-28: 12 passed, 3 not run (closed by the maintainer)
**Needs**: Windows PowerShell 5.1 on the Windows box, which the harness is written for (no PowerShell on `automaton`, so these cases have never been parsed or run here); an SSH host that takes a key with no passphrase; an OpenAI key for the voice cases; `build\win\nutshell.exe` from the build under test
**Time**: 20 minutes for the gate tier, longer for ai

The harness (`tests/integration/Run-Integration.ps1`) drives the real exe. It
posts messages, so it works on a locked desktop. Never stop a `nutshell`
process you did not start. The first run of an unparsed case may fail on the
case's own script, not the product: note which.

## Commands

```
.\tests\integration\Run-Integration.ps1 -HostName <host> -User <user> -KeyPath <path to key> -Tier gate
.\tests\integration\Run-Integration.ps1 -HostName <host> -User <user> -KeyPath <path to key> -Tier ai
.\tests\integration\Run-Integration.ps1 -HostName <host> -User <user> -KeyPath <path to key> -Only <case>,<case>
```

`-Tier gate` runs every case that needs no AI key. `-Tier ai` runs the cases
that cost model credits. `-Tier nightly` is empty. Logs and screenshots go to
`tests\integration\artifacts\`. See `tests/integration/README.md`.

## Gate tier

1. **The whole gate tier**
   Do: Run the first command above.
   Expect: Exit code 0 and every case passes. Write down each case that fails.
   If it fails: Note the case names and the first error line of each. No failure is known or expected: all passed on v1.3.43.
   Result: pass, 2026-12-23: on v1.3.43. All 96 gate cases pass against a loopback MSYS2 server: 93 in one run, the password box case against a server that offers passwords, and the two colour cases once they looked for the swatches at the bottom of a tall window too. On v1.3.52, 2026-12-26, 26 of the 98 cases were run and pass: those that need neither a server nor the clipboard, the three local-shell ones and the two administrator-shell ones. On v1.3.53, 2026-12-26, seven local-shell cases ran and pass, two of them new (100 cases now). On v1.3.54, 2026-12-27, six ran and pass: `ui_gallery`, `settings_help_tool_count`, `settings_voice_gallery`, `voice_off_right_shift_reaches_input`, `self_report_ai_off_clean`, `self_report_voice_off_clean`. On v1.3.54, 2026-12-28, the whole tier: all 100 gate cases pass on the released exe, against a loopback MSYS2 server, with the case files split over four windows at the same time. `launch_without_config_writes_defaults` and `launch_upgrade_adds_fields` failed in that split run ("OK did not close the first-run notice", "the main window is still disabled after the notice closed"). Alone they pass three times out of three; in three windows at once they failed 4 times out of 12. The cause, measured on v1.3.55 the same day: the harness's click (`BM_CLICK`) does nothing while another window is in front (0 of 9 worked, against 20 of 20 with the notice in front). The app kept responding, and a posted mouse press or Enter then closed the notice; a real mouse click on a notice behind another window was not tried. Four more (`local_shell_admin`, the three `mouse_*click*` ones) first failed only because the split left out the file with their helpers, and pass with it. On v1.3.55, 2026-12-28, the whole tier on the exe that was then released: all 101 gate cases pass (one new, `settings_voice_speed_slider`), `50-window` alone and the other files in four windows at once. `50-window` was run twice, 18 of 18 both times, because another test run overlapped the first; both startup cases passed each time. On v1.3.56, 2026-12-29, the whole tier on the exe that was then released: all 101 gate cases pass, `50-window` alone and the other files in four windows at once. A first try was stopped at its first SSH case: the test server was new and its key was not known, so the app asked whether to trust it. On v1.3.57, 2026-12-30, the whole tier on the exe that was then committed: all 101 gate cases pass, `50-window` alone after the other files in two windows at once. Ten cases failed first because of the test server, nine at its three-line prompt and one because it offered no passwords, and pass with that put right. On v1.3.58, 2026-12-30, the whole tier on the exe that was then committed: all 111 gate cases pass (ten new), `50-window` alone after the other files in two windows at once. Two failed first and pass now: `telnet_failed_reconnect_clears_log_key`, because the split left out the file with its helper, and `local_resize_keeps_history`, which allowed two sizes for a burst of any length. The app sends one per 100 ms, v1.3.57 and v1.3.58 alike; the case now goes by how long the burst took, and passed five times in a row.

2. **`notice_dialog_gallery`**
   Do: Run with `-Only notice_dialog_gallery`.
   Expect: Pass, with eight screenshots in `artifacts\gallery\` (info and warning, four themes).
   If it fails: Note the error.
   Result: pass, 2026-12-23: Passed with its screenshots.

3. **Launch and menu cases from PR #106**
   Do: Run `-Only launch_upgrade_adds_fields,launch_ai_off_no_ai_items,menus_open_and_list_items,menus_open_and_list_items_ai_on` and the rewritten `LAUNCH-2` and `LAUNCH-3` (ask the session for their exact names).
   Expect: All pass.
   If it fails: Note the case and error.
   Result: pass, 2026-12-23: on v1.3.43. All of these cases pass, both menu cases included (they now expect the 7 Edit items).

4. **Self-report cases**
   Do: Run `-Only self_report_ai_off_clean,self_report_voice_off_clean`.
   Expect: Pass. With AI off, `winhttp.dll`, `riched20.dll` and `msftedit.dll` were never requested. With voice off, no `mmdevapi.dll` or `audioses.dll`.
   If it fails: Note which DLL.
   Result: pass, 2026-12-23: Both pass.

5. **`settings_help_tool_count`**
   Do: Run `-Only settings_help_tool_count`.
   Expect: Pass. The README says the counts are 1, 1 and 107; PR #112 updated it to 110 (the notes' "107" and the PR's "107 to 110" disagree: if it fails with 110, the case text is out of date).
   If it fails: Note the number found.
   Result: pass, 2026-12-23: on v1.3.43. Passes. The case now checks that every Settings control has a tip instead of a fixed count.

6. **`ui_gallery`**
   Do: Run `-Only ui_gallery`.
   Expect: Pass with screenshots of every demo state on four themes (25 states x 4 = 100 captures now; 24 x 4 = 96 after the voice and Read aloud states, with `header-status`, `runlist`, `thinking-compact`, `thinking-open` and `thinking-extended` added since it last ran).
   If it fails: Note the state and theme.
   Result: pass, 2026-12-23: Passed with its screenshots.

7. **Voice gallery and key case**
   Do: Run `-Only settings_voice_gallery,voice_off_right_shift_reaches_input`.
   Expect: Pass.
   If it fails: Note the error.
   Result: pass, 2026-12-23: on v1.3.43. Both cases pass.

8. **AI panel cases that look for a notice**
   Do: Run `-Only ai_panel_docks_with_key,ai_panel_opens_without_key`.
   Expect: Pass. A `Nutshell_Notice` window counts as an unexpected dialog.
   If it fails: Note the error.
   Result: not run, 2026-12-28: closed by the maintainer, tested or accepted untested (which was not recorded). Was open, 2026-12-23: Ai_panel_opens_without_key passes. ai_panel_docks_with_key needs an AI key.

9. **Telnet cases**
   Do: Run `-Only telnet_autologin_never_logs_password,telnet_port_refused_reports_in_tab,telnet_port_check_is_passive_and_echoes_locally,telnet_password_box_asks_and_sends,ssh_password_box_cancel_reports_in_tab`.
   Expect: All five pass (`85-telnet.ps1` has never been parsed or run). The last needs the SSH host.
   If it fails: Note the case and error.
   Result: pass, 2026-12-23: All five pass.

10. **Help shortcuts sheet cases**
    Do: Run `-Only help_shortcuts_sheet_opens_and_closes,help_shortcuts_sheet_fits_the_screen,help_shortcuts_sheet_gallery`.
    Expect: Pass. The sheet fits one page at 96 DPI on 1920x1040.
    If it fails: Note the error.
    Result: pass, 2026-12-23: All three pass.

11. **PR #76's four gate cases and `cli_version_redirect_file`**
    Do: Run the gate tier and read these in the output (case names: ask the session; PR #76 added four selection cases).
    Expect: Pass.
    If it fails: Note the case.
    Result: pass, 2026-12-23: The selection cases pass on a one-line prompt, and cli_version_redirect_file passes.

## AI tier

12. **The five key-gated AI cases**
    Do: Run the second command above with a real AI key in the harness settings.
    Expect: All pass. They cost model credits.
    If it fails: Note the case and error.
    Result: not run, 2026-12-28: closed by the maintainer, tested or accepted untested (which was not recorded). Was open, 2026-12-23: Needs a real AI key; the cases cost credits.

13. **Voice fixtures**
    Do: Build the harness exe on automaton (`make harness-exe`) and copy `build\win\nutshell-it.exe` over. Set `NUTSHELL_IT_STT_KEY` to `<your OpenAI key>`. Run `-Only voice_live_dictation_fixture,voice_conversation_card_fixture`.
    Expect: Pass. The first types "check the disk space on this machine" from a synthesised WAV. The second runs a conversation through Hearing, Sending and Waiting for your approval. (Written, never parsed. Likely first fixes: `GetNewClosure()` with the `$Exe` override, the `SpeechAudioFormatInfo` overload, reading the Send button text, the mic click as `WM_COMMAND`. The conversation case does not check that the command ran.)
    If it fails: Note the case and the first error line.
    Result: not run, 2026-12-28: closed by the maintainer, tested or accepted untested (which was not recorded). Was open, 2026-12-23: Needs a real OpenAI key.

## Windows unit tests

14. **`mingw32-make wintest`**
    Do: On the Windows box run `mingw32-make wintest`.
    Expect: No failures. The tests that skip under Wine must pass here: `test_ai_nc_fire_wakes_blocked_winhttp_call`, `test_voice_ws_shutdown_wakes_receiver`, `test_voice_ws_cancel_during_handshake`, `test_voice_live_close_mid_handshake`, `test_ai_stream_ex_cancel_hang`, `test_voice_ais_quit_while_server_hangs`. The `test_chat_select_win_thinking_*` cases and `test_settings_label_win_labels_fit_column` have no recorded Windows run.
    If it fails: Note the test name and output.
    Result: pass, 2026-12-23: on v1.3.43. The runner starts as built. 386 run, 1 skipped where a real microphone is present. Two that share the clipboard fail now and then while another program on this PC holds it (test_pw_reveal_win_copy_blocked_while_revealed, test_ai_input_paste_unicode_win); nothing else fails.

15. **`mingw32-make test` and a release build**
    Do: `mingw32-make test`, then `mingw32-make clean && mingw32-make release`.
    Expect: Both finish clean with the newer gcc.
    If it fails: Note the first warning or error.
    Result: pass, 2026-12-23: Gcc 15, clean checkout: 5959 run, 0 failed, twice; the release build finished with one note from the linker about serial compilation.
