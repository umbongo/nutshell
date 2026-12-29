# Test coverage gaps, 2026-12-29

An audit of the tests at v1.3.56 (`4750ac7a`), asked for by the maintainer: "check if there are
any gaps in the tests. i want to make sure this app is reliable." Nothing in `src/` or `tests/`
is changed. The ranking comes first so that the maintainer can choose what gets written.

**In short.** The logic in `src/core` is well tested: 97% of its lines run, and most faults put
into it by hand were caught. The code that joins that logic to a real server, a real window and a
real disk is not. The SSH transport is almost never run by an automated test, 58% of `src/ui`
is in no test program, and no CI job builds or tests the Windows app. Ten of 20 hand-made faults
went unnoticed by `make test`: six in the SSH transport, three in saving and recovering the
config, one in the Windows password encryption. Three bugs were found (section 3).

**Since then**, on the same branch: the three bugs are fixed, gaps 7 and 8 are closed, gap 1 is
closed but for the sign-in on the connection thread and a real handshake, gaps 3 and 5 are closed,
and gaps 4 and 6 but for what they name. What is closed says so where it stands below; everything
else is as it was measured.

## 1. What was measured, and how

Run in copies made with `git archive HEAD`, with gcc 16.2 on Windows 11. From Git Bash,
`NUTSHELL_DIR` naming the copy:

- Native: `mmake.cmd -j2 test SAN_FLAGS=--coverage TEST_OBJ_DIR=build/cov TEST_TARGET=build/test_runner_cov.exe`
- Wintest: `mmake.cmd wintest WIN_TEST_CC="x86_64-w64-mingw32-gcc --coverage" WIN_TEST_TARGET=build/win/test_runner_cov.exe`
- Then `gcov --json-format` on each object, summed per source file.
- Faults: one edit in a copy, `make test`, restore. 20 that compiled, all listed in section 5.

| Suite | Result | Lines | Branches |
| --- | --- | --- | --- |
| `make test` (no `src/ui`, no `main.c`) | 5,984 run, 0 failed, 4 skipped; 5 runs alike | 96.2% of 34,751 | 81.3% of 39,332 |
| `make wintest`, its `src/ui` files only | 413 run, 1 skipped; 3 runs, 1 failure (section 4) | 80.0% of 12,081 | 57.9% of 9,206 |

Branch figures are gcov's and count some branches no input can take. Not run: the integration
harness (it needs a live SSH host), selftest-wine, the fuzzers and the sanitizers (Linux). What
they cover was read from their sources.

## 2. Per module

Native, by folder, then every file under 90% of lines or 65% of branches:

| Module | Lines | Branches | Note |
| --- | --- | --- | --- |
| `src/core` | 97.1% | 81.9% | |
| `src/config` | 90.1% | 79.4% | 94.6% / 84.0% for `loader.c` |
| `src/term` | 89.9% | 75.8% | 98% or more of `buffer.c` and `parser.c` |
| `src/crypto` | 76.2% | 53.6% | |
| `config/ssh_io.c` | **2.7%** | 1.8% | the SSH poll, write, resize and close. Now 100% / 79.2% |
| `crypto/crypto_dpapi.c` | **10.9%** | 4.8% | tests use a stand-in; the Windows calls never run |
| `term/ssh_channel.c` | **14.3%** | 21.4% | now 100% / 82.1% |
| `term/ssh_session.c` | **32.6%** | 23.8% | receive callback, keepalive, all sign-in calls: 0. Now 92.7% / 70.1% |
| `core/winhttp_open.c` | 41.7% | 50.0% | the rest runs in wintest |
| `term/ssh_pty.c` | 48.3% | 36.4% | now 100% / 77.3% |
| `core/app_font.c` | 69.7% | 75.8% | |
| `core/xmalloc.c` | 75.0% | 31.2% | the out-of-memory `abort()` |
| `core/chat_activity.c` | 85.7% | 63.6% | |
| `core/paste_filter.c` | 88.0% | 74.2% | |
| `core/ai_tools.c` | 89.6% | 62.4% | |
| `term/knownhosts.c` | 89.8% | 67.1% | write faults are tested |
| `core/dlog_sys.c` | 90.6% | 55.6% | the crash handler never runs |
| `crypto/crypto.c` | 92.3% | 63.5% | |

