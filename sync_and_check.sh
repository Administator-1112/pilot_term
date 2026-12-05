#!/usr/bin/env bash
# sync_and_check.sh — copy pilot_term sources into a WSL-side mirror tree and
# run the host syntax check there.
#
# The DSH workspace lives on /mnt/c, where line endings and permissions are
# unreliable for a build, so we mirror into /tmp first. This does NOT touch the
# camera and does NOT need the AArch64 sysroot.
set -eu

WIN_ROOT="${1:-/mnt/c/Users/Administrator/Documents/deepseek-harness/default-workspace/research/Pilot}"
TREE="${2:-/tmp/ptree}"

rm -rf "$TREE"
mkdir -p "$TREE/modules/pilot_term" "$TREE/patch" "$TREE/sdk"

cp "$WIN_ROOT"/modules/pilot_term/*.c "$TREE/modules/pilot_term/"
cp "$WIN_ROOT"/modules/pilot_term/*.h "$TREE/modules/pilot_term/"
cp "$WIN_ROOT"/modules/pilot_term/syntax_check.sh "$TREE/modules/pilot_term/"
cp "$WIN_ROOT"/patch/pilot.h "$TREE/patch/"
cp "$WIN_ROOT"/sdk/pilot_mod_util.h "$TREE/sdk/"

find "$TREE" -name '*.sh' -exec sed -i 's/\r$//' {} +
find "$TREE" -name '*.[ch]' -exec sed -i 's/\r$//' {} +
chmod +x "$TREE/modules/pilot_term/syntax_check.sh"

exec "$TREE/modules/pilot_term/syntax_check.sh"
