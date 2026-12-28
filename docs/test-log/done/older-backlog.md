# Older backlog: hand checks still open from PRs #85 to #103

**Status**: DONE 2026-12-28: 19 passed, 5 not run (closed by the maintainer)
**Needs**: an SSH host (a Linux host, not a network device); an AI key; the second monitor and display scales for #87; a paramiko server for #89 (`tests/manual/kbdint_server.py`; needs `python3` with paramiko on the Linux host)
**Time**: 60 minutes

These come from the "Windows hand checks never recorded as run" item in the
notes' Open list (docs/superpowers/specs/2026-09-06-ui-redesign-notes.md). The
notes give no step by step for most of them, so the lines are short. Ask the
session for steps where one says so. Test these last: they are older than
every other file here.

## PR #85: guard rails

1. **web_fetch refuses local addresses**
   Do: With Permit web fetch on, ask the assistant to fetch `http://127.0.0.1`, `http://[::1]` and `http://169.254.169.254`, then a page that redirects to one of them.
   Expect: Each is refused.
   If it fails: Note the address and what happened.
   Result: pass, 2026-12-23: Asked for 127.0.0.1, [::1], 169.254.169.254 and localhost: each refused as "a local or private network address", and nothing reached my page. A redirect to a private address is proved by test_web_fetch_refuses_internal_at_later_hop (tests/test_web_fetch_guard.c).

2. **SSH to a silent port**
   Do: Connect an SSH profile to a port where nothing answers the handshake (steps for a silent port: ask the session).
   Expect: It fails after about 15 seconds with the stage named.
   If it fails: Note the time and message.
   Result: pass, 2026-12-23: A silent port: Connection Error after about 15 s, "Timed out after 15 s waiting for 127.0.0.1... during the SSH handshake."

3. **Clear-text URL warning**
   Do: Use a Custom provider with an `http://` Base URL.
   Expect: A warning that the URL is not encrypted.
   If it fails: Screenshot.
   Result: pass, 2026-12-23: An http:// Base URL to another machine shows "Not encrypted: your API key and terminal text cross the network in plain text." https and 127.0.0.1 show no warning.

4. **The "quoted, not run" chip**
   Do: Ask the assistant to show an `[EXEC]` command inside a code block.
   Expect: It is shown with a "quoted, not run" chip and not run.
   If it fails: Screenshot.
   Result: pass, 2026-12-23: An [EXEC] command in a code block stays as text, with a row "quoted, not run: touch /tmp/never-run-me". The file was not made.

## PR #86: AI chat split

5. **A real session**
   Do: Connect, send a message that streams, paste an image, and run one approved command.
   Expect: All four work. (Likely covered by the v1.2.77 Kimi test, not recorded as such.)
   If it fails: Note which step.
   Result: pass, 2026-12-23: Real SSH session with a stand-in provider: streaming, a pasted image sent with text, and a command that waited for Run and then ran. An image with no text cannot be sent: Faults 6.

## PR #87: About, version, build

6. **About at 125 % and 200 % and after a DPI change**
   Do: Open Help > About at 125 % and 200 %, and again after changing the scale while Nutshell is open.
   Expect: Text fits and shows a real zlib version.
   If it fails: Screenshot.
   Result: pass, 2026-12-23: Test build at 125% and 200%, and real exe at 150% then reopened at 100%: all text fits, "zlib 1.4" shown. Moving About while it is open leaves it the wrong size: Faults 7.

7. **`-v` prints two lines**
   Do: `.\nutshell.exe -v`
   Expect: Two lines.
   If it fails: Note the output.
   Result: pass, 2026-12-23: -v prints the version line and the libraries line.

8. **`mingw32-make test` twice**
   Do: Run `mingw32-make test` twice in a row on the Windows box.
   Expect: Both pass. The harness case `cli_version_redirect_file` is also listed unrun (see `harness.md`).
   If it fails: Note the failure.
   Result: pass, 2026-12-23: Make test twice in a row: 5959 run, 0 failed both times. cli_version_redirect_file passes.

