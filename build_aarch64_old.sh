#!/bin/bash
# Build an old-libc sysroot (glibc 2.31, Ubuntu focal) and cross-compile
# pilot_term.so against it. The camera's libc has no GLIBC_2.34 version tags,
# so the default resolute sysroot (glibc 2.43) produces a DSO that dlopen()
# rejects outright.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
. "$HERE/xcross_env.sh"

SRC=/mnt/c/Users/Administrator/Documents/deepseek-harness/default-workspace/research/Pilot
WORK=/tmp/ptbuild
OLDROOT=/opt/xcross-old
SYSROOT=$OLDROOT/usr/aarch64-linux-gnu

# --- 1. unpack the focal cross-libc into its own prefix ---------------------
if [ ! -d "$SYSROOT" ]; then
    rm -rf "$OLDROOT"
    mkdir -p "$OLDROOT"
    for d in /mnt/c/xcross/old/libc6-*-cross_*.deb; do
        echo "unpack $(basename "$d")"
        dpkg-deb -x "$d" "$OLDROOT"
    done
fi
echo "sysroot: $SYSROOT"
ls "$SYSROOT/lib" | grep -E '^lib(c|pthread|dl)\.' | head

# --- 2. stage sources ------------------------------------------------------
rm -rf "$WORK"
mkdir -p "$WORK/modules/pilot_term" "$WORK/patch" "$WORK/sdk"
cp "$SRC"/modules/pilot_term/*.[ch] "$WORK/modules/pilot_term/"
cp "$SRC"/patch/pilot.h "$WORK/patch/"
cp "$SRC"/sdk/pilot_mod_util.h "$WORK/sdk/"
sed -i 's/\r$//' "$WORK"/modules/pilot_term/*.[ch] "$WORK"/patch/pilot.h "$WORK"/sdk/*.h

cd "$WORK/modules/pilot_term"

# -fno-stack-protector already removes __stack_chk_fail; no FORTIFY either.
# _FILE_OFFSET_BITS=64: on glibc 2.31 lstat() is an alias for lstat64(), which
# only exists when large-file support is on. It is also what we want anyway -
# the camera's filesystems report 64-bit sizes.
COMMON=(--sysroot="$SYSROOT" -std=c11 -O2 -march=armv8-a -mno-outline-atomics
        -D_FILE_OFFSET_BITS=64
        -fno-stack-protector -U_FORTIFY_SOURCE -fPIC -fvisibility=hidden
        -Wall -Wextra -Werror -I. -I../../patch)
LINK=(--sysroot="$SYSROOT" -shared -nostdlib -Wl,--no-undefined -Wl,--no-as-needed
      -Wl,--build-id=none -L"$SYSROOT/lib")
LIBS=(-l:libpthread.so.0 -l:libdl.so.2 -l:libc.so.6 -lgcc)
SRCS=(pilot_term.c term_core.c term_files.c term_builtin.c term_exec.c term_ui.c term_worker.c)

$AARCH64_CC "${COMMON[@]}" "${LINK[@]}" "${SRCS[@]}" -o pilot_term.so "${LIBS[@]}"

echo "--- header ---"
aarch64-linux-gnu-readelf -h pilot_term.so | grep -E 'Class|Machine|Type'

echo "--- TEXTREL ---"
if aarch64-linux-gnu-readelf -d pilot_term.so | grep -qi textrel; then
    echo "ERROR: TEXTREL present"; exit 1
fi

echo "--- NEEDED ---"
aarch64-linux-gnu-readelf -d pilot_term.so | grep NEEDED || true

echo "--- exported GLOBAL DEFINED (want: pilot_module_init only) ---"
aarch64-linux-gnu-readelf --dyn-syms pilot_term.so \
    | awk '$5=="GLOBAL" && $7!="UND" {print $8}' | sort -u

echo "--- required GLIBC versions (must all be <= 2.31) ---"
aarch64-linux-gnu-readelf --dyn-syms pilot_term.so \
    | grep -o 'GLIBC_[0-9.]*' | sort -u -V

echo "--- libgcc / misc undefined ---"
aarch64-linux-gnu-readelf --dyn-syms pilot_term.so | awk '$7=="UND" {print $8}' | grep -v '@' | sort -u || true

ls -l pilot_term.so

# Publish the artifact next to the sources so the deploy step can pick it up.
cp pilot_term.so "$SRC/modules/pilot_term/pilot_term.so"
echo "installed: $SRC/modules/pilot_term/pilot_term.so"
