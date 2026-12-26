#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
out=${TMPDIR:-/tmp}/gb-wave
mkdir -p "$out"
core=systems/gb/core/libgambatte
c++ -std=c++11 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I"$core/src" -I"$core/include" tests/gb_wave/check.cpp "$core/src/sound/channel3.cpp" \
  "$core/src/sound/length_counter.cpp" -o "$out/check"
"$out/check"
for mode in fast exact; do
  flag=; [[ $mode == exact ]] && flag="-DBB_GB_WAVE_EXACT -DBB_GB_NOISE_EXACT -DBB_GB_SQUARE_EXACT"
  san="-std=c++11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -Wno-parentheses $flag -I$core/src -I$core/include"
  c++ $san tests/gb_wave/ultrasonic.cpp "$core/src/sound/channel3.cpp" "$core/src/sound/length_counter.cpp" -o "$out/ultrasonic-$mode"
  c++ $san tests/gb_wave/noise.cpp "$core/src/sound/channel4.cpp" "$core/src/sound/envelope_unit.cpp" \
    "$core/src/sound/length_counter.cpp" -o "$out/noise-$mode"
  if [[ $mode == fast ]]; then
    # The long noise generator must match the individual steps, including every block remainder.
    c++ $san -DBB_GB_NOISE_SCALAR tests/gb_wave/noise.cpp "$core/src/sound/channel4.cpp" \
      "$core/src/sound/envelope_unit.cpp" "$core/src/sound/length_counter.cpp" -o "$out/noise-scalar"
    "$out/noise-scalar" stagger > "$out/scalar.txt"
    "$out/noise-fast" stagger > "$out/fast.txt"
    cmp "$out/scalar.txt" "$out/fast.txt"
  fi
  c++ $san tests/gb_wave/square.cpp "$core/src/sound/channel1.cpp" "$core/src/sound/channel2.cpp" \
    "$core/src/sound/duty_unit.cpp" "$core/src/sound/envelope_unit.cpp" "$core/src/sound/length_counter.cpp" -o "$out/square-$mode"
  { "$out/ultrasonic-$mode"; "$out/noise-$mode"; "$out/square-$mode"; } > "$out/ultrasonic-$mode.txt"
done
python3 tests/gb_wave/ultrasonic.py "$out/ultrasonic-fast.txt" "$out/ultrasonic-exact.txt"
# The whole sound unit (packed stereo sum, NR50/NR51) on fixed register sequences.
for mode in fast exact; do
  flag=; [[ $mode == exact ]] && flag="-DBB_GB_WAVE_EXACT -DBB_GB_NOISE_EXACT -DBB_GB_SQUARE_EXACT"
  c++ -std=c++11 -O1 -g -Wall -Wextra -Werror -Wno-parentheses -fsanitize=address,undefined -fno-sanitize-recover=all $flag \
    -I"$core/src" -I"$core/include" tests/gb_wave/psg.cpp "$core/src/sound.cpp" "$core"/src/sound/*.cpp -o "$out/psg-$mode"
  "$out/psg-$mode" > "$out/psg-$mode.txt"
done
python3 tests/gb_wave/psg.py "$out/psg-fast.txt" "$out/psg-exact.txt"
