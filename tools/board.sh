#!/usr/bin/env bash
# Runs tools/board.py inside the IDF container, which has pyserial and access
# to the board's serial port (see tools/idf.sh). Paths are relative to the
# repository root:
#
#   tools/board.sh shot build/shot.png
#   tools/board.sh send "ping"
#   tools/board.sh log 10
set -euo pipefail
IDF_EXEC="python tools/board.py" exec "$(dirname "${BASH_SOURCE[0]}")/idf.sh" "$@"
