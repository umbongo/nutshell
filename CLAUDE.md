# CLAUDE.md — Nutshell Project Instructions

## MANDATORY: Version Bump Before Every Build

**Before running `make` (any target that produces a binary), increment the patch version in BOTH files:**

1. `src/ui/resource.h` — update `APP_VERSION` string and `APP_VERSION_BINARY` macro (e.g., `"1.0.30"` -> `"1.0.31"` and `1,0,30,0` -> `1,0,31,0`)
2. `README.md` — update the `**Version**:` line

`nutshell.rc` reads `APP_VERSION` and `APP_VERSION_BINARY` from `resource.h` via `#include`, so it updates automatically. No exceptions. Every build gets a unique version number.

The patch number never goes past 99: after `1.0.99` comes `1.1.0` (`1,1,0,0`), not `1.0.100`.

CI enforces this: the `Version bump` check (`.github/scripts/check-version.sh`) fails any pull request that is ready for review and touches `src/`, the `Makefile` or `nutshell.rc` without raising `APP_VERSION`, or that leaves the four version records disagreeing (`APP_VERSION`, `APP_VERSION_BINARY`, README's `**Version**:` line and the committed exe's FileVersion).

## Memory and skills

@.claude/memory/MEMORY.md

Project memory is `.claude/memory/MEMORY.md`, imported above so every
session loads it. Repository skills are `.claude/skills/*/SKILL.md`
(`feature-workflow` for the end-to-end feature process, the bot allocation
and driving a pull request through the gate, `repo-status` for surveying
branches and checks, `checkpoint` for the checkpoint and retrospective
ritual, `critique` for a sub-agent second opinion on a decision). All are
tracked in git. Every change to memory or a
skill gets a dated entry in `.claude/CHANGELOG.md` in the same commit; that
file is the record of change. Retrospectives go in `docs/retrospectives/`,
headed `**Status**: DRAFT until its pull request is merged; the merge is the
review.` Merging the retrospective's pull request is that review, so nothing
edits the file at merge (my rule of 2026-11-12). **Ask me whether to run a retrospective
only after every 20 merges** (the `checkpoint` skill; my rule of 2026-12-28:
"only ask for a retro after every 20 merges", replacing the ask after every
merge), and run it only on a yes. That is at the 20th, 40th, 60th merge since the
last-retrospective marker in `MEMORY.md`, and not in between (the command is
in the `checkpoint` skill). There is no scheduled Routine.

## Build Commands

- **Always `make clean && make release`** — never `make release` alone.
- **Always run `make test` after changes** to verify nothing is broken.
- **Two compilers**: `x86_64-w64-mingw32-gcc` for the Windows cross-compile (`make`), native `gcc` for tests (`make test`). Both builds use `-Werror` (the native test build since v1.2.84), so code must compile clean under both; the MinGW build also adds `-Wpedantic -Wshadow -Wformat=2 -Wconversion`, which the native build does not.
- **Linker order matters**: dependency libs (`-lssh2 -lssl -lcrypto -lzlib`/`-lz`) must come before Windows system libs (`-lws2_32 -lgdi32 ...`).
- **`NON_TEST_SRCS`**: Files in `src/ui/` are excluded from test builds. If you add portable logic that needs testing, put it in `src/core/`, not `src/ui/`.
- **libssh2 test stub** lives in `tests/stubs/libssh2.h` and is only added to the include path (`-Itests/stubs`) when the test build finds no real libssh2. Never put a stub header in `src/` — it would shadow the real one in the Windows build.

### Building on Linux (`automaton`)

The Makefile's default path: `x86_64-w64-mingw32-gcc` with the vcpkg libs at `~/vcpkg/`. Only on `automaton` (`hostname`): a cloud Linux session has no MinGW, and its `make clean` would delete the tracked `build/win/nutshell.exe`, so it runs `make test` only. On any host, a `make release` that fails after `make clean` leaves the exe deleted: `git restore build/win/nutshell.exe` before committing anything.

