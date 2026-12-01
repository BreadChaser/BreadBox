#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
work=${BB_GB_DIV_BUILD:-${TMPDIR:-/tmp}/bb-gb-div}
mkdir -p "$work/core"
core=$PWD/systems/gb/core
make -s -C "$work/core" -f "$core/Makefile" CORE_DIR="$core" -j"${BB_BUILD_JOBS:-5}" > "$work/core.log" 2>&1 ||
  { tail -40 "$work/core.log"; exit 1; }
cc -std=c11 -O2 -Wall -Wextra -Werror -Icore/deps/libretro-common/include tests/gb_div/check.c \
  "$work/core/gambatte_libretro.a" -lstdc++ -lm -o "$work/check"
for rom in "$work/div.gb" "$work/div.gbc"; do
  python3 tests/gb_div/make_rom.py "$rom"
  "$work/check" "$rom"
done
