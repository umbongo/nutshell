---
name: checkpoint
description: Run the Nutshell checkpoint or retrospective ritual — compact the todo in the notes document, update project memory and skills, record the changes in the changelog, write a dated retrospective when asked, and leave the tree ready for a new session. Use when asked to "create a checkpoint", "do a retrospective", or "update your memory".
---

# Checkpoint and retrospective

Last updated: 2026-12-13 (open items checked against each PR's commits; agents stopped counted from tool calls). Before that 2026-12-05 (host load measured at every retrospective). Before that 2026-11-28 (the compaction leaves in-flight branches' Open items alone; before that, token use measured at every retrospective). Changes are recorded in `.claude/CHANGELOG.md`.

## When it runs

- **After a branch is merged and deleted, or its pull request closed
  unmerged** (maintainer's rule of 2026-11-04): the session that confirmed
  it asks whether to run a retrospective now, and runs this skill only on a
  yes. The ask states how many merges `main` has had since the last
  retrospective (maintainer, 2026-11-21): after `git fetch origin` (and an
  unshallow in a cloud clone),
  `git rev-list --count --merges --first-parent <marker>..origin/main`,
  every merge counted, docs, Dependabot and the last retrospective's own
  included. The count informs the decision and never triggers one: no
  merge counter, no Routine. The "Last retrospective" marker in
  `.claude/memory/MEMORY.md` is `<marker>`, and the scope is
  `git log --merges --first-parent <marker>..origin/main`.
- On request: "create a checkpoint", "do a retrospective".

A checkpoint compacts the todo and memory, deletes temp files and
worktrees and leaves the tree ready for a new session.

## Files involved

| File | Role |
|---|---|
| `docs/superpowers/specs/2026-09-06-ui-redesign-notes.md` | Running todo and checkpoint log. Authoritative open list. |
| `.claude/memory/MEMORY.md` | Durable facts for future sessions. Imported by CLAUDE.md. |
| `.claude/skills/*/SKILL.md` | Repo procedures. |
| `.claude/CHANGELOG.md` | Record of every change to memory and skills. |
| `docs/retrospectives/YYYY-MM-DD-*.md` | Dated retrospectives; the merge of its PR is the maintainer's review. |
| `.github/workflows/*.yml`, `.github/scripts/*` | The workflows. Reviewed at every retrospective (see step 5). |

## Procedure

1. **Measure before writing.** Unshallow `main`, run `make test`, list
   PRs with `merged_at`, count what the notes document claims (test
   totals, open items) and check each open item against the log with
   `git log --grep`. Stale items are the most common finding. Then read
   each code PR's commit subjects against the Open list: an item closed in
   other words is not found by `--grep` (seven were missed that way on
   2026-12-13), and a measurer's "closed by" is checked against the item's
   every part before it moves (that day security review M2 was closed only
   in part and L7 not at all, though both were reported closed). Also list
   the open CodeQL alerts (`gh api repos/umbongo/nutshell/code-scanning/alerts?state=open`)
   and the last release (`gh release list`); without `gh`, use the
   `mcp__github__*` equivalents or report them as not measured. Check facts
   from a brief or an earlier session against git; mark the rest reported.
   On `automaton`, list never-pushed branches (`repo-status` step 7) and
   report them; one may already fix an Open item. With `make test`
   skipped, take the count from the `Native tests` job of the last PR that
   changed code (a docs PR's job skips the suite): the job id ends
   `gh pr view N --json statusCheckRollup --jq '.statusCheckRollup[]|select(.name=="Native tests").detailsUrl'`,
   then `gh api repos/umbongo/nutshell/actions/jobs/<id>/logs | grep 'Tests
   Run'` (real libssh2, not the stub; logs expire). Without `gh`: not measured.
   **Token use** (maintainer, 2026-11-26), on `automaton` only, where the
   transcripts are: run `token-usage.py` (beside this file) with
   `--since` the newest `docs/token-usage/*.json` file's `until` (never the
   last retrospective's date: the windows must not overlap), `--until` now,
   `--repo ~/nutshell --compare` that file, and save it there as
   `YYYY-MM-DD-<scope>.json` (`--json`). Lead with what is comparable: the
   controller's cost (main session plus orchestrators) per implementer
   agent, the idle cache rewrites, the compactions and the sub-agent
   start-up median; then the by-model shares, since the index does not
   weigh Opus against Sonnet. The per-merge figure comes last: work and
   merges fall in different windows (voice PR 3 was mostly spent before
   2026-11-26 and merges after it), so name any pull request that
   straddles the boundary. Say what changed in the loop between the two
   files, and record the result in `docs/token-usage/README.md`. Claude
   Code can delete transcripts after `cleanupPeriodDays` (30 by default);
   if a window's early requests are gone, say so rather than compare.
   **Host load** (maintainer, 2026-12-05: `automaton` is a Hyper-V VM
   that can be resized), on `automaton`: for the busiest days of the
   window, `sar -q`, `sar -u` and `sar -r` on `/var/log/sysstat/saDD` give
   the peak load average, the CPU's busy share (100 minus `%idle`) and the
   lowest available memory per 10 minutes. Only the last 7 days are kept
   (`HISTORY=7`); say so for an older part of the window. Set them beside
   the number of agents running at the time (each sub-agent transcript's
   first and last timestamp) and name any agent the main session stopped
   after its report: count `TaskStop` `tool_use` blocks in the main
   transcripts, inside the window only, and compare each with the agent's
   `SubagentHandback` time (a text grep counted 62 on 2026-12-13 where 13
   agents were stopped, 7 of them mid-work, 6 for the maintainer's reboots).
2. **Compact the notes document.** Move finished items to "Done" with the
   PR number and commit, keep "Open" in priority order, fix any counts.
   Do not delete history; the done list is the project's memory of why.
   Read each merged PR body's "not run", "Not verified", "Follow-ups",
   "Deferred" and "Known limits" sections and carry into Open what the
   notes lack (why: the 2026-11-12 retrospective, "Rules added").
   Leave untouched any Open item an unmerged branch edits (open pull
   requests, worktrees and local-only branches): it would conflict there.
3. **Update `MEMORY.md`.** Add only facts that will still be true next
   session (host limits, gate rules, API quirks, ref layout). Remove
   anything the docs now state better. Bump its "Last updated" line.
4. **Update or add skills** when a procedure was learned the hard way.
   One skill per job; keep each under about 100 lines (`feature-workflow`,
   at about 260, is the known exception: it restates the whole merge path).
5. **Review the workflows.** Read every file under `.github/workflows/`
   and `.github/scripts/`, and the "Branches, pull requests and the merge
   gate" and "Software Development Rules" sections of CLAUDE.md. For each,
   ask: does it still describe what actually happens (compare against the
   merges since the marker), are its pins current (Dependabot may have a PR open),
   and did any finding in this retrospective change it? Fix what is
   stale; propose, do not apply, anything that changes what the gate
   enforces.
6. **Second opinion on the process edits.** A skill added or materially
   changed, or an edit to the process sections of CLAUDE.md or to what a
   workflow enforces, gets a sub-agent review (the `critique` skill)
   before it is recorded; it is the one check on an unattended session
   rewriting the rules. A decision the review leaves unsettled stays in
   the draft pull request with the open findings in its body.
7. **Record the change.** Add a dated entry to `.claude/CHANGELOG.md`
   naming each memory, skill or workflow file touched and why, and the
   critique dispositions, in the same commit. Move the "Last retrospective"
   marker in `MEMORY.md` to the head of `origin/main` at the time of
   writing (the last merge the retrospective covers); the next
   retrospective starts from there, so the retrospective's own merge falls
   in the next one's scope.
8. **Retrospective (on a yes, or when asked).** Under `docs/retrospectives/`,
   headed `**Status**: DRAFT until its pull request is merged; the merge is
   the review.` (2026-11-12): scope and method, measured numbers in a table,
   findings ranked by cost of inaction, recommendations apart from changes.
9. **Verify the gate will pass.** Skip `make test` for a docs, `.claude/` or
   retrospective-only change (maintainer, 2026-10-13); run `check-version.sh`
   regardless. No version bump, and never edit the version strings here.
10. **Clean up.** Remove scratch files and worktrees, then commit on the
   session branch as `docs: checkpoint YYYY-MM-DD — <one line>` (or
   `docs: retrospective YYYY-MM-DD`), push, open a draft PR.

## What not to do

- Do not change `src/`, the Makefile or `nutshell.rc` in a checkpoint
  commit; that drags in a version bump and a Windows rebuild.
- Do not mark an item done without the commit or PR that closed it.
- Do not put session-specific detail in memory; that belongs in the
  retrospective or the commit message.
