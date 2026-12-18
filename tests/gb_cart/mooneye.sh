#!/usr/bin/env bash
# Usage: bash tests/gb_cart/mooneye.sh <mGBA Cinema mooneye-gb directory> <scratch build directory>
set -euo pipefail
ulimit -c 0
root=$(cd "$(dirname "$0")/../.." && pwd)
suite=$(realpath "$1")
mkdir -p "$2"
build=$(realpath "$2")
core=$root/systems/gb/core
for mapper in mbc1 mbc2; do
  if ! compgen -G "$suite/emulator-only/$mapper/*/test.gb" >/dev/null; then
    echo "Missing Mooneye $mapper test ROMs in $suite" >&2
    exit 2
  fi
done
make -s -C "$build" -f "$core/Makefile" CORE_DIR="$core" -j"${BB_BUILD_JOBS:-5}"
cc -std=c11 -O2 -Wall -Wextra -I"$root/core/deps/libretro-common/include" \
  "$root/tests/gb_cart/mooneye.c" "$build/gambatte_libretro.a" -lstdc++ -lm -o "$build/mooneye"
result=0
for rom in "$suite"/emulator-only/{mbc1,mbc2}/*/test.gb; do
  "$build/mooneye" "$rom" || result=1
done
exit "$result"
