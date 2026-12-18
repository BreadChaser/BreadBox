#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror tests/pica_pack/check.c systems/ps1/pica_pack.c -lm -o "$scratch/check"
"$scratch/check"
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror tests/pica_pack/fuzz.c systems/ps1/pica_pack.c -lm -o "$scratch/fuzz"
"$scratch/fuzz"
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror -DPICA_SIM_PACK_VERTS tests/pica_pack/clip_fuzz.c systems/ps1/pica_pack.c systems/ps1/atlas_search.c -lm -o "$scratch/clip-fuzz"
"$scratch/clip-fuzz"

arm_cc=$(command -v "${ARM_TEST_CC:-arm-linux-gnueabihf-gcc}" || true)
qemu=$(command -v "${ARM_TEST_QEMU:-qemu-arm}" || command -v qemu-arm-static || true)
if [[ -n $arm_cc && -n $qemu ]]; then
    "$arm_cc" -std=c11 -O2 -Wall -Wextra -Werror -marm -march=armv6k -mfpu=vfp -mfloat-abi=hard -static \
        tests/pica_pack/check.c systems/ps1/pica_pack_arm.s -o "$scratch/check-arm"
    "$qemu" "$scratch/check-arm"
    "$arm_cc" -std=c11 -O2 -Wall -Wextra -Werror -marm -march=armv6k -mfpu=vfp -mfloat-abi=hard -static \
        tests/pica_pack/fuzz.c systems/ps1/pica_pack_arm.s -o "$scratch/fuzz-arm"
    "$qemu" "$scratch/fuzz-arm"
    "$arm_cc" -std=c11 -O2 -Wall -Wextra -Werror -marm -march=armv6k -mfpu=vfp -mfloat-abi=hard -static \
        -D__3DS__ -DPICA_SIM_PACK_VERTS tests/pica_pack/clip_fuzz.c systems/ps1/pica_pack.c systems/ps1/atlas_search.c \
        systems/ps1/pica_pack_arm.s systems/ps1/atlas_scan_arm.s systems/ps1/atlas_scan_u32_arm.s -lm -o "$scratch/clip-fuzz-arm"
    "$qemu" "$scratch/clip-fuzz-arm"
else
    echo "SKIP pica-pack arm: needs arm-linux-gnueabihf-gcc and qemu-arm"
fi
