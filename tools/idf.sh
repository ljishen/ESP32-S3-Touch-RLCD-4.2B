#!/usr/bin/env bash
# idf.py in the project's build environment (see tools/env.sh):
#
#   tools/idf.sh build
#   tools/idf.sh flash
#   tools/idf.sh monitor      (needs a terminal; Ctrl-] exits)
set -euo pipefail
exec "$(dirname "${BASH_SOURCE[0]}")/env.sh" idf.py "$@"
