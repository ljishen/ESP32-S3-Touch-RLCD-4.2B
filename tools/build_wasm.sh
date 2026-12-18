#!/usr/bin/env bash
# Builds installed apps from C with the WebAssembly SDK in its container
# (wasi-sdk 25, clang 19). With no arguments it builds everything the repository
# holds: each example in sdk/examples/<name>/ into its app.wasm, and each test
# module in tests/fixtures/wasm/src/<name>.c into tests/fixtures/wasm/<name>.wasm.
# The outputs are committed, so a normal build needs neither Docker image.
#
#   tools/build_wasm.sh                        everything
#   tools/build_wasm.sh OUT.wasm SRC.c...      one module
#   tools/build_wasm.sh --check                builds everything under build/wasm-check and
#                                              fails when a committed module differs from
#                                              its build: one edited without a rebuild
#
# The flags match main/wasm/runtime.h: no libc and no WASI (only sdk/rlcd.h),
# WebAssembly 1.0 plus the features the runtime is built with (sign extension,
# mutable globals; not bulk memory), an 8 KiB stack, one 64 KiB page to start and
# no more than the runtime's limit of 4 (kMaxMemoryPages).
#
# Environment:
#   WASI_SDK_IMAGE  container image (default: wasi-sdk-25, pinned by digest)
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
image=${WASI_SDK_IMAGE:-ghcr.io/webassembly/wasi-sdk@sha256:fdebde86990902087ecc470bf993ffec4d646e8fbd2e68c290a44120437622d0}

# The commas in -Wl,... are clang's, not array separators.
# shellcheck disable=SC2054
flags=(
    --target=wasm32 -O2 -std=c11 -Wall -Wextra -Werror
    -mcpu=mvp -msign-ext -mmutable-globals
    -nostdlib -I/project/sdk
    -Wl,--no-entry -Wl,-z,stack-size=8192
    -Wl,--initial-memory=65536 -Wl,--max-memory=262144
)

check=0
if [ "${1:-}" = --check ]; then
    check=1
    shift
    [ $# -eq 0 ] || { echo "build_wasm: --check takes no module" >&2; exit 2; }
fi
stale=0

# Runs clang in the container on paths relative to the repository root.
compile() {
    local out=$1 built=$1
    shift
    if [ $check = 1 ]; then
        built=build/wasm-check/$out
        mkdir -p "$root/$(dirname "$built")"
    fi
    docker run --rm -u "$(id -u):$(id -g)" -v "$root:/project" -w /project "$image" \
        /opt/wasi-sdk/bin/clang "${flags[@]}" -o "$built" "$@"
    if [ $check = 0 ]; then
        echo "build_wasm: $out ($(wc -c < "$root/$out") bytes)"
    elif ! cmp -s "$root/$built" "$root/$out"; then
        echo "build_wasm: $out is not what its sources build ($*): run tools/build_wasm.sh"
        stale=1
    fi
}

relative() {
    realpath --relative-to="$root" "$1"
}

if [ $# -gt 0 ]; then
    out=$(relative "$1")
    shift
    sources=()
    for source in "$@"; do sources+=("$(relative "$source")"); done
    compile "$out" "${sources[@]}"
    exit 0
fi

for example in "$root"/sdk/examples/*/; do
    dir=$(relative "$example")
    compile "$dir/app.wasm" "$dir"/*.c
done
for source in "$root"/tests/fixtures/wasm/src/*.c; do
    name=$(basename "$source" .c)
    compile "tests/fixtures/wasm/$name.wasm" "$(relative "$source")"
done
if [ $check = 1 ] && [ $stale = 0 ]; then echo "build_wasm: every committed module matches its sources"; fi
exit $stale
