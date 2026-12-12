#!/usr/bin/env bash
# Copies the part of WebAssembly Micro Runtime (WAMR) that this project builds
# into third_party/wamr: the fast interpreter, the common runtime, the EMS
# allocator, the shared utilities, and the platform layers in use (Linux for
# the simulator, ESP-IDF for the firmware). Only .c and .h files are kept;
# the tree keeps WAMR's own layout so its includes resolve.
# Run it again after changing the tag below, and review the diff.
#
#   tools/vendor_wamr.sh
set -euo pipefail

tag=WAMR-2.4.6
commit=0fa421193212b3fb45c7f59ec53662cc2851fcc7

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
dest=$root/third_party/wamr
work=$(mktemp -d)
trap 'rm -rf "${work:?}"' EXIT

git -c advice.detachedHead=false clone -q --depth 1 --branch "$tag" \
    https://github.com/bytecodealliance/wasm-micro-runtime "$work/src"
got=$(git -C "$work/src" rev-parse HEAD)
if [ "$got" != "$commit" ]; then
    echo "vendor_wamr: $tag is $got, expected $commit" >&2
    exit 1
fi

# Directories whose .c and .h files are all taken (not their subdirectories).
dirs=(
    core
    core/iwasm/include
    core/iwasm/common
    core/iwasm/interpreter
    core/shared/platform/include
    core/shared/platform/linux
    core/shared/platform/common/posix
    core/shared/platform/esp-idf
    core/shared/mem-alloc
    core/shared/mem-alloc/ems
    core/shared/utils
)
# Single files from directories that are otherwise left out: the native-call
# bridge of each architecture built here (the portable C one passes x86-64
# arguments wrongly), and the AOT headers, which the common runtime includes
# even when AOT is off.
files=(
    core/iwasm/common/arch/invokeNative_em64.s
    core/iwasm/common/arch/invokeNative_aarch64.s
    core/iwasm/common/arch/invokeNative_xtensa.s
    core/iwasm/aot/aot_runtime.h
    core/iwasm/compilation/aot.h
)
# Files in the directories above that no build here uses.
skip=(
    core/iwasm/common/wasm_application.c
    core/iwasm/interpreter/wasm_interp_classic.c
    core/iwasm/interpreter/wasm_mini_loader.c
    core/shared/platform/common/posix/posix_clock.c
    core/shared/platform/common/posix/posix_file.c
    core/shared/platform/common/posix/posix_socket.c
    core/shared/utils/bh_queue.c
    core/shared/platform/esp-idf/espidf_clock.c
    core/shared/platform/esp-idf/espidf_file.c
    core/shared/platform/esp-idf/espidf_socket.c
    core/shared/platform/esp-idf/espidf_thread.c
)

rm -rf "${dest:?}"
mkdir -p "$dest"
for dir in "${dirs[@]}"; do
    mkdir -p "$dest/$dir"
    find "$work/src/$dir" -maxdepth 1 -type f \( -name '*.c' -o -name '*.h' \) -exec cp {} "$dest/$dir/" \;
done
for file in "${files[@]}"; do
    mkdir -p "$dest/$(dirname "$file")"
    cp "$work/src/$file" "$dest/$file"
done
for file in "${skip[@]}"; do
    rm -f "$dest/$file"
done
cp "$work/src/LICENSE" "$dest/LICENSE"
printf '%s\n' "$tag $commit" "Copied by tools/vendor_wamr.sh; do not edit." > "$dest/VERSION"
echo "vendor_wamr: $tag into ${dest#"$root"/} ($(du -sh "$dest" | cut -f1))"
