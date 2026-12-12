#!/usr/bin/env bash
# Builds installed apps from C with the WebAssembly SDK in its container
# (wasi-sdk 25, clang 19). With no arguments it builds everything the repository
# holds: each example in sdk/examples/<name>/ into its app.wasm, and each test
# module in tests/fixtures/wasm/src/<name>.c into tests/fixtures/wasm/<name>.wasm.
# The outputs are committed, so a normal build needs neither Docker image.
#
#   tools/build_wasm.sh                        everything
#   tools/build_wasm.sh OUT.wasm SRC.c...      one module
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

# Runs clang in the container on paths relative to the repository root.
compile() {
    local out=$1
    shift
    docker run --rm -u "$(id -u):$(id -g)" -v "$root:/project" -w /project "$image" \
        /opt/wasi-sdk/bin/clang "${flags[@]}" -o "$out" "$@"
    echo "build_wasm: $out ($(wc -c < "$root/$out") bytes)"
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
