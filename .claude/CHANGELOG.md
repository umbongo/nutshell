# Change log — project memory and skills

Every change to `.claude/memory/` or `.claude/skills/` gets a dated entry
here in the same commit. Newest first. Git history has the diffs; this file
has the why.

## 2026-12-30 — v1.3.58 released

On the Windows box. Models: claude-opus-5-6.

- **`memory/MEMORY.md`**: v1.3.58 is the latest release; v1.3.57 was never tagged. The maintainer does not
  want a tab to reconnect by itself after a sleep.

## 2026-12-30 — the test gaps of PR #199

On the Windows box. Models: claude-opus-5-6.

- **`memory/MEMORY.md`**: the new test counts (native, `wintest`, 111 harness gate cases) and the hosted
  Windows job.

## 2026-12-29 — window.c split

On the Windows box. Models: claude-opus-5-6.

- **`memory/MEMORY.md`**: `window.c` is 2,857 lines, with twelve `window_*.c` files beside it; the
  queued character is removed in `window_keys.c`.

## 2026-12-29 — v1.3.56 released

On the Windows box. Models: claude-opus-5-6.

- **`memory/MEMORY.md`**: v1.3.56 is the latest release. The whole gate tier passed on it first
  (`docs/test-log/harness.md` check 1). A new loopback test server's key has to be known before the run.

## 2026-12-29 — the documentation checked against v1.3.56

On the Windows box. Models: claude-opus-5-6 (edits); claude-sonnet-5-6 (the check).

