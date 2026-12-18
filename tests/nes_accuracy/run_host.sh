#!/usr/bin/env bash
# Host check: build the NES core and runner, then run the generated-cartridge tests
# (video, audio, state replay, MMC3/APU IRQs, cheat effects). No ROMs needed.
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d "${TMPDIR:-/tmp}/bb-nes-host.XXXXXX")
bash tests/nes_accuracy/build-host.sh systems/nes/core "$out" >/dev/null
python3 tests/nes_accuracy/test_runner.py "$out/runner" "$out/quicknes.so"
c++ -std=gnu++20 -D__LIBRETRO__ -Isystems/nes/core/nes_emu tests/nes_accuracy/dmc.cpp \
  "$out/quicknes.so" -Wl,-rpath,"$out" -o "$out/dmc"
"$out/dmc"
# Rewind and fast forward through the shared player's own history and key rules
python3 systems/nes/tests/make-rom.py "$out/sprite.nes" sprite-dmc
cc -DBB_STATE_PREFLIGHT -std=gnu11 -O1 -g -pthread -Wall -Wextra -Wno-unused-function -Wno-misleading-indentation -DBB_CORE_MEMORY_RULES \
	-Itests/app/host -Itests/retro_host -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/common \
	-Icore/deps/libretro-common/include -Isystems/nes/core/libretro/libretro-common/include \
	tests/nes_accuracy/speed.c systems/common/retro_host.c -ldl -lm -lz -o "$out/speed"
cp "$out/sprite.nes" "$out/sprite (Europe).nes"
NES_RUNNER_STATE_OUT="$out/ntsc.sta" "$out/runner" "$out/quicknes.so" "$out/sprite.nes" 2 >/dev/null
NES_RUNNER_STATE_OUT="$out/pal.sta" "$out/runner" "$out/quicknes.so" "$out/sprite (Europe).nes" 2 >/dev/null
NES_OPPOSITE_STATE="$out/pal.sta" "$out/speed" "$out/quicknes.so" "$out/sprite.nes"
NES_OPPOSITE_STATE="$out/ntsc.sta" "$out/speed" "$out/quicknes.so" "$out/sprite (Europe).nes"
# Open, toggle and persist a bundled Game Genie code and custom RAM codes through the pause menu's list.
python3 systems/nes/tests/make-rom.py "$out/probe.nes" cheat-probe
mkdir -p "$out/cheats-work"
python3 -I tests/nes_accuracy/make_cheat_db.py "$out/probe.nes" "$out/cheat-source" "$out/cheats-work/romfs:/cheats"
cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-misleading-indentation -DBB_CHEAT_RAW -DBB_CHEAT_EXTENDED_KEY -Iinclude/breadbox -Iapp/ui -Isystems/common -Isystems/nes \
	-Icore/deps/libretro-common/include -Isystems/nes/core/libretro/libretro-common/include \
	tests/nes_accuracy/cheat_list.c systems/common/retro_host.c app/ui/bb_cheats.c app/ui/bb_cheatdb.c app/services/bb_paths.c app/ui/safefile.c \
	-ldl -lm -lz -o "$out/cheat_list"
(cd "$out/cheats-work" && "$out/cheat_list" "$out/quicknes.so" "$out/probe.nes")
