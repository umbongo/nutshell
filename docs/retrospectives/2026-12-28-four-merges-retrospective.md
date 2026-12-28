# Retrospective, 2026-12-28: four merges, and a fault that arrived after the final review

**Status**: DRAFT until its pull request is merged; the merge is the review.
**Covers**: merges into `main` after the 2026-12-26 marker `787630ed` (PR #185) up to `2ce5d3b3`
(PR #189): #186 to #189, 2026-12-26 to 27 (4 merges, v1.3.53 and v1.3.54).
**Method**: full clone on the Windows box, in a worktree; `git log --merges --first-parent
787630ed..origin/main`; each pull request's body, timeline, workflow runs and check times; the review reports of
#188; the Open list, test logs, workflows, skills, `MEMORY.md` and the process sections of CLAUDE.md;
code-scanning alerts; `gh release list`; `nutshell.exe -v`. `make test` was not run for this docs-only
change: the counts are #188's.
**Not measured**: token use, host load and local-only branches, which live on `automaton`. Written by
claude-opus-5-6, which also led #187 to #189. The maintainer asked for it after #189 ("Run it").

## 1. Numbers

| Measure | 2026-12-26 | 2026-12-28 |
|---|---|---|
| Version on `main` | 1.3.52 | 1.3.54 |
| Merges in the period | 10 | 4: 2 code (#187, #188), 1 docs (#186), 1 CI (#189) |
| Native tests, hosted (real libssh2) | 6,027 run, 3 skipped | 6,088 run, 0 failed, 3 skipped (#188 head) |
| Native tests, Windows | 6,023 run, 4 skipped | 6,084 run, 0 failed, 4 skipped |
| `wintest`, Windows | 404 run, 1 skipped | 407 run, 0 failed, 1 skipped |
| Harness, gate tier | 98 cases; last whole run v1.3.43 | 100 cases; 7 run on v1.3.53 and 6 on v1.3.54, all pass; last whole run still v1.3.43 |
| Hosted checks red on a code pull request | none | `Version bump` on five pushes to drafts, by design; nothing else |
| Exe commits in the period / all time | 8 / 274 | 2 / 276 |
| Largest pull request | +3,114 (#185) | +5,331 (#188) |
| Opened to merged | 6 to 9 min; #180 68 min | #187 3 h 52 min, #188 27 h 17 min, #189 9 min |
| `window.c` / `chat_listview.c` / `settings.c` lines | 8,189 / 5,914 / 5,370 | 8,189 / 5,914 / 5,440 |
| Libraries in the exe | OpenSSL 4.1.1, zlib 1.4, libssh2 1.11.1 | the same |
| Open CodeQL alerts on `main` | 0 | 0 |
| Last release | v1.3.50 | v1.3.50 |
| Notes document, open items | 55 | 54 (two closed, one added) |
| Test logs open / done | 27 / 28 | 28 / 28 |

## 2. Findings, ranked by the cost of not acting

**F1. The worst fault of #188 came in with the last small fixes, after the final review had said "ready to
merge".** The final review found nothing that had to be fixed and ten minor points. The commit that
answered them (37d776a2) made a saved Windows voice switch to a cloud voice when the assistant's provider was
changed: reply text would have gone to a provider the user never chose for it. Every suite was green, and the
commit's own new test, `test_voice_page_upgrader_opens_as_fresh`, expected the faulty result, although the
spec said the opposite in two places. What caught it was the review of that one diff, which
`feature-workflow` asks for after every fix wave, which compared the same steps in v1.3.52's Settings window.
That reviewer's proposed fix left a second way into the same fault, which the main session found.
So: the review of the last fixes is not a formality, and a reviewer's own patch is read like any other code.
No rule changes; both are what the workflow already says.

**F2. OpenAI's speech models shut down on 2027-01-06, nine days from now** (by OpenAI's page as read on 2026-12-05). The row stays in Nutshell by the
maintainer's decision, to be removed after that date. Nothing says what a saved OpenAI voice then becomes;
from that day until the row is gone, reading aloud with it fails with OpenAI's own error. It stood near the end of
the Open list; it is now fourth.

**F3. The version v1.3.50 users have carries two faults that `main` has fixed.** Copy and paste can do nothing while
another program holds the clipboard (#184), and Ctrl+C does nothing in a local shell started from Git Bash
(#187). The last retrospective recommended a release once the harness gate tier has run whole and the
administrator shell has been tried. Neither has happened. The SSH, telnet, mouse and selection cases have not run since v1.3.43.

**F4. A check that fails by design hid the ones that matter.** Of the nine failed workflow runs since
2026-12-13, seven were `Version bump` before the version was raised and two were `Lint` finding real faults; GitHub sent the same e-mail for each. It
took the maintainer's question to change it (#189). The check now waits until a pull request is ready.

**F5. Proposals put only in a retrospective get no answer.** P-a to P-g have been in one, two or three merged retrospectives and
none had a ruling. This time they were also asked for in the session, and all seven were
answered the same day (section 3).

What went well: both code pull requests had every source check green before the build commit (at 07:06:55 and
the commit at 07:07:17 for #187), the step that none of the six followed last time (its F4). Ctrl+C, that retrospective's
first recommendation, was fixed the same day with tests that fail without the fix. The Voice page was chosen
from pictures before any code. Its upgrade was rehearsed with a config saved by the real v1.3.53 exe.
A hand-written config had first raised a false alarm about a lost key.

## 3. Recommendations, apart from the changes in this pull request

1. **Remove the OpenAI speech row** (F2) in the next code pull request after 2027-01-06, or earlier.
2. **Run the whole gate tier on v1.3.54, then release it** (F3), once `your-checks.md` 20 and 21 have been tried.
   The tier takes about 20 minutes and overwrites the clipboard. A tag needs the maintainer's word.
3. **Carried**: build `wintest` per object; make the harness put the clipboard's text back; turn off "Allow
   auto-merge" in the repository's settings (still on; the maintainer's to do); install cppcheck on the Windows box (a download, so it
   needs their word); the approved network-device levels.

### Proposals, ruled on 2026-12-28

The maintainer answered "yes to all" to these recommendations.

- **P-f: the whole gate tier runs before a pull request that is to be released is merged.** Yes. For a version already
  merged, such as v1.3.54, this is read as: before its tag.
- **P-e: a test failure seen a second time is explained before the next code merge**, answering whether the app does
  the same thing the test does. Yes.
- **P-g: Windows Defender.** Wait unless it blocks a current version, then ship the exe unpacked.
- **P-d: where the exe is built.** Stay on the Windows box and write the library versions down.
- **P-b: every code pull request body has an "Open items" line.** Yes: #188's body names none of the five things it
  left on purpose. They reached the notes only because the same session wrote this; with 20 merges between two
  retrospectives, another session would miss them.
- **P-a (a spec quotes its approval) and P-c (a compacted final review is redone).** Dropped: nothing in
  three windows bears on them.

## 4. Changes in this pull request

- **When a retrospective is asked for** (maintainer, 2026-12-28, while this one was being made: "only ask for a
  retro after every 20 merges"): CLAUDE.md, `MEMORY.md`, and the `checkpoint` and `feature-workflow` skills. It
  replaces the ask after each merge. Read here as: at the 20th, 40th, 60th merge since the marker. This retrospective covers 4 merges because it had already been started.
- **The rulings of section 3**: CLAUDE.md, the `feature-workflow` skill (the pull request body, step 10, failures), `MEMORY.md`, the
  harness README, and README's build section and `vcpkg.json`, which still named the old libraries.
- **Notes document**: counts; two items closed or cut down by the rulings; Ctrl+C closed by #187; one line for the window's work; the OpenAI row moved up; the Voice page's
  follow-ups added.
- **`MEMORY.md`**: the marker, now `2ce5d3b3`; baselines; how to rehearse an upgrade; sizes; the older history of the cadence is shortened.
- **`docs/test-log/harness.md`**: what ran on v1.3.53 and v1.3.54. No log could move to `done/`.
- Workflows and scripts: read, pins current (no Dependabot pull request open), nothing changed.

## 5. Critique

One round, by claude-fable-5-2, on the whole change. Six findings; it also confirmed the merge, timing, check,
size, commit and Open figures of section 1.

1. **A "no" was stored nowhere, so every session from the 21st merge on would ask again**: accepted. The rule is now
   every 20th merge, which needs no record.
2. **P-b was dropped on a premise #188 contradicts, and by silence**: accepted. P-b is recommended, and nothing is
   dropped without a word from the maintainer.
3. **The rule text added to the maintainer's words, and the changelog did not say so**: accepted. The additions are
   gone but for the reading "20th, 40th, 60th", which is marked as one; the changelog names what went.
4. **Three wrong or missing statements** (the OpenAI item's place, cppcheck, when OpenAI's error starts): accepted, corrected.
5. **Nobody counts when the maintainer merges**: accepted in part. The session that confirms such a merge counts. A 20th
   merge that no session saw is not asked about until the 40th, which is the cost of keeping no record.
6. **The token-use window's transcripts may expire before anyone is prompted**: accepted as a fact, already in `MEMORY.md`;
   the rule against mentioning a retrospective is gone.


A second round, by a fresh claude-fable-5-2, on the texts of the rulings. Seven findings:

1. **Three texts still let `automaton` build the committed exe**: accepted, corrected.
2. **Finding H3 of the security review was downgraded by the ruling on where to build**: accepted; it is open again, and named
   as not ruled on.
3. **A second failure cannot be recognised if the first is not written down**: accepted. Failures are named in the pull
   request body, with the search that finds them; two long-fixed "known" failures left `harness.md`.
4. **The gate-tier rule went beyond the yes and was loose**: accepted in part. Reading it as "before the tag" for a version already
   merged stays, marked as a reading, or v1.3.54 could never be released; the rest is reworded.
5. **The checkpoint did not read the "Open items" line**: accepted; it does now, and "code" means `src/`.
6. **"Current" and "blocked" were undefined for Defender**: accepted, with what unpacking takes.
7. **The changelog's critique line seemed to cover the rulings**: accepted.
