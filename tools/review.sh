#!/usr/bin/env bash
# Checks a change before review and writes the reviewer's brief.
#
#   tools/review.sh [-m PURPOSE] [--quick] [--no-build] [--allow-partitions] [-o FILE] [RANGE]
#
# RANGE is what `git diff` takes (HEAD~3..HEAD, main..topic). Without it the
# change is everything not yet committed: staged, unstaged and untracked.
# The script sorts files into docs, instructions, scripts-tests-config and core,
# prints the review level the rules ask for, runs only the checks the change
# needs (in the build container, through tools/env.sh), runs the mechanical
# guards below, and writes brief.md and <check>.log in build/review/ by default.
# Use -o to override the brief path only.
#
#   --quick     skip sanitizers and UI scenarios. Put logs, brief and unit builds in build/review/quick/
#   --no-build  skip the firmware build (the size guard then reads the last build)
#   --allow-partitions  the user agreed to a partitions.csv change (otherwise it fails)
#
# SHELLCHECK_IMAGE is the image that runs shellcheck when it is not installed
# (default: the shellcheck_image line in tools/review.sh).
#
# Exit status: 0 when every check and guard passes, 1 when one fails, 2 on usage.
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"
# Paths as they are: git otherwise quotes and escapes non-ASCII names ("tools/\303\251.sh"),
# and the checks below would not find those files.
git() { command git -c core.quotePath=false "$@"; }
out=build/review
brief=
purpose="(purpose: one paragraph, what the change is for and the symptom it fixes)"
quick=0 build=1 allow_partitions=0 range=""
image_limit_pct=90
# Used when shellcheck is not installed. Pinned, so a new release cannot change the result.
shellcheck_image=${SHELLCHECK_IMAGE:-koalaman/shellcheck:v0.12.0}

while [ $# -gt 0 ]; do
    case $1 in
        -m) purpose=$2; shift 2 ;;
        -o) brief=$2; shift 2 ;;
        --quick) quick=1; shift ;;
        --no-build) build=0; shift ;;
        --allow-partitions) allow_partitions=1; shift ;;
        -h|--help) sed -n '2,21p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        -*) echo "review.sh: unknown option $1" >&2; exit 2 ;;
        *) range=$1; shift ;;
    esac
done
unit_build=()
if [ "$quick" = 1 ]; then
    out=$out/quick
    unit_build=("BUILD=\$(ROOT)/$out/host")
fi
brief=${brief:-$out/brief.md}
mkdir -p "$out" "$(dirname "$brief")"

# --- The change -------------------------------------------------------------
diff_args=(HEAD)
[ -n "$range" ] && diff_args=("$range")
paths=$(git diff --name-only --no-renames "${diff_args[@]}")
untracked=()
extra=
if [ -z "$range" ]; then
    mapfile -t untracked < <(git ls-files --others --exclude-standard)
    extra=$(git diff --cached --name-only --no-renames)
elif [[ $range == *..* ]]; then
    extra=$(git log --right-only --format= --name-only --no-renames --diff-merges=first-parent "$range" --)
fi
# Guards check the final change. Review also covers intermediate patches.
mapfile -t files < <(printf '%s\n' "$paths" "${untracked[@]}" | sed '/^$/d')
mapfile -t review_files < <(printf '%s\n' "${files[@]}" "$extra" | sed '/^$/d' | sort -u)

# Added lines as "path<TAB>line<TAB>text", for the guards. Untracked files count whole.
added=$out/added.txt
{
    git diff -U0 --no-color "${diff_args[@]}" | awk '
        /^\+\+\+ / { path = substr($0, 7); next }
        /^@@/      { split($3, a, ","); line = substr(a[1], 2) + 0; next }
        /^\+/      { print path "\t" line++ "\t" substr($0, 2) }'
    for f in "${untracked[@]}"; do
        [ -f "$f" ] && grep -I -n '' "$f" 2>/dev/null | sed "s|^\([0-9]*\):|$f\t\1\t|"
    done
} > "$added" || true