`src/ui` files that wintest links:

| File | Lines | Branches | Not run |
| --- | --- | --- | --- |
| `ns_font.c`, `ns_draw.c`, `ns_slider.c` | 52 to 64% | 33 to 44% | |
| `voice_audio_win.c` | 69.5% | 48.4% | recording, on a PC with a microphone |
| `chat_listview.c` | 71.7% | 53.9% | |
| `ai_http_win.c` | 75.7% | 60.9% | `ai_http_post_stream`, used for every chat reply |
| `telnet_io.c` | 76.4% | 50.7% | resize, password request, negotiation write |
| `local_pty.c` | 77.6% | 50.8% | failures to open |
| `admin_pty.c` | 85.2% | 59.5% | |
| `renderer.c` | 86.3% | 58.7% | |
| the other 27 | 78 to 100% | 48 to 89% | |

`src/ui` files in no automated test program, 30,253 of 51,888 source lines: `window.c` (8,181),
`settings.c` (5,408), `ai_chat.c` (3,496), `ai_chat_dispatch.c` (1,799), `session_manager.c`,
`voice_win.c`, `tabs.c`, `ai_chat_stream.c`, `ai_chat_view.c`, `ai_chat_send.c`,
`ai_chat_voice.c`, `help_guide.c`, `cmd_detail_dlg.c`, `paste_dlg.c`, `ai_chat_status.c`,
`cheatsheet_dlg.c`, `settings_vlist.c`, `ai_chat_input.c`, `ai_chat_undo.c`, `dll_hook_win.c`,
`gdip_png.c`. Only the harness, run by hand, exercises these. Since then the nine `ai_chat*.c` files
are linked into wintest, where `tests/test_ai_panel_win.c` drives the real panel.

## 3. Bugs found

Bugs 1 and 2 were shown by calling the app's own functions from a scratch program. None was
seen in the running app: the attempt to drive the real exe against a loopback listener did not
start (Windows refused the launch) and was not repeated. All three are fixed since, and so are four
more, found while gaps 1, 3 and 5 were closed.

**Bug 1. A reconnected tab keeps the dead program's screen modes.** `on_status_click()`
(`window.c:3498`) and `session_close_io()` reset the mouse, the title and the parser, but not the
rest. `term_reset_modes()` is called only from Edit > Reset Terminal Modes. The scratch program
sent what a full-screen program such as vim may set (alternate screen, application cursor keys,
bracketed paste, hidden cursor, a scroll region, reverse video), then the reconnect calls in
`window.c`'s order, then 100 lines from the "new shell":

    alt_screen=1 app_cursor=1 bracketed_paste=1 cursor_visible=0 region=0..4 reverse=4 lines 24 -> 24

For the user: a connection lost inside vim, less or htop comes back with no scrollback, perhaps
no cursor and output confined to part of the window, and the assistant told that a full-screen
program is running. The menu item clears it. The reconnect check of 2026-12-05
(`done/v1.3.11-mouse-reporting.md` 14) looked at mouse bytes only.

**Closed** (`e6f16526`): reconnecting goes through `term_begin_connection()`; the `test_reconnect_*`
and `test_disconnect_*` tests (`tests/test_term_reconnect.c`).

**Bug 2. Escape sequences split between two reads leave rubbish in the session log.**
`ansi_strip()` (`string_utils.c`) starts afresh on every call, and the three `log_chunk()`
helpers (`ssh_io.c`, `telnet_session.c`, `local_pty.c`) call it once per read of up to 4,096
bytes. Through `tn_session_rx()` with a real log file, the text `red ok end`, with one colour code
and one title split, was logged as below. The SSH and local shell helpers are the same code, read
and not run.

    1mred ok tleend

