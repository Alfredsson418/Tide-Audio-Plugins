#!/usr/bin/env bash
# shared/tide_style is a verbatim copy of Tide Press's module: the suite has one style, not a fork per plug-in.
#   scripts/sync-style.sh           # copy Tide Press's tide_style over ours
#   scripts/sync-style.sh --check   # only report whether the two differ
#   TIDE_PRESS_DIR=/path/to/Tide-Press scripts/sync-style.sh
set -euo pipefail

cd "$(dirname "$0")/.."
PRESS="${TIDE_PRESS_DIR:-../Tide-Press}"
SRC="$PRESS/shared/tide_style"

[[ -d "$SRC" ]] || { echo "Not found: $SRC (set TIDE_PRESS_DIR)"; exit 1; }

if [[ "${1:-}" == "--check" ]]; then
    if diff -r "$SRC" shared/tide_style; then
        echo "tide_style matches Tide Press"
    else
        echo "tide_style differs from Tide Press: run scripts/sync-style.sh"
        exit 1
    fi
    exit 0
fi

rm -rf shared/tide_style
mkdir -p shared
cp -R "$SRC" shared/tide_style
echo "Copied $SRC"
