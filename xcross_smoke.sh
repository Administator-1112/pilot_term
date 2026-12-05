#!/bin/bash
set -e
. /tmp/xcross_env.sh
T=$(mktemp -d)
cat > "$T/t.c" <<'EOF'
extern int some_symbol(void);
int exported(void) { return some_symbol() + 1; }
EOF
$AARCH64_CC --sysroot="$AARCH64_SYSROOT" -std=c11 -O2 -march=armv8-a \
    -fPIC -fvisibility=hidden -shared -nostdlib -o "$T/t.so" "$T/t.c"
aarch64-linux-gnu-readelf -h "$T/t.so" | grep -E 'Class|Machine|Type'
rm -rf "$T"
