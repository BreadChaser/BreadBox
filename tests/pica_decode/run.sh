#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror -DPICA_SIM_DECODE_TILE tests/pica_decode/check.c systems/ps1/pica_decode.c -o "$scratch/check"
"$scratch/check"
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror -DPICA_SIM_DECODE_TILE tests/pica_decode/fuzz.c systems/ps1/pica_decode.c -o "$scratch/fuzz"
"$scratch/fuzz"

arm_cc=$(command -v "${ARM_TEST_CC:-arm-linux-gnueabihf-gcc}" || true)
qemu=$(command -v "${ARM_TEST_QEMU:-qemu-arm}" || command -v qemu-arm-static || true)
if [[ -n $arm_cc && -n $qemu ]]; then
    "$arm_cc" -std=c11 -O2 -Wall -Wextra -Werror -DPICA_SIM_DECODE_TILE -marm -march=armv6k -mfpu=vfp -mfloat-abi=hard -static \
        tests/pica_decode/check.c systems/ps1/pica_decode_arm.s -o "$scratch/check-arm"
    "$qemu" "$scratch/check-arm"
    "$arm_cc" -std=c11 -O2 -Wall -Wextra -Werror -DPICA_SIM_DECODE_TILE -marm -march=armv6k -mfpu=vfp -mfloat-abi=hard -static \
        tests/pica_decode/fuzz.c systems/ps1/pica_decode_arm.s -o "$scratch/fuzz-arm"
    "$qemu" "$scratch/fuzz-arm"
else
    echo "SKIP pica-decode arm: needs arm-linux-gnueabihf-gcc and qemu-arm"
fi
