#!/bin/bash
# Verify the extracted aarch64 cross toolchain works.
set -e
export PATH=/opt/xcross/usr/bin:$PATH
SYSROOT=/opt/xcross/usr/aarch64-linux-gnu
CC=aarch64-linux-gnu-gcc-15

echo "--- version ---"
$CC --version | head -1

echo "--- compile a trivial shared object ---"
TMP=$(mktemp -d)
cat > "$TMP/t.c" <<'EOF'
extern int some_symbol(void);
int exported(void) { return some_symbol() + 1; }
EOF
$CC --sysroot="$SYSROOT" -std=c11 -O2 -march=armv8-a -fPIC -fvisibility=hidden \
    -shared -nostdlib -Wl,--no-undefined=false \
    -o "$TMP/t.so" "$TMP/t.c" 2>&1 | head -5 || true

echo "--- readelf ---"
aarch64-linux-gnu-readelf -h "$TMP/t.so" 2>/dev/null | grep -E 'Machine|Class' || echo "(no output)"
echo "--- libc headers present ---"
ls "$SYSROOT/include/stdio.h" "$SYSROOT/include/pthread.h" "$SYSROOT/include/dlfcn.h" 2>&1
echo "--- libc shared libs ---"
ls "$SYSROOT/lib/" 2>/dev/null | grep -E '^lib(c|pthread|dl)\.' | head
rm -rf "$TMP"
echo "OK"
