#!/usr/bin/env bash
# Claude Code hook. Read event JSON on stdin, save a worktree fingerprint
# under build/ and run quick checks on changed uncommitted work once per turn.
# Writes under build/review/quick/. Exit 2 requests a correction.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
case ${1-} in
    -h|--help) sed -n '2,4p' "$0"; exit 0 ;;
    "") ;;
    *) echo "stop-check.sh: unexpected argument '$1'" >&2; exit 1 ;;
esac
cd "$root"
[ ! -t 0 ] || { echo "stop-check.sh: expected hook JSON on stdin" >&2; exit 1; }
input=$(cat)
session=$(jq -er '.session_id | strings' <<< "$input")
[[ $session =~ ^[A-Za-z0-9_-]+$ ]] || { echo "stop-check.sh: invalid session ID" >&2; exit 1; }
state=build/stop-check/$session

fingerprint() {
    {
        git diff HEAD --binary
        git ls-files -z --others --exclude-standard | tar -cf - --no-recursion --null -T -
    } | sha256sum
}

case $(jq -er '.hook_event_name' <<< "$input") in
    UserPromptSubmit)
        mkdir -p "${state%/*}"
        fingerprint > "$state" || exit 1
        exit 0 ;;
    Stop) ;;
    *) echo "stop-check.sh: unexpected event" >&2; exit 1 ;;
esac
[ -f "$state" ] || exit 0
[ "$(jq -r '.stop_hook_active' <<< "$input")" != true ] || exit 0
current=$(fingerprint)
[ "$current" != "$(cat "$state")" ] || exit 0

changes=$(git status --porcelain --untracked-files=normal)
[ -n "$changes" ] || exit 0
if out=$(tools/review.sh --quick --no-build 2>&1); then exit 0; fi
{
    echo "Quick checks failed. Fix only failures caused by your change and rerun tools/review.sh --quick --no-build."
    echo "Report missing tools and unrelated failures. Ask before changing partitions or releasing."
    tail -n 80 <<< "$out"
} >&2
exit 2
