#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d "${TMPDIR:-/tmp}/gba-sound.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

cc -O2 -Wall -Werror -fsanitize=address,undefined -Igba-core \
    tests/gba_sound/check.c -o "$tmp/check-x86"
"$tmp/check-x86"

arm_cc=$(command -v "${ARM_TEST_CC:-arm-linux-gnueabihf-gcc}" || true)
if [[ -n ${ARM_TEST_QEMU:-} ]]; then
    qemu=$(command -v "$ARM_TEST_QEMU" || true)
else
    qemu=$(command -v qemu-arm || command -v qemu-arm-static || true)
fi
if [[ -n "$arm_cc" && -n "$qemu" ]]; then
    "$arm_cc" -O2 -Wall -Werror -static -marm -march=armv6k -mfpu=vfp -mfloat-abi=hard \
        -Igba-core tests/gba_sound/check.c -o "$tmp/check-arm"
    "$qemu" "$tmp/check-arm"
else
    if [[ ${REQUIRE_ARM:-0} == 1 ]]; then
        echo "FAIL gba-sound arm: REQUIRE_ARM=1 but arm-linux-gnueabihf-gcc or qemu-arm is missing" >&2
        exit 1
    fi
    echo "SKIP gba-sound arm: needs arm-linux-gnueabihf-gcc and qemu-arm"
    exit 77
fi