Any long coloured output can hit this. The screen is right; only the log is wrong.

**Closed** by `test_session_log_split_at_every_byte` (`tests/test_session_log.c`); the same rubbish from
`ESC ( B` and from DCS, APC, PM and SOS by `test_ansi_strip_intermediate_escapes` and
`test_ansi_strip_string_sequences`.

**Bug 3, shown by logic only. Waking the PC can close a healthy SSH session.** The poll loop
closes a session with "[Connection timed out]" when no byte has arrived for 90 s
(`window.c:6328`), by `GetTickCount()`, which also counts time asleep. If nothing is waiting to
be read on the first tick after a longer sleep, the session is closed without waiting for the
keepalive that the same tick sends. With a two-minute gap the 90 s check says close; the
newer unanswered-input check, which allows for "sleep, a blocked UI thread", says wait. Not tried
with a real sleep, where the network adapter may have dropped the connection anyway.

**Closed** (`04d855b2`): after a gap in the polls the link gets a fresh 30 s chance
(`src/core/link_watch.c`); the `test_link_watch_*` tests. Still not tried with a real sleep. The
same false close came from setting the PC's clock back by more than about a minute: libssh2 times its
keepalives by that clock and sends none until it has caught up. **Closed** too: while libssh2 reports a
wait longer than the interval, silence is not counted (`test_link_watch_clock_set_back`,
`test_link_watch_clock_set_back_and_sleep`, `test_input_stall_held_neither_warns_nor_closes`). In that
time a dead link is left to TCP's own keepalive, which does not use the PC's clock. The decision, the
once-a-second rhythm and what it does to both silence checks are one function,
`link_watch_keepalive()`, tested on a fake clock (`test_link_watch_keepalive_call`,
`test_link_watch_clock_set_back_after_typing`), and the libssh2 call behind it against the scripted
libssh2. **Untested:** the poll loop's one call of it in `src/ui/window.c` (that it is made, after both
checks and before the 90 s one is acted on; the loop runs in no test), and what the real libssh2 reports
on a PC whose clock is set back, which was read in its source.

**Bug 4. Closing a tab whose server is still there leaked libssh2's whole session**, its keys and
buffers included. An interactive session does not block, and there `libssh2_session_free()` frees
nothing and returns EAGAIN while an open channel waits for the server's own close, which cannot have
come in the same instant; the result was ignored and the pointer dropped. Read in the source of
libssh2 1.11.1 (`session_free()`, `_libssh2_channel_free()`) and shown with the scripted server, which
follows that rule; not measured against a real server.

**Closed** by ending the connection before the free (`ssh_session_free()`), so that libssh2 stops
waiting: `test_ssh_close_live_tab_releases_the_session`.

**Bug 5. A command the session refused did not stop the ones after it.** When the write of an
approved command failed, or the command held a character that is never sent, it was still counted as
typed: the next command of the batch followed at the next prompt, and the assistant was told that
the first had run. Shown in the real panel with a session that refuses one write.

**Closed** (`26447596`): the batch ends there and the refused command reads "not run".
`test_dispatch_refused_command_reads_not_run`, `test_ai_panel_refused_command_ends_the_queue`. At first
a `run_command` batch was then answered "session ended", in a session that was still there, and the
assistant got no turn; it now says what was refused and goes on
(`test_runcmd_results_refused_command`, `test_ai_panel_refused_run_command_goes_on`). A write refused
because the link has just died is told apart (`SessionIo.dead`) and ends as an ended session, with no
request for a `run_command` card: `test_dispatch_dead_link_is_no_refusal`,
`test_ssh_tx_link_dies_under_a_command`, `test_telnet_io_win_reset_under_a_command`,
`test_ai_panel_link_dies_under_a_command`, `test_ai_panel_run_on_a_dead_link`. For a local shell only the
live side and the administrator helper's end are tested, not a broken input pipe.

