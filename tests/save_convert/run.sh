#!/usr/bin/env bash
# Save-import formats use only generated battery, memory-card and clock data.
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
out=$(mktemp -d "${TMPDIR:-/tmp}/bb-save-convert.XXXXXX")
cc -std=c11 -O1 -g -Wall -Wextra -Werror -Wpedantic -fsanitize=address,undefined \
    -fno-sanitize-recover=all -Iapp/save_convert tests/save_convert/check.c \
    app/save_convert/save_convert.c app/save_convert/ps1_card.c \
    app/save_convert/gba_battery.c app/save_convert/gb_battery.c \
    app/save_convert/nes_battery.c -lz -o "$out/check"
"$out/check"

cc -std=c11 -O1 -g -Wall -Wextra -Werror -Wpedantic -fsanitize=address,undefined \
    -fno-sanitize-recover=all -Iapp/save_convert tests/save_convert/import_adapters.c \
    app/save_convert/save_convert.c app/save_convert/ps1_card.c \
    app/save_convert/gba_battery.c app/save_convert/gb_battery.c \
    app/save_convert/nes_battery.c app/save_convert/import_metadata_gb.c \
    overlays/save_slots/import_metadata_nes.c app/save_convert/ps1_card_owner.c \
    app/save_convert/import_refusals.c -lz -o "$out/import-adapters"
"$out/import-adapters"
