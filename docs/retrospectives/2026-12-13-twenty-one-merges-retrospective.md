# Retrospective, 2026-12-13: twenty-one merges, sixteen builds unreleased, and compaction reaches the reviewers

**Status**: DRAFT until its pull request is merged; the merge is the review.
**Covers**: merges into `main` after the 2026-12-05 marker `ce84b54` (PR #138) up to
`3324269` (PR #160): #132 and #141 to #160, 2026-12-05 to 2026-12-13 (21 merges; v1.3.15 to
v1.3.30).
**Method**: full clone on `automaton`, in a worktree; `git log --merges --first-parent
ce84b54..origin/main`; `gh pr view` for each pull request (dates, size, commits, body); the
notes document, each Open item checked against the commits of the window, not only by
`git log --grep`; every file under `.github/workflows/` and `.github/scripts/` and the
workflow diff since the marker; the process sections of CLAUDE.md, the four skills and
`MEMORY.md`; open code-scanning alerts; `gh release list`; `repo-status` step 7;
`token-usage.py` over the window since 2026-12-05T08:50 UTC; `sar` (`/var/log/sysstat/sa05`
to `sa13`); the main sessions' transcripts for `TaskStop` calls and every transcript's
`compactMetadata`. `make test`, `wintest` and `selftest-wine` were not run (docs-only
change); the native count is PR #160's hosted `Native tests` job, the stub and `wintest`
counts its body's runs on `automaton`. `check-version.sh origin/main` passes. Written by
claude-opus-5-5; a claude-sonnet-5-5 agent took the measurements, and the figures relied on
here were checked again against git, `gh`, `sar` and the transcripts (section 4 says where
they differed). The maintainer asked for it after PR #160 ("Run the retro").

## 1. Numbers

| Measure | 2026-12-05 | 2026-12-13 |
|---|---|---|
| Version on `main` | 1.3.14 | 1.3.30 (1.3.25 never built) |
| Merges in the period | 17 | 21: 15 code (#144, #145, #147 to #158, #160), 5 docs or process (#141, #142, #143, #146, #159), 1 Dependabot (#132) |
| Native tests, hosted (real libssh2) | 5,159 run, 3 skipped (#138) | 5,832 run, 0 failed, 3 skipped (#160 head) |
| Native tests, stub on `automaton` | 5,117 | 5,790 run, 0 failed, 3 skipped |
| `wintest` (Wine) | 312 run, 8 skipped | 374 run, 0 failed, 9 skipped |
| `window.c` / `chat_listview.c` lines | 7,332 / 5,141 | 7,885 / 5,528 |
| `settings.c` / the `ai_chat*.c` files | 4,469 / 8 files, 8,504 | 4,640 / 9 files, 9,392 (`ai_chat_undo.c` new) |
| Commits per code PR | 2 to 51 | 5 to 39 (#157: 39, #145: 30, #156: 29) |
| Lines added, largest PR | +5,336 (#131) | +10,430 (#158); #153 +9,894; #145 +7,989 |
| Exe commits in the period / all time | 12 / 236 | 15 / 251 |
| Opened to merged, code PRs | 4 min to 2 h 54 min | 6 min to 13 h 20 min (#157, opened early and merged after `main` caught up); 14 of 15 under 45 min |
| Windows test logs open / done | 23 open (22 version logs and `older-backlog.md`), 3 done | 37 open (36 version logs, 14 of them new, and `older-backlog.md`), 3 done; none run in the window |
| Open CodeQL alerts on `main` | 0 | 0 |
| Last release | v1.3.14 (2026-12-05) | v1.3.14; 16 builds since (v1.3.15 to v1.3.30) unreleased |
| Open pull requests | 1 (#132) | 0 |
| Never-pushed or parked branches on `automaton` | 8 local-only | `docs/voice-realtime-speech-spec` (local-only, 1 commit, 2026-11-25); `fix/voice-self-interrupt` (pushed, 16 commits, parked since 2026-11-28); four leftover local stages of #157 and #158, already in `main` |
| Notes document, lines | 1,251 after compaction | 1,318 before this compaction, 1,377 after (29 closed items moved to Done) |
| Open items in the notes | n/a | 71 open and 22 ticked before; 65 open and none ticked after |
| `fuzz-weekly.yml` | 2026-11-30 green | 2026-12-07 green |
| Root filesystem on `automaton` | 23 % of 249 GB | 29 % |

Merges came in bursts: eight on 2026-12-05 (UTC), six on 12-06, none from 12-07 to 12-11,
three on 12-12 and four on 12-13.

### Token use

`docs/token-usage/2026-12-13-twenty-one-merges.json`, 2026-12-05T08:50 to 2026-12-13T15:14
UTC: 8.3 days, 212 agents (39 implementers), 7,771 requests. The detail is in
`docs/token-usage/README.md`.

| Measure | Baseline (11-21 to 26) | Previous window (11-28 to 12-05) | This window |
|---|---|---|---|
| Controller cost per implementer agent | 1.25M | 1.23M | 1.06M (-14 %) |
| Controller share of the index | 40 % | 27 % | 22 % |
| Idle cache rewrites | 106 (15 %) | 22 (3 %) | 13 (2 %) |
| Compactions | 4 | 6, all main sessions | 14: main 8, review 3, implement 2, fix 1 |
| Sub-agent start-up, median | 56k | 49k | 48k |
| By model | Opus 56 %, Sonnet 38 %, Fable 6 % | Sonnet 41 %, Opus 39 %, Fable 20 % | Opus 45 %, Sonnet 37 %, Fable 18 % |
| Cost index, total / per merge | 242.5M / 14.3M | 166.0M / 9.8M | 188.9M / 9.0M |
| Review / fix / implement shares | 14 / 10 / 26 % | 16 / 25 / 17 % | 22 / 25 / 17 % |

The 2026-11-26 loop change shows its saving for the first time: the controller's cost per
implementer is 14 % lower, the 14-17 % the critique predicted. Work on #141 to #144 began
before the window, so a little of its cost is in the previous file.

### Host load

On 8 vCPU (the maintainer resized the VM on 2026-12-06) the busiest 10 minutes were 38 %
busy (2026-12-06), the peak one-minute load average 8.17, and available memory never fell
below 3.8 GiB (2026-12-13 01:30, with #157 and #158 in flight). Up to 15 agents ran at once
(2026-12-12 04:30); at that moment the load was about 5 and the CPU 28 % busy. On 4 vCPU,
eight agents had saturated it (the 2026-12-05 retrospective). The first six hours of the
window have no `sar` data (a reboot), and `HISTORY=7` keeps a week, though nine files were
on disk.

## 2. Findings, ranked by the cost of not acting

**F1. Sixteen builds are unreleased and none of their Windows checks has run.** The
fourteen new test logs (v1.3.15 to v1.3.30) join twenty-two older ones; no Windows session
was held between the two retrospectives. Three things in the window raise the stakes: the
exe is now built with mingw-w64 headers 13 after `automaton`'s upgrade to Ubuntu 26.04
(#147, whose one check is a start on real Windows), the security review's fixes (#148,
#151, #154) change what the AI may run and fetch, and v1.3.14, the only release, predates
all of it. Wine is not Windows (PR #90). *Action:* a short Windows session, newest first:
launch v1.3.30 (it covers #147's check), `mingw32-make test` (asked for since #138), then
the test logs. Releasing is the maintainer's call.

**F2. Auto-compaction now fires at about 367k tokens, and it reaches the reviewers.** Every
compaction in the window records `preTokens` between 366,924 and 374,802, in the main
sessions and in six sub-agents; on 2026-12-05 the main session reached 967k. Two of the six
were Fable final reviews (the AI assistant batch and the AI settings tool), the one review
each branch gets. A compacted reviewer keeps a summary of what it read, so a finding noticed
before the compaction can be lost without anyone knowing; that is not measured. The cause is
not established: no compaction setting is set, and Claude Code went from 2.1.332 to 2.1.346.
*Action:* nothing applied. Proposed: the main session checks each final reviewer's
transcript for a compaction and reruns or splits the review if one happened (P-c, section
3), and someone finds what sets the threshold (recommendation 3).

**F3. The Open list drifted, and the measurement nearly carried it on.** Seven Open items were
already closed but unticked: three by #145 (the tmux command queue, finished command cards,
the AI panel selection follow-ups), three by #154 (the telnet stall warning,
`settings_vlist.c`, the `json_scan` fuzz target) and the light palette by #139. Parts of
six more were closed without a note, among them typed Unicode input (#145, under an item
that still said the window class is ANSI). `git log --grep` on the items' words did not
find #145's closures; reading the commit subjects did. The other way round, two of the
measurement's "closed by #154" claims were wrong in part: M2's address ranges are fixed but
the connected-address check and the proxy case are not, and L7 (the web_fetch row hides
the query) is unchanged. *Action:* applied: the retrospective reads the merged PRs' commit subjects, tests-only PRs
included, and checks every claim that closes an item (a PR body's, a commit's or its own
measurement's) against the commits and every part of the item before the item moves; a
partly closed item is rewritten to what remains, marked "partly closed by #N" (`checkpoint`
steps 1 and 2). Proposed: an "Open items" line in every code PR body (P-b, section 3). This
compaction moved the 29 closed items to Done and left the partial ones open with what
remains.

**F4. Review findings were shown and the fixer dispatched in the same step.** In PR #160 the
main session showed the Task 2 review's findings and dispatched the fixer in the same turn,
so the maintainer could not object before the fix ran; it said so to the maintainer. CLAUDE.md
says the maintainer sees the findings "before any is fixed" and "the fixes then go ahead
unless I say otherwise", which does not say whether the session waits for a reply. Once,
cheap here (the fixes were the reviewer's), but the rule exists because a fix can encode a
wrong ruling. *Action:* proposed, not applied (recommendation 2): the maintainer decides
what "before" requires.

**F5. Reviews and fixes are now 47 % of the tokens.** Review rose from 16 % to 22 % of the
index, fix stayed at 25 %, implementers 17 %. The classifier work is the heaviest case: #151
had seven review rounds and #156 a bash oracle and Fable checks. That is the rule working
(an Opus review per task, one Fable final per branch, scoped re-reviews of fix waves), and
the classifier is a security boundary. *Action:* none to the rule. The next measurement
could split the index by branch, so the cost of a multi-round review is visible before the
next one is chosen.

**F6. A spec was nearly marked approved on an answer to a design question.** During #160
the auto-mode classifier refused an edit that set the design to "approved by the
maintainer" when the maintainer had only answered one of its questions; it was marked
approved after an explicit "approved.". CLAUDE.md requires the maintainer's approval of a
new feature's design. *Action:* nothing applied. Proposed: the spec's Status line records the
approval in the maintainer's words before it is built (P-a, section 3).

**F7. A build agent ran `make clean` a second time and deleted the exe** (#160). It rebuilt
it, so the cost was one release build, about three minutes. CLAUDE.md's `git restore` rule
covers a failed build, not this. *Action:* recommendation 5, optional.

**F8. A backup branch a PR names cannot be found.** PR #148's body says the reversed
auto-connect removal "is kept on the local branch `backup/remove-auto-connect`"; it is not
on `automaton` or the remote. *Action:* the maintainer says whether it is on the Windows box
or was let go.

**What went well:** the AI settings tool, the AI command marker, wide characters, the
classifier rework and eight more speech providers shipped, each with per-task Opus reviews and a
Fable final review; the native suite grew by 673 tests; no CodeQL alert; no open pull
request, Dependabot #132 merged (the last retrospective's F8). The Ubuntu 26.04 break was
fixed and merged within an hour of the upgrade (#147). The last retrospective's recommendations
held: `wintest` in a fresh prefix passed on its first run (#147, 330 run), the VM went to 8
vCPU and has headroom, and agents left alive after their report fell to six in eight days,
four of them after the brief lines merged (against nine in one morning on 2026-12-05). The
other seven agents the main session stopped were mid-work: six before the maintainer's two
reboots on 2026-12-05 (one of them the AI batch's Fable final review, run again after), and
a rebase of the auto-connect removal (reason not checked). PR #160 went
from request to merge in about three hours (*reported* by the session that ran it): design
and plan, two tasks with Opus reviews, a Fable final review, three fix waves and one
build. In it the Task 1 review ran beside the Task 2 implementer in the same worktree,
reading the commit with `git show`, and saved a wait (recorded here as an observation, not
made a rule: it happened once); the code survey flagged that the AI
settings tool's `E_ENUM` stores indices, so the one mid-plan spec change (an int setting
became an enum with JSON words) came from the survey, not from a failed task; and the main
session's read of the diff before the merge caught a README bullet a fixer had put in the
wrong list.

The previous retrospective's recommendations: 1 (brief lines) and 2 (per-worktree Wine
prefix) applied and working; 3 (8 vCPU) done; 4 (time the LTO link before `-flto=auto`) and
5 (`make -j3 -l4`) not done.

## 3. Recommendations, apart from the changes in this pull request

1. **A Windows session on v1.3.30** (F1): start the exe, `mingw32-make test`, then the open
   logs newest first. Ask for a release afterwards if it passes; a tag is the maintainer's
   word.
2. **Decide what "before any fix" requires** (F4; it changes CLAUDE.md's "Quality checks",
   so it is the maintainer's). Either the main session shows the findings and ends its turn,
   dispatching the fixer only on the next one (an unattended run then waits for a reply), or
   it shows them in a message of their own and dispatches in a later step without waiting,
   which is what the current words allow. The second keeps unattended runs moving; the first
   is the only one that gives the maintainer a chance to object.
3. **Find what sets the 367k compaction threshold** (F2): Claude Code's release notes for
   2.1.332 to 2.1.346 and `/config`. If it is a setting, decide whether main sessions and
   final reviewers should have the larger window back; if not, consider splitting a final
   review of a branch over about 5,000 changed lines by area.
4. **Carried: time the release link before trying `-flto=auto`** (2026-12-05,
   recommendation 4). The box has headroom now, so the gain is a shorter build, not less
   contention.
5. **Optional: the build brief runs `make clean` once, first** (F7): `make test`, `wintest`
   and `selftest-wine` after `make release` need no clean, and a second one deletes the exe.
6. **Count `TaskStop` in `token-usage.py`**: the `tool_use` blocks named `TaskStop` inside
   the window, beside each agent's hand-back time, so the next retrospective does not count
   them by hand (`checkpoint` step 1). A script change, so not made in a retrospective.

### Proposals for the maintainer to rule on

Each was a `feature-workflow` rule in this pull request's first two commits; two critique
rounds did not settle them, so they left the skill and are the maintainer's to rule on.

- **P-a (F6): how a spec's approval is recorded.** Before a spec is built, its Status line
  quotes the maintainer's words of approval with the date; a spec whose Status says DRAFT
  is not built. Objections: "approved by the merge of PR #N" proves nothing, since every
  merge is recorded as umbongo; and three shipped specs still say DRAFT
  (finished-command-cards, ai-assistant-batch, tts-providers).
- **P-b (F3): an Open items line in every code PR body**: "Open items: closes <item>" or
  "partly closes <item>: <what remains>". Not only PRs with a spec or plan: seven of the
  fifteen code PRs had neither, and #154 made three of the seven unticked closures. Objection: a body's claim is still only a claim; the
  retrospective's check against the commits stays either way.
- **P-c (F2): a compacted final review is redone.** After a final review hands back, the
  main session checks that reviewer's transcript for a compaction (`compact_boundary`,
  which `token-usage.py` already parses) and, if there was one, reruns the review or splits
  it by area. Objection to the rule it replaces: a findings file written by the reviewer
  was rejected, since sub-agents are told not to write findings `.md` files and a file
  written at the end proves nothing about what was lost before it.

## 4. Changes in this pull request

- Notes document: header counts, version and release status; a Done record for #132 and
  #141 to #154 and #160 beside the existing #155 to #158 entry; the 22 ticked items and 7
  closed-but-unticked ones moved out of Open into Done with their PR and commit; the
  security review item cut to what remains (M2's connected-address and proxy parts, L1 to
  L5, L7, L8); the IME, AI batch (c), mouse, v1.3.7 and `mingw32-make test` items updated;
  one Open item for the fourteen new test logs (pointing at the files, PR #160's included);
  PR #148's harness changes added to the harness item. No Open item that an unmerged
  branch edits was touched (`fix/voice-self-interrupt` and
  `docs/voice-realtime-speech-spec` change no line of the notes).
- `MEMORY.md`: the marker moves to `3324269`; the token window; auto-compaction at about
  367k; Ubuntu 26.04 and the mingw headers; `wintest` in a fresh prefix proven; host load
  on 8 vCPU; baselines 5,832 / 5,790 / 374; the release status; the AI settings tool's
  table for a new setting; the parked and missing branches; the Open summary and file
  sizes.
- Skills: only `checkpoint` changes. Step 1 is tightened and reads the merged PRs' commit
  subjects for Open items; every claim that closes an item is checked against the commits
  and every part of the item before it moves, and a partial closure is rewritten to what
  remains (steps 1 and 2); agents stopped are counted from `TaskStop` `tool_use` blocks;
  `feature-workflow`'s length is corrected. `feature-workflow` is unchanged: the three rules
  earlier commits added to it are proposals P-a to P-c (section 3).
- `docs/token-usage/`: the window file and its section in the README.
- No change to CLAUDE.md or the workflows: the workflows match what happened (the only
  workflow edit in the window, #154's `env` for `github.*` values, closed review L6; no
  `run:` step interpolates `${{ }}` now), their pins are current (#132) and no finding
  changes what they enforce.

## 5. Critique

**Round 1.** claude-fable-5-2 critiqued the process edits of the first commit; the main
session ruled on its six findings:

1. **Ticking Open items in the PR's docs commit**: accepted; replaced by a `**Todo item**:`
   line in the spec or plan, a "closes" or "partly closes" line under "Open items" in the PR
   body, and the retrospective's check of each claim against the commits.
2. **A task review beside the next implementer**: accepted; the rule is dropped and the
   PR #160 run stays an observation (section 2, "What went well").
3. **The spec approval rule**: accepted; reworded so the Status line records the approval
   (quoted and dated, or the merge of the spec's own PR) before a plan, and a DRAFT spec is
   never built.
4. **The final review's findings file**: accepted; the reviewer also lists each file it has
   judged, for comparison with the diff stat, and the whole-diff review of a branch with no
   plan keeps one too.
5. **`checkpoint`'s accuracy and length**: accepted in part; `feature-workflow`'s length
   corrected, `TaskStop` counted by agent id only, step 1 tightened. Moving the count into
   `token-usage.py` is rejected for now as a script change inside a retrospective, and is
   recommendation 6.
6. **New rules in a skill that "decides nothing new"**: accepted; each rule this
   retrospective adds is marked as not yet ruled on, and `feature-workflow` says it carries
   such rules until the maintainer rules on them.

**Round 2.** A fresh claude-fable-5-2 critic read the revised edits and returned seven
findings; the main session ruled:

- 1 ("approved by the merge of PR #N" lets a session approve its own design, since every
  merge is recorded as `umbongo`): accepted; the approval rule left `feature-workflow` and
  is proposal P-a without that clause.
- 2 ("a DRAFT spec is never built" is already false: three shipped specs still say DRAFT,
  and "before a plan" is not CLAUDE.md's trigger, "before it is built"): accepted; part of
  P-a.
- 3 (the `**Todo item**:` rule binds only specs and plans, while seven of fifteen code PRs
  had neither and #154 made three of the seven unticked closures): accepted; the rule left
  the skill and is proposal P-b, an "Open items" line in every code PR body.
- 5 (the findings file cannot be enforced: sub-agents are told not to write findings
  files, and a file written at the end proves nothing): accepted; the rule left the skill
  and is proposal P-c, a check of the reviewer's transcript for a compaction.
- 4: accepted; the "not yet ruled on" markers are dropped, since CLAUDE.md makes the merge
  of the retrospective's pull request its review.
- 6: accepted; the Open items check is reworded to cover any closure claim, and the M2/L7
  example is attributed to the measurement agent, not a PR body.
- 7: accepted; agents stopped are counted from `tool_use` blocks named `TaskStop` (all 13
  were agent ids), not by a text grep.

Two rounds is the ceiling (`critique` skill), so the three proposals are the maintainer's
to settle.
