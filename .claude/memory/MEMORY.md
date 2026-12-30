# Nutshell — project memory

Durable facts learned while working in this repository. Loaded into every
session through the `@.claude/memory/MEMORY.md` import in CLAUDE.md. Keep
entries short and factual; the reasoning lives in the docs they cite.
Every edit here gets a dated entry in `.claude/CHANGELOG.md`.

Last updated: 2026-12-29 (counts, the Open summary, the OpenAI voices stay). Before that
2026-12-28 (the retrospective of PRs #186-#189: asked for after every 20 merges,
baselines, how to rehearse an upgrade, the Open summary). Before that 2026-12-26 (PRs #163 and
#176-#185: how to run the harness, windows shown painted, the administrator shell, releases).

## Retrospectives: ask after every 20 merges (maintainer's rule, 2026-12-28)

- **Ask the maintainer whether to run a retrospective only after every 20
  merges** ("only ask for a retro after every 20 merges"), with the
  `checkpoint` skill, whose "When it runs" has the command and what counts.
  That is the 20th, 40th, 60th since the marker, not in between. Run it only
  on a yes.
- This replaced the ask after each merge (2026-11-04), which had replaced
  every 10 merges (2026-09-21). The daily Routine "Nutshell: retrospective
  every 10 merges" in the maintainer's Claude account is disabled (deleting
  it is the maintainer's click at claude.ai/code/routines).
- **Last retrospective:** 2026-12-28, marker commit `2ce5d3b3` (merge of
  PR #189, v1.3.54; it covered 4 merges, #186 to #189). The next one covers
  the merges since it
  (`git log --merges --first-parent 2ce5d3b3..origin/main`); move this
  marker at every retrospective.
- **Token use is measured at each retrospective** (the `checkpoint`
  skill's step 1; the maintainer asked on 2026-11-26 for a comparison
  before and after that day's loop change): the files are in
  `docs/token-usage/`, and the next window starts at the newest file's
  `until` (2026-12-13T15:14 UTC; the retrospectives of 2026-12-24, 26 and 28 ran
  on the Windows box and measured none, so that window is still open, and
  transcripts go after 30 days, its first ones from 2027-01-12). The first window after
  the 2026-11-26 loop change (the main session runs a plan itself) was too
  short to judge the expected 14-17% saving: 2.3 days, 2 implementer
  agents. Idle cache rewrites fell from 106 to 3; the controller's share
  from 40% to 34%. The window from 2026-11-28 holds the todo batches and
  was the one to judge by. Judged on 2026-12-05 (189 agents, 37
  implementers): controller cost per implementer agent 1.23M, level with
  the baseline's 1.25M; controller share 27% (was 40%); idle rewrites 22
  (3%). Wait-and-poll turns were about 10% of the sub-agents' cost on
  2026-12-05 (that retrospective, F2). The window to 2026-12-13 (212
  agents, 39 implementers) showed the saving: controller cost per
  implementer 1.06M (-14%), controller share 22%, idle rewrites 2%;
  reviews and fixes were 47% of the index, implementers 17%.

## Token use, facts measured on 2026-11-26

- A sub-agent's prompt cache lives 5 minutes; the main session's, 1 hour on
  the subscription (Claude Code 2.1.332; `subagentPromptCacheTtl` and
  `CLAUDE_CODE_SUBAGENT_PROMPT_CACHE_TTL` change it, deliberately unset).
  An agent that waits longer than that rewrites its whole context at the
  next request.
- Every sub-agent started at about 56k tokens before its brief. On
  2026-11-26 `~/nutshell/.claude/settings.local.json` on `automaton`
  (gitignored, so not in a worktree or another clone) was set to turn off
  what this repository never uses: `syncClaudeAiSkills: false`,
  `disableClaudeAiConnectors: true`, and `enabledPlugins` false for
  playwright and the synced engineering, design and cowork plugins. A
  headless start then measured 45.6k, down from 54.3k. **It was not in
  effect on 2026-11-28** (measured): a session started in `~/nutshell`
  still listed the engineering, design and cowork skills and the
  playwright tools, a sub-agent started from it did too, and the sub-agent
  start-up median was 54k. The cause is not known
  (`~/.claude/settings.json` enables playwright at user level); check
  `/plugin` before relying on the trim. The claude.ai connectors (Gmail,
  Calendar, Drive, Claude Docs) are blocked by the organisation's policy
  in any case; desktop-commander is kept as the fallback when Bash fails
  (the full-disk note below). The start-up median was 48k over
  2026-12-05 to 13.
- **Auto-compaction fires at about 367k tokens, in sub-agents as well as
  the main session** (measured 2026-12-13 from the transcripts'
  `compactMetadata`: every `preTokens` between 366,924 and 374,802; Claude
  Code 2.1.346, `autoCompactEnabled` only, no window set). Before it the
  main session reached 967k (2026-12-05). Two Fable final reviews compacted
  mid-review in that window (redoing such a review was proposed as P-c and
  dropped by the maintainer, 2026-12-28). Cause not established.

## Working from a cloud (Linux) session

- No `x86_64-w64-mingw32-gcc` and no libssh2 on the host. `make test` works
  (stock gcc, OpenSSL present, SSH code compiles against `tests/stubs`),
  `make release` does not. **Any change under `src/`, the `Makefile` or
  `nutshell.rc` cannot pass the `Version bump` gate from here** because the
  gate requires a rebuilt, committed `build/win/nutshell.exe`. Finish such
  changes on one of the maintainer's machines (below). Docs, CI, `tests/`, `docs/` and
  `.claude/` changes can be pushed from here, but **never merged from
  here**: the maintainer's standing rule (2026-09-24) is that a cloud
  session stops and warns that the pipeline requires a successful
  `make test` and compiled code before it can merge, which cannot be done
  on a cloud instance.
- The clone arrives shallow (depth 50) with only `main` and the session
  branch fetched. `git fetch --unshallow origin main` takes about a minute
  and brings the pack to roughly 610 MiB; do it before any ahead/behind or
  merge-base question, or the answer is wrong.
- No `gh` CLI. Pull requests, check runs and branch listings go through the
  `mcp__github__*` tools. Network is proxied; do not disable TLS checks.

## The maintainer's two machines

- **`automaton`**: the Linux box whose `hostname` prints `automaton`; any
  other Linux host is a cloud session (above). Full clone, `gh`
  authenticated, worktrees under `~/nutshell-wt/`, other Claude sessions
  often running at once. It built the committed exe up to v1.3.31 and no longer
  does (below); the commands are in CLAUDE.md ("Building on Linux"). It was unreachable on 2026-12-20, and every
  build since v1.3.32 was made on the Windows box (below). Wine's DPI for `wintest` is
  `HKCU\Control Panel\Desktop\LogPixels` (REG_DWORD 192 for 200 %; delete
  the value to restore 96) -- reported 2026-10-19, not measured here, and it
  changes the shared `~/.wine` prefix for every session. No `pwsh` is
  installed, so a harness case file cannot be parsed or run here; only the
  Windows box can check one. Before a push the PRs of 2026-11 ran
  `make -j test`, `make test SAN=1`, `make lint-gate`, `make fuzz-run`,
  `xvfb-run -a make wintest` and, since PR #106, `make selftest-wine`
  here. `selftest-wine` uses the worktree's own prefix
  (`build/wineprefix`, gitignored, about 690 MB, made on first run);
  `wintest` runs bare `wine`, so it uses `~/.wine` unless `WINEPREFIX` is
  set. Since 2026-12-05 CLAUDE.md runs it as
  `WINEPREFIX="$PWD/build/wineprefix" xvfb-run -a make wintest`, so
  worktrees no longer queue for Wine; two runs in one prefix collide
  (fixed temp names, HKCU). `wintest` passes in a fresh prefix as in
  `~/.wine` (first run in PR #147: 330 run, 8 skipped).
- **`automaton` runs Ubuntu 26.04** since about 2026-12-05 (from 24.04;
  kernel 7.0). The upgrade broke `make release` and `lint-gate`:
  mingw-w64 headers 13.0.0 declare the printf and scanf family with asm
  labels, so GCC 13.2's builtins checked `%z` and `%hh` as `ms_printf`;
  the Makefile's `FMT_FIX` passes `-fno-builtin-*` for them on non-Windows
  hosts (PR #147). cppcheck is 2.19.
- `automaton` is a Hyper-V VM the maintainer can resize: 8 vCPU and 7.9 GB
  (3.8 GB swap file) on 2026-12-06 (it had 4 vCPU on 2026-12-05). An unbounded `make -j release` was
  killed for memory during PR #120; `make release` or `-j3` is safe. With
  seven or eight agents building at once on 2026-12-05 the load average
  reached 18.6 and the CPU was 65-74% busy over 10 minutes, while
  available memory never fell below 5.2 GB and memory pressure stayed at
  zero: CPU is the limit at that concurrency, not RAM. Saturation is
  rare: over 50% busy for six 10-minute intervals on 2026-11-28, three on
  2026-12-05, none on the seven days between (`sar -u`/`-q`/`-r` on
  `/var/log/sysstat/saDD`; `HISTORY=7`, though nine files were on disk on
  2026-12-13). On 8 vCPU (2026-12-06 to 13) up to 15 agents ran at once
  and no 10-minute interval passed 38% busy (peak load 8.17, available
  memory never under 3.8 GiB): the box had headroom. The release link prints "using
  serial compilation of 19 LTRANS jobs" (`-flto` without a job count).
  The root filesystem is 249 GB, 29% used on 2026-12-13 (it was 76 GB
  and full on 2026-11-21).
- **Never wait with `pgrep -f`.** `while pgrep -f 'make fuzz-long'; do
  sleep 5; done` matches its own `bash -c` command line and never exits:
  one such loop ran from 2026-11-05 to 2026-11-12 and kept a sub-agent
  "running" until the maintainer noticed (*reported*). `pgrep -x` matches
  the process name, not its arguments, and a PID wait fails too (`wait`
  works only for a child of the same shell, `kill -0` loops risk PID
  reuse). In the main session, run the job as a background command and
  take its completion notification (or Monitor); a sub-agent runs it in
  the foreground with a timeout (next entry).
- **How a sub-agent's long command behaves** (transcripts of 2026-12-05):
  a Bash call with no `timeout` is moved to the background after 120 s
  (some calls showed 180 s); `timeout: 600000` keeps it in the foreground
  for up to 10 minutes, and one still running then is moved to the
  background, not killed. Under load a clean `make -j3 release` took 2 to
  over 3 minutes and `wintest` 3 to 6. A background command notifies when
  it exits; a Monitor watch notifies on each event and once more at its
  expiry (3 to 20 minutes). Either notice wakes an agent that has already
  called `SubagentHandback`, which keeps it alive: the main session
  stopped 9 such agents on 2026-12-05. `TaskStop` (a deferred tool in a
  sub-agent, like Monitor: ToolSearch `select:TaskStop`) stops one
  background task or Monitor by its id; a foreground `sleep N; cmd` is
  refused by the harness. The brief lines are in `feature-workflow`
  ("Running a plan").
- **When every Bash call fails, check the disk first** (`df -h /`):
  Claude Code writes each command's output under `/tmp/claude-1000`, so a
  full root filesystem fails every Bash call with ENOSPC. On 2026-11-21 the
  76 GB root was full and `/tmp/claude-1000/-home-thomas-nutshell` alone held
  2.1 GB of earlier sessions' scratch and task output; Desktop Commander's
  `start_process` still ran and was used to diagnose (*reported*). Old
  session directories there are the first candidate, then `~/.vscode-server`,
  `~/.npm`, `~/.cache` and `/var/log`; ask the maintainer before deleting
  anything, since other sessions may be live.
- **Wine is not Windows.** v1.2.49 to v1.2.59 died at launch on the
  maintainer's Windows 11 24H2 workstation and passed every `wintest`: the
  manifest did not ask for comctl32 v6, and that build's system32 comctl32
  5.82 no longer exports `SetWindowSubclass` and its siblings. Wine's does,
  so it never reproduced (PR #90). A build only counts as started on Windows
  once it has been run there.
- **What Wine cannot do, so only Windows runs it** (PRs #106 to #120):
  abort a blocked WinHTTP call or wake a blocked WebSocket receive (five
  `wintest` skips), give a capture or render audio device under `xvfb`
  (`VAE_NO_DEVICE`), or run SAPI speech in full. The network-cancel, audio
  and speech paths of the AI switch and of voice are therefore proven
  only by a Windows run; they were run there on 2026-12-23.
- **A new config field goes into the selftest and harness configs too**
  (PR #110's review): a config that lacks a field this version knows gets
  the upgrade notice at every launch, and `make selftest-wine` then times
  out on the modal dialog.
- **A Windows-host `make test` is a third build** that CI does not run. It
  differs in two ways: MSYS2's gcc is newer (16.2 on 2026-12-20; the
  cross-compile is gcc 13), so it warns where they do not, and it builds the
  native test runner, `tests/` included, with `_WIN32` defined. It broke
  twice unseen while only `automaton` built (PR #93, PR #98; fixed in PR
  #100). The reverse holds now: code under `#ifndef _WIN32`, and warnings of
  the older gcc, are seen only by the hosted checks. A new `tests/*_win.c`
  file goes into `WIN_ONLY_TESTS` (the native test
  `test_win_only_list_every_win_file_is_listed` fails when one is missing).
- **Never-pushed branches** can live in `~/nutshell-wt/*` worktrees, the
  main clone `~/nutshell` or the Windows box; check `automaton`'s
  (`repo-status` step 7) before calling an Open item untouched.
- **The Windows box builds the committed exe since v1.3.32** (2026-12-20;
  MSYS2, `mingw32-make`, gcc 16.2), and runs `make test`, `make wintest`
  and the whole harness gate tier. Facts from its first two weeks:
  - **The exe stays built here** (maintainer, 2026-12-28), its library versions
    written down here and in README, and not pinned.
  - **The exe's libraries are pacman's, not the `vcpkg.json` pins.** v1.3.31
    has OpenSSL 3.6.1 and zlib 1.3.1, every one since v1.3.44 has OpenSSL 4.1.1 and zlib 1.4
    (`nutshell.exe -v`; libssh2 1.11.1 in both). A `pacman -Syu` changes them.
  - `lint-gate`, `test SAN=1`, `fuzz-run` and `selftest-wine` do not run here
    (no cppcheck, no clang, no Wine): only the hosted checks see those, and
    nothing runs `selftest-wine`.
  - `wintest` could not start on Windows until ca1ae734 (PR #174) gave the
    runner a Common-Controls 6 manifest. "Cannot start here" had been written
    in seven pull requests before anyone looked for the cause.
  - Other programs open the clipboard for a few milliseconds after every
    change, so a single `OpenClipboard` now and then fails. Open it through
    `clip_open()` (`src/ui/clipboard.h`, v1.3.51), in tests too.
  - A Win32 test finds its window with `own_window()` (`tests/win_own_window.h`),
    never `FindWindow` (a native test checks): that searches the whole desktop, and until
    PR #196 the dialog tests could close a dialog in a Nutshell the user had open.
  - WinHTTP reads a WebSocket's data only during a receive: a test server that
    sends a large message must do it while the client is receiving.
  - The harness's SSH cases run against a loopback MSYS2 `sshd` on this PC,
    started from PowerShell with MSYS2's PATH (started from Git Bash it mixes
    two sets of DLLs). Put a new server's host key in `sshclient\known_hosts` under the run's own
    `APPDATA` first, or the first SSH case waits at the question whether to trust it.
  - Run the harness from a real PowerShell window; why, and what it does to
    the clipboard, is in `tests/integration/README.md` ("Running").
  - Windows Defender stopped v1.3.43's exe when it was started on 2026-12-26
    (`Trojan:Win32/Bearfoos.B!ml`, a machine-learning verdict). A file scan of
    the same exe, and of v1.3.44, 46, 50 and 52, found nothing. The exe is
    unsigned and UPX-packed. Never add an exclusion for it. The maintainer's
    ruling (2026-12-28): wait; if the latest release or a later version is blocked, ship
    the exe unpacked (a Makefile change, so with a version bump).
  - Another program (a virus scanner, an indexer) can hold a file just written
    for 5 to 10 ms, and `MoveFileEx` then fails with error 5 or 32. Replace a
    file through `file_replace()` (`src/core/file_replace.h`, v1.3.44), which
    retries.
  - An upgrade is rehearsed with a config that the old exe saved itself, keys
    typed into its Settings. A hand-written config is not the same: a bare
    `tts_api_key` is bound to no provider, both versions ignore it, and that
    looked like a lost key (PR #188).
- Command blocks written for the maintainer's Windows machine prefix a local
  file with `.\` and carry no `#` comment lines (maintainer, *reported*
  2026-11).
- Native suite baseline: 5,986 run, 0 failed, 3 skipped, in the hosted
  `Native tests` run on PR #195's head (real libssh2, 2026-12-28); 5,984 run,
  4 skipped on the Windows box since PR #196, which added one. PR #199 (v1.3.58): 6,161 run, 4 skipped on
  the box, and `wintest` 484 run, 13 skipped there, 5 on GitHub's Windows runner (`windows.yml`, not a
  required check). `wintest` before: 413 run, 1 skipped (2026-12-29); it was 374 run, 9 skipped under Wine after PR #160. The counts
  fell in v1.3.56, whose web tools took their tests with them. Harness gate
  tier: 111 cases; the last whole run is in `docs/test-log/harness.md` check 1.
  With the libssh2 stub on `automaton`, 5,790 (PR #160); earlier counts are in
  the retrospectives.
  The 3 hosted skips are the missing Mistral capture fixtures and stay until
  they are captured (PR #120, gate waived). The counts differ by the
  libssh2-gated files, so compare like with like.
- After any change to `NutshellIT.psm1`'s `Add-Type` sources, run the
  harness from a fresh PowerShell window; the module stops at load and says
  so (`tests/integration/README.md`).

## Repository facts

- **Branches named with a version number (`v1.0.76`, `v1.1.21`, `v1.2.13`,
  `v1.2.41`, `v1.2.60`, `v1.2.89`, `v1.3.11`, `v1.3.46`) are snapshots and are never deleted** (maintainer, 2026-10-20),
  even though each is contained in `main`. "Clear out merged branches" means
  feature branches only; GitHub deletes those on merge
  (`delete_branch_on_merge` is on; a merged branch that still shows locally
  needs `git fetch --prune`). `v1.2.41` is a branch only, at `7960bd2`;
  `v1.2.60` is a branch only, at `0f5bf9a` (merge of PR #90, the comctl32
  fix). `v1.2.89` is a branch only, at `4c1a4e7` (merge of PR #104), the
  backup the maintainer asked for on 2026-11-23 before the AI switch and
  voice work: a backup branch is named `v` + the version on `main`.
  `v1.3.11` is a branch only, at `b653373` (merge of PR #136, the docs
  after PR #135's mouse reporting), the long-term backup asked for on
  2026-12-05. `v1.3.46` is both a branch and a release tag, at `4a25afee`
  (merge of PR #178, the white flash at start-up), the long-term backup asked
  for on 2026-12-24; name it in full (`refs/heads/v1.3.46`, `refs/tags/v1.3.46`).
- `main` was the redesign branch `ui-polish`, renamed on 2026-09-07. The
  pre-redesign main lives on as branch **and** tag `v1.0.76`. `v1.1.21` is
  also both a branch and a tag; the branch is fully contained in `main`.
  Because of the collisions, `git fetch origin v1.1.21` resolves to the
  tag: fetch branches by explicit refspec
  (`refs/heads/v1.1.21:refs/remotes/origin/v1.1.21`).
- The running todo and checkpoint log is
  `docs/superpowers/specs/2026-09-06-ui-redesign-notes.md`. Checkpoints are
  committed as `docs: checkpoint YYYY-MM-DD — ...`. Retrospectives go in
  `docs/retrospectives/`.
- `build/win/nutshell.exe` (about 5.7 MB, UPX-packed, version resource left
  uncompressed) is committed on every build; 276 commits on `main` touch it
  (2026-12-28). Git LFS
  is an open question, untracking it is not (the gate reads its version).
- 93 files are CRLF in the index (2026-11-21, unchanged since 2026-11-12); `.gitattributes` holds only
  `tests/fixtures/*.bin binary`. Eight of the 93 are fuzz seeds under
  `tests/fuzz/corpus/` whose CR bytes are test input: mark that tree binary
  before any renormalise, or it rewrites them. The notes ask for eol rules
  and a lone renormalising pull request.
- **Nutshell depends on no file at run time but its config** (maintainer,
  2026-12-21: portable and lean). New data (rule tables, word lists) is
  compiled in as static const data; no data file, no DLL beside the exe.
- A window that flashes white as it opens on a dark theme is shown with
  `ns_show_painted()` (`src/ui/ns_show.c`, v1.3.46: the main window, Settings and
  the shortcut sheet). The other windows were filmed and need no change.
- `.claude/` is gitignored except `memory/`, `skills/` and `CHANGELOG.md`.
- **A new Settings field also needs a row in the AI settings tool's
  table or its never list** (`src/core/ai_settings.c`, since v1.3.29), beside its load and
  save code, help text, README and the selftest and harness configs. The
  table's `E_ENUM` stores the index of a token list and the tool speaks
  the token words, so a setting with a few fixed values is an enum with
  JSON words, not an int (PR #160's spec changed mid-plan for this).
  `test_ais_complete` fails when a config key is in neither the table nor
  its never list, and pins the three counts.

## The merge gate, precisely

- Two required checks, both in `.github/workflows/checks.yml` on
  `pull_request` only: `Native tests` (Ubuntu, real libssh2, `make test`;
  since 2026-09-24) and `Version bump` (`.github/scripts/check-version.sh`).
  The ruleset is applied by `tests/integration/Protect-Main.ps1`, whose
  default `-CheckNames` lists both. `Version bump` always
  checks that `APP_VERSION`, `APP_VERSION_BINARY`, README's `**Version**:`
  line and the exe's FileVersion agree. If `src/`, `Makefile` or
  `nutshell.rc` changed against the base, it also requires the version to
  be strictly greater than the base's and the exe to be in the diff.
  On a draft (since 2026-12-27) the job passes unchecked as `Version bump
  (waits for ready)`, and `ready_for_review` runs the real check.
- `Native tests` skips its compile and suite (still reporting green) when
  a pull request changes nothing under `src/`, `tests/`, `build-support/`,
  the Makefile, `nutshell.rc`, `README.md` or `checks.yml`. `README.md`
  joined the list on 2026-10-20: `tests/test_shortcuts.c` compares its
  generated block between `<!-- shortcuts:begin -->` and
  `<!-- shortcuts:end -->` with `src/core/shortcuts.c` byte for byte, and
  fails rather than skips under `CI` when README.md cannot be read. The
  regeneration recipe is in that test file.
- **Never `gh pr merge --auto`** (maintainer, 2026-12-20; CLAUDE.md): it
  waits only for the two required checks. PR #164 merged that way before
  `analyze` had finished, and #44 and #45 with it red and pending.
  `gh pr merge` prints nothing on success.
- **A stacked PR**: GitHub retargets it to `main` when its base branch is
  deleted on merge (else `gh api -X PATCH repos/umbongo/nutshell/pulls/N
  -f base=main`); it then needs
  `gh api -X PUT repos/umbongo/nutshell/pulls/N/update-branch` because the
  ruleset requires up-to-date, and the checks rerun on the new head.
- `git add -u` skips new files: that is how PR #44 shipped without four of
  them. The staging rule is in CLAUDE.md ("Git commits").
- Nothing rebuilds anywhere in CI. `release.yml` fires on a `v*` tag (or
  manual dispatch), re-verifies tag == `resource.h` == exe version, and
  publishes the committed exe with `gh release create`, with
  `nutshell.exe.sha256` beside it since PR #87. v1.3.14 (tag at `ce84b54`,
  2026-12-05) was the first release since v1.1.21 and the first run of the
  `.sha256` step; both assets published, workflow green. v1.3.46 and v1.3.50
  followed on 2026-12-24, and v1.3.54 and v1.3.55 on 2026-12-28, v1.3.56 on 2026-12-29, and v1.3.58 on 2026-12-30, the latest (v1.3.57 was merged and never tagged). A release tag needs the maintainer's word.
- CodeQL (`codeql.yml`) runs on pull requests and on pushes to `main`,
  builds `make test` on ubuntu; since 2026-09-24 it installs `libssh2-1-dev`
  too, so the SSH files are scanned for real. `src/ui` is still never
  scanned (Win32 only), so neither is the Win32 half of a feature, such as
  the telnet socket backend `src/ui/telnet_io.c`.
- Dependabot (`.github/dependabot.yml`): github-actions only, weekly, all
  actions grouped into one pull request, open-pull-requests-limit 1. A
  merged actions-only bump triggers just the CodeQL push run; no release.
- The desktop integration gate and its self-hosted runner were removed on
  2026-09-15. `tests/integration/` is manual; never wait on a runner.

## GitHub API quirks seen here

- `list_pull_requests` returns `merged: false` even for merged pull
  requests when a `fields` subset is requested; use `merged_at` instead.
- Check runs on a pull request head come from `pull_request_read` with
  `get_check_runs`; the seven checks on any change, an actions-only one
  included, are `Version bump`, `Native tests`, `analyze` (CodeQL build+scan),
  `CodeQL` (upload), `Sanitizers`, `Lint` and `Fuzz`. On an actions-only bump
  `Native tests` and the three quality jobs skip their work (still green)
  unless the bump touches their own workflow file (`checks.yml`,
  `quality.yml`). Only the first two are required. A draft has `Version bump (waits
  for ready)` in place of the first.
- `gh pr edit` fails with a projectCards GraphQL error. Update a body with
  `gh api -X PATCH repos/umbongo/nutshell/pulls/N -F body=@file`.
- In Claude Code's auto permission mode the classifier refused
  `gh pr ready N` as a merge without review (reported 2026-10-19); on
  2026-11-12 it accepted it after the maintainer's explicit go-ahead in the
  session (*reported*). Later on 2026-11-12 it refused `gh pr ready` after
  "proceed and merge", given before PR #96 existed, and accepted it after
  "Merge it" with PR #96 in play. Since 2026-11-28 the maintainer's rule
  is "Always merge when ready" (CLAUDE.md, "Branches, pull requests and
  the merge gate"), given in the session that merged #123 and #124 that
  way; a later session that the classifier refuses reports the green
  checks and leaves `ready` and `merge` to the maintainer.
- A CodeQL finding on a pull request: read the SARIF before changing code
  (`gh api -H "Accept: application/sarif+json"
  repos/umbongo/nutshell/code-scanning/analyses/<id>`; ids from
  `.../code-scanning/analyses?ref=refs/pull/N/merge`). CodeQL reads the
  sources, not the exe. `cpp/use-after-free` fires on a growable buffer that frees its
  field and later reads it; the form it accepts swaps the new block into
  the field before freeing the old one through a local.
- **A pull request's CodeQL run reports only alerts on the lines it
  changed.** Alert #30 opened in the push run on PR #101's merge while the
  PR's own analysis, with the same CodeQL 2.27.5, had `results_count` 0
  (code-scanning analyses API); its flow runs through `loader.c` lines last
  changed in 2026-03 and 2026-09, and main's previous push run (2.27.4) did
  not flag it. The PR's SARIF carries the `codeql-action/pr-diff-range`
  extension (diff-informed analysis); #30 came from `codeql/cpp-queries`
  1.10.1 tracking flow through character types, and was dismissed as a false
  positive (it writes the preserved DPAPI blob). So a new alert on old code
  shows only on `main`; the `feature-workflow` standing rule reads it after
  every merge.
- Moving a file closes its alerts as "fixed" and opens new numbers for the
  same lines (#12 became #27 when `markdown.h` moved to `src/core`). Check
  an alert's history before calling it new.
- `cpp/world-writable-file-creation` fires on a plain `fopen(path, "w")` or
  `"w+"`, test files included. A test that creates a file opens it with
  `test_fopen_private()` (`tests/test_framework.h`, 0600 on POSIX, write-only)
  and reopens it with `fopen(path, "r")` to read it back (0499c11, PR #81).
  A test-only fix changes nothing the `Version bump` check looks at, so it
  needs no bump or rebuild.

## Open items worth knowing before starting work

See the "Open" list in the notes document for the authoritative version.
As of 2026-12-30 (`main` at v1.3.58 since PR #199; last release v1.3.58; no other open
pull request and no open CodeQL alert):

- **No reconnect by itself after a sleep** (maintainer, 2026-12-30): `[Connection lost]` is what they
  expect then, and they start the reconnect themselves.
- **OpenAI's speech voices stay** (maintainer, 2026-12-28), although OpenAI shuts
  down `gpt-4o-mini-tts` on 2027-01-06: they expect a new model to pick from the
  list. Do not remove the row or offer to. The code lists a new model by itself only if its id
  contains "tts" (`src/core/voice_lists.c`), and it works only on `/v1/audio/speech`; OpenAI's
  named replacement, `gpt-realtime-2.1-mini`, does neither.
- **Windows testing**: on 2026-12-23 a session ran every open check it could
  on v1.3.42 and v1.3.43, for the first time since the logs began; the faults
  it found were fixed in PRs #173 and #174. What needed the maintainer was one
  list, `docs/test-log/your-checks.md`; on 2026-12-28 they closed all of it, most
  of it tested and the rest accepted untested, so do not ask for those checks
  again. Which were tested was not recorded, so no log proves: real speech
  and AI providers (the Mistral stream parser included, since its stand-in was
  written here), real speakers and headsets, an input method, SSH to a Windows
  server.
- **Look and feel is settled in use, not in screenshots**: the maintainer saw
  pictures of PR #166's keys in all four themes before the merge, and still
  changed their shading, frame and Send key once they used the build (PRs
  #168, #169, #170).
- **The todo list is being worked in batches of one pull request**
  (maintainer, 2026-11-28), quick wins first; the voice follow-ups are
  held back. The web tools (`web_search`, `web_fetch`) are gone since v1.3.56
  (maintainer, 2026-12-28: "remove the feature from the codebase. if the user wants web access it can
  craft the right command and have the terminal execute it"): do not bring them back. Batch 1 was PR #122. Check `gh pr list` and
  `~/nutshell-wt/*` before starting an Open item: a branch may hold it.
- Still open and larger: the approved network-device command levels
  (`docs/superpowers/specs/2026-12-21-network-cli-classification.md` section 9;
  PR #167 only moved today's rules into tables); `run_command` live rounds on
  five of six providers; the key-gated harness cases (the `ai` tier,
  `97-voice.ps1`); security review L1-L5 and L8 (the rest of M2, and L7, went
  with the web tools); the IME; grapheme clustering; sub-project 3 needs a spec
  first.
- **Parked branches**: `fix/voice-self-interrupt` (pushed, 16 commits ahead of
  `main`, parked since 2026-11-28) and, on `automaton` only when last seen on
  2026-12-13, `docs/voice-realtime-speech-spec` (1 commit). `feat/wide-chars`
  is still on the remote; all 16 of its commit subjects are in `main` (PR
  #149), so it can go when the maintainer says so.

`chat_listview.c` is 5,914 lines, `settings.c` 5,408, `ai_chat.c` 3,496 (the nine
`ai_chat*.c` files 9,687) on 2026-12-29. `window.c`, 8,200 lines until then, is 2,857: twelve
`window_*.c` files took the rest, and `window_internal.h` holds what they share.

## Local shell and keys, facts that outlive the session

- **An administrator shell is the same exe started again** through Windows's
  prompt (`--admin-shell`, v1.3.52; `src/ui/admin_pty.c`,
  `docs/superpowers/specs/2026-12-26-admin-local-shell-design.md`). `main()`
  must reach that branch before it opens a window, the config or a log. No test
  can answer the prompt: the harness exe (`make harness-exe`) takes
  `NUTSHELL_ADMIN_SEAM` in its place.
- The shell resolver order (`src/core/local_shell.c`, v1.2.14): profile
  command, then PowerShell 7, Windows PowerShell, Git for Windows bash, MSYS2
  bash, cmd -- only shells installed on the PC, absolute paths only. busybox
  was removed as a shell on 2026-09-24 by the maintainer's decision (the
  classifier still knows the `busybox` command on remote hosts). PowerShell
  and cmd local sessions are locked to the unresolved (strictest) ruleset.
- Secrets are per-user DPAPI (`$dpapi$v1$`) since v1.2.14; the config stays
  beside the exe and travels, a blob another PC or user cannot decrypt is kept
  verbatim and written back. Legacy `$aes256gcm$v1$` blobs are read once and
  migrated. No ACL checks on the config (maintainer's decision).
- Platform auto-detection may only ever move a session to a stricter ruleset
  after its first resolution (v1.2.14); host output never loosens it.
- ConPTY, measured by `make wintest`: `0x7F` is Backspace, `0x08` is
  Ctrl+Backspace, `?1049h` is forwarded to the terminal, `?1h` is not, no
  DSR/DA query on open, a lone ESC arrives as Escape. Never answer `?9001h`.
- The message loop runs `TranslateMessage` first, so a handled key-down does
  not stop its `WM_CHAR`; `window_keys.c` removes the queued character by scan
  code. Alt chords are sent and also passed to `DefWindowProc` so a lone Alt
  tap still opens the menu.
