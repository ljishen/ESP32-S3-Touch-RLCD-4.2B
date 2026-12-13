#!/usr/bin/env bash
# Copies micro-ecc (ECDSA on P-256, for the store's catalog signature) into
# third_party/micro-ecc: uECC.c and the headers and .inc files it includes on
# Xtensa and x86-64 (not the ARM and AVR assembly), and its license. The tag
# is the one ESP-IDF's bootloader uses for secure boot.
# Run it again after changing the tag below, and review the diff.
#
#   tools/vendor_uecc.sh
set -euo pipefail

tag=v1.1
commit=24c60e243580c7868f4334a1ba3123481fe1aa48

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
dest=$root/third_party/micro-ecc
work=$(mktemp -d)
trap 'rm -rf "${work:?}"' EXIT

git -c advice.detachedHead=false clone -q --depth 1 --branch "$tag" https://github.com/kmackay/micro-ecc "$work/src"
got=$(git -C "$work/src" rev-parse HEAD)
if [ "$got" != "$commit" ]; then
    echo "vendor_uecc: $tag is $got, expected $commit" >&2
    exit 1
fi
rm -rf "$dest"
mkdir -p "$dest"
for f in uECC.c uECC.h uECC_vli.h types.h curve-specific.inc platform-specific.inc LICENSE.txt; do
    cp "$work/src/$f" "$dest/"
done
echo "vendor_uecc: $tag ($commit) in third_party/micro-ecc"