# --- Classification ---------------------------------------------------------
declare -a docs=() instr=() medium=() core=()
for f in "${review_files[@]}"; do
    case $f in
        CLAUDE.md|*/CLAUDE.md|AGENTS.md|*/AGENTS.md|AGENTS.override.md|*/AGENTS.override.md|\
        REVIEW.md|docs/ARCHITECTURE.md|.claude/*|*/.claude/*|.agents/*|*/.agents/*|.codex/*|*/.codex/*) instr+=("$f") ;;
        main/*|components/*|third_party/*|sdk/rlcd.h|sdkconfig.defaults|partitions.csv|CMakeLists.txt|dependencies.lock) core+=("$f") ;;
        tools/*|sim/*|tests/*|.github/*|.gitignore|*.sh|*.py|*.cpp|*.c|*.h|*.yml|*.json|*Makefile) medium+=("$f") ;;
        *.md|docs/*|assets/*|LICENSE|*.png|*.jpg|*.svg|*.pdf|*.csv|*.log|*.txt) docs+=("$f") ;;
        *) medium+=("$f") ;;
    esac
done
if [ ${#core[@]} -gt 0 ]; then level=high
elif (( ${#medium[@]} + ${#instr[@]} )); then level=medium
else level=none; fi

touched() { # touched REGEX: does any changed file match?
    printf '%s\n' "${files[@]}" | grep -E "$1" > /dev/null
}

# --- Checks -----------------------------------------------------------------
declare -a results=()
failed=0
record() { # record NAME STATUS DETAIL
    results+=("| $1 | $2 | $3 |")
    printf '%-14s %-5s %s\n' "$1" "$2" "$3"
    [ "$2" = FAIL ] && failed=1
    return 0
}
run_check() { # run_check NAME COMMAND...
    local name=$1 log=$out/$1.log start=$SECONDS
    shift
    local ok=PASS count
    "$@" > "$log" 2>&1 || ok=FAIL
    count=$(grep -oE '[0-9]+ tests, [0-9]+ failed' "$log" | tail -n 1 || true)
    record "$name" "$ok" "${count:+$count, }$((SECONDS - start)) s, $log"
    if [ $ok = FAIL ]; then
        tail -n 20 "$log" | sed 's/^/    /'
    fi
}
ncpu=$(nproc)

echo "Files: ${#review_files[@]} (core ${#core[@]}, scripts-tests-config ${#medium[@]}, docs ${#docs[@]}, instructions ${#instr[@]})"
echo "Review level: $level"
echo
# sdk/: the firmware and the unit tests include sdk/rlcd.h, and the unit and
# UI tests load the examples' files.
if touched '^(main|sim|sdk|tests/unit|tests/fixtures|third_party)/|^tools/(env|idf)\.sh$'; then
    run_check unit tools/env.sh make -C sim -j"$ncpu" "${unit_build[@]}" test
    [ $quick = 0 ] && run_check unit-asan tools/env.sh make -C sim -j"$ncpu" test-asan
fi
if [ $quick = 0 ] && touched '^(main|sim|sdk|tests/ui|tests/fixtures|third_party)/|^tools/(simctl|devctl|env|idf)\.(py|sh)$'; then
    run_check ui tools/env.sh bash -c "make -C sim -j$ncpu sim && make -C sim test-ui"
fi
if [ $build = 1 ] && touched '^(main|components|third_party)/|^(sdk/rlcd\.h|sdkconfig\.defaults|partitions\.csv|CMakeLists\.txt|dependencies\.lock)$|^tools/(package_release\.py|env\.sh|idf\.sh)$'; then
    run_check idf-build tools/idf.sh build
    run_check package tools/env.sh python3 tools/package_release.py
fi
# A committed module is what the tests and the store load: one whose source (or
# sdk/rlcd.h, which all include) changed without a rebuild tests the old code.
if touched '^sdk/|^tests/fixtures/wasm/|^tools/build_wasm\.sh$'; then
    if command -v docker > /dev/null; then run_check wasm tools/build_wasm.sh --check
    else record wasm SKIP "docker is not installed"; fi
fi
mapfile -t pys < <(printf '%s\n' "${files[@]}" | grep -E '\.py$' | while read -r f; do [ -f "$f" ] && echo "$f"; done)
if [ ${#pys[@]} -gt 0 ]; then
    run_check py-compile env PYTHONPYCACHEPREFIX="$out/pycache" python3 -m py_compile "${pys[@]}"
fi
mapfile -t shs < <(printf '%s\n' "${files[@]}" | grep -E '\.sh$' | while read -r f; do [ -f "$f" ] && echo "$f"; done)
if [ ${#shs[@]} -gt 0 ]; then
    if command -v shellcheck > /dev/null; then run_check shellcheck shellcheck "${shs[@]}"
    elif command -v docker > /dev/null; then
        run_check shellcheck docker run --rm -v "$root:/mnt:ro" -w /mnt "$shellcheck_image" "${shs[@]}"
    else record shellcheck SKIP "neither shellcheck nor docker installed"; fi
fi

# --- Guards -----------------------------------------------------------------
declare -a notes=()
guard() { # guard NAME STATUS SUMMARY [LINES]: a result, and the lines under Guards in the brief
    record "$1" "$2" "$3"
    notes+=("- $1 ($2): $3")
    if [ -n "${4:-}" ]; then
        local indented="    ${4//$'\n'/$'\n'    }"
        echo "$indented"
        notes+=("$indented")
    fi
}
added_in() { # added_in PATH-REGEX TEXT-REGEX: added lines whose text matches, "path:line: text"
    P=$1 T=$2 awk -F'\t' '$1 ~ ENVIRON["P"] {
        t = substr($0, length($1 $2) + 3); if (t ~ ENVIRON["T"]) print $1 ":" $2 ": " t }' "$added"
}

if touched '^partitions\.csv$'; then
    pstatus=FAIL
    [ $allow_partitions = 1 ] && pstatus=WARN
    guard partitions $pstatus "partitions.csv changed. OTA never rewrites the table on devices in the field: no reorder, no resize, keep every label. Needs the user's yes (--allow-partitions)."
    printf '\n    !!! partitions.csv CHANGED: field devices keep their old table. !!!\n\n'
fi

ver=$(sed -n 's/^set(PROJECT_VER "\(.*\)")/\1/p' CMakeLists.txt)
if touched '^CMakeLists\.txt$' && git diff -U0 "${diff_args[@]}" -- CMakeLists.txt | grep '^[-+]set(PROJECT_VER' > /dev/null; then
    if ! [[ $ver =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]]; then guard version FAIL "PROJECT_VER $ver is not vX.Y.Z"
    elif git rev-parse -q --verify "refs/tags/$ver" > /dev/null; then guard version FAIL "tag $ver already exists"
    else guard version WARN "PROJECT_VER is now $ver: a release commit (tag $ver after it is pushed)"; fi
fi

bin=build/ESP32-S3-Touch-RLCD-4.2B.bin
slot=$(awk -F, '$1 ~ /^ota_0/ { gsub(/ /, "", $5); print $5 }' partitions.csv)
if [ -f "$bin" ] && [ -n "$slot" ]; then
    size=$(stat -c %s "$bin") limit=$((slot))
    pct=$((size * 100 / limit))
    detail="$size of $limit bytes ($pct%), build of $(date -r "$bin" '+%F %T')"
    if [ "$pct" -gt "$image_limit_pct" ]; then guard image-size FAIL "$detail, above $image_limit_pct%"
    else record image-size PASS "$detail"; fi
fi

hits=$(added_in '^(main|sim|tests|components|third_party)/' 'TODO-PROBE|PROBE:|DO NOT COMMIT')
[ -n "$hits" ] && guard probe-markers FAIL "probe or debug markers in added lines" "$hits"
hits=$(added_in '^(main|sim)/.*\.(cpp|h)$' '(^|[^a-z_])(printf|puts|fprintf)[(]|std::(cout|cerr)|ESP_LOG[IDV][(]')
[ -n "$hits" ] && guard debug-output WARN "console printing added (probe traffic logs are removed before commit; keep only what a user needs)" "$hits"
hits=$(added_in '^main/.*\.cpp$' 'registerCommand[(]')
if [ -n "$hits" ] && ! touched '^docs/ARCHITECTURE\.md$'; then
    guard console-cmd FAIL "new console command not in docs/ARCHITECTURE.md (probe command? remove it; real one? document it)" "$hits"
fi

hits=$(grep -rnE '#include *[<"](esp_[a-z0-9_]*\.h|freertos/|driver/|nvs[a-z_]*\.h|soc/|sdkconfig\.h|lwip/|mbedtls/)' main \
    --include='*.cpp' --include='*.h' | grep -v '^main/platform/esp32/' || true)
[ -n "$hits" ] && guard idf-headers FAIL "ESP-IDF headers outside main/platform/esp32" "$hits"
hits=$(grep -rnE '#include *"(ui|apps)/|#include *"sys/' main/svc | grep -v '"sys/runtime\.h"' || true)
[ -n "$hits" ] && guard svc-layers FAIL "main/svc includes ui, apps or sys other than sys/runtime.h (docs/ARCHITECTURE.md, Dependency direction)" "$hits"

offered=$(sed -n '/^\/\/ Every key in svc\/settings.h/,/^void addDeviceTools/p' main/svc/mcp.cpp)
hits=$(sed -n 's/^inline constexpr const char\* \(k[A-Za-z0-9]*\) = .*/\1/p' main/svc/settings.h |
    while read -r name; do grep -q "key::$name\b" <<< "$offered" || echo "main/svc/settings.h: key::$name"; done)
