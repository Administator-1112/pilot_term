#!/bin/bash
S=/opt/xcross-old/usr/aarch64-linux-gnu
echo "--- files ---"
ls -la "$S/lib/" | grep -E 'libc|libdl|libpthread'
echo "--- libc.so is a linker script or ELF? ---"
head -c 200 "$S/lib/libc.so" | strings | head -10
echo "--- lstat symbols in libc.so.6 ---"
aarch64-linux-gnu-nm -D "$S/lib/libc.so.6" 2>/dev/null | grep -E 'lstat' | head
echo "--- glibc version tags present ---"
aarch64-linux-gnu-objdump -T "$S/lib/libc.so.6" 2>/dev/null | grep -o 'GLIBC_2\.[0-9]*' | sort -u -V | tail -5
