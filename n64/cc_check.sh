#!/bin/bash
# The decomp's syntax check with the MIPS cross compiler: the container's own gcc (arm64) has no -m32.
a=()
for x in "$@"; do [[ $x == -m32 ]] || a+=("$x"); done
exec mips-linux-gnu-gcc -mabi=32 -march=vr4300 -mno-abicalls -fno-PIC "${a[@]}"
