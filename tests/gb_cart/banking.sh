#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
work=${BB_GB_BANKING_BUILD:-${TMPDIR:-/tmp}/bb-gb-banking}
mkdir -p "$work/core"
core=$PWD/systems/gb/core
make -s -C "$work/core" -f "$core/Makefile" CORE_DIR="$core" -j"${BB_BUILD_JOBS:-5}" > "$work/core.log" 2>&1 ||
  { tail -40 "$work/core.log"; exit 1; }
python3 tests/gb_cart/banking_rom.py "$work"
cc -std=c11 -O2 -Wall -Wextra -Werror -Icore/deps/libretro-common/include tests/gb_cart/banking.c \
  "$work/core/gambatte_libretro.a" -lstdc++ -lm -o "$work/banking"
for mapper in mbc1 mbc1m mbc2 plain battery; do
  gzip -dc "tests/gb_cart/legacy/$mapper.state.gz" > "$work/$mapper.state"
  "$work/banking" "$mapper" "$work/$mapper.gb" "$work/$mapper.state"
done
"$work/banking" nt_new "$work/nt_new.gb"
"$work/banking" nt_new_small "$work/nt_new_small.gb"
"$work/banking" bbd "$work/bbd.gb"
