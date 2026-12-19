#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
output=$(mktemp -d "${TMPDIR:-/tmp}/bb-backup-sheet.XXXXXX")

cc -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -Wno-missing-field-initializers \
 -fsanitize=address,undefined -g -ffunction-sections -fdata-sections -Wl,--gc-sections,--wrap=time \
 -include tests/app/save/host.h -Itests/app/host -Iapp/ui -Iinclude/breadbox -Iplatform/3ds \
 -Isystems/ps1 -Icore/include -Icore/deps/libretro-common/include \
 tests/backup_sheet/inventory.c overlays/backups/inventory.c app/ui/{history,older_points,bb_continue_read,safefile,bb_final}.c \
 systems/ps1/{cards,statefile}.c -lz -o "$output/inventory"
TZ=UTC LC_ALL=C "$output/inventory"

cc -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -DBB_MENU_SCRIPT \
 -fsanitize=address,undefined -g -ffunction-sections -fdata-sections -Wl,--gc-sections \
 -Itests/app/host -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Ioverlays/backups \
 tests/backup_sheet/sheet.c overlays/backups/{sheet,inventory}.c app/ui/{older_points,r15_screens,r15_chrome,theme_pack,theme_assets}.c \
 -lm -o "$output/sheet"
TZ=UTC LC_ALL=C "$output/sheet"

cc -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -Wno-unused-parameter \
 -fsanitize=address,undefined -g -ffunction-sections -fdata-sections -Wl,--gc-sections \
 -Itests/shelf_scene_live/host -Iapp/ui -Iinclude/breadbox -Iplatform/3ds \
 -include tests/backup_sheet/board_sdk.h tests/backup_sheet/board.c app/ui/postcards.c \
 -lm -o "$output/board"
"$output/board"