**Bug 6. A queue went on in a reconnected session.** The dispatcher looks for a lost session on its
250 ms tick. A local shell that ends and is started again between two ticks was never seen as lost,
and the rest of the batch was typed into the new shell, with its new folder and new state. Shown in
the real panel.

**Closed for the running batch only** by `9c4080ef`, which noted the loss of the session on screen. A
second approved card behind the running one, a card approved in a tab in the background, one approved
while nothing was connected, and a reply that Auto-approve took after the reconnect still ran in the new
connection. **Closed** now: every transport carries a number (`SessionIo.conn`), an approval keeps the
number it was given for, and the dispatcher types a command only where the two agree, so no path has to
report a loss. Approved cards of an ended connection end as "not run" when the connection ends, or, in a
background tab, when the tab is shown. A card nobody has decided stays and runs in the connection of its
Run. `test_dispatch_reconnect_between_ticks_ends_the_batch`,
`test_dispatch_sends_only_to_the_connection_of_the_approval`, `test_cmd_batch_lapsed`,
`test_ai_panel_quick_reconnect_ends_the_queue`, `test_ai_panel_reconnect_*`,
`test_ai_panel_run_in_the_gap_is_not_for_the_next_connection`,
`test_ai_panel_replaced_transport_gets_nothing`, `test_ai_panel_auto_approve_asks_after_a_reconnect`.
The request Nutshell sends by itself after a batch speaks for the connection that batch ran in, not for
the one attached by then; only a request the user starts (a message, Retry) speaks for that one:
`test_ai_panel_follow_up_vouches_for_its_own_connection`,
`test_ai_panel_a_click_vouches_for_the_new_connection`.

**Bug 7. A config save was not flushed to the disk before the rename.** The rename can reach the disk
first; a power cut right after a save then leaves an empty or half-written file under the real name.
Read in the code (`knownhosts.c` flushes for this reason); no power was cut.

**Closed** (`60acab7f`): `config_save()` flushes, and gives up the save when that fails.
`test_config_save_reaches_the_disk_before_the_rename`.

## 4. The suite itself

1. **No CI job compiles or runs the Windows app.** All jobs are Ubuntu. `make wintest`, the
   harness and selftest-wine run only when someone runs them, and a pull request that breaks
   the Windows build shows green. A Windows job that builds the exe and runs wintest is the
   cheapest large gain here (M). Whether the speech, clipboard and window tests pass on a
   hosted runner is not known.
   **Done** (`995693de`): `.github/workflows/windows.yml`. No run of it had been seen when this was written.
2. **`test_voice_tts_speed_sets_rate_wine` depends on the PC's load.** It needs real speech at 70%
   to take over 1.5 times as long as at 195% (`test_voice_tts_win.c:366`). It failed in the
   first of three runs (8,047 and 11,969 ms), with other builds running; the others gave 8,031
   and 14,359, and 2,453 and 6,281. The rate itself is asserted exactly beside it, so the timing
   check could go (S). **Done** (`400a1939`): it is gone.
3. **Wintest's "1 skipped" is really 13.** Twelve `SKIP:` lines came from tests that count as passed,
   because this PC has a microphone, a speaker and a Windows voice. Eight are recording tests, which
   run only on a machine with no microphone. They should count as skipped (S). **Done** (`400a1939`).
4. **`test_ssh_handshake_timeout_silent_server` cannot fail on Windows:** its body is inside
   `#ifndef _WIN32`. It does run in CI. What the user is told, and that the connection is given up,
   is now checked on Windows too, with a scripted result: `test_ssh_connect_handshake_fails`.
5. **`test_local_pty_records_fullscreen_modes` asserts nothing:** it prints a recording, or passes
   without doing anything where `edit.exe` is missing. **Done** (`400a1939`): it asserts that the
   alternate screen comes and goes, and is a skip without `edit.exe`.
