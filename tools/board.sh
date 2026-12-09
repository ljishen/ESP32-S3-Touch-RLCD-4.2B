#!/usr/bin/env bash
# tools/board.py in the project's build environment (see tools/env.sh), which
# has pyserial and the board's serial port. Paths are relative to the
# repository root:
#
#   tools/board.sh shot build/shot.png
#   tools/board.sh send "ping"
#   tools/board.sh log 10
set -euo pipefail
exec "$(dirname "${BASH_SOURCE[0]}")/env.sh" python tools/board.py "$@"
