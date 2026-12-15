#!/usr/bin/env bash
set -euo pipefail
here="$(cd -- "$(dirname -- "$0")" && pwd)"
if ! python3 -I -B -c 'import sys; sys.exit(sys.version_info < (3, 11))'; then
    printf 'Python 3.11 or later is required.\n' >&2
    exit 1
fi
exec python3 -I -B "$here/retro_install.py" linux "$@"