## PR #88: data block and cache control

9. **Data block at a loopback listener**
   Do: (steps not recorded; ask the session). The notes say the data block must be seen at a loopback listener.
   Expect: Not recorded.
   If it fails: Not recorded.
   Result: pass, 2026-12-23: At a loopback server: terminal text sits in the last user message inside a labelled block, never in the system message; the marker is new for each send, continue and retry.

10. **Anthropic `cache_control` returns 200**
    Do: Send a message with the Anthropic provider and a real key.
    Expect: A normal reply, no HTTP error.
    If it fails: Note the message.
    Result: not run, 2026-12-28: closed by the maintainer, tested or accepted untested (which was not recorded). Was open, 2026-12-23: Needs a real Anthropic key: send one message with the Anthropic provider and see a normal reply. test_ai_body_frame_cache_control_anthropic_only proves only what is sent.

11. **Sensitive cards at Read**
    Do: Set the ceiling to Read. Ask the assistant to run a sensitive command (for example reading shell history).
    Expect: It still asks first.
    If it fails: Note what happened.
    Result: pass, 2026-12-23: Level Read with Auto-approve on: "cat ~/.bash_history" got a card saying "reads shell history" and waited; "ls -d /tmp" ran by itself.

## PR #89: keyboard-interactive login

12. **Hand tests against the test server**
    Do: Run `tests/manual/kbdint_server.py` on a Linux host and connect to it with a profile (the spec's hand tests: ask the session).
    Expect: Each server prompt is shown and answered as the spec says.
    If it fails: Note the prompt and what happened.
    Result: not run, 2026-12-28: closed by the maintainer, tested or accepted untested (which was not recorded). Was open, 2026-12-23: Needs paramiko for the test server. Pure logic is covered by tests/test_ssh_kbd.c, but not the prompts on screen. Shortest way: run tests/manual/kbdint_server.py on a Linux host that has paramiko and log in.

## PR #92: themes

13. **Four-theme gallery judgement**
    Do: Run `.\nutshell.exe --ui-demo=all` on each of the four themes (`--theme "<name>"`).
    Expect: Moss & Mist's deep-sage accent and the light-theme indicator greens look right to you.
    If it fails: Screenshot and theme name.
    Result: not run, 2026-12-28: closed by the maintainer, tested or accepted untested (which was not recorded). Was open, 2026-12-23: part run. --ui-demo=all on four themes: I saw nothing out of place at the top of the panel. Left: a person's taste on the sage accent and the greens.

## PR #93: Settings

14. **The spec's 13-item checklist**
    Do: (steps not recorded here; the list is in the PR #93 spec: ask the session).
    Expect: All items pass.
    If it fails: Note the item.
    Result: not run, 2026-12-28: closed by the maintainer, tested or accepted untested (which was not recorded). Was open, 2026-12-23: part run. The list is in the spec 2026-11-05-settings-help-design.md. Pass: 2, 3, 4 (one Settings window, the same one), 8, 10, 11, 12 (a new tab adds 0.7 MB at 100 lines and at 50,000; the full history takes 165 MB and then stays there). Out of date since the v1.3.35 page rebuild: 9 and 13 (window 896 x 629 at 100%, and two pages scroll). Left for a person: how the hover tips look (1, 6, 7) and Narrator (5).

## PR #94: AI panel and run_command

15. **v1.2.82 on screen**
    Do: Look at the AI panel title, the fold anchor and the row heights, then change the display scale.
    Expect: Rows keep sensible heights after the scale change.
    If it fails: Screenshot.
    Result: pass, 2026-12-23: Real exe, panel moved 150% to 100% and back: buttons 41, 27, 41 px, input box 60, 40, 60 px, chat rows in proportion.

16. **Retry, New Chat, undock and redock**
    Do: Use Retry on a failed reply, New Chat, Undock AI Assist and redock.
    Expect: Each works and the conversation survives.
    If it fails: Note which.
    Result: pass, 2026-12-23: A stand-in stalled mid-reply: "Stalled - no response [Retry]" showed after 30 s, and a click sent the question again. New Chat, undock and redock work. Undocking during a reply lost that reply; from v1.3.43 the reply goes on.

17. **An error ending**
    Do: Cause a reply to end with an error (wrong model name).
    Expect: The reply ends with a clear error.
    If it fails: Screenshot.
    Result: pass, 2026-12-23: Stand-in answering 404: the reply ends with "HTTP 404: ... The model no-such-model does not exist", and the next message works.

18. **`cls` and `Clear-Host` capture**
    Do: Run `cls` in the local PowerShell shell and `clear` on the Linux host, then ask the assistant what is on screen.
    Expect: It sees the cleared screen.
    If it fails: Note what it saw.
    Result: pass, 2026-12-23: After cls and Clear-Host in PowerShell and clear over SSH, the request holds only the prompt; the earlier text was there before and is gone.

19. **`--ui-demo=tool`**
    Do: `.\nutshell.exe --ui-demo=tool`
    Expect: The demo window shows the tool row.
    If it fails: Screenshot.
    Result: pass, 2026-12-23: Four themes: the tool rows show and read well.

## PR #96 and #101: Thinking row

20. **Extended mode**
    Do: Run `.\nutshell.exe --ui-demo=thinking-extended` on the four themes. Then with a real reasoning model watch a reply stream.
    Expect: A box of 25 lines that follows the tail. A click cycles collapsed, compact, extended, open. Settings > AI Assistant > Behaviour > Thinking display "Always extended" persists after a restart.
    If it fails: Screenshot.
    Result: not run, 2026-12-28: closed by the maintainer, tested or accepted untested (which was not recorded). Was open, 2026-12-23: part run. Demo on four themes; clicks go collapsed, 4 lines, 25 lines at the end of the text, all, collapsed. The setting survives a restart (tried with "Always open"). Left: watching a real reasoning model stream.

21. **Reading in place**
    Do: Scroll up while a reply completes under Automatic.
    Expect: The text you are reading stays in place.
    If it fails: Note the jump.
    Result: pass, 2026-12-23: Scrolled up at word 296 of a stand-in reply that ran to the end: not one pixel of the text being read moved.

22. **All four modes**
    Do: `--ui-demo=thinking`, `thinking-compact`, `thinking-open` on four themes. Click to cycle. Change it, restart, undock and redock.
    Expect: Mode survives restart and undock. Settings > Automatic resets it. (The maintainer reported #96 fine on 2026-11-13; run again only if you want it itemised.)
    If it fails: Screenshot.
    Result: pass, 2026-12-23: on v1.3.43. The Thinking row, its mode and its text now survive undocking and redocking.

## PR #103: help text

23. **Search Engine help tip**
    Do: In Settings > AI Assistant > Web Access hover the Search Engine row.
    Expect: The tip does not say Gemini and Custom get no tools. It says they get them with "Commands as tool calls" On.
    If it fails: Screenshot.
    Result: pass, 2026-12-23: The Search Engine tip says "Gemini and custom providers get tools only with Commands as tool calls set to On".

## All

24. **Gallery**
    Do: `.\nutshell.exe --ui-demo=all` on the four themes.
    Expect: Every panel state looks right. (The `ui_gallery` harness case does the same, 20 states x 4 themes: see `harness.md`.)
    If it fails: Screenshot and theme.
    Result: pass, 2026-12-23: Harness case ui_gallery.

## Not in these checks

The notes' Open list also records Windows-box builds for several PRs (`mingw32-make test`, `mingw32-make wintest`, `mingw32-make clean && mingw32-make release`). Those are in the files above.
