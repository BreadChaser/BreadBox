#!/usr/bin/env bash
# The import fault cases share the slot-manifest card and recovery helpers.
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
flags=(-O1 -g -fsanitize=address,undefined)
if [[ ${1:-} == --nested-import ]]; then flags=(-O2); fi
cc -std=gnu11 "${flags[@]}" -Wall -Wextra -Werror -pthread \
 -DBB_NEW_GAME_FOLDERS=1 -Iinclude/breadbox -Iapp/services -Itests/gen_tx \
 tests/gen_tx/{slot_manifest,fakefs}.c app/services/{bb_gen,bb_gen_file,bb_gen_io,bb_paths}.c \
 overlays/save_slots/{save_slots,slot_manifest}.c app/save_convert/*.c overlays/save_slots/gba_kind.c overlays/save_slots/import_metadata_nes.c -lz -o "$tmp/slot_manifest"
ASAN_OPTIONS=detect_leaks=0 "$tmp/slot_manifest" "$@"
if [[ ${1:-} != --nested-import ]]; then
 cc -std=gnu11 "${flags[@]}" -Wall -Wextra -Werror \
  -DBB_NEW_GAME_FOLDERS=1 -Itests/app/host -Iinclude/breadbox -Isystems/ps1 -Icore/libpcsxcore \
  systems/ps1/ps1_forwarder_ports.c tests/save_import/ps1_disc_serial.c -o "$tmp/ps1_disc_serial"
 ASAN_OPTIONS=detect_leaks=0 "$tmp/ps1_disc_serial"
fi
