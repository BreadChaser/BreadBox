#!/usr/bin/env bash
# run.sh host|arm: the movie decoder's C versions natively, or with the assembly for ARMv6 under QEMU.
# Only the kernels are called: the linker drops the DMA side with everything it needs.
set -euo pipefail
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
flags=(-std=gnu11 -O2 -fwrapv -ffunction-sections -fdata-sections -Wl,--gc-sections -Icore/include -Icore/libpcsxcore)
case ${1:?host or arm} in
host)
	"${CC:-cc}" "${flags[@]}" tests/mdec/check.c -o "$work/check"
	"$work/check" ;;
arm)
	gcc=$(command -v "${ARM_TEST_CC:-arm-linux-gnueabihf-gcc}" || true)
	qemu=$(command -v "${ARM_TEST_QEMU:-qemu-arm}" || command -v qemu-arm-static || true)
	[[ -n $gcc && -n $qemu ]] || { echo 'MDEC ARM requires ARM Linux GCC and QEMU. Set ARM_TEST_CC and ARM_TEST_QEMU.' >&2; exit 1; }
	"$gcc" "${flags[@]}" -marm -march=armv6k -mtune=mpcore -mfpu=vfp -mfloat-abi=hard -static \
		tests/mdec/check.c core/libpcsxcore/mdec_arm.S -o "$work/check"
	"$qemu" "$work/check" ;;
esac
