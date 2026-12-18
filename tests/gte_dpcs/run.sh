#!/usr/bin/env bash
# The recompiler's ARMv6 GTE routines in gte_dpcs_arm.S against the C gte.c: the DPCS part alone and as the
# routed sequence, and the colour-matrix MVMVA (raw register bytes). Built for ARMv6K, run under QEMU.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
cc=$(command -v "${ARM_TEST_CC:-arm-linux-gnueabihf-gcc}" || true)
qemu=$(command -v "${ARM_TEST_QEMU:-qemu-arm}" || command -v qemu-arm-static || true)
if [[ -z $cc || -z $qemu ]]; then
	echo 'gte-dpcs requires ARM Linux GCC and QEMU. Set ARM_TEST_CC and ARM_TEST_QEMU.' >&2
	exit 1
fi
out=$(mktemp -d "${TMPDIR:-/tmp}/gte-dpcs.XXXXXX")
flags=(-O2 -fwrapv -marm -march=armv6k -mtune=mpcore -mfpu=vfp -mfloat-abi=hard -ffunction-sections
	-I"$root/core/include" -I"$root/core/libpcsxcore")
for f in gte gte_nf gte_divider; do "$cc" "${flags[@]}" -c "$root/core/libpcsxcore/$f.c" -o "$out/$f.o"; done
for f in gte_arm gte_nf_arm gte_dpcs_arm gte_colour_arm; do "$cc" "${flags[@]}" -c "$root/core/libpcsxcore/$f.S" -o "$out/$f.o"; done
gte=("$out"/gte.o "$out"/gte_nf.o "$out"/gte_divider.o "$out"/gte_arm.o "$out"/gte_nf_arm.o "$out"/gte_dpcs_arm.o "$out"/gte_colour_arm.o)
for check in check sequence mvmva_fast colour; do
	wrap=()
	[[ $check == mvmva_fast ]] && wrap=(-Wl,--wrap=gteMVMVA_generic)
	"$cc" "${flags[@]}" -static -Wl,--gc-sections "${wrap[@]}" "$root/tests/gte_dpcs/$check.c" "${gte[@]}" -o "$out/$check"
	"$qemu" "$out/$check"
done
