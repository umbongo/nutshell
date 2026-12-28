---
name: repo-status
description: Survey the state of umbongo/nutshell — branches, tags, open pull requests, check results and how each branch relates to main. Use when asked "what are my branches", "what is open", "did CI pass", or before choosing where to start work. Handles the shallow clone and the branch/tag name collisions correctly.
---

# Repo status — branches, PRs and checks

Last updated: 2026-12-29 (snapshot branches; releases are measured). Changes are recorded in `.claude/CHANGELOG.md`.

## Why the naive commands mislead here

- A cloud session's clone is shallow and fetches only `main` and the
  session branch; `git branch -a` shows two branches, the remote has more.
  The clone on `automaton` is full and has `gh`, so `gh pr list` and
  `gh pr checks N` replace the `mcp__github__*` calls below; run
  `git fetch --prune origin` first, or deleted branches still show.
- `v1.0.76`, `v1.1.21` and `v1.3.46` are both a branch and a tag. A plain
  `git fetch origin v1.1.21` resolves to the tag.
- Ahead/behind counts without a merge base are wrong. Unshallow first
  if the question is about divergence.

## Procedure

1. **Remote truth first**:
   `git ls-remote --heads origin` and `git ls-remote --tags origin`.
2. **Fetch what you need by explicit refspec**:
   `git fetch origin refs/heads/<b>:refs/remotes/origin/<b>`.
3. **If divergence matters**: `git fetch --unshallow origin main`
   (about a minute, roughly 610 MiB), then
   `git rev-list --left-right --count origin/main...origin/<b>` and check
   `git merge-base` succeeds.
4. **Open pull requests**: `mcp__github__list_pull_requests` with
   `state: open` and a `fields` subset. For "merged or not" use
   `merged_at`, not `merged` (it reads false for merged PRs when a fields
   subset is requested).
5. **Checks on a PR**: `mcp__github__pull_request_read`,
   `method: get_check_runs`; `method: get` for `mergeable_state`.
6. **Session branch**: `claude/*` branches created by the harness exist
   locally with a remote-tracking ref but are not on the remote until
   pushed. Check `ls-remote` before claiming a branch is published.
7. **Never-pushed branches** (on `automaton`, worktrees in `~/nutshell-wt/`):
   `r=$(git ls-remote --heads origin) && comm -23 <(git for-each-ref --format='%(refname:lstrip=2)' refs/heads | sort) <(printf '%s\n' "$r" | sed 's|.*refs/heads/||' | sort)`
   (the `&&` keeps a failed `ls-remote` from listing every branch;
   `lstrip=2` because `short` prints `heads/v1.1.21` beside a tag), then
   `git log --oneline origin/main..<b>` for each and `git status --short`
   in each worktree. An upstream setting proves nothing
   (`git switch -c x origin/main` tracks `main`). Report them as local;
   never delete or push one unasked.

## Report shape

A short table: branch, tip subject, relation to `main` (ahead/behind or
"contained"), open PR if any. Then notes: which branches duplicate a tag,
which have an open PR, which are stale. Say explicitly when a number could
not be measured (shallow history) rather than reporting a wrong one.

## Stable facts, checked 2026-12-29

Snapshot branches with no tag: `v1.2.13` (the backup kept before the
v1.2.14 security fixes), `v1.2.41` (at `7960bd2`), `v1.2.60` (at
`0f5bf9a`, the comctl32 fix), `v1.2.89` (at `4c1a4e7`, the backup
before the AI switch and voice work) and `v1.3.11`. `v1.0.76`, `v1.1.21` and
`v1.3.46` are both a branch and a tag, and `git ls-remote --tags origin` lists eight
`archive/*` tags (a local `git tag` may show fewer). Merged feature
branches are deleted on merge; a local copy and its worktree under
`~/nutshell-wt/` can outlive the merge. Releases are
measured with `gh release list`. `docs/voice-realtime-speech-spec` is local-only on
`automaton` (one commit, `f79e110`: the Realtime API alternative to AI
speech, set aside, *reported*). The version on `main`, the open pull
requests and the branches in flight are measured each time, never read
from here.
