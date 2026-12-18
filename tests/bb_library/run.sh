#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
python3 tests/look_equivalence/extract.py app/ui/bb_card_postcards.c bb_card_postcards_stop_ps1 > "$tmp/stop-postcards.inc"
cc -std=gnu11 -Wall -Wextra -Wno-unused-function -Wno-format-truncation -fsanitize=address,undefined -g -pthread -I"$tmp" -Itests/app/host -Icore/deps/libretro-common/include -Iapp/ui -Iinclude/breadbox -Iplatform/3ds tests/bb_library/check.c modules/resident/postcard_inventory.c app/ui/safefile.c app/ui/bb_names.c -o "$tmp/check"
BB_LIBRARY_RESERVED=1 "$tmp/check"
"$tmp/check"
python3 tests/bb_library/swap.py