- Commands: `make clean && make release`, `make test` (native gcc; it uses the libssh2 stub when no real libssh2 is installed), and `WINEPREFIX="$PWD/build/wineprefix" xvfb-run -a make wintest` to run the Win32-only harness under Wine (`WIN_ONLY_TESTS` and `WIN_TEST_SRCS` in the Makefile: icons, ConPTY, Win32 drawing, telnet socket I/O and more). The worktree's own prefix (the one `make selftest-wine` already uses; about 690 MB, made on the first run) lets worktrees run Wine at the same time; a bare `xvfb-run -a make wintest` uses the shared `~/.wine`, where two runs collide. If Wine reports that no driver could be loaded, a stale wineserver is the usual cause: `WINEPREFIX="$PWD/build/wineprefix" wineserver -k` clears it for that prefix only; in `~/.wine` it kills every Wine process there, so first check `pgrep -a wine` shows no run another session started.
- Libraries: `vcpkg.json` at the repo root names the three (libssh2, openssl, zlib) and pins `builtin-baseline` to the vcpkg commit that exes built on `automaton` use (the committed exe up to v1.3.31; since then it is built on Windows, below). The Makefile does not read it: it keeps using the classic `~/vcpkg/installed/x64-mingw-gcc-static` directory. A new machine checks out that vcpkg commit, adds the `x64-mingw-gcc-static` triplet (a MinGW triplet, not in vcpkg itself), and runs `~/vcpkg/vcpkg install --x-manifest-root=. --x-install-root=$HOME/vcpkg/installed --triplet x64-mingw-gcc-static --host-triplet x64-linux --overlay-triplets=$HOME/vcpkg/custom-triplets`.

### Building on Windows (MSYS2 MINGW64)

