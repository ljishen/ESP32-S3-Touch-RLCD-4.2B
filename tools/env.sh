#!/usr/bin/env bash
# Runs a command in the project's one build environment, the espressif/idf
# container: Ubuntu 24.04, g++ 13, Python 3.12 with pyserial, and ESP-IDF.
# CI runs in the same image, so a result here is a result there.
#
#   tools/env.sh make -C sim test test-asan
#   tools/env.sh make -C sim test-ui
#   tools/env.sh python tests/board/test_board.py
#
# The repository is mounted at /project and the command runs there, with the
# IDF Python environment first on PATH. The container runs as the calling
# user, so build outputs are not owned by root, and joins the serial port's
# group, so the user does not have to be in dialout. The port is passed
# through only when it exists, so builds work without a board. HOME is a
# directory under build/ (ccache and the component manager cache live there).
#
# Environment:
#   IDF_IMAGE  container image          (default espressif/idf:v5.5.3; also in .github/workflows/ci.yml)
#   ESPPORT    serial port of the board (default /dev/ttyACM0)
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
image=${IDF_IMAGE:-espressif/idf:v5.5.3}
port=${ESPPORT:-/dev/ttyACM0}

mkdir -p "$root/build/.home"
args=(--rm -u "$(id -u):$(id -g)" -v "$root:/project" -w /project -e HOME=/project/build/.home)
if [ -e "$port" ]; then
    args+=(--device "$port" --group-add "$(stat -c %g "$port")" -e "ESPPORT=$port")
fi
[ -t 0 ] && args+=(-i)
[ -t 1 ] && args+=(-t)

if [ "${1:-}" = idf.py ]; then
    # The image's entry point sets up the IDF toolchain.
    exec docker run "${args[@]}" "$image" "$@"
fi
# shellcheck disable=SC2016
exec docker run "${args[@]}" --entrypoint /bin/bash "$image" \
    -c 'PATH=$(echo /opt/esp/python_env/*/bin):$PATH exec "$@"' -- "$@"
