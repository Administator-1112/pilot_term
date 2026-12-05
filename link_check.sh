#!/usr/bin/env bash
# link_check.sh — host-side link + symbol audit for pilot_term.
#
# Builds a host .so from the same sources to prove that
#   - every symbol resolves (no typos in the hand-declared MenuUI prototypes),
#   - pilot_module_init is exported,
#   - nothing else leaks (the module must not depend on its neighbours).
#
# This is NOT the shipping artifact: build.sh produces the AArch64 DSO.
set -eu

SRC="${1:-/tmp/ptree/modules/pilot_term}"
PATCH="${2:-/tmp/ptree/patch}"
OUT="${3:-/tmp/ptree/pilot_term_host.so}"

gcc -std=c11 -O1 -fPIC -shared -Wall -Wextra -Werror \
    -I"$SRC" -I"$PATCH" \
    "$SRC/pilot_term.c" "$SRC/term_core.c" "$SRC/term_files.c" \
    "$SRC/term_builtin.c" "$SRC/term_exec.c" "$SRC/term_ui.c" \
    "$SRC/term_worker.c" \
    -o "$OUT" -lpthread -ldl

echo "built: $OUT"
echo
echo "--- undefined symbols (should be libc/libpthread/libdl only) ---"
nm -D --undefined-only "$OUT" | awk '{print $2}' | sort -u
echo
echo "--- exported defined symbols ---"
nm -D --defined-only "$OUT" | awk '{print $3}' | sort
echo
if nm -D --defined-only "$OUT" | awk '{print $3}' | grep -qx pilot_module_init; then
    echo "OK: pilot_module_init exported"
else
    echo "FAIL: pilot_module_init missing" >&2
    exit 1
fi
