#!/usr/bin/env bash
# Run on a build host. GPL-2.0-or-later.
ulimit -c 0
set -euo pipefail
cd "$(dirname "$0")"
out=$(realpath -m "${SNES_HOST_OUT:-../../build/tests/snes_host}")
make "OUT=$out" all ctr-wait
python3 test_rom.py "$out/tone.sfc"
result=$(SNES_SAVE_REPLAY=1 "$out/snes-probe" "$out/supafaust.so" "$out/tone.sfc" 60)
printf '%s\n' "$result"
[[ $result == *"video=256x224 format=2 fnv64=fbeeae7004522325"* ]]
[[ $result =~ audio_nonzero=[1-9][0-9]+ ]]
[[ $result == *"state replay passed"* ]]
[[ $result == *"corrupt same-size states refused with live state intact"* ]]
[[ $result == *"sealed state with a bad canary refused"* ]]
cheats=$(SNES_CHEAT_TEST=1 "$out/snes-probe" "$out/supafaust.so" "$out/tone.sfc" 30)
printf '%s\n' "$cheats"
[[ $cheats == *"SNES cheats: apply, switch off, reject malformed, clear"* ]]
python3 test_rom.py "$out/battery.sfc" battery
SNES_CHEAT_REGRESSION=bounded "$out/snes-probe" "$out/supafaust.so" "$out/battery.sfc" 30
SNES_CHEAT_REGRESSION=multi "$out/snes-probe" "$out/supafaust.so" "$out/tone.sfc" 30
SNES_CHEAT_REGRESSION=unload "$out/snes-probe" "$out/supafaust.so" "$out/battery.sfc" 30
python3 test_rom.py "$out/unsupported-chip.sfc" unsupported-chip
if "$out/snes-probe" "$out/supafaust.so" "$out/unsupported-chip.sfc" 1 >"$out/unsupported-chip.log" 2>&1; then
    echo 'SNES core started a cartridge with an unsupported chip' >&2
    exit 1
fi
grep -q 'unsupported SNES enhancement chip' "$out/unsupported-chip.log"

# The real registry only stats files for adapters that request a header.
root=$(realpath ../..)
gen="$out/headers"
mkdir -p "$gen/systems/snes" "$gen/build/systems/snes"
PYTHONPATH="$root/tools/build" python3 -c 'import coremk; print(coremk.loadable_header("snes"), end="")' \
    >"$gen/build/systems/snes/loadable.h"
head -c 512 /dev/zero > "$out/header-only.sfc"
cc -std=gnu11 -O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -DBB_RETRO_SPEED \
    -I"$gen/systems/snes" -I"$root/include/breadbox" -I"$root/systems/common" -I"$root/systems/snes" \
    -I"$root/tests/retro_host/ctr" -I"$root/systems/snes/core" \
    registry.c "$root/systems/snes/sys_snes.c" "$root/app/ui/bb_session.c" \
    -Wl,--gc-sections -lz -o "$out/registry"
"$out/registry" "$out/tone.sfc" "$out/header-only.sfc"
readelf -WSs "$out/registry" | awk '
    /^[[:space:]]*\[[[:space:]]*[0-9]+\].* \.bb_menu_tail\./ {
        split($0, part, /[][]/)
        tail_section[part[2] + 0] = 1
    }
    $NF ~ /^(settings|setting_change|setting_clear|setting_source|ff_value|rewind_value|pause_rows)$/ {
        found++
        if (tail_section[$7 + 0]) {
            print "Existing SNES adapter code or tables moved to the menu tail: " $NF > "/dev/stderr"
            misplaced = 1
        }
    }
    END {
        if (found != 7) print "Expected all seven SNES adapter symbols" > "/dev/stderr"
        exit (found != 7 || misplaced)
    }
'
printf '%s\n' 'SNES cartridge discovery and identity passed'
