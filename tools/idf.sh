#!/usr/bin/env bash
# Runs idf.py inside the espressif/idf container, so the host needs only Docker.
#
#   tools/idf.sh build
#   tools/idf.sh -p /dev/ttyACM0 flash
#   tools/idf.sh -p /dev/ttyACM0 monitor      (needs a terminal; Ctrl-] exits)
#
# All arguments go to idf.py unchanged. The repository is mounted at /project.
# The container runs as the calling user, so build outputs are not owned by
# root, and joins the serial port's group, so the user does not have to be in
# dialout. The port is passed through only when it exists, so builds work
# without a board. HOME is a directory under build/ (ccache and the component
# manager cache live there and survive between runs).
#
# Environment:
#   IDF_IMAGE  container image          (default espressif/idf:v5.5.3)
#   ESPPORT    serial port of the board (default /dev/ttyACM0)
#   IDF_EXEC   program to run in place of idf.py, with the IDF Python
#              environment first on PATH but without the IDF start-up banner
#              (used by tools/board.sh)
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

if [ -n "${IDF_EXEC:-}" ]; then
    # shellcheck disable=SC2016,SC2086
    exec docker run "${args[@]}" --entrypoint /bin/bash "$image" \
        -c 'PATH=$(echo /opt/esp/python_env/*/bin):$PATH exec "$@"' -- $IDF_EXEC "$@"
fi
exec docker run "${args[@]}" "$image" idf.py "$@"
