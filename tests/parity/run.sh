#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d);trap 'rm -rf "$out"' EXIT
cc -std=gnu11 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
 -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Icore/deps/libretro-common/include tests/parity/check.c \
 app/ui/config_scope.c app/ui/bb_profile.c app/services/bb_paths.c app/ui/bb_controls.c app/ui/bb_cheats.c app/ui/bb_cheatdb.c app/ui/safefile.c -lz -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free,--wrap=strdup -o "$out/check"
(cd "$out" && ./check)
mkdir -p "$out/build/systems/nes" "$out/include/generated"
PYTHONPATH=tools/build python3 -c 'from coremk import loadable_header; print(loadable_header("nes"), end="")' > "$out/build/systems/nes/loadable.h"
python3 - "$out/arcade.zip" <<'PY'
from pathlib import Path
import sys
import zipfile

folder = Path(sys.argv[1]).parent
rom = b"NES\x1a\x01" + bytes(11) + b"\x03" + bytes(16383)
for archive, member in (("arcade.zip", "Test (Europe).nes"), ("arcade (Europe).zip", "Test (USA).nes")):
    with zipfile.ZipFile(folder / archive, "w", zipfile.ZIP_DEFLATED) as game:
        game.writestr(member, rom)
PY
for layout in loose folders; do
 extra=()
 if [[ $layout == folders ]]; then
  extra=(-DBB_NEW_GAME_FOLDERS=1 -Itests/app/dev -lcrypto)
 fi
 cc -std=gnu11 -g -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -DBB_RETRO_SPEED -DBB_RETRO_CONTENT_BUFFER \
  -DBB_MULTIPLE_LOADABLE_CORES -DBB_STATE_PREFLIGHT -DBB_DESCRIPTOR_GAME_ROWS -DBB_CHEAT_EXTENDED_KEY -DSAVE_WRITER_TEST -ffunction-sections -fdata-sections -Wl,--gc-sections,--wrap=malloc -iquote "$out/include/generated" \
  -Itests/app/host -Itests/gba_saves -Iapp/settings -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/common -Isystems/nes -Icore/deps/libretro-common/include \
  tests/parity/nes_settings.c tests/parity/nes_shelf_settings.c systems/nes/nes_cart.c systems/nes/sys_nes.c systems/nes/nes_progress.c systems/common/gb_mem.c \
  app/ui/bb_profile.c app/ui/boxart.c app/ui/bb_names.c app/services/{bb_paths,bb_postcard_scan,bb_progress_owner,bb_move,bb_move_seed,bb_move_tx,bb_resync_cache,bb_gen,bb_gen_file,bb_gen_io,bbfs_posix}.c app/ui/config_scope.c app/ui/safefile.c app/ui/{bb_save,bb_later,older_points,battery_seal,postcard_files,bb_final,save_writer,history,bb_continue_read}.c "${extra[@]}" -pthread -lminizip -lz -lm -o "$out/nes-settings"
 mkdir "$out/$layout"
 cp "$out"/arcade*.zip "$out/$layout/"
 (cd "$out/$layout" && ../nes-settings)
done
python3 tests/parity/backends.py

python3 tests/parity/review.py
