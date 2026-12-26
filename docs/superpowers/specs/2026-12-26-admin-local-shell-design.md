# A local shell run as administrator

**Status**: approved 2026-12-26 (the user picked the two-key switch from five
mockups, and asked for an "Admin" label in the session list)

## What the user sees

- **Session Manager, Type Local shell**: a "Run as:" row under Name with two
  keys, **Normal** and **Administrator** (a shield). The chosen one is latched
  in the accent colour. New sessions start on Normal.
- The choice is part of the session: Save, "save as new", rename, double-click,
  `-sn` and connecting at startup all keep it.
- In the session list an administrator session has a small shield and the word
  **Admin** at the right end of its row.
- Its **tab** shows a shield before the title, and the tooltip says it runs as
  administrator.
- Windows asks for permission each time such a tab opens or reconnects. Until
  that is answered the tab is connecting; the window stays usable. **No** leaves
  a line saying so and a disconnected tab, which can be reconnected.
- Nothing asks when Nutshell itself already runs as administrator. Every local
  tab then has the shield and starts with Auto-approve off, also a Normal one.
- **Auto-approve starts off** in an administrator tab, whatever the default in
  Settings is. It can be turned on for that tab.

## How

Windows cannot raise a running process, and only the shell should be raised. So
Nutshell starts its own exe a second time through `ShellExecuteEx` with the verb
`runas` (`nutshell.exe --admin-shell <pipe id> <pid> <cols> <rows> "<shell>"`).
That process, the helper, has no window. It opens the shell with the same
`local_pty` code as any other local shell and passes bytes between it and one
named pipe that the tab owns. The shell's command is on the helper's command
line as a full path, so "Show more details" in the Windows prompt shows what will
run. No extra file.

| File | What |
|---|---|
| `src/core/admin_shell.c` | the helper's command line, the frames on the pipe (tested natively) |
| `src/ui/admin_pty.c` | both ends: the tab's (pipe, `runas`, one thread, a `SessionIo`) and the helper's loop |
| `src/ui/ns_check.c` | paints the two keys, which are ordinary radio buttons |

Frames are `[type][length, 4 bytes][payload]`, at most 16 KB: input and resize
to the helper; ready (what shell it is), output, exit and error to the tab. A
length over the limit or an unknown type ends the connection.

The tab resolves the shell itself first, so a wrong shell command is reported
before Windows asks for anything, and passes the full path on: the helper refuses
a command that does not start with one, and never searches. Its ready frame says which shell runs and how the AI's platform is locked; a value the tab
does not know is read as the strict lock.

## Who can use the pipe

- The name holds 128 random bits. The pipe is created with
  `FILE_FLAG_FIRST_PIPE_INSTANCE`, one instance, no remote clients, and an ACL
  for the current user and Administrators (the prompt may be answered with
  another account).
- The tab accepts only the process it started (`GetNamedPipeClientProcessId`);
  anything else is disconnected and the wait goes on.
- The helper goes on only when the pipe's other end is the process named on its
  command line and runs the same exe file as itself. With another account's rights it
  needs the debug privilege for that check, on for that one call. It opens the pipe with
  `SECURITY_IDENTIFICATION`, so the other end cannot borrow its rights.
- When either end goes away the other notices the broken pipe: the helper closes
  the shell and ends, the tab says the connection is closed.

**Known limit.** Nutshell's window has normal rights, so another program of the
same user can type into it, and so into an administrator tab. `sudo` for Windows
has the same limit in its inline mode. The user was told, and chose the tab over
a separate raised window.

## Testing

Raising needs a person, so the launch is a function the tests replace: the
Windows harness starts the helper without `runas` and runs the whole path, the
checks included. The harness exe (never the release one) reads
`NUTSHELL_ADMIN_SEAM` for the same, and `make release` fails if that is in the
shipped exe. The real prompt is a line in `docs/test-log/your-checks.md`.