6. **A hang stops `make test` for good on a PC.** One hand-made fault (a worker freed early) spun
   for five minutes until it was stopped. CI jobs have time limits; the runner has none (S).
   **Done** (`e5c04b98`): 300 s for each test, and the hung test is named.
7. The four native skips: three need a captured Mistral reply that is not in the repository (also
   skipped in CI, already accepted in PR #120), and one is covered by wintest.

No test is unregistered: each of the 6,374 test functions found is called. The native suite showed
no flakiness.

## 5. Hand-made faults

| Fault | Noticed by `make test` |
| --- | --- |
| "Nothing to read yet" on the socket treated as fatal | **no** (closed: `test_ssh_recv_callback_contract`; in the poll, `test_ssh_rx_nothing_yet_is_not_an_error`) |
| The server closing the session is never reported | **no** (closed: `test_ssh_rx_end_is_reported`) |
| SSH read errors ignored | **no** (closed: `test_ssh_rx_lost_connection_is_reported`) |
| SSH error output (stderr) dropped | **no** (closed: `test_ssh_rx_stderr_is_shown`) |
| Dead-channel flag not kept | **no** (closed: `test_ssh_tx_dead_channel_stays_dead`) |
| Window size refused once is never sent again | **no** (closed: `test_ssh_resize_last_one_wins`, `test_ssh_resize_failed_is_still_owed`) |
| Config write failure (disk full) ignored, old file replaced | **no** (closed: `test_config_save_disk_full_while_writing`, `test_config_save_disk_full_on_close`) |
| Config rename failure ignored | **no** (closed: `test_config_save_rename_refused`) |
| Damaged config could not be backed up, treated as if it was | **no** (closed: `test_config_load_backup_refused_keeps_the_file`) |
| Decrypted password longer than its buffer accepted (up to 4,096 bytes over) | **no** (closed: `test_dpapi_win_small_buffer_takes_nothing`, wintest) |
| "Try again" from the SSH send treated as dead | yes |
| Send queue limit off by one | yes |
| Local shell ring: no space check | yes |
| 90 s limit off by one | yes |
| Changed host key treated as new | yes, 4 or more tests |
| Auto-approve runs any level | yes, 3 or more tests |
| Wait for an unclear prompt inverted | yes |
| Stale connection prompt accepted | yes |
| Connection worker freed early | yes, as a hang |
| Reset Terminal Modes forgets bracketed paste | yes |

Afterwards 58 faults, the six SSH ones among them, were put into the four transport files one at a time
in a copy. Each fails at least one test of `tests/test_ssh_transport.c` or `tests/test_ssh_signin.c`,
and every test there fails for at least one of them. The same was done for gaps 3 to 5: 32 faults in
`cmd_dispatch.c`, 23 in the panel and the stream table, 18 in saving and backing up the config, and
seven in the real app. Each fails at least one test, and two of the stream table's only in the native suite.

## 6. Gaps, ranked

Sizes: S up to half a day, M one or two days, L more.

**1. The SSH transport against a server.** A dropped, hung or cut-off session: any of the first six
faults above. `ssh_io.c`, `ssh_channel.c`, `ssh_session.c`, `ssh_pty.c`. The tests pass NULL or an
unconnected session, and the harness checks the happy path and a killed shell, by hand.
*Test:* a loopback SSH server started by the suite (OpenSSH in CI, or a small libssh2-compatible
one), covering sign-in by password and key, output on both streams, a large paste, resize, normal
exit, reset mid-output, and a server that goes silent. *Suite:* native, in CI. **L**; a first step
that puts the libssh2 calls in `ssh_io_poll` behind a table, as `ssh_drain` already does, is **M**.

**Closed** for these four files, without a table: the native runner is linked with ld's `--wrap`, which
sends their libssh2 calls through a scripted server (`tests/fake_libssh2.c`) while a test asks for it
and to the real library otherwise. 39 tests cover reading, writing, resize, closing, connecting and
the sign-in calls, with no server and no waiting (written for Windows and Linux, run on Windows
so far). Still in no test: the order
in which the connection thread uses those calls (`conn_authenticate()` and the host key questions in
`src/ui/window_connect.c`; the plan, the prompts and the known hosts file have tests of their own),
what `window.c` does with the poll's answer, and a real handshake with real packets.

**2. Losing the connection and reconnecting.** Bugs 1 and 3 live here. `window.c` 3498 and 6138 to
6518. The harness reconnects a local shell only, after a clean exit, and has no case for a reset,
a silent network or a wake. *Test:* first a native test for one "prepare the terminal for a new
connection" function, which also fixes bug 1's shape (**S**); a gap test for the 90 s check
(**S**); then harness cases on the telnet responder that reset the link inside the alternate
screen and reconnect (**M**).

**3. The assistant's command dispatcher.** A command typed into the wrong prompt, sent twice, or
never finishing. `ai_chat_dispatch.c`: the line-clear prefix, the 5 s wait on an unclear prompt,
session end and refused writes. The policy and classifier are well tested; the code that acts on
their answer is not, and the AI harness cases need a key. *Already known:* moving the dispatcher out
of `src/ui`, and a timeout for commands that never return, are both on the Open list. *Test:*
native, with a fake session and clock. **L**, mostly the move.

**Closed.** What the dispatcher decides is now `src/core/cmd_dispatch.c`, moved with unchanged
behaviour; the panel keeps the timer, the rows and the cards. 26 native tests (`tests/test_cmd_dispatch.c`,
clock passed in) cover the prompt that is not back, password and yes/no questions, a pager, output that
looks like a prompt, the 5 s wait, Stop at each step, refused writes, reconnects, withdrawn approval,
two queues and multi-line commands. The panel tests of gap 4 run it for real. Bugs 5 and 6 came out of
it. Not changed: a command that never returns still has no timeout, and a program whose own prompt ends
in `>`, `$`, `#` or `%` still counts as a shell prompt.

**4. Closing a tab or the app while work is in flight.** A crash, a hang on exit, or lost work.
`free_session`, `on_tab_close`, `WM_DESTROY`, `ui_run`, `ai_chat_join_streams`. The reference
counts are tested; the order of teardown is not. `CLOSE-1` closes an idle live session only.
*Test:* harness cases that close the app while connecting to a silent loopback listener, close a tab
during a timed paste, and close both while a reply streams from a loopback HTTP server; assert the
exit code and time. No real host or key needed. **M**

**Closed but for the timed paste.** The wintests (`tests/test_ai_panel_win.c`) close, switch and reuse tabs,
start a New Chat and destroy the panel with a queue half run, a reply streaming, a reply already posted
and the Critical question open. Five harness cases (`tests/integration/cases/86-close-in-flight.ps1`)
close the real app, or a tab, during an SSH handshake, logged output, an AI reply and with Settings
open. Connection prompts and voice had ownership tests already (`tests/test_conn_prompt.c`,
`tests/test_voice_read_win.c`, `tests/test_voice_conv_win.c`). Still in no test: a tab closed during a
timed paste (it needs the clipboard), and the app closed while it listens or speaks. Closing during a
handshake with a server that says nothing takes the full 3 s the app allows for it.

**5. Saving the config when the disk or folder refuses.** Lost profiles and passwords.
`config_save` and `config_backup_unparseable_file` in `loader.c`. *Already known* (v1.2.15 review
follow-ups), but the last config faults in section 5 show the cost: each error path can be removed
unnoticed. Two more points: `window.c:5849` ignores a failed save, and `config_save` does
not flush the file to disk before the rename, as `knownhosts.c` does. *Test:* native fault
injection, as `test_kh_add_atomic_faults`. **S**. Should wait for the `loader.c` split.

**Closed** by the eight tests of `tests/test_config_save_faults.c`: the C library calls fail through ld's
`--wrap`, so `src/` has no seam. The missing flush was bug 7. A failed save is still ignored where the
thinking mode is clicked in the AI panel, and only logged where a typed password is saved (`window.c`).

**6. The assistant's streaming request.** A reply that hangs, is cut off without a word, or cannot
be stopped. `ai_http_post_stream` (never run) and `ai_chat_stream.c`. The speech variant of the same
function is tested, but not with chat's own settings: a 5-minute receive timeout, and redirects
followed. Whether a chat request should follow a redirect while carrying the API key is worth a
decision; the speech requests refuse to. *Test:* wintest, with the loopback server
already in `tests/http_loopback_win.c`: whole reply, cut-off reply, HTTP error, stop mid-reply, redirect.
**S** for the request, **M** with the stream thread.

**The request is closed** (`32e0e60b`, `193290ed`) by the `test_ai_http_chat_*` tests in wintest
(`tests/test_ai_http_chat_win.c`): no request that carries a key follows a redirect any more. The
stream thread, `ai_chat_stream.c`, runs in the panel tests of gap 4 (a whole reply, one that hangs, one
that is stopped); its tool loop is still in no test.

**7. Windows password encryption.** Saved passwords and API keys that cannot be read back.
`crypto_dpapi.c`: tests use a stand-in. *Test:* native on Windows or wintest: round trip, damaged
blob, buffer too small. **S**

**Closed** by the four `test_dpapi_win_*` tests in wintest (`tests/test_crypto_dpapi_win.c`).

**8. The session log.** Bug 2, and a full disk: `fwrite` and `fflush` results are ignored in all
three `log_chunk()` copies, so logging stops without a word. *Test:* native, one shared helper fed
every split point of a sample, and a failing file. **S**

**Closed** by `test_session_log_split_at_every_byte` and `test_session_log_write_failure_is_reported_once`.
The user is told once per log (`9bb84912`): `test_session_log_notice_due_once_per_log`.

**9. A telnet link that dies silently.** The tab stays "connected" for ever: `telnet_io.c` sets no
TCP keepalive and has no silence limit, so only typing reveals it. *Test:* wintest can show that
keepalive is set once it is decided; a silent peer needs a decision first. **S**

**10. Long sessions and many tabs.** Handles, GDI objects or memory growing until the app fails.
The leak checker runs in CI on native code only, so nothing watches `src/ui`. *Test:* a harness case
that opens and closes 50 local tabs and compares handle, GDI and memory counts before and after. **M**

**11. Moving between screens of different DPI.** Wrong grid or stale fonts. `WM_DPICHANGED`
(`window.c:7295`) rebuilds the renderer and has no test; the Settings layout
and the message list do. *Test:* a harness case that sends the
message with a new DPI and compares the reported grid. **S**

Also known and still untested: `local_pty_write` blocking the UI thread, a resize during the
connect, and host-key prompts and sign-in kinds on the real exe (harness batch B).

## 7. Well covered

- **What the assistant may run.** Classifier, policy, approval cards and run log, with a fuzzer on the
  classifier. (Rules for commands that expose secrets are changing on another branch.)
- **Terminal emulation.** Parser and buffer at 98% of lines, with a fuzzer and sanitizers in CI.
- **Host keys.** Mismatch, old formats, locking and write faults.
- **The decision logic taken out of the UI**: send queue, drain, resize state, unanswered input,
  sign-in plan, connection prompt, worker lifetime. The faults put into the queue, the drain, the
  prompt and the worker lifetime were caught.
- **Parsers of outside data**: JSON, streamed replies, WAV, telnet options.
- **Local shell and telnet transports** at a basic level, in wintest and with loopback harness cases.
- **Loading old and damaged configs**, apart from the failed backup in gap 5.

## 8. Suggested order

The Windows CI job (section 4, item 1); then the small ones that each guard data or a bug found
here: gaps 2 (first two tests), 5, 7 and 8; then 4 and 6; then the two large ones, 1 and 3. All of these
are done but for what each entry names; the harness cases of 2 and gaps 9 to 11 are left.