[ -n "$hits" ] && guard assistant-settings FAIL "settings keys missing from the list above addDeviceTools in main/svc/mcp.cpp (what changes each, or why the assistant does not)" "$hits"

# shellcheck disable=SC2016 # the $ is literal: it matches ${IDF_IMAGE:-...} in tools/env.sh
envimg=$(sed -n 's/^image=\${IDF_IMAGE:-\(.*\)}$/\1/p' tools/env.sh)
if ! grep -q "container: $envimg\$" .github/workflows/ci.yml; then
    guard idf-image FAIL "tools/env.sh uses $envimg, .github/workflows/ci.yml another image"
fi

board="not needed"
touched '^(main|components|third_party)/|^(sdk/rlcd\.h|sdkconfig\.defaults|partitions\.csv|dependencies\.lock)$' &&
    board="needed: step 4 of .claude/skills/commit/SKILL.md"
echo
echo "Board verification: $board"

# --- Brief ------------------------------------------------------------------
list() { if [ $# -gt 0 ]; then printf -- '- %s\n' "$@"; else echo "- (none)"; fi; }
{
    echo "# Review brief"
    echo
    echo "## Purpose"
    echo "$purpose"
    echo
    echo "## Change"
    if [ -n "$range" ]; then echo "Range \`$range\`: read it with \`git diff $range\`."
    else echo "Uncommitted: read it with \`git diff HEAD\` and the untracked files below. Check staged and unstaged patches separately too."; fi
    echo
    echo '```'
    git diff --stat "${diff_args[@]}"
    for f in "${untracked[@]}"; do echo " $f (untracked)"; done
    echo '```'
    echo
    echo "## Level: $level"
    echo "Core (high):"; list "${core[@]}"
    echo "Scripts, tests, config (medium):"; list "${medium[@]}"
    echo "Instructions (medium, check that every reference still holds):"; list "${instr[@]}"
    echo "Docs (no review):"; list "${docs[@]}"
    echo
    echo "## Checks"
    echo "| Check | Result | Detail |"
    echo "|---|---|---|"
    printf '%s\n' "${results[@]}"
    [ ${#results[@]} -eq 0 ] && echo "| (none needed) | | |"
    [ $quick = 1 ] && echo "Run with --quick: sanitizers and UI scenarios skipped."
    [ $build = 0 ] && echo "Run with --no-build: firmware not built."
    echo "Board verification: $board"
    echo
    echo "## Guards"
    if [ ${#notes[@]} -gt 0 ]; then printf '%s\n' "${notes[@]}"; else echo "- all passed"; fi
    echo
    echo "## Project rules"
    if [ -f REVIEW.md ]; then echo "Read $root/REVIEW.md."; else echo "REVIEW.md does not exist yet."; fi
    echo
    echo "## Deferred items for the touched files"
    deferred=docs/review-deferred.md
    if [ -f "$deferred" ] && [ ${#files[@]} -gt 0 ]; then
        grep -E '^- ' "$deferred" | grep -F -f <(printf '%s\n' "${files[@]}") || echo "- (none)"
    else
        echo "- (none)"
    fi
} > "$brief"
echo "Brief: $brief"
exit $failed
