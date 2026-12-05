#!/bin/bash
set -e
rm -rf /opt/xcross
mkdir -p /opt/xcross
for d in /mnt/c/xcross/*.deb; do
  echo "extract $(basename "$d")"
  dpkg-deb -x "$d" /opt/xcross
done
echo "--- aarch64 tools ---"
ls /opt/xcross/usr/bin | grep aarch64 | head -30
echo "--- sysroot libc ---"
ls /opt/xcross/usr/aarch64-linux-gnu/lib 2>/dev/null | head -10
