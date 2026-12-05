#!/bin/bash
. /tmp/xcross_env.sh
cd /tmp/ptbuild/modules/pilot_term
echo "--- GLOBAL DEFINED in .dynsym (should be pilot_module_init only) ---"
aarch64-linux-gnu-readelf --dyn-syms pilot_term.so | awk '$5=="GLOBAL" && $7!="UND" {print $8}' | sort -u
echo "--- UNDEFINED (libc/pthread/dl only) ---"
aarch64-linux-gnu-readelf --dyn-syms pilot_term.so | awk '$7=="UND" {print $8}' | sort -u | tr '\n' ' '
echo
echo "--- any __isoc23 / execvpe / sscanf leakage? ---"
aarch64-linux-gnu-readelf --dyn-syms pilot_term.so | grep -E '__isoc23|execvpe|sscanf|strtoul' || echo "(none - good)"
