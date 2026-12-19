#!/bin/bash
set -euo pipefail
if [[ $# != 2 ]]; then echo "usage: build-host.sh CORE_DIR OUTPUT_DIR" >&2; exit 2; fi
core=$(cd "$1" && pwd)
root=$(cd "$core/../../.." && pwd)
mkdir -p "$2"
out=$(cd "$2" && pwd)
make -s -C "$out" -f "$core/Makefile" CORE_DIR="$core" CXX=c++ AR=ar \
  "FLAGS=-std=gnu++20 -O2 -DNDEBUG -fPIC -D__LIBRETRO__ -fno-rtti -fno-exceptions ${BB_NES_SAN:-}" \
  -j"${BB_BUILD_JOBS:-3}" all
c++ -shared ${BB_NES_SAN:-} -Wl,--whole-archive "$out/quicknes_libretro_ctr.a" -Wl,--no-whole-archive -lm -o "$out/quicknes.so"
cc -std=gnu11 -O2 ${BB_NES_SAN:-} -Wall -Wextra -I"$root/systems/common" -I"$root/include/breadbox" \
  -I"$core/libretro/libretro-common/include" "$root/systems/common/retro_host.c" \
  "$(dirname "$0")/runner.c" -ldl -lm -lz -o "$out/runner"
