---
name: commit
description: Use for commits, pushes, tags and releases in this firmware project. Covers cross-vendor review and board verification.
---

# Commit

Commit on a branch from `main` once the required checks, review and board verification pass. Only push when asked. Fast-forward `main`, push to `origin` without a pull request and clean up the branch after the push.

## 1. Clean up

- Remove probe code added for diagnosis: extra console commands, traffic and timing logs, `TODO-PROBE` blocks. When you add probe code, mark it `TODO-PROBE` so step 2 finds it.
- A change of `partitions.csv` or an NVS key or format needs the user's explicit yes: devices in the field keep their table and their settings. Ask before going on.

## 2. Check

Run `tools/review.sh -m "<symptom and why the fix works>"`. For a series, append the full range, e.g. `HEAD~3..HEAD`. The script writes `build/review/brief.md` and sets the review level for this project.

- Fix every FAIL before review. Read the log in `build/review/` without pasting it in full. Pass WARNs to the reviewer unchanged.
- Use `--allow-partitions` only after the approval in step 1. Omit `--quick` and `--no-build` on the final run.
- Check every path, command and name in changed instruction files. At level `none`, skip independent review and go to step 5.

## 3. Review

`tools/review.sh` only prepares the review. Run the other vendor's reviewer from the checkout root. If it cannot run or finish, ask the user.

- For Claude Code changes, use the Codex command in Claude Code's global “Running the reviewer” section.
- For Codex changes, pipe the prompt and diff to `claude -p --model opus --safe-mode --no-session-persistence --tools Read,Grep,Glob`. Include each commit's patch for a series.

Use the global `review-before-push` skill for the prompt and handling findings. Have the reviewer read `build/review/brief.md` and `REVIEW.md` first and inspect every untracked file listed in the brief.

- After fixes, rerun `tools/review.sh` and supply the fresh brief for any follow-up. Recheck only the fixes and any regrouped patches. If blocking findings remain after three rounds for `high` or two for other levels, stop before committing and propose a split.
- A postponed finding goes to `docs/review-deferred.md`, one line each:
  `` - `path/to/file.cpp`:LINE <finding> (tag, YYYY-MM-DD, deferred by the user | the agent) ``

## 4. Verify on the board

When the brief says `Board verification: needed`, run the [verify-board skill](../verify-board/SKILL.md) after the last review fix. Every step must pass. Repeat it if a later fix touches `main/`.

When `/dev/ttyACM0` is missing, tell the user and ask whether to commit without board verification. Say so in the commit body if they agree.

## 5. Commit

Follow the style in `git log`.

- Subject: `Area: what changed for the user`, under about 72 characters. The area is an app, a service or a subsystem (`Radio`, `Software Update`, `Assistant`, `CI`, `Build`).
- Body, wrapped at 72: the symptom the user saw, the cause, the fix, then how it was tested on the board, with numbers. Name types and files where a reader needs them. Group a large change under short headings with `-` lists.
- No review transcript in the message.

## 6. Release (only when the user asks for one)

1. Set `PROJECT_VER` in `CMakeLists.txt` to `vX.Y.Z`. Leave published release records and compatibility baselines at their actual versions.
2. Run `tools/review.sh` before committing (its `version` guard checks the format and that the tag is new), then commit with subject `vX.Y.Z: <the user-visible changes since the last tag, comma separated>`.
3. `git tag -a vX.Y.Z -m vX.Y.Z` on that commit.
4. When asked to push, fast-forward `main`, run `git push origin main vX.Y.Z` and follow CI with `gh run watch`. The tag must match `dist/latest.json`. Report the release URL.

## 7. Report

Follow `review-before-push` for reporting and failures outside the change. Include the board results.
