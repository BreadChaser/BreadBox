#!/usr/bin/env bash
# Game Boy fast forward and rewind (BB_RETRO_SPEED code): the key rules and the mapping rows, then the rewind history
# on the real Gambatte core with a DMG and a clock cartridge. The core is built natively once (about a minute) into
# $BB_GB_SPEED_BUILD (default $TMPDIR/bb-gb-speed) and reused.
set -euo pipefail
cd "$(dirname "$0")/../.."
work=${BB_GB_SPEED_BUILD:-${TMPDIR:-/tmp}/bb-gb-speed}
mkdir -p "$work/core"
flags=(-std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -DBB_RETRO_SPEED
       -Itests/retro_host -Itests/app/host -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/common -Isystems/gb
       -Icore/deps/libretro-common/include)

cc "${flags[@]}" tests/gb_speed/check.c systems/common/retro_speed.c app/ui/bb_controls.c app/ui/bb_profile.c app/services/bb_paths.c \
   app/ui/config_scope.c app/ui/safefile.c -o "$work/check"
(cd "$work" && ./check)

make -s -C "$work/core" -f "$PWD/systems/gb/core/Makefile" CORE_DIR="$PWD/systems/gb/core" -j"${BB_BUILD_JOBS:-2}" >"$work/core.log" 2>&1 ||
  { tail -40 "$work/core.log"; exit 1; }
python3 systems/gb/tests/make-rom.py "$work/fixture.gb"
python3 systems/gb/tests/make-rom.py "$work/clock.gbc" --clock
cc "${flags[@]}" -pthread tests/gb_speed/gambatte.c systems/common/retro_host.c \
   "$work/core/gambatte_libretro.a" -lstdc++ -lm -o "$work/gambatte"
for rom in "$work/fixture.gb" "$work/clock.gbc"; do
  "$work/gambatte" "$rom"
done
# The same on a real cartridge, when the caller names one (never downloaded): BB_GB_SPEED_ROMS=a.gb:b.gbc
if [ -n "${BB_GB_SPEED_ROMS:-}" ]; then
  IFS=: read -r -a roms <<< "$BB_GB_SPEED_ROMS"
  for rom in "${roms[@]}"; do "$work/gambatte" "$rom"; done
fi