The Makefile detects a Windows host (`OS=Windows_NT`) and switches to the pacman-installed libs, `-lz`, static linking, and `windres`.
The committed exe has been built here since v1.3.32 (2026-12-20). Its libraries
are whatever pacman has installed, not the `vcpkg.json` pins: the move took
OpenSSL from 3.6.1 to 4.1.1 and zlib from 1.3.1 to 1.4. It stays built here,
not on `automaton` (my ruling of 2026-12-28). After a build, run
the built exe with `-v`, compare it with the versions in `MEMORY.md` ("The
Windows box"), and name any that changed in the pull request body, there and in
README's "Windows host" section.

- One-time setup: `pacman -S mingw-w64-x86_64-make mingw-w64-x86_64-libssh2 mingw-w64-x86_64-openssl mingw-w64-x86_64-zlib mingw-w64-x86_64-upx mingw-w64-x86_64-gdb`
- PATH must have `C:\msys64\mingw64\bin` before `C:\msys64\usr\bin`.
- **Use `mingw32-make`, never the MSYS `make`** — MSYS make rewrites the temp-dir env for child processes and gcc then fails with "Cannot create temporary file in C:\WINDOWS".
- Commands: `mingw32-make clean && mingw32-make release`, `mingw32-make test`, `mingw32-make wintest` (the Win32-only harness, runs directly on Windows).
- Debug a crashing test runner with `gdb -batch -ex run -ex bt ./build/test_runner.exe`.

## Test-Driven Development

Write tests before implementation code. Include corner cases, positive and negative tests.

- Test framework: custom `test_framework.h` with `TEST_BEGIN()`/`TEST_END()`, `ASSERT_EQ`, `ASSERT_STR_EQ`, `ASSERT_TRUE`, `ASSERT_NULL`, `ASSERT_NOT_NULL`.
- All test functions are declared and called in `tests/runner.c`.
- Each test has a time limit (`tests/test_watchdog.h`, 300 s, more under the sanitizers): a hang ends the run and names the test. `NUTSHELL_TEST_TIMEOUT_S=0` switches it off for a debugger. A test that cannot run where it is uses `TEST_SKIP()` or `TEST_SKIP_PART()`, never a bare "SKIP" line that counts as passed.
- Tests run natively on the build host (Linux or Windows) — Win32 UI code is excluded; Win32-only tests (`test_icons.c`, `win_runner.c`) belong to `make wintest`.
- Tests that write files must build paths from `TEST_TMP_DIR` (in `test_framework.h`), never a literal `/tmp/` — that path does not exist for a MinGW binary.
- Windows threads default to a 1 MB stack (Linux: 8 MB). The Makefile links the Windows test runner with 16 MB; keep very large structs off the stack in product code anyway.

## Software Development Rules for Claude

- **Hand off to sub-agents wherever possible, without letting the quality
  of the result suffer.** The purpose is to curate what enters the main
  session's context. A survey returns conclusions; an implementation
  returns its commits, a diff stat and a test summary; a review returns
  ranked findings.
  Raw file contents, transcripts and intermediate detail stay in the
  sub-agent. The main session keeps the decisions, the diffs it reviews,
  the reports and the key learnings.
- **Choose the model for the job.** Opus for judgement: review, critique,
  a per-task orchestrator. Sonnet for code and tests. Haiku for
  mechanical, single-pattern work. A sub-agent may spawn its own.
- **The main session runs a plan itself** (my rule of 2026-11-26): it
  dispatches each task's implementer, reviewer and fixer and keeps the
  plan's progress in a file. No sub-agent spans two tasks, because a
  long-lived orchestrator was the largest token cost measured (the
  `feature-workflow` skill, "Running a plan").
- **Brief narrowly.** The files and cases the task touches, not the whole
  tree; what to return and in what shape. A brief that cannot be written
  clearly means the task is not understood well enough to hand off.
- **Do it directly only when handing off would curate nothing**: the main
  session already holds everything the task needs and a brief would be
  longer than the change. Say so in one line.
- **Quality checks are sub-agents too.** A second opinion on a decision is
  the `critique` skill; a review of a diff is an Opus or Fable agent,
  never the model that wrote the code (my rule of 2026-11-25), given the
  diff, not a summary of it. A branch gets one final whole-branch review,
  by whichever of Opus and Fable did not review its tasks, never two (my
  rule of 2026-11-26). A branch with no plan (a fix, a batch of small fixes)
  gets one review of its whole diff by a model that did not write it, Opus
  or Fable, and the main session reads that diff in full before the merge
  (my rule of 2026-11-28). The version is bumped and the exe built once,
  after the final review's fix wave, not before the review (my rule of
  2026-11-28). Never poll a running agent; its completion
  notification is the signal. I see the findings of every Opus or Fable
  review before any is fixed: the main session shows them to me before it
  dispatches a fixer (a per-task orchestrator returns them instead of
  fixing them itself), and the fixes then go ahead unless I say otherwise.
- **Attribution**: every commit and pull request lists each model that
  touched the change and what it did (see "Git commits" below).

## Config Header

There is a single `config.h` at `src/config/config.h`, used by both the Windows cross-compile and native test builds. The `Settings` struct lives there; the `Profile` struct lives in `src/config/profile.h`. A new field in either also needs its load code in `src/config/loader.c`, its save code in `src/config/saver.c`, and its default, validation and (for a setting) known-key entry in `src/config/config_model.c`.

## Optional features: off unless enabled, not loaded while off

My standing architecture principle (2026-11-23). The aim is a small security
footprint: code that is not in use must not be running.

**What counts as an optional feature:** one that adds any of these:
- a DLL the terminal does not otherwise need;
- a network destination other than the session's own host;
- a device (microphone, speakers, camera and the like).

Today that is the **AI assistant** and **voice**. Telnet, the local shell,
session logging and the debug recorder are not covered: they add none of the
three. A new feature is checked against these three tests when it is designed.

- **An Enable switch in Settings.** Each such feature has one, saved in the
  config like any other setting.
- **Off by default; on if already configured.** A new install starts with the
  feature off. When an update first introduces a feature's switch, a config
  that already shows the feature in use starts with it on, for example the AI
  assistant with a saved API key. That decision is made once, at the first load
  that lacks the field.
