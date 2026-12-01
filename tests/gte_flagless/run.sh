#!/usr/bin/env bash
# Flagless ARMv6 GTE routines against the C GTE, built for ARMv6K and run under QEMU.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
cc=$(command -v "${ARM_TEST_CC:-arm-linux-gnueabihf-gcc}" || true)
qemu=$(command -v "${ARM_TEST_QEMU:-qemu-arm}" || command -v qemu-arm-static || true)
if [[ -z $cc || -z $qemu ]]; then
	echo 'gte-flagless requires ARM Linux GCC and QEMU. Set ARM_TEST_CC and ARM_TEST_QEMU.' >&2
	exit 1
fi
out=$(mktemp -d "${TMPDIR:-/tmp}/gte-flagless.XXXXXX")
src=${GTE_SOURCE:-$root/core/libpcsxcore}
flags=(-O2 -fwrapv -marm -march=armv6k -mtune=mpcore -mfpu=vfp -mfloat-abi=hard -ffunction-sections
	-I"$root/core/include" -I"$src")
for f in gte gte_nf gte_divider; do "$cc" "${flags[@]}" -c "$src/$f.c" -o "$out/$f.o"; done
for f in gte_arm gte_nf_arm; do "$cc" "${flags[@]}" -c "$src/$f.S" -o "$out/$f.o"; done
"$cc" "${flags[@]}" -static -Wl,--gc-sections "$root/tests/gte_flagless/check.c" \
	"$out"/gte.o "$out"/gte_nf.o "$out"/gte_divider.o "$out"/gte_arm.o "$out"/gte_nf_arm.o -o "$out/check"
"$qemu" "$out/check"
