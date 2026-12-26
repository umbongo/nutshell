# Retrospective, 2026-12-26: ten merges, two releases, and the same lesson about failing tests

**Status**: DRAFT until its pull request is merged; the merge is the review.
**Covers**: merges into `main` after the 2026-12-24 marker `14984978` (PR #175) up to `787630ed`
(PR #185): #163, #176 to #179 and #181 to #185, 2026-12-24 to 2026-12-26 (10 merges, v1.3.45 to
v1.3.52). #180 came in through #181, so eleven pull requests closed as merged.
**Method**: full clone on the Windows box, in a worktree; `git log --merges --first-parent
14984978..origin/main`; `gh pr view` and the timeline of each pull request; every Open item of the
notes read against those pull requests; the new files in `docs/test-log/`; the workflows, the
process sections of CLAUDE.md, the skills and `MEMORY.md`; code-scanning alerts; `gh release list`;
`nutshell.exe -v`. `make test` was not run for this docs-only change: the counts are PR #185's
hosted job and its own runs. 26 of the harness's 98 gate cases were run on v1.3.52 for this
retrospective or for #185: those that need neither an SSH server nor the clipboard, and the local-shell ones.
**Not measured**: token use, host load and local-only branches, which live on `automaton`. Written
by claude-opus-5-6, which also wrote the code reviewed here. The maintainer asked for it after PR
#185 ("Run it").

## 1. Numbers

| Measure | 2026-12-24 | 2026-12-26 |
|---|---|---|
| Version on `main` | 1.3.44 | 1.3.52 |
| Merges in the period | 14 | 10: 6 code (#177, #178, #181, #183, #184, #185), 3 docs (#176, #179, #182), 1 Dependabot (#163) |
| Native tests, hosted (real libssh2) | 5,997 run, 3 skipped | 6,027 run, 0 failed, 3 skipped (#185 head) |
| Native tests, Windows | 5,993 run, 4 skipped | 6,023 run, 0 failed, 4 skipped |
| `wintest`, Windows | 386 run, 1 skipped | 404 run, 0 failed, 1 skipped |
| Harness, gate tier | 96 cases, all pass (v1.3.43) | 98 cases; 26 run on v1.3.52, all pass; the rest not since v1.3.43 |
| Hosted checks red on a code pull request | `Lint` twice, `analyze` once | none on any commit |
| Exe commits in the period / all time | 15 / 266 | 8 / 274 |
| Largest pull request | +8,089 (#166) | +3,114 (#185) |
| Opened to merged, code | 1 min to 7 h 19 min | 6 to 9 min; #180 68 min |
| `window.c` / `chat_listview.c` / `settings.c` lines | 8,124 / 5,859 / 4,979 | 8,189 / 5,914 / 5,370 |
| Libraries in the exe | OpenSSL 4.1.1, zlib 1.4, libssh2 1.11.1 | the same |
| Open CodeQL alerts on `main` | 0 | 0 |
| Last release | v1.3.14 | v1.3.50 (2026-12-24); v1.3.46 the same day |
| Open pull requests | 1 | 0 |
| Notes document, open items | 51 | 55 |
| Test logs open / done | 24 / 24 | 27 / 28 |

## 2. Findings, ranked by the cost of not acting

**F1. Failing tests were written off again, and again the app was at fault.** F3 of the last
retrospective was that two known failures had been called noise and were real; it recommended fixing
`test_voice_ws_fragmented`, and looking for the cause the second time a failure is seen.
- #178 found why a clipboard test failed (it tried once while another program held the clipboard) and
  stopped there. #181 listed the same test, and three more, as "tests this change does not touch".
  #183 met `test_voice_ws_fragmented`, "a known intermittent hang". Nobody asked whether the app also
  tried only once. It did: PR #184, made after the maintainer said "Fix the tests", found that copy
  and paste did nothing whenever another program held the clipboard. With it held 15 ms of
  every 45, v1.3.50 pasted 7 of 12 times. Every release so far has that fault.
- On 2026-12-26 `local_shell_powershell` failed when started from Git Bash. The session noted that
  `main` did the same and called it "not a bug". The critique of this retrospective questioned that,
  and a run with only the inherited "ignore Ctrl+C" flag changed shows the app passes it on to its
  shell, where Ctrl+C then does nothing. It is in Open.

**F2. Most of the harness has not run since v1.3.43, and two releases went out without it.** No pull
request in the window records a run of the gate tier: #183 ran three cases, #184 none, #185 five. The
harness README already asks for it before a change that touches what it covers, and v1.3.45 to v1.3.52
touched painting on resize, the wheel, Settings and every clipboard access. The SSH, telnet, mouse and selection
cases, which cover those, are the ones still not run. The tier takes about 20 minutes, needs the loopback `sshd`,
and overwrites the clipboard of a PC in use, which are reasons to skip it. An `-Only` list passed the wrong way ran
nothing and still reported success (fixed here).

**F3. Windows Defender stopped an old exe.** While v1.3.43 was started for a comparison on 2026-12-26, Defender
blocked it as `Trojan:Win32/Bearfoos.B!ml`. The ending marks a machine-learning verdict and not a match with
known malware, and a scan of the same file, and of v1.3.44, v1.3.46, v1.3.50 and v1.3.52, finds nothing. So it is most
likely a false alarm; it is not proven. The exe is unsigned and packed with UPX, both of which make such a
verdict more likely. The cost of not acting is a user whose PC removes Nutshell.

**F4. The step "hosted source checks green before the build" was followed by none of the six code
pull requests.** The last retrospective put it in `feature-workflow` after `Lint` had twice failed on
a built exe. Every code pull request of this window, #185 included, was opened with the version
bumped and the exe built; three as drafts, three not. No hosted check failed, so it cost nothing this
time. `Lint` answers within about two minutes of a push and all seven within seven, so the step is cheap; it stays, and
the next session follows it.

**F5. Reviews found what the tests did not.** #185 went to review with every suite and its harness cases
green. The review found six faults, among them output lost when the window was slow, the last
lines lost when a key was pressed as the shell ended, and the permission prompt naming the setting
and not the program. Three of the new tests were then run with their fault put back, and failed. In #178 two
review rounds found that earlier versions of the fix could blank the terminal.

**F6. `wintest` is slow to iterate on.** It compiles every source in one command on every run,
several minutes on twelve threads. For #185 a throwaway runner with only the changed tests built in
three seconds. `make test` has built per object since #87.

**F7. Small upkeep was left behind.** Four settled test logs stayed in the open
folder, and the notes, `MEMORY.md` and the release line described v1.3.44.

**F8. Four proposals have no ruling.** P-a to P-c were put on 2026-12-13 and P-d on 2026-12-24, and
both pull requests were merged without one. Neither has the question of cppcheck on the Windows box.

What went well: all seven checks were green on every code pull request before its merge, with no
`--auto`. Two of the last retrospective's recommendations were acted on the same day: the release, and
Dependabot's #163 with its security fix. #184 measured each unsteady test before and after, over
hundreds to thousands of runs. The administrator shell was chosen from five mockups before any
code, and unlike the keys of #166 nothing about its look has been reopened so far.

## 3. Recommendations, apart from the changes in this pull request

1. **Fix Ctrl+C in a local shell started from Git Bash** (F1).
2. **Run the whole gate tier** (F2), at a time when the PC is not in use, and then **release v1.3.52 or later** once the administrator shell has been tried (`your-checks.md` 20):
   v1.3.50 has the clipboard fault. A tag needs the maintainer's word.
3. **Build `wintest` per object** (F6), as `make test` is.
4. **Make the harness put the clipboard's text back** (F2).
5. **Carried from 2026-12-24**: turn off "Allow auto-merge" in the repository's settings (still on;
   the maintainer's to do); install cppcheck on the Windows box (a download, so it needs their word); build the
   approved network-device levels.

### Proposals for the maintainer to rule on

- **P-e (F1): a test failure seen a second time is explained before the next code merge, and the
  explanation answers one question: does the app do the same thing the test does?** If it cannot be
  explained soon, the maintainer says whether to wait. Recommended: the advice alone was not followed.
- **P-f (F2): the whole gate tier runs before a pull request that is to be released is merged.** The
  tags of v1.3.46 and v1.3.50 were put on a merge seconds to minutes old, so "before the tag" would be too late. On a
  yes, `feature-workflow` step 10 and the harness README say so.
- **P-g (F3): what to do about Defender.** Sign the exe (a certificate costs money, and also removes "Unknown
  publisher" from the administrator prompt), ship it unpacked (10.9 MB and not 5.9), report the false alarm to
  Microsoft, or wait. Recommended: wait unless it blocks a current version, and then ship unpacked.
- **P-d, carried from 2026-12-24: where the exe is built, and with which libraries.** Recommended
  as before: stay on the Windows box and write the versions down.
- **P-a to P-c, carried from 2026-12-13.** Recommended: let P-a (a spec quotes its approval) and P-c (a
  compacted final review is redone) lapse, since nothing in two windows bears on them, and rule on
  P-b (an "Open items" line in every code pull request body).

## 4. Changes in this pull request

- **Notes document**: header counts and release; the `test_voice_ws_fragmented` hang closed by #184; one
  line for the window's work; four new items: Ctrl+C, Defender, the pull requests' follow-ups, and the
  harness and `wintest`.
- **`MEMORY.md`**: the marker; baselines; Defender; when `ns_show_painted()` is needed; the administrator shell's
  second role for the exe; releases; sizes.
- **`checkpoint` skill**: name the version the whole gate tier last ran on; move settled logs to `done/`.
- **`docs/test-log/`**: four settled logs moved to `done/`; `harness.md` records what ran on v1.3.52.
- **`tests/integration/`**: `Run-Integration.ps1` splits an `-Only` list that arrives as one string, names what did not
  run, and fails when nothing ran. The README says how to start it, and two stale lines are corrected.
- Workflows and scripts: read, pins current, nothing changed. CLAUDE.md: nothing changed.

## 5. Critique

One round, by claude-fable-5-2, on the whole change. Eleven findings; it also confirmed the merge, timing,
size and check figures of section 1.

1. **The Git Bash note writes off a failing case, F1's own mistake**: accepted, tested and true. Now an Open item.
2. **The first P-e would not have caught the clipboard fault, and #178 had looked**: accepted; F1 and P-e reworded.
3. **"Not since v1.3.43" stood in five places**: accepted; `harness.md` holds it, the others point there.
4. **The `-Only` trap reports success; fix the script**: accepted for `-Only`. Putting the clipboard back stays
   a recommendation, since more than text can be on it.
5. **`ns_show_painted()` is not what every window uses**: accepted, narrowed.
6. **"Settled" is not defined, and a second sentence is no remedy**: accepted; the sentence is gone, and
   the checkpoint moves only logs that `your-checks.md` does not name.
7. **The gate-tier proposal clashes with two texts and comes too late at a tag**: accepted; P-f reworded.
8. **Dropping the push-before-build step is not supported**: accepted; the proposal is withdrawn and the step stays.
9. **F1's evidence is narrower than its wording**: accepted. That one session wrote and ignored the advice is
   not known, so it is not claimed.
10. **F5 overstated in three places**: accepted, corrected.
11. **A stale line beside the new paragraph**: accepted in part: two checks are required, and seven are waited for.

No second round: each fix narrows a statement or is what the finding asked for. The Defender finding came after
the critique and has not been through it.
