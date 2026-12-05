# Retrospective, 2026-12-05: seventeen merges, the first release since September, and eight agents on four cores

**Status**: DRAFT until its pull request is merged; the merge is the review.
**Covers**: merges into `main` after the 2026-11-28 marker `4897425` (PR #122) up to
`ce84b54` (PR #138): #123 to #140, 2026-11-28 to 2026-12-05 (17 merges; #132, a Dependabot
bump, is still open).
**Method**: full clone on `automaton`, in a worktree; `git log --merges --first-parent
4897425..origin/main`; `gh pr view` for each pull request (dates, size, commits, body); the
notes document; every file under `.github/workflows/` and `.github/scripts/`; the process
sections of CLAUDE.md, the four skills and `MEMORY.md`; open code-scanning alerts;
`gh release view v1.3.14`; `repo-status` step 7; `token-usage.py` over the window since
2026-11-28T07:25 UTC; for the concurrency section, `sar` (`/var/log/sysstat/sa*`), live
samples (`uptime`, `free`, `vmstat 1 5`, `ps`, `/proc/pressure/*`) and the main session's
transcript and its 105 sub-agent transcripts of 2026-12-03 to 05, parsed for timings,
waits, background commands and costs. `make test`, `wintest` and `selftest-wine` were not
run (docs-only change, and the box was busy with other agents); the native count is PR
#138's hosted `Native tests` job. `check-version.sh origin/main` passes. Written by
claude-opus-5-5; a Sonnet agent drafted the merge record and the PR-body follow-ups; a
Fable critic reviewed the process edits (`.claude/CHANGELOG.md`, 2026-12-05). The
maintainer asked for it after PR #138, with an extra brief on concurrent work and the VM.

## 1. Numbers

| Measure | 2026-11-28 | 2026-12-05 |
|---|---|---|
| Version on `main` | 1.3.2 | 1.3.14 |
| Merges in the period | 20 | 17: 11 code (#123, #126, #129 to #131, #133 to #135, #138 to #140), 5 docs or process (#124, #125, #127, #136, #137), 1 tests only (#128) |
| Native tests, hosted (real libssh2) | 4,673 run, 3 skipped | 5,159 run, 0 failed, 3 skipped (#138 head) |
| Native tests, stub on `automaton` | 4,632 | 5,117 run, 0 failed, 3 skipped |
| `wintest` (Wine) | 257 run, 6 skipped | 312 run, 0 failed, 8 skipped |
| `window.c` / `chat_listview.c` lines | 6,698 / 4,913 | 7,332 / 5,141 |
| `settings.c` / the eight `ai_chat*.c` files | 4,164 / 8,268 | 4,469 / 8,504 |
| Commits per code PR | 3 to 52 | 2 to 51 (#130: 51, #129: 48, #131: 25) |
| Lines added, largest PR | +13,792 (#117) | +5,336 (#131); #138 +4,909; #129 +4,846 |
| Exe commits in the period / all time | 23 / 224 | 12 / 236 |
| Opened to merged, code PRs | 18 min to 2 h 57 min | 4 min to 2 h 54 min (#138, rebased onto #139 and #140); nine of eleven under 30 min |
| Windows test logs open / done | none yet (the log began in #125) | 23 open, 3 done (v1.3.9, v1.3.10, v1.3.11) |
| Open CodeQL alerts on `main` | 0 | 0 |
| Last release | v1.1.21 (2026-09-14) | **v1.3.14** (2026-12-05, tag at `ce84b54`, `release.yml` green, `.sha256` published) |
| Open pull requests | 0 | 1: #132 (Dependabot, CodeQL action 4.39.4 to 4.39.5, all checks green since 2026-12-03) |
| Never-pushed branches on `automaton` | 4 live | 8 local-only: `fix/small-a` to `-d`, `fix/small-batch`, `docs/ai-command-marker`, `docs/ai-settings-tool` (all in flight today) and `docs/voice-realtime-speech-spec` (1 commit, 2026-11-25) |
| Notes document, lines | 1,208 | 1,215 before this compaction, 1,251 after |
| `fuzz-weekly.yml` | 2026-11-23 green | 2026-11-30 green |
| Root filesystem on `automaton` | 25 % of 249 GB | 23 % |

### Token use, the window that judges the 2026-11-26 loop change

`docs/token-usage/2026-12-05-seventeen-merges.json`, 2026-11-28T07:25 to 2026-12-05T08:50
UTC: 7.1 days, 189 agents (37 implementers), 7,165 requests. The detail is in
`docs/token-usage/README.md`.

| Measure | Baseline (11-21 to 26) | First window (11-26 to 28) | This window |
|---|---|---|---|
| Controller cost per implementer agent | 1.25M | 3.18M (2 implementers) | 1.23M |
| Controller share of the index | 40 % | 34 % | 27 % |
| Idle cache rewrites | 106 (15 %) | 3 (3 %) | 22 (3 %) |
| Compactions | 4 | 1 | 6 |
| Sub-agent start-up, median | 56k | 54k | 49k |
| By model | Opus 56 %, Sonnet 38 %, Fable 6 % | Fable 44 %, Opus 32 %, Sonnet 24 % | Sonnet 41 %, Opus 39 %, Fable 20 % |
| Cost index, total / per merge | 242.5M / 14.3M | 18.6M / 3.7M | 166.0M / 9.8M |

The loop change kept its first promise (the idle rewrites stay near 3 %, down from 15 %) and
cut the controller's share from 40 % to 27 %, but the controller's cost per implementer is
level with the baseline, not 14-17 % lower. The per-merge figure is not comparable: the
window holds four feature series built and merged inside it and the start of three more that
merge after it.

## 2. Concurrent work, and whether a bigger VM would help (the maintainer's brief)

> "Evaluate how concurrent tasks are going and what can be done to improve their
> performance while using tokens effectively." "automaton is a VM running on hyper-v, I can
> increase resources on it."

### What ran on 2026-12-05

85 sub-agents between 03:57 and 08:51 UTC, 676 agent-minutes, from a single main session
(this one's parent): three feature branches in parallel (light palette, ConPTY anchoring, the
terminal and SSH batch), then the AI assistant batch, four small-fix worktrees, a spec writer,
and reviewers. Agents running at once, per 10 minutes: 3 to 5 from 05:30 to 07:20, 2 from
07:30 to 08:20, then 8 at 08:39.

### The host under that load

| Time (UTC) | Agents at once | CPU busy, 10-min mean | Load average | Memory available, lowest |
|---|---|---|---|---|
| 05:50-07:30 | 3 to 4 | 39 to 50 % | 1-min samples 0.4 to 5.1 | 5.3 GB (all day) |
| 08:30-08:50 | 7 to 8 | 65 % (08:40), 74 % (08:50) | 18.56 at 08:42 (main session); `sar` 10.29 at 08:40 | unchanged |
| 08:50 (sample) | 5 | `vmstat`: 78-84 % user, 13-20 % idle, run queue 3-10 | 7.23 (5-min) | 5.8 GB; swap-in 0 |

- CPU pressure (`/proc/pressure/cpu`, "some") averaged 37 % over the 5 minutes to 08:50:
  for over a third of that time at least one runnable task was waiting for a core.
- Memory pressure was 0 and swap-in negligible (23 pages/s at most all day; the 496 MB in
  swap is old). No OOM kill in the kernel log since 2026-11-28 (`journalctl -k`; `dmesg` is
  not readable here). The 2026-11-28 OOM kill was an unbounded `make -j release`.
- The CPU work is the compilers: four parallel `cppcheck -j4` lint gates were the top of
  `ps` at 08:50, beside the MinGW release builds and native test builds of other worktrees.
  Wine runs are mostly waiting, not computing.
- Under that load a clean `make -j3 release` took 2 to over 3 minutes and `wintest` 3 to 6.
  Every release link prints "using serial compilation of 19 LTRANS jobs": `-flto` without a
  job count runs the link-time step on one core while the other three idle.

**At that concurrency CPU is the limit; memory is not.** At three agents the four cores
are half used on average and saturated only while two builds overlap. At seven or eight the
run queue reached about 4.5 tasks per core at the peak, yet the 10-minute busy share was
65-74 %, not 100 %: the agents spend most of their time waiting on the model, not the CPU.
And it is rare: over the 9 days on disk (`HISTORY=7` keeps a week; older files are
leftovers), the CPU was over 50 % busy for six 10-minute intervals on 2026-11-28, three on
2026-12-05 and none on the seven days between, which peaked at 17 %. Steal and iowait read
0 (Hyper-V may not report steal). No build was timed on an idle host, so how much the load
slowed each build is not measured.

### Where the agents' time and tokens went while waiting

- **Long commands went to the background, and the waits around them cost tokens.** A Bash
  call without a `timeout` is moved to the background after 120 s. 56 calls in 29 agents
  were moved that day; the agents then waited with `sleep` monitors, `tail` and `ps` polls
  and 228 Monitor calls. Turns that only waited or answered a stale notice cost about 5.6M
  of the 54.7M cost index that day's sub-agents used: **10 %**. One implementer (fixes
  Task 5) made 218 requests and spent 2.07M on waiting, more than most whole tasks. Not
  all of that is saved by waiting in the foreground instead: a block over 5 minutes lets
  the agent's prompt cache expire, and its next request rewrites the context (about 0.2M
  for a 150k context) where the polls had kept it warm. The net saving is smaller than
  10 % and is not measured; `token-usage.py` has no wait-turn measure yet.
- **Nine agents stayed alive after their report.** A Monitor watch notifies again at its
  expiry (3 to 20 minutes) and a background command when it exits; each notice woke an agent
  that had already handed back, and the harness made it hand back again. The main session
  stopped nine with `TaskStop` (implementers of anchor Task 3, AI Tasks 3 and 5, fixes
  Task 5; the anchor and fixes build agents; the fixes fix wave; small batches B and C).
  At least two answered two or three stale notices each before they were stopped.
- **The Wine queue was policed by hand.** Each agent wrote its own `ps`-polling loop to wait
  for another worktree's `wintest` or `selftest-wine`: about 42 agent-minutes of foreground
  waiting across 18 agents (an upper bound: some loops waited for the agent's own run). Two
  facts make part of that wait needless: `selftest-wine` already runs in the worktree's own
  prefix (`build/wineprefix`, Makefile line 505), so it never needed to queue behind another
  worktree; only `wintest` uses the shared `~/.wine`. And within `~/.wine`, `wintest` writes
  fixed temp names (`C:\users\thomas\Temp\nutshell_wintest_pty.txt`), so two runs at once
  would collide, which is why the queue is needed at all.
- **One agent tried to kill processes it may not have started**: `kill <pids>; pkill -x cc1
  -u thomas -n` while waiting for a build, where `pkill -n` picks the newest compiler of any
  worktree. The auto-mode classifier refused it.
- **Shared log names.** Agents wrote logs to fixed names in `/tmp/claude-1000` (`wt.log` by
  three agents, `st.log`, `rel.log`, `w.log`, `lint.txt` by two or three). No overlap in time
  was found, but two agents running at once would read each other's results.

### Fixers, reviews and the controller

- Fresh fixers cost 0.33M on average (9 that day); the two warm resumes of an implementer
  for a fix round cost 0.06M and 0.10M. Across the window the script's fix class (fix waves,
  fresh fixers, resumed rounds) is the largest sub-agent class: 25 % of the index, 65
  agents, against 17 % for the 37 implementers.
- Reviews: Opus task reviews averaged 0.36M (21); the three Fable final reviews 1.4M on
  average (peaks 316k and 330k of context; the fixes branch's package was 390 KB).
- Sonnet implementers averaged 1.06M. Model choice per role looks right: Sonnet writes, Opus
  reviews at a third of an implementer's cost, Fable's single final review per branch is the
  dearest single agent; each of the three had a fix wave after it.
- The main session compacted four times in this session (once on 2026-12-04, three times on
  2026-12-05 at 05:00, 06:11 and 08:10) with a peak context of 967k, and cost 14.6M on
  2026-12-05, 21 % of that day. Running three feature branches and four fix worktrees from one
  controller is what fills it.

### Would more cores or memory help?

**More cores would help only on the few days that run seven or eight agents at once; more
memory would not help today.**

- **Cores.** At the 08:40-08:50 peak, 8 vCPU would roughly halve the run queue, and builds
  and lint gates in that window would finish sooner. On the other seven days in the record
  the CPU never passed 17 % busy, and at three agents half of it was free. The token cost of
  the waiting is addressed by the brief lines (recommendation 1), not by cores. If the host
  has 8 physical cores to spare, **8 vCPU** is a cheap insurance for days like today; it is
  not needed for the usual load. Hyper-V gains nothing from more virtual processors than the
  host has free cores.
- **Memory.** Not needed: 5.2 GB or more was available all day, used memory peaked at
  about 2.2 GB, commit at 48 %, memory pressure 0. Raise it (to 10-12 GB, or a Dynamic
  Memory maximum) only together with more cores and a parallel LTO link
  (recommendation 4), since eight compilers and parallel links at once are what an
  unbounded `make -j release` showed on 2026-11-28 (OOM kill).

### Recommendations, ranked by benefit per cost

1. **Briefs that build or run Wine: foreground with a 10-minute timeout, no polling or
   Monitor, no hand-back while a command runs** (applied: `feature-workflow`, "Running a
   plan"). Cost: a paragraph in each brief. Benefit: fewer wait turns and no agents left for
   the main session to stop.
2. **Run `wintest` in the worktree's own prefix**: `WINEPREFIX="$PWD/build/wineprefix"
   xvfb-run -a make wintest` (applied: CLAUDE.md "Building on Linux", the skill, memory).
   The recipe runs bare `wine`, which inherits `WINEPREFIX`, so no Makefile change, bump or
   exe is needed; `build/wineprefix` is the prefix `selftest-wine` already makes, already
   gitignored, with the same default DPI as `~/.wine`. Cost: about 690 MB and a minute on
   the first run per worktree. Benefit: no worktree waits for another's Wine run, and no
   hand-written queue. Unproven until the first run: that `wintest` passes in a fresh
   prefix as it does in `~/.wine` (a difference is reported, per the skill).
3. **Resize the VM to 8 vCPU** if the host has the cores and days like 2026-12-05 are
   meant to recur (the maintainer's click). Memory stays at 8 GB unless recommendation 4
   lands.
4. **Measure, then maybe `-flto=auto` (proposed, a Makefile change in a later code PR).**
   Every release link prints "using serial compilation of 19 LTRANS jobs". First time the
   link step separately from `upx --best --lzma` in one build; only if LTRANS is a large
   part, try `-flto=auto` with a `+` on the link recipe so it takes jobserver slots rather
   than every core (GNU Make 4.3 passes the jobserver only to `+` or `$(MAKE)` recipes; the
   critic's reading, not tested).
   Not a byte-identical check: that needs two builds of one version.
5. **Optional: `make -j3 -l4`** in briefs, so make holds new jobs while the load average is
   above 4, instead of any cap on how many agents run.

Considered and dropped after the critique: a lock (`flock`) around `wintest` (a lock fd
inherited by Wine children could block every later run, and it binds only briefs that carry
it); moving the per-worktree prefix into the Makefile (redundant with recommendation 2);
running `wintest` only once per branch (it is each task's only MinGW
`-Wconversion -Wshadow -Wpedantic` compile, so a break would surface after the final
review); a fixed cap on concurrent compiling agents (the data shows waiting on the model,
not falling throughput).

## 3. Findings, ranked by the cost of not acting

**F1. v1.3.14 is released with most of its Windows checks unrun.** The release was the
maintainer's call and closes the oldest Open item (no release since v1.1.21). But 23 test-log
files are open: v1.2.89 to v1.3.8 and v1.3.12 to v1.3.14; only v1.3.9, v1.3.10 and v1.3.11
are settled. Wine is not Windows (PR #90): a launch failure on the maintainer's Windows 11
would now reach anyone who downloads the release. The three newest logs (palette, ConPTY
anchor, terminal and SSH) and PR #138's request for a `mingw32-make test` are the cheapest
check of what was just published. *Action:* a short Windows session on v1.3.14, newest first.

**F2. Waiting cost about a tenth of the sub-agents' tokens on 2026-12-05, and it kept
agents alive after their report** (section 2). *Action:* applied, recommendation 1.

**F3. Wine runs queue by hand, and needlessly for `selftest-wine`** (section 2). The memory
said "one Wine run at a time: the prefix is shared"; that was true of `wintest` only, and
only because it ran in `~/.wine`. *Action:* applied, recommendation 2.

**F4. Eight agents on four cores saturate the CPU on the rare days that run them; memory
is idle** (section 2). *Action:* recommendation 3, the maintainer's decision.

**F5. Fixing costs more than implementing.** 25 % of the index went to fix agents against
17 % to implementers. Part of it is the rule working (every Opus task review finds
something, and the findings are fixed), but a fresh fixer costs three to five times a warm
resume. The skill already prefers a resume when the implementer finished a few minutes ago.
On 2026-12-05 the eight fresh fixers started 3 to 7 minutes after their implementer's last
request; in four of them (3 to 4 minutes) the implementer's 5-minute cache was still warm,
and a resume would have saved roughly 0.25M each, about 1M in all. *Action:* none to the
rule; the main session can check the gap before choosing (a minute or two of the review's
time decides it).

**F6. One controller for seven worktrees fills its context.** Three compactions in one
morning, peak 967k. The ledger files kept the runs straight through them. *Action:* none;
noted for the maintainer: two feature series at once fit in one controller's morning, four
did not without compactions.

**F7. Parallel branches touching the same files cost a rebase and a rebuild.** #138 waited 2
h 54 min while #139 and #140 merged first; a rebase agent (17 minutes) and a second build
followed. *Action:* none; the cost was one agent and is expected when branches run in
parallel.

**F8. Dependabot #132 has been green and unmerged since 2026-12-03.** *Action:* the next
session with merge rights updates the branch and merges it (`feature-workflow`,
"Dependabot").

**What went well:** the first release since September, through the untried `.sha256` step,
first time; v1.3.11's Windows checks walked through and passed; no CodeQL alert; the native
suite grew by 486 tests to 5,159; the test-log rule now keeps hand checks to what automation
cannot reach.

## 4. Changes in this pull request

- Notes document: the header's counts and version; a merge record for #123 to #140 in Done;
  the "PR pending" labels on v1.3.5, v1.3.7 and v1.3.8 replaced with #129, #130 and #131; the
  release item closed; three Open items added from the PR bodies (harness cases never
  written or run for #129 and #140; a `mingw32-make test` for v1.3.14; the mouse drag past
  column 223). No Open item that an in-flight branch edits was touched.
- `MEMORY.md`: the marker moves to `ce84b54`; the release; the host's size, load and the
  `sar` files; the Wine prefix fact corrected; how a sub-agent's long command, Monitor and
  `TaskStop` behave; the test baselines; the Open summary.
- CLAUDE.md ("Building on Linux"): `wintest` in the worktree's own prefix, and
  `wineserver -k` scoped to it.
- `feature-workflow`: the brief lines for builds and Wine; step 7's "only safe wait" is the
  main session's. `checkpoint`: host load measured at each retrospective.
- `docs/token-usage/`: the window file and its section in the README.

## 5. Critique

A Fable critic (claude-fable-5-2, high effort) read the skill diff, the proposals and the
memory entries, and returned 14 findings. 13 were accepted and changed the artefacts: the
`flock` queue became the per-worktree prefix, "TaskStop everything" became "no hand-back
while a command runs", the VM case was narrowed to cores on rare days, the cap and
wintest-once proposals were dropped, and several facts were corrected (`HISTORY=7`, total
not user CPU, moved-not-killed past the timeout). One was already pending (the changelog
entry). Each disposition is in `.claude/CHANGELOG.md`, 2026-12-05.
