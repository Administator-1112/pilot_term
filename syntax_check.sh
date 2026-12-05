#!/usr/bin/env bash
# syntax_check.sh — host-side syntax/type checking for pilot_term sources.
#
# The real build cross-compiles for AArch64 with the camera sysroot (build.sh).
# This script does NOT link and does NOT need the sysroot: it compiles the same
# translation units for the host so typos, missing includes, unused variables
# and format-string mismatches surface before you touch the camera.
#
# Usage: ./syntax_check.sh [path-to-pilot.h-dir]
set -u

SRC_DIR="$(cd "$(dirname "$0")" && pwd)"
PATCH_DIR="${1:-$SRC_DIR/../../patch}"

echo "src   = $SRC_DIR"
echo "patch = $PATCH_DIR"
echo

rc=0
for f in pilot_term.c term_core.c term_files.c term_builtin.c term_exec.c \
         term_ui.c term_worker.c; do
    printf -- '--- %s\n' "$f"
    if ! gcc -std=c11 -O1 -Wall -Wextra -Werror -fsyntax-only \
             -I"$SRC_DIR" -I"$PATCH_DIR" "$SRC_DIR/$f" 2>&1; then
        rc=1
    fi
done

if [ "$rc" -eq 0 ]; then
    echo
    echo "all translation units pass -Wall -Wextra -Werror"
fi
exit "$rc"
