#!/usr/bin/env bash
# Cheat lists: the packer's checks (Python), then the reader and the per-game list (C, ASan/UBSan) on lists the
# packer wrote from a small fixture tree.
set -euo pipefail
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/cheatdb.XXXXXX")
python3 -I "$root/tests/cheatdb/check.py" "$work/py"
mkdir -p "$work/gb"
${CXX:-c++} -std=c++17 -Wall -Werror -fsanitize=address,undefined -I"$root/tests/cheatdb" -I"$root/systems/gb/core/libgambatte/src" \
  "$root/tests/cheatdb/gb_decode.cpp" -o "$work/gb/gb_decode"
"$work/gb/gb_decode"
mkdir -p "$work/run/romfs:/cheats"
cp "$work/py/packed/"*.bbc "$work/run/romfs:/cheats/"
python3 -I "$root/tests/cheatdb/bad-pack.py" "$work/run"
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -g -DBB_CHEAT_FILE_VIEW -fsanitize=address,undefined -I"$root/include/breadbox" -I"$root/app/ui" \
  "$root/tests/cheatdb/check.c" "$root/app/ui/bb_cheatdb.c" "$root/app/ui/bb_cheats.c" "$root/app/services/bb_paths.c" "$root/app/ui/safefile.c" \
  "$root/systems/snes/snes_cheat_menu.c" \
  -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free,--wrap=strdup,--wrap=fopen -lz -o "$work/check"
cd "$work/run"
"$work/check"
# the files that ship (a stale repack once left the old format in the app)
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I"$root/include/breadbox" -I"$root/app/ui" \
  "$root/tests/cheatdb/shipped.c" "$root/app/ui/bb_cheatdb.c" -lz -o "$work/shipped"
"$work/shipped" "$root/assets/romfs/cheats/ps1.bbc" "$root/assets/romfs/cheats/gba.bbc" "$root/assets/romfs/cheats/gb.bbc"
# the description box's page turning
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -I"$root/include/breadbox" "$root/tests/cheatdb/page.c" -o "$work/page"
python3 -I "$root/tests/cheatdb/names.py"
python3 -I "$root/tests/cheatdb/gba_code.py"
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -I"$root/systems/gba" -I"$root/include/breadbox" "$root/tests/cheatdb/gba_code.c" "$root/systems/gba/gba_cheat_code.c" -o "$work/gba_code"
(cd "$root" && "$work/gba_code")
"$work/page"
