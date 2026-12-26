#!/usr/bin/env bash
# Runs the bitmap effects suite compiled as real ARMv6K code under qemu-user
# so the inline ARM assembly loops (Mode 4 direct blit) execute in CI.
set -euo pipefail
cd "$(dirname "$0")/../.."
cxx=${ARM_TEST_CXX:-$(command -v arm-linux-gnueabihf-g++ || true)}
qemu=${ARM_TEST_QEMU:-$(command -v qemu-arm || command -v qemu-arm-static || true)}
if [[ -z "$cxx" || -z "$qemu" ]]; then
  echo "Set ARM_TEST_CXX and ARM_TEST_QEMU."
  exit 77
fi
bin=$(mktemp "${TMPDIR:-/tmp}/gba-bitmap-effects-arm.XXXXXX")
trap 'rm -f "$bin"' EXIT
for format in FRONTEND_SUPPORTS_RGB565 USE_XBGR1555_FORMAT; do
  "$cxx" -O2 -marm -march=armv6k -mfpu=vfp -static -no-pie -DINLINE=inline -DBB_GBA_TRIAL_MODE4=1 -D"$format" \
    -I gba-core -I gba-core/libretro/libretro-common/include tests/gba_bitmap_effects/check.cc -o "$bin"
  "$qemu" "$bin"
done
