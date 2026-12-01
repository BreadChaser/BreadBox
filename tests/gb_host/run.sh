#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
work=${BB_GB_HOST_BUILD:-$(mktemp -d "${TMPDIR:-/tmp}/gb-host.XXXXXX")}
mkdir -p "$work/core"
core=$PWD/systems/gb/core
make -s -C "$work/core" -f "$core/Makefile" CORE_DIR="$core" -j"${BB_BUILD_JOBS:-3}" > "$work/core.log" 2>&1 ||
  { tail -40 "$work/core.log"; exit 1; }
cc -DBB_CHEAT_VALIDATION -std=gnu11 -O2 -Wall -Wextra -Werror -Icore/deps/libretro-common/include -Iinclude/breadbox -Iapp/ui -I"$core/libgambatte/include" \
 tests/gb_host/check.c app/ui/bb_cheats.c app/ui/bb_cheatdb.c app/ui/safefile.c "$work/core/gambatte_libretro.a" -lstdc++ -lm -lz -o "$work/check"
for name in cheats.gb hardware.gbc; do
 python3 tests/gb_host/make_rom.py "$work/$name"
 (cd "$work" && ./check "$name")
done
c++ -std=c++11 -O2 -Wall -Wextra -Werror -I"$core/libgambatte/src" \
 tests/gb_host/clock.cpp "$work/core/gambatte_libretro.a" -Wl,--wrap=time -lm -o "$work/clock"
timeout 5 "$work/clock"
cc -std=gnu11 -O2 -Wall -Wextra -Werror -Icore/deps/libretro-common/include -I"$core/libgambatte/include" \
 tests/gb_host/stereo.c "$work/core/gambatte_libretro.a" -lstdc++ -lm -o "$work/stereo"
for name in flat.gb off.gb raster.gb palette.gbc edge.gb hud.gb layers.gb priority.gbc master.gbc; do
 python3 tests/gb_host/stereo_rom.py "$work/$name"
 (cd "$work" && ./stereo "$name" "$name")
done
python3 tests/gb_host/stereo_edges.py "$work/edges"
for rom in "$work"/edges/*; do
 (cd "$work" && ./stereo "$rom" "${rom##*/}")
done
# The registers handed over at 0x100 for each model BreadBox runs (Pan Docs; Mooneye boot_regs-dmgABC / -cgb values).
cc -std=c11 -O2 -Wall -Wextra -Werror -Icore/deps/libretro-common/include tests/gb_host/boot.c "$work/core/gambatte_libretro.a" \
 -lstdc++ -lm -o "$work/boot"
for model in dmg dmg0sum cgb reset; do
 case $model in dmg) cart=boot.gb; extra=;; dmg0sum) cart=boot0.gb; extra=zero-checksum;; cgb) cart=boot.gbc; extra=;; reset) cart=bootmbc1.gb; extra=mbc1;; esac
 python3 tests/gb_host/boot_rom.py "$work/$cart" $extra
 "$work/boot" "$work/$cart" $model
done
cc -std=c11 -Wall -Wextra -Werror -Itests/gb_host/stubs -Iinclude/breadbox -Icore/deps/libretro-common/include -Isystems/common -Isystems/gb tests/gb_host/cadence.c -o "$work/cadence"
"$work/cadence"
cc -std=c11 -Wall -Wextra -Werror -DBB_UI_FIXTURES -Itests/gb_host/stubs -Iinclude/breadbox -Icore/deps/libretro-common/include -Isystems/common -Isystems/gb tests/gb_host/cadence.c -o "$work/cadence-fixtures"
"$work/cadence-fixtures"
# The PICA compositor (BB_GB_LAYER3D_GPU=1) keeps the same presenter rules.
cc -std=c11 -Wall -Wextra -Werror -DBB_GB_LAYER3D_GPU -DBB_UI_FIXTURES -Itests/gb_host/stubs -Iinclude/breadbox -Icore/deps/libretro-common/include -Isystems/common -Isystems/gb tests/gb_host/cadence.c -o "$work/cadence-gpu"
"$work/cadence-gpu"

# The CPU compositor's texture (gb_stereo_cpu.c) with a fake GPU.
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -Itests/gb_host/stubs -Iinclude/breadbox -Icore/deps/libretro-common/include -Isystems/common -Isystems/gb tests/gb_host/stereo_cpu.c -o "$work/stereo-cpu"
"$work/stereo-cpu"