- **New settings are written at launch, and the user is told.** When a config
  lacks fields this version knows, they are added with their decided values
  and the file is saved at once. A one-time notice (the shared notice dialog) then names
  each added setting and the value it was given, in plain words. A first run
  with no config file gets its own notice in the same format: the new file is
  written at once, and the notice says so and lists each optional feature as
  off. The first
  use is the AI assistant switch design
  (`docs/superpowers/specs/2026-11-23-ai-assistant-enable-switch-design.md`
  §3). An older exe drops fields it does not know, so the next new launch adds
  them again and says so. That is accepted.
- **Not loaded while off.** With the switch off, Nutshell's own code:
  - creates none of the feature's windows, threads, timers, hooks or COM
    objects;
  - makes none of its network requests;
  - asks Windows for none of its DLLs, which is why such DLLs are delay-loaded
    or loaded at run time, never imported statically;
  - leaves its shortcuts inactive, so its keys behave as if it did not exist.

  Its settings, keys included, are kept but unused. The code is still linked
  into the exe; "not loaded" means none of it runs. Windows' shell dialogs and
  extensions may map DLLs on their own, so the promise covers our code, not the
  process.
- **One gate per entry point.** Each feature has a single constructor and a
  single network opener that refuse while it is off, rather than checks
  scattered through the code.
- **Loaded the moment it is enabled.** Saving with the switch on starts the
  feature without a restart. Saving it off tears it down at once:
  - work in flight is really cancelled, never left to time out (close the
    request handle);
  - threads are joined;
  - objects are released, hooks removed and windows destroyed.

  Windows may keep a DLL mapped until exit after that.
- **A feature that depends on another** (voice on the AI assistant) is off, and
  its switch disabled with the reason, while the one it needs is off.
- **Tested against the real exe.** The `wintest` binary does not link the
  feature's code, so a module check there proves nothing. `nutshell.exe`
  records every DLL our code requests: a delay-load notification hook, plus
  the run-time `LoadLibraryExW` sites. A diagnostic self-report prints that
  list. A test running the exe with the switch off asserts that none of the
  feature's DLLs were requested. It runs under Wine on `automaton` and in the
  harness on Windows.

## Cross-Compile Pitfalls

- **winsock2.h before windows.h**: Any file that transitively includes `windows.h` (e.g., via `ssh_session.h`) and also needs winsock must `#include <winsock2.h>` first, or you get redefinition errors.
- **`_snwprintf` is MSVC-only**: Use `swprintf` (ISO C) instead for MinGW compatibility.
- **`-Wshadow` is strict**: Local variables must not shadow function parameters. Common trap: naming a local `msg` inside a WndProc that has `UINT msg` as a parameter.
- **`-Wconversion` catches size_t/int mismatches**: When calling functions that take `size_t`, cast explicitly (e.g., `(size_t)strlen(cmd)` not `(int)strlen(cmd)`).
- **Missing `#include <stdio.h>`**: If a `.c` file uses `snprintf` but only includes domain headers, MinGW will error on implicit declaration. Always include `<stdio.h>` explicitly.

## Design system rules

All of `src/ui`'s colours, sizes, fonts, animation and hover state come from
the six Design-System Foundation modules (see
`docs/superpowers/specs/2026-09-07-design-system-foundation-design.md`).
Three native tests in `tests/test_ui_tokens.c` (`test_ui_tokens_colour_gate`,
`test_ui_tokens_scale_gate`, `test_ui_tokens_msgbox_gate`) enforce the first
two rules below and the notice rule's "a new notice never adds a
`MessageBox`" as exact-allow-list gates, not ratchets — any violation fails
`make test`. The message-box allow-list is the remaining yes/no prompts, the
host-key prompt and the two NULL-owner failures. The other rules are
convention, checked only in review:

