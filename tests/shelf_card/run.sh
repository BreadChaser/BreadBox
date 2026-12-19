#!/bin/bash
# The Room game card (app/ui/shelf_card.c): tabs and their touch targets, bars on the rules, facts, layout.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
# Both builds: without per-game folders (no Save Slots on the card) and with them.
for folders in 0 1; do
 cc -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -DBB_MENU_SCRIPT -DBB_NEW_GAME_FOLDERS=$folders \
  -fsanitize=address,undefined -fno-sanitize-recover=all -Wl,--gc-sections \
  -I"$root/tests/app/host" -I"$root/include/breadbox" -I"$root/app/ui" -I"$root/platform/3ds" \
  -I"$root/core/deps/libretro-common/include" "$root/tests/shelf_card/check.c" "$root/app/services/bb_slot_look.c" -lm -o "$out/check$folders"
 "$out/check$folders"
done

extract="$root/tests/look_equivalence/extract.py"
{
 sed -n '/^typedef struct { uint32_t path_hash/,/^unsigned bb_continue_used_seen(void);/p' "$root/app/services/bb_slot_look.c"
 python3 "$extract" "$root/app/services/bb_slot_look.c" look_cancel look_job bb_save_slots_stop_look bb_save_slots_forget bb_save_slots_active bb_save_slots_open
 python3 "$extract" "$root/app/ui/bb_card_postcards.c" bb_card_postcards_value bb_card_postcards_step history_choose bb_card_postcards_ready bb_card_postcards_drain
 # The editor stub starts at the library lookup, after the real shared opener shows progress.
 sed -n '/^const char bb_forwarder_shortcut_label\[\] = /p' "$root/app/ui/forwarder_bridge.c"
 python3 "$extract" "$root/app/ui/forwarder_bridge.c" bb_forwarder_ui_open | sed '/^ int row = find_library_row/,$d'
 printf ' shortcut_editor(sys, path, key, title, top, ud);\n}\n'
 python3 "$extract" "$root/app/ui/shelf_card.c" shelf_game_card_step shortcut_open shelf_card_open_slots
 python3 "$extract" "$root/app/ui/shelf.c" options_open launch
 python3 "$extract" "$root/app/services/bb_progress_owner.c" bbp_visit_owner_ex bbp_visit_owner bbp_earlier_saves
} > "$out/picker-controller.inc"
cc -std=gnu11 -Wall -Wextra -Werror -DBB_MENU_SCRIPT -DBB_NEW_GAME_FOLDERS=1 -fsanitize=address,undefined \
 -I"$out" -I"$root/tests/app/host" -I"$root/include/breadbox" -I"$root/app/ui" -I"$root/platform/3ds" \
 -I"$root/core/deps/libretro-common/include" "$root/tests/shelf_card/postcard.c" \
 "$root/modules/resident/postcard_inventory.c" -pthread -o "$out/picker"
"$out/picker"
