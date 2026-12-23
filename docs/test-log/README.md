# Windows test log

This folder lists what still has to be tested by hand on Windows. The exe is
built on Linux (`automaton`). The last build run on Windows is v1.3.11
(2026-12-05), for its own mouse checks only; older builds' logs remain open.
Wine runs the automated tests there, but it cannot show a real microphone,
real speakers, the Windows 11 title bar, sound, DPI changes or a real
provider.

When the maintainer says "I'm ready to test", a Claude session reads these
files and walks through them one group at a time. Each check should take a
minute or two and be judged by eye or ear.

## One file per build

A code pull request adds one file here, named `vX.Y.Z-<topic>.md`, for the
checks only a person on Windows can make. Only what no automated suite
(`make test`, `wintest`, `selftest-wine`, the hosted checks) can reach goes
in: what Wine does not show (Win32 windows and dialogs, DPI, the title bar,
sound, audio devices, speech, cancelling a blocked WinHTTP call), a real
server, device or provider, and how something looks and feels (maintainer,
2026-12-05: "I dont want to run manual tests if i can avoid it"). A change
the automated tests cover exactly adds no file; its pull request says so.
Docs-only pull requests add nothing.

Each file starts like this:

```
# vX.Y.Z: topic (PR #N)

**Status**: NOT RUN
**Needs**: what must be at hand
**Time**: rough minutes
```

Then come groups (`## Group name`) of numbered checks. Numbers run through the
whole file. Each check has four lines:

- **Do**: the exact steps, in order.
- **Expect**: what you should see or hear.
- **If it fails**: what to note down.
- **Result**: empty until the check is run.

## Order to test in

One exe carries everything, so test the newest build first and work back.

1. Start with the file of the highest version, then the next one down.
2. Within a file, the checks that can lose work or data come first (a
   recording or a conversation that ends and drops words, a notice that hides
   behind another window). Cosmetic checks come later.
3. Voice goes last. It needs a microphone, headphones and provider keys, so
   it takes the longest to set up.
4. `older-backlog.md` and `harness.md` come after everything else.

## Getting the build

```
cd C:\tom_lapster_local\nutshell
Invoke-WebRequest https://github.com/umbongo/nutshell/raw/main/build/win/nutshell.exe -OutFile .\nutshell.exe
.\nutshell.exe -v
```

Check that `-v` prints the version the file under test names (or a newer one).
An old copy in OneDrive or elsewhere can be stale.

## Recording results

The session fills in each check's `Result:` line with `pass` or `fail`, what
was seen, and the date (for example `pass, 2026-12-01` or `fail, 2026-12-01:
the line was missing`). It changes `**Status**:` to `PARTIAL` while some
checks are open and `PASSED` when all passed. Three more results settle a
check without a pass:

- `pass through use`: the maintainer confirms the behaviour from everyday
  use; record the date and their words. No test session is needed.
- `not needed`: an automated test proves exactly what the check looks at;
  name the test.
- `not run`: the maintainer accepts it untested, or it is left to a harness
  case; say which, and name the case in `harness.md`.

`open` does not settle a check: a session ran what it could, and the line says
what was seen and what is left, usually for the maintainer.

When every check is settled but not all passed, `**Status**:` becomes `DONE`
with the counts of each result. A file whose checks are all settled is moved
to `docs/test-log/done/`. A failed check stays in its file until the
fix has been built and the check passes again.

Nothing here asks you to change the configuration of a router, switch or
firewall. Terminal checks use a Linux host or the local shell.

## Files

`your-checks.md` is the maintainer's own short list: the checks a session has
tried and could not settle without a person. A session runs what it can first,
adds only what is left to that list, and takes a line off once it is answered.

List the folder: every `v*.md` file here is a build with open checks, and a
higher version is a newer build. `older-backlog.md` and `harness.md` come
last. This README keeps no index, so that two pull requests adding a file each
never touch the same line.