- **Never `RGB(` in `src/ui`, outside `ns_draw.c`** (which is excluded
  entirely) **or the 2 allowed literals in `renderer.c`** (the terminal's
  default fg/bg fallback, used only before a theme is resolved). Pull the
  colour from
  `ns_tokens()` (a `const ThemeTokens *`): a surface's `.base`/`.hover`/
  `.pressed`/`.disabled`/`.label`, a scalar like `text_main`/`text_dim`/
  `text_disabled`/`border`/`focus`, one of the five intents (`success`/
  `warning`/`danger`/`info`/`link`), or the chat block. Need something in
  between two tokens (a dimmed label, a tinted chip background)? Use
  `rgb_alpha()` from `ns_draw.h` to blend them — never a new hardcoded
  literal. The gate classifies each `RGB(` call by its arguments: literal
  numbers (`RGB(255, 255, 255)`) count against the allow-list; an
  expression unpacking an existing packed colour (`RGB((c) >> 16 & 0xFF,
  ...)`) or blending two `COLORREF`s (`GetRValue`/`GetGValue`/`GetBValue`
  arithmetic) does not.
- **Never `MulDiv(x, dpi, 96)` or a local `#define S(px)`/`CLV_SCALE`-style
  scale macro.** Use `ns_scale(px, dpi)` (`src/core/ns_scale.h`) — the one
  DPI-scaling helper for the whole UI. (`MulDiv` for something that
  genuinely isn't a 96-DPI scale — a point-size conversion at `/72`, or
  rescaling between two live DPIs on a monitor move — is fine; it just
  won't match the gate's `MulDiv(..., 96)` pattern.)
- **Never `CreateFont` in `src/ui`.** Use `ns_font(role, dpi)`
  (`src/ui/ns_font.h`), a cache keyed on `(role, dpi, face)`; call
  `ns_font_flush()` after `WM_DPICHANGED` or a font-setting change, not a
  fresh `CreateFont`. Known exceptions today: the terminal fonts in
  `src/ui/renderer.c`, the AI chat's zoomable fonts (`CreateFont` in
  `src/ui/ai_chat.c` and `src/ui/ai_chat_view.c`, which follow Ctrl+/Ctrl-
  rather than a role) and `CreateFontIndirect` in `src/ui/md_render.c`.
- **Sizes and type from `ns_type.h`**: the `SP_*`/`SZ_*` spacing-and-size
  grid, `R_CTRL`/`R_CARD`/`ns_type_pill()` for radii, `STROKE_*` for line
  widths, and the `NsFontRole` ramp (`FONT_CAPTION`/`FONT_BODY`/
  `FONT_TITLE`/`FONT_HEADING`/`FONT_MONO`) for text size/weight/line-height
  — never a bare pixel constant for something the grid already names.
- **Animation via `ns_motion`** (`src/core/ns_motion.h`): one timer per
  window drives an `NsAnimList`; easing and progress are pure, tested
  functions. Don't add a second `WM_TIMER`-driven animation loop.
- **Hover via `ns_hover`** (`src/core/ns_hover.h`): feed a hit-test id into
  `ns_hover_move()`/`ns_hover_leave()` on `WM_MOUSEMOVE`/`TrackMouseEvent`
  and invalidate only the two elements that changed state, rather than
  tracking a hot-id by hand per widget.
- **Notices use the shared notice dialog** (`Nutshell_Notice`): a themed
  modal dialog with a title, an opening line, an optional list, an optional
  closing line and up to two buttons, in an information or warning tone,
  owned by the window that raises it, one at a time. Every notice uses it and
  supplies only its own text; a new notice never adds a `MessageBox`.
  Yes/no decisions and transient status are not notices (see
  `docs/superpowers/specs/2026-11-23-ai-assistant-enable-switch-design.md` §3).
