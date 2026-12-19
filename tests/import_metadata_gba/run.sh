#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
out=$(mktemp -d "${TMPDIR:-/tmp}/bb-import-metadata-gba.XXXXXX")
trap 'if [[ -d "$out" ]]; then python3 -c "import shutil, sys; shutil.rmtree(sys.argv[1])" "$out"; fi' EXIT

# The table itself is shared. Recheck the streaming projection whenever gpSP
# changes its policy, even if the current cartridge tests still pass.
pinned=2c760a3258241e2981b9a684385d7f5ec561b812eb44255807d2d2356bf40240
sed -n -e '/^const unsigned gamepak_buffer_blocksize/p' \
       -e '/^#define FLAGS_FLASH_128KB/,/^\/\/ DMA memory regions/p' \
       -e '/^static unsigned rom_budget_blocks/,/^bool gamepak_must_swap/p' \
       -e '/^static s32 load_gamepak_raw/,/^s32 load_bios/p' gba-core/gba_memory.c |
    sha256sum | awk '{print $1}' | { read -r actual; [[ "$actual" == "$pinned" ]]; } ||
    { echo 'gpSP cartridge detection changed. Recheck the import projection.' >&2; exit 1; }

cc="${CC:-cc}"
flags=(-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections)
"$cc" "${flags[@]}" -std=c11 -Wall -Wextra -Werror -Wpedantic -Iapp/save_convert \
    -c overlays/save_slots/gba_kind.c -o "$out/gba_kind.o"
"$cc" "${flags[@]}" -fno-pie -no-pie -DINLINE=inline -DBREADBOX_ARENA \
    -Iapp/save_convert -Igba-core/libretro -Igba-core/libretro/libretro-common/include \
    -Wl,--gc-sections tests/import_metadata_gba/check.c "$out/gba_kind.o" -lm -o "$out/check"

python3 tests/system_conformance/make-gba.py "$out/conformance.gba"
python3 tests/bb_index/hacks.py "$out" "$PWD" --fixtures-only
for zip in "$out"/hacks/roms/gba/*.zip; do
    python3 -m zipfile -e "$zip" "$out/zip"
done
timeout 120 "$out/check" "$out/conformance.gba" "$out"/hacks/roms/gba/*.[gG][bB][aA] "$out"/zip/*.gba
