#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror tests/pica_atlas/check.c systems/ps1/atlas_search.c -o "$scratch/check"
"$scratch/check"

arm_cc=${ARM_TEST_CC:-arm-linux-gnueabihf-gcc}
qemu=$(command -v "${ARM_TEST_QEMU:-qemu-arm}" || command -v qemu-arm-static)
"$arm_cc" -O2 -Wall -Wextra -Werror -marm -march=armv6k -mfpu=vfp -mfloat-abi=hard -static \
    tests/pica_atlas/check.c systems/ps1/atlas_scan_arm.s systems/ps1/atlas_scan_u32_arm.s -o "$scratch/check-arm"
"$qemu" "$scratch/check-arm"
