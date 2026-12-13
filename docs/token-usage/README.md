# Token use of the development loop

Each retrospective measures the token use of the Claude Code sessions that
worked on Nutshell since the last measurement here and compares the two (the
`checkpoint` skill, step 1). The tool is
`.claude/skills/checkpoint/token-usage.py`; it reads the local transcripts on
`automaton`, so it runs only there. Each `*.json` file is one window, with
totals by role and by model; no transcript content is kept. Windows never
overlap: each starts at the previous file's `until`.

**Cost index**: fresh input 1, 5-minute cache write 1.25, 1-hour cache write 2,
cache read 0.1, output 5, Anthropic's API price ratios within one model. It does
not weight Opus against Sonnet or Fable; read the by-model shares for that. A
subscription's usage limits may weigh tokens differently.

**Roles** come from each sub-agent's description, except that any agent that
dispatched agents of its own counts as an orchestrator. "Controller" is the
main session plus the orchestrators: the work the 2026-11-26 change moves.

## Baseline: 2026-11-21T00:00 to 2026-11-26T00:45 UTC (`2026-11-26-baseline.json`)

The loop before the change: a long-lived Opus orchestrator per pull request
ran the plan's tasks. 17 merges (#97 and #101 to #117, no #114; the AI switch and
the voice work among them), 271 agents, 8,144 model requests. Four of those
merges (#97, #101-#103) were cheap and partly worked before the window; voice
PR 3 was mostly built in it (about 55M of the index, the critique's figure) and merges after it.

| Measure | Value |
|---|---|
| Cost index | 242.5M (14.3M per merge) |
| Cache reads / fresh input / output | 1.26B / 60.9M / 7.5M tokens |
| Controller (main session + orchestrators) | 40% of the index, 1.25M per implementer agent (77) |
| Cache rewrites after a wait over 5 minutes | 106, 28.0M tokens, 15% of the index; 68 in orchestrators |
| Compactions | 4 (all in main sessions) |
| Sub-agent start-up context, median | 56k tokens (266 agents) |
| By model | Opus 56%, Sonnet 38%, Fable 6%, Haiku 0% |

| Role | Agents | Share of the index | Peak context |
|---|---|---|---|
| Orchestrator | 12 | 32% | 596k |
| Implement | 77 | 26% | 363k |
| Review | 83 | 14% | 519k |
| Fix | 61 | 10% | 277k |
| Main session | 5 | 8% | 291k |
| Plan or spec writing | 2 | 4% | 554k |
| Survey, critique, other | 31 | 6% | |

The 56k start-up context was, roughly: system prompt and built-in tool
definitions ~28k, `CLAUDE.md` and project memory ~13k, the list of available
skills ~8.5k (mostly plugins and connectors this repository does not use), the
list of loadable tools ~4k; the brief itself ~1.5k.

## Changes since the baseline

- 2026-11-26: the main session runs a plan itself; no sub-agent spans two jobs
  (`feature-workflow`, "Running a plan"). The orchestrator role mostly goes, so
  its share falls by construction; the test is the controller's cost per
  implementer agent, the idle rewrites and the compactions. Expected: a net
  saving of roughly 14-17% of the index (the critique's estimate), with the
  main session's share and compactions rising. The reviewer rule of
  2026-11-25 (Opus or Fable, never Sonnet) moves review tokens to dearer
  models at the same time, which the index does not show.
- 2026-11-26: the start-up context is trimmed for nutshell sessions on
  `automaton`, in `~/nutshell/.claude/settings.local.json` (not in the
  repository): the skills and connectors synced from claude.ai, the
  playwright plugin and the synced engineering, design and cowork plugins are
  off; desktop-commander stays. A headless session's first request fell from
  54.3k to 45.6k tokens (81 skills to 45, 141 tools to 53). Expected: the
  sub-agent start-up median falls by a similar 8-9k.
- 2026-11-26: before a merge the main session no longer reads the whole diff
  of a branch that had the two blind final reviews; it reads the diff stat,
  any file no task named and the hunks the findings cite (`feature-workflow`
  step 5). Expected: one compaction fewer on a large pull request.

## First window after the loop change: 2026-11-26T00:45 to 2026-11-28T07:25 UTC (`2026-11-28-first-window-after-loop-change.json`)

The loop after the change: the main session runs the plan, there is no
orchestrator, and a branch gets one final whole-branch review. Command:

```
python3 .claude/skills/checkpoint/token-usage.py --since 2026-11-26T00:45:00 \
  --until 2026-11-28T07:25:11 --repo ~/nutshell \
  --compare docs/token-usage/2026-11-26-baseline.json \
  --json docs/token-usage/2026-11-28-first-window-after-loop-change.json
```

The window starts at the baseline's `until`. Its first request is at
01:04 UTC on 2026-11-26, 19 minutes later; no transcripts are missing. Sessions
were still running when it was taken (this retrospective among them). The
script counts every request with a timestamp before `--until` and none after,
so the last minutes are cut off, not estimated. 5 merges: #118 (Dependabot),
#119, #120 (voice PR 3), #121, #122. Voice PR 3 was mostly built before the
window began, so its cost sits in the baseline and its merge in this window.
26 agents, 821 model requests.

Comparable first:

| Measure | Baseline | This window |
|---|---|---|
| Controller cost per implementer agent | 1.25M (77 agents) | 3.18M (2 agents) |
| Controller share of the index | 40% | 34% |
| Cache rewrites after a wait over 5 minutes | 106 (28.0M tokens, 15% of the index) | 3 (0.32M tokens, 3%) |
| Compactions | 4 | 1 |
| Sub-agent start-up context, median | 56k (266 agents) | 54k (21 agents) |
| By model, share of the index | Opus 56%, Sonnet 38%, Fable 6%, Haiku 0% | Fable 44%, Opus 32%, Sonnet 24%, Haiku 1% |
| Cost index | 242.5M | 18.6M |
| Cost index per merge | 14.3M (17 merges) | 3.7M (5 merges) |

The cost index does not weight Opus against Sonnet or Fable; the by-model
shares show a move to Fable, whose price the index does not include.

Reading it:

- Controller cost per implementer agent rose, but only 2 implementer agents
  fall in this window, so the figure is not stable. The controller is now the
  main session alone (6.4M, 5 sessions).
- The idle rewrites fell from 106 to 3, all in the main session. The
  orchestrators, 68 of the 106, are gone.
- The start-up median fell 2k, not the 8-9k expected from the trimmed
  `settings.local.json`. Not explained here.
- The per-merge figure falls 74%, but work and merges fall in different
  windows: the baseline holds the build of voice PR 3, and this window holds
  its merge. The 5 merges are mostly small (a Dependabot bump, quick wins).
  Do not read it as a saving from the loop.
- The 14-17% saving is not measured: it needs a window with a comparable
  amount of implementer work. Not measured.

## Second window after the loop change: 2026-11-28T07:25 to 2026-12-05T08:50 UTC (`2026-12-05-seventeen-merges.json`)

Command:

```
python3 .claude/skills/checkpoint/token-usage.py --since 2026-11-28T07:25:11 \
  --until 2026-12-05T08:50:37 --repo ~/nutshell \
  --compare docs/token-usage/2026-11-28-first-window-after-loop-change.json \
  --json docs/token-usage/2026-12-05-seventeen-merges.json
```

7.1 days, 17 merges (#123 to #140, no #132), 189 agents, 7,165 model requests. No
transcripts are missing. Sessions were still running when it was taken (this
retrospective, the AI assistant batch, wide characters, the small-fix batch); their
requests after `--until` fall in the next window. This is the window with enough
implementer work to judge the loop change by: 37 implementer agents.

| Measure | Baseline (2026-11-21 to 26) | First window | This window |
|---|---|---|---|
| Controller cost per implementer agent | 1.25M (77) | 3.18M (2) | 1.23M (37) |
| Controller share of the index | 40% | 34% | 27% |
| Cache rewrites after a wait over 5 minutes | 106 (15%) | 3 (3%) | 22 (3.4M tokens, 3%) |
| Compactions | 4 | 1 | 6 (all in main sessions) |
| Sub-agent start-up context, median | 56k | 54k | 49k (186 agents) |
| By model | Opus 56%, Sonnet 38%, Fable 6% | Fable 44%, Opus 32%, Sonnet 24% | Sonnet 41%, Opus 39%, Fable 20% |
| Cost index, total / per merge | 242.5M / 14.3M | 18.6M / 3.7M | 166.0M / 9.8M |

| Role (the script's classes) | Agents | Share | Peak context |
|---|---|---|---|
| Main session | 3 | 27% | 967k |
| Fix | 65 | 25% | 330k |
| Implement | 37 | 17% | 289k |
| Review | 42 | 16% | 369k |
| Other | 29 | 9% | 223k |
| Plan or spec | 3 | 4% | 349k |
| Survey, critique | 10 | 2% | |

Reading it:

- The controller's cost per implementer is level with the baseline (1.23M against
  1.25M), and its share fell from 40% to 27%. The 14-17% saving the critique predicted
  is not visible per implementer; it shows as the orchestrators' share moving to the
  main session, which has the 1-hour cache. Idle rewrites stay at 3%.
- The fix role is now the largest sub-agent class (25%, 65 agents), more than the
  implementers (17%). The script counts fix waves, fresh fixers and resumed fix rounds
  together. On 2026-12-05 a fresh fixer cost 0.33M on average (9 agents) and a warm
  resume of the implementer 0.06-0.10M (2).
- Wait-and-poll turns (a `sleep`, `tail` or `ps` loop, a Monitor, a reply to a stale
  notice) were about 5.6M of the 54.7M that 2026-12-05's sub-agents cost, 10%; one
  implementer spent 2.07M on them. The 2026-12-05 retrospective (F2) has the fix; the net
  saving is smaller, since a foreground wait over 5 minutes lets the cache expire.
- The start-up median fell 5k, to 49k; the trimmed `settings.local.json` may now be in
  effect for part of the window. Not checked with `/plugin`.
- Per merge, 9.8M against 3.7M: this window holds four feature series built and merged
  inside it (mouse reporting, the light palette, ConPTY anchoring, the terminal and SSH
  batch) and the start of three more that merge after it (the AI assistant batch, wide
  characters, the small-fix batch), so the per-merge figure overstates.

## Third window after the loop change: 2026-12-05T08:50 to 2026-12-13T15:14 UTC (`2026-12-13-twenty-one-merges.json`)

Command:

```
python3 .claude/skills/checkpoint/token-usage.py --since 2026-12-05T08:50:37+00:00 \
  --until 2026-12-13T15:14 --repo ~/nutshell \
  --compare docs/token-usage/2026-12-05-seventeen-merges.json \
  --json docs/token-usage/2026-12-13-twenty-one-merges.json
```

8.3 days, 21 merges (#132, #141 to #160), 212 agents (39 implementers), 7,771 model
requests. No transcripts are missing: the oldest on disk is from 2026-11-03, before the
window. Work on #141 to #144 began before the window opened (11 agents were running at
09:00 UTC on 2026-12-05), so part of their cost is in the previous file; nothing straddles
the far end. What changed in the loop since the previous file: the brief lines for builds
and Wine (foreground with a 10-minute timeout, no polling, no hand-back while a command
runs) and `wintest` in each worktree's own prefix, both from the 2026-12-05 retrospective;
the VM went from 4 to 8 vCPU on 2026-12-06; Claude Code is 2.1.346.

| Measure | Baseline (11-21 to 26) | Second window (11-28 to 12-05) | This window |
|---|---|---|---|
| Controller cost per implementer agent | 1.25M (77) | 1.23M (37) | 1.06M (39) |
| Controller share of the index | 40% | 27% | 22% |
| Cache rewrites after a wait over 5 minutes | 106 (15%) | 22 (3%) | 13 (2.3M tokens, 2%); 10 in main sessions |
| Compactions | 4 | 6 (all in main sessions) | 14: main 8, review 3, implement 2, fix 1 |
| Sub-agent start-up context, median | 56k | 49k | 48k (205 agents) |
| By model | Opus 56%, Sonnet 38%, Fable 6% | Sonnet 41%, Opus 39%, Fable 20% | Opus 45%, Sonnet 37%, Fable 18% |
| Cost index, total / per merge | 242.5M / 14.3M | 166.0M / 9.8M | 188.9M / 9.0M |

| Role (the script's classes) | Agents | Share | Peak context |
|---|---|---|---|
| Fix | 60 | 25% | 367k |
| Review | 52 | 22% | 366k |
| Main session | 7 | 19% | 367k |
| Implement | 39 | 17% | 367k |
| Other | 39 | 11% | 302k |
| Orchestrator | 4 | 3% | 234k |
| Plan or spec | 6 | 2% | 259k |
| Survey, critique | 5 | 0% | |

Reading it:

- The controller's cost per implementer fell 14%, to 1.06M, and its share to 22%: the first
  window in which the 2026-11-26 loop change shows the saving the critique predicted. Idle
  rewrites stay at 2-3%.
- Reviews and fixes are 47% of the index against 17% for implementers. Review rose from 16%
  to 22%: every task had an Opus review and every branch a Fable final review, and the
  classifier and marker branches had several scoped re-reviews each.
- **Auto-compaction now fires at about 367k tokens, in sub-agents too.** Every compaction in
  the window records `preTokens` between 366,924 and 374,802 (the transcripts'
  `compactMetadata`); in the previous window the main session reached 967k. Six sub-agents
  compacted, two of them Fable final reviews (the AI assistant batch and the AI settings
  tool). The cause is not established (no compaction setting is set; Claude Code went from
  2.1.332 to 2.1.346). Peak contexts of 366-367k in four roles are this ceiling, not the
  work.
- Opus's share rose to 45%: the main sessions (all Opus) and the per-task reviews. The index
  does not weigh Opus against Sonnet.
- Per merge, 9.0M against 9.8M (-8%). Comparable in kind: both windows build and merge
  several feature series inside them; this one also holds the start of #141 to #144 and none
  of the far end.
