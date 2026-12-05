#!/bin/bash
# Cross-compile pilot_term.so with the locally extracted aarch64 toolchain.
set -euo pipefail
. /tmp/xcross_env.sh

SRC=/mnt/c/Users/Administrator/Documents/deepseek-harness/default-workspace/research/Pilot
WORK=/tmp/ptbuild
OUT=/mnt/c/Users/Administrator/Documents/deepseek-harness/default-workspace/research/Pilot/modules/pilot_term/pilot_term.so

rm -rf "$WORK"
mkdir -p "$WORK/modules/pilot_term" "$WORK/patch" "$WORK/sdk"
cp "$SRC"/modules/pilot_term/*.[ch] "$WORK/modules/pilot_term/"
cp "$SRC"/modules/pilot_term/build.sh "$WORK/modules/pilot_term/" 2>/dev/null || true
cp "$SRC"/patch/pilot.h "$WORK/patch/"
cp "$SRC"/sdk/pilot_mod_util.h "$WORK/sdk/"
sed -i 's/\r$//' "$WORK"/modules/pilot_term/*.[ch] "$WORK"/patch/pilot.h "$WORK"/sdk/*.h

cd "$WORK/modules/pilot_term"

SYSROOT=$AARCH64_SYSROOT
COMMON=(--sysroot="$SYSROOT" -std=c11 -O2 -march=armv8-a -mno-outline-atomics
        -fno-stack-protector -fPIC -fvisibility=hidden -Wall -Wextra -Werror
        -I. -I../../patch)
LINK=(--sysroot="$SYSROOT" -shared -nostdlib -Wl,--no-undefined -Wl,--no-as-needed
      -Wl,--build-id=none -L"$SYSROOT/lib")
LIBS=(-l:libpthread.so.0 -l:libdl.so.2 -l:libc.so.6 -lgcc)
SRCS=(pilot_term.c term_core.c term_files.c term_builtin.c term_exec.c term_ui.c term_worker.c)

$AARCH64_CC "${COMMON[@]}" "${LINK[@]}" "${SRCS[@]}" -o pilot_term.so "${LIBS[@]}"

echo "--- header ---"
aarch64-linux-gnu-readelf -h pilot_term.so | grep -E 'Class|Machine|Type'
echo "--- TEXTREL ---"
aarch64-linux-gnu-readelf -d pilot_term.so | grep -i textrel && echo "ERROR: TEXTREL" && exit 1 || true
echo "--- NEEDED ---"
aarch64-linux-gnu-readelf -d pilot_term.so | grep NEEDED || true
echo "--- exported (should be pilot_module_init only) ---"
aarch64-linux-gnu-readelf -sW pilot_term.so | awk '$7=="GLOBAL" && $8!="UND" {print $8}'
echo "--- size ---"
ls -l pilot_term.so

cp pilot_term.so "$OUT"
echo "installed: $OUT"
