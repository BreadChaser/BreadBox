#!/usr/bin/env bash
# Background palette writes in every line: the per-colour expansion update must give the same pictures
# as rebuilding the whole palette's expansion (BB_GB_PALETTE_FULL_REBUILD), frame by frame.
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
work=${BB_GB_PALETTE_LINES_BUILD:-$(mktemp -d "${TMPDIR:-/tmp}/gb-palette-lines.XXXXXX")}
mkdir -p "$work/core"
core=$PWD/systems/gb/core
make -s -C "$work/core" -f "$core/Makefile" CORE_DIR="$core" -j"${BB_BUILD_JOBS:-3}" > "$work/core.log" 2>&1 ||
  { tail -40 "$work/core.log"; exit 1; }
inc=(-Icore/deps/libretro-common/include -I"$core/libgambatte/include")
mkdir -p "$work/full-core"
make -s -C "$work/full-core" -f "$core/Makefile" CORE_DIR="$core" -j"${BB_BUILD_JOBS:-3}" \
  'FLAGS=-O2 -DNDEBUG -ffunction-sections -fdata-sections -DBB_GB_PALETTE_FULL_REBUILD' > "$work/full-core.log" 2>&1 ||
  { tail -40 "$work/full-core.log"; exit 1; }
cc -std=gnu11 -O2 -Wall -Wextra -Werror "${inc[@]}" tests/gb_palette_lines/check.c "$work/core/gambatte_libretro.a" -lstdc++ -lm -o "$work/partial"
cc -std=gnu11 -O2 -Wall -Wextra -Werror "${inc[@]}" tests/gb_palette_lines/check.c "$work/full-core/gambatte_libretro.a" -lstdc++ -lm -o "$work/full"
python3 tests/gb_palette_lines/make_rom.py "$work/lines.gbc"
(cd "$work" && ./partial lines.gbc 120 > partial.txt && ./full lines.gbc 120 > full.txt)
cmp "$work/partial.txt" "$work/full.txt"
distinct=$(sort -u "$work/partial.txt" | wc -l)
[ "$distinct" -ge 4 ] || { echo "palette lines: only $distinct distinct pictures, the ROM is not changing palettes"; exit 1; }
echo "PASS: per-line palette writes: 120 pictures identical to the whole-palette rebuild ($distinct distinct)"
