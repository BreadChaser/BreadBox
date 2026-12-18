#!/usr/bin/env bash
# Game Boy save states restore exactly: seven generated cartridges (DMG and CGB, audible and ultrasonic channels,
# MBC1 and MBC3 with the clock, LCD restarts every 16 to 128 frames), states at frames 600/1800/3600, then 6,000
# frames each: pictures, sound samples and work RAM and battery RAM identical to the uninterrupted run.
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
work=${BB_GB_STATE_BUILD:-${TMPDIR:-/tmp}/bb-gb-state}
mkdir -p "$work/core"
core=$PWD/systems/gb/core
make -s -C "$work/core" -f "$core/Makefile" CORE_DIR="$core" -j"${BB_BUILD_JOBS:-5}" > "$work/core.log" 2>&1 ||
  { tail -40 "$work/core.log"; exit 1; }
cc -std=gnu11 -O2 -Wall -Wextra -Werror -Icore/deps/libretro-common/include tests/gb_state/check.c \
  "$work/core/gambatte_libretro.a" -Wl,--wrap=time -lstdc++ -lm -o "$work/check"
i=0
for variant in "" "--ultrasonic" "--color --lcd-period 16" "--color --ultrasonic --lcd-period 32" \
               "--rtc --lcd-period 128" "--color --rtc --ultrasonic" "--lcd-off-save"; do
  i=$((i + 1))
  python3 tests/gb_state/make_rom.py "$work/state-$i.gb" $variant
  "$work/check" "$work/state-$i.gb"
  "$work/check" "$work/state-$i.gb" save "$work/fresh-$i"                   # a fresh process: the straight run's states
  "$work/check" "$work/state-$i.gb" load "$work/fresh-$i"                   # loaded into a game that was just started
done
echo "Game Boy save states: 7 cartridges x 3 states x 6,000 frames identical to the uninterrupted run, in this process and in a fresh one PASS"
