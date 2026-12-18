#!/bin/sh
set -eu
ulimit -c 0
cd "$(dirname "$0")/../.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cc -std=c11 -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -g -DBB_SNES_STATE_LOAD \
 -Isystems/common -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Icore/deps/libretro-common/include \
 tests/retro_host/check.c systems/common/retro_host.c -lm -o "$out/check"
"$out/check"

# The shared 3DS runner itself (retro_ctr.c unchanged, with its Game Boy build's memory rules; fake libctru and a fake core): a failed texture or a core out of
# memory ends the launch with the memory message and gives everything back.
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -g \
 -DBB_CORE_MEMORY_RULES -DBB_CHEAT_VALIDATION -DBB_RETRO_SPEED -Itests/retro_host/ctr -Isystems/common -Iinclude/breadbox -Icore/deps/libretro-common/include \
 tests/retro_host/ctr_run.c systems/common/retro_host.c app/services/bb_paths.c \
 app/ui/bb_profile.c app/ui/config_scope.c app/ui/safefile.c -ffunction-sections -Wl,--gc-sections -lm -lz -o "$out/ctr_run"
(cd "$out" && ./ctr_run)
# The same runner with the Game Boy build's layered 3D: no GPU frame is left open where the 3D code makes or deletes
# render targets (quit, postcard, quick save, HOME, skipped frames, a failed picture texture).
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -g \
 -DBB_CORE_MEMORY_RULES -DBB_CHEAT_VALIDATION -DBB_RETRO_SPEED -DBB_RETRO_LAYERED_PICTURE -Itests/retro_host/ctr -Isystems/common -Iinclude/breadbox -Icore/deps/libretro-common/include \
 tests/retro_host/ctr_run.c systems/common/retro_host.c app/services/bb_paths.c \
 app/ui/bb_profile.c app/ui/config_scope.c app/ui/safefile.c -ffunction-sections -Wl,--gc-sections -lm -lz -o "$out/ctr_run_3d"
(cd "$out" && ./ctr_run_3d)

mkdir -p "$out/systems/gb" "$out/build/systems/gb"
PYTHONPATH=tools/build python3 -c 'from coremk import loadable_header; print(loadable_header("gb"), end="")' > "$out/build/systems/gb/loadable.h"
cc -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -O1 -g \
 -DBB_RETRO_SPEED -ffunction-sections -fdata-sections -Iinclude/breadbox -Itests/retro_host/ctr -Isystems/common \
 -Iplatform/3ds -Icore/deps/libretro-common/include -I"$out/systems/gb" \
 tests/retro_host/gb_pause.c systems/gb/gb_cart.c -Wl,--gc-sections -lz -o "$out/gb_pause"
(cd "$out" && ./gb_pause)

# The shared rewind engine (GBA) with its real worker thread on a host pthread.
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -g -pthread \
 -Itests/app/host -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/common -Icore/deps/libretro-common/include \
 tests/retro_host/rewind.c -o "$out/rewind"
"$out/rewind"
