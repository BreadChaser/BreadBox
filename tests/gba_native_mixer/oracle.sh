#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
cc=${ARM_TEST_CC:-$(command -v arm-linux-gnueabihf-gcc || true)}
qemu=${ARM_TEST_QEMU:-$(command -v qemu-arm || command -v qemu-arm-static || true)}
if [[ -z "$cc" || -z "$qemu" ]]; then
    echo 'Need ARM Linux gcc and qemu-arm to execute the original mixer instructions.'
    exit 77
fi
out=$(mktemp -d)
"$cc" -std=c11 -Wall -Wextra -Werror -O2 -marm -march=armv6k -mfpu=vfp -static \
    -DBB_GBA_MIXER_REFERENCE -Isystems/gba tests/gba_native_mixer/oracle.c tests/gba_native_mixer/oracle.S \
    systems/gba/gba_native_mixer.c -o "$out/oracle"
"$qemu" "$out/oracle"
