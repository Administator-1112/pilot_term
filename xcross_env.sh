#!/bin/bash
# Environment for the locally extracted aarch64 cross toolchain.
# Usage: . path/to/xcross_env.sh
_here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export XCROSS_ROOT=/opt/xcross
export PATH=$XCROSS_ROOT/usr/bin:$PATH
export LD_LIBRARY_PATH=$XCROSS_ROOT/usr/lib/x86_64-linux-gnu:${LD_LIBRARY_PATH:-}
export AARCH64_SYSROOT=$XCROSS_ROOT/usr/aarch64-linux-gnu
export AARCH64_CC=aarch64-linux-gnu-gcc-15