- **`memory/MEMORY.md`**: the test counts and file sizes; `main` at v1.3.56; the OpenAI voices
  stay (the maintainer's ruling of 2026-12-28); security review M2's rest and L7 went with the web
  tools; Win32 tests find their windows with `own_window()` (PR #196).
- **`skills/repo-status`**: `v1.3.11` and `v1.3.46` among the snapshot branches; releases are
  measured, not listed (it still said v1.1.21 was the only one).
- **`skills/feature-workflow`**: three names are both a branch and a tag, not two.

## 2026-12-28 — the web tools are gone

On the Windows box. Models: claude-opus-5-6.

- **`memory/MEMORY.md`**: the todo-list entry no longer holds back the web tool items. The maintainer
  had `web_search`, `web_fetch` and the Web access page removed; the AI uses a terminal command instead.

## 2026-12-28 — v1.3.55 released

On the Windows box. Models: claude-opus-5-6.

- **`memory/MEMORY.md`**: v1.3.55 is the latest release. The whole gate tier passed on it first
  (`docs/test-log/harness.md` check 1).

## 2026-12-28 — the maintainer closed the hand checks

On the Windows box. Models: claude-opus-5-6.

- **`memory/MEMORY.md`**: the Windows testing entry. The maintainer closed all of `your-checks.md`
  ("close out all these tests, ive tested most of them, i dont want to test the rest"). The entry
  keeps what no log proves.

## 2026-12-28 — v1.3.54 released

On the Windows box. Models: claude-opus-5-6.

- **`memory/MEMORY.md`**: v1.3.54 is the latest release. The whole gate tier passed on it first
  (`docs/test-log/harness.md` check 1).

## 2026-12-28 — a retrospective is asked for after every 20 merges; retrospective of PRs #186-#189

On the Windows box. Models: claude-opus-5-6 (retrospective, edits); claude-fable-5-2 (critique,
two rounds).

The maintainer asked for a retrospective after PR #189 ("Run it") and, while it was being made: "only
ask for a retro after every 20 merges, commit that to mem".
`docs/retrospectives/2026-12-28-four-merges-retrospective.md` has the measurements.

- **`CLAUDE.md`**, **`memory/MEMORY.md`**, **`skills/checkpoint/SKILL.md`** and
  **`skills/feature-workflow/SKILL.md`** (step 9, Standing rules): the ask comes at the 20th, 40th, 60th
  merge since the marker. That is a reading of "every 20 merges", and needs no record of a no. Gone: the
  ask after each merge and after a pull request closed unmerged (2026-11-04), and "the count never
  triggers an ask" (2026-11-21). Only a retrospective moves the marker, not a checkpoint.
- **`memory/MEMORY.md`**: the marker moves to `2ce5d3b3` (4 merges); baselines 6,088 hosted, 6,084
  and 407 on Windows, 100 harness cases; an upgrade is rehearsed with a config the old exe saved;
  OpenAI's speech shutdown on 2027-01-06; sizes; the history of the
  cadence before 2026-12 is shortened.

The maintainer's rulings on proposals P-a to P-g ("yes to all", 2026-12-28), in the same pull request:

- **`CLAUDE.md`** and **`skills/feature-workflow/SKILL.md`**: an "Open items" line in every code pull
  request body (P-b); a test failure seen twice is explained before the next code merge (P-e); the whole gate
  tier runs on a version before it is released (P-f). P-a and P-c are dropped.
- **`skills/checkpoint/SKILL.md`**: it reads the "Open items" line.
- **`memory/MEMORY.md`**: the exe stays built on the Windows box (P-d); wait on Defender (P-g).

Critique, two rounds by claude-fable-5-2 (the retrospective's section 5 has them): on the retrospective and
its cadence, six findings, five accepted and one in part; on the rulings, seven, six accepted and
one in part.

## 2026-12-27 — `Version bump` waits until a pull request is ready

Models: claude-opus-5-6 (edit), claude-fable-5-2 (review).

The maintainer asked why GitHub kept sending "run failed" e-mails: the last five failed runs were
all `Version bump` on drafts, red by design until the bump.

- **`skills/feature-workflow/SKILL.md`** (steps 6, 7 and 9) and **`memory/MEMORY.md`** (the merge gate): on a
  draft the job passes under the name `Version bump (waits for ready)`; `gh pr ready` runs the
  real, required check. `.github/workflows/checks.yml` and `CLAUDE.md` change with them.

## 2026-12-26 — retrospective of PRs #163 and #176-#185

On the Windows box. Models: claude-opus-5-6 (retrospective, edits); claude-fable-5-2 (critique,
one round).

The maintainer asked for a retrospective after PR #185 ("Run it").
`docs/retrospectives/2026-12-26-ten-merges-retrospective.md` has the measurements.

- **`memory/MEMORY.md`**: the last-retrospective marker moves to `787630ed` (10 merges); baselines
  6,027 hosted, 6,023 and 404 on Windows, 98 harness cases; where to read how the harness is
  started; Defender stopped an old exe; `ns_show_painted()`; the administrator shell is the same exe
  started again; v1.3.50 is the latest release; the Open summary and sizes.
- **`skills/checkpoint/SKILL.md`**: name the version the whole harness gate tier last ran on, read from
  `docs/test-log/harness.md`; move settled test logs that `your-checks.md` does not name to `done/`.

Critique, one round by claude-fable-5-2, eleven findings (the retrospective's section 5 has them):
nine accepted, two in part.

## 2026-12-26 — the unreliable Windows tests

Models: claude-opus-5-6 (edit).

- **`memory/MEMORY.md`**: the note that three `wintest` tests fail or hang for outside reasons
  goes, because v1.3.51 fixes them. In its place, what caused it: the clipboard needs
  `clip_open()`, and a WebSocket test server must not send a large message before the client
  receives.

## 2026-12-24 — the v1.3.46 backup branch

Models: claude-opus-5-6 (edit).

- **`memory/MEMORY.md`**: `v1.3.46` (at `4a25afee`, the merge of PR #178) joins the snapshot
  branches that are never deleted. The maintainer asked for it as a long-term backup once the
  white flash at start-up was gone.

## 2026-12-24 — retrospective of PRs #161, #162 and #164-#175

On the Windows box. Models: claude-opus-5-6 (retrospective, edits); claude-sonnet-5-6
(matching the Open items with the test logs); claude-fable-5-2 (critique, one round).

The maintainer asked for a retrospective after PR #175 ("Run it").
`docs/retrospectives/2026-12-24-fourteen-merges-retrospective.md` has the measurements.

- **`memory/MEMORY.md`**: the last-retrospective marker moves to `14984978` (14 merges); the
  Windows box builds the exe since v1.3.32, with MSYS2's libraries (OpenSSL 4.1.1, zlib 1.4) and
  not the `vcpkg.json` pins, and what does not run there; the wintest manifest, the tests that fail
  for outside reasons, the loopback `sshd`, and `file_replace()`; baselines 5,997 hosted, 5,993 and
  386 on Windows, 96 harness cases; never `--auto`; no run-time file but the config; the Windows
  checks run and the list of what is left; the parked branches, the Open summary and file sizes.
  Older baselines left to the retrospectives. The token window stays open.
- **`skills/feature-workflow/SKILL.md`**: `gh pr merge --match-head-commit`, never `--auto`
  (maintainer, 2026-12-20); a session on the Windows box runs the checks on the exe just built and
  commits the results with it (maintainer, 2026-12-22); there, the hosted source checks go green
  before the bump and build (`Lint` failed after the build in #166 and #170).
- **`skills/checkpoint/SKILL.md`**: "not measured" for token use and host load off `automaton`, and
  what a later window leaves out; compare the exe's libraries; `gh api` logs need
  `--allow-escape-sequences` in a newer `gh`.
- **CLAUDE.md**: the same two rules, quoted; the seven checks by name; where the exe is built and
  with which libraries; the test log is for what only a run on Windows can show, not only a person.
- **`docs/test-log/README.md`** and `your-checks.md`: brought up to date, with how a line is added.
- **`.github/workflows/fuzz-weekly.yml`**: a comment no longer counts the fuzz targets (it said
  seven; there are twelve). Nothing a workflow enforces changes.

Critique, one round by claude-fable-5-2, ten findings (the retrospective's section 5 has them):
nine accepted, one in part (a conflict between two pull requests that both edit
`your-checks.md` is accepted as rare). Three became recommendations or part of a proposal because
they change the gate, a repository setting or what is installed.

## 2026-12-13 — retrospective of PRs #132 and #141-#160

Session: https://claude.ai/code/session_01AHuBtC8v8JiKQA98PPMWmP, on `automaton`.
Models: claude-opus-5-5 (retrospective, edits); claude-sonnet-5-5 (measurements);
claude-fable-5-2 (critique, two rounds).

The maintainer asked for a retrospective after PR #160 ("Run the retro").
`docs/retrospectives/2026-12-13-twenty-one-merges-retrospective.md` has the measurements.

- **`memory/MEMORY.md`**: the last-retrospective marker moves to `3324269` (21 merges); the
  token window starts at 2026-12-13T15:14 UTC and the loop change's saving is recorded
  (controller per implementer 1.06M, -14%); auto-compaction fires at about 367k tokens in
  sub-agents too (measured from `compactMetadata`); `automaton` runs Ubuntu 26.04 and the
  mingw-w64 headers 13 fix (PR #147); `wintest` in a fresh prefix is proven; host load on 8
  vCPU; baselines 5,832 / 5,790 / 374; v1.3.14 still the last release, 16 builds unreleased;
  a new setting needs a row in the AI settings tool's table or never list; the parked and
  missing branches; the Open summary, test-log counts and file sizes.
- **`skills/feature-workflow/SKILL.md`**: unchanged. The first two commits added three
  rules (a spec's Status line records its approval; a `**Todo item**:` line and an "Open
  items" line in the PR body; a final review's findings file); after two critique rounds
  they left the skill and are the retrospective's proposals P-a to P-c for the maintainer.
- **`skills/checkpoint/SKILL.md`**: step 1 tightened (138 lines in all) and reads the merged
  PRs' commit subjects, tests-only ones included, for Open items (they found #145's and
  #154's closures), a diff only where a subject touches an item. Step 2, any claim that
  closes an item (a PR body's, a commit's or the measurer's own) is checked against the
  commits and every part of the item before it moves; a partial closure is rewritten to
  what remains, "partly closed by #N" (the measurement agent reported M2 and L7 closed; M2
  was closed in part, L7 not at all). Host load, agents stopped are counted from `tool_use`
  blocks named `TaskStop` and set beside each `SubagentHandback` (a text grep matched 62
  where there were 13). Step 4, `feature-workflow` is about 300 lines, not about 260.
- **`memory/MEMORY.md`**: the compaction entry no longer presents a findings file as the
  remedy; it points at proposal P-c.
- No change to CLAUDE.md or the workflows. Proposed in the retrospective, not applied: what
  "before any fix" requires of the main session (CLAUDE.md, "Quality checks"), and P-a to
  P-c.

Critique, two rounds by claude-fable-5-2 (the retrospective's section 5 has them in full).
Round 1, six findings, all accepted, five of them by rewording the added rules and the
sixth by marking them "not yet ruled on"; moving the `TaskStop` count into `token-usage.py`
was declined as a script change (recommendation 6). Round 2, seven findings, all accepted:
the three `feature-workflow` rules became proposals (1-3, 5); the markers were dropped, the
retrospective PR's merge being its review (4); the Open items check was reworded and its
example reattributed (6); `TaskStop` is counted from `tool_use` blocks (7). Two rounds is
the ceiling, so the proposals are the maintainer's to settle.

## 2026-12-06 — automaton has 8 cores

Models: claude-sonnet-5-5 (edit).

- **`memory/MEMORY.md`**: the VM entry says 8 vCPU (`nproc`) and 7.9 GB (`free -m`: 7,934 MB)
  on 2026-12-06; the maintainer resized it from 4 vCPU. The load figures after it were
  measured on 4 cores and stay as history.

## 2026-12-05 — retrospective of PRs #123-#140, concurrent agents and the VM

Session: https://claude.ai/code/session_01AHuBtCaWViDD7R37MENSWy, on `automaton`.
Models: claude-opus-5-5 (retrospective, edits); claude-sonnet-5-5 (merge record and PR-body
follow-ups); claude-fable-5-2 (critique of the process edits).

The maintainer asked for a retrospective after PR #138, with an extra brief: how concurrent
agents are going, how to improve them while using tokens well, and whether to give the
Hyper-V VM more resources. `docs/retrospectives/2026-12-05-seventeen-merges-retrospective.md`
has the measurements.

- **`memory/MEMORY.md`**: the last-retrospective marker moves to `ce84b54`; v1.3.14 is the
  first release since v1.1.21 and the first run of the `.sha256` step; `automaton` is a
  resizable Hyper-V VM, with its load on 2026-12-05 (CPU saturated at seven or eight
  agents, memory idle, saturation rare, `sar` keeps 7 days); the Wine sentence corrected
  (`selftest-wine` always had its own prefix; `wintest` now runs in the worktree's own
  prefix too); how a sub-agent's long command, Monitor and `TaskStop` behave; the main
  session's background wait is not a sub-agent's; test baselines 5,159 / 5,117 / 312; the
  token-use judgement of the 2026-11-26 loop change; the Open summary and file sizes.
- **`skills/feature-workflow/SKILL.md`** ("Running a plan"): every brief that builds or runs
  Wine says to run long `make` targets in the foreground with `timeout` 600000, never to
  poll its own command or start a Monitor, to run `wintest` in the worktree's own prefix,
  to write logs as `*.log` in the worktree, and not to hand back while a command runs.
  Step 7's "only safe wait" is now the main session's.
- **`skills/checkpoint/SKILL.md`** (step 1): host load from `sar` beside the agents running,
  and agents the main session had to stop, at every retrospective.
- **CLAUDE.md** ("Building on Linux"): `WINEPREFIX="$PWD/build/wineprefix" xvfb-run -a make
  wintest`, and `wineserver -k` scoped to that prefix.

Critique (claude-fable-5-2, high effort), each finding and its disposition:

1. The `flock` around `wintest` had no timeout and its fd would pass to Wine children, so
   an orphan could block every later run. *Accepted*: the lock is gone; finding 3 replaces
   it.
2. The lock bound only briefs that carry it, while CLAUDE.md's command stayed unlocked.
   *Accepted*: the command now lives in CLAUDE.md, and with per-worktree prefixes an
   unprefixed run no longer collides with them.
3. Cheaper: `WINEPREFIX="$PWD/build/wineprefix"` works without a Makefile change, since
   the recipe runs bare `wine`. *Accepted*: applied. Unproven until its first run that
   `wintest` passes in a fresh prefix; the skill says a difference is reported.
4. Past the 600000 timeout a command is moved to the background, not killed; a block over
   5 minutes expires the cache, so the 10% saving is not net. *Accepted*: memory, the
   skill, the retrospective and the token README say so; the list of long targets now
   names `test SAN=1` and `fuzz-run` too.
5. "TaskStop every background command" is unreachable (a deferred tool) and unsafe (it
   could stop a `make clean && make release` half way and leave the exe deleted).
   *Accepted*: "do not hand back while a command runs; start no Monitor"; `TaskStop` named
   as deferred, never on a release mid-run; memory says it stops a task by id.
6. The new bullet contradicted step 7's "the only safe wait is a background command (or
   Monitor)" and the same advice in memory. *Accepted*: both now say that is the main
   session's way.
7. The VM case rests on about 90 minutes in 9 days and the RAM half has no support; the
   CPU figures were `%user` only. *Accepted*: the recommendation is 8 vCPU only if such
   days recur, memory unchanged unless a parallel LTO link lands; figures corrected to
   65-74% total busy.
8. The cap of four compiling agents was not derived from the data. *Accepted*: dropped;
   `make -j3 -l4` noted as an option.
9. `-flto=auto` is unmeasured, may take every core per link without a `+` recipe, and a
   byte-identical check needs two builds of one version. *Accepted*: now "time the link
   first", with the `+`, and no byte-identical check.
10. Running `wintest` only once per branch drops each task's only MinGW strict-warning
    compile. *Accepted*: dropped.
11. P1 (per-worktree prefix in the Makefile with a lock) was redundant and needed a bump.
    *Accepted*: dropped in favour of finding 3.
12. The host-load step could not be repeated as written: `HISTORY=7`, no wait-turn measure
    in the script, no source for "agents running". *Accepted*: the step names the 7-day
    limit, the transcripts' timestamps and the `TaskStop` calls, and no longer asks for the
    wait cost.
13. `build/` is not ignored, so a log named otherwise would be a `??` line. *Accepted*:
    "`*.log` files inside the worktree".
14. The changelog entry was missing. *Accepted*: this entry.

## 2026-12-05 — the test log lists only what automation cannot reach

Session: https://claude.ai/code/session_01AHuBtCaWViDD7R37MENSWy, on `automaton`.
Models: claude-opus-5-5 (main session, the edits).

After walking through v1.3.11's checks the maintainer said "i dont want to run manual tests
if i can avoid it", asked what the v1.3.9 and v1.3.10 checks were for, and answered the
proposal to list only what automation cannot reach with "yes please, make that a standing
rule".

- **CLAUDE.md** ("Keep the Windows test log"), **`skills/feature-workflow/SKILL.md`**
  (step 8) and `docs/test-log/README.md`: a code pull request's test log holds only the
  checks no automated suite can reach (what Wine does not show, a real server, device or
  provider, look and feel); a change the tests cover exactly adds no file and says so in
  its body; a check the maintainer confirms through everyday use is recorded as passed
  through use without a test session.
- **`memory/MEMORY.md`**: the Windows-testing entry now says what was tested on
  2026-12-05 and states the rule; the `v1.3.11` backup branch moved to `b653373` at the
  maintainer's request ("sync it with the long term backup").
- Review by claude-fable-5-2 before the merge: results that claimed more than was shown were
  softened (v1.3.10's Ctrl+Backspace check is "not run", not "not needed"), the README
  defines `pass through use`, `not needed`, `not run` and `DONE`, and the stale dates in
  this memory were updated.

## 2026-12-05 — backup branch v1.3.11

Session: https://claude.ai/code/session_01AHuBtCaWViDD7R37MENSWy, on `automaton`.
Models: claude-opus-5-5 (main session, the edit).

The maintainer asked for "a new remote branch for long term backup". `v1.3.11` was pushed at
`474de76` (merge of PR #135, mouse reporting; `main` at v1.3.11). **`memory/MEMORY.md`**
("Repository facts") adds it to the snapshot branches that are never deleted.

## 2026-11-28 — the retrospective's recommendations R7, R3 and R4, accepted

Session: https://claude.ai/code/session_01AHuBtEd8Zi2fpsjiKHXZt4, on `automaton`.
Models: claude-fable-5-2 (main session, the edits); claude-sonnet-5-5 (the R4 test).

The maintainer answered the three recommendations of the 2026-11-28 retrospective that
needed a yes or no: "R7. Yes. R3. Yes. R4. Ok."

- **R7, CLAUDE.md** (quality checks) and **`skills/feature-workflow/SKILL.md`** (step 5): a
  branch with no plan (a fix, a batch of small fixes) gets one review of its whole diff by a
  model that did not write it, Opus or Fable, and the main session reads that diff in full
  before the merge. It is what PRs #122 and #123 did; the wording is the one proposed in
  PR #124's body.
- **R3, CLAUDE.md** and **`skills/feature-workflow/SKILL.md`** ("Running a plan", step 6):
  the version is bumped and the exe built once, after the final review's fix wave. The work
  after the last task is now ordered: final review, fix wave and re-review, then the build.
- **R4**: a native test that every `tests/*_win.c` file is in the Makefile's
  `WIN_ONLY_TESTS` (`tests/test_win_only_list.c`, in this pull request; **`memory/MEMORY.md`**
  names it and drops the open item for `test_ai_netcancel_win.c`, fixed in PR #126). It changes what
  `make test`, and so the `Native tests` check, enforces: a Windows-only test file left out
  of the list now fails the suite on every host, where before only a Windows-host build
  could show it.
- **CLAUDE.md**, "Building on Linux": `vcpkg.json` at the repo root pins the three libraries
  to the vcpkg commit the exe is built with; the Makefile still reads the classic `installed/`
  directory. **`docs/test-log/README.md`** drops its index of files (two pull requests adding
  a file each would otherwise edit the same lines).

## 2026-11-28 — merge when ready; the Windows test log

Session: https://claude.ai/code/session_01AHuBtEd8Zi2fpsjiKHXZt4, on `automaton`.
Models: claude-fable-5-2 (main session, the edits); claude-sonnet-5-5 (the test log's first files).

With PR #123 green and waiting and PR #124 open, the maintainer said: "Always Merge when
ready, keep a log of what needs to be tested that you can guide me on when I say I'm ready to
test". #123 and #124 were merged under it the same hour.

- **CLAUDE.md**, "Branches, pull requests and the merge gate": the per-merge go-ahead
  (2026-11-12) is replaced by merge when ready, with "ready" spelled out as the gate already
  was (every check green on the latest commit, up to date, review findings fixed after the
  maintainer has seen them, the main session's check of the diff). A design's approval and a
  release tag are stated as outside the rule: that limit is the main session's reading of
  "merge", not the maintainer's words. New paragraph: the Windows test log.
- **`skills/feature-workflow/SKILL.md`**: step 8 is the test log (a `docs/test-log/` file per
  code pull request; the notes' Open list points at it); step 9 is merge when ready;
  Allocation's "Finish means" follows.
- **`memory/MEMORY.md`**: the classifier note says what the rule is now; "Open items" names
  the test log and is corrected to v1.3.3 and to "since v1.2.94": the notes record the
  maintainer trying v1.2.94 on 2026-11-24, where the retrospective and the first wording
  said v1.2.93.
- **`docs/test-log/`** (new): a README and ten files, 200 checks, built from the notes' Open
  list and the bodies of PRs #104 to #123.

No critique was run: the rule is the maintainer's own sentence, and "ready" restates the gate
without changing what it enforces.

## 2026-11-28 — retrospective of PRs #102 to #122 (20 merges)

Session: https://claude.ai/code/session_01AHuBtEd8Zi2fpsjiKHXZt4, on `automaton`.
Models: claude-fable-5-2 (main session, the retrospective and the edits); claude-sonnet-5-5 (token-use measurement, notes compaction); claude-opus-5-5 (process review, critique).

The maintainer said yes to a retrospective at 20 merges since `be6599f`. It is
`docs/retrospectives/2026-11-28-twenty-merges-retrospective.md`; token use is in
`docs/token-usage/2026-11-28-first-window-after-loop-change.json`.

- **Recorded late: the maintainer's rule of 2026-11-25**, that every review is run by a model
  other than the one that wrote the code, Opus or Fable only. It reached `feature-workflow`
  that day with no entry here, and CLAUDE.md still said "an Opus agent". **CLAUDE.md**,
  quality checks, and **`skills/feature-workflow/SKILL.md`**, Allocation, now both say an Opus
  or Fable agent, never the model that wrote the code.
- **`memory/MEMORY.md`**: the last-retrospective marker moves to `4897425` (PR #122); token
  use (the first window after the loop change, too short to judge); the settings trim was not
  in effect on 2026-11-28; `automaton` has 4 cores and 7 GB (an unbounded `make -j release`
  was killed, *reported* from PR #120's ledger) and a 249 GB root; what Wine cannot do; a new
  config field goes into the selftest and harness configs; the test baselines (4,673 hosted,
  4,632 stub, `wintest` 257); exe facts; "Open items worth knowing" rewritten for v1.3.2.
- **`skills/critique/SKILL.md`**: the critic is Opus or Fable, never the author's model, with
  the effort set; the maintainer's instruction that voice design critiques go to Fable at high
  effort is stated as the one exception. Description and heading no longer say Opus only.
- **`skills/checkpoint/SKILL.md`**: step 2 leaves alone any Open item an unmerged branch edits
  (this compaction ran beside three branches editing the notes); step 4's figure for
  `feature-workflow` is about 260.
- **`skills/feature-workflow/SKILL.md`**: 68 of the 106 idle rewrites were the orchestrators'
  (it said 64).
- **`skills/repo-status/SKILL.md`**: the dated "known state" became stable facts only (the
  snapshot branches with `v1.2.89` added, the tag collisions, the local-only spec branch); the
  version, open pull requests and branches in flight are measured each time.

Critique (Opus, on the diff of these edits), ten findings:

1. No changelog entry though the retrospective cited one: accepted, this entry.
2. A small-branch review rule written into CLAUDE.md in the maintainer's voice, which the
   maintainer never gave: accepted, removed. It is the retrospective's recommendation R7 and
   is in the pull request body for a yes or no.
3. "One such review" had no referent for a branch with no tasks: accepted, gone with 2; R7's
   wording says "by a model that did not write it".
4. `feature-workflow` and `critique` still said "Opus agent" in three places: accepted, fixed.
5. The voice-critique instruction was reduced to history: accepted, restated as the exception.
   (Its remark that this critique broke the rule assumed an Opus main session; it was Fable.)
6. MEMORY.md said the trim works and that it does not: accepted, one bullet now.
7. "Every retrospective compares token use (maintainer)" overstated the attribution: accepted,
   reworded; the maintainer asked for one comparison, the skill measures each time.
8. `checkpoint` is over its own 100-line guide (125 lines): partly accepted, the new rule cut
   to two lines; the skill is not shortened here.
9. The compaction rule missed local-only branches and overstated the conflict: accepted.
10. The `repo-status` known state was stale as written: accepted, stable facts only.

Not verified by the critic and left as stated: the hosted and stub test counts (from the PR
#122 check log and the build agents' reports); that the Realtime spec was set aside
(*reported*).

## 2026-11-26 — one final review, by the model that did not review the tasks

Session: https://claude.ai/code/session_01AHuBtEd8Zi2fpsjiKHXZt4, on `automaton`.
Models: claude-fable-5-2 (main session).

While PR #120 (AI speech) waited on its final review the maintainer ruled: "if the each task
has been tested by opus the final test should be with Fable (likewise, of fable tests the tasks
then opus tests the full integration), we dont ever need to run more than 1 final test as long
as the tasks were tested." This replaces the Fable and Opus pair of blind final reviews used on
PR #117. PR #120 ran that way: Opus per task, one Fable high final, an Opus re-review of the
fix diff only.

- **CLAUDE.md**, "Software Development Rules", quality checks: one final whole-branch review,
  by whichever of Opus and Fable did not review the tasks.
- **`skills/feature-workflow/SKILL.md`**: Allocation states the rule and that a fix wave's
  re-review is not a second final; "Running a plan" and step 5 say "its final review" where
  they said "the two blind final reviews".

## 2026-11-26 — the main session runs a plan; token use is measured

Session: https://claude.ai/code/session_01AHuBtEd8Zi2fpsjiKHXZt4, on `automaton`.
Models: claude-opus-5-5 (main session, measurement, the first edits); claude-fable-5-2 (critique; main session for the two later points).

The maintainer asked for a cheaper development loop and for token use to be compared before
and after at the next retrospective. Measured over 2026-11-21 to 26 (`docs/token-usage/`):
long-lived Opus orchestrators were the largest cost, and their 5-minute sub-agent cache expired
while they waited on implementers.

- **CLAUDE.md**, "Software Development Rules": the main session runs a plan itself and no
  sub-agent spans two tasks; an implementation returns commits, a diff stat and a test summary;
  every Opus or Fable review's findings are shown first.
- **`skills/feature-workflow/SKILL.md`**: new "Running a plan" (the ledger, a lean main
  session, fix rounds, the work after the last task, the diff read before merge, per-task
  orchestrators, the 1-hour cache setting left unset); Allocation and step 4 follow it.
- **`skills/checkpoint/SKILL.md`** step 1 and the new **`skills/checkpoint/token-usage.py`**:
  every retrospective measures token use from the newest `docs/token-usage/*.json` file's
  `until` and compares it.
- **`memory/MEMORY.md`**: the next retrospective's comparison and its baseline; the cache
  lifetimes and the 56k sub-agent start-up.

Critique (Fable 5.2, high effort, one round; the decision did not change, so no second round):
1. The "after" window overlapped the baseline. Accepted: it starts at the baseline's `until`.
2. Per-merge figures are skewed by voice PR 3 straddling the boundary. Accepted: leads with
   controller cost per implementer agent, names straddling PRs.
3. "Orchestrator share falls" cannot fail and the index is model-blind. Accepted: the test is
   the controller (main + orchestrators); by-model shares and the reviewer-rule shift are stated.
4. The main session holds more than briefs and reports, and will compact. Accepted: it may
   read only the lines a finding cites, delegates code questions, logs mid-run instructions
   in the ledger; the expected saving is restated as 14-17%.
5. The ledger was the plan's checkboxes. Accepted: the plan-execution skill's
   `.superpowers/sdd/<plan>/progress.md`, with a line per dispatch and per return.
6. Task 11, final reviews and fix wave were not covered. Accepted: the main session dispatches
   them; the whole-diff read comes last and may compact.
7. Contradictions ("returns a diff", "Opus review", fix-round resumes, a per-task
   orchestrator's fix loop, the maintainer's review-memory file, no changelog entry). Accepted,
   all fixed.
8. Misclassified roles, a missing baseline row, no compaction count, README totals wrong.
   Accepted: fix before review, orchestrator by structure, rows kept, compactions counted,
   README rebuilt from the JSON.
9. Trim the skill and tool listings too (about 5%). Accepted as a follow-up, not here: they
   come from plugins and connectors outside this repository's settings, which is the
   maintainer's call.
Later the same day the maintainer settled the two open points ("make these changes"), with
no second critique since the maintainer decided them:
- **`skills/feature-workflow/SKILL.md`** step 5 and "Running a plan": a branch that had the
  two blind final reviews is not read in full again by the main session; it reads the diff
  stat, any file no task named and the hunks the findings cite. A branch with no final review
  is still read in full.
- **`memory/MEMORY.md`**: the start-up trim in `~/nutshell/.claude/settings.local.json`
  (finding 9, now done): synced skills, claude.ai connectors, playwright and three synced
  plugins off for nutshell sessions; 54.3k to 45.6k on a headless start.

- Not verified, left so: the 30-day transcript deletion (October transcripts still exist,
  so the skill says "can delete"); how subscription limits weigh models and 1-hour writes;
  whether compaction requests appear in the counts.

## 2026-11-23 — the `v1.2.89` backup branch

Session: https://claude.ai/code/session_01AHuBtDU8oXSVxrKcPYYtQG, on `automaton`.
Models: claude-opus-5-5 (main session).

- **`memory/MEMORY.md`.** Repository facts: `v1.2.89` joins the version-numbered snapshot
  branches, at `4c1a4e7`, pushed at the maintainer's request before the AI assistant switch
  and voice work; a backup branch is named `v` + `main`'s version.

## 2026-11-21 — PR #103, the two queued `src/` fixes

Session: https://claude.ai/code/session_01AHuBtDmPP3biyCwmkAPJcc, on `automaton`.
Models: claude-opus-5-5 (main session, merge resolution).

- **`memory/MEMORY.md`.** Open items: `main` at v1.2.87; the two small `src/` fixes
  (Search Engine help text, dead `chat_thinking.[ch]`) are done in PR #103 and leave the
  list. Merging `main` after PR #102 resolved the notes' Done/Open conflict the same way.

## 2026-11-21 — retrospective of PRs #95-#101 and #97

Session: https://claude.ai/code/session_01AHuBtDmPP3biyCwmkAPJcc, on `automaton`.
Models: claude-opus-5-5 (retrospective, these edits, the critique).
Retrospective: `docs/retrospectives/2026-11-21-seven-merges-retrospective.md`.

- **Maintainer's rule of 2026-11-21**, in their words: "When you ask for a retro, always
  tell me how many merges it's been since the last one." `skills/checkpoint` ("When it
  runs") holds the command, `git rev-list --count --merges --first-parent
  <marker>..origin/main` after a fetch, and what counts (every merge); `skills/
  feature-workflow` (step 9, Standing rules) and `memory/MEMORY.md` point to it. The
  count never triggers a retrospective; the no-counter rule of 2026-11-04 stands.
  CLAUDE.md's matching sentence was proposed in the PR body and then added on the
  maintainer's yes in the session ("Yes, include the number of merges").
- **CodeQL alert #30 dismissed** as a false positive by the maintainer after an Opus
  investigation (cpp-queries 1.10.1 began tracking flow through character types; the flow
  writes the preserved DPAPI blob). `memory/MEMORY.md`'s open items and CodeQL fact, the
  notes (Open → Done) and the retrospective's recommendations record it.
- **`skills/feature-workflow`.** A standing rule reads the CodeQL alerts created after
  any merge to `main`, Dependabot's included, once the push run ends, because a pull
  request's run reports only its changed lines (alert #30 appeared on `main` after PR
  #101 and on no PR check). Step 4: a test that tells two states apart needs a fixture in
  which they differ (PR #101's 14-line click-cycle wintest could not fail). The model
  table's main-session row names the session's own model (PR #101's was Opus, not Fable).
- **`skills/checkpoint`.** The scope command reads `<marker>..origin/main` (the old
  `origin/main <marker>..` also counted a worktree's own HEAD); `feature-workflow`'s
  exception size is about 200 lines.
- **`memory/MEMORY.md`.** Marker moved to `be6599f` (PR #97's merge, the head of
  `origin/main`), seven merges covered. New facts: a full disk fails every Bash call
  (check `df -h /`, ask before deleting); the Windows-host `make test` is a third build
  (newer gcc, `tests/` with `_WIN32`; `WIN_ONLY_TESTS`); a PR's CodeQL run sees only its
  changed lines. Baselines 4,133 hosted (#101), 4,092 stub, `wintest` 58; 201 exe
  commits; open items for v1.2.86.
- **`skills/repo-status`.** Known state: `main` at v1.2.86, PR #97 merged, no open PR.
- Critique (one Opus critic on the diff; ten findings, all accepted, some in part):
  1. No CHANGELOG entry yet. Accepted: this entry.
  2. The alert read was only in step 9, missing from the Dependabot path and from merges
     the maintainer runs. Accepted: it is a standing rule for any merge to `main`.
  3. "Report any new one" had no baseline. Accepted: select by `created_at` after the
     merge time.
  4. Step 9's wait clashed with asking "right after", and gave no wait command.
     Accepted: the ask is not delayed; the alert read is a background command
     (`gh run watch`); without `gh` it is reported as not read.
  5. The Windows-host fact drew the wrong lesson (the gcc 13 cross-compile already
     compiles the `_WIN32` branches). Accepted: the differences are the newer gcc and
     `tests/` built with `_WIN32`.
  6. Four drifting copies, a list rather than a count, two range forms in one bullet.
     Accepted in part: one canonical wording in `checkpoint`, pointers elsewhere,
     `rev-list --count`, one range form. CLAUDE.md is left to the maintainer: a
     sub-agent's instruction cannot authorise a CLAUDE.md edit, so the wording is
     proposed in the PR body.
  7. Say whether docs and retrospective merges count. Accepted: every merge counts.
  8. The CodeQL story was partly off (same bundle on both runs; the sink line is from
     2026-03). Accepted: memory and the retrospective say the PR run's empty result with
     the same bundle is the evidence, and the mechanism is unconfirmed.
  9. An over-long line and the size of `feature-workflow`. Accepted: rewrapped; the
     stated exception is about 200 lines.
  10. A shallow clone may lack the marker. Accepted: `checkpoint` says to unshallow a
     cloud clone first.
  Not verified by the critic, checked here: the 14-line fixture (`ba6d7b2` changes
  `set_think_lines(its[i], 14, 0)` to 40). Still reported: the disk figures, the MSYS2
  gcc version, and whether #30 is a false positive.

## 2026-11-13 — after PR #98

Session: https://claude.ai/code/session_01AHuBtBVZJxrKdjJtkyPnxg, on `automaton`.
Models: claude-opus-5-5 (these edits).

- **`memory/MEMORY.md`, `skills/repo-status`.** `main` is at v1.2.84 (PR #98
  merged: the native test build is `-Werror`); #97 is the only open pull
  request. The notes' Open item for the `-Werror` question is closed and a
  Done entry records PR #98.

## 2026-11-12 — documentation accuracy pass, review fixes

Session: https://claude.ai/code/session_01AHuBtBVZJxrKdjJtkyPnxg, on `automaton`.
Models: claude-opus-5-5 (review, these edits); claude-fable-5-2 (rulings).

- **`skills/checkpoint`.** A new retrospective is headed `**Status**: DRAFT
  until its pull request is merged; the merge is the review.`, a line that
  stays true after the merge, since nothing edits the file at merge (the
  review's M3 on the D2 wording; CLAUDE.md matches). Trimmed back to about
  100 lines.
- **`memory/MEMORY.md`, `skills/repo-status`.** Open pull requests point to
  `gh pr list`, naming #97 and #98 as of 2026-11-12, so the text holds
  whichever merges first; #98 settles the `-Werror` question (D3) rather
  than this pass.
- CLAUDE.md: the terminal fonts in `renderer.c` join the `CreateFont`
  exceptions.

## 2026-11-12 — documentation accuracy pass (after PR #96)

Session: https://claude.ai/code/session_01AHuBtBVZJxrKdjJtkyPnxg, on `automaton`.
Models: claude-opus-5-5 (orchestration, these edits); claude-fable-5-2 (findings, the maintainer's decisions).

- **`memory/MEMORY.md`.** Baselines 4,132 hosted (PR #96), 4,091 stub, `wintest`
  56; 198 exe commits; 93 CRLF files. Open items for v1.2.83: the Thinking row
  shipped (PR #96), PR #97 open, and the tool-gate, Settings and `vcpkg.json`
  items the paragraph had left out; line counts re-measured. The classifier
  refused `gh pr ready` after "proceed and merge" given before the PR existed
  and accepted it after "Merge it" (reported). The retrospective marker stays
  at `d966713`: no retrospective was run.
- **`skills/feature-workflow`.** Step 9 follows CLAUDE.md's new go-ahead rule
  (the maintainer's decision of 2026-11-12: any explicit instruction to merge
  counts; a PR number only when more than one PR could be meant). Model table
  gains the main-session row (Fable, `claude-fable-5-2`) and Haiku's id is
  the one in use (`claude-haiku-5-5`).
- **`skills/checkpoint`.** A retrospective is reviewed when its PR is merged
  (maintainer, 2026-11-12), so the merged file says `Reviewed (merged)`, not
  DRAFT; the retrospective's own merge falls in the next scope;
  `feature-workflow` named as the exception to the 100-line guideline.
- **`skills/critique`.** The critic is not asked again by choice (it would
  anchor on the reply), not for want of a channel: SendMessage exists.
- **`skills/repo-status`.** Known state: `main` at v1.2.83, PR #97 open.
- CLAUDE.md (not memory, recorded here as a process change): the go-ahead
  rule and the retrospective review rule above; the token gate covers only
  the `RGB(` and scale rules, the rest is convention, with the known
  `CreateFont` exceptions named; `Profile` lives in `profile.h` and new fields
  need `loader.c`; config arrays are not all `char[256]`; four version records,
  not three; checks run on pushes to a pull request; `wintest` is the whole
  Win32-only harness; real model ids in the `Models:` example. The `-Werror`
  sentence is untouched pending the maintainer's decision.

## 2026-11-12 — retrospective (14 merges)

Session: https://claude.ai/code/session_01AHuBtBVZJxrKdjJtkyPnxg, on `automaton`.
Retrospective: `docs/retrospectives/2026-11-12-fourteen-merges-retrospective.md`.
Models: claude-opus-5-5 (retrospective); claude-fable-5-2 (brief, session notes).

- **`memory/MEMORY.md`.** Marker moved to `d966713` (PR #94; 14 merges from
  `94d7ae3`). Baselines 4,118 hosted, 4,077 stub, `wintest` 52. Snapshot branch
  `v1.2.60` at `0f5bf9a`. Two traps: a `pgrep -f` wait loop matches itself and
  never ends (one ran 7.5 days, reported); Wine is not Windows (v1.2.49-v1.2.59 did
  not start on the maintainer's machine, PR #90). Windows command blocks: `.\`
  and no `#` lines (reported). `gh pr ready` was accepted after the maintainer's
  go-ahead (reported). Exe 5.6 MB and 197 commits; 94 CRLF files, eight of them fuzz
  seeds; the release `.sha256` untried; open items and line counts for v1.2.82.
  Why: the period's measurements and the session's notes, checked against git.
- **`skills/feature-workflow/SKILL.md`.** Step 7: the background-command check wait
  and never a `pgrep -f` loop. Step 8: Wine is not Windows; unrun Windows checks go
  into the notes' Open list in the same PR. Step 9: merging from `automaton` too;
  `gh pr ready` with the maintainer's go-ahead; say what the maintainer has not seen
  when the head moved after their test. Why: findings F1, F3, F9 and F10.
- **`skills/checkpoint/SKILL.md`.** Step 2: read each merged PR body's unrun checks,
  follow-ups, deferrals and known limits into Open. Why: F1 and F4 (eight of eleven
  `src/` PRs recorded nothing in the notes; one body claimed an Open item that was
  not there). "When it runs" and step 7 already matched the rule of 2026-11-04.
- **`skills/repo-status/SKILL.md`.** Known state on 2026-11-12. Why: stale.
- **`.github/workflows/quality.yml`** (comment only). "The six libFuzzer targets"
  became the Makefile's `FUZZ_TARGETS`; there are seven since PR #94. Why: stale
  documentation; nothing the job does changes.
- **Critique and fixes.** The process-rule edits were critiqued (an Opus critic, nine
  findings: eight accepted, one declined: checkpoint step 2 stays as the only backstop
  on request, step 8 covers PR time; the `gh pr checks --watch` early-exit behaviour
  was left unverified). Changes made: `feature-workflow` step 9 states the maintainer's
  go-ahead as a condition in every permission mode, before the commands (names `ready`
  or `merge` and the PR number in this session; a moved head means HOLD until a fresh
  yes; cloud never merges; classifier note cites MEMORY.md); step 8 puts unrun Windows
  checks in the Open list at PR open or in a docs-only PR after the merge, never a late
  push; step 7 carries the wait command itself, chained with `;`, and drops PID and
  `pgrep -x` waits. `memory/MEMORY.md` pgrep item matched. `repo-status` Known state
  points at `gh pr list` instead of claiming no open PR. `feature-workflow` (216 to
  about 185 lines) and `checkpoint` trimmed; history moved to the retrospective's
  "Rules added"; no rule deleted.

## 2026-11-05 — the quality checks in the process texts

Session: https://claude.ai/code/session_01AHuBtBVZJxrKdjJtkyPnxg, on `automaton`.
Models: claude-sonnet-5-5 (edits).

- **CLAUDE.md** (merge-gate section). One paragraph: `Sanitizers`, `Lint` and
  `Fuzz` (`quality.yml`) are deterministic, expected green before a merge and
  not in the ruleset; the weekly `Fuzz (scheduled)` run (`fuzz-weekly.yml`) is
  not a pull-request check, and a red one gets an issue naming target and fault
  class, never the crashing input. Why: the PR adding the three checks and the
  weekly run (spec `docs/superpowers/specs/2026-11-05-ci-tooling-design.md`, §5).
- **`skills/feature-workflow/SKILL.md`**. Step 7 expects seven checks (`Version
  bump`, `Native tests`, `analyze`, `CodeQL`, `Sanitizers`, `Lint`, `Fuzz`), all
  `success`, the first two required, a docs-only pull request still showing all
  seven; the Dependabot line says "all seven". Why: the old list of four would
  have read the new checks as missing.
- **`memory/MEMORY.md`**. The "three checks on an actions-only change" line
  names the seven and says `Native tests` and the quality jobs skip their work
  unless the bump touches `checks.yml` or `quality.yml`. "Last updated" moved to
  2026-11-05. Why: same set, same PR.
- **`.claude/CHANGELOG.md`** (this entry). README.md ships in the same commit
  (build targets and dependency versions) but is not a process text.

## 2026-11-04 — retrospectives on request, no cadence

Session: https://claude.ai/code/session_01AHuBtBVZJxrKdjJtkyPnxg, on `automaton`.
Models: claude-fable-5-1 (edits).

- **`memory/MEMORY.md`**, **`skills/checkpoint/SKILL.md`**,
  **`skills/feature-workflow/SKILL.md`**, CLAUDE.md. The maintainer's
  instruction of 2026-11-04: after a branch is merged and deleted, or its pull
  request closed unmerged, ask whether to run a retrospective and run it only
  on a yes; no merge counter, no scheduled Routine (the "Nutshell:
  retrospective every 10 merges" Routine was disabled the same day; deleting
  it is the maintainer's click). Replaces the every-10-merges rule of
  2026-09-21. The "Last retrospective" marker stays as the scope of the next
  one. No critique run: the rule is the maintainer's own words.

## 2026-11-03 — retrospective (10 merges)

Session: https://claude.ai/code/session_01AHuBtBVZJxrKdjJtkyPnxg, on `automaton`.
Retrospective: `docs/retrospectives/2026-11-03-ten-merges-retrospective.md`.
Models: claude-opus-5-5 (brief, measurement, edits, retrospective); claude-opus-5-5
(two fresh critics, one per round).

- **`memory/MEMORY.md`.** Marker `94d7ae3` (PR #81), count 0 (10 merges from
  `7960bd2`: #73, #70, #72, #74-#77, #79-#81). Test baseline 3,314 (hosted, real
  libssh2) with the stub count reported beside it; `wintest` 45 (reported). No `pwsh`
  on `automaton`. Never-pushed branches and where they live (pointer to `repo-status`
  step 7). Snapshot branch `v1.2.41` and `delete_branch_on_merge`. Exe 5.5 MB, 163
  commits; 86 CRLF files. CodeQL: `cpp/world-writable-file-creation` and the
  `test_fopen_private()` rule for test files (0499c11); the telnet backend in `src/ui`
  is unscanned. Open items and line counts for v1.2.49.
- **`skills/feature-workflow/SKILL.md`.** Allocation, "Quality checks": final review
  findings reach the maintainer before any fix, and how a subagent-driven run does it
  (the brief overrides the run's stop rules; findings and rulings return; the same
  orchestrator is resumed, or a fresh one starts at the fix wave from the ledger; finish
  is a pushed branch and a draft PR, never a merge). Step 2 names the superpowers route.
  Step 4 mentions the mid-run return. Trigger: PR #81's fix wave (e710a16) went in
  before the maintainer saw the findings (reported).
- **`skills/checkpoint/SKILL.md` step 1.** List never-pushed branches on `automaton`;
  take the suite count from a code-changing PR's `Native tests` job log when `make test`
  is skipped. Trigger: `fix/sgr-codeql-tidy` held fixes for two Open items unseen.
- **`skills/repo-status/SKILL.md`.** Step 7, never-pushed branches; known state for
  2026-11-03.
- **CLAUDE.md, "Software Development Rules".** One sentence: the maintainer sees a final
  review's findings before any is fixed; an orchestrator returns them instead of fixing.
  Two questions about it are left to the maintainer (round 2, findings 1 and 2 below).
- **Workflows.** Reviewed, found accurate; no edit. No change to what the gate enforces.

Critique, round 1 (fresh Opus critic, 11 findings):
1. The hold conflicts with `subagent-driven-development`, which has no stop at the final review, and leaves no defined resume. Accepted: resume the same orchestrator; it returns its rulings with the findings.
2. Unclear whether fixes wait for approval or only for the findings to be shown. Accepted as "show, then proceed unless told otherwise"; round 2 reopened it (its finding 1).
3. Exempting per-task reviews narrows the preference (a per-task reviewer can be Opus). Accepted as a listing of per-task Criticals and Importants; round 2 reopened it (its finding 2) and the exemption was removed.
4. Re-reviews, nested orchestrators and trivial findings not covered. Accepted: only the top-level final review holds; re-review findings come back with the result. "Minors listed, not held" rejected: showing a Minor costs no extra round trip.
5. The skill's own copy of the "Quality checks" bullet lacked the rule. Accepted: the rule lives in that paragraph, not in step 4.
6. "No upstream" misses this very branch (it tracks `origin/main`). Accepted and verified: compare with `git ls-remote --heads origin`.
7. `gh run view --log` printed nothing for two runs. Accepted and verified: `gh api .../actions/jobs/<id>/logs` (3,314); use a code-changing PR; without `gh`, not measured.
8. The local-branch rule was in three places, one with session detail. Accepted: one home (`repo-status` step 7); memory keeps a pointer; known state names no local branch.
9. Line limits: checkpoint 101, feature-workflow +11. Partly accepted: checkpoint stays near 100; feature-workflow's split is still the 2026-10-19 open question 10.
10. Step 2's "approval does not settle step 3" leaves no record; the route is new decision. Partly accepted: that sentence was dropped and the route kept as description. A one-line "Critique: run / not run because" in every spec is proposed in the retrospective, not applied (it changes the spec format).
11. Cheaper: a fixed brief clause, or separate fix commits with a findings map. Partly accepted: the brief clause is the core of the paragraph. Separate commits rejected: weaker than the preference ("before any fix").

Critique, round 2 (fresh Opus critic, revised artefact only, 11 findings):
1. Whether the main session waits after showing the findings is unsaid: show-and-resume in one turn changes nothing, waiting stalls an unattended run. **Open for the maintainer.** The "go ahead unless I say otherwise" clause was removed from CLAUDE.md, since it was not the maintainer's wording. *Decided 2026-11-04 by the maintainer: show, then proceed; the clause is restored in their words.*
2. The rule covers only the final review, narrowing the preference as written (any Opus review), in the maintainer's voice. **Open for the maintainer**: ratify "final review" or widen it. CLAUDE.md states only the part both readings share. *Decided 2026-11-04 by the maintainer: widened to every Opus review (CLAUDE.md, `feature-workflow` Allocation).*
3. "Finish" invokes `finishing-a-development-branch`, whose option 1 merges locally. Accepted: finish is a push and a draft PR, never a merge.
4. No fallback when the orchestrator cannot be resumed. Accepted: a fresh one gets the ledger path and findings and starts at the fix wave.
5. "A sub-agent cannot see the maintainer's memory" is partly false; the run's own stop rules are the cause. Accepted: the reason now names the stop rules.
6. `%(refname:short)` prints `heads/<b>` beside a same-named tag; a failed `ls-remote` lists every branch. Accepted and verified: `lstrip=2`, an `&&` guard, and `git status --short` per worktree. Unpushed commits on a branch the remote also has: rejected here, that is step 3's ahead/behind check.
7. Memory said "nowhere else". Accepted: the main clone and the Windows box are named.
8. Length, new decisions, and step 4's "what returns" contradicting the mid-run return. Step 4 accepted; length as round 1's 9; the open decisions are findings 1 and 2.
9. How to find the job id; docs PRs skip the suite; logs expire. Accepted, verified on PR #81.
10. Known state's "no drafts" is wrong once this PR opens. Accepted.
11. No CHANGELOG entry yet. Accepted: this entry.

Two rounds is the ceiling (`critique` skill); findings 1 and 2 of round 2 stay in the
draft PR body for the maintainer.

## 2026-10-20 — checkpoint after PR #74

- **`memory/MEMORY.md`, "Open items worth knowing".** Rewritten for `main`
  at v1.2.44: #70, #72 and #74 merged, no drafts open; the copy-and-paste
  item is closed and the selection follow-ups and the #70 probe run take
  its place. The retrospective marker and count are untouched (four merges
  since `7960bd2`: #73, #70, #72, #74).

Models: claude-fable-5-1 (checkpoint)

## 2026-10-20 — README.md joins the native suite's path filter

- **`memory/MEMORY.md`, "The merge gate, precisely".** `Native tests` now
  compiles and runs the suite when a pull request changes `README.md`, as
  well as `src/`, `tests/`, `build-support/`, the Makefile, `nutshell.rc`
  and `checks.yml`: `tests/test_shortcuts.c` compares README's generated
  "Keyboard Shortcuts" block with `src/core/shortcuts.c` byte for byte, so
  a README-only edit can now fail the suite. The same change is in
  `.github/workflows/checks.yml` (the `scope` step and its comments) and in
  CLAUDE.md's gate section. Spec:
  `docs/superpowers/specs/2026-10-20-keyboard-cheat-sheet-design.md`
  section 2.4. "Last updated" moved to 2026-10-20.

Models: claude-sonnet-5-5 (implementation); claude-opus-5-5 (orchestration)

## 2026-10-19 — retrospective (11 merges)

- `memory/MEMORY.md`: version-numbered branches are snapshots, never deleted (maintainer's rule, 2026-10-20, after a branch clean-up proposed deleting them).

Session: https://claude.ai/code/session_01Cczi6ipaKBtKnozR7vkgFM, on `automaton`.
Models: claude-fable-5-1 (brief); claude-opus-5-5 (orchestration, edits,
retrospective, PR survey, two critique rounds); claude-sonnet-5-5 (open-list survey).

- **`memory/MEMORY.md`.** Marker `7960bd2` (PR #71), count 0. New section
  "The maintainer's two machines": how to tell `automaton` from a cloud
  session (`hostname`), where its build commands live, the Wine DPI value
  (reported), the test baseline (3,035) and the fresh-PowerShell-window rule
  for the harness. GitHub quirks: `gh pr edit` fails (use `gh api -X PATCH`),
  the auto-mode refusal of `gh pr ready` (reported), the CodeQL SARIF
  command and the `cpp/use-after-free` form it accepts (6149f01), and a moved
  file's alerts being renumbered (#12 became #27). `.gitattributes` fact
  corrected; open items for v1.2.41.
- **`skills/feature-workflow/SKILL.md`.** Step 6: the new version is stated
  relative to `main` and the branch at build time, never as a literal (a
  plan hard-coded a version `main` had passed); the build commands point to
  CLAUDE.md. Step 5's stacked-PR retarget uses `gh api`. Step 9: the
  auto-mode refusal, with no MCP detour; the stale "only `Version bump` is
  required" removed. Failures: CodeQL alerts are fixed or dismissed with a
  reason, iterated source-only on a draft and rebuilt once. Opus and Sonnet
  ids updated.
- **`skills/checkpoint/SKILL.md` step 1.** Measure the open CodeQL alerts and the
  last release too; check briefed facts against git and mark the rest as
  reported.
- **`skills/repo-status/SKILL.md`.** The full clone on `automaton`
  (`gh`, `fetch --prune`); the known state as of 2026-10-19.
- **CLAUDE.md, Build Commands.** New "Building on Linux (`automaton`)" section,
  with the cloud caveat, the deleted-exe recovery and a guarded
  `wineserver -k`. "The current dev host" was dropped from the Windows
  heading. No change to what the gate enforces.
- **Workflows.** Reviewed and found accurate; no edit.

Critique, round 1 (fresh Opus critic, 15 findings):
1. Nothing says how to tell `automaton` from a cloud session. Accepted: the `hostname` test.
2. The memory and skill text widened merge authority. Accepted: the memory ruling was removed.
3. The auto-mode note sits next to the MCP route around it. Accepted: "do not use the MCP calls instead".
4. The Linux build section has no cloud caveat, and `make clean` deletes the tracked exe. Accepted.
5. The CHANGELOG entry is missing. Accepted (this entry).
6. "Every fix costs a rebuild" is false. Accepted: iterate source-only, rebuild once; fix or dismiss each alert.
7. The checkpoint commands need `gh`. Accepted: MCP or "not measured".
8. `wineserver -k` is a blanket kill. Accepted: only on the "no driver" error, after `pgrep -a wine`.
9. The harness DPI and client size contradict the README. Accepted: both removed.
10. "+1 patch" ignores the rollover. Accepted.
11. Facts are duplicated. Partly accepted: the build commands live in CLAUDE.md only. The `gh pr edit` fact stays in repo memory, which every session shares; the user's memory is personal.
12. Stale lines are left behind. Accepted.
13. feature-workflow is over 100 lines. Rejected for this PR: splitting is its own decision, and it is listed for the maintainer.
14. repo-status gaps. Accepted: `fetch --prune`, the archive tags, #70's plan.
15. Volatile trivia in memory. Accepted: removed.

Critique, round 2 (fresh Opus critic, revised artefact, 12 findings; the ceiling):
1. "Otherwise:" in step 9 opened merging to `automaton` sessions. Accepted: reverted to "On the Windows box"; whether `automaton` sessions may merge is left to the maintainer.
2. The auto-mode rule belongs in CLAUDE.md, not memory or a skill. Partly accepted: memory now keeps only the fact. Moving it into CLAUDE.md is left open.
3. The CHANGELOG entry is missing. Accepted (this entry).
4. `gh pr edit --base` contradicts the new quirk. Accepted: `gh api -X PATCH ... -f base=main`.
5. Wine changes act on the shared prefix. Partly accepted: the LogPixels value is marked reported and prefix-wide, and `pgrep` is checked before `wineserver -k`. A per-worktree `WINEPREFIX` is left open (untested).
6. "main + 1" reuses a version on a second build. Accepted: one above both `main` and the branch's last build.
7. Unmeasured facts are not marked. Accepted for LogPixels. Rejected for the "no driver" cause, which is in the PR #71 plan.
8. More duplication (open items in memory and repo-status). Rejected: both are dated snapshots, so drift shows.
9. feature-workflow is 184 lines. Rejected for this PR (as round 1, finding 13).
10. The model table is stale. Partly accepted: Opus and Sonnet updated. Haiku is kept, because both Haiku ids appear on the same day in history. A Fable row would be a new allocation and is left open.
11. The archive tag count cannot be reproduced locally. Accepted: `git ls-remote --tags`.
12. `make clean` deletes the exe on every host. Accepted: `git restore` before committing.

## 2026-10-13 — feature-workflow: the Linux box can build too

Session: https://claude.ai/code/session_017mWL2Y87nKcs9C3CcuQTND
Model: claude-fable-5-1 (an Opus critique of the command-details spec
flagged the contradiction).

- **`skills/feature-workflow/SKILL.md`**, step 6. It said the Windows
  rebuild happens only on the maintainer's Windows box. The maintainer's
  Linux box `automaton` cross-compiles with `x86_64-w64-mingw32-gcc` and
  vcpkg, and its `make clean && make release` produced the v1.2.29 exe
  that passed the gate in PR #60 on 2026-10-13. The step now names both
  machines and keeps the cloud-session rule (push the branch, stop) as it
  was.

## 2026-10-13 — retrospective (13 merges)

Session: scheduled Routine, cloud (Linux). Model: claude-sonnet-5-5.

- **`memory/MEMORY.md`.** Marker moved to `c593796` (PR #59), count reset;
  noted that the previous retrospective's PR merged after its own marker;
  native baseline 2,485; "open items" rewritten for v1.2.27 (manual checks
  done, gate compiles, PR #60/#61 open); last-updated line.
- **`skills/checkpoint/SKILL.md` step 9.** Maintainer instruction: skip `make test` for changes with no code modifications. Gate unchanged (`Native tests` still runs in CI).
- **No workflow or CLAUDE.md change.** Reviewed both workflows, both
  scripts and the CLAUDE.md process sections; all accurate. No critique round
  needed. Findings and recommendations are in
  `docs/retrospectives/2026-10-13-thirteen-merges-retrospective.md` (DRAFT).

## 2026-09-24 — security review fixes (v1.2.14)

Session: Claude desktop app, Windows dev box. Model: claude-opus-5-5.

- **`memory/MEMORY.md`, "Local shell and keys".** The resolver order changed
  (busybox removed by the maintainer's decision; PowerShell first), secrets
  are DPAPI with the config beside the exe, and platform detection only ever
  tightens after resolution. Old busybox facts would mislead the next
  session.
- No skill or workflow changed.

## 2026-09-24 — the gate compiles: Native tests required

Session: Claude desktop app, Windows dev box. Model: claude-fable-5-1.
Decided by the maintainer after the retrospective's finding F1.

- **`.github/workflows/checks.yml`.** New job `Native tests`: Ubuntu,
  `libssh2-1-dev` installed and its linkability asserted, `make test`.
- **`.github/workflows/codeql.yml`.** Installs `libssh2-1-dev` too, so the
  SSH files are scanned against the real library (the 2026-09-10 gap).
- **`tests/integration/Protect-Main.ps1`.** Default `-CheckNames` is now
  `Version bump` and `Native tests`; applied to the ruleset once this
  change is on `main`, because the check must exist before it is required.
- **CLAUDE.md, `skills/feature-workflow/SKILL.md`, `memory/MEMORY.md`,
  `tests/integration/README.md`.** Two required checks instead of one;
  step 7 lists four checks and which two are required.
- **Standing rule from the maintainer (2026-09-24), in CLAUDE.md, the
  `feature-workflow` skill (step 9) and `memory/MEMORY.md`:** a cloud
  (Linux) session never merges; it stops and warns that the pipeline
  requires a successful `make test` and compiled code before it can merge
  and that this cannot be done from a cloud instance.
- No critique round: the decisions were the maintainer's, made on the
  retrospective's options; the edits describe them.

## 2026-09-24 — retrospective after eleven merges

Session: Claude desktop app, Windows dev box. Model: claude-fable-5-1
(measurement brief, edits, retrospective); claude-sonnet-5 (measurement);
claude-opus-5 (critique of the process edits).

- **`memory/MEMORY.md`.** Marker moved to `21e4d5d` (PR #45), count 0.
  Three facts learned the hard way, the rules themselves living in
  CLAUDE.md: `gh pr merge --auto` merges at once when the PR is mergeable
  and only the non-compiling `Version bump` is required (PR #44 merged with
  `analyze` red, #45 with it pending); a stacked PR needs `update-branch`
  after its base merges; `git add -u` skips new files. Baseline line
  reworded (Windows 2,157 versus the Linux 1,960). Open-items line
  rewritten. New section with the local shell and keys facts that outlive
  the session (resolver order, ConPTY measurements, `TranslateMessage`).
- **`skills/feature-workflow/SKILL.md`.** Step 5 points at CLAUDE.md's
  staging rule and gives the stacked-PR procedure; step 7 says what each
  check does and does not compile; step 9 is now ready, `gh pr checks
  --watch` until every check is green, then merge.
- **`skills/repo-status/SKILL.md`.** Known state refreshed to 2026-09-24.
- **`skills/checkpoint/SKILL.md`.** The marker rule **changed**: the marker
  is the head of `origin/main` when the retrospective is written and the
  count restarts at 0, so the retrospective's own pull request is merge 1
  of the next cycle. The daily Routine counts from the marker line and
  needs no change.
- **CLAUDE.md.** The gate section's flow block gains `gh pr checks N
  --watch` and the sentence explaining why; "Git commits" gains the
  staging rule.
- **`.gitignore`.** `/busybox64.exe` and `/build/win/busybox64.exe`,
  anchored so a future committed payload is not ignored.
- **Proposed, not applied** (changes what the gate or a workflow enforces,
  the maintainer's call): require `analyze` in the ruleset or add a hosted
  `make test` job to `checks.yml`; fix `codeql.yml`'s concurrency key,
  which cancels the `main` push run when merges come fast. Recorded in the
  retrospective and the notes document's Open list.
- **Critique dispositions:** one Opus round, twelve findings, all accepted;
  the first three overturned the retrospective's central diagnosis (the
  merge of #44 was issued with `analyze` already red, not raced by
  auto-merge). Recorded in the retrospective's section 5.

## 2026-09-22 — merge counter refreshed

Session: Claude desktop app, Windows dev box.
Model: claude-fable-5-1, direct: a one-line count, verified with
`git log --merges --first-parent 3f0f540..origin/main`.

- **`memory/MEMORY.md`.** Merges since the 2026-09-21 marker: 6
  (#33, #35, #36, #37, #39, #40), up from the 1 recorded at the
  retrospective; refreshed 2026-09-23 before this landed.
  The line now also records when the count was taken and where
  `main` stood, so the next reader can tell a stale count from a
  current one. Marker unchanged; no retrospective is due until 10.

## 2026-09-21 — steward folded into feature-workflow

Session: Claude desktop app, Windows dev box.
Model: claude-fable-5-1, direct: both skills were already in context and
a brief would have been longer than the change. No critique: nothing the
gate or CI enforces changes, only where the procedure is written down.

- **Removed `skills/steward/SKILL.md`.** Instruction from the maintainer
  after a side-by-side comparison: two skills restated the same gate,
  build and merge rules, so every gate change had to land in three places.
- **`skills/feature-workflow/SKILL.md`** absorbs everything steward had
  that it lacked: the diff-classification command and the rule never to
  bump the version for a docs-only change (step 5), a new step 7 on
  checking a PR (the three check names, `mergeable_state`, no base run to
  compare against), the `gh`-less merge path (step 9), the subject-line
  convention with the version in parentheses (Attribution), the full
  Dependabot procedure with the Node-runtime warning (Standing rules),
  and the "not flakes" section. The description now covers the PR
  triggers so the skill fires where steward used to.
- **CLAUDE.md** skill list and **`skills/critique/SKILL.md`** cross-
  reference updated. Retrospective and older changelog entries keep the
  historical name.

## 2026-09-21 — feature-workflow skill

Session: https://claude.ai/code/session_01JJ2vavMqdPNaq745qRsW4w
Model: claude-fable-5-1, direct: the text was already in hand, a brief
would have been longer than the change. No critique: it restates rules
already on main and decides nothing new.

- **Added `skills/feature-workflow/SKILL.md`.** The allocation rule and
  model guidance, then the nine-step feature workflow from branch to
  release, then the standing rules (10-merge retrospective, record of
  change, Dependabot, branch survey). Points at CLAUDE.md as the source
  of truth where the two could drift.
- **CLAUDE.md.** Skill list gains `feature-workflow`.

## 2026-09-21 — one rule replaces the hierarchy: hand off to curate context

Session: https://claude.ai/code/session_01JJ2vavMqdPNaq745qRsW4w
Model: claude-fable-5-1. Instruction from the maintainer, applied
directly: handing this edit off would have curated nothing.

- **CLAUDE.md, "Software Development Rules for Claude".** The
  Fable/Opus/Sonnet/Haiku hierarchy and the triage rule are replaced by
  one rule: hand off to sub-agents wherever possible without letting
  quality suffer, so that the main session's context holds decisions,
  reviewed diffs, reports and learnings rather than raw material. Model
  choice is guidance (Opus judgement, Sonnet code, Haiku mechanical), not
  a chain of command. Direct work is allowed when a handoff would curate
  nothing, stated in one line. Attribution unchanged.
- **`skills/critique/SKILL.md`.** No longer a mandatory step; a judgement
  call for decisions that would be expensive to migrate. "Fable" replaced
  by "the main session" throughout, since the skill is a handoff any main
  session can make.
- **`skills/checkpoint/SKILL.md`.** Step 6 reworded as a sub-agent second
  opinion on process edits rather than a required critique; kept because
  it is the one check on an unattended retrospective rewriting the rules.
- **Why.** The maintainer's stated goal is curating what is ingested into
  the main session's memory. The hierarchy served a different goal
  (division of labour) and was heavier than that needs.

## 2026-09-21 — critique skill and triage rule, after their own critique

Session: https://claude.ai/code/session_01JJ2vavMqdPNaq745qRsW4w
Models: claude-fable-5-1 (draft, dispositions, revision);
claude-opus-5 (critique of the draft, 15 findings).

- **Added `skills/critique/SKILL.md`.** How to brief an Opus critic on a
  Fable decision so it argues instead of agreeing; what to ask; the output
  shape; how every finding is answered; two rounds at most, ending in the
  draft PR if still unsettled.
- **CLAUDE.md.** "Opus peer-reviews" points at the skill; `critique` added
  to the skill list; bullet 1 softened to "delegated cheaply" with Fable
  reading the diffs it reviews; new "Triage before delegating" built on
  two questions (migration-bearing decision? Windows rebuild?) with the
  three routes direct / small code / package derived from them.
- **`skills/checkpoint/SKILL.md`.** New step 6: critique any skill or
  process edit before recording it; unsettled decisions stay in the draft
  PR. Dispositions go in the changelog entry.
- **Critique dispositions** (Opus, first run of the skill on itself):
  1. small-code class unreachable because the version triplet counts as
     files — accepted, triplet and exe excluded. 2. a new spec classed
     *direct* and skipping critique — accepted, specs are question 1.
     3. every `.github` change critique-worthy, contradicting steward's
     Dependabot procedure — accepted, narrowed to what CI enforces. 4. the
     skill untracked and unlisted — accepted, listed in CLAUDE.md (the
     draft commit had already tracked it with its entry). 5. "ask once
     for the ranking" not executable — accepted, Fable ranks. 6. empty
     critique both valid and a failure — accepted, the failure signal is
     now empty findings plus empty "not verified". 7. withholding rejected
     options makes the critic re-propose them — accepted, options listed
     without preference or reasons. 8. retrospective edits skills with no
     critique and no one to escalate to — accepted, checkpoint step 6 and
     the draft-PR terminal state. 9. mechanical multi-file work classed as
     a package — accepted, file count subordinated to "mechanical".
     10. small code from Linux hits the rebuild wall — accepted, question
     2. 11. the ask-list demanded a tests item for non-code and lacked the
     contradictions item — accepted. 12. dispositions split from the
     record of change — accepted for `.claude/` artefacts. 13.
     `run_in_background: false` rejected by the harness — rejected as
     stated (the parameter is accepted) but the line is removed as
     harness-specific; "wait for the report" says what matters.
     14. class names inconsistent and the first-line rule unscoped —
     accepted. 15. bullet 1 absolute versus triage — accepted.
     Cheaper way (two-question triage) — accepted as the frame; the three
     routes are kept because they name who does the work.
- **Not verified, resolved.** The Agent tool does accept
  `run_in_background`, and a sub-agent with full tools can spawn agents;
  the skill now says only Fable runs it. Whether Opus finds what Fable
  missed: first data point is 13 of 15 accepted. No critique had been run
  on the draft before this one; it was the first.

## 2026-09-21 — model roles restated by the maintainer

Session: https://claude.ai/code/session_01JJ2vavMqdPNaq745qRsW4w
Model: claude-fable-5-1.

- **CLAUDE.md, "Software Development Rules for Claude".** Rewritten as
  "who does what": Fable is the session the maintainer talks to and owns
  architectural and design decisions; Opus orchestrates each work package
  and peer-reviews Fable's decisions before they are committed; Sonnet and
  Haiku implement under Opus's review; sub-agents are the default so
  Fable's context holds only decisions, reports and learnings. Same
  escalation rule as before; attribution line added.
- **Why.** The maintainer restated the model after a session in which
  Fable did every task directly, including reading the workflows, gate
  scripts and notes into its own context. The old text allowed that; the
  new text does not.

## 2026-09-21 — retrospective cadence: every 10 merges

Session: https://claude.ai/code/session_01JJ2vavMqdPNaq745qRsW4w
Model: claude-fable-5-1. Standing rule from the maintainer.

- **`memory/MEMORY.md`.** New "Retrospective cadence" section: the rule,
  how merges are counted, the last-retrospective marker (`3f0f540`, PR
  #34) and the count since (1). Open-items line refreshed: #33 and #34
  merged, `terminal1` pushed.
- **`skills/checkpoint/SKILL.md`.** "When it runs" section with the
  10-merge trigger and the counting command; a workflows-review step
  (`.github/workflows`, `.github/scripts`, the process sections of
  CLAUDE.md); the marker reset folded into the record-the-change step.
- **CLAUDE.md.** One sentence stating the cadence in "Memory and skills".
- **Outside the repo.** A daily Routine in the maintainer's Claude
  account counts merges since the marker and starts a fresh session with
  the `checkpoint` skill at 10. It is not a repo file; this entry is its
  record.

## 2026-09-21 — first checkpoint from a cloud session

Session: https://claude.ai/code/session_01JJ2vavMqdPNaq745qRsW4w
Model: claude-fable-5-1.

- **Added `memory/MEMORY.md`.** Host limits of a Linux cloud session (no
  cross-compiler, no libssh2, cannot pass the gate for `src/` changes),
  the shallow-clone and branch/tag-collision traps, the merge gate spelled
  out precisely, Dependabot behaviour, GitHub API quirks (`merged` vs
  `merged_at`), and the open items as of today. Imported from CLAUDE.md so
  every session loads it.
- **Added `skills/steward/SKILL.md`.** How to drive a PR here: the
  build-input test that decides whether a version bump and Windows rebuild
  are needed, check names to expect, the Dependabot merge procedure, and
  the commit and PR body conventions.
- **Added `skills/repo-status/SKILL.md`.** How to answer "what are my
  branches" correctly from this clone: `ls-remote` first, fetch by
  explicit refspec, unshallow before ahead/behind, `merged_at` for PR
  state.
- **Added `skills/checkpoint/SKILL.md`.** The checkpoint ritual from the
  notes document, extended with the memory, skill and changelog updates
  and the retrospective format.
- **Why now.** A branch survey and a Dependabot PR review in this session
  hit every one of the traps above; writing them down cost less than
  rediscovering them next time.
