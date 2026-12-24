# Retrospective, 2026-12-24: fourteen merges, the Windows checks run at last, and a build that changed its libraries

**Status**: DRAFT until its pull request is merged; the merge is the review.
**Covers**: merges into `main` after the 2026-12-13 marker `3324269` (PR #160) up to
`14984978` (PR #175): #161, #162 and #164 to #175, 2026-12-13 to 2026-12-24 (14 merges;
v1.3.31 to v1.3.44).
**Method**: full clone on the Windows box, in a worktree; `git log --merges --first-parent
3324269..origin/main`; `gh pr view` for each pull request (dates, size, commits, body); every
Open item of the notes document checked against the window's commits and, where it held hand
checks, sub-check by sub-check against the results in `docs/test-log/`; every file under
`.github/workflows/` and `.github/scripts/`; the process sections of CLAUDE.md, the four skills
and `MEMORY.md`; open code-scanning alerts; `gh release list`; `nutshell.exe -v` of the first and
last exe of the window. `make test` was not run for this docs-only change: the native count is
PR #175's hosted `Native tests` job, the Windows counts are that pull request's own runs.
**Not measured**: token use, host load and the local-only branches, which live on `automaton`
(unreachable on 2026-12-20, not tried since). Written by claude-opus-5-6, which also did much of
the work reviewed here; a claude-sonnet-5-6 agent matched the notes with the test logs. The
maintainer asked for it after PR #175 ("Run it").

## 1. Numbers

| Measure | 2026-12-13 | 2026-12-24 |
|---|---|---|
| Version on `main` | 1.3.30 | 1.3.44 |
| Merges in the period | 21 | 14: 11 code (#162, #164, #166 to #170, #172 to #175), 3 docs (#161, #165, #171), 0 Dependabot |
| Native tests, hosted (real libssh2) | 5,832 run, 3 skipped | 5,997 run, 0 failed, 3 skipped (#175 head) |
| Native tests, Windows | not run | 5,993 run, 0 failed, 4 skipped |
| `wintest` | 374 run, 9 skipped (Wine) | 386 run, 0 failed, 1 skipped (Windows) |
| Harness, gate tier | not run | 96 cases, all pass (v1.3.43) |
| Hand checks | 36 version logs and the older backlog open, none run in the window | 453 checks gone through on v1.3.42: 328 passed, 31 failed, 93 wait for a person, 1 skipped; 30 of the 31 pass on v1.3.43 |
| Test logs open / done | 37 / 3 | 24 / 24 |
| Exe commits in the period / all time | 15 / 251 | 15 / 266 |
| Largest pull request | +10,430 (#158) | +8,089 (#166); #174 +3,392 in 39 commits |
| Opened to merged, code | 6 min to 13 h 20 min | 1 min (#164) to 7 h 19 min (#166) |
| `window.c` / `chat_listview.c` / `settings.c` lines | 7,885 / 5,528 / 4,640 | 8,124 / 5,859 / 4,979 |
| The nine `ai_chat*.c` files | 9,392 | 9,901 |
| Libraries in the exe | OpenSSL 3.6.1, zlib 1.3.1, libssh2 1.11.1 (v1.3.31) | OpenSSL 4.1.1, zlib 1.4, libssh2 1.11.1 |
| Open CodeQL alerts on `main` | 0 | 0 |
| Last release | v1.3.14 (2026-12-05) | v1.3.14; v1.3.15 to v1.3.44 unreleased |
| Open pull requests | 0 | 1 (#163, Dependabot, since 2026-12-16) |
| Notes document, lines / open items | 1,377 / 65 | 1,093 / 51 |
| `fuzz-weekly.yml` | green | 2026-12-14 and 2026-12-21 green |

## 2. Findings, ranked by the cost of not acting

**F1. The exe changed its libraries when it changed its build machine, and nothing said which.**
`automaton` was unreachable on 2026-12-20, so v1.3.32 and every build since came from the Windows
box, which links MSYS2's packages. OpenSSL went from 3.6.1 to 4.1.1 and zlib from 1.3.1 to 1.4.
PR #164's body says the libraries are "MSYS2's pacman builds, not the vcpkg baseline"; no pull
request names the versions, and `vcpkg.json`, CLAUDE.md and README's build section went on
describing the pinned ones. The new versions work (the SSH harness cases pass on them), but they
are not pinned: a package update on that PC changes the TLS and SSH code of the next exe, and no
check would notice. The planned OpenSSL rebuild (security review H3) also assumed vcpkg. The
folder where OpenSSL would look for its config file moved too, from `/etc/ssl` to
`/mingw64/etc/ssl`; the call at startup that stops it reading one covers either.

**F2. Nothing has been released since v1.3.14.** Thirty version numbers sit between the last
release and `main`. Among them are the classifier's security fixes (#151, #156), web fetch's
(#148, #154), and the settings save that could fail (#175). The reason given for waiting, that no
build had been run on Windows, is gone.

**F3. Two known failures were written off as noise, and both were real.**
- A `config_save` test failed now and then in five pull requests (#164, #166, #167, #170, #174).
  They called it "unrelated", "one-off", "known occasional" or "old". It was the product: with
  another program holding the file for a few milliseconds, Settings failed to save. PR #175 fixed
  it. Under a program that held the file on purpose, 286 of 711 saves failed before and 0 of 1,765
  after.
- `wintest` "cannot start on this PC" in seven pull requests (#166 to #170, #172, #173). The cause
  was one missing manifest, fixed in #174 (ca1ae734). Until then the Windows-only tests ran in
  throwaway runners or not at all.

**F4. Running the hand checks was worth it, and most never needed a person.** The last three
retrospectives reported the logs as open and unrun. When the maintainer asked for it, a session
settled 359 of 453 in a day with posted messages, a loopback SSH server, stand-in AI and speech
servers and a sound file as the microphone. The faults it found were invisible to the native suite
and to Wine: a reply in progress lost on undocking, a picture sent without text dropped,
scrollback lines doubled on a fast resize. The limit: a stand-in written here
proves little about a real provider, and those checks stay on the maintainer's list.

**F5. The hosted checks found faults after the exe was built.** `Lint` flagged an uninitialised
rectangle in #166 and again in #170, and each cost a version number and another exe; `analyze`
flagged a test helper in #174. The Windows box has no cppcheck, clang or Wine, so nothing local
could have caught them. `selftest-wine` now runs nowhere; the harness's self-report cases cover the
same promise on Windows.

**F6. CLAUDE.md contradicted the maintainer's rules.** It still told a session to use
`gh pr merge --auto`, which merged #164 before `analyze` had finished; the maintainer ruled that
out the same day. The rule that sessions run the checks themselves (2026-12-22) was not in the
repository either. A session on another machine would have followed the old text.

**F7. The approved network-device levels are not built.** #165 classified the commands and the
maintainer approved the levels; #167 moved today's rules into tables without changing one. Section
9.2 of the spec lists what still runs at too low a ceiling, first of all reads that show stored
secrets.

**F8. Look and feel was settled after the merge.** The maintainer had seen screenshots of #166 in
all four themes, and #168, #169 and #170 still followed within a day of using it. Each was small
and quick; the cost was three more builds.

**F9. The last retrospective's proposals have no ruling.** P-a to P-c and its recommendation 2 are
carried below. Its recommendation 1, a Windows session, is done.

What went well: every code pull request had one review by a model that did not write it, and all
seven checks were green before each code merge except #164 (F6). #175 showed its fault failing before
fixing it. Its first measurement showed no failures either way, was recognised as proving
nothing, and was redone.

## 3. Recommendations, apart from the changes in this pull request

1. **Release v1.3.44** (F2). A tag needs the maintainer's word.
2. **Merge Dependabot's #163.** It moves the two CodeQL actions to 4.39.7, which fixes a token
   exposure advisory (GHSA-r4rr-x8p7-qv2x). All seven checks are green.
3. **Build the approved network-device levels**, 9.2's P1 first (F7).
4. **Fix `test_voice_ws_fragmented`**, which can hang `wintest` on a busy PC, before it becomes the
   next failure people learn to ignore (F3).
5. **Look for the cause of a repeated test failure the second time it is seen** (F3). Not made a
   rule here: the maintainer may want it as one.
6. **Install cppcheck from MSYS2 on the Windows box** (F5), so `lint-gate` runs before the build. It
   is a download, so it needs the maintainer's word; the hosted `Lint`, with its pinned release,
   stays the authority.
7. **Turn off "Allow auto-merge" in the repository's settings** (F6), so `--auto` cannot be used by
   mistake. The maintainer's to do.

### Proposals for the maintainer to rule on

- **P-d (F1): where the exe is built, and with which libraries.** Either stay on the Windows box
  and write the library versions down (a line in `vcpkg.json`'s place that the pull request must
  update when `nutshell.exe -v` changes), or go back to `automaton` and its pinned vcpkg build, or
  install the pinned vcpkg libraries on the Windows box. The first is the least work and is
  recommended; it leaves the versions visible but not reproducible. README's build section is
  corrected with whichever is chosen.
- **Carried from 2026-12-13, not ruled on:** P-a, a spec's Status line quotes the approval; P-b, an
  "Open items" line in every code pull request body; P-c, a final review that was compacted is
  redone; and what "before any fix" requires of the main session (its recommendation 2). P-b is the
  one this window supports: one item closed on 2026-12-05 (#145) was still listed as open
  until today.
- **Also carried**: the 367k compaction threshold, the release link's timing, one `make clean` per
  build brief, and counting `TaskStop` in `token-usage.py`. All concern `automaton`; nothing in this
  window bears on them.

## 4. Changes in this pull request

- **Notes document**: header counts and release status; 18 items moved to Done, each with its pull
  request and the log or commit that settles it; one line for the window's own work. The long
  "nothing run on Windows" lists became a pointer to `your-checks.md`, and the sub-checks that no log
  covers are kept in one item of their own. New: the network-device levels, the library
  question, and the follow-ups the merged pull requests named.
- **`MEMORY.md`**: the marker; the Windows box as the build machine and what it cannot run; the
  exe's libraries; baselines; no auto-merge; no run-time file but the config; the Open summary and
  file sizes.
- **CLAUDE.md**: the merge commands without `--auto`, and the maintainer's rule that sessions run the
  checks first, both quoted and dated; where the exe is built and with which libraries.
- **Skills**: `feature-workflow` follows those two rules and puts the hosted source checks before the
  build on Windows; `checkpoint` says what cannot be measured off `automaton` and compares the exe's
  libraries.
- **`docs/test-log/README.md`**: no longer says the exe is built on Linux and unrun on Windows.
- **`fuzz-weekly.yml`**: a comment that counted seven fuzz targets (there are twelve) no longer
  counts them. No workflow changes what it enforces.

## 5. Critique

One round, by claude-fable-5-2, on the edits to CLAUDE.md, the skills and `fuzz-weekly.yml`. Ten
findings; it also confirmed the #164 timing, the two `Lint` failures and the library versions.

1. **The library versions have no recorded baseline, and a build on `automaton` would silently move
   them back**: accepted. The check applies on either machine and compares with `MEMORY.md`. Its
   cheaper idea, a committed file a script compares, changes the gate, so it is part of P-d.
2. **"Run the checks yourself" clashes with "no late push"**: accepted. The checks run on the exe
   just built, and one commit carries the exe and the results; a failed check is fixed first.
3. **A pull request from `automaton` leaves checks nobody tried**: accepted. The next session on
   the Windows box runs them, and always before the maintainer is asked.
4. **`your-checks.md` is a shared file with no format for adding a line**: accepted in part. New
   lines take the next free number and results go in the version's log. A conflict between two
   open pull requests is accepted as rare and cheap.
5. **"Only a person on Windows" is no longer true**: accepted, reworded in three places.
6. **`lint-gate` is missing only because cppcheck is not installed**: accepted; the text says so, and
   installing it is recommendation 6.
7. **The no-auto-merge rule is prose while the repository still allows auto-merge**: accepted as
   recommendation 7; two stale phrases are gone.
8. **The merge commands do not establish "all seven"**: accepted; the names are listed, and the
   head commit is read with them.
9. **An open token window will later read as a saving**: accepted; `checkpoint` says what it leaves
   out.
10. **The quotation dropped the sentence that explains the list**: accepted.

No second round: each fix is a narrowing the finding asked for.
