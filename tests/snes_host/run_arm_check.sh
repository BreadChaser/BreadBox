#!/usr/bin/env bash
# Build ARMv6K arm-runner and verify bit-for-bit equality under qemu-arm. GPL-2.0-or-later.
set -euo pipefail
cd "$(dirname "$0")"

if ! command -v arm-linux-gnueabihf-g++ >/dev/null 2>&1 || ! command -v qemu-arm >/dev/null 2>&1; then
    echo "SKIP: ARMv6K equality check requires arm-linux-gnueabihf-g++ and qemu-arm" >&2
    exit 77
fi

out=$(realpath -m "${SNES_ARM_OUT:-../../build/tests/snes_host_arm}")
scenes="${1:-$out/scenes}"
if [ ! -d "$scenes" ]; then
    python3 scenes.py "$scenes"
fi

ARMF="-marm -march=armv6k -mtune=mpcore -mfpu=vfp -mfloat-abi=hard"
# -Wl,--no-fix-cortex-a8: ARM11 MPCore is ARMv6K (not Cortex-A8), and GNU ld 2.40's
# Cortex-A8 erratum pass corrupts Thumb-2 R_ARM_THM_JUMP24 -> STT_GNU_IFUNC (memcpy)
# when strncpy's tail branch lands on a 4 KiB page boundary (0x...ffe).
make -j4 OUT="$out" \
    CC=arm-linux-gnueabihf-gcc CXX=arm-linux-gnueabihf-g++ \
    CFLAGS="$ARMF -Wa,--fatal-warnings -DBB_SNES_CPU_ARM=1" CXXFLAGS="$ARMF -DBB_SNES_PPU_OPT=1 -DBB_SNES_CPU_ARM=1" \
    LDFLAGS="$ARMF -Wl,--no-fix-cortex-a8" \
    arm-runner cpu-lockstep spc700-lockstep

qemu-arm "$out/cpu-lockstep"
qemu-arm "$out/spc700-lockstep"

> "$out/arm.actual"
for rom in "$scenes"/*.sfc; do
    qemu-arm "$out/arm-runner" "$rom" 60 --hash 2>/dev/null | grep '\.sfc video=' >> "$out/arm.actual"
done
diff -u golden.txt "$out/arm.actual"

# Skipped-frame observable check on ARMv6K: audio + 60-frame WRAM/register save state must match unskipped.
s0=$(qemu-arm "$out/arm-runner" "$scenes/ppu-skip-obs.sfc" 60 0 --hash 2>/dev/null | grep '\.sfc video=' | awk '{print $3, $4, $5, $6}')
s2=$(qemu-arm "$out/arm-runner" "$scenes/ppu-skip-obs.sfc" 60 2 --hash 2>/dev/null | grep '\.sfc video=' | awk '{print $3, $4, $5, $6}')
if [ "$s0" != "$s2" ]; then
    echo "ARMv6K skipped-frame observable mismatch: skip0=[$s0] skip2=[$s2]" >&2
    exit 1
fi
printf '%s\n' 'SNES ARMv6K 37-scene bit-for-bit equality and skip-observable check passed'
