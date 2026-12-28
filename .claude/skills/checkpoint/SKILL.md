---
name: checkpoint
description: Run the Nutshell checkpoint or retrospective ritual — compact the todo in the notes document, update project memory and skills, record the changes in the changelog, write a dated retrospective when asked, and leave the tree ready for a new session. Use when asked to "create a checkpoint", "do a retrospective", or "update your memory".
---

# Checkpoint and retrospective

Last updated: 2026-12-28 (the ask comes at every 20th merge, not after each one). Before that 2026-12-26 (when the harness last ran whole; settled test logs move to `done/`). Before that 2026-12-24 (what a run on the Windows box can and cannot measure; the exe's library versions). Before that 2026-12-13 (every closure claim on an Open item checked against the commits before the item moves; agents stopped counted from `TaskStop` tool calls). Before that 2026-12-05 (host load measured at every retrospective). Before that 2026-11-28 (the compaction leaves in-flight branches' Open items alone; before that, token use measured at every retrospective). Changes are recorded in `.claude/CHANGELOG.md`.

## When it runs

- **After every 20 merges** (maintainer, 2026-12-28: "only ask for a retro
  after every 20 merges"; it replaces the ask after each merge or closed
  pull request). The session that merged a pull request, or confirmed the
  maintainer's merge of it, counts after `git fetch origin` (and an
  unshallow in a cloud clone)
  `git rev-list --count --merges --first-parent <marker>..origin/main`,
  every merge included: docs, Dependabot and the last retrospective's own.
  If that merge was the 20th, 40th, 60th and so on, it asks, with the count,
  and runs this skill only on a yes; at any other count it does not ask. So a
  no needs no record. A 20th merge that no session saw is not asked about
  late: the next ask is at 40. No Routine. The "Last retrospective" marker in
  `.claude/memory/MEMORY.md` is `<marker>`; only a retrospective moves it, not a
  checkpoint. The scope is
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

1. **Measure before writing.** Unshallow `main`; run `make test` (if
   skipped, take the count, real libssh2, from the `Native tests` job of
   the last PR that changed code; logs expire. The job id ends
   `gh pr view N --json statusCheckRollup --jq '.statusCheckRollup[]|select(.name=="Native tests").detailsUrl'`,
   then `gh api repos/umbongo/nutshell/actions/jobs/<id>/logs | grep 'Tests
   Run'`; a newer `gh` prints nothing without `--allow-escape-sequences`,
   and Git Bash's grep needs `-a`); compare the libraries `nutshell.exe -v`
   names with those in `MEMORY.md` ("The Windows box"; a move of build
   machine changed OpenSSL unnoticed); list PRs with `merged_at`, the open CodeQL alerts
   (`gh api repos/umbongo/nutshell/code-scanning/alerts?state=open`) and
   `gh release list` (without `gh`: `mcp__github__*`, or "not measured");
   name the version the whole harness gate tier last ran on
   (`docs/test-log/harness.md` check 1, brought up to date by each such run);
   count what the notes claim (test totals, open items); on `automaton`,
   report never-pushed branches (`repo-status` step 7), which may already
   fix an Open item. Check facts from a brief or an earlier session
   against git; mark the rest reported.
   - **Open items**: `git log --grep` each (stale items are the most
     common finding), then read the merged PRs' commit subjects, code and
     tests-only PRs alike: an item closed in other words escapes `--grep`
     (the subjects found #145's and #154's closures on 2026-12-13). Read
     a diff only where a subject touches the item.
   - **Token use** (maintainer, 2026-11-26; `automaton` only: elsewhere
     write "not measured", for host load too, and leave the window open; a
     later window from `automaton` leaves out the work done on the Windows
     box since 2026-12-20, so say that before comparing): run
     `token-usage.py` (beside this file) with `--since` the newest
     `docs/token-usage/*.json` file's `until` (never the last
     retrospective's date: windows must not overlap), `--until` now,
     `--repo ~/nutshell --compare` that file, and save `--json` there as
     `YYYY-MM-DD-<scope>.json`. Lead with controller cost (main session
     and orchestrators) per implementer agent, idle cache rewrites,
     compactions and the sub-agent start-up median; then the by-model
     shares (the index does not weigh Opus against Sonnet); per merge
     last, naming any PR whose work straddles the window's start. Say what
     changed in the loop and record it in `docs/token-usage/README.md`. If
     transcripts are gone (`cleanupPeriodDays`, 30), say so; do not compare.
   - **Host load** (maintainer, 2026-12-05; `automaton`, a resizable VM):
     `sar -q`, `-u` and `-r` on `/var/log/sysstat/saDD` for the busiest
     days give the peak load, the CPU's busy share (100 minus `%idle`) and
     the lowest available memory per 10 minutes (`HISTORY=7`: say so for
     older days), set beside the agents running then (sub-agent
     transcripts' first and last timestamps). Count the `tool_use` blocks
     named `TaskStop` in the window's main transcripts and set each beside
     that agent's `SubagentHandback` time (a text grep matched 62 on
     2026-12-13 where there were 13).
2. **Compact the notes document.** Move finished items to "Done" with the
   PR number and commit, keep "Open" in priority order, fix any counts.
   Do not delete history; the done list is the project's memory of why.
   Before an item moves, check any claim that closes it (a PR body's, a
   commit's or the measurer's own) against the commits and every part of
   the item: on 2026-12-13 the measurement agent reported M2 and L7
   closed, and M2 was closed only in part, L7 not at all. A closed item
   moves to Done; a partly closed one is rewritten to what remains,
   marked "partly closed by #N".
   Read each merged PR body's "Open items" line and its "not run", "Not verified", "Follow-ups",
   "Deferred" and "Known limits" sections and carry into Open what the
   notes lack (why: the 2026-11-12 retrospective, "Rules added").
   Move test logs whose checks are all settled, and which no row of
   `your-checks.md` names, to `docs/test-log/done/`.
   Leave untouched any Open item an unmerged branch edits (open pull
   requests, worktrees and local-only branches): it would conflict there.
3. **Update `MEMORY.md`.** Add only facts that will still be true next
   session (host limits, gate rules, API quirks, ref layout). Remove
   anything the docs now state better. Bump its "Last updated" line.
4. **Update or add skills** when a procedure was learned the hard way.
   One skill per job; keep each under about 100 lines (`feature-workflow`,
   about 300 lines, is the exception: it restates the merge path).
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
