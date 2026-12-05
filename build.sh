#!/usr/bin/env bash
# build.sh — cross-compile pilot_term.so for ILCE-6700 (firmware 2.00).
#
# Mirrors modules/video_modes/build.sh so the resulting DSO has the same shape
# the Pilot loader expects: AArch64, PIC, no TEXTREL, no NEEDED surprises, and
# exactly one exported symbol (pilot_module_init).
#
# Requires the same toolchain the other modules use:
#   AARCH64_CC   cross compiler        (default aarch64-linux-gnu-gcc-11)
#   PILOT_A6700_SYSROOT  camera rootfs (see modules/video_modes/build.sh)
set -euo pipefail

cd "$(dirname "$0")"

CC="${AARCH64_CC:-aarch64-linux-gnu-gcc-11}"
SYSROOT="${PILOT_A6700_SYSROOT:-/home/cameraemu/.cache/a6700-kernel-20230712/a6700-original-boot/pilot-merged-root-test}"
OUT="${1:-pilot_term.so}"

if [ ! -d "$SYSROOT" ]; then
    echo "error: sysroot not found: $SYSROOT" >&2
    echo "set PILOT_A6700_SYSROOT to the camera rootfs used by the other modules" >&2
    exit 1
fi

COMMON=(
    --sysroot="$SYSROOT"
    -std=c11
    -O2
    -march=armv8-a
    -mno-outline-atomics
    -fno-stack-protector
    -fPIC
    -fvisibility=hidden
    -Wall -Wextra -Werror
    -I. -I../../patch
)

LINK=(
    --sysroot="$SYSROOT"
    -shared
    -nostdlib
    -Wl,--no-undefined
    -Wl,--no-as-needed
    -Wl,--build-id=none
    -L"$SYSROOT/lib"
)

LIBS=(-l:libpthread.so.0 -l:libdl.so.2 -l:libc.so.6 -lgcc)

SRCS=(
    pilot_term.c
    term_core.c
    term_files.c
    term_builtin.c
    term_exec.c
    term_ui.c
    term_worker.c
)

echo "cc  = $CC"
echo "sysroot = $SYSROOT"
echo "out = $OUT"

"$CC" "${COMMON[@]}" "${LINK[@]}" "${SRCS[@]}" -o "$OUT" "${LIBS[@]}"

# --- post-link validation (same checks as the upstream modules) -------------
if command -v readelf >/dev/null 2>&1; then
    readelf -h "$OUT" | grep -q 'Machine:.*AArch64' || {
        echo "error: not an AArch64 object" >&2
        exit 1
    }
    if readelf -d "$OUT" | grep -q 'TEXTREL'; then
        echo "error: TEXTREL present; rebuild with -fPIC" >&2
        exit 1
    fi
    if ! readelf -sW "$OUT" | grep -q ' pilot_module_init$'; then
        echo "error: pilot_module_init not exported" >&2
        exit 1
    fi
    echo "--- dynamic deps ---"
    readelf -d "$OUT" | grep NEEDED || true
    echo "--- exported ---"
    readelf -sW "$OUT" | awk '$7 == "GLOBAL" && $8 != "UND" {print $8}' || true
fi

ls -l "$OUT"
echo "ok"
