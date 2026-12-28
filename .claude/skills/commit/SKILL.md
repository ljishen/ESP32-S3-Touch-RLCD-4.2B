---
name: commit
description: This project's commit procedure, from "commit this" to a pushed tag. Covers tools/review.sh, the review by the other vendor's model, board verification, the commit message and releases. Use when a change is ready to commit, or the user asks to release, tag or push. It replaces the "Reviewing before a push" section of the global rules for this repo; the global rules still apply wherever this file says nothing.
---

# Commit

Commit a requested change without asking once its checks, review and board verification pass. Push only when the user asks.

History on `main` is linear, with no merge commits and no pull requests. Commit on a local branch made from `main` (`git switch -c <area>-<topic>`), so `main` only moves when the user asks to push. To push: `git switch main && git merge --ff-only <branch> && git push origin main`, then delete the branch.

## 1. Clean up

- Remove probe code added for diagnosis: extra console commands, traffic and timing logs, `TODO-PROBE` blocks. When you add probe code, mark it `TODO-PROBE` so step 2 finds it.
- A change of `partitions.csv` or an NVS key or format needs the user's explicit yes: devices in the field keep their table and their settings. Ask before going on.
- Keep one change per commit. Split unrelated work before review.

## 2. Check

Run `tools/review.sh -m "<purpose: the symptom and why the change fixes it>"`, with a range (`tools/review.sh HEAD~3..HEAD`) when a series of commits makes the change. It prints the review level, runs the checks the change needs in the build container, runs the guards and writes `build/review/brief.md`.

- Fix every FAIL before review. Read the check's log in `build/review/` and do not paste it whole.
- A WARN goes to the reviewer as it is. The `partitions` guard fails until the user has said yes (step 1); then rerun with `--allow-partitions`.
- `--quick` and `--no-build` are for re-runs while you are fixing. The last run before the commit has neither flag.
- Level `none`: no review; go to step 5. Instruction files (`CLAUDE.md`, `REVIEW.md`, `.claude/`) get a check that every path, command and name they mention still exists.

## 3. Review

The other vendor's model reviews: Codex when Claude Code made the change, Claude Opus when Codex did. Run it with the command under "Running the reviewer" in your global rules, from the root of this checkout; `tools/review.sh` writes the brief and does not review. If the reviewer cannot run, ask the user. For Claude, append the diff to the prompt. The prompt:

```
You are the reviewer: review by yourself, start no other agent, change nothing.
Ask for no new comment; want a wrong one deleted or shortened.
Read build/review/brief.md (purpose, checks and results, guards, deferred items) and REVIEW.md first.
Review <`git diff HEAD` and every untracked file the brief lists | the range>.
Tag each finding important, nit or pre_existing, with file, line and the case where it goes wrong.
Your last line is REVIEW COMPLETE if you read the whole change, otherwise REVIEW INCOMPLETE: and the reason.
```

Settle the findings as the global rules say. This project adds:

- Rounds: 1 on the whole change; when a fix changed logic, another on the fixes only. At most 3 rounds for core code (level `high`) and 2 for the rest, then stop uncommitted and propose a split.
- After each round of fixes, run `tools/review.sh` again and give the next reviewer the new brief.
- A postponed finding goes to `docs/review-deferred.md`, one line each:
  `` - `path/to/file.cpp`:LINE <finding> (tag, YYYY-MM-DD, deferred by the user | the agent) ``

## 4. Verify on the board

Do this when the brief says `Board verification: needed`. Do it after the last review fix, so the board runs the code you commit.

1. `tools/idf.sh build`, then `tools/idf.sh -p /dev/ttyACM0 erase-otadata` and `tools/idf.sh -p /dev/ttyACM0 app-flash`. `app-flash` writes only `ota_0`; after an OTA update the board may boot `ota_1`, and so the old image, until otadata is erased. Erasing otadata keeps NVS and the settings.
2. `tools/env.sh python tests/board/test_board.py`: every step must pass. Add `--alarm` when alarms, ringing or audio changed. To repeat one step, name it (`... test_board.py memory`).
3. Exercise the changed behaviour itself: the real XiaoZhi service for assistant changes, a 120 s play per stream for radio changes, a broken network for OTA changes. Note the numbers (times, bytes, heap and stack headroom from `stat`).
4. When a fix after this touches `main/`, repeat items 1 and 2.

When `/dev/ttyACM0` is missing, tell the user and ask whether to commit without board verification. Say so in the commit body if they agree.

## 5. Commit

Study `git log` for the form; in short:

- Subject: `Area: what changed for the user`, under about 72 characters. The area is an app, a service or a subsystem (`Radio`, `Software Update`, `Assistant`, `CI`, `Build`).
- Body, wrapped at 72: the symptom the user saw, the cause, the fix, then how it was tested on the board, with numbers. Name types and files where a reader needs them. Group a large change under short headings with `-` lists.
- No review transcript in the message.

## 6. Release (only when the user asks for one)

1. Bump `PROJECT_VER` in `CMakeLists.txt` (the one place the version lives) to `vX.Y.Z`. Grep the repo for the old version string and update anything that is not history.
2. Run `tools/review.sh` before committing (its `version` guard checks the format and that the tag is new), then commit with subject `vX.Y.Z: <the user-visible changes since the last tag, comma separated>`.
3. `git tag -a vX.Y.Z -m vX.Y.Z` on that commit.
4. When the user asks to push: fast-forward `main` to the branch as above (the tag stays on the same commit), then `git push origin main vX.Y.Z`, then `gh run watch` the CI run. The release job fails when the tag does not match `latest.json`. Report the release URL.

## 7. Report

Tell the user: the review rounds and how each blocking finding was settled, the findings listed rather than fixed, the board results, and checks that failed in files outside the commit (do not fix those).
