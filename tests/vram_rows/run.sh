#!/usr/bin/env bash
# The C form with sanitizers, and the ARMv6 form under QEMU when the tools are there (REQUIRE_ARM=1: they must be).
set -euo pipefail
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
flags=(-std=gnu11 -Wall -Wextra -g -fno-strict-aliasing -DGPU_PICA -Iinclude/breadbox -Icore -Icore/include)
cc "${flags[@]}" -O1 -fsanitize=address,undefined tests/vram_rows/check.c -o "$work/host"
"$work/host"
gcc=$(command -v "${ARM_TEST_CC:-arm-linux-gnueabihf-gcc}" || true)
qemu=$(command -v "${ARM_TEST_QEMU:-qemu-arm}" || command -v qemu-arm-static || true)
if [[ -z $gcc || -z $qemu ]]; then
	[[ ${REQUIRE_ARM:-0} = 1 ]] && { echo 'vram rows: no ARM compiler or QEMU' >&2; exit 1; }
	echo 'SKIP the ARM form: no ARM compiler or QEMU'
	exit 77
fi
"$gcc" "${flags[@]}" -O2 -marm -march=armv6k -mfpu=vfp -mfloat-abi=hard -static tests/vram_rows/check.c -o "$work/arm"
"$qemu" "$work/arm"