- **Visual sanity check**: `nutshell.exe --ui-demo=all` (or `--ui-demo=<state>`
  with `--theme "<name>"`) opens a live window in every panel state without
  needing an SSH session or an AI key — use it to eyeball a change before
  running the integration suite's `ui_gallery` case, which screenshots the
  same states across all four themes into `tests\integration\artifacts\gallery\`.
  `--ui-demo=shortcuts` (not part of `all`: the sheet is modal) opens
  Help > Keyboard Shortcuts over the demo window; the harness case
  `help_shortcuts_sheet_gallery` captures it on all four themes.

## Integration Harness

`tests/integration/Run-Integration.ps1` drives the real `nutshell.exe` against
a live SSH host — see `tests/integration/README.md` for the case list, the
helpers, prerequisites and how to run a subset. Typing and dialog driving go
through posted window messages (`Send-NutshellLine`, `Wait-NutshellDialog`,
`Get-NutshellControl`, …), so **no** case needs a foreground window: the suite
runs on a locked desktop and on an RDP-disconnected session alike. It is a
**manual tool, not a merge gate**: the self-hosted desktop runner that used to
run it per pull request was decommissioned on 2026-09-15 (it died whenever its
console was closed from the in-use desktop, and the screenshot cases flaked
under interactive use). Run the tier a change touches yourself before opening
the gate, and never restart or wait on a runner. **No version is
released until the whole gate tier has passed on it** (my ruling of
2026-12-28); when I plan to release a merge, run it before that merge. Two hard
rules:

- **Never stop a `nutshell` process you did not start.** Each case launches
  its own scratch copy of the exe and tears it down itself; killing an
  unrelated running instance (the user's own session, say) is never the fix
  for a stuck or failing case.
- **Modifier chords go through `Send-NutshellChord`** (Ctrl+C/V,
  Ctrl+Shift+C/V, Shift+Insert, Ctrl+= zoom — the ones the app reads with
  `GetKeyState`). It attaches the harness thread's input to the app's UI
  thread (`AttachThreadInput`) so a posted key sees the modifier down; there
  is no real-`SendKeys` helper and nothing may be added that needs the
  foreground. If a case seems to need one, the mechanism is wrong, not the
  desktop.

The tiers: `-Tier gate` — every case that needs no AI key — `-Tier ai` the
key-gated cases (they cost model credits), `-Tier nightly` the slow ones.

## Branches, pull requests and the merge gate

`main` is protected: changes land only through a pull request whose two
required status checks, both in `.github/workflows/checks.yml` on a hosted
runner, have passed on the pull request's latest commit, with the branch up to
date with `main`. `Native tests` compiles the committed sources on a clean
Ubuntu machine with the real libssh2 and runs `make test`; it exists because
an exe built locally proves a build happened, not that it came from the
committed files. On a pull request that changes nothing under `src/`,
`tests/`, `build-support/`, the Makefile, `nutshell.rc`, `README.md` or the
workflow itself (docs, `.claude/`) it skips the compile and the suite but
still reports green, so the ruleset is satisfied; the skip is a step
condition inside the job, never a `paths` filter on the trigger, because a
required check that never reports blocks the pull request forever.
`README.md` counts as code because `tests/test_shortcuts.c` compares its
generated "Keyboard Shortcuts" block with `src/core/shortcuts.c` byte for
byte (since 2026-10-20).
`Version bump` (script `.github/scripts/check-version.sh`)
verifies three things:

- **the version number is bumped** — `APP_VERSION` and `APP_VERSION_BINARY` in
  `src/ui/resource.h` agree, and are strictly greater than `main`'s whenever
  `src/`, the `Makefile` or `nutshell.rc` changed;
- **the documentation is current** — README's `**Version**:` line says the
  same version;
- **the binary has been compiled** — `build/win/nutshell.exe` is part of the
  change whenever build inputs changed, and the version resource embedded in
  the committed exe equals `APP_VERSION`. A stale or forgotten binary fails.

Both run on every push to a pull request. While it is a draft, `Version bump`
passes without checking under the name `Version bump (waits for ready)`, so the
required check is missing, not green; `gh pr ready` runs the real one on the
same commit. The flow is simply:

```
git switch -c my-change && git push -u origin my-change
gh pr create --draft            # work in a draft until the change is done
gh pr ready N
gh pr checks N --watch          # until all seven below are green
gh pr view N --json headRefOid,statusCheckRollup
gh pr merge N --merge --match-head-commit <sha>   # <sha>: the head just checked
```

**Never `gh pr merge --auto`** (my rule of 2026-12-20: "dont auto merge, merge
once the all the checks pass"). Auto-merge waits only for the two required
checks: PR #164 merged 16 seconds after it was enabled, before CodeQL's
`analyze` had finished. Wait for all seven on the latest commit (`Version
bump`, `Native tests`, `analyze`, `CodeQL`, `Sanitizers`, `Lint`, `Fuzz`; count
them, since `CodeQL` appears only once `analyze` ends, and leave out
`Version bump (waits for ready)`), then merge that commit
(on 2026-09-23 PR #44 was merged with `analyze` red and `main` did not build;
`Native tests` now catches that, CodeQL findings it does not).
Never push to `main` directly; never merge a red check.

**Merge a pull request as soon as it is ready; do not wait for my go-ahead**
(my rule of 2026-11-28: "Always merge when ready". It replaces the per-merge
go-ahead of 2026-11-12). Ready means every check green on the latest commit,
the branch up to date with `main`, its review done and the findings fixed
after I have seen them, and the diff checked by the main session. Then mark it
ready, merge it and tell me what went in. This covers merging only: a new
feature's design still needs my approval before it is built, and a release tag
still needs my word.

**A test failure seen a second time is explained before the next code merge**
(my ruling of 2026-12-28), and the explanation says whether the app does the
same thing the test does. If you cannot explain it, ask me whether to wait.
Name every failure you see in the pull request body, so that the next session
can tell a second one. **The body of every pull request that changes `src/` has an
"Open items" line** (same day): what it closes or partly closes in the notes'
Open list and what it leaves undone, or "none".

**Keep the Windows test log** (same rule: "keep a log of what needs to be
tested that you can guide me on when I say I'm ready to test"). A pull
request that changes `src/` adds a file `docs/test-log/vX.Y.Z-<topic>.md`
for the checks only a run on Windows can make, and only those (my rule of
2026-12-05: "I dont want to run manual tests if i can avoid it"). A check
belongs there when no automated suite (`make test`, `wintest`,
`selftest-wine`, the hosted checks) can reach it: what Wine does not show
(Win32 windows and dialogs, DPI, the title bar, sound, audio devices, speech,
cancelling a blocked WinHTTP call), a real server, device or provider, or how
something looks and feels. Nothing the automated tests already prove goes in.
A change they cover exactly adds no file, and its pull request body says so in
one line. Each check says what to do, what to expect and what to note if it
fails (the format is in `docs/test-log/README.md`).

**Run the checks yourself first** (my rule of 2026-12-22: "always try to run
the checks yourself. for the ones that you need be to check, merge it first and
then ask me to check it in the new version. sometimes i cant check it
immediately so keep a log of what i need to manually check"). A session on the
Windows box runs every check it can on the exe it has just built, with a scratch
copy and its own config, never mine, and commits the exe and the results
together. A check that fails is a fault to fix before the merge. What needs my
hands, ears, keys or devices does not hold up the merge: its line goes in
`docs/test-log/your-checks.md`, the list of what is left for me, and the session
asks me after the merge. A session that cannot run Windows leaves the Result
lines empty, and the next one on the Windows box runs them.

When I say I am ready to test, first run any open check no session has tried,
then take me through `your-checks.md` one group at a time. Record each result
in the version's own log, take the line off `your-checks.md`, and move a log
whose checks are all settled to `docs/test-log/done/`. When I confirm that
everyday use has shown a check's behaviour, record it as passed through use,
quoting what I said, without a test session; a check an automated test proves
exactly is closed as not needed, naming the test.

`Sanitizers`, `Lint` and `Fuzz` (`.github/workflows/quality.yml`) are
deterministic, expected green before a merge and not in the ruleset. So is, as
an extra that is not counted in the seven above, `Windows build and wintest`
(`.github/workflows/windows.yml`: the release build, system DLL imports only,
`wintest` and `test` on a hosted Windows runner). The
weekly `Fuzz (scheduled)` run (`fuzz-weekly.yml`) is not a pull-request check,
and whoever sees it red opens an issue naming the target and fault class,
never the crashing input.

**From a cloud (Linux) session, do not merge: stop and warn the maintainer.**
The gate needs `make test` to pass on the hosted runner and the Windows exe to
have been compiled from the committed sources on the maintainer's box; a cloud
session can do neither, so it must not mark a pull request ready or
merge it. Say, in one line, that the pipeline requires a successful
`make test` and compiled code before it can merge and that this cannot be done
from a cloud instance, and stop at the pushed branch. There is no desktop-runner gate any more: do not
restart, register or wait on a self-hosted runner for a pull request.

`tests/integration/Protect-Main.ps1` applies the ruleset (it needs
`gh auth login` by a repository administrator).

## Terminal Buffer

- `TermRow.len` tracks actual written content width. Always use `row->len` for content boundaries, not `term->cols`.
- When extracting terminal text, skip trailing empty rows to avoid spurious blank lines. Use a two-pass approach: first find last non-empty row, then extract.

## JSON Handling

- Use `json_parse()` + `json_obj_get()`/`json_obj_str()` for reading. Always `json_free()` the root.
- For building JSON output (e.g., AI request bodies), use `snprintf` with manual escaping via `json_escape_string()` (`src/core/json_validate.h`). There is no JSON builder library.
- Config fields are fixed-size arrays, mostly `char[256]` (secret blobs use `CFG_BLOB_MAX`, `Profile.shell` is 1024, `key_path` is `MAX_PATH`) — no heap allocation per field.

## Secrets

- Use `secure_zero()` (from `src/core/secure_zero.h`) to wipe passwords and keys — never plain `memset`, which the compiler can optimize away.
- Every secret (profile passwords, the AI API key) is protected with Windows DPAPI
  (`CryptProtectData`/`CryptUnprotectData`, `src/crypto/crypto_dpapi.c`), per Windows
  user, not a machine-wide or portable key — `crypto_encrypt_dpapi()`/`crypto_decrypt_dpapi()`
  in `src/crypto/crypto.c`, prefix `"$dpapi$v1$"`. crypt32.dll is loaded at runtime
  (`LoadLibraryExW` + `GetProcAddress`), never a static `-lcrypt32` import. The backend is a
  function-pointer interface (`CryptoDpapiBackend`, `src/crypto/crypto_dpapi.h`) so tests
  inject a deterministic fake (`tests/fake_dpapi.h`/`.c`) instead of depending on real
  per-machine DPAPI state — `tests/runner.c` installs it once for the whole run.
- `nutshell.config` itself still travels with the exe (portability is a hard requirement) —
  only the secret fields inside it are locked to the user/machine. Moving the config to
  another PC or user account means its stored passwords and API key cannot be decrypted
  there: the app treats them as absent (prompts as if no password were saved) but preserves
  the encrypted blob verbatim in a `*_enc_preserved` field (`Profile.password_enc_preserved`,
  `Settings.ai_api_key_enc_preserved`, `src/config/profile.h`/`config.h`) and writes it back
  unchanged on every save, so moving the file back to its original PC/user restores it. The
  preserved blob is dropped only when the user supplies a new value, or explicitly clears the
  field in the profile editor.
- A legacy `"$aes256gcm$v1$"` blob (MachineGuid-derived key, `crypto_encrypt()`/`crypto_decrypt()`)
  is still decrypted on load for migration, but no code writes that format any more —
  `config_load()` re-saves once immediately after migrating a legacy secret, so it does not
  linger in the weaker format.

## Git commits

- Stage new files by path and read every `??` line of `git status --short`
  before committing: `git add -u` skips new files (PR #44 shipped without four
  of them and `main` did not build).
- Write the subject and body as if I authored them.
- Keep the attribution: end every commit with the
  `Co-Authored-By: Claude <model> <noreply@anthropic.com>` trailer the tooling
  adds, and every pull request body with its
  `🤖 Generated with [Claude Code](https://claude.com/claude-code)` footer.
- Name the models with their version, for quality control and performance
  analysis: add a `Models:` line before the trailer listing the full model id
  of every model that touched the change and what it did, e.g.
  `Models: claude-opus-5-5 (orchestration, review); claude-sonnet-5-5 (cases 50-70);
  claude-fable-5-2 (PR review)`. Pull request bodies carry the same line.